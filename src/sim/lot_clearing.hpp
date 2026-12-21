#pragma once

#include <cstdint>
#include <vector>

namespace ts2::sim {

class CodeSource;
class World;

// The objects that go when a lot whose household moved out is next entered: Sims, cars, the objects
// every lot makes as it loads, and with `furnishings` its furnishings (see isFurnishing). What stands
// on another object isn't listed, as it goes with that object. A multi-tile object is listed by its
// lead.
std::vector<std::int16_t> objectsLeftBehind(const World& world, CodeSource& code, bool furnishings);

// Whether a Sim of the lot's household is on the lot.
bool householdIsOnLot(const World& world);

} // namespace ts2::sim
