#include "scene/sim_subdivide.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <map>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ts2::scene {

namespace {

using Vec = std::array<double, 3>;

Vec add(const Vec& a, const Vec& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec sub(const Vec& a, const Vec& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec scale(const Vec& a, double s) { return {a[0] * s, a[1] * s, a[2] * s}; }
double dot(const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec cross(const Vec& a, const Vec& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
Vec normalized(const Vec& a) {
    const double length = std::sqrt(dot(a, a));
    return length > 1e-12 ? scale(a, 1 / length) : a;
}

Vec at(const std::vector<float>& v, std::uint32_t i) { return {v[i * 3], v[i * 3 + 1], v[i * 3 + 2]}; }
void put(std::vector<float>& v, std::uint32_t i, const Vec& x) {
    for (std::size_t k = 0; k < 3; ++k) {
        v[i * 3 + k] = static_cast<float>(x[k]);
    }
}

std::uint64_t edgeKey(std::uint32_t a, std::uint32_t b) {
    return (static_cast<std::uint64_t>(std::min(a, b)) << 32) | std::max(a, b);
}

// Appends a vertex halfway along the edge a-b to every per-vertex list of `p` but positions,
// normals and morphs, which the caller sets. Returns its index.
std::uint32_t appendMidpoint(Primitive& p, std::uint32_t a, std::uint32_t b) {
    const auto average = [&](std::vector<float>& v, std::size_t width, std::size_t count) {
        if (v.size() != count * width) {
            return;
        }
        for (std::size_t k = 0; k < width; ++k) {
            v.push_back(0.5f * (v[a * width + k] + v[b * width + k]));
        }
    };
    const std::size_t count = p.positions.size() / 3;
    p.positions.insert(p.positions.end(), 3, 0.0f);
    if (p.normals.size() == count * 3) {
        p.normals.insert(p.normals.end(), 3, 0.0f);
    }
    average(p.uvs, 2, count);
    average(p.alphas, 1, count);
    average(p.tangents, 3, count);
    average(p.colors, 3, count);
    average(p.lightUvs, 2, count);
    // On an eye only when both ends are.
    if (p.eyeUvs.size() == count * 2) {
        const bool eye = p.eyeUvs[a * 2] > 0.5f && p.eyeUvs[b * 2] > 0.5f;
        p.eyeUvs.push_back(eye ? 1.0f : 0.0f);
        p.eyeUvs.push_back(eye ? 0.5f * (p.eyeUvs[a * 2 + 1] + p.eyeUvs[b * 2 + 1]) : 0.0f);
    }
    // The ends' joint weights, halved and merged, the four strongest kept.
    if (p.joints.size() == count * 4 && p.weights.size() == count * 4) {
        std::map<std::uint8_t, float> sum;
        for (const std::uint32_t v : {a, b}) {
            for (std::size_t k = 0; k < 4; ++k) {
                if (p.joints[v * 4 + k] != 255 && p.weights[v * 4 + k] > 0) {
                    sum[p.joints[v * 4 + k]] += 0.5f * p.weights[v * 4 + k];
                }
            }
        }
        std::vector<std::pair<float, std::uint8_t>> strongest;
        for (const auto& [joint, weight] : sum) {
            strongest.push_back({weight, joint});
        }
        std::sort(strongest.begin(), strongest.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
        strongest.resize(std::min<std::size_t>(strongest.size(), 4));
        float total = 0;
        for (const auto& s : strongest) {
            total += s.first;
        }
        for (std::size_t k = 0; k < 4; ++k) {
            const bool used = k < strongest.size() && total > 0;
            p.joints.push_back(used ? strongest[k].second : 255);
            p.weights.push_back(used ? strongest[k].first / total : 0.0f);
        }
    }
    return static_cast<std::uint32_t>(count);
}

// The middle of the curved edge from p1 to p2 that their normals describe, as a point-normal
// triangle curves it (a cubic through both ends, leaving each square to its normal).
Vec curvedMiddle(const Vec& p1, const Vec& n1, const Vec& p2, const Vec& n2) {
    const Vec b210 = scale(sub(add(scale(p1, 2), p2), scale(n1, dot(sub(p2, p1), n1))), 1.0 / 3);
    const Vec b120 = scale(sub(add(scale(p2, 2), p1), scale(n2, dot(sub(p1, p2), n2))), 1.0 / 3);
    return scale(add(add(p1, p2), scale(add(b210, b120), 3)), 1.0 / 8);
}

// Normals closer than this, the cosine of 30 degrees, are one smooth surface. Further apart, the
// mesh means a hard edge there.
constexpr double kSmooth = 0.866;

// How much of Loop smoothing's inward pull is given back, measured against the original surface
// (the original vertices, and between them the curved edges). 0 is plain Loop, which thins fingers
// and chins and opens the corners of the mouth, 1 keeps the original volume.
constexpr double kKeptVolume = 0.5;

// In metres. Closer surfaces facing each other touch, such as closed lips.
constexpr double kTouching = 0.008;

// A morph moving a smoothed vertex less than this (in model units) and turning its normal less than
// kLeastTurn leaves it out, so the few streams a vertex has go to the morphs that show.
constexpr double kLeastMove = 1e-6;
constexpr double kLeastTurn = 1e-4;

std::atomic<bool> smoothSimsOn{false};

bool canSmooth(const Primitive& p) {
    const std::size_t n = p.positions.size() / 3;
    // Split, a primitive has four times the triangles and up to about twice the vertices, so one this
    // big would outgrow its 32-bit vertex numbers. No Sim's comes near it.
    constexpr std::size_t kMaxIndices = 1u << 26;
    if (n == 0 || p.normals.size() != p.positions.size() || p.indices.size() < 3 || p.indices.size() % 3 != 0 ||
        p.indices.size() > kMaxIndices || n > kMaxIndices) {
        return false;
    }
    return std::none_of(p.indices.begin(), p.indices.end(), [n](std::uint32_t k) { return k >= n; });
}

// How a primitive's surface is joined up, worked out once from its resting shape: vertices split at
// texture seams joined by place, and which edges are borders or creases.
struct Topology {
    std::size_t n = 0;                 // the original vertices
    std::vector<std::uint32_t> weld;   // each original vertex's place
    std::uint32_t welded = 0;          // the places
    std::vector<bool> hard, border;    // by place
    std::vector<double> kept;
    struct Edge {
        std::uint32_t a = 0, b = 0;    // places
        std::uint32_t across[2] = {0, 0};  // the third places of its two triangles
        bool sharp = false;            // a border or crease
    };
    std::vector<Edge> edges;
    std::unordered_map<std::uint64_t, std::uint32_t> edgeIndex;  // by its places
    std::vector<std::vector<std::uint32_t>> neighbours, sharp;   // by place
    std::vector<std::pair<std::uint32_t, std::uint32_t>> ends;   // each new vertex's edge, by vertex
    std::vector<std::uint32_t> newEdge;                           // each new vertex's edge, into edges
};

void keepTouching(Topology& t, const std::vector<Vec>& places, const std::vector<Vec>& normals) {
    t.kept.assign(t.welded, kKeptVolume);
    std::vector<std::uint32_t> byHeight;
    for (std::uint32_t i = 0; i < t.welded; ++i) {
        if (std::isfinite(places[i][2])) {
            byHeight.push_back(i);
        }
    }
    std::sort(byHeight.begin(), byHeight.end(), [&](std::uint32_t a, std::uint32_t b) { return places[a][2] < places[b][2]; });
    // A broken mesh can have every place at one height.
    std::size_t pairsLeft = 8'000'000;
    for (std::size_t i = 0; i < byHeight.size(); ++i) {
        const std::uint32_t a = byHeight[i];
        for (std::size_t j = i + 1; j < byHeight.size() && places[byHeight[j]][2] - places[a][2] < kTouching; ++j) {
            if (pairsLeft-- == 0) {
                return;
            }
            const std::uint32_t b = byHeight[j];
            const Vec apart = sub(places[b], places[a]);
            // Unlike the two sides of a thin part, each lies in front of the other.
            constexpr double kFacing = -0.3, kPassed = 0.0015;
            if (dot(apart, apart) < kTouching * kTouching && dot(normals[a], normals[b]) < kFacing &&
                dot(apart, normals[a]) > -kPassed && dot(apart, normals[b]) < kPassed) {
                t.kept[a] = t.kept[b] = 1;
            }
        }
    }
}

std::pair<std::vector<Vec>, std::vector<Vec>> weldedSurface(const Topology& t, const std::vector<float>& positions, const std::vector<float>& normals) {
    std::vector<Vec> places(t.welded), weldNormal(t.welded, Vec{0, 0, 0});
    std::vector<bool> seen(t.welded, false);
    for (std::uint32_t i = 0; i < t.n; ++i) {
        const std::uint32_t w = t.weld[i];
        if (!seen[w]) {
            places[w] = at(positions, i);
            seen[w] = true;
        }
        weldNormal[w] = add(weldNormal[w], at(normals, i));
    }
    for (auto& normal : weldNormal) {
        normal = normalized(normal);
    }
    return {std::move(places), std::move(weldNormal)};
}

Topology joinUp(const std::vector<float>& positions, const std::vector<float>& normals, const std::vector<std::uint32_t>& triangles) {
    Topology t;
    t.n = positions.size() / 3;
    t.weld.resize(t.n);
    std::map<std::array<float, 3>, std::uint32_t> placeIds;
    for (std::uint32_t i = 0; i < t.n; ++i) {
        const std::array<float, 3> place{positions[i * 3], positions[i * 3 + 1], positions[i * 3 + 2]};
        const auto [it, added] = placeIds.emplace(place, t.welded);
        t.weld[i] = it->second;
        if (added) {
            ++t.welded;
        }
    }
    // A place whose split vertices' normals disagree lies on a hard edge.
    t.hard.assign(t.welded, false);
    std::vector<Vec> first(t.welded);
    std::vector<bool> seen(t.welded, false);
    for (std::uint32_t i = 0; i < t.n; ++i) {
        const std::uint32_t w = t.weld[i];
        if (!seen[w]) {
            first[w] = at(normals, i);
            seen[w] = true;
        } else if (dot(first[w], at(normals, i)) < kSmooth) {
            t.hard[w] = true;
        }
    }
    struct EdgeUse {
        std::vector<std::uint32_t> across;  // each triangle's third place
        std::vector<std::uint64_t> split;   // the vertices each triangle has at the edge's ends
    };
    std::map<std::uint64_t, EdgeUse> uses;
    for (std::size_t k = 0; k < triangles.size(); k += 3) {
        for (std::size_t e = 0; e < 3; ++e) {
            const std::uint32_t a = triangles[k + e], b = triangles[k + (e + 1) % 3], c = triangles[k + (e + 2) % 3];
            auto& use = uses[edgeKey(t.weld[a], t.weld[b])];
            use.across.push_back(t.weld[c]);
            use.split.push_back(edgeKey(a, b));
        }
    }
    // Border edges (on one triangle, or more than two) stay where they are, so the mesh still
    // meets the ones beside it (the neck, the scalp, the mouth). A hard edge the mesh splits
    // along stays sharp as a crease.
    t.neighbours.resize(t.welded);
    t.sharp.resize(t.welded);
    t.border.assign(t.welded, false);
    for (const auto& [key, use] : uses) {
        Topology::Edge edge;
        edge.a = static_cast<std::uint32_t>(key >> 32);
        edge.b = static_cast<std::uint32_t>(key & 0xFFFFFFFF);
        const bool onBorder = use.across.size() != 2;
        const bool crease = !onBorder && t.hard[edge.a] && t.hard[edge.b] && use.split[0] != use.split[1];
        edge.sharp = onBorder || crease;
        if (!onBorder) {
            edge.across[0] = use.across[0];
            edge.across[1] = use.across[1];
        }
        t.neighbours[edge.a].push_back(edge.b);
        t.neighbours[edge.b].push_back(edge.a);
        if (edge.sharp) {
            t.sharp[edge.a].push_back(edge.b);
            t.sharp[edge.b].push_back(edge.a);
        }
        if (onBorder) {
            t.border[edge.a] = true;
            t.border[edge.b] = true;
        }
        t.edgeIndex[key] = static_cast<std::uint32_t>(t.edges.size());
        t.edges.push_back(edge);
    }
    const auto [places, weldNormal] = weldedSurface(t, positions, normals);
    keepTouching(t, places, weldNormal);
    return t;
}

// Where every vertex of the split mesh lies, the original ones first, when the original vertices
// lie at `positions` with unit `normals`.
std::vector<Vec> placeAll(const Topology& t, const std::vector<float>& positions, const std::vector<float>& normals) {
    const auto [original, weldNormal] = weldedSurface(t, positions, normals);
    std::vector<Vec> evenPlace = original;
    for (std::uint32_t v = 0; v < t.welded; ++v) {
        Vec smoothed = original[v];
        const auto& sharp = t.sharp[v];
        if (t.border[v] || (!sharp.empty() && sharp.size() != 2)) {
            continue;
        }
        if (sharp.size() == 2) {
            smoothed = add(scale(original[v], 0.75), scale(add(original[sharp[0]], original[sharp[1]]), 0.125));
        } else {
            const double k = static_cast<double>(t.neighbours[v].size());
            if (k < 3) {
                continue;
            }
            const double beta = k == 3 ? 3.0 / 16 : 3.0 / (8 * k);
            Vec sum{0, 0, 0};
            for (const std::uint32_t u : t.neighbours[v]) {
                sum = add(sum, original[u]);
            }
            smoothed = add(scale(original[v], 1 - k * beta), scale(sum, beta));
        }
        // Only in or out along the normal: sliding along the surface would drag the texture.
        evenPlace[v] = add(original[v], scale(weldNormal[v], dot(sub(smoothed, original[v]), weldNormal[v]) * (1 - t.kept[v])));
    }
    std::vector<Vec> out(t.n + t.ends.size());
    for (std::uint32_t i = 0; i < t.n; ++i) {
        out[i] = evenPlace[t.weld[i]];
    }
    std::vector<Vec> oddPlace(t.edges.size());
    for (std::size_t e = 0; e < t.edges.size(); ++e) {
        const auto& edge = t.edges[e];
        const Vec middle = scale(add(original[edge.a], original[edge.b]), 0.5);
        oddPlace[e] = middle;
        if (!edge.sharp) {
            // Raised off the edge's middle as far as Loop and the curved edge say, mixed by
            // the volume kept, and not moved along the surface.
            const double kept = std::max(t.kept[edge.a], t.kept[edge.b]);
            const Vec loop = add(scale(add(original[edge.a], original[edge.b]), 0.375),
                                 scale(add(original[edge.across[0]], original[edge.across[1]]), 0.125));
            const Vec curved = curvedMiddle(original[edge.a], weldNormal[edge.a], original[edge.b], weldNormal[edge.b]);
            const Vec up = normalized(add(weldNormal[edge.a], weldNormal[edge.b]));
            oddPlace[e] = add(middle, scale(up, dot(sub(loop, middle), up) * (1 - kept) + dot(sub(curved, middle), up) * kept));
        }
    }
    for (std::size_t j = 0; j < t.ends.size(); ++j) {
        out[t.n + j] = oddPlace[t.newEdge[j]];
    }
    return out;
}

// The normals of the split mesh with its vertices at `places`: the mesh's own, and on new vertices
// the middle of their edge's. The game's normals are smoothed by hand over folds such as the laugh
// lines, which normals worked out from the shape would deepen. Only where an edge's two normals
// nearly cancel out does a new vertex take the normal of its triangles.
std::vector<Vec> normalsAll(const Topology& t, const std::vector<Vec>& places, const std::vector<std::uint32_t>& indices,
                            const std::vector<float>& normals) {
    const std::size_t total = places.size();
    std::vector<Vec> faces(total, Vec{0, 0, 0});
    for (std::size_t k = 0; k < indices.size(); k += 3) {
        const std::uint32_t a = indices[k], b = indices[k + 1], c = indices[k + 2];
        const Vec face = cross(sub(places[b], places[a]), sub(places[c], places[a]));
        for (const std::uint32_t v : {a, b, c}) {
            faces[v] = add(faces[v], face);
        }
    }
    std::vector<Vec> out(total);
    for (std::uint32_t i = 0; i < total; ++i) {
        if (i < t.n) {
            out[i] = at(normals, i);
            continue;
        }
        const auto [a, b] = t.ends[i - t.n];
        const Vec middle = scale(add(at(normals, a), at(normals, b)), 0.5);
        out[i] = dot(middle, middle) > 0.25 ? normalized(middle) : normalized(faces[i]);
    }
    return out;
}

std::vector<std::uint32_t> splitTriangles(Topology& t, const std::vector<std::uint32_t>& triangles) {
    std::unordered_map<std::uint64_t, std::uint32_t> middles;
    const auto middle = [&](std::uint32_t a, std::uint32_t b) {
        const auto key = edgeKey(a, b);
        if (const auto it = middles.find(key); it != middles.end()) {
            return it->second;
        }
        t.ends.push_back({a, b});
        t.newEdge.push_back(t.edgeIndex.at(edgeKey(t.weld[a], t.weld[b])));
        return middles[key] = static_cast<std::uint32_t>(t.n + t.ends.size() - 1);
    };
    std::vector<std::uint32_t> out;
    out.reserve(triangles.size() * 4);
    for (std::size_t k = 0; k < triangles.size(); k += 3) {
        const std::uint32_t a = triangles[k], b = triangles[k + 1], c = triangles[k + 2];
        const std::uint32_t ab = middle(a, b), bc = middle(b, c), ca = middle(c, a);
        out.insert(out.end(), {a, ab, ca, ab, b, bc, ca, bc, c, ab, bc, ca});
    }
    return out;
}

std::vector<float> unitNormals(const Primitive& p) {
    std::vector<float> normals = p.normals;
    for (std::uint32_t i = 0; i < normals.size() / 3; ++i) {
        put(normals, i, normalized(at(normals, i)));
    }
    return normals;
}

} // namespace

struct SmoothFollow {
    Topology topology;
    std::vector<float> positions;
};

std::shared_ptr<const SmoothFollow> smoothFollow(const Primitive& unsmoothed) {
    if (!canSmooth(unsmoothed)) {
        return nullptr;
    }
    auto follow = std::make_shared<SmoothFollow>();
    follow->positions = unsmoothed.positions;
    follow->topology = joinUp(unsmoothed.positions, unitNormals(unsmoothed), unsmoothed.indices);
    splitTriangles(follow->topology, unsmoothed.indices);
    return follow;
}

std::size_t smoothedVertices(const SmoothFollow& follow) {
    return follow.topology.n + follow.topology.ends.size();
}

bool followSmoothing(const SmoothFollow& follow, const std::vector<float>& moves, const std::vector<float>& normals,
                     std::vector<float>& positions, std::vector<float>& smoothedNormals) {
    const Topology& t = follow.topology;
    const std::size_t total = smoothedVertices(follow);
    if (moves.size() != t.n * 3 || normals.size() != t.n * 3 || positions.size() != total * 3 || smoothedNormals.size() != total * 3) {
        return false;
    }
    std::vector<float> moved = follow.positions, unit = normals;
    for (std::uint32_t i = 0; i < t.n; ++i) {
        put(moved, i, add(at(moved, i), at(moves, i)));
        put(unit, i, normalized(at(normals, i)));
    }
    const std::vector<Vec> placed = placeAll(t, moved, unit);
    for (std::uint32_t i = 0; i < total; ++i) {
        put(positions, i, placed[i]);
        if (i < t.n) {
            put(smoothedNormals, i, normalized(at(normals, i)));
            continue;
        }
        const auto [a, b] = t.ends[i - t.n];
        const Vec middle = scale(add(normalized(at(normals, a)), normalized(at(normals, b))), 0.5);
        if (dot(middle, middle) > 0.25) {
            put(smoothedNormals, i, normalized(middle));
        }
    }
    return true;
}

void setSmoothSims(bool on) {
    smoothSimsOn = on;
}

bool smoothSims() {
    return smoothSimsOn;
}

void smoothSubdivide(Primitive& p) {
    if (!canSmooth(p)) {
        return;
    }
    const std::size_t n = p.positions.size() / 3;
    constexpr std::size_t streams = Primitive::kMorphStreams;
    const bool morphed = p.morphs.size() == n * streams && p.positionDeltas.size() == n * streams * 3 && p.normalDeltas.size() == n * streams * 3;
    const std::vector<std::uint32_t> triangles = p.indices;
    const std::vector<float> positions = p.positions;
    const std::vector<float> normals = unitNormals(p);
    Topology t = joinUp(positions, normals, triangles);
    p.indices = splitTriangles(t, triangles);
    for (const auto& [a, b] : t.ends) {
        appendMidpoint(p, a, b);
    }

    const std::vector<Vec> rest = placeAll(t, positions, normals);
    const std::vector<Vec> restNormals = normalsAll(t, rest, p.indices, normals);
    const std::size_t total = rest.size();
    for (std::uint32_t i = 0; i < total; ++i) {
        put(p.positions, i, rest[i]);
        put(p.normals, i, restNormals[i]);
    }
    if (!morphed) {
        return;
    }

    // Each morph's deltas made anew: the morphed mesh smoothed, less the resting mesh smoothed. Only
    // moving the smoothed vertices as their ends move would keep the resting shape's rounding as
    // the face changes, which shows as lumps at the lips and mouth corners. A vertex keeps the
    // morphs that move it most, as many as it has streams.
    struct Stream {
        double strength = 0;
        std::uint8_t morph = Primitive::kNoMorph;
        Vec position{0, 0, 0}, normal{0, 0, 0};
    };
    std::vector<std::array<Stream, streams>> kept(total);
    std::vector<bool> present(Primitive::kNoMorph, false);
    for (const std::uint8_t morph : p.morphs) {
        if (morph != Primitive::kNoMorph) {
            present[morph] = true;
        }
    }
    std::vector<float> morphedPositions(n * 3), normalDeltas(n * 3);
    for (std::size_t morph = 0; morph < present.size(); ++morph) {
        if (!present[morph]) {
            continue;
        }
        morphedPositions.assign(positions.begin(), positions.end());
        std::fill(normalDeltas.begin(), normalDeltas.end(), 0.0f);
        for (std::uint32_t i = 0; i < n; ++i) {
            for (std::size_t s = 0; s < streams; ++s) {
                const std::uint32_t slot = static_cast<std::uint32_t>(i * streams + s);
                if (p.morphs[slot] == morph) {
                    put(morphedPositions, i, add(at(positions, i), at(p.positionDeltas, slot)));
                    put(normalDeltas, i, at(p.normalDeltas, slot));
                    break;
                }
            }
        }
        // The normals' deltas are the mesh's own, carried over as the other vertex data is. Normals
        // worked out from the morphed shape would show folds where a morph's reach ends, which the
        // mesh's own normal deltas smooth over.
        std::vector<float> morphedNormals = normals;
        for (std::uint32_t i = 0; i < n; ++i) {
            put(morphedNormals, i, normalized(add(at(normals, i), at(normalDeltas, i))));
        }
        const std::vector<Vec> moved = placeAll(t, morphedPositions, morphedNormals);
        for (std::uint32_t i = 0; i < total; ++i) {
            const Vec position = sub(moved[i], rest[i]);
            const Vec normal = i < n ? at(normalDeltas, i)
                                     : scale(add(at(normalDeltas, t.ends[i - n].first), at(normalDeltas, t.ends[i - n].second)), 0.5);
            const double move = std::sqrt(dot(position, position)), turn = std::sqrt(dot(normal, normal));
            if (move < kLeastMove && turn < kLeastTurn) {
                continue;
            }
            // The weakest kept stream gives way to a stronger one.
            auto& slots = kept[i];
            auto weakest = std::min_element(slots.begin(), slots.end(), [](const Stream& x, const Stream& y) { return x.strength < y.strength; });
            const double strength = move + kLeastMove / kLeastTurn * turn;
            if (weakest->morph == Primitive::kNoMorph || strength > weakest->strength) {
                *weakest = {strength, static_cast<std::uint8_t>(morph), position, normal};
            }
        }
    }
    p.morphs.assign(total * streams, Primitive::kNoMorph);
    p.positionDeltas.assign(total * streams * 3, 0.0f);
    p.normalDeltas.assign(total * streams * 3, 0.0f);
    for (std::uint32_t i = 0; i < total; ++i) {
        for (std::size_t s = 0; s < streams; ++s) {
            const Stream& stream = kept[i][s];
            if (stream.morph == Primitive::kNoMorph) {
                continue;
            }
            const std::uint32_t slot = static_cast<std::uint32_t>(i * streams + s);
            p.morphs[slot] = stream.morph;
            put(p.positionDeltas, slot, stream.position);
            put(p.normalDeltas, slot, stream.normal);
        }
    }
}

} // namespace ts2::scene
