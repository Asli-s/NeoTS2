#include "sim/lua_internals.hpp"

#include "content/lot.hpp"
#include "sim/idle_spot.hpp"
#include "sim/snap.hpp"
#include "sim/snow_depth.hpp"

#include <algorithm>
#include <cstring>
#include <set>

namespace ts2::sim::lua_detail {

namespace {

// A point's tile and quarter from script arguments (x, y, level): the quarter is which of the tile's
// four triangles (split along both diagonals) holds the point. Nothing for a point off any lot.
struct QuarterTile {
    int x, y, level, quarter;
};

std::optional<QuarterTile> quarterTileArg(lua_State* L) {
    const double x = lua_tonumber(L, 1), y = lua_tonumber(L, 2);
    const int level = argInt(L, 3);
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0 || y < 0 || x > 1e6 || y > 1e6) {
        return std::nullopt;
    }
    return QuarterTile{static_cast<int>(x), static_cast<int>(y), level, World::pointQuarter(x - std::floor(x), y - std::floor(y))};
}

} // namespace

// nWorld.HasSolidFloor(x, y, level): whether the quarter of the tile the point lies in has a floor
// pattern, which is what the game asks first. Not done yet: the game's deck test when there is no
// pattern, its flat-ground test above the ground, the ground's terrain test and the second
// per-quarter grid it checks last.
int hasSolidFloor(lua_State* L) {
    const ScriptCall& c = call(L);
    const auto at = quarterTileArg(L);
    if (!at || c.world == nullptr || !c.world->floorPattern()) {
        lua_pushboolean(L, false);
        return 1;
    }
    const auto pattern = c.world->floorPattern()(at->level, at->x, at->y, at->quarter);
    lua_pushboolean(L, pattern.has_value() && *pattern != 0);
    return 1;
}

// nWorld.HasSolidGround(x, y, level): as HasSolidFloor, except that the ground storey (level 0) is
// always solid. Off any lot, no.
int hasSolidGround(lua_State* L) {
    const auto at = quarterTileArg(L);
    if (at && at->level == 0) {
        lua_pushboolean(L, true);
        return 1;
    }
    return hasSolidFloor(L);
}

// nWorld.HasStage(x, y, level): whether the point's quarter is on a split-level interior foundation,
// platform region 4. HasStageAny gives the same answer in the game: it loops over the tile's
// quarters but asks about the point's own quarter each time.
int hasStage(lua_State* L) {
    const ScriptCall& c = call(L);
    const auto at = quarterTileArg(L);
    if (!at || c.world == nullptr || !c.world->platformRegion()) {
        lua_pushboolean(L, false);
        return 1;
    }
    const auto region = c.world->platformRegion()(at->level, at->x, at->y, at->quarter);
    lua_pushboolean(L, region.has_value() && *region == kStagePlatformRegion);
    return 1;
}

namespace {

// One of the lot's edges or lengths on the game's axes, in tiles, from its cWorldDB bounds. A min
// edge is the first tile's low side, a max edge the last tile's far side.
int pushLotExtent(lua_State* L, const char* unsupported, double (*extent)(const World::TileBounds&)) {
    const ScriptCall& c = call(L);
    if (c.world == nullptr || !c.world->tileBounds()) {
        return stopUnsupported(L, unsupported);
    }
    lua_pushnumber(L, static_cast<lua_Number>(extent(*c.world->tileBounds())));
    return 1;
}

double minX(const World::TileBounds& b) { return b.minX; }
double maxX(const World::TileBounds& b) { return static_cast<double>(b.maxX) + 1; }
double minY(const World::TileBounds& b) { return b.minY; }
double maxY(const World::TileBounds& b) { return static_cast<double>(b.maxY) + 1; }

} // namespace

// nWorld.GetMinX() / GetMaxX() / GetMinY() / GetMaxY(): the lot's edges. GetLotSizeX() and
// GetLotSizeY(): its length on each axis, max minus min.
int getMinX(lua_State* L) { return pushLotExtent(L, "nWorld.GetMinX without the lot's bounds", minX); }
int getMaxX(lua_State* L) { return pushLotExtent(L, "nWorld.GetMaxX without the lot's bounds", maxX); }
int getMinY(lua_State* L) { return pushLotExtent(L, "nWorld.GetMinY without the lot's bounds", minY); }
int getMaxY(lua_State* L) { return pushLotExtent(L, "nWorld.GetMaxY without the lot's bounds", maxY); }
int getLotSizeX(lua_State* L) {
    return pushLotExtent(L, "nWorld.GetLotSizeX without the lot's bounds", [](const World::TileBounds& b) { return maxX(b) - minX(b); });
}
int getLotSizeY(lua_State* L) {
    return pushLotExtent(L, "nWorld.GetLotSizeY without the lot's bounds", [](const World::TileBounds& b) { return maxY(b) - minY(b); });
}

// nWorld.GetMinLevel() / GetMaxLevel(): the lot's lowest and highest levels as its cWorldDB record
// gives them. GetNumLevels(): how many there are, max minus min plus 1.
int getMinLevel(lua_State* L) {
    return pushLotExtent(L, "nWorld.GetMinLevel without the lot's bounds", [](const World::TileBounds& b) { return static_cast<double>(b.minLevel); });
}
int getMaxLevel(lua_State* L) {
    return pushLotExtent(L, "nWorld.GetMaxLevel without the lot's bounds", [](const World::TileBounds& b) { return static_cast<double>(b.maxLevel); });
}
int getNumLevels(lua_State* L) {
    return pushLotExtent(L, "nWorld.GetNumLevels without the lot's bounds",
                         [](const World::TileBounds& b) { return static_cast<double>(b.maxLevel) - b.minLevel + 1; });
}

// nWorld.IsLocked(x, y, level): whether the lot's locked-tile grid marks the tile the point lies in
// (x and y cut toward zero, level from 0). False off the grid, where the game doesn't check its bounds.
int isLocked(lua_State* L) {
    const ScriptCall& c = call(L);
    const double x = lua_tonumber(L, 1), y = lua_tonumber(L, 2);
    const std::int32_t level = argInt(L, 3);
    constexpr double kLimit = 1 << 20;  // far beyond any lot, and safe to turn into an int
    if (c.world == nullptr || !c.world->lockedTile() || !(std::fabs(x) < kLimit) || !(std::fabs(y) < kLimit)) {
        lua_pushboolean(L, false);
        return 1;
    }
    lua_pushboolean(L, c.world->lockedTile()(level, static_cast<int>(x), static_cast<int>(y)).value_or(false));
    return 1;
}

namespace {

// The facing (object data 0x01) of the game's placement direction 0.
constexpr std::int16_t kPlacementDirectionZero = 2;

// The facing a script asks for: a fifth number, counted as object data 0x01, which the game turns into
// its placement direction and back. Without one it is `facing`.
std::int16_t scriptFacing(lua_State* L, std::int16_t facing) {
    if (lua_gettop(L) == 5 && lua_type(L, 5) == LUA_TNUMBER) {
        const std::int32_t placement = (10 - static_cast<std::int32_t>(argShort(L, 5))) % 8;
        return static_cast<std::int16_t>((10 - placement) % 8);
    }
    return facing;
}

// A place as scripts give it (level from 0). None for one too far away to test.
std::optional<SnapTarget> spotFor(double x, double y, std::int32_t level, std::int16_t facing) {
    constexpr double kLimit = 1 << 14;  // far beyond any lot, and safe in 1/65536 tiles
    if (!(std::fabs(x) < kLimit) || !(std::fabs(y) < kLimit) || level < -kLimit || level > kLimit) {
        return std::nullopt;
    }
    return SnapTarget{static_cast<std::int32_t>(y * 65536.0), static_cast<std::int32_t>(x * 65536.0), level + 1, facing};
}

// Where nWorld.MoveObjectToLocation and CanMoveObjectToLocation put an object: (x, y, level) and the
// direction.
std::optional<SnapTarget> scriptLocation(lua_State* L, std::int16_t facing) {
    return spotFor(lua_tonumber(L, 2), lua_tonumber(L, 3), argInt(L, 4), scriptFacing(L, facing));
}

// Puts the object at the spot when the placement test passes there, and says whether it did.
bool moveIfItFits(lua_State* L, std::int16_t id, const SnapTarget& location) {
    ScriptCall& c = call(L);
    World& world = *c.world;
    SimObject& o = *world.find(id);
    if (!passesPlacementTest(world, o, location)) {
        return false;
    }
    // The game puts the object at the spot, then turns it, each running its Placement.
    if (c.putAndTurn) {
        SnapTarget at = location;
        at.facing.reset();
        c.putAndTurn(id, at, location.facing.value_or(o.data[1]));
    } else {
        snapTo(world, o, location);
    }
    return true;
}

} // namespace

// nWorld.CanMoveObjectToLocation(id, x, y, level[, direction]): whether MoveObjectToLocation would
// put the object there, without moving it. Without a direction it tests facing direction 2 (the
// game's placement direction 0), not the object's own.
int canMoveObjectToLocation(lua_State* L) {
    SimObject& o = objectOrError(L, argShort(L, 1));
    const auto target = scriptLocation(L, kPlacementDirectionZero);
    lua_pushboolean(L, target && passesPlacementTest(*call(L).world, o, *target));
    return 1;
}

// nWorld.MoveObjectToLocation(id, x, y, level[, direction]): moves the object to the point (x and y
// as GetObjectLocation gives them, level from 0) when the placement test passes there, and says
// whether it moved. It keeps its facing unless a fifth number gives one (see scriptLocation).
int moveObjectToLocation(lua_State* L) {
    const SimObject& o = objectOrError(L, argShort(L, 1));
    const auto location = scriptLocation(L, o.data[1]);
    lua_pushboolean(L, location && moveIfItFits(L, o.id, *location));
    return 1;
}

// nWorld.GetNumWallSections(): how many full room wall segments the lot has (World::wallSections).
int getNumWallSections(lua_State* L) {
    const ScriptCall& c = call(L);
    if (c.world == nullptr || !c.world->wallSections()) {
        return stopUnsupported(L, "nWorld.GetNumWallSections without the lot's walls");
    }
    lua_pushnumber(L, static_cast<lua_Number>(c.world->wallSections()->size()));
    return 1;
}

// nWorld.GetRoomOnSideOfWall(index, side): the room beside full room wall `index` (from 0), on its
// left for side 0 and on its right for any other side, or -1 off the room map.
int getRoomOnSideOfWall(lua_State* L) {
    const ScriptCall& c = call(L);
    const std::int32_t index = argInt(L, 1);
    const std::int32_t side = argInt(L, 2);
    if (c.world == nullptr || !c.world->wallSections()) {
        return stopUnsupported(L, "nWorld.GetRoomOnSideOfWall without the lot's walls");
    }
    const auto& sections = *c.world->wallSections();
    // The game reads no wall past the end and returns a meaningless number then.
    if (index < 0 || static_cast<std::size_t>(index) >= sections.size()) {
        return stopUnsupported(L, "nWorld.GetRoomOnSideOfWall past the last wall");
    }
    const auto& wall = sections[static_cast<std::size_t>(index)];
    if (!wall.placed) {
        return stopUnsupported(L, "nWorld.GetRoomOnSideOfWall on a wall the room graph doesn't have");
    }
    const std::int32_t room = side == 0 ? roomOnSideOfWall(c.world->rooms(), wall.from, wall.to)
                                        : roomOnSideOfWall(c.world->rooms(), wall.to, wall.from);
    lua_pushnumber(L, static_cast<std::int16_t>(room));
    return 1;
}

namespace {

// The full room wall at the script's `index` argument (from 0), its ends swapped when the `side`
// argument isn't 0, so that the side asked for is on its left.
std::pair<wallgraph::Point, wallgraph::Point> wallSideArg(lua_State* L, const char* function) {
    const ScriptCall& c = call(L);
    const std::int32_t index = argInt(L, 1);
    const std::string name = std::string("nWorld.") + function;
    if (c.world == nullptr || !c.world->wallSections()) {
        stopUnsupported(L, (name + " without the lot's walls").c_str());
    }
    const auto& sections = *c.world->wallSections();
    // The game gives meaningless numbers past the last wall.
    if (index < 0 || static_cast<std::size_t>(index) >= sections.size() || !sections[static_cast<std::size_t>(index)].placed) {
        stopUnsupported(L, (name + " on a wall the lot doesn't have").c_str());
    }
    const auto& wall = sections[static_cast<std::size_t>(index)];
    return argInt(L, 2) == 0 ? std::pair{wall.from, wall.to} : std::pair{wall.to, wall.from};
}

// Sets entry `key` of the table on top of the stack to a number.
void setEntry(lua_State* L, int key, double value) {
    lua_pushnumber(L, value);
    lua_rawseti(L, -2, key);
}

} // namespace

// nWorld.GetTileOnSideOfWall(index, side): the tile beside a full room wall as {x, y, level}.
int getTileOnSideOfWall(lua_State* L) {
    const auto [from, to] = wallSideArg(L, "GetTileOnSideOfWall");
    const auto at = pointOnSideOfWall(from, to);
    if (!at) {
        return stopUnsupported(L, "nWorld.GetTileOnSideOfWall on a broken wall");
    }
    lua_newtable(L);
    setEntry(L, 1, static_cast<int>(at->x));
    setEntry(L, 2, static_cast<int>(at->y));
    setEntry(L, 3, from.level);
    return 1;
}

// nWorld.GetOrientationAwayFromWallSide(index, side): the placement direction (0-7) that faces away
// from that side of a full room wall, and whether the wall is diagonal, as {direction, diagonal}.
int getOrientationAwayFromWallSide(lua_State* L) {
    const auto [from, to] = wallSideArg(L, "GetOrientationAwayFromWallSide");
    const float dx = to.x - from.x, dy = to.y - from.y;
    // By the wall's run: the first index is dx below 0, 0 or above, the second the same for dy.
    constexpr int kDirections[3][3] = {{7, 2, 3}, {0, 0, 4}, {5, 6, 1}};
    const auto sign = [](float v) { return v < 0 ? 0 : v > 0 ? 2 : 1; };
    lua_newtable(L);
    setEntry(L, 1, kDirections[sign(dx)][sign(dy)]);
    lua_pushboolean(L, dx != 0 && dy != 0);
    lua_rawseti(L, -2, 2);
    return 1;
}

// nWorld.FindLocationForObject(id, nearId): whether a free spot was found for the object by the other
// one, where it now stands.
int findLocationForObject(lua_State* L) {
    const ScriptCall& c = call(L);
    const std::int16_t id = argShort(L, 1), nearId = argShort(L, 2);
    for (const std::int16_t wanted : {id, nearId}) {
        if (c.world == nullptr || c.world->find(wanted) == nullptr) {
            return scriptCheckError(L, "Could not find object: %d", static_cast<int>(wanted));
        }
    }
    lua_pushboolean(L, c.placeNear && c.placeNear(id, nearId));
    return 1;
}

namespace {

// Whether one of `walls` crosses the line between a script's two points.
int pushWallBetween(lua_State* L, const WallTiles& (*walls)(const World&)) {
    const ScriptCall& c = call(L);
    const auto x0 = singleOf(lua_tonumber(L, 1)), y0 = singleOf(lua_tonumber(L, 2));
    const auto x1 = singleOf(lua_tonumber(L, 4)), y1 = singleOf(lua_tonumber(L, 5));
    const bool onLot = std::ranges::all_of(std::array{x0, y0, x1, y1}, [](float v) { return std::fabs(v) < 1e6f; });
    lua_pushboolean(L, onLot && c.world != nullptr && wallCrosses(walls(*c.world), argInt(L, 3), y0, x0, y1, x1));
    return 1;
}

} // namespace

// nWorld.IsLoadWallBetweenPoints(x1, y1, level1, x2, y2, level2): whether a wall that holds up the
// storey above crosses the line between the points. Walls count on the first point's level only.
// IsWallBetweenPoints asks for a full room wall, fences left out.
int isLoadWallBetweenPoints(lua_State* L) {
    return pushWallBetween(L, [](const World& world) -> const WallTiles& { return world.loadWalls(); });
}
int isWallBetweenPoints(lua_State* L) {
    return pushWallBetween(L, [](const World& world) -> const WallTiles& { return world.roomWalls(); });
}

// nWorld.IsLoadBearing(x, y, level): whether the point is in a room of the walls that hold up the
// storey above.
int isLoadBearing(lua_State* L) {
    const World* world = call(L).world;
    const float x = singleOf(lua_tonumber(L, 1)), y = singleOf(lua_tonumber(L, 2));
    lua_pushboolean(L, world != nullptr && world->weatherRegions().roomAt(argInt(L, 3), x, y) > 0);
    return 1;
}

// nWorld.HasRoof(x, y): whether any roof of the lot covers the point, its overhang included.
int hasRoof(lua_State* L) {
    const World* world = call(L).world;
    const float x = singleOf(lua_tonumber(L, 1)), y = singleOf(lua_tonumber(L, 2));
    if (world == nullptr || !world->roofOver() || !world->tileBounds()) {
        return stopUnsupported(L, "nWorld.HasRoof without the lot's roofs");
    }
    // The game counts the storeys from the ground, those below it too.
    const std::int32_t top = world->tileBounds()->maxLevel - world->tileBounds()->minLevel;
    lua_pushboolean(L, std::isfinite(x) && std::isfinite(y) && world->roofOver()(x, y, top));
    return 1;
}

// nWorld.MoveObjectToWallLocation(id, index, side, unused, [direction]): moves the object to a third of
// a tile from the middle of the tile on that side of a full room wall, toward the wall, when the
// placement test passes there, and says whether it did. Without a direction (counted as in
// MoveObjectToLocation) it faces direction 2, not its own.
int moveObjectToWallLocation(lua_State* L) {
    const SimObject& o = objectOrError(L, argShort(L, 1));
    ScriptCall& c = call(L);
    const std::int32_t index = argInt(L, 2);
    if (!c.world->wallSections()) {
        return stopUnsupported(L, "nWorld.MoveObjectToWallLocation without the lot's walls");
    }
    const auto& sections = *c.world->wallSections();
    if (index < 0 || static_cast<std::size_t>(index) >= sections.size() || !sections[static_cast<std::size_t>(index)].placed) {
        lua_pushboolean(L, false);
        return 1;
    }
    const auto& wall = sections[static_cast<std::size_t>(index)];
    const auto at = argInt(L, 3) == 0 ? pointOnSideOfWall(wall.from, wall.to) : pointOnSideOfWall(wall.to, wall.from);
    const auto target = at ? spotFor(at->x, at->y, wall.from.level, scriptFacing(L, kPlacementDirectionZero)) : std::nullopt;
    lua_pushboolean(L, target && moveIfItFits(L, o.id, *target));
    return 1;
}

namespace {

// A tile number from a script argument, cut to a whole number. Nothing for one no lot can have.
std::optional<int> tileArg(lua_State* L, int index) {
    const double v = lua_tonumber(L, index);
    constexpr double kLimit = 1 << 20;  // far beyond any lot, and safe to turn into an int
    return std::fabs(v) < kLimit ? std::optional(static_cast<int>(v)) : std::nullopt;
}

// Whether the ground at a corner of the lot's tiles lies below the water's height.
bool cornerUnderWater(const World& world, int x, int y) {
    const auto& b = world.tileBounds();
    if (!b || x < b->minX || x > b->maxX + 1 || y < b->minY || y > b->maxY + 1 || !world.terrainHeight() || !world.waterHeight()) {
        return false;
    }
    const auto ground = world.terrainHeight()(x, y), water = world.waterHeight()(x, y);
    return ground && water && *ground < *water;
}

// How many of the four corners of the tile the x and y arguments name are under water.
int wetCorners(lua_State* L) {
    const World* world = call(L).world;
    const auto x = tileArg(L, 1), y = tileArg(L, 2);
    int wet = 0;
    if (world != nullptr && x && y) {
        for (const auto [dx, dy] : {std::pair{0, 0}, {0, 1}, {1, 0}, {1, 1}}) {
            wet += cornerUnderWater(*world, *x + dx, *y + dy) ? 1 : 0;
        }
    }
    return wet;
}

int pushHeight(lua_State* L, const World::TerrainHeight* heights, std::optional<int> x, std::optional<int> y) {
    const auto height = heights != nullptr && *heights && x && y ? (*heights)(*x, *y) : std::nullopt;
    lua_pushnumber(L, height.value_or(0.0f));
    return 1;
}

} // namespace

// nWorld.GetTerrainElevationForXY(x, y) and GetWaterElevationForXY(x, y): the ground's and the
// water's height at the corner (x, y) cut to whole tiles. GetWaterElevationForObject(id) is the
// water's height at the corner of the tile the object stands on. 0 without the lot's heights.
int getTerrainElevationForXy(lua_State* L) {
    const World* world = call(L).world;
    return pushHeight(L, world != nullptr ? &world->terrainHeight() : nullptr, tileArg(L, 1), tileArg(L, 2));
}

int getWaterElevationForXy(lua_State* L) {
    const World* world = call(L).world;
    return pushHeight(L, world != nullptr ? &world->waterHeight() : nullptr, tileArg(L, 1), tileArg(L, 2));
}

int getWaterElevationForObject(lua_State* L) {
    const SimObject& o = objectOrError(L, argShort(L, 1));
    constexpr int kTile = 65536;  // positions are in 1/65536 tiles
    return pushHeight(L, &call(L).world->waterHeight(), o.y / kTile, o.x / kTile);
}

// nWorld.IsWaterOnTile(x, y) and IsWaterOnEntireTile(x, y): whether any, or every, corner of the
// tile on the ground storey is under the lot's water. Pools don't count.
int isWaterOnTile(lua_State* L) {
    lua_pushboolean(L, wetCorners(L) > 0);
    return 1;
}

int isWaterOnEntireTile(lua_State* L) {
    lua_pushboolean(L, wetCorners(L) == 4);
    return 1;
}

// nWorld.IsPoolOnTile(x, y): whether the point is pool water (see World::inPoolWater).
int isPoolOnTile(lua_State* L) {
    const World* world = call(L).world;
    lua_pushboolean(L, world != nullptr && world->inPoolWater(-1, lua_tonumber(L, 1), lua_tonumber(L, 2)));
    return 1;
}

// nWorld.IsDeckOnTile(x, y): whether a deck (platform regions 1 and 2) or a stage (4) covers the
// whole tile on any storey from the ground up.
int isDeckOnTile(lua_State* L) {
    const World* world = call(L).world;
    const auto x = tileArg(L, 1), y = tileArg(L, 2);
    bool deck = false;
    if (world != nullptr && world->platformRegion() && world->tileBounds() && x && y) {
        const auto& b = *world->tileBounds();
        constexpr int kHighestStorey = 127;  // a broken lot's bounds may name any level
        const bool onLot = *x >= b.minX && *x <= b.maxX && *y >= b.minY && *y <= b.maxY && b.minLevel <= 0;
        for (int level = 0; onLot && !deck && level <= std::min(b.maxLevel, kHighestStorey); ++level) {
            const auto region = world->platformRegion()(level, *x, *y, 0);
            deck = region && (*region == 1 || *region == 2 || *region == kStagePlatformRegion);
            for (int quarter = 1; deck && quarter < 4; ++quarter) {
                deck = world->platformRegion()(level, *x, *y, quarter) == region;
            }
        }
    }
    lua_pushboolean(L, deck);
    return 1;
}

// nWorld.IsOnLot(x, y, level): whether the point lies on the lot, its edges included, and on one of
// its levels.
int isOnLot(lua_State* L) {
    const World* world = call(L).world;
    const auto x = singleOf(lua_tonumber(L, 1)), y = singleOf(lua_tonumber(L, 2));
    const std::int32_t level = argInt(L, 3);
    bool on = false;
    if (world != nullptr && world->tileBounds()) {
        const auto& b = *world->tileBounds();
        on = x >= minX(b) && x <= maxX(b) && y >= minY(b) && y <= maxY(b) && level >= b.minLevel && level <= b.maxLevel;
    }
    lua_pushboolean(L, on);
    return 1;
}

// nWorld.HasDriveway(x, y, level): whether an object of category 0x68 (object data 0x3B), a piece of
// driveway, lies on the tile.
int hasDriveway(lua_State* L) {
    constexpr std::size_t kCategory = 0x3B;
    constexpr std::int16_t kDriveway = 0x68;
    World* world = call(L).world;
    const auto x = tileArg(L, 1), y = tileArg(L, 2);
    const int level = argInt(L, 3);
    lua_pushboolean(L, world != nullptr && x && y && world->nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& o) {
        return o.data[kCategory] == kDriveway && o.tile && o.tile->x == *y && o.tile->y == *x && o.tile->level == level + 1;
    }) != nullptr);
    return 1;
}

// nWorld.GetMinTileX() and the like: the lot's first and last tile on each axis, and how many there
// are along it.
int getMinTileX(lua_State* L) { return pushLotExtent(L, "nWorld.GetMinTileX without the lot's bounds", minX); }
int getMinTileY(lua_State* L) { return pushLotExtent(L, "nWorld.GetMinTileY without the lot's bounds", minY); }
int getMaxTileX(lua_State* L) {
    return pushLotExtent(L, "nWorld.GetMaxTileX without the lot's bounds", [](const World::TileBounds& b) { return static_cast<double>(b.maxX); });
}
int getMaxTileY(lua_State* L) {
    return pushLotExtent(L, "nWorld.GetMaxTileY without the lot's bounds", [](const World::TileBounds& b) { return static_cast<double>(b.maxY); });
}
int getNumTilesX(lua_State* L) {
    return pushLotExtent(L, "nWorld.GetNumTilesX without the lot's bounds", [](const World::TileBounds& b) { return maxX(b) - minX(b); });
}
int getNumTilesY(lua_State* L) {
    return pushLotExtent(L, "nWorld.GetNumTilesY without the lot's bounds", [](const World::TileBounds& b) { return maxY(b) - minY(b); });
}

namespace {

// The tiles the footprint of a one-part object covers on the lot's grid, in order of x, then y. The
// game keeps them counted from the lot's first tile and lowest level, and one tile past the lot's far
// edges still counts. Empty for an object off the lot, or on a fence post, which the game lists apart.
std::set<std::array<std::int32_t, 3>> coveredTiles(const World& world, const SimObject& o) {
    constexpr std::size_t kPlacementFlags = 0x2A;
    constexpr std::uint16_t kOnFenceTop = 0x2000;
    std::set<std::array<std::int32_t, 3>> tiles;
    const auto& b = world.tileBounds();
    const std::int32_t level = o.level - 1;
    if (!b || o.x == kOffLot || level < b->minLevel || level > b->maxLevel ||
        (static_cast<std::uint16_t>(o.data[kPlacementFlags]) & kOnFenceTop) != 0) {
        return tiles;
    }
    // Clamped before it is made whole, so that a broken model's sizes stay in range.
    const auto tile = [](float v, std::int32_t lowest, std::int32_t highest) {
        return static_cast<std::int32_t>(std::clamp(std::floor(v), static_cast<float>(lowest), static_cast<float>(highest)));
    };
    for (const auto& [x0, y0, x1, y1] : world.objectFootprint()(o)) {
        if (!std::isfinite(x0) || !std::isfinite(y0) || !std::isfinite(x1) || !std::isfinite(y1)) {
            continue;
        }
        const std::int32_t lastX = tile(x1, b->minX - 1, b->maxX + 1), lastY = tile(y1, b->minY - 1, b->maxY + 1);
        for (std::int32_t x = tile(x0, b->minX, b->maxX + 2); x <= lastX; ++x) {
            for (std::int32_t y = tile(y0, b->minY, b->maxY + 2); y <= lastY; ++y) {
                tiles.insert({x - b->minX, y - b->minY, level - b->minLevel});
            }
        }
    }
    return tiles;
}

} // namespace

// nWorld.GetObjectTiles(id): the tiles an object takes, one for each part of a multi-tile object,
// lead first, as a table from 1 of {x, y, level}. A one-part object that spans tiles (a two-way door, or
// a type with object type field 0x4E) lists every tile it covers (see coveredTiles).
int getObjectTiles(lua_State* L) {
    const SimObject& o = objectOrError(L, argShort(L, 1));
    constexpr std::size_t kSpansTiles = 0x4E, kDoorFlags = 0x0D;
    constexpr int kDoorType = 8;
    constexpr std::int16_t kTwoWay = 0x50;
    if (o.definition.field(objd::field::kMultiTileMasterId) == 0 &&
        (o.definition.field(kSpansTiles) != 0 ||
         (o.definition.field(objd::field::kType) == kDoorType && (o.data[kDoorFlags] & kTwoWay) != 0))) {
        if (!call(L).world->objectFootprint()) {
            return stopUnsupported(L, "nWorld.GetObjectTiles of an object that spans tiles, without its model");
        }
        const auto tiles = coveredTiles(*call(L).world, o);
        if (tiles.empty()) {
            return scriptCheckError(L, "Could not find object tile references: %d", static_cast<int>(o.id));
        }
        lua_newtable(L);
        int n = 0;
        for (const auto& [x, y, level] : tiles) {
            lua_newtable(L);
            setEntry(L, 1, x);
            setEntry(L, 2, y);
            setEntry(L, 3, level);
            lua_rawseti(L, -2, ++n);
        }
        return 1;
    }
    World& world = *call(L).world;
    constexpr std::size_t kLead = 0x13;
    const std::int16_t lead = o.definition.field(objd::field::kMultiTileMasterId) != 0 ? o.data[kLead] : std::int16_t{0};
    std::vector<const SimObject*> parts;
    if (lead == 0) {
        parts.push_back(&o);
    } else {
        const auto part = [lead](const SimObject& other) { return other.data[kLead] == lead; };
        for (const SimObject* p = world.nextAfter(std::numeric_limits<std::int16_t>::min(), part); p != nullptr; p = world.nextAfter(p->id, part)) {
            parts.insert(p->id == lead ? parts.begin() : parts.end(), p);
        }
    }
    lua_newtable(L);
    int n = 0;
    for (const SimObject* p : parts) {
        lua_newtable(L);
        setEntry(L, 1, p->y >> 16);
        setEntry(L, 2, p->x >> 16);
        setEntry(L, 3, p->level - 1);
        lua_rawseti(L, -2, ++n);
    }
    return 1;
}

// nWorld.GetSnowAccumulationLevelOnTile(x, y): the snow's depth on the ground at a point (see snowDepth).
int getSnowAccumulationLevelOnTile(lua_State* L) {
    const World* world = call(L).world;
    lua_pushnumber(L, world != nullptr ? snowDepth(*world, lua_tonumber(L, 1), lua_tonumber(L, 2)) : 0);
    return 1;
}

// nWorld.IsBeachLocation(x, y, mask): see content::isBeachLocation.
int isBeachLocation(lua_State* L) {
    const ScriptCall& c = call(L);
    const double x = lua_tonumber(L, 1), y = lua_tonumber(L, 2);
    const std::int32_t mask = argInt(L, 3);
    if (c.world == nullptr || !c.world->tileBounds()) {
        lua_pushboolean(L, false);
        return 1;
    }
    const auto& b = *c.world->tileBounds();
    const content::WorldBounds bounds{b.minX, b.minY, b.minLevel, b.maxX, b.maxY, b.maxLevel};
    lua_pushboolean(L, content::isBeachLocation(bounds, c.world->lotShape().beachSide, x, y, mask));
    return 1;
}

// nWorld.GetObjectsOnTile(x, y, level[, all]): the ids of the objects on the tile, in the tile
// coordinates GetObjectTile gives, as an array. Without `all`, objects whose data 0x38 has bit 0x1
// or 0x4 are left out. Two object flags the game also skips are not kept yet.
int getObjectsOnTile(lua_State* L) {
    const int x = argInt(L, 1), y = argInt(L, 2), level = argInt(L, 3);
    const bool all = lua_gettop(L) >= 4 && lua_type(L, 4) == LUA_TBOOLEAN && lua_toboolean(L, 4) != 0;
    return pushObjectIds(L, [&](const SimObject& o) {
        return o.tile && o.tile->x == y && o.tile->y == x && o.tile->level == level + 1 &&
               (all || (o.data[kSearchSkipFlagsField] & 0x05) == 0);
    });
}

// nWorld.GetObjectTile(id) / GetObjectLocation(id): three values, the position's second and first
// coordinates (whole tiles, or tile units as numbers) and the level counted from 0.
int getObjectTile(lua_State* L) {
    const SimObject& o = objectOrError(L, argShort(L, 1));
    lua_pushnumber(L, o.y >> 16);
    lua_pushnumber(L, o.x >> 16);
    lua_pushnumber(L, o.level - 1);
    return 3;
}

int getObjectLocation(lua_State* L) {
    const SimObject& o = objectOrError(L, argShort(L, 1));
    lua_pushnumber(L, static_cast<float>(o.y) / 65536.0f);
    lua_pushnumber(L, static_cast<float>(o.x) / 65536.0f);
    lua_pushnumber(L, static_cast<float>(o.level - 1));
    return 3;
}

// nWorld.GetTerrainElevationForObject(id): the ground's height at the corner of the tile the object
// stands on (its location's x and y cut to whole tiles), whatever its level. 0 without the lot's
// heights.
int getTerrainElevationForObject(lua_State* L) {
    const ScriptCall& c = call(L);
    const SimObject& o = objectOrError(L, argShort(L, 1));
    constexpr float kTile = 65536.0f;  // positions are in 1/65536 tiles
    const auto x = static_cast<int>(static_cast<float>(o.y) / kTile), y = static_cast<int>(static_cast<float>(o.x) / kTile);
    const auto height = c.world && c.world->terrainHeight() ? c.world->terrainHeight()(x, y) : std::nullopt;
    lua_pushnumber(L, height.value_or(0.0f));
    return 1;
}

// nWorld.IsOutsideForWeather(x, y, level): whether rain and snow reach a point (x and y as
// GetObjectLocation gives them). Points off the lot are not. Points inside a region of the lot's
// second room layer never are. Others are as the lot's outside grid has them.
int isOutsideForWeather(lua_State* L) {
    const ScriptCall& c = call(L);
    static const RoomMap kNone;
    const RoomMap& regions = c.world ? c.world->weatherRegions() : kNone;  // a reference: no copy of the map
    const auto x = singleOf(lua_tonumber(L, 1)), y = singleOf(lua_tonumber(L, 2));
    const auto level = argInt(L, 3);
    if (!(x >= 0 && y >= 0 && x < static_cast<float>(regions.width()) && y < static_cast<float>(regions.height()) &&
          level >= regions.firstLevel() && level < regions.firstLevel() + regions.levelCount())) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const std::optional<bool> open = c.world ? c.world->outside().open(level, x, y) : std::nullopt;
    lua_pushboolean(L, open.value_or(false) ? 1 : 0);
    return 1;
}

// nWorld.GetLoadBearingRoomAtLocation(x, y, level): the region of the lot's walls and roofs (the
// layer IsOutsideForWeather reads) at tile (x, y), all three taken as whole numbers. It reads the
// tile's first quarter as the game saves quarters (the one a whole-number position falls in). 0 is
// not enclosed, -1 off the grid.
int getLoadBearingRoomAtLocation(lua_State* L) {
    const ScriptCall& c = call(L);
    const std::int32_t x = argInt(L, 1), y = argInt(L, 2), level = argInt(L, 3);
    constexpr int kFirstSavedQuarter = 3;  // saved quarter element 0
    lua_pushnumber(L, c.world ? c.world->weatherRegions().quarterRoom(level, x, y, kFirstSavedQuarter) : RoomMap::kNoRoom);
    return 1;
}

// nWorld.GetRoomAtLocation(x, y, level): the same for the lot's rooms as the game saves them.
int getRoomAtLocation(lua_State* L) {
    const ScriptCall& c = call(L);
    const std::int32_t x = argInt(L, 1), y = argInt(L, 2), level = argInt(L, 3);
    constexpr int kFirstSavedQuarter = 3;  // saved quarter element 0
    lua_pushnumber(L, c.world ? c.world->rooms().quarterRoom(level, x, y, kFirstSavedQuarter) : RoomMap::kNoRoom);
    return 1;
}

// WeatherInfo: the lot's weather and season. Getters return a value, setters change it
// for the rest of the visit, and isCameraIndoors is false until the camera says otherwise.
int newWeatherInfo(lua_State* L) { return pushInstance(L, "WeatherInfo", 0); }

int newNeighborhoodManager(lua_State* L) { return pushInstance(L, "NeighborhoodManager", 0); }

namespace {

// The name scripts know a neighborhood type by.
const char* typeName(std::int32_t type) {
    constexpr const char* kNames[] = {"primary", "university", "downtown", "suburb", "asia", "mountains", "tropics"};
    return type >= 1 && type <= 7 ? kNames[type - 1] : "unknown";
}

// The type a name stands for, 0 for an unknown name.
std::int32_t typeOfName(const char* name) {
    for (std::int32_t type = 1; type <= 7; ++type) {
        if (name != nullptr && std::strcmp(typeName(type), name) == 0) {
            return type;
        }
    }
    return 0;
}

const nhoodid::NeighborhoodId* currentNeighborhood(const ScriptCall& c) {
    const auto id = c.world ? c.world->neighborhoodId() : std::nullopt;
    return id ? c.world->neighborhoodById(*id) : nullptr;
}

const nhoodid::NeighborhoodId* neighborhoodArg(lua_State* L) {
    const ScriptCall& c = call(L);
    return c.world ? c.world->neighborhoodById(argInt(L, 2)) : nullptr;
}

} // namespace

// NeighborhoodManager:isValidNeighborhood(id): whether the Neighborhoods folder has that neighborhood.
int neighborhoodManagerIsValid(lua_State* L) {
    lua_pushboolean(L, neighborhoodArg(L) != nullptr);
    return 1;
}

// NeighborhoodManager:getNumNeighborhoodsOfType(typeName, [value]): how many sub-neighborhoods of the
// current neighborhood have that type (any type for an unknown name) and, when a number is given,
// that value (NeighborhoodId::pack).
int neighborhoodManagerCountOfType(lua_State* L) {
    const ScriptCall& c = call(L);
    const std::int32_t type = typeOfName(lua_tostring(L, 2));
    const std::optional<std::int64_t> value =
        lua_gettop(L) >= 3 && lua_type(L, 3) == LUA_TNUMBER ? std::optional(argInteger(L, 3)) : std::nullopt;
    const auto* current = currentNeighborhood(c);
    const auto* all = c.world ? c.world->allNeighborhoods() : nullptr;
    std::int32_t count = 0;
    if (current != nullptr && all != nullptr) {
        for (const auto& [id, n] : *all) {
            if (n.prefix == current->prefix && n.isSub() && (type == 0 || n.type == type) &&
                (!value || n.pack == *value)) {
                ++count;
            }
        }
    }
    lua_pushnumber(L, count);
    return 1;
}

// NeighborhoodManager:getNeighborhoodType(id): its type's name, "unknown" for an unknown id.
int neighborhoodManagerType(lua_State* L) {
    const auto* n = neighborhoodArg(L);
    lua_pushstring(L, typeName(n ? n->type : 0));
    return 1;
}

// NeighborhoodManager:getCurrentNeighborhoodType(): the type of the neighborhood the lot is in.
int neighborhoodManagerCurrentType(lua_State* L) {
    const auto* n = currentNeighborhood(call(L));
    lua_pushstring(L, typeName(n ? n->type : 0));
    return 1;
}

// NeighborhoodManager:getSeasonOfQuadrant(id, quadrant): the season of a quadrant (0-3) of that
// neighborhood, -1 for an unknown id.
int neighborhoodManagerSeasonOfQuadrant(lua_State* L) {
    const auto* n = neighborhoodArg(L);
    if (n == nullptr) {
        lua_pushnumber(L, -1);
        return 1;
    }
    const std::int32_t quadrant = argInt(L, 3);
    if (quadrant < 0 || quadrant >= static_cast<std::int32_t>(n->seasons.size())) {
        return stopUnsupported(L, "getSeasonOfQuadrant outside quadrants 0-3");
    }
    lua_pushnumber(L, n->seasons[static_cast<std::size_t>(quadrant)]);
    return 1;
}

// NeighborhoodManager:getNeighborhoodIds(): a table from 1 of the ids of the neighborhood the lot is
// in and its sub-neighborhoods, the main one first, then the others in the game's order. Empty when
// the lot's neighborhood isn't known.
int neighborhoodManagerIds(lua_State* L) {
    const ScriptCall& c = call(L);
    lua_newtable(L);
    const auto* current = currentNeighborhood(c);
    const auto* ids = current != nullptr ? c.world->neighborhoodList(current->prefix) : nullptr;
    if (ids == nullptr) {
        return 1;
    }
    for (std::size_t i = 0; i < ids->size(); ++i) {
        lua_pushnumber(L, static_cast<lua_Number>(i + 1));
        lua_pushnumber(L, (*ids)[i]);
        lua_rawset(L, -3);
    }
    return 1;
}

int isCameraIndoors(lua_State* L) {
    lua_pushboolean(L, 0);
    return 1;
}

// GetCustomStationNames(): the player's own stations' names in a table from 1. With none the table
// is empty, not nil, as the stereo's start script indexes it without a check.
int getCustomStationNames(lua_State* L) {
    const World* world = call(L).world;
    std::vector<std::string> names;
    if (world != nullptr && world->customStationNames()) {
        names = world->customStationNames()();
    }
    lua_newtable(L);
    for (std::size_t i = 0; i < names.size(); ++i) {
        lua_pushstring(L, names[i].c_str());
        lua_rawseti(L, -2, static_cast<int>(i) + 1);
    }
    return 1;
}

// StartSound(object, name) starts a sound event on an object as Play Sound Event does. Returns true.
// Whether the game keeps a hidden object silent here is not known yet.
int startSound(lua_State* L) {
    const char* name = lua_tostring(L, 2);
    const World* world = call(L).world;
    if (name != nullptr && world != nullptr && world->soundEvents()) {
        world->soundEvents()({name, objectOrError(L, argShort(L, 1)).id, false});
    }
    lua_pushboolean(L, 1);
    return 1;
}

} // namespace ts2::sim::lua_detail
