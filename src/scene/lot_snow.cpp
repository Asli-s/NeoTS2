#include "scene/lot_snow.hpp"

#include "content/lighting_state.hpp"
#include "diag/log.hpp"
#include "scene/curved_pool.hpp"
#include "scene/lot_scene.hpp"
#include "scene/lot_skirt.hpp"
#include "scene/season_look.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string_view>
#include <utility>

namespace ts2::scene {

namespace {

// Smooth noise about 0 from random slopes on a grid of whole tiles, two octaves added. The original's
// slopes follow its random numbers, so its bumps lie elsewhere.
class SnowNoise {
public:
    SnowNoise() {
        std::uint32_t state = 1;
        const auto random = [&] {
            state = state * 1103515245u + 12345u;
            return state >> 16 & 0x7FFF;
        };
        for (std::size_t i = 0; i < order_.size(); ++i) {
            order_[i] = static_cast<std::uint8_t>(i);
            const float angle = static_cast<float>(random()) / 32768.0f * 2 * std::numbers::pi_v<float>;
            slopes_[i] = {std::cos(angle), std::sin(angle)};
        }
        for (std::size_t i = order_.size() - 1; i > 0; --i) {
            std::swap(order_[i], order_[random() % (i + 1)]);
        }
    }

    float operator()(float x, float y) const { return octave(x, y) + 0.5f * octave(x * 2, y * 2); }

private:
    float octave(float x, float y) const {
        const float fx = std::floor(x), fy = std::floor(y);
        const int ix = static_cast<int>(fx), iy = static_cast<int>(fy);
        const float dx = x - fx, dy = y - fy;
        const auto slope = [&](int cx, int cy) {
            const auto& s = slopes_[order_[static_cast<std::size_t>((order_[static_cast<std::size_t>((ix + cx) & 255)] + ((iy + cy) & 255)) & 255)]];
            return s[0] * (dx - static_cast<float>(cx)) + s[1] * (dy - static_cast<float>(cy));
        };
        const auto ease = [](float t) { return t * t * (3 - 2 * t); };
        const float u = ease(dx), v = ease(dy);
        return std::lerp(std::lerp(slope(0, 0), slope(1, 0), u), std::lerp(slope(0, 1), slope(1, 1), u), v);
    }

    std::array<std::uint8_t, 256> order_{};
    std::array<std::array<float, 2>, 256> slopes_{};
};

using Point3 = std::array<float, 3>;

Point3 normalized(Point3 v) {
    const float length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    return length > 0 ? Point3{v[0] / length, v[1] / length, v[2] / length} : Point3{0, 0, 1};
}

// Deep snow's points, two to a tile each way and one past the last.
class DeepSnow {
public:
    explicit DeepSnow(const SnowPlaces& places)
        : places_(places), columns_(places.width * 2 + 1), rows_(places.height * 2 + 1), points_(static_cast<std::size_t>(columns_) * rows_),
          low_(points_.size(), false) {}

    Primitive build() {
        heap();
        lowerEdges();
        heapAlongWalls();
        auto cells = shownTriangles();
        smoothNormals();
        joinNormals();
        meetLand();
        Primitive p;
        p.positions.reserve(points_.size() * 3);
        for (std::size_t i = 0; i < points_.size(); ++i) {
            const auto& at = points_[i];
            p.positions.insert(p.positions.end(), at.begin(), at.end());
            p.normals.insert(p.normals.end(), normals_[i].begin(), normals_[i].end());
            p.uvs.insert(p.uvs.end(), {at[0], at[1]});
            p.lightUvs.insert(p.lightUvs.end(), {at[0] / static_cast<float>(places_.width), at[1] / static_cast<float>(places_.height)});
        }
        p.indices = std::move(cells);
        coverPoolCorners(p);
        cutAtWater(p);
        return p;
    }

private:
    std::size_t index(int x, int y) const { return static_cast<std::size_t>(y) * columns_ + static_cast<std::size_t>(x); }
    bool open(float x, float y) const { return places_.openToDeep(x, y); }
    float floorAt(const Point3& p) const { return places_.floorHeight(p[0], p[1]); }

    void heap() {
        constexpr float kDepth = 0.2f, kBumps = 0.2f;
        const SnowNoise noise;
        for (int y = 0; y < rows_; ++y) {
            for (int x = 0; x < columns_; ++x) {
                const float px = static_cast<float>(x) / 2, py = static_cast<float>(y) / 2;
                const bool edge = x == 0 || y == 0 || x == columns_ - 1 || y == rows_ - 1;
                const float over = edge ? 0.0f : kDepth + kBumps * noise(px, py);
                points_[index(x, y)] = {px, py, places_.floorHeight(px, py) + over};
            }
        }
    }

    // The lot's edge, and where snow in the open meets what is covered, go down to the floor. A corner
    // with one or three covered tiles around it is also rounded off.
    void lowerEdges() {
        constexpr float kBeside = 0.25f, kRounded = 0.5f;
        for (int y = 0; y < rows_; ++y) {
            for (int x = 0; x < columns_; ++x) {
                auto& at = points_[index(x, y)];
                const float px = at[0], py = at[1];
                bool lower = x == 0 || y == 0 || x == columns_ - 1 || y == rows_ - 1;
                if (!lower && x % 2 == 0 && y % 2 == 0) {
                    std::array<bool, 4> covered{};
                    constexpr std::array<std::array<float, 2>, 4> kAround{{{-1, -1}, {1, -1}, {1, 1}, {-1, 1}}};
                    for (std::size_t k = 0; k < 4; ++k) {
                        // A tile's two quarters that meet the corner lie on either side of its diagonal.
                        const auto [dx, dy] = kAround[k];
                        covered[k] = !open(px + dx * 0.3f, py + dy * 0.2f) || !open(px + dx * 0.2f, py + dy * 0.3f);
                    }
                    const auto count = std::count(covered.begin(), covered.end(), true);
                    lower = count > 0 && count < 4;
                    if (count == 1 || count == 3) {
                        const auto odd = static_cast<std::size_t>(std::find(covered.begin(), covered.end(), count == 1) - covered.begin());
                        const float back = 0.5f - kRounded * std::numbers::sqrt2_v<float> / 2;
                        at[0] += kAround[odd][0] * back;
                        at[1] += kAround[odd][1] * back;
                    }
                } else if (!lower && x % 2 == 0 && y % 2 != 0) {
                    lower = open(px - kBeside, py) != open(px + kBeside, py);
                } else if (!lower && x % 2 != 0 && y % 2 == 0) {
                    lower = open(px, py - kBeside) != open(px, py + kBeside);
                }
                if (lower) {
                    at[2] = places_.floorHeight(px, py);
                    low_[index(x, y)] = true;
                }
            }
        }
    }

    void heapAlongWalls() {
        constexpr float kAgainstWall = 0.2f;
        std::vector<bool> beside(points_.size(), false);
        for (const auto& w : places_.walls) {
            for (const float t : {0.0f, 0.5f, 1.0f}) {
                const float x = std::round(std::lerp(w[0], w[2], t) * 2), y = std::round(std::lerp(w[1], w[3], t) * 2);
                if (x >= 0 && y >= 0 && x < static_cast<float>(columns_) && y < static_cast<float>(rows_)) {
                    beside[index(static_cast<int>(x), static_cast<int>(y))] = true;
                }
            }
        }
        for (std::size_t i = 0; i < points_.size(); ++i) {
            if (beside[i] && !low_[i]) {
                points_[i][2] += kAgainstWall;
            }
        }
    }

    // Each half tile is two triangles, drawn in the open. Those left out for what is on the ground take
    // their corners down to the floor, so the snow beside them slopes away.
    std::vector<std::uint32_t> shownTriangles() {
        std::vector<std::uint32_t> shown;
        for (int y = 0; y + 1 < rows_; ++y) {
            for (int x = 0; x + 1 < columns_; ++x) {
                const std::uint32_t a = static_cast<std::uint32_t>(index(x, y)), b = a + 1, d = static_cast<std::uint32_t>(index(x, y + 1)), c = d + 1;
                const bool rising = (x + y) % 2 == 0;
                const std::array<std::array<std::uint32_t, 3>, 2> halves =
                    rising ? std::array<std::array<std::uint32_t, 3>, 2>{{{a, b, c}, {a, c, d}}} : std::array<std::array<std::uint32_t, 3>, 2>{{{a, b, d}, {b, c, d}}};
                for (const auto& half : halves) {
                    // The triangle's middle as laid out on the grid, whatever was rounded off.
                    float mx = 0, my = 0;
                    for (const std::uint32_t i : half) {
                        mx += static_cast<float>(i % static_cast<std::uint32_t>(columns_)) / 6;
                        my += static_cast<float>(i / static_cast<std::uint32_t>(columns_)) / 6;
                    }
                    const auto tx = static_cast<std::int32_t>(mx), ty = static_cast<std::int32_t>(my);
                    if (places_.locked(0, tx, ty) || places_.pool(mx, my) || places_.cleared(tx, ty) || places_.beach(mx, my)) {
                        for (const std::uint32_t i : half) {
                            points_[i][2] = floorAt(points_[i]);
                        }
                    } else if (open(mx, my)) {
                        shown.insert(shown.end(), half.begin(), half.end());
                    }
                }
            }
        }
        return shown;
    }

    // The ground outside a curved pool corner's quarter circle, which no half tile fits, is covered by
    // a fan from the block's outer corner, just over the ground.
    void coverPoolCorners(Primitive& p) const {
        constexpr int kSteps = 24;
        constexpr float kOver = 0.01f;
        for (const auto& corner : places_.curvedPools) {
            const auto c = curvedpool::centre(corner), outer = curvedpool::outerCorner(corner);
            const float left = std::min(c[0], outer[0]), low = std::min(c[1], outer[1]);
            if (left < 0 || low < 0 || std::max(c[0], outer[0]) > static_cast<float>(places_.width) ||
                std::max(c[1], outer[1]) > static_cast<float>(places_.height) || !open(c[0], c[1])) {
                continue;
            }
            const auto at = [&](float x, float y) { return static_cast<std::uint32_t>(index(static_cast<int>(std::lround(x * 2)), static_cast<int>(std::lround(y * 2)))); };
            const float start = std::numbers::pi_v<float> / 4 * static_cast<float>(corner.direction + 2);
            const auto onCircle = [&](int step) {
                const float angle = start - std::numbers::pi_v<float> / 2 * static_cast<float>(step) / kSteps;
                return std::array{c[0] + curvedpool::kRadius * std::cos(angle), c[1] + curvedpool::kRadius * std::sin(angle)};
            };
            const auto first = onCircle(0), end = onCircle(kSteps);
            const std::uint32_t tip = at(outer[0], outer[1]);
            std::uint32_t before = at(first[0], first[1]);
            for (int step = 1; step < kSteps; ++step) {
                const auto [x, y] = onCircle(step);
                const auto next = static_cast<std::uint32_t>(p.positions.size() / 3);
                p.positions.insert(p.positions.end(), {x, y, places_.floorHeight(x, y) + kOver});
                p.normals.insert(p.normals.end(), {0, 0, 1});
                p.uvs.insert(p.uvs.end(), {x, y});
                p.lightUvs.insert(p.lightUvs.end(), {x / static_cast<float>(places_.width), y / static_cast<float>(places_.height)});
                p.indices.insert(p.indices.end(), {tip, before, next});
                before = next;
            }
            p.indices.insert(p.indices.end(), {tip, before, at(end[0], end[1])});
        }
    }

    // Takes away what lies below a pond's surface, along the waterline.
    void cutAtWater(Primitive& p) const {
        if (!places_.wet || !places_.waterHeight) {
            return;
        }
        std::vector<std::uint32_t> kept;
        kept.reserve(p.indices.size());
        for (std::size_t t = 0; t + 2 < p.indices.size(); t += 3) {
            const std::array<std::uint32_t, 3> corners{p.indices[t], p.indices[t + 1], p.indices[t + 2]};
            float mx = 0, my = 0;
            for (const std::uint32_t i : corners) {
                mx += p.positions[i * 3] / 3;
                my += p.positions[i * 3 + 1] / 3;
            }
            std::array<float, 3> above{1, 1, 1};
            if (places_.wet(static_cast<std::int32_t>(mx), static_cast<std::int32_t>(my))) {
                for (std::size_t k = 0; k < 3; ++k) {
                    const float* at = &p.positions[corners[k] * 3];
                    if (const auto water = places_.waterHeight(at[0], at[1])) {
                        above[k] = at[2] - *water;
                    }
                }
            }
            // What stays has up to four corners, new ones where a side meets the water.
            std::array<std::uint32_t, 4> shape{};
            std::size_t count = 0;
            for (std::size_t k = 0; k < 3; ++k) {
                const std::size_t next = (k + 1) % 3;
                if (above[k] > 0) {
                    shape[count++] = corners[k];
                }
                if ((above[k] > 0) != (above[next] > 0)) {
                    shape[count++] = pointBetween(p, corners[k], corners[next], above[k] / (above[k] - above[next]));
                }
            }
            for (std::size_t k = 2; k < count; ++k) {
                kept.insert(kept.end(), {shape[0], shape[k - 1], shape[k]});
            }
        }
        p.indices = std::move(kept);
    }

    static std::uint32_t pointBetween(Primitive& p, std::uint32_t from, std::uint32_t to, float part) {
        const auto added = static_cast<std::uint32_t>(p.positions.size() / 3);
        const auto add = [&](std::vector<float>& values, std::size_t each) {
            for (std::size_t k = 0; k < each; ++k) {
                values.push_back(std::lerp(values[from * each + k], values[to * each + k], part));
            }
        };
        add(p.positions, 3);
        add(p.normals, 3);
        add(p.uvs, 2);
        add(p.lightUvs, 2);
        return added;
    }

    void smoothNormals() {
        // The points on the lot's edge count as high as those beside them, so its slope isn't shaded.
        const auto at = [&](int x, int y) {
            Point3 p = points_[index(std::clamp(x, 0, columns_ - 1), std::clamp(y, 0, rows_ - 1))];
            const Point3& beside = points_[index(std::clamp(x, 1, columns_ - 2), std::clamp(y, 1, rows_ - 2))];
            p[2] = floorAt(p) + beside[2] - floorAt(beside);
            return p;
        };
        normals_.resize(points_.size());
        for (int y = 0; y < rows_; ++y) {
            for (int x = 0; x < columns_; ++x) {
                const Point3 left = at(x - 1, y), right = at(x + 1, y), below = at(x, y - 1), above = at(x, y + 1);
                const float across = std::max(right[0] - left[0], 0.1f), along = std::max(above[1] - below[1], 0.1f);
                normals_[index(x, y)] = normalized({(left[2] - right[2]) / across, (below[2] - above[2]) / along, 1});
            }
        }
        constexpr int kPasses = 5;
        for (int pass = 0; pass < kPasses; ++pass) {
            auto smoothed = normals_;
            for (int y = 0; y < rows_; ++y) {
                for (int x = 0; x < columns_; ++x) {
                    Point3 sum = normals_[index(x, y)];
                    for (const auto& [dx, dy] : {std::pair{-1, 0}, std::pair{1, 0}, std::pair{0, -1}, std::pair{0, 1}}) {
                        const int nx = x + dx, ny = y + dy;
                        if (nx >= 0 && ny >= 0 && nx < columns_ && ny < rows_) {
                            for (std::size_t k = 0; k < 3; ++k) {
                                sum[k] += normals_[index(nx, ny)][k];
                            }
                        }
                    }
                    smoothed[index(x, y)] = normalized(sum);
                }
            }
            normals_ = std::move(smoothed);
        }
    }

    // Over the last tiles the normals turn into those the land around goes on with.
    void joinNormals() {
        constexpr float kTiles = 3;
        for (int y = 0; y < rows_; ++y) {
            for (int x = 0; x < columns_; ++x) {
                const float in = static_cast<float>(std::min({x, y, columns_ - 1 - x, rows_ - 1 - y})) / 2 / kTiles;
                if (in >= 1) {
                    continue;
                }
                const float px = static_cast<float>(x) / 2, py = static_cast<float>(y) / 2;
                const float left = std::max(px - 0.5f, 0.0f), right = std::min(px + 0.5f, static_cast<float>(places_.width));
                const float below = std::max(py - 0.5f, 0.0f), above = std::min(py + 0.5f, static_cast<float>(places_.height));
                const Point3 land = places_.landNormal ? normalized(places_.landNormal(px, py)) : normalized({(places_.floorHeight(left, py) - places_.floorHeight(right, py)) / (right - left),
                                                 (places_.floorHeight(px, below) - places_.floorHeight(px, above)) / (above - below), 1});
                Point3& n = normals_[index(x, y)];
                n = normalized({std::lerp(land[0], n[0], in), std::lerp(land[1], n[1], in), std::lerp(land[2], n[2], in)});
            }
        }
    }

    // The ground on and around the lot is drawn a little below its floors, so the snow's edge goes down to it.
    void meetLand() {
        for (int y = 0; y < rows_; ++y) {
            for (int x = 0; x < columns_; ++x) {
                if (x == 0 || y == 0 || x == columns_ - 1 || y == rows_ - 1) {
                    auto& at = points_[index(x, y)];
                    if (!places_.landNormal) {
                        at[2] -= kGroundDrop;
                        continue;
                    }
                    // A neighbor's snow lies a little over the land past its lot, following its slope, or
                    // the neighbor's bare ground would show along the edge.
                    constexpr float kPast = 0.1f;
                    const float dx = x == 0 ? -kPast : x == columns_ - 1 ? kPast : 0.0f, dy = y == 0 ? -kPast : y == rows_ - 1 ? kPast : 0.0f;
                    const auto land = places_.landNormal(at[0], at[1]);
                    at[0] += dx;
                    at[1] += dy;
                    at[2] -= (land[0] * dx + land[1] * dy) / std::max(land[2], 0.1f);
                }
            }
        }
    }

    const SnowPlaces& places_;
    int columns_, rows_;
    std::vector<Point3> points_, normals_;
    std::vector<bool> low_;
};

} // namespace

namespace {

// Whether a point lies in the tiles of a curved pool corner under the open sky.
bool besideCurvedPool(const SnowPlaces& places, float x, float y) {
    return std::ranges::any_of(places.curvedPools, [&](const auto& corner) {
        const auto c = curvedpool::centre(corner);
        return std::abs(x - static_cast<float>(corner.x)) < 1 && std::abs(y - static_cast<float>(corner.y)) < 1 && places.open(0, c[0], c[1]);
    });
}

} // namespace

std::vector<ThinSnow> thinSnow(const Scene& scene, const SnowPlaces& places) {
    std::vector<ThinSnow> out;
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        const Instance& on = scene.instances[i];
        const bool terrain = on.name == "terrain", stage = on.name == "stage floors";
        if ((!terrain && !stage && on.name != "floors") || on.neighborHouse || on.imposterLot || on.mesh < 0 ||
            static_cast<std::size_t>(on.mesh) >= scene.meshes.size()) {
            continue;
        }
        const std::int32_t storey = terrain ? 0 : on.level - places.groundLevel;
        if (storey < 0) {
            continue;
        }
        ThinSnow plain{i, false, {}}, road{i, true, {}};
        const auto& primitives = scene.meshes[static_cast<std::size_t>(on.mesh)].primitives;
        for (std::size_t n = 0; n < primitives.size(); ++n) {
            const Primitive& from = primitives[n];
            if (terrain && n > 0) {
                break;  // its paints lie on the same ground
            }
            const std::size_t points = from.positions.size() / 3;
            const bool indexed = !from.indices.empty(), lit = from.lightUvs.size() >= points * 2;
            const std::size_t corners = indexed ? from.indices.size() : points;
            for (std::size_t t = 0; t + 2 < corners; t += 3) {
                std::array<std::size_t, 3> v{};
                for (std::size_t k = 0; k < 3; ++k) {
                    v[k] = indexed ? from.indices[t + k] : t + k;
                }
                if (std::max({v[0], v[1], v[2]}) >= points) {
                    continue;
                }
                const float x = (from.positions[v[0] * 3] + from.positions[v[1] * 3] + from.positions[v[2] * 3]) / 3;
                const float y = (from.positions[v[0] * 3 + 1] + from.positions[v[1] * 3 + 1] + from.positions[v[2] * 3 + 1]) / 3;
                if (!(x >= 0 && y >= 0 && x < static_cast<float>(places.width) && y < static_cast<float>(places.height))) {
                    continue;
                }
                const auto tx = static_cast<std::int32_t>(x), ty = static_cast<std::int32_t>(y);
                const bool locked = storey == 0 && places.locked(0, tx, ty);
                if (!locked) {
                    // On the ground storey snow also lies under a roof that closes off no region, such as a
                    // porch's, and under a pond's water.
                    const bool quarterOnly = storey > 0 || stage;
                    // BUGFIX: the original leaves the ground outside a curved pool corner bare under the thin
                    // layer, though its deep snow covers it.
                    const bool beach = !quarterOnly && places.beach(x, y), noRoom = !quarterOnly && places.noRoom(x, y);
                    const bool ground = beach ? noRoom && places.wet(tx, ty) : noRoom || places.open(0, x, y) || (!quarterOnly && besideCurvedPool(places, x, y));
                    if (quarterOnly ? !places.open(storey, x, y) : !ground) {
                        continue;
                    }
                }
                Primitive& to = (locked ? road : plain).surface;
                for (const std::size_t corner : v) {
                    to.indices.push_back(static_cast<std::uint32_t>(to.positions.size() / 3));
                    to.positions.insert(to.positions.end(), from.positions.begin() + static_cast<std::ptrdiff_t>(corner * 3),
                                        from.positions.begin() + static_cast<std::ptrdiff_t>(corner * 3 + 3));
                    to.normals.insert(to.normals.end(), {0, 0, 1});
                    to.uvs.insert(to.uvs.end(), {0, 0});
                    const auto at = from.lightUvs.begin() + static_cast<std::ptrdiff_t>(lit ? corner * 2 : 0);
                    to.lightUvs.insert(to.lightUvs.end(), {lit ? at[0] : 0.0f, lit ? at[1] : 0.0f});
                }
            }
        }
        for (ThinSnow* made : {&plain, &road}) {
            if (!made->surface.indices.empty()) {
                out.push_back(std::move(*made));
            }
        }
    }
    return out;
}

Primitive deepSnow(const SnowPlaces& places) {
    constexpr std::int32_t kMostTiles = 256;
    if (places.width < 1 || places.height < 1) {
        return {};
    }
    if (places.width > kMostTiles || places.height > kMostTiles) {
        diag::warnOnce("snow: a lot larger than 256 tiles gets no deep snow");
        return {};
    }
    return DeepSnow(places).build();
}

std::array<float, 3> snowTint(SnowCover::Kind kind, bool night, bool neighborhood) {
    using Kind = SnowCover::Kind;
    std::array<float, 3> tint{1, 1, 1};
    if (kind == Kind::Deep) {
        tint = night ? std::array{0.35f, 0.35f, 1.0f} : std::array{1.1f, 1.1f, 1.175f};
    } else if (kind == Kind::DeepRoof && night) {
        tint = {0.47f, 0.47f, 1.2f};
    } else if (kind == Kind::Roof) {
        tint = {0.25f, 0.25f, 0.35f};
    } else if (kind == Kind::Object) {
        tint = !night ? std::array{0.9f, 0.9f, 1.0f} : neighborhood ? std::array{2.0f, 2.0f, 4.0f} : std::array{1.3f, 1.3f, 5.1f};
    }
    return night && content::realisticNights() ? content::realisticNightColor(tint) : tint;
}

float snowLeastSun(SnowCover::Kind kind, bool night) {
    constexpr float kRealisticNight = 0.5f;
    return kind == SnowCover::Kind::DeepRoof && night && content::realisticNights() ? kRealisticNight : 0.0f;
}

namespace {

// A roof's thin layer, for some snow only.
SnowCover roofCover(const SnowState& state, const SnowImages& images) {
    constexpr float kTiles = 6;
    SnowCover cover;
    if (state.level == 1 && !state.hail && images.roof >= 0) {
        cover = {SnowCover::Kind::Roof, state.night, {images.roof, images.roof}, {kTiles, kTiles}};
    }
    return cover;
}

// The thin layer over the ground, none when nothing lies or its pictures are missing.
SnowCover thinCover(const SnowState& state, const SnowImages& images) {
    SnowCover thin;
    if (state.level > 0 && (state.hail ? images.hail >= 0 : images.first >= 0 && images.second >= 0)) {
        thin.kind = SnowCover::Kind::Over;
        thin.night = state.night;
        thin.images = state.hail ? std::array{images.hail, images.hail} : std::array{images.second, images.first};
        thin.tiles = state.hail ? std::array{4.0f, 3.0f} : std::array{23.0f, 17.0f};
    }
    return thin;
}

// Hail is never deep.
bool liesDeep(const SnowState& state, const SnowImages& images) { return state.level > 1 && !state.hail && images.bump >= 0; }

} // namespace

std::vector<std::size_t> snowOnRoofs(Scene& scene, const SnowState& state, const SnowImages& images) {
    const SnowCover cover = roofCover(state, images);
    std::vector<std::size_t> changed;
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        Instance& instance = scene.instances[i];
        if (instance.part == Part::Roof && instance.name == "roof" && !instance.neighborHouse && !instance.imposterLot && instance.snow != cover) {
            instance.snow = cover;
            changed.push_back(i);
        }
    }
    return changed;
}

SnowCover objectSnow(const SnowImages& images, bool lies) {
    SnowCover cover;
    if (lies && images.noise >= 0) {
        cover.kind = SnowCover::Kind::Object;
        cover.images = {images.noise, images.noise};
    }
    return cover;
}

std::vector<std::size_t> snowOnProps(Scene& scene, std::size_t first, std::size_t count, const SnowState& state, const SnowImages& images) {
    const SnowCover snow = objectSnow(images, state.level > 0 && !state.hail);
    std::vector<std::size_t> changed;
    for (std::size_t i = first; i < scene.instances.size() && i - first < count; ++i) {
        Instance& instance = scene.instances[i];
        if (!instance.ground || !instance.litOutdoors) {
            continue;
        }
        const SnowCover cover = withoutSeason(instance.name) == instance.name ? snow : SnowCover{};
        if (instance.snow != cover) {
            instance.snow = cover;
            changed.push_back(i);
        }
    }
    return changed;
}

std::vector<std::size_t> snowAroundLot(Scene& scene, const SnowState& state, const SnowImages& images) {
    const SnowCover thin = thinCover(state, images);
    const bool lies = thin.kind != SnowCover::Kind::None, deep = lies && liesDeep(state, images);
    SnowCover ground = thin, road = thin;
    if (deep) {
        ground = {SnowCover::Kind::Deep, state.night, {images.bump, images.bump}};
    }
    if (lies) {
        road.kind = SnowCover::Kind::Road;
        road.firstOnly = true;  // as on the lot's own roads
    }
    // The straight roads have snowy textures of their own for snow, not hail.
    const int roads = state.hail ? 0 : state.level;
    const bool snowyRoads = std::any_of(scene.instances.begin(), scene.instances.end(), [&](const Instance& i) { return i.skirtRoad && i.roadSnow == roads; });
    std::vector<std::size_t> changed;
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        Instance& instance = scene.instances[i];
        if ((instance.part != Part::Skirt && instance.skirtSand == 0) || instance.name == kLotSeaName || instance.name == kLotSeaDepthName) {
            continue;
        }
        bool hidden = instance.hidden;
        SnowCover cover;
        if (instance.skirtSand != 0) {
            hidden = deep;  // deep snow lies over the sand too
        } else {
            cover = instance.skirtRoad ? road : ground;
            if (instance.roadSnow >= 0) {
                hidden = instance.roadSnow != (snowyRoads ? roads : 0);
            }
        }
        if (instance.snow != cover || instance.hidden != hidden) {
            instance.snow = cover;
            instance.hidden = hidden;
            changed.push_back(i);
        }
    }
    return changed;
}

std::vector<std::size_t> snowOnNeighbors(Scene& scene, const SnowState& state, const SnowImages& images) {
    SnowCover thin = thinCover(state, images), ground = thin;
    if (thin.kind != SnowCover::Kind::None) {
        thin.kind = SnowCover::Kind::Alone;
        thin.landLight = ground.landLight = true;
    }
    // A rug on the street, whose own snow is under it.
    SnowCover rug = thinCover(state, images);
    if (rug.kind != SnowCover::Kind::None) {
        rug.firstOnly = rug.landLight = true;
    }
    SnowCover deep, deepRoof;
    if (liesDeep(state, images)) {
        deep = {SnowCover::Kind::Deep, state.night, {images.bump, images.bump}};
        deep.landLight = true;
        ground = deep;
        deepRoof = {SnowCover::Kind::DeepRoof, state.night, {images.bump, images.bump}};
    }
    const SnowCover object = objectSnow(images, state.level > 0 && !state.hail), roof = roofCover(state, images);
    std::vector<std::size_t> changed;
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        Instance& instance = scene.instances[i];
        const NeighborSnow kind = instance.neighborSnow;
        if (kind == NeighborSnow::None) {
            continue;
        }
        const SnowCover& cover = kind == NeighborSnow::Object ? (instance.objectType == kRugType ? rug : object)
                                 : kind == NeighborSnow::Roof ? roof
                                 : kind == NeighborSnow::Ground ? ground
                                 : kind == NeighborSnow::Thin ? thin
                                 : kind == NeighborSnow::Deep ? deep
                                                              : deepRoof;
        const bool hidden = kind >= NeighborSnow::Thin && cover.kind == SnowCover::Kind::None;
        if (instance.snow != cover || instance.hidden != hidden) {
            instance.snow = cover;
            instance.hidden = hidden;
            changed.push_back(i);
        }
    }
    return changed;
}

} // namespace ts2::scene
