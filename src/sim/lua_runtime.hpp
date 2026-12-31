#pragma once

#include "formats/luascript.hpp"
#include "sim/snap.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <variant>
#include <vector>

struct lua_State;

namespace ts2::sim {

class World;
class CodeSource;
}  // namespace ts2::sim

namespace ts2::ttab {
struct Interaction;
}  // namespace ts2::ttab

namespace ts2::sim {

// What a running script may read and change: set up by the Lua primitive for one call.
struct ScriptCall {
    std::array<std::int16_t, 3> params{};
    bool hasParams = false;
    std::array<std::int16_t, 8>* temps = nullptr;
    std::vector<std::int16_t>* locals = nullptr;
    std::vector<std::int16_t>* treeParams = nullptr;
    std::int16_t stackObject = 0;
    std::int16_t runningObject = 0;    // the object whose thread runs the script
    std::int16_t runningOnObject = 0;  // the object whose code runs (see Frame::runningOnId)
    World* world = nullptr;
    CodeSource* code = nullptr;
    std::uint32_t codeOwner = 0;  // the group whose private constants the running tree uses
    std::int16_t* globals = nullptr;  // the simulator globals
    std::size_t globalCount = 0;
    ttab::Interaction* testedLine = nullptr;  // the line a check tree is testing, while one runs
    // Offers a line to the pie menu (or to autonomy) from a check tree's script, with the four params
    // the line then runs with. Empty when no check tree is offering lines.
    std::function<void(const std::string& text, const std::array<std::int16_t, 4>& params)> offerAction;
    // Runs a tree, found by name, at once as the running object (RunTree), in the code of the object
    // type with GUID `codeGuid` (RunTreeWithGuid), or in its own for 0. 1 when it ends true, 0 when
    // false or not found, -1 when the engine can't run it and the script must stop.
    std::function<int(const std::string& name, std::int16_t stackObject, std::span<const std::int16_t> args, std::uint32_t codeGuid)> runTree;
    std::function<void(std::uint32_t message, const std::array<std::int16_t, 4>& values)> sendMessage;
    // Restores the objects of the neighborhood's object archive with an id, running their Load
    // function with `params`, and gives the first one's id (0 for none).
    std::function<std::int16_t(std::uint32_t archive, std::span<const std::int16_t> params)> restoreArchive;
    // Makes a new object of a type out of the world, Init and Main run, and gives its id (0 for none).
    std::function<std::int16_t(std::uint32_t guid)> createObject;
    // Runs what follows a change of the object's interaction table (see Execution::treeTableChanged).
    std::function<void(std::int16_t object)> treeTableChanged;
    std::function<bool(std::int16_t sim, std::uint32_t id)> cancelInteraction;
    // The rooms the Sim with this id can reach from its own room (see Execution::accessibleRooms).
    std::function<std::set<std::int16_t>(std::int16_t sim)> accessibleRooms;
    // Puts the object at `target` and turns it to `facing` as the game's own moves do, with the object
    // functions they run (see Execution::putAtSpot and turnTo).
    std::function<void(std::int16_t object, const SnapTarget& target, std::int16_t facing)> putAndTurn;
    // Finds a free spot by another object and puts the object there (see Execution::placeNear).
    std::function<bool(std::int16_t object, std::int16_t near)> placeNear;
    // What a placed lot is worth (see Execution::lotWorth).
    std::function<std::optional<std::int32_t>(std::int32_t lot)> lotWorth;
    // Copies an object, which stays where it is, into an archive of an inventory and gives the
    // archive's id (see Execution::archiveObject).
    std::function<std::optional<std::uint32_t>(std::int16_t object, int kind, std::int16_t id)> copyToArchive;
    // Shows a text notification (see Execution::scriptNotification). An object type of 0, or one the
    // game doesn't have, leaves the picture the text names.
    struct Text {
        std::uint32_t style = 0;
        std::string text;
        std::uint32_t objectType = 0;
        std::int16_t extra = 0;
        std::uint8_t timeout = 0, priority = 0;
    };
    std::function<void(Text text)> showText;

    // Set by SetScriptReturnValue. A script that never calls it is true (PercentCalculate, which
    // every "Percentage" tree runs, is one).
    bool returnValue = true;
    // Set by SetCacheable and SetCacheableTemps: the script's result, and these temps (bit n for temp
    // n), may be reused for the same tree, string and parameters. The game reuses them only during an
    // autonomy search, which the engine doesn't do yet.
    bool cacheable = false;
    std::uint8_t cacheableTemps = 0;
    std::uint64_t instructions = 0;  // Lua instructions run so far, counted to stop endless loops
    // How the script ended when it didn't simply return.
    std::int16_t errorCode = 0;   // the game's error number for a bad index, 0 for none
    std::string errorText;        // what that error says
    std::string unsupported;      // an API function the engine doesn't have yet
    std::string luaError;         // any other Lua error
};

// A script function the game registers for its Lua scripts, and whether the engine has it.
// Class methods are named "Class:method", functions of plain tables "Table.function".
struct ScriptFunctionInfo {
    std::string name;
    bool implemented = false;
};

// Every script function the game registers, implemented or not yet.
std::vector<ScriptFunctionInfo> scriptFunctions();

// The game's Lua 5.0 state: shared modules run once, and every object script is a global
// function named after its resource.
class LuaRuntime {
public:
    LuaRuntime();
    ~LuaRuntime();
    LuaRuntime(const LuaRuntime&) = delete;
    LuaRuntime& operator=(const LuaRuntime&) = delete;

    // Runs the modules and defines the scripts, in the order given. Modules can look up object
    // types and constants through `code`. Problems are collected.
    void load(const std::vector<luascript::Script>& modules, const std::vector<luascript::Script>& scripts,
              CodeSource* code = nullptr);
    bool hasScript(const std::string& name);
    // The texts of a global table that lists them by number from 1, at most `most` of them.
    std::vector<std::string> textList(const std::string& name, std::size_t most);

    // Calls script `name`. False when it couldn't run to the end (see the call's fields).
    [[nodiscard]] bool run(const std::string& name, ScriptCall& call);
    // Calls the script kept as global `name`, first compiling it from Lua source text: the game
    // runs a few scripts straight from their string table entry's description.
    [[nodiscard]] bool runSource(const std::string& name, const std::string& source, ScriptCall& call);

    // The game's property set scripts read and write with nGameState.Get/SetProperty, by name.
    using Property = std::variant<bool, std::int32_t, std::uint32_t, float, std::string>;
    std::map<std::string, Property> properties;
    // The installed packs, as nGameState.IsEPInstalled tests them, 0 when unknown.
    std::uint32_t installedPacks = 0;

    std::vector<std::string> problems;
    // Scripts that raised an object error (the game logs them and goes on): how many, and the last
    // one's name and error code.
    std::size_t scriptErrors = 0;
    std::string lastScriptError;

private:
    bool callTop(ScriptCall& call);
    lua_State* L_ = nullptr;
};

} // namespace ts2::sim
