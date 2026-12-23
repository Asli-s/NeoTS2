#pragma once

#include "sim/world.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace ts2::sim {

class CodeSource;

// What footsteps sound like: the ground under a Sim and the shoes it wears, each a word in the sound's name.

// A floor pattern of the lot as the build catalog has it.
struct SteppedFloor {
    std::string name;     // in lower case
    std::string surface;  // its surfaceType, empty for none
};
using SteppedFloors = std::function<SteppedFloor(std::uint16_t pattern)>;

// Whether snow lies where the object stands: some has fallen and the sky is open above.
bool snowUnder(const World& world, const SimObject& object);

// What bare ground at a tile sounds like, or nothing when it names no sound.
using SteppedGround = std::function<std::optional<std::string>(int x, int y)>;

// The surface under a walker: "snow", then a rug's or another object's on its tile, then the floor's,
// then "cment" on a street and the ground's own elsewhere, "grass" when it names none. Empty on ground
// where steps make no sound.
std::string footstepSurface(const World& world, CodeSource& code, const SimObject& walker, const SteppedFloors& floors,
                            const SteppedGround& ground = {});

// The shoe a walker's steps are named after. `shoe` is the "shoe" of the clothes it wears, 0 for none,
// which is a paw for pets and a bare foot for people. Nothing on snow, where every shoe sounds alike,
// nor for a number no shoe has.
std::optional<std::string> footstepShoe(const World& world, const SimObject& walker, std::uint32_t shoe);

// The effect a step leaves in deep snow, or on the wet ground of a heavy rain for people, and the bone it starts on.
// `sound` is the step's sound event. The right foot's effect is another than the left's.
struct StepEffect {
    std::string name, bone;
};
std::optional<StepEffect> stepEffect(const World& world, const SimObject& walker, std::string_view sound, bool rightFoot);

} // namespace ts2::sim
