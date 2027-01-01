#include "sim/lua_internals.hpp"
#include "sim/room_access.hpp"
#include "sim/snap.hpp"
#include "sim/turn.hpp"

#include <map>
#include <set>

namespace ts2::sim::lua_detail {

namespace {

// ObjectManager methods (called as GlobalObjManager:method(...), so arguments start at 2).

constexpr std::int16_t kErrorDataOutOfRange = 7;
constexpr std::size_t kLeadTileObjectField = 0x13, kRoomField = 0x1D;

// The leads of the objects with a Portal function (OBJf 15) on any part.
std::set<std::int16_t> objectsWithPortals(const World& world, CodeSource& code) {
    constexpr std::uint16_t kPortalFunction = 15;
    std::set<std::int16_t> leads;
    world.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& o) {
        const ObjectType* type = code.objectType(o.definition.guid());
        const auto* functions = type != nullptr ? code.objectFunctions(*type) : nullptr;
        if (functions != nullptr && kPortalFunction < functions->size() && (*functions)[kPortalFunction].action != 0) {
            leads.insert(o.data[kLeadTileObjectField] > 0 ? o.data[kLeadTileObjectField] : o.id);
        }
        return false;
    });
    return leads;
}

bool searchable(const SimObject& o, bool includeSkipped) {
    return includeSkipped || (o.data[kSearchSkipFlagsField] & 0x05) == 0;
}

// The parts of the multi-tile object that object `id` belongs to (they share its lead's id in object
// data 0x13), in falling id order as Set to Next walks them.
int pushMultiTileParts(lua_State* L, std::int16_t id, bool includeSkipped) {
    ScriptCall& c = call(L);
    const SimObject* o = c.world != nullptr ? c.world->find(id) : nullptr;
    if (o == nullptr) {
        return scriptCheckError(L, "Could not find object: %d", static_cast<int>(id));
    }
    if (o->definition.field(objd::field::kMultiTileMasterId) == 0) {
        return scriptCheckError(L, "Object is not a multi-tile object.");
    }
    const std::int16_t lead = o->data[kLeadTileObjectField];
    std::vector<std::int16_t> parts;
    c.world->nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& s) {
        const bool part = s.id == id || (lead > 0 && s.data[kLeadTileObjectField] == lead &&
                                         s.definition.field(objd::field::kMultiTileMasterId) != 0);
        if (part && searchable(s, includeSkipped)) {
            parts.push_back(s.id);
        }
        return false;
    });
    lua_newtable(L);
    int n = 0;
    for (auto it = parts.rbegin(); it != parts.rend(); ++it) {
        lua_pushnumber(L, ++n);
        lua_pushnumber(L, *it);
        lua_settable(L, -3);
    }
    return 1;
}

// The first object (Sim, for getPersonIdFromGUID) of a type, 0 when there is none. An unknown
// type is error 0x7A.
int firstOfType(lua_State* L, bool person) {
    ScriptCall& c = call(L);
    const std::uint32_t guid = argUnsigned(L, 2);
    if (c.code == nullptr || c.code->objectType(guid) == nullptr) {
        return gameError(L, kErrorBadGuid);
    }
    lua_pushnumber(L, c.world ? c.world->firstWithGuid(guid, person) : 0);
    return 1;
}

// Data tables (ObjectDataTable, NeighborDataTable, nDataTable).

} // namespace

// Whether the value at index is a userdata whose metatable is the class's own. Scripts can't make
// a userdata or reach a class's metatable, so this tells the C++ type apart.
bool isClassUserdata(lua_State* L, int index, const char* className) {
    if (lua_type(L, index) != LUA_TUSERDATA || lua_getmetatable(L, index) == 0) {
        return false;
    }
    luaL_getmetatable(L, className);
    const bool same = lua_rawequal(L, -1, -2) != 0;
    lua_pop(L, 2);
    return same;
}

// The Instance a method is called on (self, argument 1), null when argument 1 is not one.
const Instance* selfInstance(lua_State* L) {
    if (lua_type(L, 1) != LUA_TUSERDATA || isClassUserdata(L, 1, kTokenClass) || lua_getmetatable(L, 1) == 0) {
        return nullptr;
    }
    lua_pushstring(L, kInstanceMarker);
    lua_rawget(L, -2);
    const bool instance = lua_toboolean(L, -1) != 0;
    lua_pop(L, 2);
    return instance ? static_cast<const Instance*>(lua_touserdata(L, 1)) : nullptr;
}

int pushInstance(lua_State* L, const char* className, std::int32_t id) {
    new (lua_newuserdata(L, sizeof(Instance))) Instance{id};
    luaL_getmetatable(L, className);
    lua_setmetatable(L, -2);
    return 1;
}

// The Sim with this object id on the lot, or null.
const SimObject* personOnLot(ScriptCall& c, std::int16_t id) {
    const SimObject* o = c.world ? c.world->find(id) : nullptr;
    return o != nullptr && o->isPerson() ? o : nullptr;
}

int objectManagerVerifyObjectId(lua_State* L) {
    ScriptCall& c = call(L);
    lua_pushboolean(L, c.world != nullptr && c.world->find(argShort(L, 2)) != nullptr);
    return 1;
}

int objectManagerVerifyNeighborId(lua_State* L) {
    ScriptCall& c = call(L);
    lua_pushboolean(L, c.world != nullptr && c.world->neighbor(argShort(L, 2)) != nullptr);
    return 1;
}

int objectManagerIsValidObjectGuid(lua_State* L) {
    ScriptCall& c = call(L);
    lua_pushboolean(L, c.code != nullptr && c.code->objectType(argUnsigned(L, 2)) != nullptr);
    return 1;
}

int objectManagerGetObjectGuidFromObjectId(lua_State* L) {
    const SimObject& o = objectOrError(L, argShort(L, 2));
    lua_pushnumber(L, static_cast<std::int32_t>(o.definition.guid()));
    return 1;
}

// getDirectionToObject(from, to): one of 8 directions from the first object to the second, as Get
// Direction To gives it (see octant).
int objectManagerGetDirectionToObject(lua_State* L) {
    const std::int16_t fromId = argShort(L, 2), toId = argShort(L, 3);
    ScriptCall& c = call(L);
    const SimObject* from = c.world != nullptr ? c.world->find(fromId) : nullptr;
    if (from == nullptr) {
        return scriptCheckError(L, "Could not find object: %d", static_cast<int>(fromId));
    }
    const SimObject* to = c.world->find(toId);
    if (to == nullptr) {
        return scriptCheckError(L, "Could not find object: %d", static_cast<int>(toId));
    }
    const float dx = static_cast<float>(to->x) / 65536.0f - static_cast<float>(from->x) / 65536.0f;
    const float dy = static_cast<float>(to->y) / 65536.0f - static_cast<float>(from->y) / 65536.0f;
    lua_pushnumber(L, octant(dx, dy));
    return 1;
}

// getDistanceBetweenObjects(a, b): the distance between two objects in tiles (see objectDistance).
int objectManagerGetDistanceBetweenObjects(lua_State* L) {
    const std::int16_t aId = argShort(L, 2), bId = argShort(L, 3);
    ScriptCall& c = call(L);
    const SimObject* a = c.world != nullptr ? c.world->find(aId) : nullptr;
    if (a == nullptr) {
        return scriptCheckError(L, "Could not find object: %d", static_cast<int>(aId));
    }
    const SimObject* b = c.world->find(bId);
    if (b == nullptr) {
        return scriptCheckError(L, "Could not find object: %d", static_cast<int>(bId));
    }
    lua_pushnumber(L, objectDistance(*a, *b));
    return 1;
}

int objectManagerGetObjectIdFromGuid(lua_State* L) { return firstOfType(L, false); }

int objectManagerGetPersonIdFromGuid(lua_State* L) { return firstOfType(L, true); }

// getPersonIds([includeSkipped], [speciesMask]): the Sims on the lot. A species mask keeps those
// whose bit 1 << species is set.
int objectManagerGetPersonIds(lua_State* L) {
    const bool includeSkipped = lua_gettop(L) >= 2 && lua_type(L, 2) == LUA_TBOOLEAN && lua_toboolean(L, 2);
    const std::uint32_t mask = lua_gettop(L) >= 3 && lua_type(L, 3) == LUA_TNUMBER ? argUnsigned(L, 3) : 0;
    return pushObjectIds(L, [&](const SimObject& s) {
        return s.isPerson() && searchable(s, includeSkipped) &&
               (mask == 0 || (mask & (1u << (s.personData[kSpeciesPersonData] & 0x1F))) != 0);
    });
}

// getObjectIds(query, values..., [includeSkipped]): kQuery_All, kQuery_ByGUID (values: the GUID),
// kQuery_ForPartsofMultiTileObject (values: an object id), kQuery_ByObjectDataField (values: field,
// value) or kQuery_ByAccessibleRooms (values: a neighbor id, error 0x37 for an unknown one).
int objectManagerGetObjectIds(lua_State* L) {
    const int top = lua_gettop(L);
    const int query = top >= 2 ? argInt(L, 2) : 0;
    std::int64_t values[2] = {0, 0};
    int count = 0;
    bool includeSkipped = false;
    for (int i = 3; i <= top; ++i) {
        if (lua_type(L, i) == LUA_TNUMBER && count < 2) {
            values[count++] = argInteger(L, i);
        } else if (lua_type(L, i) == LUA_TBOOLEAN) {
            includeSkipped = lua_toboolean(L, i) != 0;
            break;
        }
    }
    switch (query) {
    case 0:
        return pushObjectIds(L, [&](const SimObject& s) { return searchable(s, includeSkipped); });
    case 1: {
        const auto guid = static_cast<std::uint32_t>(values[0]);
        return pushObjectIds(L, [&](const SimObject& s) { return s.definition.guid() == guid && searchable(s, includeSkipped); });
    }
    case 2:
        if (count == 0) {
            return scriptCheckError(L, "Missing object id parameter searching for parts of multi-tile object.");
        }
        return pushMultiTileParts(L, static_cast<std::int16_t>(values[0]), includeSkipped);
    case 3: {
        if (values[0] > 0x71 || values[0] < 0) {
            return gameError(L, kErrorDataOutOfRange);
        }
        const auto field = static_cast<std::size_t>(values[0]);
        const auto value = static_cast<std::int16_t>(values[1]);
        // By room (object data 0x1D), a door or window is found from both rooms it joins.
        const ScriptCall& c = call(L);
        const auto portals = field == kRoomField && c.world != nullptr && c.code != nullptr ? objectsWithPortals(*c.world, *c.code) : std::set<std::int16_t>{};
        std::map<std::int16_t, std::optional<std::array<std::int16_t, 2>>> joined;  // by lead
        return pushObjectIds(L, [&](const SimObject& s) {
            if (!searchable(s, includeSkipped)) {
                return false;
            }
            if (s.data[field] == value) {
                return true;
            }
            const std::int16_t lead = s.data[kLeadTileObjectField] > 0 ? s.data[kLeadTileObjectField] : s.id;
            if (!portals.contains(lead) || s.x == kOffLot || !s.tile) {
                return false;
            }
            auto known = joined.find(lead);
            if (known == joined.end()) {
                known = joined.emplace(lead, roomsJoinedBy(*c.world, *c.code, s)).first;
            }
            const auto& rooms = known->second;
            return rooms && ((*rooms)[0] == value || (*rooms)[1] == value);
        });
    }
    case 4: {
        // The objects in the rooms the neighbor's Sim can reach from the room it stands in (see
        // Execution::accessibleRooms). None while that Sim isn't on the lot.
        ScriptCall& c = call(L);
        const auto neighbor = static_cast<std::int16_t>(values[0]);
        if (c.world == nullptr || c.world->neighbor(neighbor) == nullptr) {
            return gameError(L, kErrorMissingNeighbor);
        }
        const std::int16_t simId = c.world->neighborData(neighbor, 0).value_or(0);
        const SimObject* sim = simId != 0 ? c.world->find(simId) : nullptr;
        std::set<std::int16_t> rooms;
        if (sim != nullptr && sim->x != kOffLot && sim->y != kOffLot && c.accessibleRooms) {
            rooms = c.accessibleRooms(sim->id);
        }
        return pushObjectIds(L, [&](const SimObject& s) { return rooms.contains(s.data[kRoomField]) && searchable(s, includeSkipped); });
    }
    default:
        return stopUnsupported(L, "ObjectManager:getObjectIds with an unknown query");
    }
}

// Whether a neighbor's object type is 0x11, a Sim who exists only in family trees, as an unlinked
// one's becomes. Scripts listing neighbors leave these out.
bool isFamilyTreeOnly(const ScriptCall& c, std::int16_t id) {
    constexpr std::uint16_t kFamilyTreeOnlyType = 0x11;
    const SavedNeighbor* neighbor = c.world->neighbor(id);
    if (neighbor == nullptr) {
        return false;
    }
    const ObjectType* type = c.code != nullptr ? c.code->objectType(neighbor->guid) : nullptr;
    return c.world->unlinkedNeighbor(id) || (type != nullptr && type->definition.field(objd::field::kType) == kFamilyTreeOnlyType);
}

// getNeighborIds([species mask]): the neighborhood's neighbor ids as an array, in the order the
// game lists them. Family-tree-only neighbors are left out. A number argument is a mask of species (person data 0xBA, bit 1 << species).
// Anything else, or 0, takes every species.
// ObjectManager:getObjectDefinitionGUIDs(): a table from 1 of every object definition's GUID (an
// unsigned number) in the game's list of definitions (CodeSource::objectDefinitionGuids). The game's
// order is not the order its files hold them in, and isn't known yet.
int objectManagerGetObjectDefinitionGuids(lua_State* L) {
    ScriptCall& c = call(L);
    lua_newtable(L);
    if (c.code != nullptr) {
        lua_Number i = 0;
        for (const std::uint32_t guid : c.code->objectDefinitionGuids()) {
            lua_pushnumber(L, ++i);
            lua_pushnumber(L, static_cast<lua_Number>(guid));
            lua_settable(L, -3);
        }
    }
    return 1;
}

int objectManagerGetNeighborIds(lua_State* L) {
    ScriptCall& c = call(L);
    std::int32_t mask = 0;
    if (lua_gettop(L) >= 2 && lua_type(L, 2) == LUA_TNUMBER) {
        const double value = lua_tonumber(L, 2);
        mask = value > -2147483649.0 && value < 2147483648.0 ? static_cast<std::int32_t>(value)
                                                                : std::numeric_limits<std::int32_t>::min();
    }
    lua_newtable(L);
    int n = 0;
    if (const auto* ids = c.world ? c.world->neighbors() : nullptr) {
        for (const std::int16_t id : *ids) {
            if (isFamilyTreeOnly(c, id)) {
                continue;
            }
            const auto species = static_cast<std::uint32_t>(c.world->neighborPersonValue(id, kSpeciesPersonData)) & 31;
            if (mask != 0 && (static_cast<std::uint32_t>(mask) & (1u << species)) == 0) {
                continue;
            }
            lua_pushnumber(L, ++n);
            lua_pushnumber(L, id);
            lua_settable(L, -3);
        }
    }
    return 1;
}

// getNeighborsWithRelationship(neighborId): a table from 1 of the neighbors the neighbor holds a
// relationship towards, in the order getNeighborIds lists them, family-tree-only ones left out. An
// unknown neighbor gives an empty table.
int objectManagerGetNeighborsWithRelationship(lua_State* L) {
    ScriptCall& c = call(L);
    const std::int16_t from = argShort(L, 2);
    lua_newtable(L);
    const auto* ids = c.world ? c.world->neighbors() : nullptr;
    if (ids == nullptr || c.world->neighbor(from) == nullptr) {
        return 1;
    }
    int n = 0;
    for (const std::int16_t id : *ids) {
        if (isFamilyTreeOnly(c, id) || c.world->neighborRelationshipSize(from, id) == 0) {
            continue;
        }
        lua_pushnumber(L, ++n);
        lua_pushnumber(L, id);
        lua_settable(L, -3);
    }
    return 1;
}

namespace {

// Deletes an object and what its slots hold, those first. Slots nest only so deep, so a broken lot
// can't recurse without end. A Sim in a slot is taken out and kept. In the game a Sim using the object
// leaves it first, and one still in a slot is deleted too, unless the container is a Placeholder or a
// character's template.
void deleteWithContents(World& world, SimObject& object, int depth) {
    constexpr int kMostDepth = 16;
    if (depth < kMostDepth) {
        for (const std::int16_t id : std::vector<std::int16_t>(object.slots)) {
            SimObject* held = id > 0 ? world.find(id) : nullptr;
            if (held == nullptr || held == &object) {
                continue;
            }
            if (held->isPerson()) {
                takeOutOfSlot(world, *held);
            } else {
                deleteWithContents(world, *held, depth + 1);
            }
        }
    }
    // It leaves the lot at once.
    takeOutOfSlot(world, object);
    object.x = kOffLot;
    object.y = kOffLot;
    object.tile.reset();
    world.markFootprintChanged(object.id);
    world.remove(object);
}

} // namespace

// ObjectManager:removeObjectInstance(objectId): deletes the object at once, with what its slots hold
// and the rest of a multi-tile object. The object may be a Sim. Nothing happens for an id no object has or
// one already deleted. Always returns 1. The game also sends the object's removal messages and
// tells the Sims using it, which isn't ported yet.
int objectManagerRemoveObjectInstance(lua_State* L) {
    ScriptCall& c = call(L);
    const std::int16_t id = argShort(L, 2);
    if (SimObject* object = c.world ? c.world->find(id) : nullptr) {
        deleteWithContents(*c.world, *object, 0);
    }
    lua_pushnumber(L, 1);
    return 1;
}

// ObjectManager:createNewObject(guid): makes an object of the type out of the world, as the Create
// Object primitive does, and gives its id, 0 when it couldn't.
int objectManagerCreateNewObject(lua_State* L) {
    const ScriptCall& c = call(L);
    lua_pushnumber(L, c.createObject ? c.createObject(static_cast<std::uint32_t>(argInteger(L, 2))) : 0);
    return 1;
}

// ObjectManager:isWallBetweenObjects(a, b): whether a wall or fence crosses the line between the two
// objects' positions, on the first one's level.
int objectManagerIsWallBetweenObjects(lua_State* L) {
    const SimObject& a = objectOrError(L, argShort(L, 2));
    const SimObject& b = objectOrError(L, argShort(L, 3));
    const auto tiles = [](std::int32_t v) { return static_cast<float>(v) / 65536.0f; };
    lua_pushboolean(L, wallCrosses(call(L).world->snapWalls(), a.level - 1, tiles(a.x), tiles(a.y), tiles(b.x), tiles(b.y)));
    return 1;
}

// ObjectManager:getLoadBearingRoom(id): the region of the lot's walls and roofs the object stands in
// (see nWorld.GetLoadBearingRoomAtLocation). 0 is not enclosed, -1 off the grid.
int objectManagerGetLoadBearingRoom(lua_State* L) {
    const SimObject& o = objectOrError(L, argShort(L, 2));
    lua_pushnumber(L, call(L).world->weatherRegions().roomAtPosition(o.level - 1, static_cast<float>(o.x) / 65536.0f, static_cast<float>(o.y) / 65536.0f));
    return 1;
}

int newObjectManager(lua_State* L) { return pushInstance(L, "ObjectManager", 0); }

// LightingManager.new(): the lot's lighting manager.
int newLightingManager(lua_State* L) { return pushInstance(L, "LightingManager", 0); }

// LightingManager:setPlacementRoomLightPercent(room, percent). Lamps of a room below 100 stay off. The
// percents go by the regions of room layer 0, whose numbers differ from the rooms scripts know.
int lightingManagerSetPlacementRoomLightPercent(lua_State* L) {
    ScriptCall& c = call(L);
    const std::int16_t room = argShort(L, 2), percent = argShort(L, 3);
    if (c.world != nullptr) {
        if (const RoomInfo* info = c.world->rooms().room(room); info != nullptr && info->layerRegion[0] != RoomMap::kNoRoom) {
            c.world->setRoomLightPercent(static_cast<std::int16_t>(info->layerRegion[0]), percent);
        }
    }
    lua_pushboolean(L, true);
    return 1;
}

} // namespace ts2::sim::lua_detail
