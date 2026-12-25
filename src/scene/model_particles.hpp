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
        bool takesScale = false, takesColour = false;  // whether any of its materials take them
    };
    // The shape of this name, its look asked for the first time.
    Shape& shapeOf(const std::string& name, const Scene& scene, const LookOf& lookOf);

    std::map<std::string, Shape> shapes_;  // by lower-case shape name
};

// Where a model particle draws its shape: at the particle, turned by its emitter, and before that about the block's rotation
// axes by the rotation curves in radians, or along the particle's flight. With `takesScale` it is sized by its size
// curve times its emitter's and its own size and its parent's scale, kept within -1..1, else drawn
// at its own size.
Transform modelParticlePlace(const effects::ParticleBlock& block, const ParticleEmitter& emitter, const EmitterPlace& parent, const Particle& particle,
                             bool takesScale);

} // namespace ts2::scene
