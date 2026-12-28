#pragma once

#include "scene/effect_player.hpp"
#include "scene/scene.hpp"

#include <array>
#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ts2::scene {

struct ParticleLook {
    bool scale = false, colour = false;
    bool wings = false;
};
ParticleLook particleLook(const Scene& scene, int mesh);

// The models effects show on a lot: those of model particles (particle blocks with kModel, as the
// memory icons over a Sim's head) and of model blocks (as the round pool corner tool's marker). Each
// one shown gets an instance in the scene, kept and used again later.
class ModelParticles {
public:
    // One instance as it should be drawn now.
    struct Placed {
        std::size_t instance = 0;
        bool shown = false;
        Transform transform;
        std::optional<std::array<float, 4>> shapeColor;  // none for a shape drawn as it is
    };

    // Gives the instance a shape is drawn with, its mesh already in the scene, or none when the
    // shape is missing. Asked once for each shape.
    using LookOf = std::function<std::optional<Instance>(const std::string& shape)>;

    // Places an instance for every live model particle and every model block `player` shows, adding
    // instances to `scene` as needed (their indexes go to `added`). Instances left over are hidden.
    void place(const EffectPlayer& player, Scene& scene, const LookOf& lookOf, std::vector<Placed>& out, std::vector<std::size_t>& added);

    // Forgets every instance, for a scene that was replaced.
    void clear() { shapes_.clear(); }

private:
    struct Shape {
        std::optional<Instance> look;
        bool asked = false;
        std::vector<std::size_t> instances;
        ParticleLook takes;
    };
    // Asks for the shape's look the first time.
    Shape& shapeOf(const std::string& name, const Scene& scene, const LookOf& lookOf);

    std::map<std::string, Shape> shapes_;  // by lower-case shape name
};

// Where a model particle draws its shape: at the particle, turned by its emitter, and before that about the block's rotation
// axes by the rotation curves in radians, or along the particle's flight. With `takesScale` it is sized by its size
// curve times its emitter's and its own size and its parent's scale, kept within -1..1, else drawn
// at its own size.
Transform modelParticlePlace(const effects::ParticleBlock& block, const ParticleEmitter& emitter, const EmitterPlace& parent, const Particle& particle,
                             bool takesScale);

std::optional<std::array<float, 4>> modelParticleColour(const effects::ParticleBlock& block, const ParticleEmitter& emitter, const Particle& particle);

// The speed from the particle's size, the reach from its green and where the beat starts from its alpha.
std::array<float, 4> wingBeat(const effects::ParticleBlock& block, const ParticleEmitter& emitter, const EmitterPlace& parent, const Particle& particle);

std::optional<std::array<float, 4>> instanceColour(const ParticleLook& takes, const effects::ParticleBlock& block, const ParticleEmitter& emitter,
                                                   const EmitterPlace& parent, const Particle& particle);

// None when all four are 1 to within 32 steps of a float.
std::optional<std::array<float, 4>> shapeColour(const std::array<float, 4>& colour);

} // namespace ts2::scene
