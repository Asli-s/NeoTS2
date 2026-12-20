#include "scene/ground_holes.hpp"

#include "scene/lot_parts.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <utility>

namespace ts2::scene {

namespace {

// The outline is followed in steps of this many to a side of a ground cell.
constexpr std::uint32_t kSubs = 8;
// The mask's alpha where the ground ends.
constexpr float kEdge = 0.5f;

// A primitive's values kept per vertex, with how many each vertex has.
std::array<std::pair<std::vector<float>*, std::size_t>, 7> vertexValues(Primitive& p) {
    return {{{&p.positions, 3}, {&p.normals, 3}, {&p.uvs, 2}, {&p.alphas, 1}, {&p.tangents, 3}, {&p.colors, 3}, {&p.lightUvs, 2}}};
}

// How solid the hole is at a point of the lot, 0 off the mask's tile.
float holeAt(const GroundHole& hole, float x, float y) {
    const Image& mask = *hole.mask;
    float p[3] = {x, y, 0};
    hole.toPile.apply(p, true);
    const float u = p[0] + 0.5f, v = 0.5f - p[1];
    if (!(u >= 0 && u <= 1 && v >= 0 && v <= 1)) {
        return 0;
    }
    const float px = std::clamp(u * static_cast<float>(mask.width) - 0.5f, 0.0f, static_cast<float>(mask.width - 1));
    const float py = std::clamp(v * static_cast<float>(mask.height) - 0.5f, 0.0f, static_cast<float>(mask.height - 1));
    const auto x0 = static_cast<std::size_t>(px), y0 = static_cast<std::size_t>(py);
    const std::size_t x1 = std::min<std::size_t>(x0 + 1, mask.width - 1), y1 = std::min<std::size_t>(y0 + 1, mask.height - 1);
    const auto alpha = [&](std::size_t ax, std::size_t ay) { return static_cast<float>(mask.rgba[(ay * mask.width + ax) * 4 + 3]) / 255; };
    const float fx = px - static_cast<float>(x0), fy = py - static_cast<float>(y0);
    return (alpha(x0, y0) * (1 - fx) + alpha(x1, y0) * fx) * (1 - fy) + (alpha(x0, y1) * (1 - fx) + alpha(x1, y1) * fx) * fy;
}

bool usable(const GroundHole& hole) {
    return hole.mask != nullptr && hole.mask->width > 0 && hole.mask->height > 0 &&
           hole.mask->rgba.size() >= static_cast<std::size_t>(hole.mask->width) * hole.mask->height * 4;
}

// What is left of a ground cell: points across it, 0 to 1 each way, and triangles of them.
struct CellRest {
    std::vector<std::array<float, 2>> points;
    std::vector<std::uint32_t> triangles;
};

// `solid` holds the hole's alpha at the cell's (kSubs + 1) squared points, x first.
CellRest restOfCell(const std::vector<float>& solid) {
    CellRest rest;
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> known;  // a point, or the crossing between two
    const auto number = [](std::uint32_t i, std::uint32_t j) { return i * (kSubs + 1) + j; };
    const auto point = [](std::uint32_t n) {
        return std::array{static_cast<float>(n / (kSubs + 1)) / kSubs, static_cast<float>(n % (kSubs + 1)) / kSubs};
    };
    const auto add = [&](std::uint32_t a, std::uint32_t b) {
        const auto [at, fresh] = known.try_emplace(std::minmax(a, b), static_cast<std::uint32_t>(rest.points.size()));
        if (fresh) {
            const auto p = point(std::min(a, b)), q = point(std::max(a, b));
            const float from = solid[std::min(a, b)], to = solid[std::max(a, b)];
            const float t = a == b ? 0 : (kEdge - from) / (to - from);
            rest.points.push_back({p[0] + (q[0] - p[0]) * t, p[1] + (q[1] - p[1]) * t});
        }
        return at->second;
    };
    for (std::uint32_t i = 0; i < kSubs; ++i) {
        for (std::uint32_t j = 0; j < kSubs; ++j) {
            const std::array<std::uint32_t, 4> corners{number(i, j), number(i + 1, j), number(i + 1, j + 1), number(i, j + 1)};
            std::array<std::uint32_t, 8> shape{};
            std::size_t count = 0;
            for (std::size_t k = 0; k < 4; ++k) {
                const std::uint32_t a = corners[k], b = corners[(k + 1) % 4];
                if (solid[a] < kEdge) {
                    shape[count++] = add(a, a);
                }
                if ((solid[a] < kEdge) != (solid[b] < kEdge)) {
                    shape[count++] = add(a, b);
                }
            }
            for (std::size_t k = 1; k + 1 < count; ++k) {
                rest.triangles.insert(rest.triangles.end(), {shape[0], shape[k], shape[k + 1]});
            }
        }
    }
    return rest;
}

// The ground's primitives as drawn, whose vertices are all the same points.
std::vector<Primitive*> groundPrimitives(Scene& scene, const LotGround& ground) {
    std::vector<Primitive*> out;
    const std::size_t points = static_cast<std::size_t>(ground.columns) * ground.rows + ground.between.size();
    for (const int m : ground.meshes) {
        if (m < 0 || static_cast<std::size_t>(m) >= scene.meshes.size()) {
            continue;
        }
        for (auto& p : scene.meshes[static_cast<std::size_t>(m)].primitives) {
            if (p.positions.size() == points * 3) {
                out.push_back(&p);
            }
        }
    }
    return out;
}

} // namespace

const char* dirtPileMask(int graphic) {
    switch (graphic) {
    case 2: return "dirtpilemask-mask-small";
    case 3: return "dirtpilemask-mask-med";
    case 4: return "dirtpilemask-mask-large";
    default: return nullptr;
    }
}

std::vector<std::size_t> cutGroundHoles(Scene& scene, const std::vector<GroundHole>& holes) {
    if (!scene.lotGround || scene.lotGround->steps == 0 || scene.lotGround->columns < 2 || scene.lotGround->rows < 2 ||
        (holes.empty() && !scene.lotGround->uncut)) {
        return {};
    }
    auto ground = std::make_shared<LotGround>(*scene.lotGround);
    const auto primitives = groundPrimitives(scene, *ground);
    if (primitives.empty()) {
        return {};
    }
    // The holes cut before are filled first. The grid's triangles are never cut: it lies over the holes.
    if (!ground->uncut) {
        ground->uncut.emplace().between = ground->between.size();
        for (const Primitive* p : primitives) {
            ground->uncut->indices.push_back(p->indices);
        }
    }
    const std::size_t corners = static_cast<std::size_t>(ground->columns) * ground->rows;
    const std::size_t points = corners + ground->uncut->between;
    ground->between.resize(ground->uncut->between);
    const bool grid = ground->grid >= 0 && static_cast<std::size_t>(ground->grid) < scene.meshes.size();
    const auto isGrid = [&](const Primitive* p) {
        return grid && !scene.meshes[static_cast<std::size_t>(ground->grid)].primitives.empty() &&
               p == &scene.meshes[static_cast<std::size_t>(ground->grid)].primitives.front();
    };
    for (std::size_t n = 0; n < primitives.size(); ++n) {
        for (const auto& [values, each] : vertexValues(*primitives[n])) {
            values->resize(std::min(values->size(), points * each));
        }
        if (n < ground->uncut->indices.size() && !isGrid(primitives[n])) {
            primitives[n]->indices = ground->uncut->indices[n];
        }
    }

    const float step = 1.0f / static_cast<float>(ground->steps);
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::vector<std::uint32_t>> cells;  // what each cut cell is drawn as
    for (const GroundHole& hole : holes) {
        if (!usable(hole)) {
            continue;
        }
        float middle[3] = {0, 0, 0};
        hole.toPile.rigidInverse().apply(middle, true);
        constexpr float kReach = 0.70710678f;  // from the middle of the mask's tile to its corners
        const auto first = [&](float at) { return static_cast<std::int64_t>(std::floor((at - kReach) / step)); };
        const auto last = [&](float at) { return static_cast<std::int64_t>(std::floor((at + kReach) / step)); };
        if (!(std::abs(middle[0]) < 1e4f && std::abs(middle[1]) < 1e4f)) {
            continue;
        }
        for (std::int64_t i = std::max<std::int64_t>(first(middle[0]), 0); i <= std::min<std::int64_t>(last(middle[0]), ground->columns - 2); ++i) {
            for (std::int64_t j = std::max<std::int64_t>(first(middle[1]), 0); j <= std::min<std::int64_t>(last(middle[1]), ground->rows - 2); ++j) {
                const auto ci = static_cast<std::uint32_t>(i), cj = static_cast<std::uint32_t>(j);
                if (cells.contains({ci, cj})) {
                    continue;
                }
                std::vector<float> solid;
                solid.reserve(static_cast<std::size_t>(kSubs + 1) * (kSubs + 1));
                for (std::uint32_t a = 0; a <= kSubs; ++a) {
                    for (std::uint32_t b = 0; b <= kSubs; ++b) {
                        float most = 0;
                        for (const GroundHole& other : holes) {
                            if (usable(other)) {
                                most = std::max(most, holeAt(other, (static_cast<float>(ci) + static_cast<float>(a) / kSubs) * step,
                                                             (static_cast<float>(cj) + static_cast<float>(b) / kSubs) * step));
                            }
                        }
                        solid.push_back(most);
                    }
                }
                if (std::ranges::all_of(solid, [](float s) { return s < kEdge; })) {
                    continue;
                }
                auto rest = restOfCell(solid);
                const auto from = static_cast<std::uint32_t>(corners + ground->between.size());
                for (const auto& p : rest.points) {
                    ground->between.push_back({ci, cj, p[0], p[1]});
                }
                for (auto& k : rest.triangles) {
                    k += from;
                }
                cells.emplace(std::pair{ci, cj}, std::move(rest.triangles));
            }
        }
    }

    for (Primitive* p : primitives) {
        for (const auto& [values, each] : vertexValues(*p)) {
            if (values->size() != points * each) {
                continue;
            }
            values->reserve((corners + ground->between.size()) * each);
            for (std::size_t n = ground->uncut->between; n < ground->between.size(); ++n) {
                const auto& b = ground->between[n];
                const std::size_t a = static_cast<std::size_t>(b.i) * ground->rows + b.j, next = a + ground->rows;
                const std::size_t at = values->size();
                for (std::size_t k = 0; k < each; ++k) {
                    const auto value = [&](std::size_t vertex) { return (*values)[vertex * each + k]; };
                    values->push_back((value(a) * (1 - b.fx) + value(next) * b.fx) * (1 - b.fy) +
                                      (value(a + 1) * (1 - b.fx) + value(next + 1) * b.fx) * b.fy);
                }
                if (values == &p->normals) {
                    float* normal = values->data() + at;
                    const float length = std::sqrt(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
                    for (std::size_t k = 0; length > 0 && k < 3; ++k) {
                        normal[k] /= length;
                    }
                }
            }
        }
        if (cells.empty() || isGrid(p)) {
            continue;
        }
        std::vector<std::uint32_t> kept;
        kept.reserve(p->indices.size());
        std::map<std::pair<std::uint32_t, std::uint32_t>, bool> drawn;
        for (std::size_t t = 0; t + 2 < p->indices.size(); t += 3) {
            const std::uint32_t lowest = std::min({p->indices[t], p->indices[t + 1], p->indices[t + 2]});
            const auto highest = std::max({p->indices[t], p->indices[t + 1], p->indices[t + 2]});
            const auto cell = highest < corners ? cells.find({lowest / ground->rows, lowest % ground->rows}) : cells.end();
            if (cell == cells.end()) {
                kept.insert(kept.end(), {p->indices[t], p->indices[t + 1], p->indices[t + 2]});
            } else if (drawn.try_emplace(cell->first, true).second) {
                kept.insert(kept.end(), cell->second.begin(), cell->second.end());
            }
        }
        p->indices = std::move(kept);
    }
    std::vector<std::size_t> changed;
    for (const int m : ground->meshes) {
        if (m >= 0 && static_cast<std::size_t>(m) < scene.meshes.size()) {
            changed.push_back(static_cast<std::size_t>(m));
        }
    }
    if (cells.empty()) {
        ground->uncut.reset();
    }
    scene.lotGround = std::move(ground);
    return changed;
}

} // namespace ts2::scene
