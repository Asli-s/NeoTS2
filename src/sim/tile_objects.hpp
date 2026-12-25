#pragma once

#include "sim/world.hpp"

namespace ts2::sim {

// Whether the object is one of those standing on `tile`, as searches by tile see them. An object on a
// fence post (object data 0x2A bit 0x2000), such as a post lamp, belongs to the post and to no tile.
inline bool standsOnTile(const SimObject& object, const Tile& tile) {
    constexpr std::size_t kPlacementFlagsField = 0x2A;
    constexpr std::int16_t kOnFencePost = 0x2000;
    return object.tile == tile && (object.data[kPlacementFlagsField] & kOnFencePost) == 0;
}

} // namespace ts2::sim
