#include "scene/lighter_mesh.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <numeric>
#include <queue>
#include <utility>
#include <vector>

namespace ts2::scene {

namespace {

// How far each list's surface may be off, as a share of the mesh's height, and the share of a crown's
// leaves it keeps.
struct Step {
    float distance, leaves;
};
constexpr std::array<Step, 4> kSteps{{{0.004f, 1}, {0.012f, 1}, {0.024f, 0.75f}, {0.05f, 0.5f}}};

using Point = std::array<double, 3>;
using Triangle = std::array<std::uint32_t, 3>;

Point minus(const Point& a, const Point& b) {
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}
Point cross(const Point& a, const Point& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
double dot(const Point& a, const Point& b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}
Point unit(const Point& a) {
    const double length = std::sqrt(dot(a, a));
    return length > 0 ? Point{a[0] / length, a[1] / length, a[2] / length} : Point{};
}

// The sum of a point's squared distances to some planes, kept as the upper half of a symmetric matrix.
struct Planes {
    std::array<double, 10> m{};

    void add(const Point& normal, const Point& on) {
        const Point n = unit(normal);
        const std::array<double, 4> p{n[0], n[1], n[2], -dot(n, on)};
        for (std::size_t i = 0, k = 0; i < 4; ++i) {
            for (std::size_t j = i; j < 4; ++j) {
                m[k++] += p[i] * p[j];
            }
        }
    }
    void add(const Planes& other) {
        for (std::size_t k = 0; k < m.size(); ++k) {
            m[k] += other.m[k];
        }
    }
    [[nodiscard]] double at(const Point& p) const {
        return std::max(0.0, m[0] * p[0] * p[0] + m[4] * p[1] * p[1] + m[7] * p[2] * p[2] + m[9] +
                                 2 * (m[1] * p[0] * p[1] + m[2] * p[0] * p[2] + m[3] * p[0] + m[5] * p[1] * p[2] + m[6] * p[1] + m[8] * p[2]));
    }
};

// One primitive while its edges are closed up. Vertices at the same place, which differ in their
// texture coordinates or normals, move together as one corner.
class Closing {
public:
    explicit Closing(const Primitive& p) : primitive_(p) {
        std::map<std::array<float, 3>, std::uint32_t> known;
        for (std::size_t i = 0; i + 2 < p.positions.size(); i += 3) {
            const std::array<float, 3> at{p.positions[i], p.positions[i + 1], p.positions[i + 2]};
            const auto [corner, added] = known.try_emplace(at, static_cast<std::uint32_t>(places_.size()));
            if (added) {
                places_.push_back({at[0], at[1], at[2]});
            }
            cornerOf_.push_back(corner->second);
        }
        around_.resize(places_.size());
        planes_.resize(places_.size());
        changes_.resize(places_.size());
        // Whether all of an edge's triangles lie to one side of it, and the way from it into the first.
        struct Edge {
            Point inward;
            bool rim = true;
        };
        std::map<std::pair<std::uint32_t, std::uint32_t>, Edge> edges;
        for (std::size_t t = 0; t + 2 < p.indices.size(); t += 3) {
            const Triangle triangle{p.indices[t], p.indices[t + 1], p.indices[t + 2]};
            if (flat(triangle)) {
                continue;
            }
            const auto index = static_cast<std::uint32_t>(triangles_.size());
            triangles_.push_back(triangle);
            const Point normal = normalOf(triangle);
            for (std::size_t k = 0; k < 3; ++k) {
                const std::uint32_t a = cornerOf_[triangle[k]], b = cornerOf_[triangle[(k + 1) % 3]];
                around_[a].push_back(index);
                planes_[a].add(normal, places_[a]);
                const Point inward = unit(cross(normal, minus(places_[b], places_[a])));
                const auto [edge, added] = edges.try_emplace(std::minmax(a, b), Edge{inward});
                edge->second.rim = edge->second.rim && (added || dot(edge->second.inward, inward) > 0.99);
            }
        }
        // The surface's rim is held in place by planes standing on it. A leaf is often drawn from both
        // sides, so a rim's edge can have two triangles, one behind the other.
        for (const auto& [ends, edge] : edges) {
            if (edge.rim) {
                planes_[ends.first].add(edge.inward, places_[ends.first]);
                planes_[ends.second].add(edge.inward, places_[ends.first]);
            }
        }
        for (const auto& [ends, edge] : edges) {
            offer(ends.first, ends.second);
        }
    }

    // Closes up every edge that keeps the surface within `distance` of where it was.
    void closeWithin(double distance) {
        std::vector<Move> refused;
        while (!moves_.empty() && moves_.top().cost <= distance * distance) {
            const Move move = moves_.top();
            moves_.pop();
            if (move.changes != changes_[move.from] + changes_[move.to]) {
                continue;  // offered again since, with its new cost
            }
            if (!close(move.from, move.to)) {
                refused.push_back(move);
            }
        }
        for (const Move& move : refused) {
            moves_.push(move);
        }
    }

    // The triangles left, sorted into the separate pieces of surface they make up.
    [[nodiscard]] std::vector<std::vector<std::uint32_t>> pieces() const {
        std::vector<std::uint32_t> leader(places_.size());
        std::iota(leader.begin(), leader.end(), 0u);
        const auto find = [&](std::uint32_t corner) {
            while (leader[corner] != corner) {
                corner = leader[corner] = leader[leader[corner]];
            }
            return corner;
        };
        for (const Triangle& t : triangles_) {
            leader[find(cornerOf_[t[0]])] = find(cornerOf_[t[1]]);
            leader[find(cornerOf_[t[1]])] = find(cornerOf_[t[2]]);
        }
        std::map<std::uint32_t, std::vector<std::uint32_t>> found;
        for (const Triangle& t : triangles_) {
            if (!flat(t)) {
                auto& piece = found[find(cornerOf_[t[0]])];
                piece.insert(piece.end(), t.begin(), t.end());
            }
        }
        std::vector<std::vector<std::uint32_t>> out;
        for (auto& [corner, piece] : found) {
            out.push_back(std::move(piece));
        }
        return out;
    }

    [[nodiscard]] std::vector<std::uint32_t> indices() const {
        std::vector<std::uint32_t> out;
        for (const Triangle& triangle : triangles_) {
            if (!flat(triangle)) {
                out.insert(out.end(), triangle.begin(), triangle.end());
            }
        }
        return out;
    }

private:
    // Moving corner `from` onto `to`. It is out of date once either has changed since.
    struct Move {
        double cost;
        std::uint32_t from, to, changes;
        bool operator<(const Move& other) const { return cost > other.cost; }
    };

    [[nodiscard]] bool flat(const Triangle& t) const {
        const std::uint32_t a = cornerOf_[t[0]], b = cornerOf_[t[1]], c = cornerOf_[t[2]];
        return a == b || b == c || a == c;
    }

    [[nodiscard]] Point normalOf(const Triangle& t) const {
        const Point& a = places_[cornerOf_[t[0]]];
        return cross(minus(places_[cornerOf_[t[1]]], a), minus(places_[cornerOf_[t[2]]], a));
    }

    void offer(std::uint32_t a, std::uint32_t b) {
        Planes both = planes_[a];
        both.add(planes_[b]);
        const double onA = both.at(places_[a]), onB = both.at(places_[b]);
        const std::uint32_t changes = changes_[a] + changes_[b];
        moves_.push(onA < onB ? Move{onA, b, a, changes} : Move{onB, a, b, changes});
    }

    // The vertex at corner `to` that is the most like `vertex`: on the same side of the surface, with the
    // nearest texture coordinates.
    [[nodiscard]] std::uint32_t counterpart(std::uint32_t vertex, std::uint32_t to) const {
        std::uint32_t best = vertex;
        float nearest = std::numeric_limits<float>::infinity();
        for (const std::uint32_t t : around_[to]) {
            for (const std::uint32_t v : triangles_[t]) {
                if (cornerOf_[v] != to) {
                    continue;
                }
                const bool textured = primitive_.uvs.size() >= (std::size_t{std::max(v, vertex)} + 1) * 2;
                float apart = textured ? std::hypot(primitive_.uvs[std::size_t{v} * 2] - primitive_.uvs[std::size_t{vertex} * 2],
                                                          primitive_.uvs[std::size_t{v} * 2 + 1] - primitive_.uvs[std::size_t{vertex} * 2 + 1])
                                             : 0;
                if (primitive_.normals.size() >= (std::size_t{std::max(v, vertex)} + 1) * 3) {
                    float facing = 0;
                    for (std::size_t k = 0; k < 3; ++k) {
                        facing += primitive_.normals[std::size_t{v} * 3 + k] * primitive_.normals[std::size_t{vertex} * 3 + k];
                    }
                    apart += 1 - facing;
                }
                if (!std::isfinite(apart)) {
                    apart = std::numeric_limits<float>::max();  // a broken mesh's normals or texture coordinates
                }
                if (apart < nearest) {
                    nearest = apart;
                    best = v;
                }
            }
        }
        return best;
    }

    // Moves a corner onto another. Returns false when a triangle would turn over or can't
    // be moved.
    bool close(std::uint32_t from, std::uint32_t to) {
        std::vector<std::pair<std::uint32_t, Triangle>> moved;
        for (const std::uint32_t t : around_[from]) {
            Triangle after = triangles_[t];
            if (flat(after)) {
                continue;
            }
            const Point before = normalOf(after);
            for (std::uint32_t& v : after) {
                if (cornerOf_[v] == from) {
                    v = counterpart(v, to);
                    if (cornerOf_[v] != to) {
                        return false;
                    }
                }
            }
            if (!flat(after) && dot(before, normalOf(after)) <= 0) {
                return false;
            }
            moved.emplace_back(t, after);
        }
        for (const auto& [t, after] : moved) {
            triangles_[t] = after;
            if (!flat(after)) {
                around_[to].push_back(t);
            }
        }
        around_[from].clear();
        std::erase_if(around_[to], [&](std::uint32_t t) { return flat(triangles_[t]); });
        planes_[to].add(planes_[from]);
        ++changes_[from];
        ++changes_[to];
        std::vector<std::uint32_t> beside;
        for (const std::uint32_t t : around_[to]) {
            for (const std::uint32_t v : triangles_[t]) {
                if (cornerOf_[v] != to) {
                    beside.push_back(cornerOf_[v]);
                }
            }
        }
        std::ranges::sort(beside);
        beside.erase(std::ranges::unique(beside).begin(), beside.end());
        for (const std::uint32_t corner : beside) {
            offer(to, corner);
        }
        return true;
    }

    const Primitive& primitive_;
    std::vector<std::uint32_t> cornerOf_;  // by vertex
    std::vector<Point> places_;
    std::vector<std::vector<std::uint32_t>> around_;  // each corner's triangles
    std::vector<Planes> planes_;
    std::vector<std::uint32_t> changes_;
    std::vector<Triangle> triangles_;
    std::priority_queue<Move> moves_;
};

// Whether a primitive is a crown: many separate leaves of a few triangles each.
bool isCrown(const std::vector<std::vector<std::uint32_t>>& pieces) {
    constexpr std::size_t kFewest = 40, kLargest = 16 * 3;
    return pieces.size() >= kFewest && std::ranges::count_if(pieces, [](const auto& piece) { return piece.size() <= kLargest; }) * 4 >=
                                           static_cast<std::ptrdiff_t>(pieces.size() * 3);
}

// Keeps a share of the leaves, spread over the crown, each grown around its middle to close the gaps.
// Leaves overlap, so growing them to cover as much as all did would make the crown larger.
std::vector<std::uint32_t> fewerLeaves(Primitive& p, const std::vector<std::vector<std::uint32_t>>& leaves, float share) {
    const float grown = std::pow(share, -0.4f);
    std::vector<std::uint32_t> out;
    float due = 0;
    for (const auto& leaf : leaves) {
        due += share;
        if (due < 1) {
            continue;
        }
        due -= 1;
        std::vector<std::uint32_t> corners = leaf;
        std::ranges::sort(corners);
        corners.erase(std::ranges::unique(corners).begin(), corners.end());
        std::array<float, 3> middle{};
        for (const std::uint32_t v : corners) {
            for (std::size_t k = 0; k < 3; ++k) {
                middle[k] += p.positions[std::size_t{v} * 3 + k] / static_cast<float>(corners.size());
            }
        }
        const std::size_t vertices = p.positions.size() / 3;
        for (auto* values : {&p.positions, &p.normals, &p.uvs, &p.alphas, &p.tangents, &p.colors, &p.lightUvs}) {
            const std::size_t each = values->size() / vertices;
            for (const std::uint32_t v : corners) {
                for (std::size_t k = 0; k < each; ++k) {
                    const float value = (*values)[v * each + k];
                    values->push_back(values == &p.positions ? middle[k] + (value - middle[k]) * grown : value);
                }
            }
        }
        for (const std::uint32_t v : leaf) {
            out.push_back(static_cast<std::uint32_t>(vertices + static_cast<std::size_t>(std::ranges::lower_bound(corners, v) - corners.begin())));
        }
    }
    return out;
}

} // namespace

void makeLighter(Mesh& mesh) {
    float low = std::numeric_limits<float>::max(), high = std::numeric_limits<float>::lowest();
    for (const auto& p : mesh.primitives) {
        for (std::size_t i = 2; i < p.positions.size(); i += 3) {
            low = std::min(low, p.positions[i]);
            high = std::max(high, p.positions[i]);
        }
    }
    if (!(high > low) || !std::isfinite(high - low)) {
        return;
    }
    for (auto& p : mesh.primitives) {
        p.lighter.clear();
        const std::size_t vertices = p.positions.size() / 3;
        if (!p.joints.empty() || std::ranges::any_of(p.indices, [&](std::uint32_t v) { return v >= vertices; }) ||
            !std::ranges::all_of(p.positions, [](float v) { return std::isfinite(v); })) {
            continue;
        }
        const Primitive whole = p;
        Closing closing(whole);
        const auto pieces = closing.pieces();
        // A crown's leaves keep their shape. Closed up, small ones would go away, and the crown with them.
        const bool crown = isCrown(pieces);
        for (const Step& step : kSteps) {
            const float distance = step.distance * (high - low);
            if (crown) {
                if (step.leaves < 1) {
                    p.lighter.push_back({distance, fewerLeaves(p, pieces, step.leaves)});
                }
                continue;
            }
            closing.closeWithin(distance);
            p.lighter.push_back({distance, closing.indices()});
        }
    }
}

}  // namespace ts2::scene
