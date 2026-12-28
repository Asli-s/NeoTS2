#include "scene/model_particles.hpp"

#include "diag/log.hpp"
#include "scene/assets.hpp"
#include "scene/effect_models.hpp"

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

using Block = effects::ParticleBlock;
using Vec3 = std::array<float, 3>;
using Quat = std::array<float, 4>;  // x, y, z and the real part

Quat turnedThen(const Quat& first, const Quat& second) {
    const Quat &a = second, &b = first;
    return {a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
            a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]};
}

Vec3 turnedBy(const Quat& q, const Vec3& v) {
    const Quat back{-q[0], -q[1], -q[2], q[3]};
    const Quat out = turnedThen(turnedThen(back, {v[0], v[1], v[2], 0}), q);
    return {out[0], out[1], out[2]};
}

Quat aboutAxis(const Vec3& axis, float angle) {
    const float length = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
    if (!(length > 0)) {
        return {0, 0, 0, 1};
    }
    const float k = std::sin(angle / 2) / length;
    return {axis[0] * k, axis[1] * k, axis[2] * k, std::cos(angle / 2)};
}

Vec3 unit(const Vec3& v) {
    const float length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    return length > 0 ? Vec3{v[0] / length, v[1] / length, v[2] / length} : Vec3{};
}

// The shortest turn from one unit direction to another. Straight back turns x about z, and y about x, which leaves a shape
// lined up by its y axis upside down, as in the original.
Quat fromTo(const Vec3& from, const Vec3& to) {
    const Vec3 sum{from[0] + to[0], from[1] + to[1], from[2] + to[2]};
    if (sum[0] * sum[0] + sum[1] * sum[1] + sum[2] * sum[2] > FLT_EPSILON) {
        const Vec3 half = unit(sum);
        return {from[1] * half[2] - from[2] * half[1], from[2] * half[0] - from[0] * half[2], from[0] * half[1] - from[1] * half[0],
                from[0] * half[0] + from[1] * half[1] + from[2] * half[2]};
    }
    const bool aboutZ = std::abs(from[2]) < std::abs(from[1]);
    return aboutZ ? Quat{from[1], -from[0], 0, 0} : Quat{from[2], 0, -from[0], 0};
}

// A shape's own turn: about its axes when it is lined up by its emitter, otherwise along its flight.
Quat ownTurn(const Block& b, const Particle& p, float t) {
    if (b.alignment == Block::Camera) {
        if (b.rotationAxes == 0) {
            return {0, 0, 0, 1};
        }
        const Quat first = aboutAxis(b.rotationAxis, b.rotation.at(t) * p.rotation + b.rotationOffset);
        return b.rotationAxes == 2 ? turnedThen(first, aboutAxis(b.secondAxis, b.secondRotation.at(t) * p.secondRotation + b.secondOffset)) : first;
    }
    constexpr float kAtRest = 1e-6f;
    const bool still = std::all_of(p.velocity.begin(), p.velocity.end(), [](float v) { return std::abs(v) < kAtRest; });
    const Vec3 along = unit((b.flags & Block::kNoSpeed) && still ? p.facing : p.velocity);
    const Vec3 level = unit({along[0], along[1], 0});
    const Vec3 back{-level[0], -level[1], 0};
    // The heading first, then up or down to the flight.
    const auto tilted = [&](const Quat& heading, const Vec3& axis) { return turnedThen(heading, fromTo(turnedBy(heading, axis), along)); };
    switch (b.alignment) {
    case Block::FlightX: return tilted(fromTo({1, 0, 0}, level), {1, 0, 0});
    case Block::FlightY: return tilted(fromTo({0, 1, 0}, level), {0, 1, 0});
    case Block::FlightZ: return tilted(fromTo({0, 1, 0}, back), {0, 0, 1});
    case Block::LevelX: return fromTo({1, 0, 0}, level);
    case Block::LevelY: return fromTo({0, 1, 0}, level);
    case Block::LevelBackY: return fromTo({0, 1, 0}, back);
    default: return {0, 0, 0, 1};
    }
}

float particleSize(const effects::ParticleBlock& b, const ParticleEmitter& emitter, const EmitterPlace& parent, const Particle& p, float t) {
    return std::clamp(b.size.at(t) * emitter.liveSize() * p.size * parent.scale, -1.0f, 1.0f);
}

} // namespace

Transform modelParticlePlace(const effects::ParticleBlock& b, const ParticleEmitter& emitter, const EmitterPlace& parent, const Particle& p, bool takesScale) {
    const float t = p.life > 0 ? p.age / p.life : 0;
    const auto& r = parent.rotation;
    std::array<float, 3> at{};
    for (std::size_t row = 0; row < 3; ++row) {
        at[row] = (r[row * 3] * p.position[0] + r[row * 3 + 1] * p.position[1] + r[row * 3 + 2] * p.position[2]) * parent.scale + parent.position[row];
    }
    const Transform own = Transform::of({0, 0, 0}, ownTurn(b, p, t));
    const float size = takesScale ? particleSize(b, emitter, parent, p, t) : 1.0f;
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

std::optional<std::array<float, 4>> shapeColour(const std::array<float, 4>& colour) {
    const bool plain = std::all_of(colour.begin(), colour.end(), [](float v) { return std::abs(v - 1) <= 32 * FLT_EPSILON; });
    return plain ? std::nullopt : std::optional(colour);
}

std::optional<std::array<float, 4>> modelParticleColour(const effects::ParticleBlock& b, const ParticleEmitter& emitter, const Particle& p) {
    const float t = p.life > 0 ? p.age / p.life : 0;
    const auto& live = emitter.colour();
    return shapeColour({sampled(b.colours, t, 0) * p.colour[0] * live[0], sampled(b.colours, t, 1) * p.colour[1] * live[1],
                        sampled(b.colours, t, 2) * p.colour[2] * live[2], b.alpha.at(t) * emitter.alpha() * p.alpha});
}

std::array<float, 4> wingBeat(const effects::ParticleBlock& b, const ParticleEmitter& emitter, const EmitterPlace& parent, const Particle& p) {
    const float t = p.life > 0 ? p.age / p.life : 0;
    return {particleSize(b, emitter, parent, p, t), sampled(b.colours, t, 1) * p.colour[1] * emitter.colour()[1], 0,
            b.alpha.at(t) * emitter.alpha() * p.alpha};
}

std::optional<std::array<float, 4>> instanceColour(const ParticleLook& takes, const effects::ParticleBlock& b, const ParticleEmitter& emitter,
                                                   const EmitterPlace& parent, const Particle& p) {
    return takes.wings ? std::optional(wingBeat(b, emitter, parent, p)) : takes.colour ? modelParticleColour(b, emitter, p) : std::nullopt;
}

ParticleLook particleLook(const Scene& scene, int mesh) {
    ParticleLook look;
    if (mesh < 0 || static_cast<std::size_t>(mesh) >= scene.meshes.size()) {
        return look;
    }
    for (const auto& primitive : scene.meshes[static_cast<std::size_t>(mesh)].primitives) {
        if (primitive.material >= 0 && static_cast<std::size_t>(primitive.material) < scene.materials.size()) {
            const Material& m = scene.materials[static_cast<std::size_t>(primitive.material)];
            look.scale = look.scale || m.takesParticleScale;
            look.colour = look.colour || m.takesParticleColour;
            look.wings = look.wings || (m.swing && m.swing->kind == Swing::Kind::Wings);
        }
    }
    return look;
}

ModelParticles::Shape& ModelParticles::shapeOf(const std::string& name, const Scene& scene, const LookOf& lookOf) {
    Shape& shape = shapes_[lower(name)];
    if (shape.asked) {
        return shape;
    }
    shape.asked = true;
    shape.look = lookOf(name);
    if (!shape.look) {
        diag::warnOnce("effects: shape " + name + " is missing");
    } else {
        shape.takes = particleLook(scene, shape.look->mesh);
    }
    return shape;
}

void ModelParticles::place(const EffectPlayer& player, Scene& scene, const LookOf& lookOf, std::vector<Placed>& out, std::vector<std::size_t>& added) {
    out.clear();
    std::map<const Shape*, std::size_t> used;
    // The shape's next free instance. None once it has as many as the scene keeps.
    const auto next = [&](Shape& shape, const std::string& name) -> std::optional<std::size_t> {
        std::size_t& n = used[&shape];
        if (n >= shape.instances.size()) {
            if (shape.instances.size() >= kMostOfOneShape) {
                diag::warnOnce("effects: shape " + name + " is shown more often than the scene keeps");
                return std::nullopt;
            }
            scene.instances.push_back(*shape.look);
            shape.instances.push_back(scene.instances.size() - 1);
            added.push_back(scene.instances.size() - 1);
        }
        return shape.instances[n++];
    };
    player.forEachParticleSystem([&](const effects::ParticleBlock& b, const ParticleEmitter& emitter, const EmitterPlace& parent) {
        if (!(b.flags & effects::ParticleBlock::kModel) || emitter.particles().empty()) {
            return;
        }
        Shape& shape = shapeOf(b.texture, scene, lookOf);
        if (!shape.look) {
            return;
        }
        for (const Particle& p : emitter.particles()) {
            const auto instance = next(shape, b.texture);
            if (!instance) {
                return;
            }
            Placed placed;
            placed.instance = *instance;
            placed.shown = true;
            placed.transform = modelParticlePlace(b, emitter, parent, p, shape.takes.scale);
            placed.shapeColor = instanceColour(shape.takes, b, emitter, parent, p);
            out.push_back(placed);
        }
    });
    player.forEachModel([&](const effects::ModelBlock& block, const EmitterPlace& where, const std::array<float, 4>& colour) {
        if (!std::all_of(where.position.begin(), where.position.end(), [](float v) { return std::isfinite(v); })) {
            return;
        }
        Shape& shape = shapeOf(block.model, scene, lookOf);
        if (!shape.look) {
            return;
        }
        const auto instance = next(shape, block.model);
        if (!instance) {
            return;
        }
        Placed placed;
        placed.instance = *instance;
        placed.shown = true;
        placed.transform = Transform::of(where.position, modelTurn(where));
        placed.shapeColor = shapeColour(colour);
        out.push_back(placed);
    });
    for (const auto& [key, shape] : shapes_) {
        const auto u = used.find(&shape);
        for (std::size_t i = u == used.end() ? 0 : u->second; i < shape.instances.size(); ++i) {
            Placed placed;
            placed.instance = shape.instances[i];
            placed.transform.m.fill(0.0f);
            out.push_back(placed);
        }
    }
}

} // namespace ts2::scene
