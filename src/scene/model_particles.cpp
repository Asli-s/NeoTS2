#include "scene/model_particles.hpp"

#include "diag/log.hpp"
#include "scene/assets.hpp"

#include <algorithm>
#include <cfloat>
#include <cmath>

namespace ts2::scene {

namespace {

// The most instances kept for one shape, against a file whose particle counts would fill the scene.
// The game's memory icons show one at a time.
constexpr std::size_t kMostOfOneShape = 64;

float sampled(const std::vector<std::array<float, 3>>& values, float t, std::size_t i) {
    if (values.empty()) {
        return 1;
    }
    const float at = std::clamp(t, 0.0f, 1.0f) * static_cast<float>(values.size() - 1);
    const auto first = static_cast<std::size_t>(at);
    const std::size_t next = std::min(first + 1, values.size() - 1);
    const float share = at - static_cast<float>(first);
    return values[first][i] + (values[next][i] - values[first][i]) * share;
}

} // namespace

Transform modelParticlePlace(const effects::ParticleBlock& b, const ParticleEmitter& emitter, const EmitterPlace& parent, const Particle& p, bool takesScale) {
    const float t = p.life > 0 ? p.age / p.life : 0;
    const auto& r = parent.rotation;
    std::array<float, 3> at{};
    for (std::size_t row = 0; row < 3; ++row) {
        at[row] = (r[row * 3] * p.position[0] + r[row * 3 + 1] * p.position[1] + r[row * 3 + 2] * p.position[2]) * parent.scale + parent.position[row];
    }
    const float turn = b.rotation.at(t) * p.rotation + b.rotationOffset;
    const auto& axis = b.rotationAxis;
    const float length = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
    const float k = length > 0 ? std::sin(turn / 2) / length : 0;
    const Transform own = Transform::of({0, 0, 0}, {axis[0] * k, axis[1] * k, axis[2] * k, length > 0 ? std::cos(turn / 2) : 1});
    const float size = takesScale ? std::clamp(b.size.at(t) * emitter.liveSize() * p.size * parent.scale, -1.0f, 1.0f) : 1.0f;
    Transform place;
    for (std::size_t row = 0; row < 3; ++row) {
        for (std::size_t column = 0; column < 3; ++column) {
            float v = 0;
            for (std::size_t i = 0; i < 3; ++i) {
                v += r[row * 3 + i] * own.m[i * 4 + column];
            }
            place.m[row * 4 + column] = v * size;
        }
        place.m[row * 4 + 3] = at[row];
    }
    return place;
}

void ModelParticles::place(const EffectPlayer& player, Scene& scene, const LookOf& lookOf, std::vector<Placed>& out, std::vector<std::size_t>& added) {
    out.clear();
    std::map<std::string, std::size_t> used;
    player.forEachParticleSystem([&](const effects::ParticleBlock& b, const ParticleEmitter& emitter, const EmitterPlace& parent) {
        if (!(b.flags & effects::ParticleBlock::kModel) || emitter.particles().empty()) {
            return;
        }
        if (b.alignment != effects::ParticleBlock::Camera) {
            diag::warnOnce("effects: a shape lined up by its flight isn't turned that way yet (" + b.texture + ")");
        }
        const std::string key = lower(b.texture);
        Shape& shape = shapes_[key];
        if (!shape.asked) {
            shape.asked = true;
            shape.look = lookOf(b.texture);
            if (!shape.look) {
                diag::warnOnce("effects: shape " + b.texture + " is missing");
            } else if (shape.look->mesh >= 0 && static_cast<std::size_t>(shape.look->mesh) < scene.meshes.size()) {
                for (const auto& primitive : scene.meshes[static_cast<std::size_t>(shape.look->mesh)].primitives) {
                    if (primitive.material >= 0 && static_cast<std::size_t>(primitive.material) < scene.materials.size()) {
                        const Material& m = scene.materials[static_cast<std::size_t>(primitive.material)];
                        shape.takesScale = shape.takesScale || m.takesParticleScale;
                        shape.takesColour = shape.takesColour || m.takesParticleColour;
                    }
                }
            }
        }
        if (!shape.look) {
            return;
        }
        std::size_t& n = used[key];
        for (const Particle& p : emitter.particles()) {
            if (n >= shape.instances.size()) {
                if (shape.instances.size() >= kMostOfOneShape) {
                    diag::warnOnce("effects: shape " + b.texture + " is shown more often than the scene keeps");
                    return;
                }
                scene.instances.push_back(*shape.look);
                shape.instances.push_back(scene.instances.size() - 1);
                added.push_back(scene.instances.size() - 1);
            }
            Placed placed;
            placed.instance = shape.instances[n++];
            placed.shown = true;
            placed.transform = modelParticlePlace(b, emitter, parent, p, shape.takesScale);
            // A shape whose materials don't take the particle's colour keeps its own colour and alpha.
            if (!shape.takesColour) {
                out.push_back(placed);
                continue;
            }
            const float t = p.life > 0 ? p.age / p.life : 0;
            const auto& live = emitter.colour();
            const std::array<float, 4> colour{sampled(b.colours, t, 0) * p.colour[0] * live[0], sampled(b.colours, t, 1) * p.colour[1] * live[1],
                                              sampled(b.colours, t, 2) * p.colour[2] * live[2], b.alpha.at(t) * emitter.alpha() * p.alpha};
            // Drawn as it is when all four are 1 to within 32 steps of a float.
            if (std::any_of(colour.begin(), colour.end(), [](float v) { return !(std::abs(v - 1) <= 32 * FLT_EPSILON); })) {
                placed.shapeColor = colour;
            }
            out.push_back(placed);
        }
    });
    for (const auto& [key, shape] : shapes_) {
        const auto u = used.find(key);
        for (std::size_t i = u == used.end() ? 0 : u->second; i < shape.instances.size(); ++i) {
            Placed placed;
            placed.instance = shape.instances[i];
            placed.transform.m.fill(0.0f);
            out.push_back(placed);
        }
    }
}

} // namespace ts2::scene
