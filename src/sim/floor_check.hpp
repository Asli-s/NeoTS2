#pragma once

#include "content/lot.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <vector>

namespace ts2::sim {

// A floor tile, or some of its quarters, in the floor grid's levels, x and y. Bit k of `quarters` is the
// grid's quarter k: 0 the low-x side, 1 high-y, 2 high-x, 3 low-y.
struct FloorTile {
    static constexpr std::uint8_t kWhole = 0xF;
    std::int32_t level = 0, x = 0, y = 0;
    std::uint8_t quarters = kWhole;
};

struct FloorObject {
    std::int16_t id = 0;
    std::uint16_t placement = 0;  // object data 0x2A
};
// The objects by grid level, x and y.
using FloorObjects = std::map<std::array<std::int32_t, 3>, std::vector<FloorObject>>;

// The lot as the floor checks see it. The lot and the objects must outlive it.
struct FloorRules {
    const content::Lot& lot;
    const FloorObjects& objects;
    // See content::TerrainObject::belowExempt. Asked only where the storey is low, as the answer may read the
    // object's model.
    std::function<bool(const FloorObject& object)> belowExempt;
    // See FloorSupport::allowed. Unset, every tile is held up.
    std::function<bool(std::int32_t level, std::int32_t x, std::int32_t y)> heldUp;
    std::optional<std::uint8_t> beachSide;  // see content::isBeachLocation
    bool tileLocks = true;                  // the lockTiles cheat turns them off
};

// The placement error code of a road or sidewalk tile, or one in the lot's outer ring.
inline constexpr int kFloorTileClosed = 0x51;

// Why no floor can be laid on the tile, as a placement error code: 0x51, 0x56 over a pool, 0x57 in a pond,
// 0xA5 on the beach, 0x53 not level, 0x52 not held up, 0x55 an object in the way.
[[nodiscard]] std::optional<int> floorLayRefusal(const FloorRules& rules, const FloorTile& tile);
// Why the tile's floor can't be taken up: 0x51, or 0x54 for an object that needs it.
[[nodiscard]] std::optional<int> floorTakeUpRefusal(const FloorRules& rules, const FloorTile& tile);

// Whether objects keep a floor off the tile: one on it that may not stand on a floor, or one under it when
// the storey below is less than a full storey high.
[[nodiscard]] bool floorObjectsBlock(const FloorRules& rules, const FloorTile& tile);
// Whether the tile is on the lot and no road or sidewalk tile.
[[nodiscard]] bool floorTileOpen(const content::Lot& lot, const FloorTile& tile);
// Whether each of the quarters has a floor that no pool or tub basin opens.
[[nodiscard]] bool wholeFloor(const content::Lot& lot, const FloorTile& tile);

} // namespace ts2::sim
