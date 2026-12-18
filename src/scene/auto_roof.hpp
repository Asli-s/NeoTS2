#pragma once

#include "content/lot.hpp"
#include "scene/roof_plan.hpp"

#include <compare>
#include <cstdint>
#include <vector>

namespace ts2::scene {

// What Auto Roof builds over the open storeys, by the numbers saved as the roofs' roofs.txt id.
enum class AutoRoof : std::uint32_t {
    Hipped = 1,
    ShortGabled = 2,
    ShortHippedMix = 3,
    TallShortMix = 4,
    Floor = 5,  // floor tiles and no roof
};

// Tiles from (x0, y0) up to but not including (x1, y1), in the wall graph's axes.
struct TileRect {
    std::int32_t x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    auto operator<=>(const TileRect&) const = default;
};

// A tile with quarters (bits in the floor grid's order) that Auto Roof covers.
struct OpenTile {
    std::int32_t x = 0, y = 0;
    std::uint8_t quarters = 0;
};

// The tiles of a storey, counted from the ground, that have a room right below them but no room, floor
// or roof of their own.
std::vector<OpenTile> openTiles(const content::Lot& lot, const RoofHeights& roofs, std::int32_t level);

// The rectangles Auto Roof covers the tiles with. They may overlap, as the wings of a house do. One more
// than twice as long as wide is left out when the others cover all of it.
std::vector<TileRect> autoRoofRects(const std::vector<OpenTile>& tiles);

// The saved type of the roof over a rectangle, 0 for AutoRoof::Floor.
std::uint32_t autoRoofType(AutoRoof kind, const TileRect& rect);

} // namespace ts2::scene
