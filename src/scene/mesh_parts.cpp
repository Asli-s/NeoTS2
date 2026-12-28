#include "scene/mesh_parts.hpp"

#include "formats/oklab.hpp"
#include "scene/part_pictures.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <numeric>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace ts2::scene {

namespace {

using Vec2 = std::array<float, 2>;
using Vec3 = std::array<float, 3>;
using Colour = std::array<float, 3>;  // CIE Lab

constexpr std::uint32_t kNone = std::numeric_limits<std::uint32_t>::max();

// Limits against broken files.
constexpr std::uint32_t kLargestTexture = 4096;
constexpr std::size_t kMostTriangles = 400000;
constexpr float kFarthest = 200, kFarthestUv = 10000;  // metres and texture repeats from the origin
constexpr std::size_t kMostCoarseVisits = 20000000, kMostVisits = 100000000;
constexpr std::size_t kMostSeams = 1000000;

constexpr float kSamePoint = 3e-4f;        // metres
constexpr float kSameUv = 5e-4f;           // texture repeats
constexpr std::uint32_t kCoarseSide = 512;
constexpr float kSharedShare = 0.03f;
constexpr float kChartColour = 20, kSeamColour = 10, kEqualColour = 20, kDetailColour = 18, kSmallColour = 15, kLeafColour = 12;
constexpr float kSeamGap = 0.004f, kSeamShare = 0.25f;  // metres, and of a piece's open border
constexpr float kEqualSize = 0.04f;
constexpr float kSmallShare = 0.02f, kTinyShare = 0.0008f;  // of the object's area
constexpr std::uint32_t kReach = 8;        // texels

class Unions {
public:
    explicit Unions(std::size_t count) : parent_(count) { std::iota(parent_.begin(), parent_.end(), 0u); }
    std::uint32_t find(std::uint32_t i) {
        while (parent_[i] != i) {
            i = parent_[i] = parent_[parent_[i]];
        }
        return i;
    }
    void join(std::uint32_t a, std::uint32_t b) {
        a = find(a);
        b = find(b);
        parent_[std::max(a, b)] = std::min(a, b);
    }
    std::vector<std::uint32_t> numbers(std::uint32_t& count) {
        std::vector<std::uint32_t> out(parent_.size());
        count = 0;
        for (std::uint32_t i = 0; i < parent_.size(); ++i) {
            const std::uint32_t root = find(i);
            out[i] = root == i ? count++ : out[root];
        }
        return out;
    }

private:
    std::vector<std::uint32_t> parent_;
};

std::vector<std::uint32_t> numbered(const std::vector<std::uint64_t>& keys) {
    std::unordered_map<std::uint64_t, std::uint32_t> known;
    known.reserve(keys.size());
    std::vector<std::uint32_t> out(keys.size());
    for (std::size_t i = 0; i < keys.size(); ++i) {
        out[i] = known.try_emplace(keys[i], static_cast<std::uint32_t>(known.size())).first->second;
    }
    return out;
}

Vec3 operator-(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
float length(const Vec3& a) { return std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); }

// A corner is a triangle's number times 3 plus 0 to 2.
struct Triangles {
    struct Source {
        std::uint32_t mesh, primitive, triangle;
    };
    std::vector<Source> source;
    std::vector<std::uint32_t> shape;
    std::vector<float> area;
    std::vector<Vec3> at;
    std::vector<Vec2> uv;

    std::size_t size() const { return source.size(); }
};

void addPrimitive(Triangles& out, const PlacedMesh& placed, std::uint32_t mesh, std::uint32_t number, std::uint32_t shape) {
    const Primitive& p = placed.mesh->primitives[number];
    const std::size_t points = p.positions.size() / 3;
    const bool hasUvs = p.uvs.size() / 2 >= points;
    for (std::size_t t = 0; t < p.indices.size() / 3 && out.size() < kMostTriangles; ++t) {
        std::array<Vec3, 3> at{};
        std::array<Vec2, 3> uv{};
        bool usable = true;
        for (std::size_t k = 0; k < 3 && usable; ++k) {
            const std::size_t i = p.indices[t * 3 + k];
            usable = i < points;
            if (usable) {
                at[k] = {p.positions[i * 3], p.positions[i * 3 + 1], p.positions[i * 3 + 2]};
                placed.place.apply(at[k].data(), true);
                usable = std::ranges::all_of(at[k], [](float v) { return std::fabs(v) <= kFarthest; });
                uv[k] = hasUvs ? Vec2{p.uvs[i * 2], p.uvs[i * 2 + 1]} : Vec2{};
                usable = usable && std::ranges::all_of(uv[k], [](float v) { return std::fabs(v) <= kFarthestUv; });
            }
        }
        if (!usable) {
            continue;
        }
        const Vec3 a = at[1] - at[0], b = at[2] - at[0];
        out.area.push_back(length({a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}) / 2);
        out.source.push_back({mesh, number, static_cast<std::uint32_t>(t)});
        out.shape.push_back(shape);
        out.at.insert(out.at.end(), at.begin(), at.end());
        out.uv.insert(out.uv.end(), uv.begin(), uv.end());
    }
}

Triangles trianglesOf(std::span<const PlacedMesh> meshes, const PartTexture& texture) {
    std::vector<std::pair<std::uint32_t, std::uint32_t>> primitives;
    std::vector<std::uint64_t> shapes;
    for (std::uint32_t m = 0; m < meshes.size(); ++m) {
        const std::size_t count = meshes[m].mesh != nullptr ? meshes[m].mesh->primitives.size() : 0;
        for (std::uint32_t i = 0; i < count; ++i) {
            const std::string& group = meshes[m].mesh->primitives[i].group;
            if (group == texture.subset || std::ranges::find(texture.alsoOn, group) != texture.alsoOn.end()) {
                primitives.emplace_back(m, i);
                shapes.push_back(std::uint64_t{m} << 32 | static_cast<std::uint32_t>(meshes[m].mesh->primitives[i].shape));
            }
        }
    }
    const auto numbers = numbered(shapes);
    Triangles out;
    for (std::size_t i = 0; i < primitives.size(); ++i) {
        addPrimitive(out, meshes[primitives[i].first], primitives[i].first, primitives[i].second, numbers[i]);
    }
    return out;
}

std::vector<std::uint32_t> placesOf(const std::vector<Vec3>& at) {
    constexpr int kBits = 21;
    constexpr std::int64_t kMiddle = std::int64_t{1} << (kBits - 1);
    const auto cell = [](float v) { return static_cast<std::int64_t>(std::floor(v / kSamePoint)) + kMiddle; };
    const auto key = [](std::int64_t x, std::int64_t y, std::int64_t z) { return static_cast<std::uint64_t>(x << (2 * kBits) | y << kBits | z); };
    std::unordered_map<std::uint64_t, std::uint32_t> cells;
    cells.reserve(at.size());
    std::vector<std::uint32_t> cellOf(at.size()), first;
    for (std::size_t i = 0; i < at.size(); ++i) {
        const auto [known, added] = cells.try_emplace(key(cell(at[i][0]), cell(at[i][1]), cell(at[i][2])), static_cast<std::uint32_t>(first.size()));
        cellOf[i] = known->second;
        if (added) {
            first.push_back(static_cast<std::uint32_t>(i));
        }
    }
    Unions same(first.size());
    for (std::uint32_t c = 0; c < first.size(); ++c) {
        const Vec3& p = at[first[c]];
        // Half of the 26 cells around, as each pair is met from one side only.
        for (int n = 14; n < 27; ++n) {
            const auto next = cells.find(key(cell(p[0]) + n / 9 - 1, cell(p[1]) + n / 3 % 3 - 1, cell(p[2]) + n % 3 - 1));
            if (next != cells.end() && length(at[first[next->second]] - p) <= kSamePoint) {
                same.join(c, next->second);
            }
        }
    }
    std::uint32_t count = 0;
    const auto numbers = same.numbers(count);
    for (std::uint32_t& c : cellOf) {
        c = numbers[c];
    }
    return cellOf;
}

struct Pieces {
    std::vector<std::uint32_t> place;
    std::vector<std::uint32_t> point;
    std::vector<std::uint32_t> piece, chart;
    std::uint32_t pieces = 0, charts = 0;
};

std::vector<std::uint32_t> chartsOf(const Triangles& t, const std::vector<std::uint32_t>& point, std::uint32_t& count) {
    std::vector<std::uint32_t> order(point.size());
    std::iota(order.begin(), order.end(), 0u);
    std::ranges::sort(order, [&](std::uint32_t a, std::uint32_t b) { return std::tie(point[a], t.uv[a]) < std::tie(point[b], t.uv[b]); });
    Unions corners(point.size());
    constexpr std::size_t kLookAhead = 8;
    for (std::size_t i = 0; i < order.size(); ++i) {
        for (std::size_t j = i + 1; j < std::min(order.size(), i + 1 + kLookAhead) && point[order[j]] == point[order[i]]; ++j) {
            const Vec2 &a = t.uv[order[i]], &b = t.uv[order[j]];
            if (std::fabs(a[0] - b[0]) <= kSameUv && std::fabs(a[1] - b[1]) <= kSameUv) {
                corners.join(order[i], order[j]);
            }
        }
    }
    for (std::uint32_t c = 0; c + 2 < point.size(); c += 3) {
        corners.join(c, c + 1);
        corners.join(c, c + 2);
    }
    const auto numbers = corners.numbers(count);
    std::vector<std::uint32_t> out(t.size());
    for (std::size_t i = 0; i < out.size(); ++i) {
        out[i] = numbers[i * 3];
    }
    return out;
}

Pieces piecesOf(const Triangles& t) {
    Pieces out;
    out.place = placesOf(t.at);
    std::vector<std::uint64_t> keys(out.place.size());
    for (std::size_t i = 0; i < keys.size(); ++i) {
        keys[i] = std::uint64_t{t.shape[i / 3]} << 32 | out.place[i];
    }
    out.point = numbered(keys);
    const std::uint32_t points = out.point.empty() ? 0 : *std::ranges::max_element(out.point) + 1;
    Unions joined(points);
    for (std::size_t c = 0; c + 2 < out.point.size(); c += 3) {
        joined.join(out.point[c], out.point[c + 1]);
        joined.join(out.point[c], out.point[c + 2]);
    }
    const auto numbers = joined.numbers(out.pieces);
    out.piece.resize(t.size());
    for (std::size_t i = 0; i < t.size(); ++i) {
        out.piece[i] = numbers[out.point[i * 3]];
    }
    out.chart = chartsOf(t, out.point, out.charts);
    return out;
}

std::uint32_t wrapped(std::int64_t at, std::uint32_t size) {
    const std::int64_t rest = at % size;
    return static_cast<std::uint32_t>(rest < 0 ? rest + size : rest);
}

std::uint32_t texelAt(float u, float v, std::uint32_t width, std::uint32_t height) {
    const auto x = static_cast<std::int64_t>(std::floor(u * static_cast<float>(width)));
    const auto y = static_cast<std::int64_t>(std::floor(v * static_cast<float>(height)));
    return wrapped(y, height) * width + wrapped(x, width);
}

struct Covered {
    std::size_t texels = 0;
    std::size_t work = 1;
};

template <class Visit>
Covered eachTexel(const Triangles& triangles, std::size_t t, std::uint32_t width, std::uint32_t height, Visit visit) {
    constexpr float kEdge = 1e-3f;  // texels
    constexpr float kMostRepeats = 2, kLongestStrip = 64;
    std::array<Vec2, 3> p{triangles.uv[t * 3], triangles.uv[t * 3 + 1], triangles.uv[t * 3 + 2]};
    std::array<float, 2> span{};
    for (std::size_t axis = 0; axis < 2; ++axis) {
        const float low = std::min({p[0][axis], p[1][axis], p[2][axis]}), high = std::max({p[0][axis], p[1][axis], p[2][axis]});
        span[axis] = high - low;
        for (Vec2& at : p) {
            at[axis] = (at[axis] - std::floor(low)) * static_cast<float>(axis == 0 ? width : height);
        }
    }
    if ((span[0] > kMostRepeats && span[1] > kMostRepeats) || std::max(span[0], span[1]) > kLongestStrip) {
        for (std::uint32_t i = 0; i < width * height; ++i) {
            visit(i);
        }
        const std::size_t all = std::size_t{width} * height;
        return {all, all};
    }
    Covered covered;
    const float top = std::min({p[0][1], p[1][1], p[2][1]}), bottom = std::max({p[0][1], p[1][1], p[2][1]});
    for (auto y = static_cast<std::int64_t>(std::ceil(top - 0.5f)); static_cast<float>(y) + 0.5f <= bottom; ++y) {
        ++covered.work;
        const float middle = static_cast<float>(y) + 0.5f;
        float left = std::numeric_limits<float>::max(), right = -left;
        for (std::size_t k = 0; k < 3; ++k) {
            const Vec2 &a = p[k], &b = p[(k + 1) % 3];
            if (a[1] != b[1] && middle >= std::min(a[1], b[1]) && middle <= std::max(a[1], b[1])) {
                const float x = a[0] + (b[0] - a[0]) * (middle - a[1]) / (b[1] - a[1]);
                left = std::min(left, x);
                right = std::max(right, x);
            }
        }
        if (left > right) {
            continue;
        }
        const auto first = static_cast<std::int64_t>(std::ceil(left - 0.5f - kEdge));
        const auto last = std::min(static_cast<std::int64_t>(std::floor(right - 0.5f + kEdge)), first + width - 1);
        const std::uint32_t row = wrapped(y, height) * width;
        std::uint32_t column = wrapped(first, width);
        for (std::int64_t x = first; x <= last; ++x) {
            visit(row + column);
            column = column + 1 == width ? 0 : column + 1;
            ++covered.texels;
        }
    }
    covered.work += covered.texels;
    return covered;
}

Colour labOf(const std::array<float, 3>& rgb) {
    std::array<float, 3> c{};
    for (std::size_t i = 0; i < 3; ++i) {
        c[i] = oklab::linearFromSrgb(rgb[i] / 255);
    }
    const auto f = [](float v) { return v > 0.008856f ? std::cbrt(v) : 7.787f * v + 16.0f / 116; };
    const float x = f((0.4124f * c[0] + 0.3576f * c[1] + 0.1805f * c[2]) / 0.9505f);
    const float y = f(0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2]);
    const float z = f((0.0193f * c[0] + 0.1192f * c[1] + 0.9505f * c[2]) / 1.089f);
    return {116 * y - 16, 500 * (x - y), 200 * (y - z)};
}

// Lightness counts little, so that a shaded side stays with the rest.
float apart(const Colour& a, const Colour& b) {
    return std::hypot(a[1] - b[1], a[2] - b[2]) + 0.35f * std::fabs(a[0] - b[0]);
}

Colour mixed(const Colour& a, float weightA, const Colour& b, float weightB) {
    const float all = std::max(weightA + weightB, 1e-9f);
    return {(a[0] * weightA + b[0] * weightB) / all, (a[1] * weightA + b[1] * weightB) / all, (a[2] * weightA + b[2] * weightB) / all};
}

struct Members {
    std::vector<std::uint32_t> starts, list;
    std::span<const std::uint32_t> of(std::uint32_t set) const { return std::span(list).subspan(starts[set], starts[set + 1] - starts[set]); }
};

Members membersOf(const std::vector<std::uint32_t>& sets, std::uint32_t count) {
    Members out{std::vector<std::uint32_t>(std::size_t{count} + 1), std::vector<std::uint32_t>(sets.size())};
    for (const std::uint32_t s : sets) {
        ++out.starts[s + 1];
    }
    std::partial_sum(out.starts.begin(), out.starts.end(), out.starts.begin());
    std::vector<std::uint32_t> next = out.starts;
    for (std::uint32_t i = 0; i < sets.size(); ++i) {
        out.list[next[sets[i]]++] = i;
    }
    return out;
}

struct Chart {
    std::vector<std::uint32_t> texels;
    float weight = 0;
    std::uint32_t copyOf = kNone;
    Colour colour{};
    float holes = 0;
};

struct CoarseTexture {
    const Image& image;
    const std::vector<bool>& hole;
    std::uint32_t width = std::min(image.width, kCoarseSide), height = std::min(image.height, kCoarseSide);

    std::size_t fine(std::uint32_t texel) const {
        const std::uint32_t x = (texel % width * 2 + 1) * image.width / (width * 2), y = (texel / width * 2 + 1) * image.height / (height * 2);
        return std::size_t{y} * image.width + x;
    }
};

void readTexels(Chart& chart, const CoarseTexture& texture) {
    std::array<float, 3> sum{}, seen{};
    std::size_t solid = 0;
    for (const std::uint32_t texel : chart.texels) {
        const std::size_t at = texture.fine(texel);
        const bool shows = texture.hole.empty() || !texture.hole[at];
        solid += shows;
        for (std::size_t k = 0; k < 3; ++k) {
            const float v = texture.image.rgba[at * 4 + k];
            sum[k] += v;
            seen[k] += shows ? v : 0.0f;
        }
    }
    const auto count = static_cast<float>(std::max<std::size_t>(solid > 0 ? solid : chart.texels.size(), 1));
    const auto& used = solid > 0 ? seen : sum;
    chart.colour = labOf({used[0] / count, used[1] / count, used[2] / count});
    chart.weight = static_cast<float>(chart.texels.size());
    chart.holes = 1 - static_cast<float>(solid) / static_cast<float>(std::max<std::size_t>(chart.texels.size(), 1));
}

class ChartCopies {
public:
    explicit ChartCopies(const Triangles& triangles) : triangles_(triangles) {}
    std::uint32_t find(std::uint32_t chart, std::span<const std::uint32_t> of) {
        std::uint64_t hash = 14695981039346656037u;
        for (const std::uint32_t t : of) {
            for (std::size_t k = 0; k < 6; ++k) {
                hash = (hash ^ std::bit_cast<std::uint32_t>(triangles_.uv[t * std::size_t{3} + k / 2][k % 2])) * 1099511628211u;
            }
        }
        const auto [known, added] = known_.try_emplace(hash, chart, of);
        const auto same = [&](std::uint32_t a, std::uint32_t b) {
            return std::equal(&triangles_.uv[a * std::size_t{3}], &triangles_.uv[a * std::size_t{3}] + 3, &triangles_.uv[b * std::size_t{3}]);
        };
        return !added && std::ranges::equal(known->second.second, of, same) ? known->second.first : kNone;
    }

private:
    const Triangles& triangles_;
    std::unordered_map<std::uint64_t, std::pair<std::uint32_t, std::span<const std::uint32_t>>> known_;
};

std::vector<Chart> readCharts(const Triangles& t, const Pieces& pieces, const CoarseTexture& texture) {
    std::vector<Chart> charts(pieces.charts);
    const Members members = membersOf(pieces.chart, pieces.charts);
    std::vector<std::uint32_t> seenBy(std::size_t{texture.width} * texture.height, kNone);
    std::size_t visits = 0;
    ChartCopies copies(t);
    for (std::uint32_t c = 0; c < charts.size(); ++c) {
        auto& texels = charts[c].texels;
        const auto triangles = members.of(c);
        if (const std::uint32_t first = copies.find(c, triangles); first != kNone) {
            charts[c] = {{}, charts[first].weight, first, charts[first].colour, charts[first].holes};
            continue;
        }
        const auto take = [&](std::uint32_t texel) {
            if (seenBy[texel] != c) {
                seenBy[texel] = c;
                texels.push_back(texel);
            }
        };
        for (std::size_t i = 0; i < triangles.size() && texels.size() < seenBy.size() && visits < kMostCoarseVisits; ++i) {
            visits += eachTexel(t, triangles[i], texture.width, texture.height, take).work;
        }
        if (texels.empty()) {
            const Vec2& uv = t.uv[std::size_t{triangles.front()} * 3];
            take(texelAt(uv[0], uv[1], texture.width, texture.height));
        }
        readTexels(charts[c], texture);
    }
    return charts;
}

void joinShared(const std::vector<Chart>& charts, std::size_t texels, Unions& joined) {
    constexpr std::size_t kLayers = 4;
    constexpr float kFewTexels = 8;
    std::vector<std::array<std::uint32_t, kLayers>> on(texels, {kNone, kNone, kNone, kNone});
    std::vector<std::uint32_t> order(charts.size()), shared(charts.size(), 0), met;
    std::iota(order.begin(), order.end(), 0u);
    std::ranges::stable_sort(order, [&](std::uint32_t a, std::uint32_t b) { return charts[a].texels.size() > charts[b].texels.size(); });
    for (const std::uint32_t c : order) {
        const auto& mine = charts[c].texels;
        if (charts[c].copyOf != kNone) {
            joined.join(c, charts[c].copyOf);
            continue;
        }
        met.clear();
        for (const std::uint32_t texel : mine) {
            for (const std::uint32_t other : on[texel]) {
                if (other == kNone) {
                    break;
                }
                const std::uint32_t root = joined.find(other);
                if (shared[root]++ == 0) {
                    met.push_back(root);
                }
            }
        }
        const float count = static_cast<float>(mine.size());
        const float limit = std::max(std::min(kFewTexels, count / 2), kSharedShare * count);
        for (const std::uint32_t root : met) {
            if (static_cast<float>(shared[root]) > limit) {
                joined.join(root, c);
            }
            shared[root] = 0;
        }
        const std::uint32_t root = joined.find(c);
        for (const std::uint32_t texel : mine) {
            for (std::uint32_t& other : on[texel]) {
                if (other == kNone) {
                    other = c;
                }
                if (joined.find(other) == root) {
                    break;
                }
            }
        }
    }
}

void joinTouching(const Pieces& pieces, const std::vector<Chart>& charts, Unions& joined) {
    std::vector<std::pair<std::uint32_t, std::uint32_t>> at(pieces.point.size());
    for (std::size_t i = 0; i < at.size(); ++i) {
        at[i] = {pieces.point[i], pieces.chart[i / 3]};
    }
    std::ranges::sort(at);
    at.erase(std::ranges::unique(at).begin(), at.end());
    constexpr std::size_t kLookAhead = 32;
    for (std::size_t i = 0; i < at.size(); ++i) {
        for (std::size_t j = i + 1; j < std::min(at.size(), i + 1 + kLookAhead) && at[j].first == at[i].first; ++j) {
            const std::uint32_t a = at[i].second, b = at[j].second;
            if (joined.find(a) != joined.find(b) && apart(charts[a].colour, charts[b].colour) < kChartColour) {
                joined.join(a, b);
            }
        }
    }
}

struct OpenEdge {
    Vec3 middle;
    float length;
    std::uint32_t piece;
};

std::vector<OpenEdge> openEdges(const Triangles& t, const Pieces& pieces) {
    std::vector<std::pair<std::uint64_t, std::uint32_t>> edges;
    edges.reserve(t.size() * 3);
    for (std::uint32_t c = 0; c < t.size() * 3; ++c) {
        const std::uint32_t a = pieces.place[c], b = pieces.place[c % 3 == 2 ? c - 2 : c + 1];
        edges.emplace_back(std::uint64_t{std::min(a, b)} << 32 | std::max(a, b), c);
    }
    std::ranges::sort(edges);
    std::vector<OpenEdge> out;
    for (std::size_t i = 0; i < edges.size(); ++i) {
        const bool open = (i == 0 || edges[i - 1].first != edges[i].first) && (i + 1 == edges.size() || edges[i + 1].first != edges[i].first);
        if (open) {
            const std::uint32_t c = edges[i].second;
            const Vec3 &a = t.at[c], &b = t.at[c % 3 == 2 ? c - 2 : c + 1];
            out.push_back({{(a[0] + b[0]) / 2, (a[1] + b[1]) / 2, (a[2] + b[2]) / 2}, length(a - b), pieces.piece[c / 3]});
        }
    }
    return out;
}

std::vector<std::pair<std::uint64_t, float>> seamsOf(const std::vector<OpenEdge>& edges, const std::vector<float>& border) {
    const auto cell = [](float v, int step) { return static_cast<std::uint64_t>(static_cast<std::int64_t>(std::floor(v / kSeamGap)) + step + (1 << 20)); };
    std::unordered_map<std::uint64_t, std::array<std::uint32_t, 8>> cells;
    for (std::uint32_t i = 0; i < edges.size(); ++i) {
        const Vec3& m = edges[i].middle;
        auto& list = cells.try_emplace(cell(m[0], 0) << 42 | cell(m[1], 0) << 21 | cell(m[2], 0), std::array{kNone, kNone, kNone, kNone, kNone, kNone, kNone, kNone}).first->second;
        if (const auto free = std::ranges::find(list, kNone); free != list.end()) {
            *free = i;
        }
    }
    std::unordered_map<std::uint64_t, float> along;
    std::vector<std::uint32_t> beside;
    for (const OpenEdge& e : edges) {
        beside.clear();
        for (int n = 0; n < 27; ++n) {
            const auto found = cells.find(cell(e.middle[0], n / 9 - 1) << 42 | cell(e.middle[1], n / 3 % 3 - 1) << 21 | cell(e.middle[2], n % 3 - 1));
            for (std::size_t k = 0; found != cells.end() && k < found->second.size() && found->second[k] != kNone; ++k) {
                const OpenEdge& other = edges[found->second[k]];
                if (other.piece != e.piece && length(other.middle - e.middle) <= kSeamGap && std::ranges::find(beside, other.piece) == beside.end()) {
                    beside.push_back(other.piece);
                }
            }
        }
        for (const std::uint32_t other : beside) {
            const std::uint64_t pair = std::uint64_t{e.piece} << 32 | other;
            if (along.size() < kMostSeams || along.contains(pair)) {
                along[pair] += e.length;
            }
        }
    }
    std::vector<std::pair<std::uint64_t, float>> out(along.begin(), along.end());
    std::ranges::sort(out);
    for (auto& [pair, run] : out) {
        run /= std::max(border[pair >> 32], 1e-9f);
    }
    return out;
}

void joinSeams(const Triangles& t, const Pieces& pieces, const std::vector<Chart>& charts, Unions& joined) {
    const auto edges = openEdges(t, pieces);
    std::vector<float> border(pieces.pieces, 0.0f), texels(pieces.pieces, 0.0f);
    for (const OpenEdge& e : edges) {
        border[e.piece] += e.length;
    }
    std::vector<Colour> colour(pieces.pieces);
    std::vector<std::uint32_t> largest(pieces.pieces, kNone), pieceOf(charts.size(), kNone);
    for (std::size_t i = 0; i < t.size(); ++i) {
        pieceOf[pieces.chart[i]] = pieces.piece[i];
    }
    for (std::uint32_t c = 0; c < charts.size(); ++c) {
        const std::uint32_t p = pieceOf[c];
        const float count = charts[c].weight;
        colour[p] = mixed(colour[p], texels[p], charts[c].colour, count);
        texels[p] += count;
        if (largest[p] == kNone || charts[c].weight > charts[largest[p]].weight) {
            largest[p] = c;
        }
    }
    for (const auto& [pair, share] : seamsOf(edges, border)) {
        const auto a = static_cast<std::uint32_t>(pair >> 32), b = static_cast<std::uint32_t>(pair);
        if (share > kSeamShare && apart(colour[a], colour[b]) < kSeamColour) {
            joined.join(largest[a], largest[b]);
        }
    }
}

struct Cluster {
    std::size_t texture = 0;
    float area = 0;
    Colour colour{};
    float holes = 0;
    std::uint32_t triangles = 0, pieces = 0;
    Vec3 size{};  // smallest side first
};

struct Surface {
    Triangles triangles;
    std::vector<std::uint32_t> cluster;
};

void addClusters(Surface& surface, std::size_t texture, const CoarseTexture& coarse, std::vector<Cluster>& clusters) {
    const Triangles& t = surface.triangles;
    const Pieces pieces = piecesOf(t);
    const auto charts = readCharts(t, pieces, coarse);
    Unions joined(charts.size());
    joinShared(charts, std::size_t{coarse.width} * coarse.height, joined);
    joinTouching(pieces, charts, joined);
    joinSeams(t, pieces, charts, joined);
    std::uint32_t count = 0;
    const auto numbers = joined.numbers(count);
    const std::size_t first = clusters.size();
    clusters.resize(first + count, Cluster{.texture = texture});
    std::vector<float> texels(count, 0.0f);
    for (std::size_t c = 0; c < charts.size(); ++c) {
        Cluster& cluster = clusters[first + numbers[c]];
        const float weight = charts[c].weight;
        cluster.colour = mixed(cluster.colour, texels[numbers[c]], charts[c].colour, weight);
        cluster.holes += charts[c].holes * weight;
        texels[numbers[c]] += weight;
    }
    std::vector<Vec3> low(count, {kFarthest, kFarthest, kFarthest}), high(count, {-kFarthest, -kFarthest, -kFarthest});
    surface.cluster.resize(t.size());
    for (std::size_t i = 0; i < t.size(); ++i) {
        const std::uint32_t number = numbers[pieces.chart[i]];
        surface.cluster[i] = static_cast<std::uint32_t>(first + number);
        clusters[first + number].area += t.area[i];
        ++clusters[first + number].triangles;
        for (std::size_t k = 0; k < 9; ++k) {
            const float v = t.at[i * 3 + k / 3][k % 3];
            low[number][k % 3] = std::min(low[number][k % 3], v);
            high[number][k % 3] = std::max(high[number][k % 3], v);
        }
    }
    std::vector<bool> counted(pieces.pieces, false);
    for (std::size_t i = 0; i < t.size(); ++i) {
        clusters[surface.cluster[i]].pieces += !counted[pieces.piece[i]];
        counted[pieces.piece[i]] = true;
    }
    for (std::uint32_t i = 0; i < count; ++i) {
        clusters[first + i].holes /= std::max(texels[i], 1.0f);
        clusters[first + i].size = high[i] - low[i];
        std::ranges::sort(clusters[first + i].size);
    }
}

bool equal(const Cluster& a, const Cluster& b) {
    bool same = a.texture == b.texture && a.triangles == b.triangles && std::fabs(a.area - b.area) <= kEqualSize * std::max(a.area, b.area);
    for (std::size_t k = 0; k < 3; ++k) {
        same = same && std::fabs(a.size[k] - b.size[k]) < kEqualSize * std::max(a.size[2], b.size[2]) + 0.002f;
    }
    return same && apart(a.colour, b.colour) < kEqualColour;
}

bool sameLeaves(const Cluster& a, const Cluster& b) {
    constexpr float kLeastHoles = 0.1f;
    constexpr std::uint32_t kLeastPieces = 6;
    return a.texture == b.texture && std::min(a.holes, b.holes) >= kLeastHoles && std::min(a.pieces, b.pieces) >= kLeastPieces &&
           apart(a.colour, b.colour) < kLeafColour;
}

void joinEqual(std::vector<Cluster>& clusters, std::vector<Surface>& surfaces) {
    std::vector<std::uint32_t> order(clusters.size());
    std::iota(order.begin(), order.end(), 0u);
    std::ranges::sort(order, [&](std::uint32_t a, std::uint32_t b) {
        return std::tie(clusters[a].texture, clusters[a].triangles, clusters[a].area, a) < std::tie(clusters[b].texture, clusters[b].triangles, clusters[b].area, b);
    });
    Unions joined(clusters.size());
    constexpr std::size_t kLookAhead = 64;
    for (std::size_t i = 0; i < order.size(); ++i) {
        for (std::size_t j = i + 1; j < std::min(order.size(), i + 1 + kLookAhead); ++j) {
            if (equal(clusters[order[i]], clusters[order[j]]) || sameLeaves(clusters[order[i]], clusters[order[j]])) {
                joined.join(order[i], order[j]);
            }
        }
    }
    std::uint32_t count = 0;
    const auto numbers = joined.numbers(count);
    std::vector<Cluster> out(count);
    for (std::size_t i = 0; i < clusters.size(); ++i) {
        Cluster& into = out[numbers[i]];
        into.texture = clusters[i].texture;
        into.colour = mixed(into.colour, into.area, clusters[i].colour, clusters[i].area + 1e-9f);
        into.area += clusters[i].area;
    }
    clusters = std::move(out);
    for (Surface& s : surfaces) {
        for (std::uint32_t& c : s.cluster) {
            c = numbers[c];
        }
    }
}

std::vector<std::vector<Vec3>> samplePoints(const std::vector<Surface>& surfaces, const std::vector<std::uint32_t>& groupOf, std::size_t groups, float area) {
    constexpr float kSamples = 2000, kLeastStep = 0.02f;
    constexpr int kMostSteps = 32;
    constexpr std::size_t kMostTaken = 1000000;  // after them only corners are, against broken files
    std::size_t taken = 0;
    const float step = std::max(std::sqrt(area / kSamples), kLeastStep);
    std::vector<std::vector<Vec3>> out(groups);
    std::vector<std::unordered_set<std::uint64_t>> known(groups);
    const auto add = [&](std::uint32_t group, const Vec3& p) {
        std::uint64_t key = 0;
        for (const float v : p) {
            key = key << 21 | static_cast<std::uint64_t>(static_cast<std::int64_t>(std::floor(v / step)) + (1 << 20));
        }
        ++taken;
        if (known[group].insert(key).second) {
            out[group].push_back(p);
        }
    };
    for (const Surface& s : surfaces) {
        for (std::size_t i = 0; i < s.triangles.size(); ++i) {
            const Vec3 &a = s.triangles.at[i * 3], &b = s.triangles.at[i * 3 + 1], &c = s.triangles.at[i * 3 + 2];
            const float longest = std::max({length(a - b), length(b - c), length(c - a)});
            const int steps = taken < kMostTaken ? std::clamp(static_cast<int>(std::ceil(longest / step)), 1, kMostSteps) : 1;
            for (int u = 0; u <= steps; ++u) {
                for (int v = 0; u + v <= steps; ++v) {
                    const float wb = static_cast<float>(u) / static_cast<float>(steps), wc = static_cast<float>(v) / static_cast<float>(steps), wa = 1 - wb - wc;
                    add(groupOf[s.cluster[i]], {a[0] * wa + b[0] * wb + c[0] * wc, a[1] * wa + b[1] * wb + c[1] * wc, a[2] * wa + b[2] * wb + c[2] * wc});
                }
            }
        }
    }
    return out;
}

class Groups {
public:
    Groups(const std::vector<Cluster>& clusters, const std::vector<Surface>& surfaces);

    void joinSmall();
    void join(std::uint32_t from, std::uint32_t into);
    std::uint32_t neighbour(std::uint32_t group, std::span<const std::uint32_t> others) const;
    std::uint32_t groupOf(std::uint32_t cluster) const;
    std::vector<std::uint32_t> left() const;
    const Cluster& operator[](std::uint32_t group) const { return groups_[group]; }

private:
    void startGroups(const std::vector<Cluster>& clusters);
    void measure(const std::vector<Surface>& surfaces);
    void joinDetails();
    float& distance(std::size_t a, std::size_t b) { return distance_[a * groups_.size() + b]; }
    float strangeness(std::uint32_t a, std::uint32_t b) const {
        constexpr float kFar = 0.05f, kUnlike = 20;
        return distance_[a * groups_.size() + b] / kFar + apart(groups_[a].colour, groups_[b].colour) / kUnlike;
    }

    std::vector<Cluster> groups_;
    std::vector<std::uint32_t> startedIn_;
    std::vector<std::uint32_t> joinedTo_;
    std::vector<float> distance_;           // metres
    float area_ = 0;
};

Groups::Groups(const std::vector<Cluster>& clusters, const std::vector<Surface>& surfaces) {
    startGroups(clusters);
    joinedTo_.resize(groups_.size());
    std::iota(joinedTo_.begin(), joinedTo_.end(), 0u);
    measure(surfaces);
}

void Groups::startGroups(const std::vector<Cluster>& clusters) {
    constexpr std::size_t kMostGroups = 256;
    std::vector<std::uint32_t> order(clusters.size());
    std::iota(order.begin(), order.end(), 0u);
    std::ranges::stable_sort(order, [&](std::uint32_t a, std::uint32_t b) { return clusters[a].area > clusters[b].area; });
    startedIn_.resize(clusters.size());
    for (const std::uint32_t c : order) {
        const Cluster& cluster = clusters[c];
        area_ += cluster.area;
        std::uint32_t best = kNone;
        for (std::uint32_t g = 0; groups_.size() >= kMostGroups && g < groups_.size(); ++g) {
            if (groups_[g].texture == cluster.texture && (best == kNone || apart(groups_[g].colour, cluster.colour) < apart(groups_[best].colour, cluster.colour))) {
                best = g;
            }
        }
        if (best == kNone) {
            best = static_cast<std::uint32_t>(groups_.size());
            groups_.push_back(cluster);
        } else {
            groups_[best].area += cluster.area;
        }
        startedIn_[c] = best;
    }
}

float nearest(const std::vector<Vec3>& a, const std::vector<Vec3>& b, std::size_t step) {
    float least = kFarthest * kFarthest * 12;
    for (std::size_t i = 0; i < a.size(); i += step) {
        for (std::size_t j = 0; j < b.size(); j += step) {
            const Vec3 d = a[i] - b[j];
            least = std::min(least, d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        }
    }
    return std::sqrt(least);
}

void Groups::measure(const std::vector<Surface>& surfaces) {
    const auto points = samplePoints(surfaces, startedIn_, groups_.size(), area_);
    constexpr std::size_t kMostPoints = 6000;
    std::size_t count = 0;
    for (const auto& group : points) {
        count += group.size();
    }
    const std::size_t step = count / kMostPoints + 1;
    distance_.assign(groups_.size() * groups_.size(), 0.0f);
    for (std::size_t a = 0; a < groups_.size(); ++a) {
        for (std::size_t b = a + 1; b < groups_.size(); ++b) {
            if (groups_[a].texture == groups_[b].texture) {
                distance(a, b) = distance(b, a) = nearest(points[a], points[b], step);
            }
        }
    }
}

std::uint32_t Groups::groupOf(std::uint32_t cluster) const {
    std::uint32_t g = startedIn_[cluster];
    while (joinedTo_[g] != g) {
        g = joinedTo_[g];
    }
    return g;
}

std::vector<std::uint32_t> Groups::left() const {
    std::vector<std::uint32_t> out;
    for (std::uint32_t g = 0; g < groups_.size(); ++g) {
        if (joinedTo_[g] == g) {
            out.push_back(g);
        }
    }
    std::ranges::stable_sort(out, [&](std::uint32_t a, std::uint32_t b) { return groups_[a].area < groups_[b].area; });
    return out;
}

std::uint32_t Groups::neighbour(std::uint32_t group, std::span<const std::uint32_t> others) const {
    std::uint32_t best = kNone;
    for (const std::uint32_t g : others) {
        if (g != group && groups_[g].texture == groups_[group].texture && (best == kNone || strangeness(group, g) < strangeness(group, best))) {
            best = g;
        }
    }
    return best;
}

void Groups::join(std::uint32_t from, std::uint32_t into) {
    groups_[into].colour = mixed(groups_[into].colour, groups_[into].area, groups_[from].colour, groups_[from].area);
    groups_[into].area += groups_[from].area;
    joinedTo_[from] = into;
    for (std::size_t g = 0; g < groups_.size(); ++g) {
        distance(into, g) = distance(g, into) = std::min(distance(from, g), distance(into, g));
    }
}

void Groups::joinDetails() {
    std::vector<std::uint32_t> small = left(), large, details;
    large.assign(std::ranges::find_if(small, [&](std::uint32_t g) { return groups_[g].area >= kSmallShare * area_; }), small.end());
    small.resize(small.size() - large.size());
    std::ranges::reverse(small);
    for (const std::uint32_t g : small) {
        const auto unlike = [&](std::uint32_t other) { return apart(groups_[g].colour, groups_[other].colour); };
        if (const std::uint32_t beside = neighbour(g, large); beside != kNone && unlike(beside) < kSmallColour) {
            join(g, beside);
            continue;
        }
        std::uint32_t alike = kNone;
        for (const std::uint32_t d : details) {
            if (groups_[d].texture == groups_[g].texture && unlike(d) < kDetailColour && (alike == kNone || unlike(d) < unlike(alike))) {
                alike = d;
            }
        }
        if (alike != kNone) {
            join(g, alike);
        } else {
            details.push_back(g);
        }
    }
}

void Groups::joinSmall() {
    joinDetails();
    for (bool joined = true; joined;) {
        joined = false;
        const auto groups = left();
        for (const std::uint32_t g : groups) {
            if (groups.size() <= kMostParts && groups_[g].area >= kTinyShare * area_) {
                break;
            }
            if (const std::uint32_t beside = neighbour(g, groups); beside != kNone) {
                join(g, beside);
                joined = true;
                break;
            }
        }
    }
}

bool usable(const PartTexture& texture) {
    const Image* image = texture.image;
    return image != nullptr && image->width > 0 && image->height > 0 && image->width <= kLargestTexture && image->height <= kLargestTexture &&
           image->rgba.size() >= std::size_t{image->width} * image->height * 4;
}

PartMap emptyMap(const PartTexture& texture) {
    constexpr std::uint8_t kSolid = 128;
    PartMap map{texture.image->width, texture.image->height, {}, {}, {}};
    const std::size_t texels = std::size_t{map.width} * map.height;
    map.part.assign(texels, kNoPart);
    for (std::size_t i = 0; texture.cutOut && i < texels; ++i) {
        map.hole.push_back(texture.image->rgba[i * 4 + 3] < kSolid);
    }
    return map;
}

void setParts(MeshParts& out, const std::vector<Surface>& surfaces, const Groups& groups, const std::vector<std::uint32_t>& list) {
    out.parts.clear();
    for (const std::uint32_t g : list) {
        out.parts.push_back({groups[g].texture, groups[g].area});
    }
    for (const Surface& s : surfaces) {
        for (std::size_t i = 0; i < s.triangles.size(); ++i) {
            const auto at = std::ranges::find(list, groups.groupOf(s.cluster[i]));
            const auto& from = s.triangles.source[i];
            out.ofTriangle[from.mesh][from.primitive][from.triangle] = at != list.end() ? static_cast<std::uint8_t>(at - list.begin()) : kNoPart;
        }
    }
}

void joinHidden(Groups& groups, const std::vector<bool>& shown, std::vector<std::uint32_t>& list) {
    const auto all = list;
    for (std::size_t i = all.size(); i-- > 0;) {
        if (!shown[i]) {
            std::erase(list, all[i]);
            if (const std::uint32_t beside = groups.neighbour(all[i], list); beside != kNone) {
                groups.join(all[i], beside);
            }
        }
    }
    std::ranges::stable_sort(list, [&](std::uint32_t a, std::uint32_t b) { return groups[a].area > groups[b].area; });
}

void spread(PartMap& map) {
    std::vector<std::uint32_t> edge, next;
    for (std::uint32_t y = 0; y < map.height; ++y) {
        const std::uint32_t row = y * map.width, above = (y == 0 ? map.height - 1 : y - 1) * map.width, below = (y + 1 == map.height ? 0 : y + 1) * map.width;
        for (std::uint32_t x = 0; x < map.width; ++x) {
            const std::uint32_t before = x == 0 ? map.width - 1 : x - 1, after = x + 1 == map.width ? 0 : x + 1;
            const auto none = [&](std::uint32_t at) { return map.part[at] == kNoPart; };
            if (!none(row + x) && (none(row + before) || none(row + after) || none(above + x) || none(below + x))) {
                edge.push_back(row + x);
            }
        }
    }
    for (std::uint32_t step = 0; step < kReach && !edge.empty(); ++step) {
        next.clear();
        for (const std::uint32_t i : edge) {
            const std::uint32_t x = i % map.width, y = i / map.width;
            for (int n = 0; n < 9; ++n) {
                const std::uint32_t at = wrapped(std::int64_t{y} + n / 3 - 1, map.height) * map.width + wrapped(std::int64_t{x} + n % 3 - 1, map.width);
                if (map.part[at] == kNoPart) {
                    map.part[at] = map.part[i];
                    next.push_back(at);
                }
            }
        }
        edge.swap(next);
    }
}

void fillMap(PartMap& map, const Surface& surface, const MeshParts& parts) {
    const Triangles& t = surface.triangles;
    std::size_t visits = 0;
    std::vector<std::uint8_t> covered(map.part.size(), 0);
    std::vector<std::pair<std::uint32_t, std::uint8_t>> missed;
    for (std::size_t part = 0; part < parts.parts.size(); ++part) {
        const auto number = static_cast<std::uint8_t>(part);
        std::size_t filled = 0;
        for (std::size_t i = 0; i < t.size() && filled < map.part.size() && visits < kMostVisits; ++i) {
            const auto& from = t.source[i];
            if (parts.ofTriangle[from.mesh][from.primitive][from.triangle] != number) {
                continue;
            }
            const Covered made = eachTexel(t, i, map.width, map.height, [&](std::uint32_t texel) {
                filled += map.part[texel] != number;
                map.part[texel] = number;
                covered[texel] = 1;
            });
            visits += made.work;
            if (made.texels == 0) {
                const Vec2 &a = t.uv[i * 3], &b = t.uv[i * 3 + 1], &c = t.uv[i * 3 + 2];
                missed.emplace_back(texelAt((a[0] + b[0] + c[0]) / 3, (a[1] + b[1] + c[1]) / 3, map.width, map.height), number);
            }
        }
    }
    for (const auto& [texel, number] : missed) {
        if (map.part[texel] == kNoPart) {
            map.part[texel] = number;
            covered[texel] = 1;
        }
    }
    map.covered.assign(covered.begin(), covered.end());
    spread(map);
}

float meanAlpha(const Primitive& p, const Image& image) {
    constexpr std::size_t kLookUps = 500;
    const std::size_t triangles = p.indices.size() / 3, step = triangles / kLookUps + 1;
    float sum = 0;
    std::size_t count = 0;
    for (std::size_t t = 0; t < triangles; t += step) {
        Vec2 middle{};
        bool known = true;
        for (std::size_t k = 0; k < 3 && known; ++k) {
            const std::size_t i = std::size_t{p.indices[t * 3 + k]} * 2;
            known = i + 1 < p.uvs.size() && std::fabs(p.uvs[i]) <= kFarthestUv && std::fabs(p.uvs[i + 1]) <= kFarthestUv;
            middle = known ? Vec2{middle[0] + p.uvs[i] / 3, middle[1] + p.uvs[i + 1] / 3} : middle;
        }
        if (known) {
            sum += static_cast<float>(image.rgba[std::size_t{texelAt(middle[0], middle[1], image.width, image.height)} * 4 + 3]) / 255;
            ++count;
        }
    }
    return count > 0 ? sum / static_cast<float>(count) : 1.0f;
}

bool isSeeThrough(const Scene& scene, const Primitive& p) {
    constexpr float kSolid = 0.7f;
    if (p.material < 0 || static_cast<std::size_t>(p.material) >= scene.materials.size()) {
        return false;
    }
    const Material& material = scene.materials[static_cast<std::size_t>(p.material)];
    if (material.alpha == AlphaMode::Opaque || material.alpha == AlphaMode::Mask) {
        return false;
    }
    if (material.alpha != AlphaMode::Blend) {
        return true;
    }
    const bool hasImage = material.image >= 0 && static_cast<std::size_t>(material.image) < scene.images.size();
    const PartTexture texture{{}, hasImage ? &scene.images[static_cast<std::size_t>(material.image)] : nullptr};
    return material.color[3] * (usable(texture) ? meanAlpha(p, *texture.image) : 1.0f) < kSolid;
}

MeshParts withoutParts(std::span<const PlacedMesh> meshes, std::size_t textures) {
    MeshParts out;
    out.maps.resize(textures);
    out.ofTriangle.resize(meshes.size());
    for (std::size_t m = 0; m < meshes.size(); ++m) {
        for (std::size_t i = 0; meshes[m].mesh != nullptr && i < meshes[m].mesh->primitives.size(); ++i) {
            out.ofTriangle[m].emplace_back(meshes[m].mesh->primitives[i].indices.size() / 3, kNoPart);
        }
    }
    return out;
}

} // namespace

PlacedMesh placeMesh(const Scene& scene, std::size_t mesh, const Transform& place) {
    PlacedMesh out{nullptr, place, {}};
    if (mesh < scene.meshes.size()) {
        out.mesh = &scene.meshes[mesh];
        for (const Primitive& p : out.mesh->primitives) {
            out.seeThrough.push_back(isSeeThrough(scene, p));
        }
    }
    return out;
}

MeshParts findParts(std::span<const PlacedMesh> meshes, std::span<const PartTexture> textures) {
    MeshParts out = withoutParts(meshes, textures.size());
    std::vector<Surface> surfaces;
    std::vector<std::size_t> textureOf;
    std::vector<Cluster> clusters;
    for (std::size_t i = 0; i < std::min(textures.size(), kMostParts); ++i) {
        Surface surface;
        if (usable(textures[i])) {
            surface.triangles = trianglesOf(meshes, textures[i]);
        }
        if (surface.triangles.size() > 0) {
            out.maps[i] = emptyMap(textures[i]);
            addClusters(surface, i, CoarseTexture{*textures[i].image, out.maps[i].hole}, clusters);
            surfaces.push_back(std::move(surface));
            textureOf.push_back(i);
        }
    }
    joinEqual(clusters, surfaces);
    Groups groups(clusters, surfaces);
    groups.joinSmall();
    auto list = groups.left();
    std::ranges::reverse(list);
    setParts(out, surfaces, groups, list);
    if (const auto shown = partsShown(meshes, out); std::ranges::find(shown, false) != shown.end() && std::ranges::find(shown, true) != shown.end()) {
        joinHidden(groups, shown, list);
        setParts(out, surfaces, groups, list);
    }
    for (std::size_t i = 0; i < surfaces.size(); ++i) {
        fillMap(out.maps[textureOf[i]], surfaces[i], out);
    }
    return out;
}

} // namespace ts2::scene
