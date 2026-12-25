#pragma once

#include <cstdint>

namespace ts2::content {
struct RecolourChoice;
}

namespace ts2::sim {

class CodeSource;
class World;

// Whether an object of type `guid`, or of any part of the larger object it is or belongs to, stands
// on the lot. Parts marked as global Sim objects (object definition field 0x2A) don't count.
[[nodiscard]] bool typeOnLot(const World& world, CodeSource& code, std::uint32_t guid);

// Whether an object on the lot has this recolour on.
[[nodiscard]] bool recolourOnLot(const World& world, const content::RecolourChoice& recolour);

} // namespace ts2::sim
