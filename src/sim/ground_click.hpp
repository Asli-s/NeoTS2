#pragma once

#include "sim/placement_walls.hpp"
#include "sim/world.hpp"

#include <array>
#include <cstdint>
#include <span>

namespace ts2::sim {

class Vm;
class WallTiles;

// A click on empty floor or ground in live mode makes a "Destination" object at the clicked point
// and opens its pie menu (Go Here, Run Here, Watch Clouds...). Each click makes a new one. The
// object's own scripts remove it later.
namespace destination {
constexpr std::uint32_t kGoHere = 0x000007C4;  // "Destination - For Go Here & Shoo"
constexpr std::uint32_t kSwimHere = 0xECFEDB37;
constexpr std::uint32_t kFishHere = 0xB21ADA68;
constexpr std::uint32_t kBeachGoHere = 0x532FB5A1;
} // namespace destination

struct GroundPoint {
    float x = 0;  // tiles
    float y = 0;
    int level = 1;  // 1 = ground
};

// Moves a clicked point away from the walls of its tile: a point closer than 0.45 tiles to a wall
// (along an edge or across the tile) is pushed to just past 0.45 from it. The tile's walls are tested
// in a fixed order, each on the point as the earlier ones left it.
GroundPoint clearOfWalls(const WallTiles& walls, GroundPoint point);

// On the game's axes. The shorter of the two moves is made, and the longer one too when it is no longer
// than the radius.
std::array<float, 2> clearOfFootprints(std::span<const GameRect> footprints, std::array<float, 2> point, float radius);

// (x, y) is an object's place in tiles. False off a beach lot.
bool isBeachPoint(const World& world, double x, double y, int mask);

// The clicked point itself picks the destination, which then stands clear of objects, Sims and walls.
// Null when there is no Sim to send, the point is off the lot or the destination may not stand there.
SimObject* groundDestination(Vm& vm, World& world, const SimObject* sim, GroundPoint point);

} // namespace ts2::sim
