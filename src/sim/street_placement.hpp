#pragma once

#include "content/wall_manager.hpp"
#include "sim/snap.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace ts2::sim {

// Driveways and garage doors tell the hand how to place them with object data 0x28.
[[nodiscard]] bool facesRoad(const SimObject& object);    // bit 0x40: turned to the road, whatever the player turns it to
[[nodiscard]] bool levelsGround(const SimObject& object);  // bit 0x800: the ground under it goes to street level

// The facing (object data 1) toward the road beside the lot. `isStreet` says whether the floor on a lot
// tile, in an object's x and y, is a road or sidewalk piece.
[[nodiscard]] std::int16_t roadFacing(const World& world, const std::function<bool(std::int32_t x, std::int32_t y)>& isStreet);

// `spot` with an object of several tiles pulled to the road, when one of its parts has bit 0x100 of object
// data 0x28. It keeps its place along the road.
[[nodiscard]] SnapTarget pulledToRoad(const World& world, const SimObject& object, const SnapTarget& spot);

// Where the object and its other parts stand at `spot`, the object first. Parts off the lot are left out.
[[nodiscard]] std::vector<PartSpot> partsAt(const World& world, const SimObject& object, const SnapTarget& spot);
// The tiles the object's parts stand on at `spot`, in an object's x and y. Parts off the lot are left out.
[[nodiscard]] std::vector<Tile> tilesAt(const World& world, const SimObject& object, const SnapTarget& spot);

// The tub's middle tile, if it stands one storey above the ground.
[[nodiscard]] std::optional<Tile> raisedSunkenTub(const World& world, const SimObject& object, const SnapTarget& spot);

// The wall a garage door (object data 0x3B 0x6B) brings along at `spot`, one line through the sides its
// parts cut into walls (object data 0x45). None for other objects.
[[nodiscard]] std::optional<content::WallSegment> broughtWall(const World& world, const SimObject& object, const SnapTarget& spot);

} // namespace ts2::sim
