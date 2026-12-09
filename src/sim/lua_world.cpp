#include "sim/lua_internals.hpp"

#include "content/lot.hpp"
#include "sim/snap.hpp"

#include <cstring>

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

// Where nWorld.MoveObjectToLocation and CanMoveObjectToLocation put an object: (x, y, level) and the
// direction (object data 0x01). A fifth number is a direction as object data 0x01 counts them, which
// the game turns into its placement direction and back, and without one the facing is `facing`.
// None for a place too far away to test.
std::optional<SnapTarget> scriptLocation(lua_State* L, std::int16_t facing) {
    const double x = lua_tonumber(L, 2), y = lua_tonumber(L, 3);
    const std::int32_t level = argInt(L, 4);
    if (lua_gettop(L) == 5 && lua_type(L, 5) == LUA_TNUMBER) {
        const std::int32_t placement = (10 - static_cast<std::int32_t>(argShort(L, 5))) % 8;
        facing = static_cast<std::int16_t>((10 - placement) % 8);
    }
    constexpr double kLimit = 1 << 14;  // far beyond any lot, and safe in 1/65536 tiles
    if (!(std::fabs(x) < kLimit) || !(std::fabs(y) < kLimit) || level < -kLimit || level > kLimit) {
        return std::nullopt;
    }
    return SnapTarget{static_cast<std::int32_t>(y * 65536.0), static_cast<std::int32_t>(x * 65536.0), level + 1, facing};
}

} // namespace

// nWorld.CanMoveObjectToLocation(id, x, y, level[, direction]): whether MoveObjectToLocation would
// put the object there, without moving it. Without a direction it tests facing direction 2 (the
// game's placement direction 0), not the object's own.
int canMoveObjectToLocation(lua_State* L) {
    SimObject& o = objectOrError(L, argShort(L, 1));
    constexpr std::int16_t kPlacementDirectionZero = 2;
    const auto target = scriptLocation(L, kPlacementDirectionZero);
    lua_pushboolean(L, target && !placementCode(*call(L).world, o, *target, true));
    return 1;
}

// nWorld.MoveObjectToLocation(id, x, y, level[, direction]): moves the object to the point (x and y
// as GetObjectLocation gives them, level from 0) when the placement test passes there, and says
// whether it moved. It keeps its facing unless a fifth number gives one (see scriptLocation).
int moveObjectToLocation(lua_State* L) {
    SimObject& o = objectOrError(L, argShort(L, 1));
    const auto location = scriptLocation(L, o.data[1]);
    if (!location) {
        lua_pushboolean(L, false);
        return 1;
    }
    World& world = *call(L).world;
    const bool fits = !placementCode(world, o, *location, true);
    // The game puts the object at the spot, then turns it, each running its Placement.
    if (fits && call(L).putAndTurn) {
        SnapTarget at = *location;
        at.facing.reset();
        call(L).putAndTurn(o.id, at, location->facing.value_or(o.data[1]));
    } else if (fits) {
        snapTo(world, o, *location);
    }
    lua_pushboolean(L, fits);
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

// WeatherInfo: the neighborhood's weather and season. Getters return a value, setters change it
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
            if (n.prefix == current->prefix && !n.subPrefix.empty() && (type == 0 || n.type == type) &&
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
