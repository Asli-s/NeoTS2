#include "sim/lua_internals.hpp"

#include "content/ui_text.hpp"
#include "sim/lot_class.hpp"
#include "sim/vm_execution.hpp"

#include <algorithm>
#include <cctype>

namespace ts2::sim::lua_detail {

namespace {

// Object, Sim and neighbor values.

constexpr std::int16_t kErrorAttributeOutOfRange = 6;

constexpr std::int16_t kErrorMotiveOutOfRange = 0x1A;

constexpr std::int16_t kErrorSlotOutOfRange = 0x1B;

constexpr std::int16_t kErrorPersonDataOutOfRange = 0x21;

constexpr std::int16_t kErrorDefinitionFieldOutOfRange = 0x23;

constexpr std::int16_t kErrorArrayOutOfRange = 0x6C;

// An element of a fixed-size value array, or the error code when the index is outside it.
template <typename Array>
auto& element(lua_State* L, Array& values, int index, std::int16_t error) {
    if (index < 0 || static_cast<std::size_t>(index) >= values.size()) {
        gameError(L, error);
    }
    return values[static_cast<std::size_t>(index)];
}

// Get/SetNeighborPersonData(neighborId, index[, value]): a neighbor's saved person data.
std::vector<std::int16_t>& neighborPersonDataOrError(lua_State* L, std::int16_t id) {
    ScriptCall& c = call(L);
    std::vector<std::int16_t>* values = c.world ? c.world->neighborPersonData(id) : nullptr;
    if (values == nullptr) {
        gameError(L, kErrorMissingNeighbor);
    }
    return *values;
}

// GetNeighborData(neighborId, field): one of the neighbor's eleven "neighbor data" values (as the
// "neighbor in stack object" owner reads them). A field of 11 or more is error 0x14 (the game lets
// negative fields through to the lookup, which is not read: refused here too).
constexpr std::int16_t kErrorNeighborDataOutOfRange = 0x14;

// A constants table (BCON) by id, from the ranges the VM uses: below 0x1000 global, below 0x2000
// the owner's own, otherwise the owner's semi-global group. Missing is error 0x2E.
const std::vector<std::int16_t>& constantsTable(lua_State* L, std::uint32_t owner, std::uint16_t table) {
    ScriptCall& c = call(L);
    const std::vector<std::int16_t>* constants = nullptr;
    if (c.code != nullptr) {
        const std::uint32_t group = table < 0x1000 ? kGlobalGroup : table < 0x2000 ? owner : c.code->semiGlobalGroup(owner);
        constants = c.code->constants(group, table);
    }
    if (constants == nullptr) {
        gameError(L, kErrorInvalidConstant);
    }
    return *constants;
}

std::uint32_t typeGroup(lua_State* L, std::uint32_t guid) {
    ScriptCall& c = call(L);
    const ObjectType* type = c.code ? c.code->objectType(guid) : nullptr;
    if (type == nullptr) {
        gameError(L, kErrorBadGuid);
    }
    return type->group;
}

int pushConstant(lua_State* L, const std::vector<std::int16_t>& constants, int index) {
    if (index < 0 || static_cast<std::size_t>(index) >= constants.size()) {
        return gameError(L, kErrorInvalidConstant);
    }
    lua_pushnumber(L, constants[static_cast<std::size_t>(index)]);
    return 1;
}

SimObject& personOrError(lua_State* L, std::int16_t id) {
    ScriptCall& c = call(L);
    SimObject* o = c.world ? c.world->find(id) : nullptr;
    if (o == nullptr || !o->isPerson()) {
        gameError(L, kErrorNotAPerson);
    }
    return *o;
}

// CachedNeighbor:getPersonData(index) / setPersonData(index, value) work on the neighbor's own
// copy of its person data (not the lot Sim's). An index outside 0-230 reads 0 and writes nothing.
// getGUID() is the neighbor's GUID as a signed 32-bit number.
std::vector<std::int16_t>* cachedNeighborData(lua_State* L) {
    const auto* self = selfInstance(L);
    ScriptCall& c = call(L);
    return self != nullptr && c.world != nullptr ? c.world->neighborPersonData(static_cast<std::int16_t>(self->id)) : nullptr;
}

} // namespace

int getRunningObjectId(lua_State* L) {
    lua_pushnumber(L, call(L).runningObject);
    return 1;
}

int getRunningOnObjectId(lua_State* L) {
    lua_pushnumber(L, call(L).runningOnObject);
    return 1;
}

// GetObjectName(id): the object's name (for a Sim, the Sim's name).
int getObjectName(lua_State* L) {
    lua_pushstring(L, objectOrError(L, argShort(L, 1)).definition.name.c_str());
    return 1;
}

int getObjectGroupId(lua_State* L) {
    lua_pushnumber(L, static_cast<std::int32_t>(objectOrError(L, argShort(L, 1)).group));
    return 1;
}

// Get/SetObjectAttribute(id, index[, value]) and the semi-attribute versions.
int getObjectAttribute(lua_State* L) {
    SimObject& o = objectOrError(L, argShort(L, 1));
    lua_pushnumber(L, element(L, o.attributes, argShort(L, 2), kErrorAttributeOutOfRange));
    return 1;
}

int setObjectAttribute(lua_State* L) {
    SimObject& o = objectOrError(L, argShort(L, 1));
    element(L, o.attributes, argShort(L, 2), kErrorAttributeOutOfRange) = argShort(L, 3);
    return 0;
}

int getObjectSemiAttribute(lua_State* L) {
    SimObject& o = objectOrError(L, argShort(L, 1));
    lua_pushnumber(L, element(L, o.semiAttributes, argShort(L, 2), kErrorAttributeOutOfRange));
    return 1;
}

int setObjectSemiAttribute(lua_State* L) {
    SimObject& o = objectOrError(L, argShort(L, 1));
    element(L, o.semiAttributes, argShort(L, 2), kErrorAttributeOutOfRange) = argShort(L, 3);
    return 0;
}

// GetObjectIdInSlot(id, slot): the object in a container slot, 0 when it is empty.
int getObjectIdInSlot(lua_State* L) {
    SimObject& o = objectOrError(L, argShort(L, 1));
    lua_pushnumber(L, element(L, o.slots, argShort(L, 2), kErrorSlotOutOfRange));
    return 1;
}

namespace {

// Pushes field `field` of the definition of object type `guid`. An unknown GUID is error 0x7A and a
// field the definition doesn't have is error 0x23.
int pushDefinitionField(lua_State* L, std::uint32_t guid, int field) {
    ScriptCall& c = call(L);
    const ObjectType* type = c.code ? c.code->objectType(guid) : nullptr;
    if (type == nullptr) {
        return gameError(L, kErrorBadGuid);
    }
    const auto value = field >= 0 ? type->definition.scriptField(static_cast<std::size_t>(field)) : std::nullopt;
    if (!value) {
        return gameError(L, kErrorDefinitionFieldOutOfRange);
    }
    lua_pushnumber(L, *value);
    return 1;
}

} // namespace

// GetObjectDefinitionField(guid, field): a field of an object type's definition, numbered as
// ObjectDefinition::scriptField numbers them.
int getObjectDefinitionField(lua_State* L) {
    return pushDefinitionField(L, argUnsigned(L, 1), argInt(L, 2));
}

// GetMasterSelector(guid): the GUID of the type itself, or of the master type for a part of a
// multi-tile object.
int getMasterSelector(lua_State* L) {
    CodeSource* code = call(L).code;
    const ObjectType* type = code != nullptr ? code->objectType(argUnsigned(L, 1)) : nullptr;
    if (type != nullptr && type->definition.field(objd::field::kMultiTileMasterId) != 0) {
        type = code->multiTileMaster(*type);
    }
    if (type == nullptr) {
        return gameError(L, kErrorBadGuid);
    }
    lua_pushnumber(L, static_cast<std::int32_t>(type->definition.guid()));
    return 1;
}

namespace {

// Stops the script with the arguments from `first` on as its message, as Lua's own print shows them.
[[noreturn]] void stopWithArguments(lua_State* L, int first) {
    std::string message;
    const int last = lua_gettop(L);
    for (int i = first; i <= last; ++i) {
        lua_getglobal(L, "tostring");
        lua_pushvalue(L, i);
        lua_call(L, 1, 1);
        const char* text = lua_tostring(L, -1);
        message += i > first ? "\t" : "";
        message += text != nullptr ? text : "<unknown>";
        lua_pop(L, 1);
    }
    gameError(L, kErrorScriptCheck, message.c_str());
}

} // namespace

// ObjectError(values...): stops the script with an object error that says these values.
int objectError(lua_State* L) {
    stopWithArguments(L, 1);
}

// ObjectAssert(condition, values...): the same, unless the condition is true.
int objectAssert(lua_State* L) {
    if (lua_toboolean(L, 1) == 0) {
        stopWithArguments(L, 2);
    }
    return 0;
}

// SetObjectDefinitionField(guid, field, value): sets a field of an object type's definition, numbered
// as GetObjectDefinitionField numbers them, for every object of that type. An unknown GUID is error
// 0x7A. A field number the definition doesn't have changes nothing and is no error. It gives nothing
// back. PatchDownloads sets the size and sale flags of holiday and gift objects this way.
int setObjectDefinitionField(lua_State* L) {
    ScriptCall& c = call(L);
    const std::uint32_t guid = argUnsigned(L, 1);
    const int field = argInt(L, 2);
    const std::uint32_t value = argUnsigned(L, 3);
    if (c.code == nullptr || !c.code->setDefinitionField(guid, field >= 0 ? static_cast<std::size_t>(field) : SIZE_MAX, value)) {
        return gameError(L, kErrorBadGuid);
    }
    if (c.world != nullptr && field >= 0) {
        c.world->nextAfter(0, [&](SimObject& o) {
            if (o.definition.guid() == guid) {
                o.definition.setScriptField(static_cast<std::size_t>(field), value);
            }
            return false;
        });
        c.world->noteDefinitionFieldChange({guid, static_cast<std::size_t>(field), value});
        c.world->definitionWritten();
    }
    return 0;
}

namespace {

// Line `index` (from 1) of string table (STR#) `instance` in `group`, or an empty string when the
// table or the line is missing. Both numbers count only their low 16 bits, as the game keys them.
int pushStringLine(lua_State* L, std::uint32_t group, std::uint32_t instance, std::uint32_t index) {
    ScriptCall& c = call(L);
    const auto line = static_cast<std::uint16_t>(index);
    std::optional<std::string> text;
    if (c.code != nullptr && line >= 1) {
        text = c.code->string(group, static_cast<std::uint16_t>(instance), line - 1u);
    }
    lua_pushstring(L, text ? text->c_str() : "");
    return 1;
}

} // namespace

// GetString(instance, index, group): line `index` of string table `instance` in `group`.
int getString(lua_State* L) {
    return pushStringLine(L, argUnsigned(L, 3), argUnsigned(L, 1), argUnsigned(L, 2));
}

// GetStringBySelector(instance, index, guid): the same line in the group of the object type with
// that GUID. The game doesn't check the GUID and would crash on one no type has, so that stops the
// script here.
int getStringBySelector(lua_State* L) {
    ScriptCall& c = call(L);
    const std::uint32_t guid = argUnsigned(L, 3);
    const ObjectType* type = c.code != nullptr ? c.code->objectType(guid) : nullptr;
    if (type == nullptr) {
        return luaL_error(L, "GetStringBySelector: no object type has GUID 0x%08X", static_cast<unsigned>(guid));
    }
    return pushStringLine(L, type->group, argUnsigned(L, 1), argUnsigned(L, 2));
}

// ObjectDefinition.new(guid): the definition of an object type. A GUID no object type has is
// error 0x7A.
int newObjectDefinition(lua_State* L) {
    ScriptCall& c = call(L);
    const std::uint32_t guid = argUnsigned(L, 1);
    if (c.code == nullptr || c.code->objectType(guid) == nullptr) {
        return gameError(L, kErrorBadGuid);
    }
    return pushInstance(L, "ObjectDefinition", static_cast<std::int32_t>(guid));
}

// ObjectDefinition:getField(field) and get32BitField(field), which are the same: what
// GetObjectDefinitionField gives for the definition's GUID.
int objectDefinitionField(lua_State* L) {
    const auto* self = selfInstance(L);
    if (self == nullptr) {
        return gameError(L, kErrorBadGuid);
    }
    return pushDefinitionField(L, static_cast<std::uint32_t>(self->id), argInt(L, 2));
}

// Get/SetPersonMotive(id, motive[, value]): a Sim's motive 0-15, read as a whole number.
int getPersonMotive(lua_State* L) {
    SimObject& o = personOrError(L, argShort(L, 1));
    lua_pushnumber(L, static_cast<int>(element(L, o.motives, argInt(L, 2), kErrorMotiveOutOfRange)));
    return 1;
}

int setPersonMotive(lua_State* L) {
    SimObject& o = personOrError(L, argShort(L, 1));
    element(L, o.motives, argInt(L, 2), kErrorMotiveOutOfRange) =
        static_cast<float>(argInt(L, 3));
    return 0;
}

// MultiplyAdValues(multiplier[, motive]) scales the advertisements of the line the last check tree
// tested, for the running Sim (see multiplyAdvertisements). The motive defaults to -1, every motive.
// It returns 0. Other than one or two arguments is error 0x9F, a running object that is not a Sim
// 0x1C, and no line 0xA0. The VM always has a line, an empty one before any is tested.
int multiplyAdValues(lua_State* L) {
    constexpr std::int16_t kErrorArgumentCount = 0x9F, kErrorNoTestedLine = 0xA0;
    const int arguments = lua_gettop(L);
    if (arguments < 1 || arguments > 2) {
        return gameError(L, kErrorArgumentCount);
    }
    // Kept in single precision. A number beyond its range becomes infinite.
    const double given = lua_tonumber(L, 1);
    constexpr double kLargest = std::numeric_limits<float>::max();
    const float multiplier = given > kLargest    ? std::numeric_limits<float>::infinity()
                             : given < -kLargest ? -std::numeric_limits<float>::infinity()
                                                 : static_cast<float>(given);
    const std::int32_t motive = arguments > 1 ? argInt(L, 2) : -1;
    SimObject& sim = personOrError(L, call(L).runningObject);
    ttab::Interaction* line = call(L).testedLine;
    if (line == nullptr) {
        return gameError(L, kErrorNoTestedLine);
    }
    multiplyAdvertisements(*line, sim, multiplier, motive);
    lua_pushnumber(L, 0);
    return 1;
}

// RunTree(name[, stackObject, args...]) runs the tree of that name at once as the running object and
// returns whether it ended true. The name is looked up in the object's own trees, then its
// semi-global ones, then the global ones, and a name none has is false. Without a stack object the
// tree gets the calling tree's. Up to eight arguments follow, the rest are 0.
int runTree(lua_State* L) {
    constexpr std::size_t kMaxArguments = 8;
    ScriptCall& c = call(L);
    const int arguments = lua_gettop(L);
    const char* name = lua_tostring(L, 1);
    std::array<std::int16_t, kMaxArguments> values{};
    std::int16_t stackObject = c.stackObject;
    if (arguments >= 2) {
        stackObject = argShort(L, 2);
        for (int i = 0; i < arguments - 2 && i < static_cast<int>(kMaxArguments); ++i) {
            values[static_cast<std::size_t>(i)] = argShort(L, i + 3);
        }
    }
    const int result = c.runTree && name != nullptr ? c.runTree(name, stackObject, values, 0) : 0;
    if (result < 0) {
        return stopUnsupported(L, "RunTree");
    }
    lua_pushboolean(L, result);
    return 1;
}

// OverrideTreeTable(objectId, instance, kind[, force]) gives the object another interaction table
// (see overrideTreeTable) and returns whether the table in use changed. While a Sim uses the object
// (object data 0x3E above 0) nothing changes and it is false, unless `force` is true. Forcing it is
// a script check error when the Sim running the script is one of the object's users.
int overrideTreeTableScript(lua_State* L) {
    constexpr std::size_t kUseCountField = 0x3E;
    ScriptCall& c = call(L);
    const std::int32_t id = argInt(L, 1);
    const auto instance = static_cast<std::uint8_t>(argInt(L, 2));
    const auto kind = static_cast<std::uint8_t>(argInt(L, 3));
    const bool force = lua_toboolean(L, 4) != 0;
    SimObject* object = c.world != nullptr && id >= std::numeric_limits<std::int16_t>::min() && id <= std::numeric_limits<std::int16_t>::max()
                            ? c.world->find(static_cast<std::int16_t>(id))
                            : nullptr;
    if (object == nullptr || c.code == nullptr) {
        return scriptCheckError(L, "Could not find object: %d", id);
    }
    const bool inUse = object->data[kUseCountField] > 0;
    if (inUse && force) {
        const SimObject* running = c.world->find(c.runningObject);
        if (running != nullptr && running->isPerson() &&
            std::ranges::any_of(running->thread.frames, [&](const Frame& f) { return f.inUseList && f.runningOnId == object->id; })) {
            return scriptCheckError(L, "Cannot override tree table for object %d because person running tree has reference to it!", id);
        }
    }
    const bool changed = (!inUse || force) && overrideTreeTable(*c.code, *object, instance, kind);
    if (changed && c.treeTableChanged) {
        c.treeTableChanged(object->id);
    }
    lua_pushboolean(L, changed);
    return 1;
}

namespace {

// Pushes catalog string `line` of the object type whose GUID is argument 1, as the game's catalog
// name object holds it: a missing line keeps the text of the line before it, as the game's reading
// does. Nil when the type has no catalog strings. A GUID no type has is error 0x7A.
int pushCatalogLine(lua_State* L, std::size_t line) {
    ScriptCall& c = call(L);
    const ObjectType* type = c.code != nullptr ? c.code->objectType(argUnsigned(L, 1)) : nullptr;
    if (type == nullptr) {
        return gameError(L, kErrorBadGuid);
    }
    const auto set = static_cast<std::uint16_t>(type->definition.field(objd::field::kCatalogStringsId));
    std::optional<std::string> text = c.code->catalogString(type->group, set, 0);
    if (!text) {
        lua_pushnil(L);
        return 1;
    }
    for (std::size_t i = 1; i <= line; ++i) {
        if (auto next = c.code->catalogString(type->group, set, i)) {
            text = std::move(next);
        }
    }
    lua_pushstring(L, text->c_str());
    return 1;
}

} // namespace

// GetCatalogName(guid): the catalog name of an object type, line 0 of its catalog strings (CTSS).
int getCatalogName(lua_State* L) { return pushCatalogLine(L, 0); }

// GetCatalogDescription(guid): the catalog description, line 1 of the type's catalog strings, or its
// name when it has no line 1.
int getCatalogDescription(lua_State* L) { return pushCatalogLine(L, 1); }

// RunTreeWithGuid(guid, name[, stackObject, args...]) is RunTree with the tree looked up in the code
// of the object type with that GUID (its own trees, then its semi-global and global ones), still run
// as the running object. A GUID no type has is error 0x7A.
int runTreeWithGuid(lua_State* L) {
    constexpr std::size_t kMaxArguments = 8;
    ScriptCall& c = call(L);
    const std::uint32_t guid = argUnsigned(L, 1);
    if (c.code == nullptr || c.code->objectType(guid) == nullptr) {
        return gameError(L, kErrorBadGuid);
    }
    const int arguments = lua_gettop(L);
    const char* name = lua_tostring(L, 2);
    std::array<std::int16_t, kMaxArguments> values{};
    std::int16_t stackObject = c.stackObject;
    if (arguments >= 3) {
        stackObject = argShort(L, 3);
        for (int i = 0; i < arguments - 3 && i < static_cast<int>(kMaxArguments); ++i) {
            values[static_cast<std::size_t>(i)] = argShort(L, i + 4);
        }
    }
    const int result = c.runTree && name != nullptr && guid != 0 ? c.runTree(name, stackObject, values, guid) : 0;
    if (result < 0) {
        return stopUnsupported(L, "RunTreeWithGuid");
    }
    lua_pushboolean(L, result);
    return 1;
}

int getNeighborPersonData(lua_State* L) {
    auto& values = neighborPersonDataOrError(L, argShort(L, 1));
    lua_pushnumber(L, element(L, values, argShort(L, 2), kErrorPersonDataOutOfRange));
    return 1;
}

int setNeighborPersonData(lua_State* L) {
    auto& values = neighborPersonDataOrError(L, argShort(L, 1));
    element(L, values, argShort(L, 2), kErrorPersonDataOutOfRange) = argShort(L, 3);
    return 0;
}

int getNeighborData(lua_State* L) {
    ScriptCall& c = call(L);
    const std::int16_t field = argShort(L, 2);
    if (field >= World::kNeighborDataCount) {
        return gameError(L, kErrorNeighborDataOutOfRange);
    }
    if (field < 0) {  // the game errors only past the last field, but below the first there is no value
        lua_pushnumber(L, 0);
        return 1;
    }
    if (c.world == nullptr || c.world->neighbors() == nullptr) {
        return stopUnsupported(L, "GetNeighborData without a neighborhood");
    }
    const auto value = c.world->neighborData(argShort(L, 1), static_cast<std::uint16_t>(field));
    if (!value) {
        const std::string what = "GetNeighborData field " + std::to_string(field);
        return stopUnsupported(L, what.c_str());
    }
    lua_pushnumber(L, *value);
    return 1;
}

// SetSimulatorGlobal(index, value): one of the 60 simulator globals, otherwise error 0x3F.
int setSimulatorGlobal(lua_State* L) {
    ScriptCall& c = call(L);
    const int i = argInt(L, 1);
    if (i < 0 || i > 0x3B) {
        return gameError(L, kErrorGlobalOutOfRange);
    }
    if (c.globals != nullptr && static_cast<std::size_t>(i) < c.globalCount) {
        c.globals[i] = argShort(L, 2);
    }
    return 0;
}

// KissingPointsUnlock() gives the household a random one of the pet rewards with gift codes still locked, and
// returns its id or -1. KissingPointsNumLeft() counts those still locked.
int kissingPointsUnlock(lua_State* L) {
    lua_pushnumber(L, call(L).world->unlockGiftReward());
    return 1;
}

int kissingPointsNumLeft(lua_State* L) {
    lua_pushnumber(L, call(L).world->lockedGiftRewards());
    return 1;
}

// Object arrays: GetNumObjectArrays(id), GetObjectArrayCopy(id, array) as a Lua array, and
// SetObjectArray(id, array, values), which replaces the array with the table's values in the
// order Lua's next() gives them.
int getNumObjectArrays(lua_State* L) {
    lua_pushnumber(L, static_cast<lua_Number>(objectOrError(L, argShort(L, 1)).arrays.size()));
    return 1;
}

int getObjectArrayCopy(lua_State* L) {
    SimObject& o = objectOrError(L, argShort(L, 1));
    const auto& values = element(L, o.arrays, argInt(L, 2), kErrorArrayOutOfRange);
    lua_newtable(L);
    for (std::size_t i = 0; i < values.size(); ++i) {
        lua_pushnumber(L, static_cast<lua_Number>(i + 1));
        lua_pushnumber(L, values[i]);
        lua_settable(L, -3);
    }
    return 1;
}

int setObjectArray(lua_State* L) {
    SimObject& o = objectOrError(L, argShort(L, 1));
    auto& values = element(L, o.arrays, argInt(L, 2), kErrorArrayOutOfRange);
    values.clear();
    if (lua_type(L, 3) == LUA_TTABLE) {
        lua_pushnil(L);
        while (lua_next(L, 3) != 0) {
            if (values.size() >= kMaxScriptList) {
                return scriptCheckError(L, "Too many array values.");
            }
            values.push_back(static_cast<std::int16_t>(argInt(L, -1)));
            lua_pop(L, 1);
        }
    }
    return 0;
}

// Classes whose constructors take no arguments.
int newNeighborhood(lua_State* L) { return pushInstance(L, "Neighborhood", 0); }

// CachedNeighbor.new(neighborId): an unknown neighbor is error 0x37.
int newCachedNeighbor(lua_State* L) {
    ScriptCall& c = call(L);
    const std::int16_t id = argShort(L, 1);
    if (c.world == nullptr || c.world->neighbor(id) == nullptr) {
        return gameError(L, kErrorMissingNeighbor);
    }
    return pushInstance(L, "CachedNeighbor", id);
}

// CachedFamily.new(familyId): a family of the neighborhood (its FAMI instance). Anything else is
// error 0x9A.
int newCachedFamily(lua_State* L) {
    ScriptCall& c = call(L);
    const std::int32_t id = argInt(L, 1);
    if (c.world == nullptr || id < 0 || !c.world->hasFamily(static_cast<std::uint32_t>(id))) {
        return gameError(L, kErrorMissingFamily);
    }
    return pushInstance(L, "CachedFamily", id);
}

namespace {

std::optional<World::FamilyLotIds> selfFamilyLots(lua_State* L) {
    const auto* self = selfInstance(L);
    const ScriptCall& c = call(L);
    if (self == nullptr || c.world == nullptr || self->id < 0) {
        return std::nullopt;
    }
    return c.world->familyLotIds(static_cast<std::uint32_t>(self->id));
}

} // namespace

// CachedFamily:getId(), getLotId(), getCurrentLotId() and getVacationLotId(): the family's id and the
// three lot ids its FAMI saves (home lot, current lot, vacation lot), 0 for none.
int cachedFamilyId(lua_State* L) {
    const auto* self = selfInstance(L);
    lua_pushnumber(L, self != nullptr ? self->id : 0);
    return 1;
}

int cachedFamilyLotId(lua_State* L) {
    const auto lots = selfFamilyLots(L);
    lua_pushnumber(L, lots ? lots->home : 0);
    return 1;
}

int cachedFamilyCurrentLotId(lua_State* L) {
    const auto lots = selfFamilyLots(L);
    lua_pushnumber(L, lots ? lots->current : 0);
    return 1;
}

// CachedFamily:setVacationLotId(lotId): see World::setFamilyVacationLot.
int cachedFamilySetVacationLotId(lua_State* L) {
    const auto* self = selfInstance(L);
    if (World* world = call(L).world; world != nullptr && self != nullptr && self->id >= 0) {
        world->setFamilyVacationLot(static_cast<std::uint32_t>(self->id), argInt(L, 2));
    }
    return 0;
}

// CachedFamily:addMemberClothing(neighbor): the outfits the Sim's character file holds become the
// family's, to wear from a dresser. False only for a missing neighbor.
int cachedFamilyAddMemberClothing(lua_State* L) {
    const auto* self = selfInstance(L);
    World* world = call(L).world;
    const std::int16_t neighbor = argShort(L, 2);
    const bool found = world != nullptr && world->neighbor(neighbor) != nullptr;
    if (found && self != nullptr && self->id > 0 && world->neighborOutfits()) {
        for (const scenegraph::Link& outfit : world->neighborOutfits()(neighbor)) {
            world->addToFamilyWardrobe(static_cast<std::uint32_t>(self->id), outfit);
        }
    }
    lua_pushboolean(L, found);
    return 1;
}

int cachedFamilyVacationLotId(lua_State* L) {
    const auto lots = selfFamilyLots(L);
    lua_pushnumber(L, lots ? lots->vacation : 0);
    return 1;
}

namespace {

std::span<const std::uint32_t> selfFamilyMembers(lua_State* L) {
    const auto* self = selfInstance(L);
    const ScriptCall& c = call(L);
    if (self == nullptr || c.world == nullptr || self->id < 0) {
        return {};
    }
    return c.world->familyMemberGuids(static_cast<std::uint32_t>(self->id));
}

} // namespace

// CachedFamily:getMembers(): an array of the neighbor ids of the family's Sims, in the family's
// order. A member with no neighbor, or a family-tree-only one, is left out.
int cachedFamilyMembers(lua_State* L) {
    const ScriptCall& c = call(L);
    lua_newtable(L);
    int n = 0;
    for (const std::uint32_t guid : selfFamilyMembers(L)) {
        const std::int16_t id = guid != 0 ? c.world->neighborIdWithGuid(guid) : 0;
        const SavedNeighbor* neighbor = id != 0 ? c.world->neighbor(id) : nullptr;
        if (neighbor == nullptr || isFamilyTreeOnly(c, id)) {
            continue;
        }
        lua_pushnumber(L, ++n);
        lua_pushnumber(L, id);
        lua_settable(L, -3);
    }
    return 1;
}

// CachedFamily:getNumMembers(): how many Sims the family lists, all of them counted.
int cachedFamilyMemberCount(lua_State* L) {
    lua_pushnumber(L, static_cast<lua_Number>(selfFamilyMembers(L).size()));
    return 1;
}

// CachedFamily:getLastSavedFunds(): the family's funds when its lot was last saved (see
// World::familyLastSavedFunds), 0 for an unknown family.
int cachedFamilyLastSavedFunds(lua_State* L) {
    const auto* self = selfInstance(L);
    const ScriptCall& c = call(L);
    const auto funds = self != nullptr && c.world != nullptr ? c.world->familyLastSavedFunds(static_cast<std::uint32_t>(self->id)) : std::nullopt;
    lua_pushnumber(L, funds.value_or(0));
    return 1;
}

// CachedFamily:getName(): the family's name.
int cachedFamilyName(lua_State* L) {
    const auto* self = selfInstance(L);
    const World* world = call(L).world;
    const std::string* name = nullptr;
    if (self != nullptr && world != nullptr && world->savedNeighborhood()) {
        const auto& names = world->savedNeighborhood()->familyNames;
        const auto it = names.find(static_cast<std::uint32_t>(self->id));
        name = it != names.end() ? &it->second : nullptr;
    }
    lua_pushstring(L, name != nullptr ? name->c_str() : "");
    return 1;
}

// CachedFamily:getFunds(): the family's funds. The household playing the lot keeps its own in the
// Budget globals.
int cachedFamilyFunds(lua_State* L) {
    const auto* self = selfInstance(L);
    const ScriptCall& c = call(L);
    std::int32_t funds = 0;
    if (self != nullptr && c.world != nullptr) {
        const auto family = static_cast<std::uint32_t>(self->id);
        const bool household = c.globals != nullptr && c.globalCount > global::kBudgetHigh && c.world->lotHousehold() == family;
        funds = household ? sim::funds({c.globals, c.globalCount}) : c.world->familyFunds(family).value_or(0);
    }
    lua_pushnumber(L, funds);
    return 1;
}

// CachedFamily:isNeighborInFamily(neighborId): whether the neighbor is one of the family's members.
int cachedFamilyHasNeighbor(lua_State* L) {
    const ScriptCall& c = call(L);
    const SavedNeighbor* neighbor = c.world != nullptr ? c.world->neighbor(argShort(L, 2)) : nullptr;
    const auto members = selfFamilyMembers(L);
    lua_pushboolean(L, neighbor != nullptr && std::ranges::find(members, neighbor->guid) != members.end());
    return 1;
}

// CachedFamily:IsAFamilyInThisLot(lotId): the id of the family staying on the lot now, -1 for none,
// whichever family it is asked of.
int cachedFamilyInLot(lua_State* L) {
    const World* world = call(L).world;
    const auto family = world != nullptr ? world->familyStayingAt(argInt(L, 2)) : std::nullopt;
    lua_pushnumber(L, family ? static_cast<lua_Number>(static_cast<std::int32_t>(*family)) : -1);
    return 1;
}

// CachedPerson.new(objectId): a Sim on the lot. Anything else is error 0x1C.
int newCachedPerson(lua_State* L) {
    const std::int16_t id = argShort(L, 1);
    if (personOnLot(call(L), id) == nullptr) {
        return gameError(L, kErrorNotAPerson);
    }
    return pushInstance(L, "CachedPerson", id);
}

// Neighborhood:isRoommate(objectId): a Sim on the lot whose person data 0x20 ("Person Type") is 0
// and whose person data 0x54 has bit 0x800 set.
int neighborhoodIsRoommate(lua_State* L) {
    const SimObject* sim = personOnLot(call(L), argShort(L, 2));
    lua_pushboolean(L, sim != nullptr && sim->personData[0x20] == 0 && (sim->personData[0x54] & 0x800) != 0);
    return 1;
}

// Neighborhood:isApartmentResident(objectId): on an apartment building or one of its apartments
// (lot types 8 and 9), whether the object is a Sim whose person data 0x20 ("Person Type") is 8.
// False on other lots.
int neighborhoodIsApartmentResident(lua_State* L) {
    ScriptCall& c = call(L);
    const std::int16_t id = argShort(L, 2);
    const std::uint8_t type = c.world ? c.world->lotType() : 0;
    if (type != kApartmentBuildingLot && type != kApartmentLot) {
        lua_pushboolean(L, false);
        return 1;
    }
    constexpr std::int16_t kApartmentResidentType = 8;
    const SimObject* sim = personOnLot(c, id);
    lua_pushboolean(L, sim != nullptr && sim->personData[0x20] == kApartmentResidentType);
    return 1;
}

int missingLot(lua_State* L, std::int32_t id);

namespace {

// Whether an object is an apartment door: a door (object data 0x3B, its category, is 0x1A) whose
// OBJD field 0x4B is 0xCC.
bool isApartmentDoor(const SimObject& o) {
    constexpr std::size_t kCategoryField = 0x3B, kApartmentDoorField = 0x4B;
    constexpr std::int16_t kDoorCategory = 0x1A;
    constexpr std::uint16_t kApartmentDoorValue = 0xCC;
    return o.data[kCategoryField] == kDoorCategory && o.definition.field(kApartmentDoorField) == kApartmentDoorValue;
}

} // namespace

// Neighborhood:isApartmentDoor(objectId): on an apartment building or one of its apartments (lot
// types 8 and 9), whether the object is an apartment door. Objects queued for delete still count.
// False on other lots.
int neighborhoodIsApartmentDoor(lua_State* L) {
    ScriptCall& c = call(L);
    const std::int16_t id = argShort(L, 2);
    const std::uint8_t type = c.world ? c.world->lotType() : 0;
    bool door = false;
    if (type == kApartmentBuildingLot || type == kApartmentLot) {
        const SimObject* o = c.world->findIncludingRemoved(id);
        door = o != nullptr && isApartmentDoor(*o);
    }
    lua_pushboolean(L, door);
    return 1;
}

namespace {

// Neighborhood:getApartmentLinkedLots, getApartmentLinkedFamilies, getApartmentLinkedControlRooms
// and getRoommateId(lotId): a table of one value of each apartment lived in that the lot lists (see
// World::lotApartments), keyed 0, 1, 2 and on in the building's order. Empty for a lot that isn't
// an apartment building or apartment. A lot the neighborhood doesn't place is error 0x9B.
int apartmentValues(lua_State* L, std::size_t value) {
    const ScriptCall& c = call(L);
    const std::int16_t id = argShort(L, 2);
    if (c.world == nullptr || !c.world->placedLotType(id)) {
        return missingLot(L, id);
    }
    lua_newtable(L);
    int key = 0;
    for (const auto& apartment : c.world->lotApartments(id)) {
        lua_pushnumber(L, key++);
        lua_pushnumber(L, static_cast<std::int32_t>(apartment[value]));
        lua_settable(L, -3);
    }
    return 1;
}

} // namespace

// Neighborhood:getAptBaseLot(lotId): the building the lot's description names, as an apartment's own
// lot names its building, else 0. A lot the neighborhood doesn't place is error 0x9B.
int neighborhoodGetAptBaseLot(lua_State* L) {
    const ScriptCall& c = call(L);
    const std::int16_t id = argShort(L, 2);
    if (c.world == nullptr || !c.world->placedLotType(id)) {
        return missingLot(L, id);
    }
    lua_pushnumber(L, c.world->placedLotBuilding(id));
    return 1;
}

namespace {

// The lot a Neighborhood function's first argument names, which the neighborhood must place.
std::int32_t lotArg(lua_State* L) {
    const ScriptCall& c = call(L);
    const std::int32_t id = argInt(L, 2);
    if (c.world == nullptr || !c.world->placedLotType(id)) {
        missingLot(L, id);
    }
    return id;
}

// setAptControlRoom and setRoommateId(lotId, family, value): whether the family lives in the
// building (see World::setTenantValue).
int setTenant(lua_State* L, World::TenantValue which) {
    const std::int32_t lot = lotArg(L);
    const auto number = [&](int i) { return static_cast<std::uint32_t>(static_cast<std::int32_t>(argShort(L, i))); };
    lua_pushboolean(L, call(L).world->setTenantValue(lot, number(3), number(4), which));
    return 1;
}

} // namespace

int neighborhoodSetAptControlRoom(lua_State* L) { return setTenant(L, World::TenantValue::ControlRoom); }
int neighborhoodSetRoommateId(lua_State* L) { return setTenant(L, World::TenantValue::Roommate); }

// Neighborhood:setLotOwner(lotId, neighbor), setAptMaxRent(lotId, rent), setAptMinRent(lotId, rent)
// and setMaxApartments(lotId, count).
int neighborhoodSetLotOwner(lua_State* L) {
    const std::int32_t lot = lotArg(L);
    call(L).world->setLotOwner(lot, argInt(L, 3));
    return 0;
}

int neighborhoodSetAptMaxRent(lua_State* L) {
    const std::int32_t lot = lotArg(L);
    call(L).world->setLotHighestRent(lot, argUnsigned(L, 3));
    return 0;
}

int neighborhoodSetAptMinRent(lua_State* L) {
    const std::int32_t lot = lotArg(L);
    call(L).world->setLotLowestRent(lot, argUnsigned(L, 3));
    return 0;
}

int neighborhoodSetMaxApartments(lua_State* L) {
    const std::int32_t lot = lotArg(L);
    call(L).world->setLotApartmentCount(lot, static_cast<std::uint8_t>(argInt(L, 3)));
    return 0;
}

// Neighborhood:getLotValue(lotId): what the lot is worth, with the business on it.
int neighborhoodGetLotValue(lua_State* L) {
    const std::int32_t lot = lotArg(L);
    const ScriptCall& c = call(L);
    const auto value = c.lotWorth ? c.lotWorth(lot) : std::nullopt;
    if (!value) {
        return scriptCheckError(L, "Unable to get lot value for lot %d!", static_cast<int>(lot));
    }
    lua_pushnumber(L, *value);
    return 1;
}

int neighborhoodGetApartmentLinkedLots(lua_State* L) { return apartmentValues(L, 0); }
int neighborhoodGetApartmentLinkedFamilies(lua_State* L) { return apartmentValues(L, 1); }
int neighborhoodGetApartmentLinkedControlRooms(lua_State* L) { return apartmentValues(L, 2); }
int neighborhoodGetRoommateId(lua_State* L) { return apartmentValues(L, 3); }

namespace {

// Whether an apartment door belongs to a neighbor. Door attribute 13 holds a family and attribute 15
// a neighbor: the door is the family's when attribute 13 is the neighbor's family below 32000, and
// otherwise the neighbor's own when attribute 15 is its id and either attribute 13 is its family or
// the neighbor is a roommate on the lot (person data 0x54 bit 0x800) and attribute 13 is below
// 32000. A Sim on the lot answers for the neighbor with its person data 0x3D (family) and 0x1F (id).
bool apartmentDoorOf(const ScriptCall& c, const SimObject& door, const SavedNeighbor& neighbor, std::int16_t neighborId) {
    const SimObject* sim = c.world->nextAfter(std::numeric_limits<std::int16_t>::min(),
                                              [&](const SimObject& o) { return o.isPerson() && o.definition.guid() == neighbor.guid; });
    constexpr std::size_t kFamilyData = 0x3D, kNeighborData = 0x1F;
    const std::int16_t family = sim != nullptr                                ? sim->personData[kFamilyData]
                                : neighbor.personData.size() > kFamilyData ? neighbor.personData[kFamilyData]
                                                                             : 0;
    const std::int16_t id = sim != nullptr ? sim->personData[kNeighborData] : neighborId;
    // What the game reads past a door's attributes is not known yet, so a door with fewer than 16
    // belongs to no one.
    constexpr std::size_t kFamilyAttribute = 13, kNeighborAttribute = 15;
    if (door.attributes.size() <= kNeighborAttribute) {
        return false;
    }
    constexpr std::int16_t kFirstGameFamily = 32000;
    const std::int16_t doorFamily = door.attributes[kFamilyAttribute], doorNeighbor = door.attributes[kNeighborAttribute];
    if (doorFamily == family) {
        return family < kFirstGameFamily || doorNeighbor == id;
    }
    const bool roommate = sim != nullptr && (sim->personData[0x54] & 0x800) != 0;
    return roommate && doorFamily < kFirstGameFamily && doorNeighbor == id;
}

} // namespace

// Neighborhood:isNeighborsApartment(neighborId, objectId): whether the object is an apartment door
// that belongs to the neighbor (see apartmentDoorOf). False when it isn't an apartment door or the
// neighborhood doesn't have the neighbor. An apartment door with 16 attributes or fewer is the game's
// error 6.
int neighborhoodIsNeighborsApartment(lua_State* L) {
    ScriptCall& c = call(L);
    const std::int16_t neighborId = argShort(L, 2), id = argShort(L, 3);
    const std::uint8_t type = c.world ? c.world->lotType() : 0;
    const SimObject* any = type == kApartmentBuildingLot || type == kApartmentLot ? c.world->findIncludingRemoved(id) : nullptr;
    const SavedNeighbor* neighbor = any != nullptr && isApartmentDoor(*any) ? c.world->neighbor(neighborId) : nullptr;
    if (neighbor == nullptr) {
        lua_pushboolean(L, false);
        return 1;
    }
    const SimObject* door = c.world->find(id);
    if (door == nullptr) {
        char message[48];
        std::snprintf(message, sizeof message, "Could not find object: %d", static_cast<int>(id));
        gameError(L, kErrorScriptCheck, message);
    }
    constexpr std::int16_t kErrorTooFewAttributes = 6;
    constexpr std::size_t kMostRefused = 16;
    if (door->attributes.size() <= kMostRefused) {
        gameError(L, kErrorTooFewAttributes);
    }
    lua_pushboolean(L, apartmentDoorOf(c, *door, *neighbor, neighborId));
    return 1;
}

// Neighborhood:getNIDsApartment(neighborId): the id of the first apartment door on the lot, in id
// order, that belongs to the neighbor, or 0. Also 0 for a neighbor the neighborhood doesn't have.
int neighborhoodGetNidsApartment(lua_State* L) {
    ScriptCall& c = call(L);
    const std::int16_t neighborId = argShort(L, 2);
    const SavedNeighbor* neighbor = c.world ? c.world->neighbor(neighborId) : nullptr;
    const std::uint8_t type = c.world ? c.world->lotType() : 0;
    const SimObject* door = nullptr;
    if (neighbor != nullptr && (type == kApartmentBuildingLot || type == kApartmentLot)) {
        door = c.world->nextAfter(std::numeric_limits<std::int16_t>::min(),
                                  [&](const SimObject& o) { return isApartmentDoor(o) && apartmentDoorOf(c, o, *neighbor, neighborId); });
    }
    lua_pushnumber(L, door != nullptr ? door->id : 0);
    return 1;
}

// Neighborhood:isValidLot(lotId): whether the neighborhood has that lot.
int neighborhoodIsValidLot(lua_State* L) {
    ScriptCall& c = call(L);
    const auto* lots = c.world ? c.world->lotIds() : nullptr;
    lua_pushboolean(L, lots != nullptr && lots->contains(argInt(L, 2)));
    return 1;
}

// The game's error for a lot the neighborhood doesn't place.
int missingLot(lua_State* L, std::int32_t id) {
    char message[64];
    std::snprintf(message, sizeof message, "Lot with id %d does not exist!", static_cast<int>(id));
    gameError(L, kErrorScriptCheck, message);
}

// Neighborhood:isHobbyFlagSet(lotId, hobby): whether the lot is one for the hobby, 1 to 10.
int neighborhoodIsHobbyFlagSet(lua_State* L) {
    const ScriptCall& c = call(L);
    const std::int32_t id = argInt(L, 2), hobby = argInt(L, 3);
    if (c.world == nullptr || !c.world->placedLotType(id)) {
        return missingLot(L, id);
    }
    if (hobby < 1 || hobby > 10) {
        scriptCheckError(L, "Invalid Hobby Id Passed");
    }
    const auto& hobbies = c.world->savedNeighborhood()->lotHobbies;
    const auto flags = hobbies.find(id);
    lua_pushboolean(L, flags != hobbies.end() && (flags->second >> (hobby - 1) & 1) != 0);
    return 1;
}

// Neighborhood:getLotOwner(lotId): the neighbor id its description names as owner (0 for none).
int neighborhoodGetLotOwner(lua_State* L) {
    const ScriptCall& c = call(L);
    const std::int32_t id = argInt(L, 2);
    if (c.world == nullptr || !c.world->placedLotType(id)) {
        return missingLot(L, id);
    }
    lua_pushnumber(L, c.world->placedLotOwner(id));
    return 1;
}

// Neighborhood:getLotType(lotId): the lot's type from its description.
int neighborhoodGetLotType(lua_State* L) {
    const ScriptCall& c = call(L);
    const std::int32_t id = argInt(L, 2);
    const auto type = c.world ? c.world->placedLotType(id) : std::nullopt;
    if (!type) {
        return missingLot(L, id);
    }
    lua_pushnumber(L, *type);
    return 1;
}

// Neighborhood:getLotIdsInAllNeighborhoods(): a table of the ids of every lot this neighborhood and
// its sub-neighborhoods place, keyed 1, 2, 3 and on. The game lists them in its lot list's order,
// which is not known yet. Here they come ascending.
int neighborhoodGetLotIdsInAllNeighborhoods(lua_State* L) {
    const ScriptCall& c = call(L);
    lua_newtable(L);
    if (c.world == nullptr) {
        return 1;
    }
    int key = 0;
    for (const std::int32_t id : c.world->placedLotIds()) {
        lua_pushnumber(L, ++key);
        lua_pushnumber(L, id);
        lua_settable(L, -3);
    }
    return 1;
}

// Neighborhood:getLotIds(): the ids of the lots in the neighborhood that places the lot being played,
// not those of its sub-neighborhoods, ascending, keyed 1, 2, 3 and on.
int neighborhoodGetLotIds(lua_State* L) {
    const ScriptCall& c = call(L);
    lua_newtable(L);
    if (c.world == nullptr) {
        return 1;
    }
    int key = 0;
    const auto open = c.world->openNeighborhood();
    for (const std::int32_t id : c.world->placedLotIds()) {
        if (c.world->placedLotNeighborhood(id) == open) {
            lua_pushnumber(L, id);
            lua_rawseti(L, -2, ++key);
        }
    }
    return 1;
}

// Neighborhood:updateLotClass(lotId): works out the lot's class again (see classFromScript).
int neighborhoodUpdateLotClass(lua_State* L) {
    const ScriptCall& c = call(L);
    const std::int32_t lot = argInt(L, 2);
    if (c.world == nullptr || !c.world->placedLotType(lot)) {
        return missingLot(L, lot);
    }
    const auto tuning = c.code != nullptr ? LotClassTuning::from(*c.code) : std::nullopt;
    if (!tuning || !classFromScript(*c.world, lot, *tuning, {c.globals, c.globals != nullptr ? c.globalCount : 0})) {
        return stopUnsupported(L, "Neighborhood:updateLotClass with changed tuning");
    }
    // The game leaves its argument as the answer.
    lua_pushnumber(L, lot);
    return 1;
}

// Neighborhood:getNeighborhoodIdFromLotId(lotId): the id of the neighborhood that places the lot.
int neighborhoodGetNeighborhoodIdFromLotId(lua_State* L) {
    const ScriptCall& c = call(L);
    const std::int32_t id = argInt(L, 2);
    const auto hood = c.world ? c.world->placedLotNeighborhood(id) : std::nullopt;
    if (!hood) {
        char message[80];
        std::snprintf(message, sizeof message, "Unable to find associated neighborhood for lot %d!", static_cast<int>(id));
        gameError(L, kErrorScriptCheck, message);
    }
    lua_pushnumber(L, *hood);
    return 1;
}

// NeighborhoodManager:getLotIdsByNeighborhood(id): a table of the ids of the lots that one
// neighborhood places, keyed 1, 2, 3 and on, ascending as above.
int neighborhoodManagerLotIds(lua_State* L) {
    const ScriptCall& c = call(L);
    const std::int32_t id = argInt(L, 2);
    if (c.world == nullptr || c.world->neighborhoodById(id) == nullptr) {
        scriptCheckError(L, "No neighborhood found for id: %d", static_cast<int>(id));
    }
    lua_newtable(L);
    int key = 0;
    for (const std::int32_t lot : c.world->placedLotIds()) {
        if (c.world->placedLotNeighborhood(lot) == id) {
            lua_pushnumber(L, lot);
            lua_rawseti(L, -2, ++key);
        }
    }
    return 1;
}

// Neighborhood:getLotName(lotId): the lot's name from its description.
int neighborhoodGetLotName(lua_State* L) {
    const ScriptCall& c = call(L);
    const std::int32_t id = argInt(L, 2);
    if (c.world == nullptr || !c.world->placedLotType(id)) {
        return missingLot(L, id);
    }
    const auto& names = c.world->savedNeighborhood()->lotNames;
    const auto name = names.find(id);
    lua_pushstring(L, name != names.end() ? name->second.c_str() : "");
    return 1;
}

// Neighborhood:getWitchLotType(): on a secret witch lot 1 for the evil witches' and 2 for the good ones',
// told by the lot's name in any case. 0 for one with another name and for every other lot.
int neighborhoodGetWitchLotType(lua_State* L) {
    constexpr std::uint8_t kWitchLot = 10;
    const ScriptCall& c = call(L);
    const auto number = c.world ? c.world->lotNumber() : std::nullopt;
    const auto type = number ? c.world->placedLotType(*number) : std::nullopt;
    if (!type) {
        return missingLot(L, number.value_or(0));
    }
    if (*type == kWitchLot) {
        const auto& names = c.world->savedNeighborhood()->lotNames;
        const auto name = names.find(*number);
        const auto witches = c.world->witchLotNames();
        const auto same = [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); };
        for (std::size_t i = 0; name != names.end() && i < witches.size(); ++i) {
            if (!witches[i].empty() && std::ranges::equal(name->second, witches[i], same)) {
                lua_pushnumber(L, static_cast<lua_Number>(i + 1));
                return 1;
            }
        }
    }
    lua_pushnumber(L, 0);
    return 1;
}

// GetNeighborRelationship(a, b, index, [create]): relationship variable `index` neighbor a holds
// towards neighbor b, as an unsigned 32-bit number, or false past the end. With `create` a missing
// variable is first added as 0 (and nothing is returned for a negative index). A missing neighbor
// is error 0x37.
int getNeighborRelationship(lua_State* L) {
    ScriptCall& c = call(L);
    const std::int16_t a = argShort(L, 1);
    const std::int16_t b = argShort(L, 2);
    const std::int16_t index = argShort(L, 3);
    const bool create = lua_gettop(L) > 3 && lua_toboolean(L, 4) != 0;
    const auto* ids = c.world ? c.world->neighbors() : nullptr;
    if (ids == nullptr) {
        return stopUnsupported(L, "GetNeighborRelationship without a neighborhood");
    }
    if (!ids->contains(a) || !ids->contains(b)) {
        return gameError(L, kErrorMissingNeighbor);
    }
    if (create && (index < 0 || c.world->neighborRelationshipSize(a, b) <= static_cast<std::size_t>(index))) {
        if (index < 0) {
            return 0;
        }
        auto& values = c.world->neighborRelationship(a, b);
        values.resize(static_cast<std::size_t>(index) + 1, 0);
    }
    const auto* values = c.world->neighborRelationshipValues(a, b);
    if (values == nullptr || index < 0 || static_cast<std::size_t>(index) >= values->size()) {
        lua_pushboolean(L, false);
        return 1;
    }
    pushUnsigned(L, static_cast<std::uint32_t>((*values)[static_cast<std::size_t>(index)]));
    return 1;
}

// SetNeighborRelationship(a, b, index, value): sets relationship variable `index` neighbor a holds
// towards neighbor b to `value`, read as a 16-bit number. A missing variable is first added as 0,
// with any before it. A negative index sets nothing. A missing neighbor is error 0x37. It returns
// nothing.
int setNeighborRelationship(lua_State* L) {
    ScriptCall& c = call(L);
    const std::int16_t a = argShort(L, 1);
    const std::int16_t b = argShort(L, 2);
    const std::int16_t index = argShort(L, 3);
    const std::int16_t value = argShort(L, 4);
    const auto* ids = c.world ? c.world->neighbors() : nullptr;
    if (ids == nullptr) {
        return stopUnsupported(L, "SetNeighborRelationship without a neighborhood");
    }
    if (!ids->contains(a) || !ids->contains(b)) {
        return gameError(L, kErrorMissingNeighbor);
    }
    if (index < 0) {
        return 0;
    }
    auto& values = c.world->neighborRelationship(a, b);
    if (values.size() <= static_cast<std::size_t>(index)) {
        values.resize(static_cast<std::size_t>(index) + 1, 0);
    }
    values[static_cast<std::size_t>(index)] = value;
    return 0;
}

// GetSimulatorGlobal(index): one of the 60 simulator globals, otherwise error 0x3F.
int getSimulatorGlobal(lua_State* L) {
    ScriptCall& c = call(L);
    const int i = argInt(L, 1);
    if (i < 0 || i > 0x3B) {
        return gameError(L, kErrorGlobalOutOfRange);
    }
    lua_pushnumber(L, c.globals && static_cast<std::size_t>(i) < c.globalCount ? c.globals[i] : 0);
    return 1;
}

// GetConstant(table, index) / GetNumConstants(table): the running tree's constants.
int getConstant(lua_State* L) {
    return pushConstant(L, constantsTable(L, call(L).codeOwner, static_cast<std::uint16_t>(argShort(L, 1))),
                        argInt(L, 2));
}

int getNumConstants(lua_State* L) {
    lua_pushnumber(L, static_cast<lua_Number>(
                          constantsTable(L, call(L).codeOwner, static_cast<std::uint16_t>(argShort(L, 1))).size()));
    return 1;
}

// The same for an object type by GUID. An unknown GUID is error 0x7A.
int getConstantWithGuid(lua_State* L) {
    const std::uint32_t group = typeGroup(L, argUnsigned(L, 1));
    return pushConstant(L, constantsTable(L, group, static_cast<std::uint16_t>(argShort(L, 2))),
                        argInt(L, 3));
}

int getNumConstantsWithGuid(lua_State* L) {
    const std::uint32_t group = typeGroup(L, argUnsigned(L, 1));
    lua_pushnumber(L, static_cast<lua_Number>(constantsTable(L, group, static_cast<std::uint16_t>(argShort(L, 2))).size()));
    return 1;
}

// A whole table as a Lua table, counted from 1.
int getConstantsTableByGuid(lua_State* L) {
    const std::uint32_t group = typeGroup(L, argUnsigned(L, 1));
    const auto& constants = constantsTable(L, group, static_cast<std::uint16_t>(argShort(L, 2)));
    lua_newtable(L);
    for (std::size_t i = 0; i < constants.size(); ++i) {
        lua_pushnumber(L, static_cast<lua_Number>(i + 1));
        lua_pushnumber(L, constants[i]);
        lua_settable(L, -3);
    }
    return 1;
}

SimObject& objectOrError(lua_State* L, std::int16_t id) {
    ScriptCall& c = call(L);
    SimObject* o = c.world ? c.world->find(id) : nullptr;
    if (o == nullptr) {
        gameError(L, kErrorScriptCheck, "Could not find object!");
    }
    return *o;
}

// GetObjectData(id, field) / SetObjectData(id, field, value). Fields outside the object's read
// as 0 and aren't written.
int getObjectData(lua_State* L) {
    SimObject& o = objectOrError(L, argShort(L, 1));
    const std::int16_t field = argShort(L, 2);
    lua_pushnumber(L, field >= 0 && static_cast<std::size_t>(field) < o.data.size() ? o.data[static_cast<std::size_t>(field)] : 0);
    return 1;
}

int setObjectData(lua_State* L) {
    SimObject& o = objectOrError(L, argShort(L, 1));
    const std::int16_t field = argShort(L, 2);
    if (field >= 0 && static_cast<std::size_t>(field) < o.data.size()) {
        o.data[static_cast<std::size_t>(field)] = argShort(L, 3);
    }
    return 0;
}

// GetPersonData(id, index) / SetPersonData(id, index, value): a Sim on the lot (else error 0x1C).
int getPersonData(lua_State* L) {
    SimObject& o = personOrError(L, argShort(L, 1));
    const std::int16_t i = argShort(L, 2);
    lua_pushnumber(L, i >= 0 && static_cast<std::size_t>(i) < o.personData.size() ? o.personData[static_cast<std::size_t>(i)] : 0);
    return 1;
}

int setPersonData(lua_State* L) {
    SimObject& o = personOrError(L, argShort(L, 1));
    const std::int16_t i = argShort(L, 2);
    if (i >= 0 && static_cast<std::size_t>(i) < o.personData.size()) {
        o.personData[static_cast<std::size_t>(i)] = argShort(L, 3);
    }
    return 0;
}

// CachedPerson:getPersonData(index) / setPersonData(index, value): the same for the Sim it holds.
int cachedPersonGetData(lua_State* L) {
    const auto* self = selfInstance(L);
    SimObject& o = personOrError(L, self ? static_cast<std::int16_t>(self->id) : 0);
    const std::int16_t i = argShort(L, 2);
    lua_pushnumber(L, i >= 0 && static_cast<std::size_t>(i) < o.personData.size() ? o.personData[static_cast<std::size_t>(i)] : 0);
    return 1;
}

// CachedPerson:isQueuedObjAdvertisingForX(motive): whether an interaction in the Sim's queue
// advertises the motive for the Sim's age group, tested as the game tests it: the interaction's line
// has a minimum or a range for that motive. Motives 2 and 10-12, and any outside 0-15, never do.
int cachedPersonQueuedAdvertising(lua_State* L) {
    constexpr int kMotives = 16;
    const auto* self = selfInstance(L);
    ScriptCall& c = call(L);
    const SimObject& sim = personOrError(L, self ? static_cast<std::int16_t>(self->id) : 0);
    const int motive = argInt(L, 2);
    if (sim.personData.size() > kSpeciesPersonData && sim.personData[kSpeciesPersonData] != 0) {
        return stopUnsupported(L, "CachedPerson:isQueuedObjAdvertisingForX for a pet");
    }
    bool advertises = false;
    if (motive >= 0 && motive < kMotives && motive != 2 && (motive < 10 || motive > 12) && c.code != nullptr && c.world != nullptr) {
        const std::size_t group = advertisementGroup(sim);
        for (const QueuedInteraction& q : sim.queue) {
            if (q.nested) {
                continue;  // only the main queue counts
            }
            const SimObject* object = c.world->find(q.object);
            const auto table = object != nullptr ? interactionsOf(*c.code, *object).table : nullptr;
            const ttab::Interaction* line = table ? ttab::find(*table, q.index) : nullptr;
            if (line != nullptr && group < line->motives.size() && static_cast<std::size_t>(motive) < line->motives[group].size()) {
                const ttab::MotiveEffect& e = line->motives[group][static_cast<std::size_t>(motive)];
                if (e.min != 0 || e.delta != 0) {
                    advertises = true;
                    break;
                }
            }
        }
    }
    lua_pushboolean(L, advertises);
    return 1;
}

// CachedPerson:isAccessibleRoom(room): whether the Sim can reach the room from the room it stands
// in (see Execution::accessibleRooms). Its own room is one of them, and room -1 never is.
int cachedPersonIsAccessibleRoom(lua_State* L) {
    const auto* self = selfInstance(L);
    ScriptCall& c = call(L);
    const SimObject& sim = personOrError(L, self ? static_cast<std::int16_t>(self->id) : 0);
    const std::int32_t room = argInt(L, 2);
    bool reachable = false;
    if (c.accessibleRooms && room >= std::numeric_limits<std::int16_t>::min() && room <= std::numeric_limits<std::int16_t>::max()) {
        reachable = c.accessibleRooms(sim.id).contains(static_cast<std::int16_t>(room));
    }
    lua_pushboolean(L, reachable);
    return 1;
}

// CachedPerson:getNumQueuedInteractions(): how many interactions wait in the Sim's queue.
int cachedPersonQueueCount(lua_State* L) {
    const auto* self = selfInstance(L);
    const SimObject& o = personOrError(L, self ? static_cast<std::int16_t>(self->id) : 0);
    lua_pushnumber(L, static_cast<lua_Number>(std::ranges::count(o.queue, false, &QueuedInteraction::nested)));
    return 1;
}

// CachedPerson:getNumSubQueuedInteractions(): how many sub-interactions wait.
int cachedPersonSubQueueCount(lua_State* L) {
    const auto* self = selfInstance(L);
    const SimObject& o = personOrError(L, self ? static_cast<std::int16_t>(self->id) : 0);
    lua_pushnumber(L, static_cast<lua_Number>(std::ranges::count(o.queue, true, &QueuedInteraction::nested)));
    return 1;
}

namespace {

// The interaction at the script's `index` argument among the Sim's waiting interactions, or its
// sub-interactions with `nested` (0 the first). A script check error without one there.
const QueuedInteraction& queuedAt(lua_State* L, bool nested = false) {
    const auto* self = selfInstance(L);
    const SimObject& o = personOrError(L, self ? static_cast<std::int16_t>(self->id) : 0);
    const auto index = static_cast<std::int16_t>(argInt(L, 2));
    int left = index;
    for (const QueuedInteraction& q : o.queue) {
        if (q.nested == nested && left-- == 0) {
            return q;
        }
    }
    scriptCheckError(L, nested ? "No Sub interaction at index %d." : "No interaction at index %d.", static_cast<int>(index));
}

} // namespace

// CachedPerson:getQueuedInteractionId(index): the interaction table index of the queued interaction
// at `index`, as person data 0x15 holds it while it runs.
int cachedPersonQueuedId(lua_State* L) {
    lua_pushnumber(L, static_cast<lua_Number>(queuedAt(L).index));
    return 1;
}

// CachedPerson:getQueuedInteractionObjectId(index): the id of the object the queued interaction at
// `index` is on.
int cachedPersonQueuedObjectId(lua_State* L) {
    lua_pushnumber(L, static_cast<lua_Number>(queuedAt(L).object));
    return 1;
}

// CachedPerson:getQueuedSubInteractionId(index) and getQueuedSubInteractionObjectId(index): the same
// for the waiting sub-interactions.
int cachedPersonSubQueuedId(lua_State* L) {
    lua_pushnumber(L, static_cast<lua_Number>(queuedAt(L, true).index));
    return 1;
}

int cachedPersonSubQueuedObjectId(lua_State* L) {
    lua_pushnumber(L, static_cast<lua_Number>(queuedAt(L, true).object));
    return 1;
}

// CachedPerson:cancelQueuedInteraction(index): cancels the waiting interaction at `index`, as a click
// on its icon does, and gives 1 when it did, else 0.
int cachedPersonCancelQueued(lua_State* L) {
    const std::uint32_t id = queuedAt(L).id;
    const auto* self = selfInstance(L);
    World& world = *call(L).world;
    SimObject* sim = world.find(static_cast<std::int16_t>(self->id));
    lua_pushnumber(L, sim != nullptr && cancelInteraction(world, *sim, id) ? 1 : 0);
    return 1;
}

// CachedPerson:getMotive(motive) and setMotive(motive, value): a motive 0-15 with its fraction. Others
// are error 0x1A. A new value is kept between -100 and 100.
int cachedPersonGetMotive(lua_State* L) {
    const auto* self = selfInstance(L);
    SimObject& o = personOrError(L, self ? static_cast<std::int16_t>(self->id) : 0);
    lua_pushnumber(L, static_cast<lua_Number>(element(L, o.motives, argInt(L, 2), kErrorMotiveOutOfRange)));
    return 1;
}

int cachedPersonSetMotive(lua_State* L) {
    const auto* self = selfInstance(L);
    SimObject& o = personOrError(L, self ? static_cast<std::int16_t>(self->id) : 0);
    auto& motive = element(L, o.motives, argInt(L, 2), kErrorMotiveOutOfRange);
    const float value = singleOf(lua_tonumber(L, 3));
    if (!std::isnan(value)) {
        motive = std::clamp(value, kMotiveMin, kMotiveMax);
    }
    return 0;
}

// CachedPerson:getGUID(): the Sim's object GUID as a signed 32-bit number.
int cachedPersonGuid(lua_State* L) {
    const auto* self = selfInstance(L);
    const SimObject& o = personOrError(L, self ? static_cast<std::int16_t>(self->id) : 0);
    lua_pushnumber(L, static_cast<lua_Number>(static_cast<std::int32_t>(o.definition.guid())));
    return 1;
}

// CachedPerson:unlockVacationCollectible(n): sets bit n - 1 of the Sim's 64 collectible bits and
// returns true. Like the game, a number past 64 or below 1 sets bit (n - 33) mod 32 of the upper half.
int cachedPersonUnlockCollectible(lua_State* L) {
    const auto* self = selfInstance(L);
    SimObject& o = personOrError(L, self ? static_cast<std::int16_t>(self->id) : 0);
    const std::uint32_t bit = static_cast<std::uint32_t>(argInt(L, 2)) - 1;
    if (bit < 32) {
        o.vacationCollectibles[0] |= 1u << bit;
    } else {
        o.vacationCollectibles[1] |= 1u << ((bit - 32) & 31);
    }
    lua_pushboolean(L, 1);
    return 1;
}

namespace {

// Tokens in a neighbor's inventory that lower or raise the family friends a promotion needs. A
// token counts only with no flags set and category 0.
constexpr std::uint32_t kFriendCreditToken = 0x53FEA775, kFriendDebitToken = 0x74BF3B69;

// Credits from a Sim's tokens against the friends a promotion needs. Each credit token whose first
// value is 0 or 1 is one. One whose first value is 0, 1 or 2 and whose next two name the Sim's
// career (low then high half of its GUID, both non-zero) is one more. Each debit token takes one away.
int friendCredits(const Inventory& inventory, std::int16_t careerLow, std::int16_t careerHigh) {
    int credits = 0;
    for (const auto& token : inventory.singular) {
        if (!token || token->flags != 0 || token->category != 0) {
            continue;
        }
        if (token->guid == kFriendDebitToken) {
            --credits;
            continue;
        }
        if (token->guid != kFriendCreditToken) {
            continue;
        }
        const auto value = [&](std::size_t i) { return i < token->properties.size() ? token->properties[i] : std::int16_t{0}; };
        const std::int16_t kind = value(0), low = value(1), high = value(2);
        if (kind < 0 || kind > 2) {
            continue;
        }
        credits += kind <= 1 ? 1 : 0;
        if (low != 0 && high != 0 && low == careerLow && high == careerHigh) {
            ++credits;
        }
    }
    return credits;
}

} // namespace

// CachedPerson:getFriendsRequiredForPromtion(): the family friends the Sim still needs for the next
// career level. Its career's table 0x1003 gives the friends for each level (0 past its end), less
// the credits from the Sim's neighbor inventory, never below 0. 0 without a career or the table.
int cachedPersonFriendsForPromotion(lua_State* L) {
    constexpr std::size_t kNeighborId = 0x1F, kJobLevel = 0x39, kCareerLow = 0x59, kCareerHigh = 0x5A;
    constexpr std::uint16_t kFriendsTable = 0x1003;
    const auto* self = selfInstance(L);
    ScriptCall& c = call(L);
    const SimObject& sim = personOrError(L, self ? static_cast<std::int16_t>(self->id) : 0);
    const auto data = [&](std::size_t i) { return i < sim.personData.size() ? sim.personData[i] : std::int16_t{0}; };
    const std::int16_t careerLow = data(kCareerLow), careerHigh = data(kCareerHigh);
    const std::uint32_t career = static_cast<std::uint32_t>(static_cast<std::uint16_t>(careerHigh)) << 16 | static_cast<std::uint16_t>(careerLow);
    const ObjectType* type = career != 0 && c.code != nullptr ? c.code->objectType(career) : nullptr;
    const std::vector<std::int16_t>* friends = type != nullptr ? c.code->constants(type->group, kFriendsTable) : nullptr;
    std::int16_t needed = 0;
    if (friends != nullptr) {
        const int next = data(kJobLevel) + 1;
        const std::int16_t perLevel = next >= 0 && static_cast<std::size_t>(next) < friends->size() ? (*friends)[static_cast<std::size_t>(next)] : 0;
        const Inventory* inventory = c.world != nullptr ? c.world->inventory(InventoryKind::Neighbor, data(kNeighborId)) : nullptr;
        const int credits = inventory != nullptr ? friendCredits(*inventory, careerLow, careerHigh) : 0;
        needed = static_cast<std::int16_t>(perLevel - credits);
    }
    lua_pushnumber(L, needed > 0 ? needed : 0);
    return 1;
}

int cachedPersonSetData(lua_State* L) {
    const auto* self = selfInstance(L);
    SimObject& o = personOrError(L, self ? static_cast<std::int16_t>(self->id) : 0);
    const std::int16_t i = argShort(L, 2);
    if (i >= 0 && static_cast<std::size_t>(i) < o.personData.size()) {
        o.personData[static_cast<std::size_t>(i)] = argShort(L, 3);
    }
    return 0;
}

int cachedNeighborGetData(lua_State* L) {
    const auto* data = cachedNeighborData(L);
    const std::int16_t i = argShort(L, 2);
    const bool inRange = data != nullptr && i >= 0 && static_cast<std::size_t>(i) < std::min(kNeighborPersonDataCount, data->size());
    lua_pushnumber(L, inRange ? (*data)[static_cast<std::size_t>(i)] : 0);
    return 1;
}

int cachedNeighborSetData(lua_State* L) {
    auto* data = cachedNeighborData(L);
    const std::int16_t i = argShort(L, 2);
    if (data != nullptr && i >= 0 && static_cast<std::size_t>(i) < std::min(kNeighborPersonDataCount, data->size())) {
        (*data)[static_cast<std::size_t>(i)] = argShort(L, 3);
    }
    return 0;
}

int cachedNeighborGuid(lua_State* L) {
    const auto* self = selfInstance(L);
    ScriptCall& c = call(L);
    const SavedNeighbor* n = self != nullptr && c.world != nullptr ? c.world->neighbor(static_cast<std::int16_t>(self->id)) : nullptr;
    lua_pushnumber(L, n != nullptr ? static_cast<std::int32_t>(n->guid) : 0);
    return 1;
}

// CachedNeighbor:getFullName(): the first name and the surname in the game's language's order, or
// the one of them the neighbor has. Empty when the neighbor's character (its object definition) is
// missing. The game would add a suffix chosen by person data 0xE6 from string table 0x336 of group
// 0x7F96C284, but no game package has that table.
int cachedNeighborFullName(lua_State* L) {
    const auto* self = selfInstance(L);
    ScriptCall& c = call(L);
    std::string full;
    const SavedNeighbor* n = self != nullptr && c.world != nullptr ? c.world->neighbor(static_cast<std::int16_t>(self->id)) : nullptr;
    if (n != nullptr && c.code != nullptr && c.code->objectType(n->guid) != nullptr) {
        if (const auto names = vm_detail::neighborNames(*c.world, *c.code, static_cast<std::int16_t>(self->id))) {
            const auto& [first, last] = *names;
            full = content::fullName(first, last);
        }
    }
    lua_pushstring(L, full.c_str());
    return 1;
}

namespace {

// Pushes the self neighbor's first name (0) or surname (1). Nothing without its character.
int neighborNamePart(lua_State* L, std::size_t part) {
    const auto* self = selfInstance(L);
    ScriptCall& c = call(L);
    const auto id = static_cast<std::int16_t>(self != nullptr ? self->id : 0);
    const SavedNeighbor* n = c.world != nullptr ? c.world->neighbor(id) : nullptr;
    if (n == nullptr || c.code == nullptr || c.code->objectType(n->guid) == nullptr) {
        return 0;
    }
    const auto names = vm_detail::neighborNames(*c.world, *c.code, id);
    lua_pushstring(L, names ? (*names)[part].c_str() : "");
    return 1;
}

} // namespace

// CachedNeighbor:getName() and getSurname().
int cachedNeighborName(lua_State* L) { return neighborNamePart(L, 0); }
int cachedNeighborSurname(lua_State* L) { return neighborNamePart(L, 1); }

namespace {

// The self neighbor, for changing its `part` ("name", "surname" or "bio"). Error 0x9B unless it has a
// character of its own, in a character file or made this run. The types the game ships, such as a
// Servo not yet made into a Sim, have none.
std::int16_t neighborToRename(lua_State* L, const char* part) {
    const auto* self = selfInstance(L);
    const World* world = call(L).world;
    const auto id = static_cast<std::int16_t>(self != nullptr ? self->id : 0);
    const SavedNeighbor* n = world != nullptr ? world->neighbor(id) : nullptr;
    const bool own = n != nullptr && !n->forType && (world->addedNeighbors().contains(id) || (world->hasCharacterFile() && world->hasCharacterFile()(id)));
    if (!own) {
        scriptCheckError(L, "Cannot set %s on a non-user character!", part);
    }
    return id;
}

std::string textArg(lua_State* L, int index) {
    const char* text = lua_tostring(L, index);
    return text != nullptr ? text : "";
}

} // namespace

// CachedNeighbor:setName(text), setSurname(text) and setBio(text). A save writes them into the
// character file.
int cachedNeighborSetName(lua_State* L) {
    const std::int16_t id = neighborToRename(L, "name");
    call(L).world->renameFirstName(id, textArg(L, 2));
    return 0;
}

int cachedNeighborSetSurname(lua_State* L) {
    const std::int16_t id = neighborToRename(L, "surname");
    call(L).world->renameSurname(id, textArg(L, 2));
    return 0;
}

int cachedNeighborSetBio(lua_State* L) {
    const std::int16_t id = neighborToRename(L, "bio");
    call(L).world->setNeighborBio(id, textArg(L, 2));
    return 0;
}

// CachedNeighbor:getBio(): the neighbor's bio. Nothing without its character.
int cachedNeighborBio(lua_State* L) {
    constexpr std::size_t kBioLine = 1;
    const auto* self = selfInstance(L);
    const ScriptCall& c = call(L);
    const auto id = static_cast<std::int16_t>(self != nullptr ? self->id : 0);
    const SavedNeighbor* n = c.world != nullptr ? c.world->neighbor(id) : nullptr;
    const ObjectType* type = n != nullptr && c.code != nullptr ? c.code->objectType(n->guid) : nullptr;
    if (type == nullptr) {
        return 0;
    }
    auto bio = c.world->neighborBio(id);
    if (!bio) {
        bio = c.code->catalogString(type->group, static_cast<std::uint16_t>(type->definition.field(objd::field::kCatalogStringsId)), kBioLine);
    }
    if (!bio) {
        return 0;
    }
    lua_pushstring(L, bio->c_str());
    return 1;
}

// CachedNeighbor:getOutfitProperty(category, property): a small number the game works out from the
// neighbor's age data. Hair (0), skin (1) and eye colour (2) are 2-7 for the game's own colours and
// 1 for any other. 8 and anything above 11 are 0. The others come from the neighbor's looks (the
// world's outfit property).
int cachedNeighborOutfitProperty(lua_State* L) {
    static constexpr std::array<std::array<std::string_view, 6>, 3> kColours{{
        {"00000001-0000-0000-0000-000000000000", "00000002-0000-0000-0000-000000000000",
         "00000003-0000-0000-0000-000000000000", "00000004-0000-0000-0000-000000000000",
         "00000005-0000-0000-0000-000000000000", "00000006-0000-0000-0000-000000000000"},
        {"00000001-0000-0000-0000-000000000000", "00000002-0000-0000-0000-000000000000",
         "00000003-0000-0000-0000-000000000000", "00000004-0000-0000-0000-000000000000",
         "6baf064a-85ad-4e37-8d81-a987e9f8da46", "b6ee1dbc-5bb3-4146-8315-02bd64eda707"},
        {"51c4a750-c9f4-4cfe-801c-898efc360cb7", "32dee745-b6ce-419f-9e86-ae93802d2682",
         "e43f3360-3a08-4755-8b83-a0d37a6c424b", "2d6839c5-0b7c-48a1-9c55-4bd9cc873b0f",
         "0758508c-7111-40f9-b33b-706464626ac9", "12d4f3e1-fdbe-4fe7-ace3-46dd9ff52b51"},
    }};
    static const std::array<const char*, 3> kColourKeys{"haircolor", "skincolor", "eyecolor"};
    const auto* self = selfInstance(L);
    ScriptCall& c = call(L);
    const auto property = static_cast<std::uint16_t>(argInt(L, 3));
    const SavedNeighbor* n = self != nullptr && c.world != nullptr ? c.world->neighbor(static_cast<std::int16_t>(self->id)) : nullptr;
    const ObjectType* type = n != nullptr && c.code != nullptr ? c.code->objectType(n->guid) : nullptr;
    const auto* age = type != nullptr ? c.code->ageData(type->group) : nullptr;
    auto value = [&](const char* key) {
        const auto it = age->find(key);
        return it != age->end() ? it->second : std::string();
    };
    if (self == nullptr || c.world == nullptr || age == nullptr || property > 11 || property == 8) {
        lua_pushnumber(L, 0);
        return 1;
    }
    if (property <= 2) {
        std::string colour = value(kColourKeys[property]);
        std::transform(colour.begin(), colour.end(), colour.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
        const auto& known = kColours[property];
        const auto at = std::find(known.begin(), known.end(), colour);
        lua_pushnumber(L, at != known.end() ? static_cast<lua_Number>(at - known.begin() + 2) : 1);
        return 1;
    }
    if (const auto& looks = c.world->outfitProperty()) {
        // A neighbor whose looks can't be found has 0.
        lua_pushnumber(L, looks(static_cast<std::int16_t>(self->id), static_cast<std::uint16_t>(argInt(L, 2)), property).value_or(0));
        return 1;
    }
    c.unsupported = "CachedNeighbor:getOutfitProperty " + std::to_string(property);
    lua_pushstring(L, "unsupported script function");
    return lua_error(L);
}

} // namespace ts2::sim::lua_detail
