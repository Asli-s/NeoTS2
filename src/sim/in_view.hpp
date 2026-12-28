#pragma once

#include <cstdint>
#include <functional>
#include <vector>

namespace ts2::sim {

class World;
struct SimObject;

// The objects Set to Next 0x18 walks for a Sim: those on the tiles in a wedge ahead of it (its
// facing, object data 1), up to `range` tiles away (at most 16), in the Sim's room, not the Sim
// itself or something it holds, not of object type 5, not on a fence post and with no wall between
// them and the Sim.
// The ids come sorted, each once.
std::vector<std::int16_t> objectsInView(const World& world, const SimObject& sim, std::int16_t range);

// Another Sim that came into a Sim's sight or left it. `far` tells that it left by going off the lot
// or to another storey, not by a step too far or a turn.
struct SightChange {
    std::int16_t person = 0;
    bool left = false;
    bool far = false;
};

// Keeps a Sim's peopleInSight up to date, telling each change as it happens. A Sim sees others on its
// storey less than 2.5 tiles away and less than 67.5 degrees to either side of where it faces. One in
// sight stays so up to 3 tiles away. A Sim off the lot keeps its list as it is.
void watchPeople(World& world, SimObject& sim, const std::function<void(const SightChange&)>& changed);

} // namespace ts2::sim
