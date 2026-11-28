// Not in the original game: the Sims' part of bounce light. Each Sim sends light from a ball for each
// joint of its meshes, where the vertices that joint moves most lie, in their outfit's colour there.

#include "scene/lit_ground.hpp"

#include "scene/rig.hpp"
#include "scene/scene.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <map>
#include <unordered_map>

namespace ts2::scene::litground {

namespace {

// Joints moving fewer of a mesh's vertices than this (fingers, the eyes) send nothing.
constexpr int kFewestVertices = 12;
// Past this many balls in all, the rest send nothing (see SimBalls).
constexpr std::size_t kMostBalls = 512;

// A texel of an image at (u, v), wrapped, from a level at most 64 texels across. White when it holds
// none it can read.
Color texelAt(const Image& image, float u, float v) {
    u -= std::floor(u);
    v -= std::floor(v);
    if (image.blockFormat != 0 && !image.blockLevels.empty()) {
        std::uint32_t w = image.width, h = image.height;
        std::size_t level = 0;
        while (level + 1 < image.blockLevels.size() && w > 64) {
            w = std::max(1u, w / 2);
            h = std::max(1u, h / 2);
            ++level;
        }
        const auto& data = image.blockLevels[level];
        const std::uint32_t across = std::max(1u, (w + 3) / 4);
        const std::uint32_t x = std::min(w - 1, static_cast<std::uint32_t>(u * w)), y = std::min(h - 1, static_cast<std::uint32_t>(v * h));
        const std::size_t size = image.blockFormat == kDxt1 ? 8 : 16;
        const std::size_t at = (static_cast<std::size_t>(y / 4) * across + x / 4) * size + (image.blockFormat == kDxt1 ? 0 : 8);
        if (at + 8 > data.size()) return {1, 1, 1};
        const std::uint8_t* b = data.data() + at;
        auto unpack = [](unsigned c) {
            return Color{static_cast<float>((c >> 11) & 31) / 31, static_cast<float>((c >> 5) & 63) / 63, static_cast<float>(c & 31) / 31};
        };
        const unsigned c0 = b[0] | (b[1] << 8), c1 = b[2] | (b[3] << 8);
        const Color a = unpack(c0), z = unpack(c1);
        const unsigned index = (b[4 + (y % 4)] >> ((x % 4) * 2)) & 3;
        const bool four = c0 > c1 || image.blockFormat != kDxt1;
        Color out{};
        for (std::size_t k = 0; k < 3; ++k) {
            out[k] = index == 0 ? a[k] : index == 1 ? z[k] : four ? (index == 2 ? (2 * a[k] + z[k]) / 3 : (a[k] + 2 * z[k]) / 3) : (index == 2 ? (a[k] + z[k]) / 2 : 0.0f);
        }
        return out;
    }
    const std::vector<std::uint8_t>* pixels = &image.rgba;
    std::uint32_t w = image.width, h = image.height;
    for (const auto& smaller : image.smallerLevels) {
        if (w <= 64) break;
        w = std::max(1u, w / 2);
        h = std::max(1u, h / 2);
        pixels = &smaller;
    }
    const std::uint32_t x = std::min(w - 1, static_cast<std::uint32_t>(u * w)), y = std::min(h - 1, static_cast<std::uint32_t>(v * h));
    const std::size_t i = (static_cast<std::size_t>(y) * w + x) * 4;
    if (w == 0 || i + 3 >= pixels->size()) return {1, 1, 1};
    return {(*pixels)[i] / 255.0f, (*pixels)[i + 1] / 255.0f, (*pixels)[i + 2] / 255.0f};
}

// A joint's ball in a mesh at rest: where its vertices lie on average, how far they spread, and their
// colour.
struct RestBall {
    std::size_t joint = 0;  // into the mesh's skin
    float centre[3] = {0, 0, 0};
    float radius = 0;
    Color color{0, 0, 0};
};

// The balls of a mesh's joints, from the vertices each joint moves most.
std::vector<RestBall> restBalls(const Scene& scene, const Mesh& mesh) {
    struct Sum {
        double position[3] = {0, 0, 0}, squared = 0, color[3] = {0, 0, 0};
        int count = 0;
    };
    std::vector<Sum> sums(mesh.skin.size());
    for (const auto& p : mesh.primitives) {
        const std::size_t vertices = p.positions.size() / 3;
        if (p.joints.size() != vertices * 4 || p.weights.size() != vertices * 4) continue;
        const Material* m = p.material >= 0 && static_cast<std::size_t>(p.material) < scene.materials.size() ? &scene.materials[static_cast<std::size_t>(p.material)] : nullptr;
        if (m && m->alpha != AlphaMode::Opaque && m->alpha != AlphaMode::Mask) continue;
        const Image* image = m && m->image >= 0 && static_cast<std::size_t>(m->image) < scene.images.size() ? &scene.images[static_cast<std::size_t>(m->image)] : nullptr;
        const bool uvs = p.uvs.size() == vertices * 2;
        for (std::size_t v = 0; v < vertices; ++v) {
            std::size_t best = 0;
            for (std::size_t k = 1; k < 4; ++k) {
                if (p.weights[v * 4 + k] > p.weights[v * 4 + best]) best = k;
            }
            const std::size_t joint = p.joints[v * 4 + best];
            if (joint >= sums.size() || !(p.weights[v * 4 + best] > 0)) continue;
            Color c = image && uvs ? texelAt(*image, p.uvs[v * 2], p.uvs[v * 2 + 1]) : Color{1, 1, 1};
            for (std::size_t k = 0; k < 3; ++k) c[k] *= m ? m->color[k] : 1.0f;
            auto& s = sums[joint];
            for (std::size_t k = 0; k < 3; ++k) {
                s.position[k] += p.positions[v * 3 + k];
                s.color[k] += c[k];
            }
            s.squared += p.positions[v * 3] * p.positions[v * 3] + p.positions[v * 3 + 1] * p.positions[v * 3 + 1] + p.positions[v * 3 + 2] * p.positions[v * 3 + 2];
            ++s.count;
        }
    }
    std::vector<RestBall> out;
    for (std::size_t j = 0; j < sums.size(); ++j) {
        const auto& s = sums[j];
        if (s.count < kFewestVertices) continue;
        RestBall b;
        b.joint = j;
        double middle2 = 0;
        for (std::size_t k = 0; k < 3; ++k) {
            b.centre[k] = static_cast<float>(s.position[k] / s.count);
            middle2 += b.centre[k] * b.centre[k];
            b.color[k] = static_cast<float>(s.color[k] / s.count);
        }
        // The vertices' root mean square distance from their middle.
        b.radius = static_cast<float>(std::sqrt(std::max(0.0, s.squared / s.count - middle2)));
        out.push_back(b);
    }
    return out;
}

// Light from `lighting` on a surface facing `n` at `p` (both in the scene's frame), as the scene's
// vertex shader works it out for Sims.
Color simLightAt(const ObjectLighting& lighting, const float* p, const float* n) {
    Color sum = lighting.ambient;
    const std::size_t count = std::min<std::size_t>(lighting.lights.size(), 8);
    for (std::size_t i = 0; i < count; ++i) {
        const auto& l = lighting.lights[i];
        float toward[3] = {l.direction[0], l.direction[1], l.direction[2]};
        float reach = 1;
        if (l.point) {
            float v[3] = {l.position[0] - p[0], l.position[1] - p[1], l.position[2] - p[2]};
            const float d2 = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
            const float length = std::sqrt(std::max(d2, 1e-12f));
            for (int k = 0; k < 3; ++k) toward[k] = v[k] / length;
            reach = d2 <= l.range ? 1 / (1 + l.falloff * d2) : 0.0f;
        }
        const float facing = std::max(0.0f, n[0] * toward[0] + n[1] * toward[1] + n[2] * toward[2]) * reach;
        for (std::size_t k = 0; k < 3; ++k) sum[k] += facing * l.color[k];
    }
    return sum;
}

std::uint32_t packLight(const Color& c) {
    auto byte = [](float v) { return static_cast<std::uint32_t>(std::lround(std::clamp(v / 4 + 0.5f, 0.0f, 1.0f) * 255)); };
    return byte(c[0]) | (byte(c[1]) << 8) | (byte(c[2]) << 16);
}

} // namespace

void simBalls(const Scene& scene, const ScenePose& pose, std::vector<std::array<float, 4>>& out) {
    out.clear();
    if (!scene.litGround) {
        return;
    }
    const Transform toLot{scene.litGround->toLot};
    // Each mesh's balls at rest, kept while its vertex count stays the same.
    static std::map<int, std::pair<std::size_t, std::vector<RestBall>>> kept;
    std::unordered_map<std::size_t, const Transform*> places;
    for (const auto& [instance, place] : pose.places) places[instance] = &place;
    static constexpr float kFaces[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    // The six ways are the lot's, the lights the scene's.
    const Transform toScene = toLot.rigidInverse();
    for (const auto& [index, joints] : pose.joints) {
        if (index >= scene.instances.size()) continue;
        const Instance& instance = scene.instances[index];
        if (instance.lightGroup != LightGroup::Sims || instance.hidden || instance.mesh < 0 || static_cast<std::size_t>(instance.mesh) >= scene.meshes.size()) continue;
        const auto place = places.find(index);
        if (place == places.end()) continue;
        const Mesh& mesh = scene.meshes[static_cast<std::size_t>(instance.mesh)];
        std::size_t vertices = 0;
        for (const auto& p : mesh.primitives) vertices += p.positions.size();
        auto& entry = kept[instance.mesh];
        if (entry.first != vertices || entry.second.empty()) {
            entry = {vertices, restBalls(scene, mesh)};
        }
        const ObjectLighting* lighting = instance.lightSet >= 0 && static_cast<std::size_t>(instance.lightSet) < scene.lightSets.size()
                                             ? &scene.lightSets[static_cast<std::size_t>(instance.lightSet)]
                                             : scene.objectLighting ? &*scene.objectLighting : nullptr;
        if (!lighting) continue;
        for (const RestBall& b : entry.second) {
            if (b.joint >= joints.size() || out.size() / 3 >= kMostBalls) continue;
            float at[3] = {b.centre[0], b.centre[1], b.centre[2]};
            joints[b.joint].apply(at, true);
            place->second->apply(at, true);
            float lot[3] = {at[0], at[1], at[2]};
            toLot.apply(lot, true);
            // How much it differs from the average light around it, as for objects.
            const Color around = averageAt(*scene.litGround, lot[0], lot[1], lot[2]);
            // The light it sends toward each of six ways: its colour lit as a surface facing that way.
            std::array<std::uint32_t, 6> faces{};
            for (std::size_t f = 0; f < 6; ++f) {
                float facing[3] = {kFaces[f][0], kFaces[f][1], kFaces[f][2]};
                toScene.apply(facing, false);
                const Color light = simLightAt(*lighting, at, facing);
                faces[f] = packLight({light[0] * b.color[0] - around[0], light[1] * b.color[1] - around[1], light[2] * b.color[2] - around[2]});
            }
            auto bits = [](std::uint32_t v) {
                float f;
                std::memcpy(&f, &v, sizeof(f));
                return f;
            };
            out.push_back({lot[0], lot[1], lot[2], b.radius});
            out.push_back({bits(faces[0]), bits(faces[1]), bits(faces[2]), bits(faces[3])});
            out.push_back({bits(faces[4]), bits(faces[5]), 0, 0});
        }
    }
}

} // namespace ts2::scene::litground
