#pragma once

#include "formats/effects.hpp"
#include "scene/builder.hpp"
#include "scene/scene.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace ts2::scene {

// A visual effect a neighborhood decoration's model plays: its "EffectsList" data list names a slot
// of the model and the effect played there. `offset` is the slot's place in the model.
struct EffectSlot {
    std::string effect;
    std::array<float, 3> offset{};
};
std::vector<EffectSlot> effectSlots(Assets& assets, const std::string& model);
bool hasEffectsList(Assets& assets, const std::string& model);

// The cubes that mark decorations with an effects list while the decorations bin is open. Their instances
// stay hidden in the scene, so lots' views, pictures and imposters leave them out.
struct EffectCubes {
    static constexpr const char* kModel = "neighborhood_fxCube";
    struct Cube {
        std::size_t decoration = 0, instance = 0;
        bool used = true;
    };
    Instance look;
    std::vector<Cube> cubes;

    void setMesh(int mesh);
    // Returns the cube's instance when one was added to the scene.
    std::optional<std::size_t> mark(Scene& scene, std::size_t decoration, bool marked);
    // Gives each cube its decoration's place and tint. Returns the instances that changed.
    std::vector<std::size_t> follow(Scene& scene) const;
    void show(std::vector<std::uint8_t>& shown) const;
    // The decoration the cube `instance` marks.
    std::optional<std::size_t> decorationOf(std::size_t instance) const;
};

// `turn` is in radians about z, counter-clockwise.
struct DecorationPose {
    std::array<float, 3> position{};
    float turn = 0;

    static DecorationPose of(const Transform& place);
    std::array<float, 3> at(const std::array<float, 3>& offset) const;
};

struct LaidDecal {
    std::size_t instance = 0;
    int material = -1;
    std::array<float, 2> offset{};  // from the decoration, before the decoration's turn
    float turns = 0;                // full turns, added to the decoration's
    float width = 0, aspect = 1;
};
Primitive layDecal(const PaintedTerrain& ground, const LaidDecal& decal, const DecorationPose& pose);

// Adds the ground decals effect `effect` of `file` plays at the slot `offset` of a decoration at `pose`,
// as the game draws them: square textures laid on the ground, each cut to its square. Components
// play only when `state` matches theirs, and those naming another effect (type 0) play it. Each
// decal is added to `laid`. Other kinds of blocks, and decals that change over their life, are
// left out with a warning.
void addGroundDecals(SceneBuilder& builder, const PaintedTerrain& ground, const effects::File& file, const std::string& effect,
                     const std::array<float, 3>& offset, const DecorationPose& pose, std::uint32_t state, std::mt19937& random,
                     std::vector<LaidDecal>& laid);

} // namespace ts2::scene
