#pragma once

#include "sim/code_source.hpp"
#include "sim/vm.hpp"
#include "sim/world.hpp"

#include <cstdint>

namespace ts2::sim {

// The "Route - Step Over" object every install has.
constexpr std::uint32_t kStepOverGuid = 0xEC987278;

// Sims step over small things on the floor (path lamps, toys, trash piles, ashes) instead of walking
// round them: objects with object data 8 bit 0. Each has an invisible portal object of its own, which
// the route planner takes as a way across. The portal's scripts play the step, and can kill a Sim
// walking over the last of too many fly-ridden things in a room.
//
// Brings `object`'s portal up to date after it was placed, moved or picked up, or its flag changed:
// made when the object needs one, put where the object stands, facing its way, taken off the lot
// with it, and deleted once the flag is gone or the object is in a slot. Wall objects keep what they
// have, and Sims and the steps of modular stairs get none.
void updateStepOver(World& world, CodeSource& code, Vm& vm, SimObject& object);

} // namespace ts2::sim
