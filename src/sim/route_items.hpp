#pragma once

#include "content/lot.hpp"
#include "formats/array3d.hpp"
#include "formats/fencepostlayer.hpp"
#include "formats/stringmap.hpp"
#include "formats/terrain.hpp"
#include "formats/walllayer.hpp"
#include "formats/wallgraph.hpp"
#include "sim/rooms.hpp"
#include "sim/route_grid.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ts2::sim {

// Tells whether a fence (by its GUID in the build catalog) stops Sims. Unknown GUIDs and fences Sims
// may walk over (flowerbed edging) don't.
using FenceBlocks = std::function<bool(std::uint32_t guid)>;

// The route items of one level's walls: per piece a thin solid core and a padded copy (fences have
// their own pair of types), and a costly square at each wall end and where neighbouring walls leave a
// gap wider than 1.05 pi. A diagonal piece is a row of small squares across its tile, each padded.
// Diagonals are kept only on the lot's `width` by `height` tiles, one per tile and direction, so a
// broken file can't make millions of them.
// `stages` is the lot's stage wall graph, the outline of its stages (split-level platforms). Its
// walls block as walls. A room wall with no covering blocks too when a stage wall lies on it, and a
// stage wall is left out where a room wall already blocks.
std::vector<RouteItem> wallRouteItems(const wallgraph::WallGraph& rooms, const std::vector<walllayer::Entry>& coverings, int level,
                                      const FenceBlocks& fenceBlocks, int width, int height,
                                      const wallgraph::WallGraph* stages = nullptr);

// A fence's post footprint around the post's point (its model's extent), or none for fences that
// don't stop Sims.
using PostFootprint = std::function<std::optional<RouteRect>(std::uint32_t fenceGuid)>;

// The route items of one level's fence posts: the post's footprint and a padded copy around it.
std::vector<RouteItem> postRouteItems(const std::vector<fencepostlayer::Post>& posts, int level, const PostFootprint& footprint);

// `regions` is World::weatherRegions. Without both no tile is divided.
struct RouteRooms {
    const RoomMap* rooms = nullptr;
    const RoomMap* regions = nullptr;
};

// Tiles and quarters are the floor grid's, levels count from the ground (0).
struct FloorSurroundings {
    std::function<bool(int level, int x, int y, int quarter)> pool;
    std::function<bool(int level, int x, int y)> standIn;
    const std::vector<content::CurvedPoolCorner>* roundCorners = nullptr;
};

constexpr float kGroundCost = 1.3f;

// The route items of one level's floors: a tile per floored tile (every lot tile on the ground, bare
// ground costing `groundCost` and floors by `costs`), and a strip along each floor edge keeping Sims
// back. The quarters of a tile that lie in different rooms, or that have no floor or surface, are apart:
// each room's quarters are small rectangles with their own cost, that of bare ground where their floors
// differ. `costs` has the cost of each floor pattern by its name in lower case (1 where it has none),
// which counts as 0.5 at least and 10 at most.
// `floors` holds pattern ids per quarter tile, `patterns` their names, and `level` counts from
// the ground storey (0), the grid starting at `lowestLevel` (-1 with a basement). `heights` (corner
// heights) and `surface` (grid 21) find ground tiles under a raised floor, which block as foundation.
// `water` (height per corner) blocks a ground tile with a corner under water, as a pond's are. A ground
// tile whose corners are more than half a tile apart in height costs more the steeper it is, and from
// a whole tile on it blocks.
// A rounded pool corner has edge items of its own (see roundPoolRouteItems).
std::vector<RouteItem> floorRouteItems(const array3d::Array3D& floors, const array3d::Array3D* heights, const array3d::Array3D* surface,
                                       const std::map<std::uint16_t, stringmap::Entry>& patterns, const std::map<std::string, float>& costs,
                                       int level, int lowestLevel, int width, int height, const terrain::Array2D* water = nullptr,
                                       const RouteRooms& rooms = {}, float groundCost = kGroundCost,
                                       const FloorSurroundings& around = {});

// The route items of one level's awning posts, given in the wall graph's axes: a small square and a
// padded copy each.
std::vector<RouteItem> awningPostRouteItems(const std::vector<std::array<float, 2>>& posts);

// The route items of the lot's rounded pool corners on one level: a chain of small squares along each
// curve, on the ground and in the pool below it. On the ground the curve's two straight sides, from its
// centre to its ends, block as walls too.
std::vector<RouteItem> roundPoolRouteItems(const std::vector<content::CurvedPoolCorner>& corners, int level);

// The route items of the quarter tiles where a roof is too low to stand under, by their middles in the
// wall graph's axes (see PlacementRoofs::lowQuarters): each blocked, with a padded copy around it.
std::vector<RouteItem> lowRoofRouteItems(const std::vector<std::array<float, 2>>& middles);

// The rings the path search keeps round another Sim, filed under `owner` (the Sim's id): its
// square grown by 0.1875 tiles at cost 7.5 and by 0.0625 at cost 10, and by 0.375 at cost 5 unless
// it is the route's target. They stay walkable: paths bend round them but may still pass.
std::vector<RouteItem> simRingItems(const RouteRect& square, bool target, std::uint32_t owner);

} // namespace ts2::sim
