#include "scene/roof_snow.hpp"

#include "diag/log.hpp"
#include "scene/roof_meeting.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <numbers>
#include <numeric>
#include <optional>
#include <span>
#include <utility>

namespace ts2::scene {

namespace {

using Point2 = std::array<float, 2>;
using Point3 = std::array<float, 3>;

constexpr float kPi = std::numbers::pi_v<float>;
constexpr float kEaveDrop = 0.42f;  // a roof's edge hangs this far below its floor
// The most points laid on one lot. A 64 x 64 lot all under roofs needs about 20,000, and a broken
// file's many large roofs could otherwise ask for millions.
constexpr std::size_t kMostPoints = 1 << 20;
// The most times points are compared with the roofs around theirs, for a broken file's many roofs in one place.
constexpr float kMostCompared = 1 << 24;

Point3 cross(const Point3& a, const Point3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }

Point3 normalized(const Point3& v) {
    const float length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    return length > 0 ? Point3{v[0] / length, v[1] / length, v[2] / length} : Point3{0, 0, 1};
}

// Smooth noise about 0 from random slopes on a grid of whole tiles. The original's slopes follow its
// random numbers, so its bumps lie elsewhere.
class Noise {
public:
    Noise() {
        std::uint32_t state = 1;
        const auto random = [&] {
            state = state * 1103515245u + 12345u;
            return state >> 16 & 0x7FFF;
        };
        std::iota(order_.begin(), order_.end(), std::uint8_t{0});
        for (auto& slope : slopes_) {
            const auto side = [&] { return static_cast<float>(random()) / 16384.0f - 1; };
            slope = normalized({side(), side(), side()});
        }
        for (std::size_t i = order_.size() - 1; i > 0; --i) {
            std::swap(order_[i], order_[random() % (i + 1)]);
        }
    }

    float operator()(const Point3& p) const {
        std::array<int, 3> cell{};
        Point3 in{}, ease{};
        for (std::size_t k = 0; k < 3; ++k) {
            const float low = std::floor(p[k]);
            cell[k] = static_cast<int>(low);
            in[k] = p[k] - low;
            ease[k] = in[k] * in[k] * (3 - 2 * in[k]);
        }
        const auto at = [&](int x, int y, int z) {
            const auto& s = slopes_[next(next(next(0, cell[0] + x), cell[1] + y), cell[2] + z)];
            return s[0] * (in[0] - static_cast<float>(x)) + s[1] * (in[1] - static_cast<float>(y)) + s[2] * (in[2] - static_cast<float>(z));
        };
        const auto layer = [&](int z) {
            return std::lerp(std::lerp(at(0, 0, z), at(1, 0, z), ease[0]), std::lerp(at(0, 1, z), at(1, 1, z), ease[0]), ease[1]);
        };
        return std::lerp(layer(0), layer(1), ease[2]);
    }
    float twoOctaves(const Point3& p) const { return (*this)(p) + 0.5f * (*this)({p[0] * 2, p[1] * 2, p[2] * 2}); }

private:
    std::size_t next(std::size_t from, int step) const { return order_[(from + static_cast<std::size_t>(step & 255)) & 255]; }

    std::array<std::uint8_t, 256> order_{};
    std::array<Point3, 256> slopes_{};
};

// A straight or diagonal roof's points, row by row, and what decides where its snow shows.
struct RoofGround {
    int columns = 0, rows = 0;
    std::vector<Point3> points;
    // A mansard's heights above its edge, which its snow fills up to a flat top. Empty for other roofs.
    std::vector<float> mansard;
    // Whether the snow shows at a place on the roof. The corners are those of its triangle, or the two
    // ends of the roof's edge beside it. None shows it everywhere.
    std::function<bool(Point2 centre, std::span<const Point2> corners)> shown;
    // Which way the snow faces where roofs meet, none elsewhere.
    std::function<std::optional<Point3>(int column, int row)> meeting;
    bool edgesAsCells = false;  // the snow over the edges goes by the roof's triangles beside them
};

// Snow over a grid of points. Two more rows lie round the roof's own: the first hangs over its edge,
// and the outer one comes back down to it.
class GridSnow {
public:
    GridSnow(const RoofGround& roof, const Noise& noise) : roof_(roof), noise_(noise), columns_(roof.columns + 4), rows_(roof.rows + 4) {}

    Primitive build() {
        heap();
        pushOverEdges();
        closeCorners();
        findNormals();
        Primitive p;
        p.positions.reserve(points_.size() * 3);
        for (int r = 0; r < rows_; ++r) {
            for (int c = 0; c < columns_; ++c) {
                const std::size_t i = index(c, r);
                p.positions.insert(p.positions.end(), points_[i].begin(), points_[i].end());
                p.normals.insert(p.normals.end(), normals_[i].begin(), normals_[i].end());
                p.uvs.insert(p.uvs.end(), {static_cast<float>(c - 2), static_cast<float>(r - 2)});
            }
        }
        for (int r = -2; r <= roof_.rows; ++r) {
            for (int c = -2; c <= roof_.columns; ++c) {
                addCell(p.indices, c, r);
            }
        }
        return p;
    }

private:
    std::size_t index(int c, int r) const { return static_cast<std::size_t>(r) * columns_ + static_cast<std::size_t>(c); }
    const Point3& roofPoint(int c, int r) const { return roof_.points[static_cast<std::size_t>(r) * roof_.columns + static_cast<std::size_t>(c)]; }
    bool outerColumn(int c) const { return c < 2 || c >= columns_ - 2; }
    bool outerRow(int r) const { return r < 2 || r >= rows_ - 2; }

    void heap() {
        constexpr float kMansardTop = 3.4f;
        const auto share = [](int i, int count) { return std::min({1.0f, static_cast<float>(i) * 0.5f, static_cast<float>(count - 1 - i) * 0.5f}); };
        points_.resize(static_cast<std::size_t>(columns_) * rows_);
        for (int r = 0; r < rows_; ++r) {
            for (int c = 0; c < columns_; ++c) {
                const int rc = std::clamp(c - 2, 0, roof_.columns - 1), rr = std::clamp(r - 2, 0, roof_.rows - 1);
                Point3 at = roofPoint(rc, rr);
                float deep = (0.5f + 0.5f * noise_.twoOctaves(at)) * share(c, columns_) * share(r, rows_);
                if (!roof_.mansard.empty()) {
                    deep = std::min(deep, kMansardTop - roof_.mansard[static_cast<std::size_t>(rr) * roof_.columns + static_cast<std::size_t>(rc)]);
                }
                at[2] += deep;
                points_[index(c, r)] = at;
            }
        }
    }

    // The neighbours a point's triangles reach, in turn: eight where the cells' diagonals meet, four
    // elsewhere. Those past the corners don't count, as no snow lies there.
    template <class Visit>
    void neighbours(int c, int r, Visit visit) const {
        constexpr std::array<std::array<int, 2>, 4> kFour{{{0, 1}, {-1, 0}, {0, -1}, {1, 0}}};
        constexpr std::array<std::array<int, 2>, 8> kEight{{{0, 1}, {-1, 1}, {-1, 0}, {-1, -1}, {0, -1}, {1, -1}, {1, 0}, {1, 1}}};
        const auto all = (c + r) % 2 == 0 ? std::span<const std::array<int, 2>>(kEight) : std::span<const std::array<int, 2>>(kFour);
        for (std::size_t k = 0; k < all.size(); ++k) {
            const int x = c + all[k][0], y = r + all[k][1];
            const bool inside = x >= 0 && y >= 0 && x < columns_ && y < rows_ && !(outerColumn(x) && outerRow(y));
            visit(k, all.size(), inside ? std::optional(index(x, y)) : std::nullopt);
        }
    }

    Point3 facing(int c, int r) const {
        std::array<std::optional<Point3>, 8> to{};
        std::size_t count = 0;
        const Point3& from = points_[index(c, r)];
        neighbours(c, r, [&](std::size_t k, std::size_t all, std::optional<std::size_t> i) {
            count = all;
            if (i) {
                to[k] = Point3{points_[*i][0] - from[0], points_[*i][1] - from[1], points_[*i][2] - from[2]};
            }
        });
        Point3 sum{};
        for (std::size_t k = 0; k < count; ++k) {
            const auto &a = to[k], &b = to[(k + 1) % count];
            if (a && b) {
                const Point3 n = cross(*a, *b);
                sum = {sum[0] + n[0], sum[1] + n[1], sum[2] + n[2]};
            }
        }
        return normalized(sum);
    }

    void pushOverEdges() {
        constexpr float kOver = 0.45f;
        for (int r = 1; r + 1 < rows_; ++r) {
            for (int c = 1; c + 1 < columns_; ++c) {
                const bool side = outerColumn(c), end = outerRow(r);
                // The ends of the two long sides stay, for closeCorners.
                if (side == end || (end && (c == 2 || c == columns_ - 3))) {
                    continue;
                }
                Point3& at = points_[index(c, r)];
                const Point3 out = facing(c, r);
                const float by = kOver * 0.5f + 0.5f * kOver * noise_(at);
                at = {at[0] + out[0] * by, at[1] + out[1] * by, at[2] + out[2] * by};
            }
        }
    }

    // The snow hanging over two sides ends in one point at the corner between them.
    void closeCorners() {
        const int w = columns_, h = rows_;
        points_[index(1, 2)] = points_[index(2, 1)];
        points_[index(w - 2, 2)] = points_[index(w - 3, 1)];
        points_[index(1, h - 3)] = points_[index(2, h - 2)];
        points_[index(w - 2, h - 3)] = points_[index(w - 3, h - 2)];
    }

    void findNormals() {
        constexpr int kPasses = 5;
        normals_.assign(points_.size(), {0, 1, 0});
        const auto each = [&](auto&& visit) {
            for (int r = 0; r < rows_; ++r) {
                for (int c = 0; c < columns_; ++c) {
                    if (!(outerColumn(c) && outerRow(r))) {
                        visit(c, r);
                    }
                }
            }
        };
        std::vector<std::pair<std::size_t, Point3>> meeting;
        each([&](int c, int r) {
            normals_[index(c, r)] = facing(c, r);
            if (const auto shared = roof_.meeting && !outerColumn(c) && !outerRow(r) ? roof_.meeting(c - 2, r - 2) : std::nullopt) {
                meeting.emplace_back(index(c, r), *shared);
            }
        });
        const auto keepMeeting = [&] {
            for (const auto& [i, shared] : meeting) {
                normals_[i] = shared;
            }
        };
        keepMeeting();
        for (int pass = 0; pass < kPasses; ++pass) {
            auto smoothed = normals_;
            each([&](int c, int r) {
                Point3 sum{};
                neighbours(c, r, [&](std::size_t, std::size_t, std::optional<std::size_t> i) {
                    for (std::size_t k = 0; i && k < 3; ++k) {
                        sum[k] += normals_[*i][k];
                    }
                });
                smoothed[index(c, r)] = normalized(sum);
            });
            normals_ = std::move(smoothed);
            keepMeeting();
        }
        // The two sides are shaded alike where they meet at a corner.
        for (const int c : {0, 1}) {
            for (const bool right : {false, true}) {
                for (const bool top : {false, true}) {
                    const auto corner = [&](int x, int y) { return index(right ? columns_ - 1 - x : x, top ? rows_ - 1 - y : y); };
                    auto &a = normals_[corner(c, 2)], &b = normals_[corner(2, c)];
                    a = b = normalized({a[0] + b[0], a[1] + b[1], a[2] + b[2]});
                }
            }
        }
    }

    // A cell's two triangles. Each goes by the roof's cell it lies over or hangs beside.
    void addCell(std::vector<std::uint32_t>& indices, int c, int r) const {
        const bool left = c < 0, right = c >= roof_.columns - 1, low = r < 0, high = r >= roof_.rows - 1;
        if ((left || right) && (low || high)) {
            return;
        }
        const int rc = std::clamp(c, 0, roof_.columns - 2), rr = std::clamp(r, 0, roof_.rows - 2);
        const std::array<std::array<std::array<int, 2>, 3>, 2> halves =
            (c + r) % 2 == 0 ? std::array<std::array<std::array<int, 2>, 3>, 2>{{{{{0, 0}, {1, 1}, {0, 1}}}, {{{0, 0}, {1, 0}, {1, 1}}}}}
                             : std::array<std::array<std::array<int, 2>, 3>, 2>{{{{{0, 0}, {1, 0}, {0, 1}}}, {{{1, 0}, {1, 1}, {0, 1}}}}};
        const auto corner = [&](int dc, int dr) {
            const Point3& p = roofPoint(rc + dc, rr + dr);
            return Point2{p[0], p[1]};
        };
        // The last row and column of the roof's own cells count as beside its edge too, as in the original.
        const bool beside = !roof_.edgesAsCells && (left || low || c >= roof_.columns - 2 || r >= roof_.rows - 2);
        const bool alongRows = left || (!low && c >= roof_.columns - 2);
        for (const auto& half : halves) {
            std::array<Point2, 3> at{};
            for (std::size_t k = 0; k < 3; ++k) {
                at[k] = corner(half[k][0], half[k][1]);
            }
            Point2 centre{(at[0][0] + at[1][0] + at[2][0]) / 3, (at[0][1] + at[1][1] + at[2][1]) / 3};
            std::span<const Point2> corners = at;
            if (beside) {
                at[0] = corner(0, 0);
                at[1] = alongRows ? corner(0, 1) : corner(1, 0);
                centre = {(at[0][0] + at[1][0]) / 2, (at[0][1] + at[1][1]) / 2};
                corners = corners.first(2);
            }
            if (roof_.shown && !roof_.shown(centre, corners)) {
                continue;
            }
            for (const auto& [dc, dr] : half) {
                indices.push_back(static_cast<std::uint32_t>(index(c + 2 + dc, r + 2 + dr)));
            }
        }
    }

    const RoofGround& roof_;
    const Noise& noise_;
    int columns_, rows_;
    std::vector<Point3> points_, normals_;
};

// Which way a straight roof faces at one of its points, as if it stood at 45 degrees. Straight up on its ridge.
Point3 facingAt(const RoofGrid& g, int row, int col) {
    if (g.ridgeMask(row, col) != 0) {
        return {0, 0, 1};
    }
    using Kind = RoofGrid::Kind;
    // How far in from each side that slopes: low y, high y, low x, high x.
    std::array<int, 4> in{row, g.ny - 1 - row, col, g.nx - 1 - col};
    constexpr int kNoSlope = 1 << 20;
    constexpr std::array<std::size_t, 4> kHighSide{2, 3, 0, 1};  // RoofGrid::high's sides here
    const auto highSide = g.high >= 0 ? std::optional(kHighSide[static_cast<std::size_t>(g.high)]) : std::nullopt;
    for (std::size_t side = 0; side < in.size(); ++side) {
        const bool gableEnd = g.kind == Kind::gable && (side < 2) != g.ridgeAlongX;
        const bool notDownhill = g.kind == Kind::slope && highSide && side != (*highSide ^ 1);
        if (gableEnd || notDownhill || side == highSide) {
            in[side] = kNoSlope;
        }
    }
    constexpr float kSlant = std::numbers::sqrt2_v<float> / 2;
    switch (std::ranges::min_element(in) - in.begin()) {
    case 0: return {0, -kSlant, kSlant};
    case 1: return {0, kSlant, kSlant};
    case 2: return {-kSlant, 0, kSlant};
    default: return {kSlant, 0, kSlant};
    }
}

// The middle way roofs face where more than one is the highest at a point, none where only one is or
// all face the same way.
std::optional<Point3> facingWhereRoofsMeet(const std::vector<const LotRoof*>& roofs, float x, float y) {
    constexpr float kSame = 1e-4f;
    float highest = 0;
    for (const auto* r : roofs) {
        highest = std::max(highest, r->heightFrom(x, y, r->level));
    }
    std::vector<Point3> ways;
    for (const auto* r : roofs) {
        if (r->grid && r->grid->inGrid(x, y) && std::abs(r->heightFrom(x, y, r->level) - highest) < kSame) {
            const auto col = static_cast<int>(std::lround((x - r->grid->minX) * 2)), row = static_cast<int>(std::lround((y - r->grid->minY) * 2));
            const Point3 way = facingAt(*r->grid, std::clamp(row, 0, r->grid->ny - 1), std::clamp(col, 0, r->grid->nx - 1));
            if (std::ranges::find(ways, way) == ways.end()) {
                ways.push_back(way);
            }
        }
    }
    if (ways.size() < 2) {
        return std::nullopt;
    }
    Point3 sum{};
    for (const auto& way : ways) {
        sum = {sum[0] + way[0], sum[1] + way[1], sum[2] + way[2]};
    }
    return normalized(sum);
}

bool isPagoda(const RoofGrid& g) { return g.type >= 16 && g.type <= 18; }

// The roofs a straight roof's snow has to do with.
struct Around {
    std::vector<const RoofGrid*> cutting;   // those whose top may lie over it
    std::vector<const LotRoof*> touching;  // those over the same ground, this one included
};

Around roofsAround(const RoofHeights& roofs, const RoofGrid& own, int lowestLevel) {
    Around out;
    for (const auto& r : roofs.all()) {
        const auto* g = r.grid ? &*r.grid : nullptr;
        if (g != nullptr && (g->minX > own.maxX() || own.minX > g->maxX() || g->minY > own.maxY() || own.minY > g->maxY())) {
            continue;
        }
        out.touching.push_back(&r);
        if (g != nullptr && g != &own && g->type != static_cast<int>(kGreenhouseRoof) && !isPagoda(*g) && !isPagoda(own) &&
            roofWithinReach(own.level, g->level, lowestLevel)) {
            out.cutting.push_back(g);
        }
    }
    return out;
}

// Whether another roof lies at the same height at all these points and keeps its snow there, as the
// one saved first does.
bool sharedWithAnEarlierRoof(const RoofGrid& own, const std::vector<const RoofGrid*>& others, std::span<const Point2> points) {
    constexpr float kSame = 1e-4f;
    return std::ranges::any_of(others, [&](const RoofGrid* other) {
        return other->id < own.id && std::ranges::all_of(points, [&](const Point2& p) {
            return std::abs(other->heightFrom(p[0], p[1], own.level) - own.heightFrom(p[0], p[1], own.level)) < kSame;
        });
    });
}

Primitive onStraightRoof(const RoofGrid& roof, const Around& around, const Noise& noise) {
    RoofGround ground;
    ground.columns = roof.nx;
    ground.rows = roof.ny;
    for (int r = 0; r < roof.ny; ++r) {
        for (int c = 0; c < roof.nx; ++c) {
            ground.points.push_back({roof.minX + static_cast<float>(c) * 0.5f, roof.minY + static_cast<float>(r) * 0.5f, roof.z(r, c, 0)});
            if (roof.kind == RoofGrid::Kind::flatHip) {
                ground.mansard.push_back(roof.scale * roof.steps[static_cast<std::size_t>(r) * roof.nx + static_cast<std::size_t>(c)]);
            }
        }
    }
    ground.edgesAsCells = roof.type == 1;
    if (!around.cutting.empty()) {
        ground.shown = [&](Point2 centre, std::span<const Point2> corners) {
            return !roofCoveredAt(roof, centre[0], centre[1], roof.level, around.cutting) && !sharedWithAnEarlierRoof(roof, around.cutting, corners);
        };
    }
    if (around.touching.size() > 1) {
        ground.meeting = [&](int c, int r) {
            return facingWhereRoofsMeet(around.touching, roof.minX + static_cast<float>(c) * 0.5f, roof.minY + static_cast<float>(r) * 0.5f);
        };
    }
    return GridSnow(ground, noise).build();
}

// Other roofs do not cut a diagonal roof yet (see addDiagonalRoof), so its snow is laid whole too.
Primitive onDiagonalRoof(const DiagonalRoof& roof, const Noise& noise) {
    // A roof shallower than 45 degrees is raised by what it lacks, and a diagonal one always is.
    constexpr float kRaisedBelow = 0.5f, kLowered = 0.14f;
    const float rise = roof.scale * std::numbers::sqrt2_v<float> / 2;
    const float raise = std::max(kRaisedBelow - rise, 0.0f) - kLowered;
    RoofGround ground;
    ground.columns = roof.nx;
    ground.rows = roof.ny;
    for (int j = 0; j < roof.ny; ++j) {
        for (int i = 0; i < roof.nx; ++i) {
            const auto [x, y] = roof.at(i, j);
            ground.points.push_back({x, y, roof.z(i, j, 0) + raise});
        }
    }
    return GridSnow(ground, noise).build();
}

// Snow in rings round a cone, dome or spire. It lies up to half a tile deep, but not on the lowest ring.
class RingSnow {
public:
    RingSnow(const RoundRoof& roof, const Noise& noise)
        : noise_(noise), centre_{(roof.minX + roof.maxX) / 2, (roof.minY + roof.maxY) / 2, roof.base - kEaveDrop} {}

    // The next point of the ring being laid, relative to the roof's middle at its eaves. `out` is the way its snow lies.
    void add(const Point3& at, const Point3& out, bool lowest, Point2 uv) {
        const Point3 place{at[0], at[1], at[2] + centre_[2]};
        const float deep = lowest ? 0.0f : 0.25f + 0.25f * noise_.twoOctaves(place);
        surface_.positions.insert(surface_.positions.end(),
                                  {place[0] + centre_[0] + out[0] * deep, place[1] + centre_[1] + out[1] * deep, place[2] + out[2] * deep});
        surface_.normals.insert(surface_.normals.end(), out.begin(), out.end());
        surface_.uvs.insert(surface_.uvs.end(), uv.begin(), uv.end());
    }
    void face(int a, int b, int c) {
        for (const int i : {a, b, c}) {
            surface_.indices.push_back(static_cast<std::uint32_t>(i));
        }
    }
    void quad(int a, int b, int c, int d) {
        face(a, b, c);
        face(a, c, d);
    }
    // Joins rings of as many points each.
    void joinRings(int rings, int perRing) {
        for (int k = 0; k + 1 < rings; ++k) {
            for (int j = 0; j < perRing; ++j) {
                const int a = k * perRing + j, b = k * perRing + (j + 1) % perRing;
                quad(a, b, b + perRing, a + perRing);
            }
        }
    }
    int points() const { return static_cast<int>(surface_.positions.size() / 3); }
    Primitive take() { return std::move(surface_); }

private:
    const Noise& noise_;
    Point3 centre_;
    Primitive surface_;
};

constexpr float kOnTop = 0.1125f;  // how far above its roof a round roof's snow starts

// A ring's height from the third on, 0.2 apart, and the two below them that go down over the edge.
float ringHeight(int ring, float height) {
    const float up = std::min(kOnTop + 0.2f * static_cast<float>(std::max(ring - 2, 0)), height + kOnTop);
    return up + (ring == 0 ? -0.25f : ring == 1 ? -0.0875f : 0.0f);
}

void onCone(RingSnow& snow, float radius, float height, int around) {
    const int rings = static_cast<int>(std::ceil(5 * height)) + 3;
    for (int k = 0; k < rings; ++k) {
        const float up = ringHeight(std::max(k, 2), height), r = (height - up) * radius / height;
        for (int j = 0; j < around; ++j) {
            const float part = 2 * kPi * static_cast<float>(j) / static_cast<float>(around);
            snow.add({r * std::cos(part), r * std::sin(part), ringHeight(k, height)}, normalized({std::cos(part), std::sin(part), radius / height}), k == 0,
                     {part * r, 5 * up});
        }
    }
    snow.joinRings(rings, around);
}

void onDome(RingSnow& snow, float radius, int around) {
    const int steps = static_cast<int>(std::ceil(5 * radius)), rings = steps + 3;
    for (int k = 0; k < rings; ++k) {
        const float down = kPi / 2 * (1 - static_cast<float>(std::max(k - 2, 0)) / static_cast<float>(steps)), r = radius * std::sin(down);
        const float z = radius * std::cos(down) + kOnTop + (k == 0 ? -0.25f : k == 1 ? -0.0875f : 0.0f);
        for (int j = 0; j < around; ++j) {
            const float part = 2 * kPi * static_cast<float>(j) / static_cast<float>(around);
            snow.add({r * std::cos(part), r * std::sin(part), z}, {std::sin(down) * std::cos(part), std::sin(down) * std::sin(part), std::cos(down)}, k == 0,
                     {part * r, static_cast<float>(k)});
        }
    }
    snow.joinRings(rings, around);
}

// An octagonal spire's sides shrink ring by ring to a point at its top, with a point a tile along them.
void onSpire(RingSnow& snow, float width, float height) {
    const auto corners = spireCorners(width, 0.5f);
    const int steps = static_cast<int>(std::ceil(5 * height));
    std::array<int, 8> count{};
    for (std::size_t i = 0; i < corners.size(); ++i) {
        const auto &a = corners[i], &b = corners[(i + 1) % corners.size()];
        count[i] = static_cast<int>(std::ceil(std::hypot(b[0] - a[0], b[1] - a[1]))) + 1;
    }
    const int perRing = std::accumulate(count.begin(), count.end(), 0);
    for (int k = 0; k <= steps; ++k) {
        const float size = k < 2 ? 1 : 1 - static_cast<float>(k - 2) / static_cast<float>(std::max(steps - 1, 1));
        for (std::size_t i = 0; i < corners.size(); ++i) {
            const auto &a = corners[i], &b = corners[(i + 1) % corners.size()];
            const float length = size * std::hypot(b[0] - a[0], b[1] - a[1]);
            for (int j = 0; j < count[i]; ++j) {
                const float along = std::min(static_cast<float>(j), length), t = length > 0 ? along / length : 0;
                const float x = size * std::lerp(a[0], b[0], t), y = size * std::lerp(a[1], b[1], t);
                snow.add({x, y, ringHeight(k, height)}, normalized({x, y, (width - 1) / height}), k == 0, {along, 5 * ringHeight(std::max(k, 2), height)});
            }
        }
    }
    const int top = snow.points();
    snow.add({0, 0, height}, {0, 0, 1}, true, {0, 5 * height});
    for (int k = 0; k <= steps; ++k) {
        int at = k * perRing;
        for (const int n : count) {
            for (int j = 0; j + 1 < n; ++j) {
                if (k == steps) {
                    snow.face(at + j, at + j + 1, top);
                } else {
                    snow.quad(at + j, at + j + 1, at + j + 1 + perRing, at + j + perRing);
                }
            }
            at += n;
        }
    }
}

Primitive onRoundRoof(const RoundRoof& roof, const Noise& noise) {
    RingSnow snow(roof, noise);
    const float radius = roof.radius(), height = radius * roof.slope;
    const int around = std::max(48, static_cast<int>(std::ceil(2 * kPi * radius)));
    switch (roof.type) {
    case 7: onCone(snow, radius, height, around); break;
    case 8: onDome(snow, radius, around); break;
    default: onSpire(snow, roof.maxX - roof.minX, height); break;
    }
    return snow.take();
}

// How many points a roof's snow takes, as a float so that a broken file's numbers can't wrap round.
float pointsOn(const LotRoof& roof) {
    if (roof.round) {
        const float radius = roof.round->radius();
        return (5 * std::max(radius, radius * roof.round->slope) + 4) * std::max(48.0f, 2 * kPi * radius + 16);
    }
    const auto [columns, rows] = roof.grid ? std::pair{roof.grid->nx, roof.grid->ny} : roof.diagonal ? std::pair{roof.diagonal->nx, roof.diagonal->ny} : std::pair{0, 0};
    return columns < 2 || rows < 2 ? 0.0f : static_cast<float>(columns + 4) * static_cast<float>(rows + 4);
}

} // namespace

std::vector<RoofSnow> deepRoofSnow(const RoofHeights& roofs, int lowestLevel) {
    std::vector<RoofSnow> out;
    const Noise noise;
    float points = 0, compared = 0;
    for (const auto& roof : roofs.all()) {
        const float more = pointsOn(roof);
        if (!(more > 0) || (roof.grid && roof.grid->type == static_cast<int>(kGreenhouseRoof))) {
            continue;
        }
        if (!(points + more <= static_cast<float>(kMostPoints))) {
            diag::warnOnce("roof snow: roofs needing more than 1048576 points of snow on a lot are left bare");
            break;
        }
        points += more;
        Primitive surface;
        if (roof.grid) {
            const auto around = roofsAround(roofs, *roof.grid, lowestLevel);
            compared += more * static_cast<float>(around.touching.size() + around.cutting.size());
            if (compared > kMostCompared) {
                diag::warnOnce("roof snow: a lot with this many roofs in one place leaves the rest bare");
                break;
            }
            surface = onStraightRoof(*roof.grid, around, noise);
        } else {
            surface = roof.diagonal ? onDiagonalRoof(*roof.diagonal, noise) : onRoundRoof(*roof.round, noise);
        }
        if (!surface.indices.empty()) {
            out.push_back({roof.level, std::move(surface)});
        }
    }
    return out;
}

} // namespace ts2::scene
