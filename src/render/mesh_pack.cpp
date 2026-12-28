#include "render/mesh_pack.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <map>
#include <utility>

namespace ts2::render {

std::optional<std::array<float, 4>> flatPlane(const scene::Primitive& p) {
    const std::size_t n = p.positions.size() / 3;
    const auto at = [&](std::uint32_t k) { return std::array<double, 3>{p.positions[k * 3], p.positions[k * 3 + 1], p.positions[k * 3 + 2]}; };
    // The triangles' cross products summed: a normal weighted by area, and their corners' middle.
    std::array<double, 3> normal{}, middle{};
    double area = 0;
    for (std::size_t t = 0; t + 2 < p.indices.size(); t += 3) {
        if (p.indices[t] >= n || p.indices[t + 1] >= n || p.indices[t + 2] >= n) {
            return std::nullopt;
        }
        const auto a = at(p.indices[t]), b = at(p.indices[t + 1]), c = at(p.indices[t + 2]);
        const std::array<double, 3> u{b[0] - a[0], b[1] - a[1], b[2] - a[2]}, v{c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        const std::array<double, 3> cross{u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
        const double twice = std::sqrt(cross[0] * cross[0] + cross[1] * cross[1] + cross[2] * cross[2]);
        for (std::size_t k = 0; k < 3; ++k) {
            normal[k] += cross[k];
            middle[k] += twice * (a[k] + b[k] + c[k]) / 3;
        }
        area += twice;
    }
    const double length = std::sqrt(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
    if (!(area > 1e-12) || !(length > 1e-6 * area) || !std::isfinite(length)) {
        return std::nullopt;
    }
    for (std::size_t k = 0; k < 3; ++k) {
        normal[k] /= length;
        middle[k] /= area;
    }
    const double offset = -(normal[0] * middle[0] + normal[1] * middle[1] + normal[2] * middle[2]);
    // A millimetre off its plane is still flat. A bent surface would mirror two ways at once.
    constexpr double kFlat = 0.001;
    for (std::size_t k = 0; k < n; ++k) {
        const auto q = at(static_cast<std::uint32_t>(k));
        if (std::abs(normal[0] * q[0] + normal[1] * q[1] + normal[2] * q[2] + offset) > kFlat) {
            return std::nullopt;
        }
    }
    return std::array<float, 4>{static_cast<float>(normal[0]), static_cast<float>(normal[1]), static_cast<float>(normal[2]), static_cast<float>(offset)};
}

std::vector<GpuPrimitive::Patch> trianglePatches(const scene::Primitive& p, const std::array<float, 3>& low, const std::array<float, 3>& high) {
    constexpr std::size_t kSquares = 32;
    const bool faded = p.alphas.size() == p.positions.size() / 3;
    std::vector<std::optional<GpuPrimitive::Patch>> squares(kSquares * kSquares);
    const auto square = [&](const float* at, std::size_t axis) {
        const float across = high[axis] - low[axis];
        const float share = across > 0 ? std::clamp((at[axis] - low[axis]) / across, 0.0f, 1.0f) : 0.0f;
        return std::min(static_cast<std::size_t>(share * static_cast<float>(kSquares)), kSquares - 1);
    };
    for (std::size_t t = 0; t + 3 <= p.indices.size(); t += 3) {
        const std::uint32_t* corners = &p.indices[t];
        if (faded && std::all_of(corners, corners + 3, [&](std::uint32_t k) { return p.alphas[k] <= 0; })) {
            continue;
        }
        const float* first = &p.positions[std::size_t{corners[0]} * 3];
        auto& patch = squares[square(first, 1) * kSquares + square(first, 0)];
        if (!patch) {
            patch = GpuPrimitive::Patch{{first[0], first[1], first[2]}, {first[0], first[1], first[2]}};
        }
        for (std::size_t c = 1; c < 3; ++c) {
            const float* at = &p.positions[std::size_t{corners[c]} * 3];
            for (std::size_t k = 0; k < 3; ++k) {
                patch->low[k] = std::min(patch->low[k], at[k]);
                patch->high[k] = std::max(patch->high[k], at[k]);
            }
        }
    }
    std::vector<GpuPrimitive::Patch> patches;
    for (const auto& patch : squares) {
        if (patch) {
            patches.push_back(*patch);
        }
    }
    return patches;
}

std::optional<int> onlyJoint(const scene::Primitive& p) {
    constexpr float kWhole = 0.999f;
    constexpr std::uint8_t kNoJoint = 255;
    const std::size_t n = p.positions.size() / 3;
    if (n == 0 || p.joints.size() != n * 4 || p.weights.size() != n * 4) {
        return std::nullopt;
    }
    std::optional<int> joint;
    for (std::size_t i = 0; i < n; ++i) {
        std::optional<int> own;
        for (std::size_t k = 0; k < 4; ++k) {
            const std::uint8_t j = p.joints[i * 4 + k];
            if (j != kNoJoint && p.weights[i * 4 + k] > kWhole) {
                own = j;
            }
        }
        if (!own || (joint && *joint != *own)) {
            return std::nullopt;
        }
        joint = own;
    }
    return joint;
}

std::vector<float> vertexCurvature(const scene::Primitive& p) {
    const std::size_t n = p.positions.size() / 3;
    if (n == 0 || p.normals.size() != p.positions.size() || p.indices.size() % 3 != 0) {
        return {};
    }
    std::vector<double> sum(n, 0.0);
    std::vector<std::uint32_t> edges(n, 0);
    const auto normal = [&](std::uint32_t k) {
        std::array<double, 3> v{p.normals[k * 3], p.normals[k * 3 + 1], p.normals[k * 3 + 2]};
        const double length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        if (length > 1e-12) {
            for (auto& c : v) {
                c /= length;
            }
        }
        return v;
    };
    const auto addEdge = [&](std::uint32_t a, std::uint32_t b) {
        if (a >= n || b >= n) {
            return;
        }
        double along = 0, turn = 0;
        const auto na = normal(a), nb = normal(b);
        for (std::size_t k = 0; k < 3; ++k) {
            const double d = static_cast<double>(p.positions[a * 3 + k]) - p.positions[b * 3 + k];
            along += d * d;
            turn += (na[k] - nb[k]) * (na[k] - nb[k]);
        }
        // Edges shorter than a tenth of a millimetre say nothing reliable about the bend.
        if (!(along > 1e-8) || !std::isfinite(along) || !std::isfinite(turn)) {
            return;
        }
        const double bend = std::sqrt(turn / along);
        sum[a] += bend;
        sum[b] += bend;
        ++edges[a];
        ++edges[b];
    };
    for (std::size_t t = 0; t + 2 < p.indices.size(); t += 3) {
        addEdge(p.indices[t], p.indices[t + 1]);
        addEdge(p.indices[t + 1], p.indices[t + 2]);
        addEdge(p.indices[t + 2], p.indices[t]);
    }
    // Vertices at one place (split where the texture has a seam) share the mean over all their
    // edges. Each copy sees only its own side's edges, and on its own would bend differently from
    // the copy beside it, drawing the seam as a line in what uses the curvature.
    std::map<std::array<float, 3>, std::pair<double, std::uint32_t>> byPlace;
    for (std::size_t k = 0; k < n; ++k) {
        auto& [placeSum, placeEdges] = byPlace[{p.positions[k * 3], p.positions[k * 3 + 1], p.positions[k * 3 + 2]}];
        placeSum += sum[k];
        placeEdges += edges[k];
    }
    std::vector<float> out(n, 0.0f);
    for (std::size_t k = 0; k < n; ++k) {
        const auto& [placeSum, placeEdges] = byPlace[{p.positions[k * 3], p.positions[k * 3 + 1], p.positions[k * 3 + 2]}];
        out[k] = placeEdges > 0 ? static_cast<float>(placeSum / placeEdges) : 0.0f;
    }
    return out;
}

std::uint16_t halfFloat(float f) {
    const std::uint32_t bits = std::bit_cast<std::uint32_t>(f);
    const auto sign = static_cast<std::uint16_t>((bits >> 16) & 0x8000);
    const std::uint32_t magnitude = bits & 0x7FFFFFFF;
    if (magnitude >= 0x7F800000) {
        return static_cast<std::uint16_t>(sign | 0x7C00 | (magnitude > 0x7F800000 ? 0x200 : 0));
    }
    if (magnitude >= 0x477FF000) {
        return static_cast<std::uint16_t>(sign | 0x7C00);  // past the largest half, 65504
    }
    if (magnitude < 0x38800000) {
        // Below the smallest normal half: a subnormal, or 0.
        if (magnitude < 0x33000000) {
            return sign;
        }
        const std::uint32_t mantissa = (magnitude & 0x7FFFFF) | 0x800000;
        const std::uint32_t shift = 126 - (magnitude >> 23);
        std::uint32_t half = mantissa >> shift;
        const std::uint32_t rest = mantissa & ((1u << shift) - 1), halfway = 1u << (shift - 1);
        if (rest > halfway || (rest == halfway && (half & 1) != 0)) {
            ++half;
        }
        return static_cast<std::uint16_t>(sign | half);
    }
    std::uint32_t half = ((magnitude >> 13) - (112u << 10));
    const std::uint32_t rest = magnitude & 0x1FFF;
    if (rest > 0x1000 || (rest == 0x1000 && (half & 1) != 0)) {
        ++half;
    }
    return static_cast<std::uint16_t>(sign | half);
}

namespace {

void putHalves(const float* from, std::uint8_t* out) {
    const std::uint16_t h[4] = {halfFloat(from[0]), halfFloat(from[1]), halfFloat(from[2]), 0};
    std::memcpy(out, h, sizeof h);
}

} // namespace

void gpuBase(const float* v, std::uint8_t* out) {
    std::memcpy(out, v, 3 * sizeof(float));
    putHalves(v + 3, out + kGpuNormalOffset);
    std::memcpy(out + kGpuUvOffset, v + 6, 3 * sizeof(float));  // texture coordinates and alpha
}

void gpuExtra(const float* v, std::uint8_t* out) {
    std::memcpy(out + kGpuLightUvOffset, v + 9, 2 * sizeof(float));
    for (int c = 0; c < 3; ++c) {
        out[kGpuColorOffset + c] = static_cast<std::uint8_t>(std::lround(std::clamp(v[11 + c], 0.0f, 1.0f) * 255.0f));
    }
    out[kGpuColorOffset + 3] = 255;
    putHalves(v + 14, out + kGpuTangentOffset);
}

bool hasExtra(const float* v) {
    std::uint8_t mine[kGpuExtraBytes], plain[kGpuExtraBytes];
    float none[kVertexFloats] = {};
    std::fill_n(none + 11, 3, 1.0f);
    gpuExtra(v, mine);
    gpuExtra(none, plain);
    return std::memcmp(mine, plain, kGpuExtraBytes) != 0;
}

GpuStreams gpuStreams(std::span<const float> vertices, std::span<GpuPrimitive* const> primitives) {
    const std::size_t count = vertices.size() / kVertexFloats;
    GpuStreams out;
    out.base.resize(count * kGpuVertexBytes);
    for (std::size_t i = 0; i < count; ++i) {
        gpuBase(&vertices[i * kVertexFloats], &out.base[i * kGpuVertexBytes]);
    }
    std::size_t extras = 0, plain = 0;
    for (GpuPrimitive* p : primitives) {
        p->ownExtras = false;
        const std::size_t first = p->firstVertex, end = std::min<std::size_t>(first + p->vertices, count);
        for (std::size_t v = first; v < end && !p->ownExtras; ++v) {
            p->ownExtras = hasExtra(&vertices[v * kVertexFloats]);
        }
        if (!p->ownExtras) {
            plain = std::max<std::size_t>(plain, p->vertices);
            continue;
        }
        p->firstExtra = static_cast<std::uint32_t>(extras);
        out.extras.resize((extras + end - first) * kGpuExtraBytes);
        for (std::size_t v = first; v < end; ++v, ++extras) {
            gpuExtra(&vertices[v * kVertexFloats], &out.extras[extras * kGpuExtraBytes]);
        }
    }
    plain = std::max<std::size_t>(plain, 1);  // so the stream is never empty
    float none[kVertexFloats] = {};
    std::fill_n(none + 11, 3, 1.0f);
    const auto shared = static_cast<std::uint32_t>(extras);
    out.extras.resize((extras + plain) * kGpuExtraBytes);
    for (std::size_t v = 0; v < plain; ++v) {
        gpuExtra(none, &out.extras[(shared + v) * kGpuExtraBytes]);
    }
    for (GpuPrimitive* p : primitives) {
        if (!p->ownExtras) {
            p->firstExtra = shared;
        }
    }
    return out;
}

std::vector<GpuPrimitive*> primitivesOf(std::vector<GpuMesh>& meshes, const std::vector<bool>* skip) {
    std::vector<GpuPrimitive*> out;
    for (std::size_t m = 0; m < meshes.size(); ++m) {
        if (skip != nullptr && m < skip->size() && (*skip)[m]) {
            continue;
        }
        for (auto& p : meshes[m].primitives) {
            out.push_back(&p);
        }
    }
    return out;
}

void packVertex(const scene::Primitive& p, std::size_t i, float* v) {
    const std::size_t n = p.positions.size() / 3;
    std::fill_n(v, kVertexFloats, 0.0f);
    std::copy_n(&p.positions[i * 3], 3, v);
    if (p.normals.size() == p.positions.size()) {
        std::copy_n(&p.normals[i * 3], 3, v + 3);
    } else {
        v[5] = 1;
    }
    if (p.uvs.size() == n * 2) {
        std::copy_n(&p.uvs[i * 2], 2, v + 6);
    }
    v[8] = p.alphas.size() == n ? p.alphas[i] : 1.0f;
    if (p.lightUvs.size() == n * 2) {
        std::copy_n(&p.lightUvs[i * 2], 2, v + 9);
    }
    if (p.colors.size() == n * 3) {
        std::copy_n(&p.colors[i * 3], 3, v + 11);
    } else {
        std::fill_n(v + 11, 3, 1.0f);
    }
    if (p.tangents.size() == n * 3) {
        std::copy_n(&p.tangents[i * 3], 3, v + 14);
    }
}

GpuMesh packMesh(const scene::Mesh& mesh, std::span<const scene::Material> materials, std::uint32_t buffers, MeshData& data) {
    GpuMesh gm;
    for (const auto& p : mesh.primitives) {
        const std::size_t n = p.positions.size() / 3;
        if (n == 0 || p.indices.empty()) {
            continue;
        }
        // The scene builders check their indices. This keeps the GPU from ever reading past the
        // vertices should one be missed.
        if (std::any_of(p.indices.begin(), p.indices.end(), [n](std::uint32_t k) { return k >= n; })) {
            continue;
        }
        const bool skinned = p.joints.size() == n * 4 && p.weights.size() == n * 4;
        // A GPU buffer's size is 32-bit: a scene too big for that leaves out the rest of its primitives.
        constexpr std::size_t kMaxBytes = 0x7FFFFFFF;
        std::size_t indexCount = p.indices.size();
        for (const auto& list : p.lighter) {
            indexCount += list.indices.size();
        }
        if ((data.vertices.size() + n * kVertexFloats) * sizeof(float) > kMaxBytes ||
            (data.indices.size() + indexCount) * sizeof(std::uint32_t) > kMaxBytes || (data.skin.size() + n * kSkinBytes) > kMaxBytes ||
            (data.morphs.size() + n * kMorphVertexFloats) * sizeof(float) > kMaxBytes) {
            data.tooBig = true;
            continue;
        }
        GpuPrimitive g;
        g.buffers = buffers;
        g.firstVertex = static_cast<std::uint32_t>(data.vertices.size() / kVertexFloats);
        g.firstIndex = static_cast<std::uint32_t>(data.indices.size());
        data.vertices.resize(data.vertices.size() + n * kVertexFloats, 0.0f);
        // A skinned Sim surface has no light map, so its first light-map coordinate holds its
        // curvature instead, for soft skin light.
        const bool simSurface = skinned && p.lightUvs.empty() && p.material >= 0 && static_cast<std::size_t>(p.material) < materials.size() &&
                                materials[static_cast<std::size_t>(p.material)].simLighting;
        const std::vector<float> curvature = simSurface ? vertexCurvature(p) : std::vector<float>{};
        for (std::size_t i = 0; i < n; ++i) {
            float* v = &data.vertices[(g.firstVertex + i) * kVertexFloats];
            packVertex(p, i, v);
            if (p.lightUvs.size() != n * 2 && curvature.size() == n) {
                v[9] = curvature[i];
            }
        }
        data.indices.insert(data.indices.end(), p.indices.begin(), p.indices.end());
        g.count = static_cast<unsigned>(p.indices.size());
        for (const auto& list : p.lighter) {
            if (std::ranges::any_of(list.indices, [n](std::uint32_t k) { return k >= n; })) {
                break;
            }
            g.lighter.push_back({list.distance, static_cast<unsigned>(data.indices.size()) - g.firstIndex, static_cast<unsigned>(list.indices.size())});
            data.indices.insert(data.indices.end(), list.indices.begin(), list.indices.end());
        }
        g.vertices = static_cast<unsigned>(n);
        g.material = p.material >= 0 && static_cast<std::size_t>(p.material) < materials.size() ? p.material : -1;
        g.lightMapped = p.lightUvs.size() == n * 2;
        g.vertexColors = p.alphas.size() == n;
        g.tangents = p.tangents.size() == n * 3 && p.uvs.size() == n * 2;
        g.source = static_cast<std::size_t>(&p - mesh.primitives.data());
        g.shadowGroup = scene::objectshadow::isShadowGroup(p.group);
        g.noShadow = p.noShadow;
        g.wallShadow = scene::objectshadow::wallShadowOf(p.group);
        g.alphaSort = p.alphaSort;
        g.groupIndex = p.groupIndex;
        g.low = {p.positions[0], p.positions[1], p.positions[2]};
        g.high = g.low;
        for (std::size_t i = 1; i < n; ++i) {
            for (std::size_t k = 0; k < 3; ++k) {
                g.low[k] = std::min(g.low[k], p.positions[i * 3 + k]);
                g.high[k] = std::max(g.high[k], p.positions[i * 3 + k]);
            }
        }
        if (skinned) {
            g.skinned = true;
            g.firstSkin = static_cast<std::uint32_t>(data.skin.size());
            data.skin.resize(data.skin.size() + n * kSkinBytes);
            constexpr std::size_t streams = scene::Primitive::kMorphStreams;
            const bool morphed = p.morphs.size() == n * streams && p.positionDeltas.size() == n * streams * 3 &&
                                 p.normalDeltas.size() == n * streams * 3 && !mesh.morphs.empty();
            g.skinBounded = true;
            g.morphLow = g.low;
            g.morphHigh = g.high;
            for (std::size_t i = 0; i < n; ++i) {
                float sum = 0;
                for (std::size_t k = 0; k < 4; ++k) {
                    const float w = p.weights[i * 4 + k];
                    const std::uint8_t j = p.joints[i * 4 + k];
                    if (!std::isfinite(w) || w < 0) {
                        g.skinBounded = false;
                    } else if (j != 255 && w > 0) {
                        sum += w;
                        g.mostJoint = std::max(g.mostJoint, j);
                    }
                }
                g.skinBounded = g.skinBounded && sum <= 1.0001f;
                std::array<float, 3> lo{}, hi{};
                for (std::size_t s = i * streams; morphed && s < (i + 1) * streams; ++s) {
                    if (p.morphs[s] < mesh.morphs.size()) {
                        for (std::size_t k = 0; k < 3; ++k) {
                            lo[k] += std::min(0.0f, p.positionDeltas[s * 3 + k]);
                            hi[k] += std::max(0.0f, p.positionDeltas[s * 3 + k]);
                        }
                    }
                }
                for (std::size_t k = 0; k < 3; ++k) {
                    g.morphLow[k] = std::min(g.morphLow[k], p.positions[i * 3 + k] + lo[k]);
                    g.morphHigh[k] = std::max(g.morphHigh[k], p.positions[i * 3 + k] + hi[k]);
                }
            }
            for (std::size_t i = 0; i < n; ++i) {
                std::uint8_t* at = &data.skin[g.firstSkin + i * kSkinBytes];
                std::memcpy(at, &p.joints[i * 4], 4);
                std::memcpy(at + 4, &p.weights[i * 4], 4 * sizeof(float));
                // Only vertices a morph moves get morph data.
                std::uint32_t morphVertex = kNoMorphVertex;
                const bool moves = morphed && std::any_of(&p.morphs[i * streams], &p.morphs[i * streams] + streams, [&](std::uint8_t m) {
                    return m < mesh.morphs.size();
                });
                if (moves && data.morphs.size() / kMorphVertexFloats < kNoMorphVertex) {
                    morphVertex = static_cast<std::uint32_t>(data.morphs.size() / kMorphVertexFloats);
                    for (std::size_t k = 0; k < streams; ++k) {
                        const std::size_t s = i * streams + k;
                        const bool used = p.morphs[s] < mesh.morphs.size();
                        data.morphs.insert(data.morphs.end(), {used ? p.positionDeltas[s * 3] : 0.0f, used ? p.positionDeltas[s * 3 + 1] : 0.0f,
                                                               used ? p.positionDeltas[s * 3 + 2] : 0.0f, used ? static_cast<float>(p.morphs[s]) : 0.0f});
                    }
                    for (std::size_t k = 0; k < streams; ++k) {
                        const std::size_t s = i * streams + k;
                        const bool used = p.morphs[s] < mesh.morphs.size();
                        data.morphs.insert(data.morphs.end(), {used ? p.normalDeltas[s * 3] : 0.0f, used ? p.normalDeltas[s * 3 + 1] : 0.0f,
                                                               used ? p.normalDeltas[s * 3 + 2] : 0.0f, 0.0f});
                    }
                }
                std::memcpy(at + 4 + 4 * sizeof(float), &morphVertex, sizeof morphVertex);
                if (p.eyeUvs.size() == n * 2) {
                    std::memcpy(at + kSkinEyeOffset, &p.eyeUvs[i * 2], 2 * sizeof(float));
                }
            }
        }
        const auto finite = [](const std::array<float, 3>& a) { return std::isfinite(a[0]) && std::isfinite(a[1]) && std::isfinite(a[2]); };
        g.hasBox = finite(g.low) && finite(g.high);
        if (g.material >= 0 && materials[static_cast<std::size_t>(g.material)].mirror) {
            const std::optional<int> joint = g.skinned ? onlyJoint(p) : std::optional<int>(-1);
            const auto plane = p.mirrorPlane ? p.mirrorPlane : flatPlane(p);
            if (joint && plane) {
                g.mirror = true;
                g.plane = *plane;
                g.glassJoint = *joint;
            }
        }
        g.cullable = !g.skinned && g.hasBox;
        if (g.cullable && g.material >= 0 && materials[static_cast<std::size_t>(g.material)].skirtSea) {
            g.patches = trianglePatches(p, g.low, g.high);
        }
        if (g.cullable) {
            for (std::size_t k = 0; k < 3; ++k) {
                gm.low[k] = gm.anyCullable ? std::min(gm.low[k], g.low[k]) : g.low[k];
                gm.high[k] = gm.anyCullable ? std::max(gm.high[k], g.high[k]) : g.high[k];
            }
            gm.anyCullable = true;
        }
        gm.primitives.push_back(g);
    }
    return gm;
}

} // namespace ts2::render
