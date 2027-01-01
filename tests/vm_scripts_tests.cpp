// Lua scripts and what they reach: inventory, data tables, the object manager.
#include "test_support.hpp"
#include "content/resource_index.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/fami.hpp"
#include "formats/hash.hpp"
#include "formats/lot_description.hpp"
#include "formats/object_archive.hpp"
#include "formats/qfs.hpp"
#include "sim/character_file.hpp"
#include "sim/clock.hpp"
#include "sim/hood_save.hpp"
#include "sim/import_lot.hpp"
#include "sim/index_code_source.hpp"
#include "sim/lot_businesses.hpp"
#include "sim/buy_sorts.hpp"
#include "sim/lot_class.hpp"
#include "sim/lot_simulation.hpp"
#include "sim/room_access.hpp"
#include "sim/own_texts.hpp"
#include "sim/stored_objects.hpp"

#include <fstream>
#include <random>

namespace {

// The instruction that runs script `script` of string table 0x130 through primitive 0x7E, going
// to true or false as the script ends.
Instruction luaScriptCall(std::uint8_t script) {
    Instruction in;
    in.opcode = 0x007E;
    in.trueTarget = T;
    in.falseTarget = F;
    in.operands[0] = 0x30;
    in.operands[1] = 0x01;
    in.operands[2] = script;
    in.operands[4] = 0x01;
    return in;
}

// Whether `run` ends false after its script raised an object error, as the game goes on past one.
template <typename Run>
bool scriptRaisesError(const ts2::sim::World& world, Run run) {
    const std::size_t before = world.scripts()->scriptErrors;
    return run().outcome == Outcome::False && world.scripts()->scriptErrors == before + 1;
}

enum class ScriptEnd { True, False, Stopped };

// How one script ends when an object runs it through primitive 0x7E: stopped when it raised an
// object error or a Lua error.
ScriptEnd runScript(const char* source) {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Script", source)});
    CHECK(runtime->problems.empty());
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Script"});
    Instruction in = luaScriptCall(1);
    code.add(kObjectGroup, 0x1000, bhav({in}));
    ts2::sim::World world;
    world.setScripts(runtime);
    auto& object = world.create(kObjectGroup, typed(kFridgeGuid));
    Vm vm(code, {}, &world);
    const RunResult r = vm.run(object, 0x1000);
    if (runtime->scriptErrors != 0 || r.outcome == Outcome::Unsupported) {
        return ScriptEnd::Stopped;
    }
    return r.outcome == Outcome::True ? ScriptEnd::True : ScriptEnd::False;
}

void slotRedirectionsSkipWithinTheirRange() {
    using Redirect = ts2::sim::LotSimulation::SlotRedirect;
    const Redirect three{1, 2, 4};
    CHECK(three.startFrom(0) == 2 && three.startFrom(2) == 4 && three.startFrom(3) == 2 && three.startFrom(7) == 3);
    CHECK((Redirect{1, 3, 2}.startFrom(5) == 8));
}

void buyModeSortsGoodsByLot() {
    using namespace ts2::sim;
    CHECK(sortsByCommunity(1) && sortsByCommunity(5) && !sortsByCommunity(0) && !sortsByCommunity(2) && !sortsByCommunity(8));
    CHECK(hiddenOnLot(0x0002, 1) && !hiddenOnLot(0x0002, 0) && hiddenOnLot(0x8000, 15) && !hiddenOnLot(0xFFFF, 16));
    const BuySorts home{0x08, 0x01, 0x02, 0}, shop{0, 0x01, 0x02, 0x02}, both{0x08, 0x01, 0x02, 0x80};
    CHECK(inFunctionSort(home, 1, 0, false, false) && inFunctionSort(both, 1, 2, false, false) && !inFunctionSort(shop, 1, 0, false, false));
    CHECK(!inFunctionSort(home, 1, 0, true, false) && inFunctionSort(shop, 1, 0, true, false) && inFunctionSort(both, 1, 0, true, false));
    CHECK(inFunctionSort(home, 1, 0, true, true) && inFunctionSort(shop, 1, 0, true, true));
    CHECK(!inFunctionSort(home, 2, 0, false, false) && !inFunctionSort(home, 1, 4, false, false));
    CHECK(inGroupSort(0x08, 1, 0x08, 0) && inGroupSort(0x08, 1, 0x08, 1) && !inGroupSort(0x08, 1, 0x08, 2) && !inGroupSort(0x08, 1, 0x10, 0));
}

void scriptsUnlockGiftRewards() {
    CHECK(runScript("SetScriptReturnValue(KissingPointsUnlock() == -1 and KissingPointsNumLeft() == 0)") == ScriptEnd::True);
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Script", "SetScriptReturnValue(KissingPointsNumLeft() == 2 and KissingPointsUnlock() == 31 and KissingPointsNumLeft() == 1)")});
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Script"});
    code.add(kObjectGroup, 0x1000, bhav({luaScriptCall(1)}));
    ts2::sim::World world;
    world.setScripts(runtime);
    int left = 2;
    world.setGiftRewards({[&] {
                              --left;
                              return 31;
                          },
                          [&] { return left; }});
    Vm vm(code, {}, &world);
    CHECK(vm.run(world.create(kObjectGroup, typed(kFridgeGuid)), 0x1000).outcome == Outcome::True);
}

// MultiplyAdValues scales the line a check tree tests, for the Sim running it (the table keeps its
// own values). Before any check tree, with no or too many arguments, or run by an object that is
// not a Sim, it raises an object error.
void scriptsMultiplyTheTestedAdvertisements() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Double", "MultiplyAdValues(2, 7)"),
                       compileScript("NoArguments", "MultiplyAdValues()"),
                       compileScript("TooMany", "MultiplyAdValues(2, 7, 1)")});
    CHECK(runtime->problems.empty());
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Double", "NoArguments", "TooMany"});
    for (std::uint8_t i = 1; i <= 3; ++i) {
        code.add(kObjectGroup, static_cast<std::uint16_t>(0x0FFF + i), bhav({luaScriptCall(i)}));
    }
    ts2::sim::World world;
    world.setScripts(runtime);
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& fridge = world.create(kObjectGroup, typed(kFridgeGuid));
    code.addObjectType(kObjectGroup, typed(kFridgeGuid));
    sim.personData[0x3A] = 30;
    ts2::ttab::Interaction line;
    line.motives.resize(1);
    line.motives[0].resize(8, {10, 30, 0});
    Vm vm(code, {}, &world);
    std::vector<ts2::sim::OfferedAction> offered;
    // Before any line is tested it works on an empty line, which has no values to multiply.
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True);
    CHECK(vm.runCheck(sim, kObjectGroup, 0x1000, fridge.id, {}, line, offered).outcome == Outcome::True);
    CHECK(vm.testedLine() && vm.testedLine()->motives[0][7].min == 20 && vm.testedLine()->motives[0][6].min == 10);
    CHECK(line.motives[0][7].min == 10);
    CHECK(scriptRaisesError(world, [&] { return vm.runCheck(sim, kObjectGroup, 0x1001, fridge.id, {}, line, offered); }));
    CHECK(scriptRaisesError(world, [&] { return vm.runCheck(sim, kObjectGroup, 0x1002, fridge.id, {}, line, offered); }));
    CHECK(scriptRaisesError(world, [&] { return vm.runCheck(fridge, kObjectGroup, 0x1000, fridge.id, {}, line, offered); }));
}

// RunTree runs a tree found by name at once as the running object, on its temps, and returns its
// result. The object's own trees come first, then its semi-global ones, then the global ones. A
// missing name is false. Without a stack object the tree gets the calling tree's.
void scriptsRunTreesByName() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Calls", R"(
        local a = RunTree("Own", 5, 42)
        local b = RunTree("Semi")
        local c = RunTree("Global", 3)
        local d = RunTree("Missing")
        RunTree("Shared")
        SetTemp(4, (a and 1 or 0) + (b and 10 or 0) + (c and 100 or 0) + (d and 1000 or 0))
    )")});
    CHECK(runtime->problems.empty());
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Calls"});
    code.add(kObjectGroup, 0x1000, bhav({luaScriptCall(1)}));
    auto named = [](const char* name, Behavior b) {
        b.name = name;
        return b;
    };
    code.add(kObjectGroup, 0x1001, named("Own", bhav({expr(owner::kTemp, 0, op::kAssign, owner::kParam, 0, T, F)}, 1)));
    code.add(kSemiGroup, 0x2001, named("Semi", bhav({expr(owner::kTemp, 1, op::kAssign, owner::kStackObjectId, 0, F, F)})));
    code.add(ts2::sim::kGlobalGroup, 0x0101, named("Global", bhav({expr(owner::kTemp, 2, op::kAssign, owner::kLiteral, 7, T, F)})));
    code.add(kObjectGroup, 0x1002, named("Shared", bhav({expr(owner::kTemp, 3, op::kAssign, owner::kLiteral, 1, T, F)})));
    code.add(ts2::sim::kGlobalGroup, 0x0102, named("Shared", bhav({expr(owner::kTemp, 3, op::kAssign, owner::kLiteral, 2, T, F)})));
    ts2::sim::World world;
    world.setScripts(runtime);
    code.addObjectType(kObjectGroup, typed(kFridgeGuid));
    auto& fridge = world.create(kObjectGroup, typed(kFridgeGuid));
    world.create(kObjectGroup, typed(kFridgeGuid));
    fridge.thread.stackObjectId = 2;
    Vm vm(code, {}, &world);
    CHECK(vm.run(fridge, 0x1000).outcome == Outcome::True);
    const auto& t = fridge.thread.temps;
    CHECK(t[0] == 42 && t[1] == 2 && t[2] == 7 && t[3] == 1 && t[4] == 101);
}

// RunTreeWithGuid runs a tree from another object type's code, found by its GUID, as the running
// object on its temps, the stack object and arguments one place later than RunTree's. A GUID no type
// has is error 0x7A.
void scriptsRunTreesOfAnotherType() {
    constexpr std::uint32_t kOtherGroup = 0x7F0000A1, kOtherGuid = 0x0000A1A1;
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Calls", R"(
        local a = RunTreeWithGuid(41377, "Other", 2, 42)
        local b = RunTreeWithGuid(41377, "Missing")
        SetTemp(4, (a and 1 or 0) + (b and 10 or 0))
    )"), compileScript("Bad", "RunTreeWithGuid(12345, \"Other\")")});
    CHECK(runtime->problems.empty());
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Calls", "Bad"});
    code.add(kObjectGroup, 0x1000, bhav({luaScriptCall(1)}));
    code.add(kObjectGroup, 0x1001, bhav({luaScriptCall(2)}));
    Behavior other = bhav({expr(owner::kTemp, 0, op::kAssign, owner::kParam, 0, T, F)}, 1);
    other.name = "Other";
    code.add(kOtherGroup, 0x1001, other);
    code.addObjectType(kObjectGroup, typed(kFridgeGuid));
    code.addObjectType(kOtherGroup, typed(kOtherGuid));
    ts2::sim::World world;
    world.setScripts(runtime);
    auto& fridge = world.create(kObjectGroup, typed(kFridgeGuid));
    world.create(kObjectGroup, typed(kFridgeGuid));
    Vm vm(code, {}, &world);
    CHECK(vm.run(fridge, 0x1000).outcome == Outcome::True);
    CHECK(fridge.thread.temps[0] == 42 && fridge.thread.temps[4] == 1);
    CHECK(vm.run(fridge, 0x1001).outcome == Outcome::False);
}

// nWorld.MoveObjectToLocation gives the object a fifth number as its direction (object data 0x01),
// as the game's placement direction turns it and back. CanMoveObjectToLocation tests without moving.
void scriptsMoveObjectsFacingTheirNumber() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Move", R"(
        local id = GetTemp(0)
        local can = nWorld.CanMoveObjectToLocation(id, 3.5, 4.5, 0)
        SetTemp(1, GetObjectData(id, 1))
        local moved = nWorld.MoveObjectToLocation(id, 3.5, 4.5, 0, 3)
        SetTemp(2, GetObjectData(id, 1))
        SetScriptReturnValue(can and moved)
    )")});
    CHECK(runtime->problems.empty());
    ts2::sim::World world;
    auto& chair = world.create(kObjectGroup, typed(kChairGuid));
    chair.data[1] = 6;
    std::array<std::int16_t, 8> temps{chair.id};
    ts2::sim::ScriptCall call;
    call.world = &world;
    call.temps = &temps;
    call.returnValue = false;
    CHECK(runtime->run("Move", call) && call.returnValue);
    CHECK(temps[1] == 6 && temps[2] == 3);
    CHECK(chair.x == static_cast<std::int32_t>(4.5 * 65536) && chair.y == static_cast<std::int32_t>(3.5 * 65536));
}

void scriptsMoveObjectsOnlyWhereTheyFit() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Move", R"(
        local id = GetTemp(0)
        local can = nWorld.CanMoveObjectToLocation(id, 3.5, 4.5, 0)
        local moved = nWorld.MoveObjectToLocation(id, 3.5, 4.5, 0)
        SetTemp(1, (can and 1 or 0) + (moved and 10 or 0))
    )")});
    CHECK(runtime->problems.empty());
    ts2::sim::World world;
    world.setObjectFits([](const ts2::sim::SimObject&, float x, float y, std::int32_t, std::int16_t) { return !(x == 4.5f && y == 3.5f); });
    auto& chair = world.create(kObjectGroup, typed(kChairGuid));
    const std::int32_t startX = chair.x, startY = chair.y;
    std::array<std::int16_t, 8> temps{chair.id};
    ts2::sim::ScriptCall call;
    call.world = &world;
    call.temps = &temps;
    CHECK(runtime->run("Move", call));
    CHECK(temps[1] == 0);
    CHECK(chair.x == startX && chair.y == startY);
}

// A tree a script runs can run a script of its own. The outer script then goes on with its own
// temps and objects.
void scriptsGoOnAfterANestedScript() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Outer", R"(
        RunTree("Inner")
        SetTemp(1, 2)
        SetScriptReturnValue(ObjectManager.new():verifyObjectId(1))
    )"), compileScript("InnerScript", "SetTemp(0, 1)")});
    CHECK(runtime->problems.empty());
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Outer", "InnerScript"});
    code.add(kObjectGroup, 0x1000, bhav({luaScriptCall(1)}));
    Behavior inner = bhav({luaScriptCall(2)});
    inner.name = "Inner";
    code.add(kObjectGroup, 0x1001, inner);
    ts2::sim::World world;
    world.setScripts(runtime);
    code.addObjectType(kObjectGroup, typed(kFridgeGuid));
    auto& fridge = world.create(kObjectGroup, typed(kFridgeGuid));
    Vm vm(code, {}, &world);
    CHECK(vm.run(fridge, 0x1000).outcome == Outcome::True);
    CHECK(fridge.thread.temps[0] == 1 && fridge.thread.temps[1] == 2);
}

// nWorld.GetLoadBearingRoomAtLocation gives the walls-and-roofs region at a tile, from the tile's
// first saved quarter: 0 not enclosed, -1 off the grid. GetRoomAtLocation reads the saved rooms alike.
void loadBearingRoomIsTheTilesRegion() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Room", R"(
        SetTemp(0, nWorld.GetLoadBearingRoomAtLocation(1, 0, 0))
        SetTemp(1, nWorld.GetLoadBearingRoomAtLocation(0, 0, 0))
        SetTemp(2, nWorld.GetLoadBearingRoomAtLocation(5, 0, 0))
        SetTemp(3, nWorld.GetRoomAtLocation(1, 0, 0))
    )")});
    CHECK(runtime->problems.empty());
    ts2::array3d::Array3D grid;
    grid.width = 2;
    grid.height = 2;
    grid.levels = 1;
    grid.elementSize = 8;
    grid.elements.assign(2 * 2 * 8, 0);
    grid.elements[(1 * 2 + 0) * 8] = 5;  // tile (1, 0), saved quarter 0
    grid.elements[(1 * 2 + 0) * 8 + 2] = 6;
    ts2::sim::World world;
    world.setWeatherRegions(ts2::sim::RoomMap(grid, 0));
    grid.elements[(1 * 2 + 0) * 8] = 9;
    world.setRooms(ts2::sim::RoomMap(grid, 0));
    std::array<std::int16_t, 8> temps{};
    ts2::sim::ScriptCall call;
    call.world = &world;
    call.temps = &temps;
    CHECK(runtime->run("Room", call) && temps[0] == 5 && temps[1] == 0 && temps[2] == -1 && temps[3] == 9);
}

// A script's result is true unless it says otherwise.
void scriptsAreTrueUnlessTheySayOtherwise() {
    CHECK(runScript("SetTemp(0, 1)") == ScriptEnd::True);
    CHECK(runScript("SetScriptReturnValue(false)") == ScriptEnd::False);
}

// Scripts can't make a userdata of their own, which could pass for an engine object.
void scriptsCantMakeUserdata() {
    CHECK(runScript("SetScriptReturnValue(newproxy == nil)") == ScriptEnd::True);
    CHECK(runScript("newproxy(true)") == ScriptEnd::Stopped);
}

// Scripts can't start coroutines, which would run without the instruction count.
void scriptsCantStartCoroutines() {
    CHECK(runScript("SetScriptReturnValue(coroutine == nil)") == ScriptEnd::True);
    CHECK(runScript("coroutine.wrap(function() while true do end end)()") == ScriptEnd::Stopped);
}

// getmetatable on an engine object gives its class name, so scripts can't give it a finalizer.
void scriptsCantChangeClassMetatables() {
    CHECK(runScript("SetScriptReturnValue(getmetatable(ObjectManager.new()) == 'ObjectManager')") == ScriptEnd::True);
    CHECK(runScript("getmetatable(ObjectManager.new()).__gc = function() while true do end end") == ScriptEnd::Stopped);
}

// A table holding the same table twice at every level stops the script instead of copying to
// billions of values.
void sharedTablesCopyWithinALimit() {
    CHECK(runScript(R"(
        local t = ObjectDataTable.new(1)
        t:newTable(5, "Shared")
        local s = {}
        for i = 1, 30 do s = {s, s} end
        t:setTableFromCopy(5, s)
    )") == ScriptEnd::Stopped);
}

// Patterns that would recurse past the C stack or search without end stop the script. The
// pattern the game's own scripts use still works.
void patternsStopWithinLimits() {
    CHECK(runScript("SetScriptReturnValue((string.gsub('Hi $Me', '%$Me', 'Bob')) == 'Hi Bob')") == ScriptEnd::True);
    CHECK(runScript("string.find(string.rep('a', 100000), string.rep('a?', 100000))") == ScriptEnd::Stopped);
    CHECK(runScript("string.find(string.rep('a', 3000), string.rep('a*', 40) .. 'b')") == ScriptEnd::Stopped);
}

// Without byte 4 bit 0, primitive 0x7E runs the Lua source in the string table entry's description,
// kept compiled as "<name>_0x<group>". Text that looks like a compiled chunk is refused.
void luaScriptPrimitiveRunsDescriptions() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {});
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"CountThings", "Binary"});
    code.addStringDescriptions(ts2::sim::kGlobalGroup, 0x130,
                               {"SetTemp(0, GetTemp(0) + 1) SetScriptReturnValue(true)", "\x1bLua"});
    auto call = [](std::uint8_t index) {
        Instruction in;
        in.opcode = 0x007E;
        in.trueTarget = T;
        in.falseTarget = F;
        in.operands[0] = 0x30;
        in.operands[1] = 0x01;
        in.operands[2] = index;
        return in;
    };
    code.add(kObjectGroup, 0x1000, bhav({call(1)}));
    code.add(kObjectGroup, 0x1001, bhav({call(2)}));
    ts2::sim::World world;
    world.setScripts(runtime);
    auto& object = world.create(kObjectGroup, typed(kFridgeGuid));
    Vm vm(code, {}, &world);
    CHECK(vm.run(object, 0x1000).outcome == Outcome::True && object.thread.temps[0] == 1);
    CHECK(vm.run(object, 0x1000).outcome == Outcome::True && object.thread.temps[0] == 2);
    CHECK(runtime->hasScript("CountThings_0x7fd46cd0") && !runtime->hasScript("CountThings"));
    CHECK(vm.run(object, 0x1001).outcome == Outcome::Unsupported);
}

// Primitive 0x7E runs a Lua script named in string table 0x130. The script reads the
// primitive's parameters and temps and sets the primitive's result.
void luaScriptPrimitiveRunsScripts() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({compileScript("Module", "Offset = 10")},
                  {compileScript("AddToTemp", "SetTemp(1, GetPrimitiveParameter(0) + Offset) "
                                              "SetScriptReturnValue(GetTemp(2) == 5)"),
                   compileScript("Bits", "SetTemp(0, BitwiseOr(SetBit(0, 3), 1)) SetTemp(1, RoundFloat(2.5))"),
                   compileScript("NeedsObjects", "nWorld.GetMinX()"),
                   compileScript("BadTemp", "SetTemp(9, 1)"),
                   compileScript("Properties", "nGameState.SetProperty('PetsFreeWill', true) "
                                               "nGameState.SetProperty('Count', 2.7) "
                                               "SetTemp(3, nGameState.GetProperty('Count')) "
                                               "SetScriptReturnValue(nGameState.GetProperty('PetsFreeWill') and "
                                               "nGameState.GetProperty('Nope') == nil and RoundFloat(-12582913) == 1950351360)")});
    CHECK(runtime->problems.empty());

    auto lua = [](std::uint16_t index, bool params, std::uint8_t paramOwner, std::uint16_t paramData) {
        Instruction in;
        in.opcode = 0x007E;
        in.trueTarget = T;
        in.falseTarget = F;
        in.operands[0] = 0x30;
        in.operands[1] = 0x01;
        in.operands[2] = static_cast<std::uint8_t>(index);
        in.operands[4] = params ? 0x09 : 0x01;
        in.operands[6] = paramOwner;
        in.operands[7] = static_cast<std::uint8_t>(paramData);
        return in;
    };
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"AddToTemp", "Bits", "NeedsObjects", "BadTemp", "Properties"});
    code.add(kObjectGroup, 0x1005, bhav({lua(5, false, 0, 0)}));
    code.add(kObjectGroup, 0x1000, bhav({lua(1, true, owner::kLiteral, 7)}));
    code.add(kObjectGroup, 0x1001, bhav({lua(2, false, 0, 0)}));
    code.add(kObjectGroup, 0x1002, bhav({lua(3, false, 0, 0)}));
    code.add(kObjectGroup, 0x1003, bhav({lua(4, false, 0, 0)}));
    code.add(kObjectGroup, 0x1004, bhav({lua(1, false, 0, 0)}));
    // Byte 4 bit 1 names it from the code owner's own table, bit 2 from its semi-global group's.
    code.addStrings(kObjectGroup, 0x130, {"Bits"});
    code.addStrings(kSemiGroup, 0x130, {"Properties"});
    Instruction own = lua(1, false, 0, 0), semi = lua(1, false, 0, 0);
    own.operands[4] = 0x03;
    semi.operands[4] = 0xFD;  // as shipped trees have it
    code.add(kObjectGroup, 0x1006, bhav({own}));
    code.add(kObjectGroup, 0x1007, bhav({semi}));
    ts2::sim::World world;
    world.setScripts(runtime);
    auto& object = world.create(kObjectGroup, typed(kFridgeGuid));
    Vm vm(code, {}, &world);

    CHECK(vm.run(object, 0x1000).outcome == Outcome::False && object.thread.temps[1] == 17);
    object.thread.temps[2] = 5;
    CHECK(vm.run(object, 0x1000).outcome == Outcome::True);
    CHECK(vm.run(object, 0x1001).outcome == Outcome::True && object.thread.temps[0] == 5 &&
          object.thread.temps[1] == 2);
    const RunResult missing = vm.run(object, 0x1002);
    CHECK(missing.outcome == Outcome::Unsupported && missing.reason == "script function not implemented: nWorld.GetMinX without the lot's bounds");
    // A script that raises an object error makes the primitive false and the tree goes on.
    CHECK(scriptRaisesError(world, [&] { return vm.run(object, 0x1003); }));
    CHECK(scriptRaisesError(world, [&] { return vm.run(object, 0x1004); }));
    CHECK(vm.run(object, 0x1005).outcome == Outcome::True && object.thread.temps[3] == 2);
    CHECK(std::get<std::int32_t>(runtime->properties.at("Count")) == 2);
    object.thread.temps[0] = 0;
    CHECK(vm.run(object, 0x1006).outcome == Outcome::True && object.thread.temps[0] == 5);
    object.thread.temps[3] = 0;
    CHECK(vm.run(object, 0x1007).outcome == Outcome::True && object.thread.temps[3] == 2);
}

// The object-facing script functions read and write the same values the VM uses. The running
// object is the thread's owner and the running-on object the one whose code runs.
// Scripts read fields 0 to 107 signed, and 201 to 210 as 32-bit values of two fields: 203 is an NPC's
// template GUID (fields 0x46 and 0x47).
void definitionFieldsAsScriptsNumberThem() {
    ts2::objd::ObjectDefinition d;
    d.fields.assign(0x50, 0);
    d.fields[0x46] = 0x1B5D;
    d.fields[0x47] = 0x4C07;
    d.fields[0x0E] = 0xFFFF;
    d.fields[0x0F] = 0x8000;
    CHECK(d.scriptField(203) == 0x4C071B5D);
    CHECK(d.scriptField(0x0E) == -1);
    CHECK(d.scriptField(202) == static_cast<std::int32_t>(0x8000FFFFu));
    CHECK(d.scriptField(107) == 0);  // past the saved fields: 0
    CHECK(!d.scriptField(108) && !d.scriptField(200) && !d.scriptField(211));
}

void objectScriptsReadAndWriteValues() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({compileScript("Guids", "FridgeGuid = 1817229926")}, {compileScript("Values", R"(
        local fridge = GetStackObjectId()
        SetTemp(0, GetRunningObjectId() * 10 + GetRunningOnObjectId())
        SetObjectAttribute(fridge, 3, GetObjectAttribute(fridge, 3) + 5)
        SetObjectSemiAttribute(fridge, 1, 9)
        SetObjectArray(fridge, 0, {4, 5, 6})
        local copy = GetObjectArrayCopy(fridge, 0)
        SetTemp(1, GetNumObjectArrays(fridge) * 100 + table.getn(copy) * 10 + copy[3])
        SetTemp(2, GetObjectIdInSlot(fridge, 0))
        SetPersonMotive(GetRunningObjectId(), 2, 42.9)
        SetTemp(3, GetPersonMotive(GetRunningObjectId(), 2))
        SetTemp(4, GetObjectDefinitionField(FridgeGuid, 0))
        SetObjectDefinitionField(FridgeGuid, 18, 250)  -- the price, for the type and its objects
        SetObjectDefinitionField(FridgeGuid, 150, 1)   -- no such field: nothing, and no error
        SetNeighborPersonData(8, 3, GetNeighborPersonData(8, 3) + 1)
        SetTemp(6, GetNeighborData(8, 0) * 10 + GetNeighborData(8, 2))
        SetTemp(7, GetNeighborData(8, -1) + 5)  -- a negative field has no value, not an error
        nMessaging.PostMessage(3, true, 2, "changed")
        SetSimulatorGlobal(5, 77)
        nUI.InvalidateSimThumbnail(FridgeGuid)
        if nUI.InvalidateSimThumbnail(FridgeGuid) then SetSimulatorGlobal(5, 0) end  -- no picture cache here
        local x, y, level = nWorld.GetObjectTile(fridge)
        SetTemp(5, x * 100 + y * 10 + level)
        SetScriptReturnValue(GetObjectName(fridge) == "Fridge")
    )"), compileScript("BadAttribute", "GetObjectAttribute(GetStackObjectId(), 200)"),
           compileScript("BadMotive", "GetPersonMotive(GetRunningObjectId(), 16)"),
           compileScript("BadArray", "GetObjectArrayCopy(GetStackObjectId(), 1)"),
           compileScript("Running", "SetTemp(0, GetRunningObjectId() * 10 + GetRunningOnObjectId())"),
           compileScript("BadNeighborData", "GetNeighborData(8, 11)"),
           compileScript("BadMessage", "nMessaging.PostMessage(3, \"a\", \"b\")"),
           compileScript("BadDefinition", "SetObjectDefinitionField(5, 0, 1)")});
    CHECK(runtime->problems.empty());

    MemoryCodeSource code;
    auto fridgeType = typed(kFridgeGuid);
    fridgeType.name = "Fridge";
    code.addObjectType(kObjectGroup, fridgeType);
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Values", "BadAttribute", "BadMotive", "BadArray", "Running", "BadNeighborData", "BadMessage", "BadDefinition"});
    Instruction in;
    in.opcode = 0x007E;
    in.operands[4] = 0x01;
    in.trueTarget = T;
    in.falseTarget = F;
    in.operands[0] = 0x30;
    in.operands[1] = 0x01;
    for (std::uint8_t i = 1; i <= 8; ++i) {
        in.operands[2] = i;
        code.add(kObjectGroup, static_cast<std::uint16_t>(0x0FFF + i), bhav({in}));
    }
    code.add(kObjectGroup, 0x1010, bhav({call(0x1000, T, F)}));
    code.add(kObjectGroup, 0x1011, bhav({call(0x1004, T, F)}));

    ts2::sim::World world;
    world.setScripts(runtime);
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {8};
    hood->neighbors[8].guid = 0x51515151;
    hood->neighbors[8].personData.assign(ts2::sim::kNeighborPersonDataCount, 0);
    hood->neighbors[8].personData[3] = 6;
    hood->neighbors[8].personData[ts2::sim::kLifeStagePersonData] = 3;
    world.setNeighborhood(hood);
    auto& sim = world.create(kSimGroup, typed(0x51515151, ts2::sim::kPersonType));  // 1
    auto& fridge = world.create(kObjectGroup, fridgeType);                          // 2
    fridge.attributes[3] = 10;
    fridge.arrays.resize(1);
    fridge.slots = {1};
    fridge.x = 3 << 16 | 0x8000;
    fridge.y = 7 << 16;
    fridge.level = 2;
    sim.thread.stackObjectId = fridge.id;
    Vm vm(code, {}, &world);

    CHECK(vm.run(sim, kObjectGroup, 0x1010).outcome == Outcome::True);
    const auto& t = sim.thread.temps;
    CHECK(t[0] == 12 && t[1] == 136 && t[2] == 1 && t[3] == 42 && t[4] == 0);
    CHECK(t[5] == 731 && t[6] == 13 && t[7] == 5);
    CHECK(fridge.attributes[3] == 15 && fridge.semiAttributes[1] == 9);
    CHECK((*world.neighborPersonData(8))[3] == 7);
    CHECK(vm.globals[5] == 77);
    CHECK(world.takeNewPictures() == std::vector<std::uint32_t>{kFridgeGuid} && world.takeNewPictures().empty());
    CHECK(code.objectType(kFridgeGuid)->definition.field(18) == 250 && fridge.definition.field(18) == 250);
    // Both changes are kept, in order, for other copies of the definitions to follow.
    const auto& changes = world.definitionFieldChanges();
    CHECK(changes.size() == 2 && changes[0].guid == kFridgeGuid && changes[0].field == 18 && changes[0].value == 250);
    for (const std::uint16_t tree : std::array<std::uint16_t, 6>{0x1001, 0x1002, 0x1003, 0x1005, 0x1006, 0x1007}) {
        CHECK(scriptRaisesError(world, [&] { return vm.run(sim, kObjectGroup, tree); }));
    }
    // The fridge running its own code runs on itself.
    fridge.thread.stackObjectId = fridge.id;
    CHECK(vm.run(fridge, 0x1011).outcome == Outcome::True && fridge.thread.temps[0] == 22);
}

// SubscribeMessage keeps one tree name per object and message, and UnsubscribeMessage subscribes
// too, as in the game. A deleted object's subscriptions go when it is freed.
void scriptsSubscribeToMessages() {
    constexpr std::uint32_t kGameSaving = 0xACFD5984, kSeasonChanged = 0xB23B7D66;
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Subscribe", R"(
        local me = GetStackObjectId()
        nMessaging.SubscribeMessage(me, 2902284676, "CT - Old Name")
        nMessaging.SubscribeMessage(me, 2902284676, "CT - Run On Save")
        nMessaging.UnsubscribeMessage(me, 2990243174, "CT - Update TVs")
    )"), compileScript("MissingObject", "nMessaging.SubscribeMessage(99, 1, \"CT - Run On Save\")"),
           compileScript("NoName", "nMessaging.SubscribeMessage(GetStackObjectId(), 1)")});
    CHECK(runtime->problems.empty());

    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(kFridgeGuid));
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Subscribe", "MissingObject", "NoName"});
    Instruction in;
    in.opcode = 0x007E;
    in.operands[4] = 0x01;
    in.trueTarget = T;
    in.falseTarget = F;
    in.operands[0] = 0x30;
    in.operands[1] = 0x01;
    for (std::uint8_t i = 1; i <= 3; ++i) {
        in.operands[2] = i;
        code.add(kObjectGroup, static_cast<std::uint16_t>(0x0FFF + i), bhav({in}));
    }

    ts2::sim::World world;
    world.setScripts(runtime);
    auto& fridge = world.create(kObjectGroup, typed(kFridgeGuid));
    fridge.thread.stackObjectId = fridge.id;
    Vm vm(code, {}, &world);

    CHECK(vm.run(fridge, 0x1000).outcome == Outcome::True);
    const auto& subscriptions = world.messageSubscriptions();
    CHECK(subscriptions.size() == 2);
    const auto* saving = subscriptions.treeOf(kGameSaving, fridge.id);
    CHECK(saving != nullptr && *saving == "CT - Run On Save");
    const auto* season = subscriptions.treeOf(kSeasonChanged, fridge.id);
    CHECK(season != nullptr && *season == "CT - Update TVs");
    CHECK(scriptRaisesError(world, [&] { return vm.run(fridge, 0x1001); }));
    CHECK(scriptRaisesError(world, [&] { return vm.run(fridge, 0x1002); }));

    const auto id = fridge.id;
    world.remove(fridge);
    CHECK(subscriptions.size() == 2);
    world.purge();
    CHECK(subscriptions.size() == 0 && subscriptions.treeOf(kGameSaving, id) == nullptr);
}

std::vector<std::int16_t> hearing(const ts2::sim::MessageSubscriptions& subscriptions, std::uint32_t message) {
    std::vector<std::int16_t> ids;
    for (auto at = subscriptions.next(message, std::nullopt); at; at = subscriptions.next(message, at)) {
        ids.push_back(at->object);
    }
    return ids;
}

void messagesReachObjectsInTheGamesOrder() {
    ts2::sim::MessageSubscriptions subscriptions;
    for (const int id : {288, 823, 251, 453, 333, 661, 828, 665}) {
        CHECK(subscriptions.subscribe(1, static_cast<std::int16_t>(id), "CT - Mode Changed"));
    }
    CHECK((hearing(subscriptions, 1) == std::vector<std::int16_t>{823, 828, 251, 453, 661, 665, 288, 333}));
    for (const int id : {90, 476, 90}) {
        CHECK(subscriptions.subscribe(2, static_cast<std::int16_t>(id), "CT - Mode Changed"));
    }
    CHECK((hearing(subscriptions, 2) == std::vector<std::int16_t>{476, 90}));
    for (std::int16_t id = 1; id <= 193; ++id) {
        CHECK(subscriptions.subscribe(3, id, "CT - Mode Changed"));
    }
    CHECK(hearing(subscriptions, 3).front() == 193);
    CHECK(subscriptions.subscribe(3, 390, "CT - Mode Changed"));
    const auto grown = hearing(subscriptions, 3);
    CHECK(grown.size() == 194 && grown[0] == 390 && grown[1] == 1 && grown.back() == 193);
}

Behavior heardAs(const char* name, Behavior tree) {
    tree.name = name;
    return tree;
}

void messagesRunTheTreesOfTheirNames() {
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(kFridgeGuid));
    code.add(kObjectGroup, 0x1000, heardAs("CT - Hear", bhav({expr(owner::kTemp, 0, op::kAssign, owner::kParam, 0, 1, F),
                                                             expr(owner::kTemp, 1, op::kAssign, owner::kParam, 1, T, F)}, 4)));
    code.add(ts2::sim::kGlobalGroup, 0x0100, heardAs("CT - Hear All", bhav({expr(owner::kTemp, 2, op::kAssign, owner::kParam, 0, T, F)}, 4)));
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Post", "nMessaging.PostMessage(5, 70000, true, \"text\")")});
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Post"});
    Instruction post;
    post.opcode = 0x007E;
    post.operands[0] = 0x30;
    post.operands[1] = 0x01;
    post.operands[2] = 1;
    post.operands[4] = 0x01;
    post.trueTarget = T;
    post.falseTarget = F;
    code.add(kObjectGroup, 0x1001, bhav({post}));

    ts2::sim::World world;
    world.setScripts(runtime);
    auto& first = world.create(kObjectGroup, typed(kFridgeGuid));
    auto& gone = world.create(kObjectGroup, typed(kFridgeGuid));
    auto& last = world.create(kObjectGroup, typed(kFridgeGuid));
    auto& messages = world.messageSubscriptions();
    messages.subscribe(5, first.id, "CT - Hear");
    messages.subscribe(5, gone.id, "CT - Hear");
    messages.subscribe(5, last.id, "CT - Hear All");
    messages.subscribe(6, first.id, "CT - No Such Tree");
    world.remove(gone);
    Vm vm(code, {}, &world);
    vm.sendMessage(5, {3, 4, 0, 0});
    CHECK(first.thread.temps[0] == 3 && first.thread.temps[1] == 4 && last.thread.temps[2] == 3);
    vm.sendMessage(6, {9, 9, 0, 0});
    CHECK(first.thread.temps[0] == 3 && !first.failedRun);

    CHECK(vm.run(first, 0x1001).outcome == Outcome::True);
    const auto posted = world.takePostedMessages();
    CHECK((posted.size() == 1 && posted[0].first == 5 && posted[0].second == std::array<std::int16_t, 4>{4464, 1, 0, 0}));
    CHECK(world.takePostedMessages().empty());
}

// The subscription limits: a full table takes no new subscriber, but still renames one, and a long
// tree name is kept only as far as a tree name could match.
void messageSubscriptionsAreBounded() {
    using ts2::sim::MessageSubscriptions;
    MessageSubscriptions subscriptions;
    for (std::size_t i = 0; i < MessageSubscriptions::kMaxSubscriptions; ++i) {
        CHECK(subscriptions.subscribe(static_cast<std::uint32_t>(i), 1, "CT - Tree"));
    }
    CHECK(!subscriptions.subscribe(0xFFFFFFFF, 1, "CT - Tree"));
    CHECK(!subscriptions.next(0xFFFFFFFF, std::nullopt));
    CHECK(subscriptions.subscribe(0, 1, std::string(1000, 'x')));
    CHECK(subscriptions.treeOf(0, 1)->size() == MessageSubscriptions::kMaxNameLength);
    subscriptions.dropObject(1);
    CHECK(subscriptions.size() == 0 && subscriptions.subscribe(0xFFFFFFFF, 1, "CT - Tree"));
}

void messagesOfOneGroupAreFoundAtOnce() {
    ts2::sim::HashOrdered<int> map;
    map.add(1, 10);
    map.add(194, 20);
    CHECK(map.find(1)->second.second == 10 && map.find(194)->second.second == 20 && map.entries().begin()->second.first == 194);
    map.erase(map.find(194));
    CHECK(map.find(194) == map.entries().end() && map.find(1)->second.second == 10);

    constexpr std::uint32_t kGroups = 49157, kMessages = 60000;
    ts2::sim::MessageSubscriptions subscriptions;
    for (std::uint32_t i = 0; i < kMessages; ++i) {
        CHECK(subscriptions.subscribe(i * kGroups, 1, "CT - Tree"));
    }
    CHECK(subscriptions.size() == kMessages && subscriptions.treeOf(0, 1) != nullptr);
    CHECK(subscriptions.treeOf((kMessages - 1) * kGroups, 1) != nullptr && subscriptions.treeOf(kMessages * kGroups, 1) == nullptr);
    subscriptions.dropObject(1);
    CHECK(subscriptions.size() == 0 && subscriptions.treeOf(0, 1) == nullptr);
}

Instruction manageInventory(std::uint8_t inventory, std::uint8_t op, std::uint8_t byte9,
                            std::uint8_t indexOwner, std::uint16_t indexData,
                            std::uint8_t valueOwner, std::uint16_t valueData) {
    Instruction in;
    in.opcode = 0x0033;
    in.nodeVersion = 2;
    in.trueTarget = T;
    in.falseTarget = F;
    in.operands[0] = inventory;
    in.operands[1] = owner::kLiteral;
    in.operands[2] = 8;  // neighbor 8
    in.operands[4] = op;
    in.operands[9] = byte9;
    in.operands[10] = indexOwner;
    in.operands[11] = static_cast<std::uint8_t>(indexData);
    in.operands[13] = valueOwner;
    in.operands[14] = static_cast<std::uint8_t>(valueData);
    return in;
}

// Each instruction continues with the next on true. The last returns true.
std::vector<Instruction> chained(std::vector<Instruction> instructions) {
    for (std::size_t i = 0; i + 1 < instructions.size(); ++i) {
        instructions[i].trueTarget = static_cast<std::uint16_t>(i + 1);
    }
    return instructions;
}

void tokensTakenOutTakeTheirArchiveAlong() {
    using ts2::sim::InventoryKind;
    MemoryCodeSource code;
    Instruction all = manageInventory(0x03, 0x02, 0, 0, 0, 0, 0);
    all.operands[5] = 7;
    code.add(kObjectGroup, 0x1000, bhav({manageInventory(0x03, 0x01, 0, owner::kLiteral, 2, 0, 0)}));
    code.add(kObjectGroup, 0x1001, bhav({all}));
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {8};
    hood->neighbors[8].guid = 0x1008;
    ts2::sim::World world;
    world.setNeighborhood(hood);
    auto& sim = world.create(kSimGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& tokens = world.inventory(InventoryKind::Neighbor, 8)->singular;
    for (const auto& [guid, archive] : {std::pair{7u, 40u}, {6u, 41u}, {7u, 0u}, {7u, 42u}, {5u, 43u}}) {
        auto token = std::make_shared<ts2::sim::InventoryToken>();
        token->guid = guid;
        token->value2 = archive;
        tokens.push_back(token);
    }
    Vm vm(code, {}, &world);
    using Archives = std::vector<std::pair<std::uint32_t, std::int16_t>>;
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True && tokens.size() == 4);
    CHECK((world.deletedArchives() == Archives{{41, std::int16_t{8}}}));
    CHECK(vm.run(sim, kObjectGroup, 0x1001).outcome == Outcome::True && tokens.size() == 1 && tokens[0]->guid == 5);
    CHECK((world.deletedArchives() == Archives{{41, std::int16_t{8}}, {40, std::int16_t{8}}, {42, std::int16_t{8}}}));
    ts2::sim::InventoryToken shared;
    shared.value2 = 50;
    world.deleteArchiveOf(shared, ts2::sim::InventoryKind::GameWide, 0);
    CHECK(world.deletedArchives().size() == 3);
}

// Manage Inventory 0x10 puts the stack object away: a token of its type with the operand's flags
// value and a new archive id each time. No stack object is false. A token put away with flags 0,
// as the lot transition's vehicle token is, is found again by a search for flags 0.
void manageInventoryPutsTheStackObjectAway() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({manageInventory(0x13, 0x10, 0x0C, 0, 0, 0, 0)}));
    code.add(kObjectGroup, 0x1001, bhav(chained({manageInventory(0x03, 0x10, 0x0C, 0, 0, 0, 0),
                                                 manageInventory(0x03, 0x03, 0x0C, owner::kTemp, 0, 0, 0)})));
    auto record = std::make_shared<ts2::ngbh::Neighborhood>();
    record->neighbors[8];
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->record = record;
    ts2::sim::World world;
    world.setNeighborhood(hood);
    auto& sim = world.create(kSimGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& fridge = world.create(kObjectGroup, typed(kFridgeGuid));
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::False);
    sim.thread.stackObjectId = fridge.id;
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True);
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True);
    const auto& tokens = world.inventory(ts2::sim::InventoryKind::Neighbor, 8)->singular;
    CHECK(tokens.size() == 2 && tokens[0]->guid == kFridgeGuid && tokens[0]->flags == 1);
    CHECK(tokens[0]->value2 != 0 && tokens[1]->value2 != tokens[0]->value2);

    sim.thread.temps[0] = 0;
    CHECK(vm.run(sim, kObjectGroup, 0x1001).outcome == Outcome::True);
    CHECK(tokens.size() == 3 && tokens[2]->flags == 0 && sim.thread.temps[0] == 3);
}

// Manage Inventory 0x12 copies a token to this inventory from a second one, with a copy of the objects
// put away under it. Each copy makes an object of its own that comes back as it was put away.
void manageInventoryCopiesATokenWithItsObjects() {
    using ts2::sim::InventoryKind;
    MemoryCodeSource code;
    Instruction copy = manageInventory(0x01, 0x12, 0x0C, owner::kTemp, 0, owner::kLiteral, 8);
    copy.operands[2] = 10;  // the lot's inventory
    copy.operands[6] = 0x03;
    Instruction counted = copy;
    counted.operands[6] = 0x0B;  // the wrong list for this operation
    Instruction takeOut = manageInventory(0x11, 0x11, 0x0C, owner::kTemp, 0, 0, 0);
    takeOut.operands[2] = 10;
    code.add(kObjectGroup, 0x1000, bhav({manageInventory(0x13, 0x10, 0x0C, 0, 0, 0, 0)}));
    code.add(kObjectGroup, 0x1001, bhav({copy}));
    code.add(kObjectGroup, 0x1002, bhav({counted}));
    code.add(kObjectGroup, 0x1003, bhav({takeOut}));
    code.addObjectType(kObjectGroup, typed(kFridgeGuid));
    auto record = std::make_shared<ts2::ngbh::Neighborhood>();
    record->neighbors[8];
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->record = record;
    hood->lotNeighborhoods[10] = 1;
    ts2::sim::World world;
    world.setNeighborhood(hood);
    auto& sim = world.create(kSimGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& fridge = world.create(kObjectGroup, typed(kFridgeGuid));
    const std::int16_t fridgeId = fridge.id;
    fridge.attributes[0] = 77;
    Vm vm(code, {}, &world);
    sim.thread.stackObjectId = fridgeId;
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True);
    world.find(fridgeId)->attributes[0] = 5;  // later changes aren't in the copy
    sim.thread.temps[0] = 1;
    CHECK(vm.run(sim, kObjectGroup, 0x1002).outcome == Outcome::False);
    CHECK(vm.run(sim, kObjectGroup, 0x1001).outcome == Outcome::True);
    const auto& from = world.inventory(InventoryKind::Neighbor, 8)->singular;
    const auto& to = world.inventory(InventoryKind::Lot, 10)->singular;
    CHECK(from.size() == 1 && to.size() == 1 && to[0]->guid == kFridgeGuid && to[0]->flags == from[0]->flags);
    const std::int16_t place = world.archiveOwner(InventoryKind::Lot, 10);
    const auto* archive = world.findPendingArchive(to[0]->value2, place);
    CHECK(place == -1 && archive != nullptr && archive->copied && archive->state.size() == 1);
    const auto stored = ts2::sim::storedObjects(world, code, to[0]->value2, place);
    CHECK(stored.size() == 1 && stored[0].guid == kFridgeGuid && stored[0].id == fridgeId && stored[0].fromLot && !stored[0].holder);

    CHECK(vm.run(sim, kObjectGroup, 0x1003).outcome == Outcome::True);
    const auto* made = world.find(sim.thread.stackObjectId);
    CHECK(made != nullptr && made->id != fridgeId && made->definition.guid() == kFridgeGuid && made->attributes[0] == 77);

    sim.thread.temps[0] = 2;  // past the tokens
    CHECK(vm.run(sim, kObjectGroup, 0x1001).outcome == Outcome::False && to.size() == 1);
    from[0]->value2 = 5000;  // an archive that is gone
    sim.thread.temps[0] = 1;
    CHECK(vm.run(sim, kObjectGroup, 0x1001).outcome == Outcome::False && to.size() == 1);
}

void storedObjectsKeepTheirLooks() {
    MemoryCodeSource code;
    ts2::archive::Record record;
    const auto archived = [&](std::uint32_t guid, std::int16_t id, std::int16_t container, std::int16_t slot, const std::string& model) {
        ts2::archive::Part part;
        part.state.version = ts2::xobj::kWrittenVersion;
        part.state.tail.emplace();
        part.state.tail->relationshipVersion = 3;
        part.state.data[0x0B] = id;
        part.state.data[0x02] = container;
        part.state.data[0x03] = slot;
        ts2::archive::Object object;
        object.guid = guid;
        object.parts = {part};
        object.scene.object.model = model;
        object.scene.object.materials = {{model, 12, {{model + "_burnt", "state"}}}};
        object.scene.object.blends = {{"pile", "half", 0x3F000000}};
        record.objects.push_back(object);
    };
    archived(0x11, 132, 20, 0, "plate_cres");
    archived(0x22, 159, 132, 1, "food");
    archived(0x33, 160, 161, 0, "loopA");
    archived(0x44, 161, 160, 0, "nullModel");
    ts2::sim::World world;
    CHECK(ts2::sim::storedObjects(world, code, 1000, 0).empty());
    world.setArchiveReader([bytes = ts2::archive::writeRecord(record)](std::uint32_t id, std::int16_t) {
        return id == 1000 ? std::optional(bytes) : std::optional(std::vector<std::uint8_t>{1, 2, 3});
    });
    const auto stored = ts2::sim::storedObjects(world, code, 1000, 0);
    CHECK(stored.size() == 4 && ts2::sim::storedObjects(world, code, 1001, 0).empty() && ts2::sim::storedObjects(world, code, 0, 0).empty());
    CHECK(stored[0].model == "plate" && !stored[0].holder && !stored[0].fromLot);
    CHECK(stored[1].guid == 0x22 && stored[1].holder == 0u && stored[1].slot == 1);
    CHECK(stored[1].materials.size() == 1 && stored[1].materials[0].group == "state" && stored[1].materials[0].material == "food_burnt");
    CHECK(stored[1].shapes.size() == 1 && stored[1].shapes[0].name == "half" && stored[1].shapes[0].weight == 0.5f);
    CHECK(!stored[2].holder && stored[3].holder == 2u && stored[3].model.empty());
}

void storedObjectsKeepTheirNames() {
    ts2::archive::Part part;
    part.state.version = ts2::xobj::kWrittenVersion;
    part.state.tail.emplace();
    part.state.tail->relationshipVersion = 3;
    part.state.attributes = {0, 42};
    ts2::sim::SimObject novel;
    novel.id = 5;
    novel.attributes = {0, 7};
    ts2::sim::setOwnName(novel, "Kite");
    part.values = ts2::sim::storedTables(novel.dataTables);
    ts2::archive::Object object;
    object.guid = 0x11;
    object.parts = {part};
    object.scene.object.model = "book";
    ts2::archive::Record record;
    record.objects = {object};
    ts2::sim::World world;
    world.setArchiveReader([bytes = ts2::archive::writeRecord(record)](std::uint32_t id, std::int16_t) {
        return id == 1000 ? std::optional(bytes) : std::optional(std::vector<std::uint8_t>{1, 2, 3});
    });
    const auto stored = ts2::sim::storedName(world, 1000, 0), broken = ts2::sim::storedName(world, 1001, 0);
    CHECK(stored.own == "Kite" && stored.sim == 42);
    CHECK(broken.own.empty() && broken.sim == 0 && ts2::sim::storedName(world, 0, 0).own.empty());
    CHECK(ts2::sim::ownName(novel.dataTables) == "Kite" && ts2::sim::ownName(ts2::sim::DataTables{}).empty());
}

void paintingsKeepTheirPictureInAnInventory() {
    const std::string name = "painting_0000002a", other = "painting_0000002b";
    ts2::archive::Record record;
    ts2::archive::Part part;
    part.state.version = ts2::xobj::kWrittenVersion;
    part.state.tail.emplace();
    part.state.tail->relationshipVersion = 3;
    ts2::archive::Object object;
    object.guid = 0x11;
    object.parts = {part};
    object.scene.object.model = "canvas";
    object.scene.object.materials = {{"canvas", 12, {{"#0x6f004466!" + name, "painting"}, {"#0x6f004466!" + other, "frame"}}}};
    record.objects.push_back(object);
    for (const std::string& shown : {name, other}) {
        for (const auto& [type, ending] : {std::pair{ts2::archive::kMaterialKey, "_txmt"}, std::pair{ts2::archive::kTextureKey, "_txtr"}}) {
            const auto key = ts2::hash::scenegraphKey(shown + ending);
            record.keys.push_back({type, key.instance, key.instanceHigh});
        }
    }
    const std::vector<ts2::archive::PictureCopy> copies{{ts2::archive::kMaterialCopy, 1, {1, 2}}, {ts2::archive::kTextureCopy, 2, {3, 4, 5}},
                                                        {ts2::archive::kMaterialCopy, 3, {6}}};
    const auto bytes = ts2::archive::writeRecord(record);
    ts2::dbpf::PackageImage empty;
    const std::vector<ts2::sim::ArchiveBytes> written{{1000, bytes, copies}};
    const auto file = ts2::sim::withArchives(ts2::dbpf::writeImage(empty), {}, written, 1000);
    const auto held = [](const std::vector<std::uint8_t>& in) { return ts2::dbpf::readImage(in).resources.size(); };
    CHECK(held(file) == 5);
    const std::vector<ts2::sim::ArchiveBytes> bare{{1000, bytes, {}}};
    CHECK(held(ts2::sim::withArchives(file, {}, bare, 1000)) == 2);
    CHECK(held(ts2::sim::withArchives(file, std::vector<std::uint32_t>{1000}, {}, 1000)) == 1);

    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(0x11));
    ts2::sim::World world;
    Vm vm(code, {}, &world);
    int shown = 0;
    world.setShowLotPicture([&](const ts2::content::LotPicture&) { ++shown; });
    world.setArchiveReader([&](std::uint32_t, std::int16_t) { return std::optional(bytes); });
    world.setArchivePictureReader([&](std::uint32_t, std::int16_t owner) { return owner == 7 ? copies : std::vector<ts2::archive::PictureCopy>{}; });
    const std::vector<std::int16_t> hoods{1, 1, 7, 0}, own{1, 3, 7, 0};
    CHECK(vm.objectFromToken(0x11, 1000, hoods) != 0 && world.lotPictures().empty());
    CHECK(vm.objectFromToken(0x11, 1000, own) != 0 && vm.objectFromToken(0x11, 1000, own) != 0);
    CHECK(shown == 1 && world.lotPictures().size() == 1 && world.lotPictures()[0].name == name);
    CHECK((world.lotPictures()[0].material == std::vector<std::uint8_t>{1, 2}) && (world.lotPictures()[0].texture == std::vector<std::uint8_t>{3, 4, 5}));
    const auto copied = world.copyArchive(1000, 7, 0);
    CHECK(copied && world.findPendingArchive(*copied, 0)->pictures == copies);

    ts2::sim::World kept;
    Vm later(code, {}, &kept);
    kept.setArchiveReader([&](std::uint32_t, std::int16_t) { return std::optional(bytes); });
    kept.setArchivePictureReader([&](std::uint32_t, std::int16_t) { return copies; });
    const auto before = ts2::sim::storedObjects(kept, code, 1000, 7);
    CHECK(before.size() == 1 && before[0].pictures.size() == 1 && !before[0].pictures[0].ofLot);
    kept.setSavedLotPictureReader([&](const std::string& asked) {
        return asked == name ? std::optional(ts2::content::LotPicture{asked, {9}, {9}}) : std::nullopt;
    });
    CHECK(later.objectFromToken(0x11, 1000, own) != 0 && kept.lotPictures().empty());
}

// The copy of an archive the files hold keeps its bytes, under an id of the new owner.
void savedArchivesAreCopiedAsTheyAre() {
    ts2::sim::World world;
    const std::vector<std::uint8_t> bytes{1, 2, 3};
    world.setArchiveReader([&](std::uint32_t id, std::int16_t owner) {
        return id == 1000 && owner == 8 ? std::optional(bytes) : std::nullopt;
    });
    CHECK(!world.copyArchive(1000, 9, 0));
    const auto id = world.copyArchive(1000, 8, 0);
    CHECK(id && world.findPendingArchive(*id, 0) != nullptr && world.findPendingArchive(*id, 0)->record == bytes);
}

void importedInventoriesRunTheirTreeOnceAndAreArchivedAgain() {
    using ts2::sim::InventoryKind;
    constexpr std::uint32_t kPlainGroup = 0x7F000077;
    MemoryCodeSource code;
    auto import = bhav({expr(owner::kMyAttribute, 0, op::kAssign, owner::kParam, 0, T, E)});
    import.name = "import lot";
    code.add(kObjectGroup, 0x1000, import);
    code.addObjectType(kObjectGroup, typed(0x11));
    code.addObjectType(kPlainGroup, typed(0x12));
    const auto archiveOf = [](std::uint32_t guid) {
        ts2::archive::Record record;
        ts2::archive::Part part;
        part.state.version = ts2::xobj::kWrittenVersion;
        part.state.tail.emplace();
        part.state.tail->relationshipVersion = 3;
        part.state.data[0x0B] = 5;
        part.state.attributes.assign(8, 0);
        ts2::archive::Object object;
        object.guid = guid;
        object.parts = {part};
        record.objects.push_back(object);
        return ts2::archive::writeRecord(record);
    };
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {8};
    hood->neighbors[8].guid = 0x51515151;
    ts2::sim::World world;
    world.setNeighborhood(hood);
    world.setArchiveCounterReader([](std::int16_t) { return std::optional<std::uint32_t>(1003); });
    world.setArchiveReader([&](std::uint32_t id, std::int16_t owner) -> std::optional<std::vector<std::uint8_t>> {
        return owner != 8 || id > 1002 ? std::nullopt : std::optional(archiveOf(id == 1001 ? 0x12 : 0x11));
    });
    world.create(kSimGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& tokens = world.inventory(InventoryKind::Neighbor, 8)->singular;
    for (const auto& [archive, flags] : {std::pair{1000u, 1}, {1001u, 1}, {1002u, 5}, {1003u, 1}, {0u, 1}}) {
        tokens.push_back(std::make_shared<ts2::sim::InventoryToken>(
            ts2::sim::InventoryToken{0x11, static_cast<std::uint16_t>(flags), 0, archive, 0, {}}));
    }
    Vm vm(code, {}, &world);
    int runs = 0;
    const std::array<std::int16_t, 4> args{1, 0, 0, 0};
    ts2::sim::runTreeOnInventories(world, code, vm, "import lot", args, [&](const RunResult& r, std::int16_t) { runs += r.outcome == Outcome::True; });
    CHECK(runs == 1);
    CHECK(tokens[0]->value2 == 1004 && tokens[1]->value2 == 1001 && tokens[2]->value2 == 1002 && tokens[3]->value2 == 1003 && tokens[4]->value2 == 0);
    using Archives = std::vector<std::pair<std::uint32_t, std::int16_t>>;
    CHECK((world.deletedArchives() == Archives{{1000, std::int16_t{8}}}));
    const auto* made = world.findPendingArchive(1004, 8);
    CHECK(made != nullptr && made->copied && made->state.size() == 1 && made->state[0].attributes[0] == 1);
    CHECK(world.nextAfter(0, [](const ts2::sim::SimObject& o) { return !o.isPerson(); }) == nullptr);
}

// Counted operation 0x0B adds a token's count to a second inventory, up to 32767, and an operation the
// game doesn't have is false.
void manageInventoryAddsCountsToAnotherInventory() {
    using ts2::sim::InventoryKind;
    MemoryCodeSource code;
    Instruction add = manageInventory(0x0B, 0x0B, 0x0C, owner::kLiteral, 1, owner::kLiteral, 10);
    add.operands[6] = 0x09;  // the lot's counted tokens
    code.add(kObjectGroup, 0x1000, bhav({add}));
    code.add(kObjectGroup, 0x1001, bhav({manageInventory(0x0B, 0x0D, 0x0C, 0, 0, 0, 0)}));
    code.add(kObjectGroup, 0x1002, bhav({manageInventory(0x03, 0x14, 0x0C, 0, 0, 0, 0)}));
    auto record = std::make_shared<ts2::ngbh::Neighborhood>();
    record->neighbors[8];
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->record = record;
    hood->lotNeighborhoods[10] = 1;
    ts2::sim::World world;
    world.setNeighborhood(hood);
    auto& sim = world.create(kSimGroup, typed(0x51515151, ts2::sim::kPersonType));
    world.inventory(InventoryKind::Neighbor, 8)->counted.push_back(
        std::make_shared<ts2::sim::InventoryToken>(ts2::sim::InventoryToken{4242, 2, 0, 0, 0, {20000, 3}}));
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True);
    const auto& to = world.inventory(InventoryKind::Lot, 10)->counted;
    CHECK(to.size() == 1 && to[0]->guid == 4242 && to[0]->properties[0] == 20000 && to[0]->properties[1] == 3);
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True && to.size() == 1 && to[0]->properties[0] == 0x7FFF);
    CHECK(vm.run(sim, kObjectGroup, 0x1001).outcome == Outcome::False);
    CHECK(vm.run(sim, kObjectGroup, 0x1002).outcome == Outcome::False);
}

// Sims don't gossip with the death memories the game ships without an owner: copied into the Temporary
// Token, one has no flags, so the scripts pass it by. One with an owner and one shown in the Memories
// panel keep theirs, and the inventory's own token doesn't change.
void ownerlessDeathMemoriesAreNoGossip() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav(chained({manageInventory(0x03, 0x06, 0x0C, owner::kTemp, 0, 0, 0),
                                                 manageInventory(0x03, 0x09, 0x0C, 0, 0, 0, 0)})));
    auto record = std::make_shared<ts2::ngbh::Neighborhood>();
    record->neighbors[8];
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->record = record;
    ts2::sim::World world;
    world.setNeighborhood(hood);
    auto& sim = world.create(kSimGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& tokens = world.inventory(ts2::sim::InventoryKind::Neighbor, 8)->singular;
    const auto add = [&](std::uint32_t guid, std::uint16_t flags, std::int16_t owner) {
        tokens.push_back(std::make_shared<ts2::sim::InventoryToken>(
            ts2::sim::InventoryToken{guid, flags, 0, 0, 0, {4, 1997, 6, 16, owner, 1, 2, -100, -100, 0, -100, 6, 309}}));
    };
    add(0x0C8CB8A4, 2, 0);
    add(0x4DBF998E, 2, 0);
    add(0x0C8CB8A4, 2, 8);
    add(0x0C8CB8A4, 3, 0);
    add(0x12345678, 2, 0);
    Vm vm(code, {}, &world);
    const auto flagsSeen = [&](std::int16_t index) {
        sim.thread.temps[0] = index;
        CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True);
        return sim.tokenSource.flags;
    };
    CHECK(flagsSeen(1) == 0 && flagsSeen(2) == 0);
    CHECK(flagsSeen(3) == 2 && flagsSeen(4) == 3 && flagsSeen(5) == 2);
    CHECK(tokens[0]->flags == 2 && tokens[1]->flags == 2 && tokens[0]->properties.size() == 13);
}

// A grave sent to a lot is listed under the neighborhood that lot is in, whatever the script says. A lot
// no neighborhood places, such as -1 for a grave in an inventory, keeps the script's value.
void gravesAreListedUnderTheirLotsNeighborhood() {
    constexpr std::uint32_t kGrave = 0xCF6FF511;
    MemoryCodeSource code;
    std::vector<Instruction> pushes;
    for (std::uint16_t i = 0; i < 6; ++i) {
        pushes.push_back(manageInventory(0x03, 0x04, 0x0C, owner::kLiteral, 1, owner::kTemp, i));
    }
    code.add(kObjectGroup, 0x1000, bhav(chained(pushes)));
    auto record = std::make_shared<ts2::ngbh::Neighborhood>();
    record->neighbors[8];
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->record = record;
    hood->lotNeighborhoods = {{4, 1}, {31, 7}};
    ts2::sim::World world;
    world.setNeighborhood(hood);
    auto& sim = world.create(kSimGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& tokens = world.inventory(ts2::sim::InventoryKind::Neighbor, 8)->singular;
    Vm vm(code, {}, &world);
    const auto listed = [&](std::uint32_t guid, std::int16_t lot) {
        tokens.assign(1, std::make_shared<ts2::sim::InventoryToken>(ts2::sim::InventoryToken{guid, 0, 0, 0, 0, {}}));
        const std::array<std::int16_t, 6> values{lot, 309, 3, 1, 1, 12};
        std::copy(values.begin(), values.end(), sim.thread.temps.begin());
        CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True);
        return tokens[0]->properties;
    };
    using Properties = std::vector<std::int16_t>;
    CHECK((listed(kGrave, 31) == Properties{31, 309, 3, 1, 7, 12}));
    CHECK((listed(kGrave, 4) == Properties{4, 309, 3, 1, 1, 12}));
    CHECK((listed(kGrave, -1) == Properties{-1, 309, 3, 1, 1, 12}));
    CHECK((listed(kFridgeGuid, 31) == Properties{31, 309, 3, 1, 1, 12}));
}

// Objects that come back from an archive get new ids, and one's new id may be another's old one. A
// script that keeps ids hears of every change, so it ends with the new id, or 0 for an object that
// wasn't in the archive.
void restoredObjectsAreToldOfNewIds() {
    MemoryCodeSource code;
    auto change = bhav({expr(owner::kMyAttribute, 0, op::kEquals, owner::kParam, 0, 1, 2),
                        expr(owner::kMyAttribute, 0, op::kAssign, owner::kParam, 1, 2, E),
                        expr(owner::kMyAttribute, 1, op::kEquals, owner::kParam, 0, 3, T),
                        expr(owner::kMyAttribute, 1, op::kAssign, owner::kParam, 1, T, E)});
    change.name = "CT - Handle Object ID Change";
    code.add(kObjectGroup, 0x1000, change);
    code.addObjectType(kObjectGroup, typed(kFridgeGuid));
    ts2::archive::Record record;
    const auto archived = [&](std::int16_t id, std::int16_t kept, std::int16_t container) {
        ts2::archive::Part part;
        part.state.version = ts2::xobj::kWrittenVersion;
        part.state.tail.emplace();
        part.state.tail->relationshipVersion = 3;
        part.state.data[0x0B] = id;
        part.state.data[0x5A] = container;
        part.state.attributes = {kept, container, 0, 0, 0, 0, 0, 0};
        ts2::archive::Object object;
        object.guid = kFridgeGuid;
        object.parts = {part};
        object.scene.object.materials = {{"fridge", 12, {{"fridge_burnt", "state"}}}};
        object.scene.object.blends = {{"pile", "half", 0x3F000000}};
        record.objects.push_back(object);
    };
    archived(2, 1, 40);
    archived(1, 2, 0);
    ts2::sim::World world;
    world.setArchiveReader([bytes = ts2::archive::writeRecord(record)](std::uint32_t, std::int16_t) { return std::optional(bytes); });
    Vm vm(code, {}, &world);
    CHECK(vm.objectFromToken(kFridgeGuid, 1000, {}) == 1);
    CHECK(world.find(1)->attributes[0] == 2 && world.find(2)->attributes[0] == 1);
    CHECK(world.find(1)->attributes[1] == 0 && world.find(1)->data[0x5A] == 0);
    const auto& changes = world.find(2)->materialChanges;
    CHECK(changes.size() == 1 && changes[0].group == "state" && changes[0].material == "fridge_burnt");
    CHECK(world.find(2)->storedShapes.size() == 1 && world.find(2)->storedShapes[0].weight == 0.5f);
}

// Manage Inventory 0x11 takes the object of the token at the index out and makes it the stack
// object: a token without an object archive gives a new object of its type. A type that isn't
// known and an index past the tokens are false.
void manageInventoryTakesAnObjectOut() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({manageInventory(0x13, 0x11, 0x0C, owner::kTemp, 0, 0, 0)}));
    code.addObjectType(kObjectGroup, typed(kFridgeGuid));
    auto record = std::make_shared<ts2::ngbh::Neighborhood>();
    record->neighbors[8];
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->record = record;
    ts2::sim::World world;
    world.setNeighborhood(hood);
    auto& sim = world.create(kSimGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& tokens = world.inventory(ts2::sim::InventoryKind::Neighbor, 8)->singular;
    tokens.push_back(std::make_shared<ts2::sim::InventoryToken>(ts2::sim::InventoryToken{kFridgeGuid, 1, 0, 0, 0, {}}));
    tokens.push_back(std::make_shared<ts2::sim::InventoryToken>(ts2::sim::InventoryToken{0x0BADBEEF, 1, 0, 0, 0, {}}));
    Vm vm(code, {}, &world);
    const std::size_t before = world.size();
    sim.thread.temps[0] = 1;
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True);
    CHECK(world.size() == before + 1 && tokens.size() == 2);
    const auto* made = world.find(sim.thread.stackObjectId);
    CHECK(made != nullptr && made->definition.guid() == kFridgeGuid);
    sim.thread.temps[0] = 2;
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::False);
    sim.thread.temps[0] = 3;
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::False);
}

// A shop puts the object on its shelf into the customer's bag and takes it out again while the object
// stays where it is. What comes out is a new object, and deleting that leaves the one on the shelf.
// An object that did leave the lot comes back itself.
void takingOutWhatStaysOnTheLotMakesACopy() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({manageInventory(0x13, 0x10, 0x0C, 0, 0, 0, 0)}));
    code.add(kObjectGroup, 0x1001, bhav({manageInventory(0x13, 0x11, 0x0C, owner::kTemp, 0, 0, 0)}));
    code.addObjectType(kObjectGroup, typed(kFridgeGuid));
    auto record = std::make_shared<ts2::ngbh::Neighborhood>();
    record->neighbors[8];
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->record = record;
    ts2::sim::World world;
    world.setNeighborhood(hood);
    auto& sim = world.create(kSimGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& shelf = world.create(kObjectGroup, typed(kFridgeGuid));
    const auto& tokens = world.inventory(ts2::sim::InventoryKind::Neighbor, 8)->singular;
    Vm vm(code, {}, &world);
    const auto putAwayAndTakeOut = [&](bool leaves) {
        sim.thread.stackObjectId = shelf.id;
        CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True);
        if (leaves) {
            world.remove(shelf);
        }
        sim.thread.temps[0] = static_cast<std::int16_t>(tokens.size());
        CHECK(vm.run(sim, kObjectGroup, 0x1001).outcome == Outcome::True);
        return world.find(sim.thread.stackObjectId);
    };
    ts2::sim::SimObject* bought = putAwayAndTakeOut(false);
    CHECK(bought != nullptr && bought != &shelf && bought->definition.guid() == kFridgeGuid);
    if (bought != nullptr) {
        world.remove(*bought);
    }
    CHECK(!shelf.removed);
    CHECK(putAwayAndTakeOut(true) == &shelf && !shelf.removed);
}

// Manage Inventory works on the saved inventories: singular tokens by GUID (0: the stack object's)
// and flags, their properties, and counted tokens per GUID and kind.
void manageInventoryChangesTokens() {
    constexpr std::uint8_t kNeighborVisible = 0x13;  // neighbor inventory, flags value 1 (visible)
    constexpr std::uint8_t kNeighborCounted = 0x0B;
    MemoryCodeSource code;
    // add a visible fridge token, find it into temp 0, push 42 onto it, read it back into temp 1
    Instruction read = manageInventory(kNeighborVisible, 15, 0x0C, owner::kLiteral, 1, owner::kTemp, 1);
    read.operands[6] = owner::kTemp;
    read.operands[7] = 0;
    code.add(kObjectGroup, 0x1000, bhav(chained({
        manageInventory(kNeighborVisible, 0, 0x0C, 0, 0, 0, 0),
        manageInventory(kNeighborVisible, 3, 0x0C, owner::kTemp, 0, 0, 0),
        manageInventory(kNeighborVisible, 4, 0x0C, owner::kTemp, 0, owner::kLiteral, 42),
        read,
        manageInventory(kNeighborVisible, 10, 0x0C, 0, 0, owner::kTemp, 2),
    })));
    // counted: add 3 twice of kind 5, remove 2, find it (count into temp 3, position into temp 4)
    code.add(kObjectGroup, 0x1001, bhav(chained({
        manageInventory(kNeighborCounted, 0, 5, 0, 0, owner::kLiteral, 3),
        manageInventory(kNeighborCounted, 0, 5, 0, 0, owner::kLiteral, 3),
        manageInventory(kNeighborCounted, 2, 5, 0, 0, owner::kLiteral, 2),
        manageInventory(kNeighborCounted, 6, 5, owner::kTemp, 4, owner::kTemp, 3),
        manageInventory(kNeighborCounted, 9, 5, owner::kTemp, 5, owner::kTemp, 6),
    })));
    // A missing token is false. A neighbor without an inventory gets an empty one, and so does a lot
    // the neighborhood places. Any other lot has none.
    Instruction missing = manageInventory(kNeighborVisible, 4, 0x0C, owner::kLiteral, 9, owner::kLiteral, 1);
    Instruction otherNeighbor = manageInventory(kNeighborVisible, 10, 0x0C, 0, 0, owner::kTemp, 2);
    otherNeighbor.operands[2] = 9;
    code.add(kObjectGroup, 0x1002, bhav({missing}));
    code.add(kObjectGroup, 0x1003, bhav({otherNeighbor}));
    Instruction otherLot = otherNeighbor;
    otherLot.operands[0] = 0x11;  // lot inventory
    code.add(kObjectGroup, 0x1005, bhav({otherLot}));
    Instruction placedLot = otherLot;
    placedLot.operands[2] = 12;
    code.add(kObjectGroup, 0x1006, bhav({placedLot}));
    // finding again from the last position goes on past it
    code.add(kObjectGroup, 0x1004, bhav({manageInventory(kNeighborVisible, 3, 0x0C, owner::kTemp, 0, 0, 0)}));

    auto record = std::make_shared<ts2::ngbh::Neighborhood>();
    ts2::xobj::Token saved;
    saved.guid = 4242;
    record->neighbors[8].singular = {saved};
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->record = record;
    hood->lotNeighborhoods = {{12, 1}};
    ts2::sim::World world;
    world.setNeighborhood(hood);
    auto& sim = world.create(kSimGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& fridge = world.create(kObjectGroup, typed(kFridgeGuid));
    sim.thread.stackObjectId = fridge.id;
    Vm vm(code, {}, &world);

    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True);
    const auto& t = sim.thread.temps;
    CHECK(t[0] == 2 && t[1] == 42 && t[2] == 2);
    const auto* inventory = world.inventory(ts2::sim::InventoryKind::Neighbor, 8);
    CHECK(inventory->singular[1]->guid == kFridgeGuid && inventory->singular[1]->flags == 1);
    sim.thread.temps[5] = 0;
    CHECK(vm.run(sim, kObjectGroup, 0x1001).outcome == Outcome::True && t[3] == 4 && t[4] == 1);
    // the next counted token of kind 5 after position 0: position 1, the fridge's GUID in temps 6-7
    CHECK(t[5] == 1 && static_cast<std::uint16_t>(t[6]) == (kFridgeGuid & 0xFFFF) &&
          static_cast<std::uint16_t>(t[7]) == (kFridgeGuid >> 16));
    CHECK(inventory->counted.size() == 1 && inventory->counted[0]->properties == std::vector<std::int16_t>({4, 5}));
    CHECK(vm.run(sim, kObjectGroup, 0x1002).outcome == Outcome::False);
    sim.thread.temps[2] = 7;
    CHECK(vm.run(sim, kObjectGroup, 0x1003).outcome == Outcome::True && t[2] == 0);
    CHECK(world.inventory(ts2::sim::InventoryKind::Neighbor, 9) != nullptr);
    CHECK(vm.run(sim, kObjectGroup, 0x1005).outcome == Outcome::Error);
    sim.thread.temps[2] = 7;
    CHECK(vm.run(sim, kObjectGroup, 0x1006).outcome == Outcome::True && t[2] == 0);
    CHECK(world.inventory(ts2::sim::InventoryKind::Lot, 12) != nullptr);
    sim.thread.temps[0] = 2;
    CHECK(vm.run(sim, kObjectGroup, 0x1004).outcome == Outcome::False);
}

// Data owner 0x27 (Temporary Token) is the object's token reference that a copy into its token
// sets: kind, id, counted, index from 0, GUID halves, flags and property count. Changed flags are
// what a copy back into the inventory gets. Fields 8 and 9 are not values, and past 9 is an error.
void temporaryTokenReadsTheTokenReference() {
    constexpr std::uint8_t kNeighborVisible = 0x13;
    constexpr std::uint8_t kToken = 0x27;
    using ts2::sim::op::kAssign;
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav(chained({
        manageInventory(kNeighborVisible, 6, 0x0C, owner::kLiteral, 1, 0, 0),
        expr(owner::kTemp, 0, kAssign, kToken, 0, 0, 0),
        expr(owner::kTemp, 1, kAssign, kToken, 1, 0, 0),
        expr(owner::kTemp, 2, kAssign, kToken, 3, 0, 0),
        expr(owner::kTemp, 3, kAssign, kToken, 4, 0, 0),
        expr(owner::kTemp, 4, kAssign, kToken, 7, 0, 0),
        expr(kToken, 6, ts2::sim::op::kClearFlag, owner::kLiteral, 1, 0, 0),
        expr(owner::kTemp, 5, kAssign, kToken, 6, 0, 0),
        manageInventory(kNeighborVisible, 11, 0x0C, 0, 0, 0, 0),
    })));
    code.add(kObjectGroup, 0x1001, bhav({expr(owner::kTemp, 0, kAssign, kToken, 8, T, F)}));
    code.add(kObjectGroup, 0x1002, bhav({expr(owner::kTemp, 0, kAssign, kToken, 10, T, F)}));

    auto record = std::make_shared<ts2::ngbh::Neighborhood>();
    ts2::xobj::Token saved;
    saved.guid = 4242;
    saved.flags = 1;
    saved.properties = {7, 8, 9};
    record->neighbors[8].singular = {saved};
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->record = record;
    ts2::sim::World world;
    world.setNeighborhood(hood);
    auto& fridge = world.create(kObjectGroup, typed(kFridgeGuid));
    Vm vm(code, {}, &world);

    CHECK(vm.run(fridge, kObjectGroup, 0x1000).outcome == Outcome::True);
    const auto& t = fridge.thread.temps;
    CHECK(t[0] == 3 && t[1] == 8 && t[2] == 0 && t[3] == 4242 && t[4] == 3 && t[5] == 0);
    const auto& tokens = world.inventory(ts2::sim::InventoryKind::Neighbor, 8)->singular;
    CHECK(tokens.size() == 2 && tokens[1]->guid == 4242 && tokens[1]->flags == 0);
    CHECK(vm.run(fridge, kObjectGroup, 0x1001).outcome == Outcome::Unsupported);
    CHECK(vm.run(fridge, kObjectGroup, 0x1002).outcome == Outcome::Error);
}

// Saved data tables: a version, the tables (id, name, key-value pairs), each value a type byte
// and the value. A neighbor's saved tables are what NeighborDataTable reads.
void savedDataTablesAreRead() {
    const std::vector<std::uint8_t> record = {
        1, 0, 0, 0,  1, 0, 0, 0,                    // version 1, one table
        5, 0, 0, 0,  4, 0, 0, 0, 'B', 'F', 'F', 'L',  // id 5, "BFFL"
        2, 0, 0, 0,                                 // two values
        1, 25, 0, 0, 0,                             // int 25 ->
        5, 2, 0, 0, 0,                              // a table of two:
        1, 1, 0, 0, 0,  0, 0x00, 0x00, 0x80, 0x3F,   //   1 -> 1.0
        1, 2, 0, 0, 0,  0, 0x00, 0x00, 0x40, 0x42,   //   2 -> 48.0
        4, 2, 0, 0, 0, 'h', 'i',                    // "hi" ->
        3, 1, 0, 0, 0,                              // true
    };
    const auto saved = ts2::datatables::parse(record);
    CHECK(saved.version == 1 && saved.tables.size() == 1 && saved.tables[0].name == "BFFL" && saved.extraBytes == 0);
    CHECK(ts2::datatables::write(saved) == record);
    bool threw = false;
    try {
        auto bad = record;
        bad[24] = 9;  // an unknown value type
        ts2::datatables::parse(bad);
    } catch (const std::exception&) {
        threw = true;
    }
    CHECK(threw);
    // Tables nested 32 deep, each claiming the largest count, in a small resource: refused as too
    // short without allocating for the claimed pairs.
    std::vector<std::uint8_t> nested = {1, 0, 0, 0, 1, 0, 0, 0, 5, 0, 0, 0, 0, 0, 0, 0};
    for (int level = 0; level < 32; ++level) {
        nested.insert(nested.end(), {0xA0, 0x86, 0x01, 0x00});  // 100000 pairs
        nested.push_back(5);  // whose first key is another table
    }
    nested.resize(nested.size() + 1000000, 0);
    threw = false;
    try {
        ts2::datatables::parse(nested);
    } catch (const std::exception&) {
        threw = true;
    }
    CHECK(threw);

    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Read", R"(
        local t = NeighborDataTable.new(8)
        local friends = t:getTableValue(5, 25)
        SetTemp(0, friends[2])
        SetScriptReturnValue(t:getTableName(5) == "BFFL" and t:getTableValue(5, "hi") == true)
    )")});
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Read"});
    Instruction in = luaScriptCall(1);
    code.add(kObjectGroup, 0x1000, bhav({in}));
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {8};
    hood->neighbors[8].guid = 0x0D000008;
    hood->dataTables[8] = ts2::sim::toDataTables(saved);
    ts2::sim::World world;
    world.setScripts(runtime);
    world.setNeighborhood(hood);
    auto& object = world.create(kObjectGroup, typed(kFridgeGuid));
    Vm vm(code, {}, &world);
    CHECK(vm.run(object, 0x1000).outcome == Outcome::True && object.thread.temps[0] == 48);
}

// Inventories come from the saved neighborhood. Scripts list, count, add and change tokens. Token
// lists keep each token's position in the whole list as its key.
void inventoryScriptsUseSavedTokens() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Tokens", R"(
        local inv = Inventory.new(Inventory.kTypeNeighbor, 8)
        inv:addToken(1000, 5, 6)
        inv:addTokenWithCategory(2000, 3, {7})
        local plain = inv:getTokens()
        local byCategory = inv:getSingularTokensByCategory(3)
        local counted = inv:getCountedTokens()
        local found = inv:findToken(4242) ~= nil and inv:findToken(9999) == nil and
                      inv:findToken(1000, 0) ~= nil and inv:findToken(1000, 1) == nil
        SetTemp(0, inv:countTokens() * 10 + table.getn(plain))
        SetTemp(1, byCategory[3]:getProperty(1))
        SetTemp(2, counted[1]:getProperty(1))
        local added = inv:getTokenAtIndex(2)
        local ok, last = added:popProperty()
        SetTemp(3, last * 10 + added:countProperties())
        added:setFlag(InventoryToken.kFlagMarkedForDeletion)
        inv:removeTokensMarkedForDeletion()
        SetTemp(4, inv:countTokens())
        SetTemp(5, inv:countTokensByGUID(4242))
        plain[1]:setFlag(1)
        SetTemp(6, inv:countTokensByGUID(4242) * 10 + inv:countTokensByGUID(4242, -1))
        SetScriptReturnValue(found and ok and added:getGUID() == 1000 and added:testFlag(4) and
                             inv:getTokenAtIndex(9) == nil and plain[1]:getGUID() == 4242)
    )"), compileScript("BadKind", "Inventory.new(7, 0)"),
           compileScript("NoInventory", "Inventory.new(Inventory.kTypeLot, 99)"),
           compileScript("NewToken", "InventoryToken.new()"),
           compileScript("BadProperty", "Inventory.new(3, 8):getTokenAtIndex(1):getProperty(9)"),
           compileScript("WrongSelf", "Inventory.countTokens(Inventory.new(Inventory.kTypeNeighbor, 8):getTokenAtIndex(1))"),
           compileScript("EarlyGc", R"(
               local token = Inventory.new(Inventory.kTypeNeighbor, 8):getTokenAtIndex(1)
               local gc = getmetatable(token).__gc
               gc(token)
               gc(token)
               gc()
               token:getGUID()
           )"),
           compileScript("GcOnOther", R"(
               local inv = Inventory.new(Inventory.kTypeNeighbor, 8)
               local meta = getmetatable(inv:getTokenAtIndex(1))
               meta.__gc(inv)
               meta.__index.getGUID(inv)
           )")});
    CHECK(runtime->problems.empty());

    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Tokens", "BadKind", "NoInventory", "NewToken", "BadProperty", "WrongSelf",
                                                     "EarlyGc", "GcOnOther"});
    Instruction in;
    in.opcode = 0x007E;
    in.operands[4] = 0x01;
    in.trueTarget = T;
    in.falseTarget = F;
    in.operands[0] = 0x30;
    in.operands[1] = 0x01;
    for (std::uint8_t i = 1; i <= 8; ++i) {
        in.operands[2] = i;
        code.add(kObjectGroup, static_cast<std::uint16_t>(0x0FFF + i), bhav({in}));
    }

    auto record = std::make_shared<ts2::ngbh::Neighborhood>();
    ts2::xobj::Token saved;
    saved.guid = 4242;
    saved.properties = {1};
    ts2::xobj::Token counted;
    counted.guid = 77;
    counted.properties = {12, 0};
    record->neighbors[8].singular = {saved};
    record->neighbors[8].counted = {counted};
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->record = record;
    ts2::sim::World world;
    world.setScripts(runtime);
    world.setNeighborhood(hood);
    auto& object = world.create(kObjectGroup, typed(kFridgeGuid));
    Vm vm(code, {}, &world);

    CHECK(vm.run(object, 0x1000).outcome == Outcome::True);
    const auto& t = object.thread.temps;
    CHECK(t[0] == 32 && t[1] == 7 && t[2] == 12 && t[3] == 61 && t[4] == 2 && t[5] == 1 && t[6] == 1);
    CHECK(world.inventory(ts2::sim::InventoryKind::Neighbor, 8)->singular.size() == 2);
    CHECK(record->neighbors[8].singular.size() == 1);  // the saved record is left as it was
    // A token passed as an inventory's self is refused, not read as one.
    for (std::uint16_t tree = 0x1001; tree <= 0x1005; ++tree) {
        CHECK(scriptRaisesError(world, [&] { return vm.run(object, tree); }));
    }
    // Scripts can't reach the token finalizer to call it themselves: getmetatable gives the class name.
    CHECK(vm.run(object, 0x1006).outcome == Outcome::Unsupported);
    CHECK(vm.run(object, 0x1007).outcome == Outcome::Unsupported);
}

// Loading a neighborhood keeps neighbors whose Sim is a person (OBJD type 2) or family-tree-only
// (0x11). Others, an unknown or zero GUID included, go with their relationships and family ties.
void neighborhoodLoadDropsNeighborsWithoutASim() {
    const auto pair = [](std::int16_t from, std::int16_t to) { return std::pair{from, to}; };
    constexpr std::uint32_t kPerson = 0x11110001, kTreeOnly = 0x11110002, kChair = 0x11110003;
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(kPerson, ts2::sim::kPersonType));
    code.addObjectType(kObjectGroup, typed(kTreeOnly, 0x11));
    code.addObjectType(kObjectGroup, typed(kChair));
    ts2::content::Neighborhood loaded;
    loaded.neighborIds = {1, 2, 3, 4, 5};
    loaded.neighbors[1].guid = kPerson;
    loaded.neighbors[2].guid = kTreeOnly;
    loaded.neighbors[3].guid = 0x759390DF;  // no OBJD anywhere
    loaded.neighbors[4].guid = 0;
    loaded.neighbors[5].guid = kChair;
    loaded.relationships[pair(1, 3)] = {10};
    loaded.relationships[pair(3, 1)] = {20};
    loaded.relationships[pair(1, 2)] = {30};
    loaded.familyTies[1] = {};
    loaded.familyTies[3] = {};
    const auto hood = ts2::sim::savedNeighborhood(loaded, code);
    CHECK((hood->neighborIds == std::set<std::int16_t>{1, 2}));
    CHECK(hood->neighbors.size() == 2 && hood->relationships.size() == 1 && hood->relationships.contains(pair(1, 2)));
    CHECK(hood->familyTies.size() == 1 && hood->familyTies.contains(1));
}

// NeighborhoodManager answers from the Neighborhoods folder's neighborhoods: validity, type names,
// the current neighborhood's type, the season of a quadrant (-1 for an unknown neighborhood), how
// many of the current neighborhood's sub-neighborhoods have a type, and the ids of them all.
void neighborhoodManagerReadsNeighborhoods() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Hoods", R"(
        local nm = NeighborhoodManager.new()
        SetTemp(0, nm:getSeasonOfQuadrant(27, 0))
        SetTemp(1, nm:getSeasonOfQuadrant(27, 3))
        SetTemp(2, nm:getSeasonOfQuadrant(99, 0))
        SetTemp(3, nm:getNumNeighborhoodsOfType("university"))
        SetTemp(4, nm:getNumNeighborhoodsOfType("suburb"))
        SetTemp(5, nm:getNumNeighborhoodsOfType("downtown"))
        SetTemp(6, nm:getNumNeighborhoodsOfType("anything"))
        SetTemp(7, nm:getNumNeighborhoodsOfType("suburb", 6))
        SetScriptReturnValue(nm:isValidNeighborhood(2) and not nm:isValidNeighborhood(99) and
            nm:getNeighborhoodType(27) == "university" and nm:getNeighborhoodType(99) == "unknown" and
            nm:getCurrentNeighborhoodType() == "primary")
    )"), compileScript("BadQuadrant", "NeighborhoodManager.new():getSeasonOfQuadrant(2, 4)"),
          compileScript("Ids", R"(
        local ids = NeighborhoodManager.new():getNeighborhoodIds()
        SetScriptReturnValue(table.getn(ids) == 4 and ids[1] == 2 and ids[2] == 12 and ids[3] == 13 and ids[4] == 27)
    )")});
    CHECK(runtime->problems.empty());
    ts2::content::Neighborhood loaded;
    loaded.identity = ts2::nhoodid::NeighborhoodId{};
    loaded.identity->id = 2;
    loaded.identity->type = 1;
    loaded.identity->prefix = "N002";
    ts2::nhoodid::NeighborhoodId university;
    university.id = 27;
    university.type = 2;
    university.prefix = "N002";
    university.subPrefix = "U001";
    university.seasons = {3, 0, 2, 3};
    ts2::nhoodid::NeighborhoodId suburb = university, otherSuburb = university, elsewhere = university;
    suburb.id = 12;
    suburb.type = 4;
    suburb.pack = 6;
    otherSuburb.id = 13;
    otherSuburb.type = 4;
    otherSuburb.pack = 7;
    otherSuburb.subPrefix.clear();
    elsewhere.id = 9;
    elsewhere.prefix = "N001";
    ts2::sim::World world;
    MemoryCodeSource noCode;
    world.setNeighborhood(ts2::sim::savedNeighborhood(loaded, noCode, {university, suburb, otherSuburb, elsewhere}));
    std::array<std::int16_t, 8> temps{};
    ts2::sim::ScriptCall call;
    call.world = &world;
    call.temps = &temps;
    CHECK(runtime->run("Hoods", call) && call.returnValue);
    CHECK(temps[0] == 3 && temps[1] == 3 && temps[2] == -1);
    // Only the current neighborhood's sub-neighborhoods count, not itself or another's.
    CHECK(temps[3] == 1 && temps[4] == 2 && temps[5] == 0 && temps[6] == 3 && temps[7] == 1);
    ts2::sim::ScriptCall bad;
    bad.world = &world;
    CHECK(!runtime->run("BadQuadrant", bad) && !bad.unsupported.empty());
    // The ids: the main neighborhood first (here added after the others, so it takes the head and
    // the first sub-neighborhood goes last), then the rest of its prefix in their order.
    ts2::sim::ScriptCall ids;
    ids.world = &world;
    CHECK(runtime->run("Ids", ids) && ids.returnValue);
}

// A module replacing the globals' metatable can't make the runtime's own lookups raise errors
// outside a protected call (which would end the process) or loop.
void scriptGlobalsAreLookedUpRaw() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({compileScript("Hostile", R"(
        setmetatable(_G, {__index = function() error("read") end, __newindex = function() error("write") end})
    )")}, {compileScript("Plain", "local x = 1")});
    CHECK(runtime->problems.empty());
    CHECK(runtime->hasScript("Plain") && !runtime->hasScript("Missing"));
    ts2::sim::ScriptCall call;
    CHECK(runtime->run("Plain", call) && !runtime->run("Missing", call));
}

// Running out of script memory inside an engine function (here while it builds a table) is Lua's
// own memory error, which unwinds the function like an exception. The runtime goes on working.
void scriptMemoryRunsOutInsideFunctions() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Fill", R"(
        local t = ObjectDataTable.new(1)
        t:newTable(5, "Big")
        local value = {}
        for k = 1, 64 do value[k] = k end
        t:setTableValue(5, 1, value)
        local keep = {}
        for i = 1, 1000000 do keep[i] = t:getTableValue(5, 1) end
    )"), compileScript("After", "local s = {} for i = 1, 1000 do s[i] = {i} end SetScriptReturnValue(table.getn(s) == 1000)")});
    CHECK(runtime->problems.empty());
    ts2::sim::World world;
    world.setScripts(runtime);
    world.create(kObjectGroup, typed(kFridgeGuid));
    ts2::sim::ScriptCall fill;
    fill.world = &world;
    CHECK(!runtime->run("Fill", fill) && fill.luaError.find("not enough memory") != std::string::npos);
    ts2::sim::ScriptCall after;
    after.world = &world;
    CHECK(runtime->run("After", after) && after.returnValue);
}

// Data tables keep keyed values per object or neighbor: keys and setTableValueAsInt values are
// whole numbers, setTableValue values single-precision. A missing table or key reads as nil, and
// writing to a missing table is error 0x9B.
void dataTableScriptsKeepValues() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Tables", R"(
        local t = ObjectDataTable.new(1)
        t:newTable(5, "Scores")
        t:newTable(2, "Other")
        t:setTableValue(5, 2.7, 1.5)
        t:setTableValueAsInt(5, "count", 3.9)
        t:setTableValue(5, "nested", {[1.8] = 2, flag = true})
        local nested = t:getTableValue(5, "nested")
        local ids = t:getTableIds()
        SetTemp(0, t:getTableValue(5, "count"))
        SetTemp(1, t:getTableValue(5, 2) * 2)
        SetTemp(2, table.getn(t:getTableKeys(5)) * 10 + table.getn(ids))
        SetTemp(3, ids[1] * 10 + ids[2])
        SetTemp(4, nested[1])
        t:removeTableValue(5, 2)
        local n = NeighborDataTable.new(8)
        n:newTable(1, "Visits")
        n:setTableValueAsInt(1, 1, 4)
        SetTemp(5, nDataTable.GetNeighborTableValue(8, 1, 1) + nDataTable.GetObjectTableValue(1, 5, "count"))
        SetScriptReturnValue(t:getTableName(5) == "Scores" and t:getTableValue(6, 1) == nil and
                             t:getTableValue(5, "none") == nil and not t:hasTable(6) and t:hasTable(2) and
                             not t:hasTableValue(5, 2) and nested.flag == true and t:removeTable(2) and
                             not t:removeTable(2))
    )"), compileScript("Twice", "local t = ObjectDataTable.new(1) t:newTable(5, 'Again')"),
           compileScript("NoTable", "ObjectDataTable.new(1):setTableValue(7, 1, 1)"),
           compileScript("BadValue", "ObjectDataTable.new(1):setTableValue(5, 1, nil)"),
           compileScript("NoNeighbor", "NeighborDataTable.new(9)"),
           // Tables nested deeper than saved tables may be, and a table holding itself, stop the script.
           compileScript("Deep", "local t = {} for i = 1, 100 do t = {t} end ObjectDataTable.new(1):setTableValue(5, 1, t)"),
           compileScript("Loop", "local t = {} t[1] = t ObjectDataTable.new(1):setTableFromCopy(5, t)")});
    CHECK(runtime->problems.empty());

    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Tables", "Twice", "NoTable", "BadValue", "NoNeighbor", "Deep", "Loop"});
    Instruction in;
    in.opcode = 0x007E;
    in.operands[4] = 0x01;
    in.trueTarget = T;
    in.falseTarget = F;
    in.operands[0] = 0x30;
    in.operands[1] = 0x01;
    for (std::uint8_t i = 1; i <= 7; ++i) {
        in.operands[2] = i;
        code.add(kObjectGroup, static_cast<std::uint16_t>(0x0FFF + i), bhav({in}));
    }
    ts2::sim::World world;
    world.setScripts(runtime);
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {8};
    hood->neighbors[8].guid = 0x0D000008;
    world.setNeighborhood(hood);
    auto& object = world.create(kObjectGroup, typed(kFridgeGuid));
    Vm vm(code, {}, &world);

    CHECK(vm.run(object, 0x1000).outcome == Outcome::True);
    const auto& t = object.thread.temps;
    CHECK(t[0] == 3 && t[1] == 3 && t[2] == 32 && t[3] == 25 && t[4] == 2 && t[5] == 7);
    CHECK(object.dataTables.size() == 1 && object.dataTables.at(5).values.size() == 2);
    CHECK(world.neighborDataTables(8).at(1).name == "Visits");
    for (std::uint16_t tree = 0x1001; tree <= 0x1006; ++tree) {
        CHECK(scriptRaisesError(world, [&] { return vm.run(object, tree); }));
    }
}

// nWorld.HasStage and HasStageAny: whether the point's quarter lies on platform region 4, a
// split-level interior foundation. Other regions, other quarters and other levels are not.
void hasStageReadsThePlatformRegion() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Stage", R"(
        SetTemp(0, (nWorld.HasStage(11.5, 25.2, 1) and 1 or 0) + (nWorld.HasStageAny(11.5, 25.9, 1) and 10 or 0) +
                   (nWorld.HasStage(11.5, 25.5, 0) and 100 or 0) + (nWorld.HasStageAny(13.5, 25.5, 1) and 1000 or 0) +
                   (nWorld.HasStage(-1, 25.5, 1) and 10000 or 0) + (nWorld.HasStageAny(11.5, 25.2, 1) and 20000 or 0))
        SetScriptReturnValue(true)
    )")});
    CHECK(runtime->problems.empty());
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Stage"});
    Instruction in = luaScriptCall(1);
    code.add(kObjectGroup, 0x1000, bhav({in}));
    ts2::sim::World world;
    world.setScripts(runtime);
    // Tile (11, 25) on level 1: the stage on its bottom quarter (3) only. Tile (13, 25) a deck.
    world.setPlatformRegion([](int level, int x, int y, int quarter) -> std::optional<std::int32_t> {
        if (level == 1 && x == 11 && y == 25) return quarter == 3 ? 4 : -1;
        if (level == 1 && x == 13 && y == 25) return 1;
        return level == 0 ? std::optional<std::int32_t>(0) : std::nullopt;
    });
    auto& object = world.create(kObjectGroup, typed(kFridgeGuid));
    Vm vm(code, {}, &world);
    CHECK(vm.run(object, 0x1000).outcome == Outcome::True && object.thread.temps[0] == 20001);
}

// A Sim stands 0.75 above its storey's floor on a stage's quarter. Other quarters, regions, levels and
// broken points add nothing.
void aSimStandsHigherOnAStage() {
    ts2::sim::World world;
    CHECK(world.standingLift(1, 11.5, 25.2) == 0.0f);
    world.setPlatformRegion([](int level, int x, int y, int quarter) -> std::optional<std::int32_t> {
        if (level == 1 && x == 11 && y == 25) return quarter == 3 ? 4 : -1;
        if (level == 1 && x == 13 && y == 25) return 1;
        return level == 0 ? std::optional<std::int32_t>(4) : std::nullopt;
    });
    CHECK(world.standingLift(1, 11.5, 25.2) == 0.75f);
    CHECK(world.standingLift(1, 11.5, 25.9) == 0.0f);
    CHECK(world.standingLift(1, 13.5, 25.5) == 0.0f);
    CHECK(world.standingLift(2, 11.5, 25.2) == 0.0f);
    CHECK(world.standingLift(1, -1.0, 25.2) == 0.0f);
    CHECK(world.standingLift(1, std::numeric_limits<double>::quiet_NaN(), 25.2) == 0.0f);
    CHECK(world.standingLift(1, 1e9, 25.2) == 0.0f);
}

void aFenceTopIsOnAStageByItsCorner() {
    ts2::sim::World world;
    CHECK(!world.stageAtCorner(1, 5, 5));
    int stageX = 0, stageY = 0, stageQuarter = 0;
    world.setPlatformRegion([&](int level, int x, int y, int quarter) -> std::optional<std::int32_t> {
        return level == 1 && x == stageX && y == stageY && quarter == stageQuarter ? 4 : 0;
    });
    const auto at = [&](int x, int y, int quarter) {
        stageX = x;
        stageY = y;
        stageQuarter = quarter;
        return world.stageAtCorner(1, 5.1, 4.9);
    };
    CHECK(at(4, 4, 1) && at(4, 4, 2) && !at(4, 4, 0) && !at(4, 4, 3));
    CHECK(at(5, 4, 0) && at(5, 4, 1) && !at(5, 4, 2) && !at(5, 4, 3));
    CHECK(at(5, 5, 0) && at(5, 5, 3) && !at(5, 5, 1) && !at(5, 5, 2));
    CHECK(at(4, 5, 2) && at(4, 5, 3) && !at(4, 5, 0) && !at(4, 5, 1));
    CHECK(!at(6, 5, 0) && !world.stageAtCorner(1, 1e9, 5) && !world.stageAtCorner(1, std::numeric_limits<double>::quiet_NaN(), 5));
}

// A pool's region (kinds 3 and 5) on the level below the ground makes a Sim stand in the pool and a
// click there pool water, except past 1.85 tiles from the inner corner of a rounded corner whose 2 by 2
// tiles hold the point.
void poolWaterIsThePoolsRegion() {
    ts2::sim::World world;
    CHECK(!world.inPoolWater(-1, 5.5, 5.5));
    world.setPlatformRegion([](int level, int x, int y, int) -> std::optional<std::int32_t> {
        if (level == -1 && x >= 4 && x < 8 && y >= 4 && y < 8) return x == 7 ? 5 : 3;
        return level >= -1 ? std::optional<std::int32_t>(0) : std::nullopt;
    });
    CHECK(world.standsInPool(-1, 5.5, 5.5) && world.standsInPool(-1, 7.5, 5.5) && !world.standsInPool(0, 5.5, 5.5));
    CHECK(world.poolQuarter(-1, 4, 4, 2) && !world.poolQuarter(-1, 8, 4, 2) && !world.poolQuarter(-1, -1, 4, 2));
    CHECK(world.inPoolWater(-1, 4.1, 4.1) && !world.inPoolWater(-1, 8.5, 5.5) && !world.inPoolWater(0, 5.5, 5.5));
    // The corner at (5, 5) facing 4 curves about (6, 6).
    world.setRoundedPoolCorners({{5, 5, 4}});
    CHECK(!world.inPoolWater(-1, 4.1, 4.1));
    CHECK(world.inPoolWater(-1, 5.5, 5.5));
    CHECK(world.inPoolWater(-1, 7.5, 7.5));
}

// nWorld.GetNumWallSections gives the lot's room wall count, and GetRoomOnSideOfWall the room on side
// 0 (the wall's left) or 1 of a wall. Both stop without the lot's walls. The second also stops past the
// last wall and on a wall the room graph doesn't have, which still counts.
void numWallSectionsIsTheRoomWallCount() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Walls", R"(
        SetTemp(0, nWorld.GetNumWallSections())
        SetTemp(1, nWorld.GetRoomOnSideOfWall(1, 0))
        SetTemp(2, nWorld.GetRoomOnSideOfWall(1, 1))
        SetTemp(3, nWorld.GetRoomOnSideOfWall(GetTemp(4), 0))
    )")});
    CHECK(runtime->problems.empty());
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Walls"});
    code.add(kObjectGroup, 0x1000, bhav({luaScriptCall(1)}));
    ts2::sim::World world;
    world.setScripts(runtime);
    auto& object = world.create(kObjectGroup, typed(kFridgeGuid));
    Vm vm(code, {}, &world);
    CHECK(vm.run(object, 0x1000).outcome == Outcome::Unsupported);
    const auto graph = squareRoom(false);
    world.setRooms(ts2::sim::RoomMap(graph));
    std::vector<ts2::sim::World::WallSection> sections;
    for (const auto& wall : graph.walls) {
        sections.push_back({*graph.point(wall.from), *graph.point(wall.to), true});
    }
    world.setWallSections(std::move(sections));
    object.thread.temps[4] = 0;
    CHECK(vm.run(object, 0x1000).outcome == Outcome::True && object.thread.temps[0] == 4);
    CHECK(object.thread.temps[1] == 0 && object.thread.temps[2] == 5 && object.thread.temps[3] == 0);
    object.thread.temps[4] = 4;
    CHECK(vm.run(object, 0x1000).outcome == Outcome::Unsupported);
    auto withUnplaced = *world.wallSections();
    withUnplaced.push_back({});
    world.setWallSections(std::move(withUnplaced));
    object.thread.temps[4] = 0;
    CHECK(vm.run(object, 0x1000).outcome == Outcome::True && object.thread.temps[0] == 5);
    object.thread.temps[4] = 4;
    CHECK(vm.run(object, 0x1000).outcome == Outcome::Unsupported);
}

// nWorld's lot edges and lengths come from the lot's cWorldDB bounds (the Smiths' lot: tiles 0-29
// and 0-49). Without them the scripts stop.
void lotSizeComesFromTheWorldBounds() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Size", R"(
        SetTemp(0, nWorld.GetLotSizeX())
        SetTemp(1, nWorld.GetLotSizeY())
        SetTemp(2, nWorld.GetMinX())
        SetTemp(3, nWorld.GetMaxY())
        SetTemp(4, nWorld.GetMinLevel())
        SetTemp(5, nWorld.GetMaxLevel())
        SetTemp(6, nWorld.GetNumLevels())
    )")});
    CHECK(runtime->problems.empty());
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Size"});
    code.add(kObjectGroup, 0x1000, bhav({luaScriptCall(1)}));
    ts2::sim::World world;
    world.setScripts(runtime);
    auto& object = world.create(kObjectGroup, typed(kFridgeGuid));
    Vm vm(code, {}, &world);
    CHECK(vm.run(object, 0x1000).outcome == Outcome::Unsupported);
    world.setTileBounds(ts2::sim::World::TileBounds{0, 0, 29, 49, -1, 4});  // the Smiths' lot
    CHECK(vm.run(object, 0x1000).outcome == Outcome::True);
    CHECK(object.thread.temps[0] == 30 && object.thread.temps[1] == 50 && object.thread.temps[2] == 0 && object.thread.temps[3] == 50);
    CHECK(object.thread.temps[4] == -1 && object.thread.temps[5] == 4 && object.thread.temps[6] == 6);
}

// nWorld's ground checks: water counts by a tile's corners, a pool by the platform region under the
// ground, and a deck only when it covers the whole tile. The lot's far edge is still on the lot.
void groundChecksReadWaterPoolsAndDecks() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Ground", R"(
        local function bits(...)
            local n = 0
            for i = 1, arg.n do if arg[i] then n = n + 2 ^ (i - 1) end end
            return n
        end
        SetTemp(0, bits(nWorld.IsWaterOnTile(2.9, 5), nWorld.IsWaterOnTile(3, 5), nWorld.IsWaterOnTile(4, 5),
                        nWorld.IsWaterOnEntireTile(2, 5), nWorld.IsWaterOnEntireTile(3, 5), nWorld.IsWaterOnTile(-9, 5)))
        SetTemp(1, bits(nWorld.IsDeckOnTile(4, 4), nWorld.IsDeckOnTile(5, 4), nWorld.IsDeckOnTile(6, 4), nWorld.IsDeckOnTile(40, 4)))
        SetTemp(2, bits(nWorld.IsPoolOnTile(7.5, 7.5), nWorld.IsPoolOnTile(8.5, 7.5)))
        SetTemp(3, bits(nWorld.IsOnLot(0, 0, 0), nWorld.IsOnLot(10, 10, 3), nWorld.IsOnLot(10.1, 5, 0), nWorld.IsOnLot(5, 5, 4)))
        SetTemp(4, nWorld.GetWaterElevationForXY(3.5, 5) * 10 + nWorld.GetTerrainElevationForXY(3.5, 5))
        SetTemp(5, nWorld.GetMinTileX() + nWorld.GetMaxTileX() * 10 + nWorld.GetMaxTileY() * 100)
        SetScriptReturnValue(true)
    )")});
    CHECK(runtime->problems.empty());
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Ground"});
    code.add(kObjectGroup, 0x1000, bhav({luaScriptCall(1)}));
    ts2::sim::World world;
    world.setScripts(runtime);
    world.setTileBounds(ts2::sim::World::TileBounds{0, 0, 9, 9, -1, 3});
    world.setTerrainHeight([](int, int) { return std::optional(2.0f); });
    // Water over the corners 0-3 along x, and just level with the ground past them.
    world.setWaterHeight([](int x, int) { return std::optional(x <= 3 ? 3.0f : 2.0f); });
    world.setPlatformRegion([](int level, int x, int y, int quarter) -> std::optional<std::int32_t> {
        if (level == 1 && y == 4 && (x == 4 || (x == 5 && quarter == 0))) return 1;
        if (level == 1 && y == 4 && x == 6) return 3;
        if (level == -1 && x == 7 && y == 7) return 3;
        if (level == 2 && x == 1 && y == 1 && quarter == 3) return 2;
        return -1;
    });
    auto& object = world.create(kObjectGroup, typed(kFridgeGuid));
    Vm vm(code, {}, &world);
    CHECK(vm.run(object, 0x1000).outcome == Outcome::True);
    const auto& t = object.thread.temps;
    CHECK(t[0] == 0b001011 && t[1] == 0b0001 && t[2] == 0b01 && t[3] == 0b0011 && t[4] == 32 && t[5] == 990);
    CHECK(world.openWater(2, 5) && !world.openWater(3, 5) && !world.openWater(1, 1) && !world.openWater(-1, 5));
}

// nWorld.GetTileOnSideOfWall and GetOrientationAwayFromWallSide: the tile beside a room wall and the
// direction facing away from that side.
void wallSidesGiveTheirTileAndDirection() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Sides", R"(
        local wall = GetTemp(5)
        for side = 0, 1 do
            local tile, away = nWorld.GetTileOnSideOfWall(wall, side), nWorld.GetOrientationAwayFromWallSide(wall, side)
            SetTemp(side * 2, tile[1] * 100 + tile[2] * 10 + tile[3])
            SetTemp(side * 2 + 1, away[1] * 10 + (away[2] and 1 or 0))
        end
        SetScriptReturnValue(true)
    )")});
    CHECK(runtime->problems.empty());
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Sides"});
    code.add(kObjectGroup, 0x1000, bhav({luaScriptCall(1)}));
    ts2::sim::World world;
    world.setScripts(runtime);
    const auto graph = squareRoom(true);
    std::vector<ts2::sim::World::WallSection> sections;
    for (const auto& wall : graph.walls) {
        sections.push_back({*graph.point(wall.from), *graph.point(wall.to), true});
    }
    world.setWallSections(std::move(sections));
    auto& object = world.create(kObjectGroup, typed(kFridgeGuid));
    Vm vm(code, {}, &world);
    const auto& t = object.thread.temps;
    object.thread.temps[5] = 0;  // along x from (1, 1) to (3, 1)
    CHECK(vm.run(object, 0x1000).outcome == Outcome::True);
    CHECK(t[0] == 100 && t[1] == 60 && t[2] == 110 && t[3] == 20);
    object.thread.temps[5] = 1;  // along y from (3, 1) to (3, 3)
    CHECK(vm.run(object, 0x1000).outcome == Outcome::True && t[1] == 40 && t[3] == 0);
    object.thread.temps[5] = 4;  // the diagonal from (1, 1) to (3, 3)
    CHECK(vm.run(object, 0x1000).outcome == Outcome::True && t[1] == 11 && t[3] == 71);
    object.thread.temps[5] = 5;
    CHECK(vm.run(object, 0x1000).outcome == Outcome::Unsupported);
}

// nWorld.GetObjectTiles lists every part's tile, the lead's first. Walls between objects and walls that
// bear load are looked up apart, and HasDriveway finds a driveway piece on its own tile only.
void objectTilesAndWallsBetween() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Tiles", R"(
        local tiles = nWorld.GetObjectTiles(GetTemp(0))
        SetTemp(2, table.getn(tiles))
        SetTemp(3, tiles[1][1] * 100 + tiles[1][2] * 10 + tiles[1][3])
        SetTemp(4, tiles[2][1] * 100 + tiles[2][2] * 10 + tiles[2][3])
        local manager = ObjectManager.new()
        SetTemp(5, (manager:isWallBetweenObjects(GetTemp(0), GetTemp(1)) and 1 or 0) +
                   (nWorld.IsLoadWallBetweenPoints(4.5, 2.5, 0, 6.5, 2.5, 0) and 10 or 0) +
                   (nWorld.IsLoadWallBetweenPoints(6.5, 2.5, 0, 8.5, 2.5, 0) and 100 or 0) +
                   (nWorld.HasDriveway(5.5, 2.5, 0) and 1000 or 0) + (nWorld.HasDriveway(2.5, 5.5, 0) and 10000 or 0))
        SetScriptReturnValue(true)
    )")});
    CHECK(runtime->problems.empty());
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Tiles"});
    code.add(kObjectGroup, 0x1000, bhav({luaScriptCall(1)}));
    ts2::sim::World world;
    world.setScripts(runtime);
    const auto put = [](ts2::sim::SimObject& o, int x, int y) {
        o.x = x * 65536 + 32768;
        o.y = y * 65536 + 32768;
        o.level = 1;
        o.tile = ts2::sim::Tile{static_cast<std::uint8_t>(x), static_cast<std::uint8_t>(y), 1};
    };
    auto partType = typed(kFridgeGuid);
    partType.fields[0x0A] = 7;  // a part of a multi-tile object
    auto& part = world.create(kObjectGroup, partType);
    auto& lead = world.create(kObjectGroup, partType);
    auto& other = world.create(kObjectGroup, typed(kFridgeGuid));
    part.data[0x13] = lead.data[0x13] = lead.id;
    part.data[0x3B] = 0x68;
    put(part, 2, 5);
    put(lead, 2, 4);
    put(other, 2, 8);
    ts2::sim::WallTiles placing, load;
    placing.add(0, 1.0f, 7.0f, 5.0f, 7.0f);
    load.add(0, 1.0f, 5.0f, 5.0f, 5.0f);
    world.setSnapWalls(std::move(placing));
    world.setLoadWalls(std::move(load));
    other.thread.temps[0] = lead.id;
    other.thread.temps[1] = other.id;
    Vm vm(code, {}, &world);
    CHECK(vm.run(other, 0x1000).outcome == Outcome::True);
    const auto& t = other.thread.temps;
    CHECK(t[2] == 2 && t[3] == 420 && t[4] == 520 && t[5] == 1011);
}

// Runs one script by itself in `world`, with `temps` and the code source it may ask.
bool runScript(ts2::sim::LuaRuntime& runtime, const char* name, ts2::sim::ScriptCall& call, ts2::sim::World& world,
               std::array<std::int16_t, 8>& temps, ts2::sim::CodeSource* code = nullptr) {
    call.world = &world;
    call.temps = &temps;
    call.code = code;
    return runtime.run(name, call);
}

// ObjectError stops the script with its values as the message, tabs between them. ObjectAssert does so
// only when its first value isn't true. GetMasterSelector gives a part's master type.
void scriptsRaiseTheirOwnErrors() {
    ts2::sim::LuaRuntime runtime;
    runtime.load({}, {compileScript("Error", "SetTemp(0, 1) ObjectError('No table', 5, nil, true) SetTemp(0, 2)"),
                      compileScript("Empty", "ObjectError()"),
                      compileScript("Passes", "ObjectAssert(1 == 1, 'fine') ObjectAssert(0) SetTemp(0, 3)"),
                      compileScript("Fails", "ObjectAssert(nil, 'bad 100%', 7)"),
                      compileScript("Master", "SetTemp(0, GetMasterSelector(11)) SetTemp(1, GetMasterSelector(12)) SetTemp(2, GetMasterSelector(13))"),
                      compileScript("NoType", "GetMasterSelector(99)"),
                      compileScript("NoMaster", "GetMasterSelector(14)")});
    CHECK(runtime.problems.empty());
    ts2::sim::World world;
    std::array<std::int16_t, 8> temps{};
    const auto failsWith = [&](const char* name, std::int16_t code, const std::string& message, ts2::sim::CodeSource* types = nullptr) {
        ts2::sim::ScriptCall call;
        return !runScript(runtime, name, call, world, temps, types) && call.errorCode == code &&
               (message.empty() || call.errorText.find(message) != std::string::npos);
    };
    CHECK(failsWith("Error", 0x9B, "No table\t5\tnil\ttrue") && temps[0] == 1);
    CHECK(failsWith("Empty", 0x9B, ""));
    ts2::sim::ScriptCall passes;
    CHECK(runScript(runtime, "Passes", passes, world, temps) && temps[0] == 3);
    CHECK(failsWith("Fails", 0x9B, "bad 100%\t7"));

    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(11));
    for (const std::uint32_t part : {12u, 13u, 14u}) {
        auto type = typed(part);
        type.fields[ts2::objd::field::kMultiTileMasterId] = 7;
        code.addObjectType(kObjectGroup, type);
    }
    code.setMultiTileMaster(12, 13);
    code.setMultiTileMaster(13, 13);
    ts2::sim::ScriptCall master;
    CHECK(runScript(runtime, "Master", master, world, temps, &code) && temps[0] == 11 && temps[1] == 13 && temps[2] == 13);
    CHECK(failsWith("NoType", 0x7A, "", &code) && failsWith("NoMaster", 0x7A, "", &code) && failsWith("NoType", 0x7A, ""));
}

// The lot's size in tiles, its roofs, the rooms of its load bearing walls and its full room walls. A
// one-part object that spans tiles lists each tile it covers, counted from the lot's first tile.
void scriptsAskAboutTheLotsShape() {
    ts2::sim::LuaRuntime runtime;
    runtime.load({}, {compileScript("Shape", R"(
        SetTemp(0, nWorld.GetNumTilesX() * 100 + nWorld.GetNumTilesY())
        SetTemp(1, (nWorld.HasRoof(3.5, 4.5) and 1 or 0) + (nWorld.HasRoof(9.5, 4.5) and 10 or 0))
        SetTemp(2, (nWorld.IsLoadBearing(2.5, 2.5, 0) and 1 or 0) + (nWorld.IsLoadBearing(5.5, 2.5, 0) and 10 or 0) +
                   (nWorld.IsLoadBearing(-1, 2.5, 0) and 100 or 0) + (nWorld.IsLoadBearing(0/0, 2.5, 0) and 1000 or 0))
        SetTemp(3, (nWorld.IsWallBetweenPoints(2.5, 0.5, 0, 2.5, 1.5, 0) and 1 or 0) +
                   (nWorld.IsWallBetweenPoints(0.5, 0.5, 0, 0.5, 1.5, 0) and 10 or 0) +
                   (nWorld.IsWallBetweenPoints(2.5, 0.5, 1, 2.5, 1.5, 0) and 100 or 0) +
                   (nWorld.IsWallBetweenPoints(1e30, 0.5, 0, 2.5, 1.5, 0) and 1000 or 0))
    )"), compileScript("Tiles", R"(
        local tiles = nWorld.GetObjectTiles(1)
        SetTemp(0, table.getn(tiles))
        SetTemp(1, tiles[1][1] * 100 + tiles[1][2] * 10 + tiles[1][3])
        SetTemp(2, tiles[2][1] * 100 + tiles[2][2] * 10 + tiles[2][3])
        SetTemp(3, tiles[4][1] * 100 + tiles[4][2] * 10 + tiles[4][3])
    )")});
    CHECK(runtime.problems.empty());
    ts2::sim::World world;
    std::array<std::int16_t, 8> temps{};
    ts2::sim::ScriptCall without;
    CHECK(!runScript(runtime, "Shape", without, world, temps) && !without.unsupported.empty());

    const auto graph = squareRoom(false);
    std::vector<ts2::sim::World::WallSection> sections;
    for (const auto& wall : graph.walls) {
        sections.push_back({*graph.point(wall.from), *graph.point(wall.to), true});
    }
    sections.push_back({});  // one the room graph doesn't have
    world.setWallSections(std::move(sections));
    world.setWeatherRegions(ts2::sim::RoomMap(graph));
    ts2::sim::World::TileBounds bounds{};
    bounds.minX = 1;
    bounds.maxX = 20;
    bounds.minY = 0;
    bounds.maxY = 29;
    bounds.minLevel = -1;
    bounds.maxLevel = 2;
    world.setTileBounds(bounds);
    std::int32_t asked = 0;
    world.setRoofOver([&](float x, float, std::int32_t top) {
        asked = top;
        return x < 9;
    });
    ts2::sim::ScriptCall shape;
    CHECK(runScript(runtime, "Shape", shape, world, temps));
    CHECK(temps[0] == 2030 && temps[1] == 1 && asked == 3 && temps[2] == 1 && temps[3] == 1);

    auto type = typed(kFridgeGuid);
    type.fields[0x4E] = 1;
    auto& object = world.create(kObjectGroup, type);
    object.x = 2 * 65536 + 32768;
    object.y = 5 * 65536 + 32768;
    object.level = 1;
    ts2::sim::ScriptCall noModel;
    CHECK(!runScript(runtime, "Tiles", noModel, world, temps) && !noModel.unsupported.empty());
    std::array<float, 4> rect{5.1f, 2.1f, 6.9f, 3.2f};
    world.setObjectFootprint([&](const ts2::sim::SimObject&) { return std::vector<std::array<float, 4>>{rect, {5.2f, 2.2f, 5.8f, 2.8f}}; });
    ts2::sim::ScriptCall tiles;
    CHECK(runScript(runtime, "Tiles", tiles, world, temps));
    CHECK(temps[0] == 4 && temps[1] == 421 && temps[2] == 431 && temps[3] == 531);
    rect = {-1e30f, 2.1f, 1e30f, 2.2f};
    ts2::sim::ScriptCall huge;
    CHECK(runScript(runtime, "Tiles", huge, world, temps) && temps[0] == 21);  // the lot's 20 and one past its end
    object.data[0x2A] = 0x2000;  // on a fence post
    ts2::sim::ScriptCall onPost;
    CHECK(!runScript(runtime, "Tiles", onPost, world, temps) && onPost.errorCode == 0x9B);
}

// nWorld.MoveObjectToWallLocation puts an object beside a full room wall, on the side asked for.
void scriptsMoveObjectsToWalls() {
    ts2::sim::LuaRuntime runtime;
    runtime.load({}, {compileScript("Move", R"(
        SetTemp(0, (nWorld.MoveObjectToWallLocation(1, GetTemp(1), GetTemp(2), 0) and 1 or 0))
    )"), compileScript("Turned", "SetTemp(0, (nWorld.MoveObjectToWallLocation(1, 0, 0, 0, 6) and 1 or 0))"),
                      compileScript("Missing", "nWorld.MoveObjectToWallLocation(9, 0, 0, 0)")});
    CHECK(runtime.problems.empty());
    ts2::sim::World world;
    std::array<std::int16_t, 8> temps{};
    auto& object = world.create(kObjectGroup, typed(kFridgeGuid));
    object.data[1] = 4;
    ts2::sim::ScriptCall noWalls;
    CHECK(!runScript(runtime, "Move", noWalls, world, temps) && !noWalls.unsupported.empty());
    // Along x from (1, 1) to (3, 1) on the ground.
    const auto graph = squareRoom(false);
    world.setWallSections({{*graph.point(graph.walls[0].from), *graph.point(graph.walls[0].to), true}, {}});
    const auto move = [&](std::int16_t index, std::int16_t side) {
        temps = {5, index, side};
        ts2::sim::ScriptCall call;
        CHECK(runScript(runtime, "Move", call, world, temps));
        return temps[0] == 1;
    };
    CHECK(!move(-1, 0) && !move(1, 0) && !move(2, 0) && object.data[1] == 4);
    const auto near = [](std::int32_t at, double tiles) { return std::abs(at / 65536.0 - tiles) < 0.001; };
    CHECK(move(0, 0) && near(object.y, 1.5) && near(object.x, 0.5 + 1.0 / 3) && object.level == 1 && object.data[1] == 2);
    CHECK(move(0, 1) && near(object.x, 1.5 - 1.0 / 3));
    ts2::sim::ScriptCall turned, missing;
    CHECK(runScript(runtime, "Turned", turned, world, temps) && temps[0] == 1 && object.data[1] == 6);
    CHECK(!runScript(runtime, "Missing", missing, world, temps) && missing.errorCode == 0x9B);
}

// Inventory:removeTokensOfGUID takes out unmarked tokens of category 0 by GUID and flags, with their
// archives. copyCountedToken adds what a counted token counts, 32767 at most.
void inventoriesRemoveByGuidAndCopyCounts() {
    ts2::sim::LuaRuntime runtime;
    runtime.load({}, {compileScript("Remove", R"(
        local own = Inventory.new(Inventory.kTypeNeighbor, 8)
        SetTemp(0, (own:removeTokensOfGUID(5, 1) and 1 or 0) + (own:removeTokensOfGUID(5, 1) and 10 or 0) +
                   (own:removeTokensOfGUID(5, 0, 2) and 100 or 0))
    )"), compileScript("Copy", R"(
        local own, from = Inventory.new(Inventory.kTypeNeighbor, 8), Inventory.new(Inventory.kTypeNeighbor, 9)
        SetTemp(0, (own:copyCountedToken(0, Inventory.kTypeNeighbor, 9) and 1 or 0) +
                   (own:copyCountedToken(1, Inventory.kTypeNeighbor, 9) and 10 or 0) +
                   (own:copyCountedToken(2, Inventory.kTypeNeighbor, 9) and 100 or 0) +
                   (own:copyCountedToken(-1) and 1000 or 0) + (own:copyCountedToken(0) and 10000 or 0))
    )"), compileScript("NoInventory", "Inventory.new(Inventory.kTypeNeighbor, 8):copyCountedToken(0, Inventory.kTypeLot, 77)"),
                      compileScript("BadKind", "Inventory.new(Inventory.kTypeNeighbor, 8):copyCountedToken(0, 9)")});
    CHECK(runtime.problems.empty());
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {8, 9};
    hood->neighbors[8].guid = 0x1008;
    hood->neighbors[9].guid = 0x1009;
    ts2::sim::World world;
    world.setNeighborhood(hood);
    auto& own = *world.inventory(ts2::sim::InventoryKind::Neighbor, 8);
    const auto token = [](std::uint32_t guid, std::uint16_t flags, std::uint16_t category, std::uint32_t archive, std::vector<std::int16_t> properties = {}) {
        return std::make_shared<ts2::sim::InventoryToken>(ts2::sim::InventoryToken{guid, flags, 0, archive, category, std::move(properties)});
    };
    own.singular = {token(5, 1, 0, 40), token(6, 1, 0, 0), token(5, 5, 0, 0), token(5, 1, 3, 0), token(5, 9, 0, 0)};
    std::array<std::int16_t, 8> temps{};
    ts2::sim::ScriptCall remove;
    CHECK(runScript(runtime, "Remove", remove, world, temps) && temps[0] == 101);
    CHECK(own.singular.size() == 3 && own.singular[0]->guid == 6 && own.singular[1]->flags == 5 && own.singular[2]->category == 3);
    CHECK((world.deletedArchives() == std::vector<std::pair<std::uint32_t, std::int16_t>>{{40, std::int16_t{8}}}));

    auto& from = *world.inventory(ts2::sim::InventoryKind::Neighbor, 9);
    from.counted = {token(5, 3, 2, 0, {20000, 4}), token(6, 0, 0, 0, {0, 0})};
    own.counted = {token(5, 1, 0, 0, {7, 1})};
    ts2::sim::ScriptCall copy;
    CHECK(runScript(runtime, "Copy", copy, world, temps) && temps[0] == 10011);
    CHECK((own.counted.size() == 2 && own.counted[0]->properties == std::vector<std::int16_t>{14, 1}));
    CHECK((own.counted[1]->properties == std::vector<std::int16_t>{20000, 4} && own.counted[1]->flags == 3 && own.counted[1]->category == 2));
    ts2::sim::ScriptCall again;
    CHECK(runScript(runtime, "Copy", again, world, temps) && own.counted[1]->properties[0] == 0x7FFF);
    for (const char* name : {"NoInventory", "BadKind"}) {
        ts2::sim::ScriptCall bad;
        CHECK(!runScript(runtime, name, bad, world, temps) && bad.errorCode == 0x57);
    }
}

// Neighborhood:getLotIds lists only the lots of the neighborhood played in. updateLotClass gives a lot
// its class by a home's limits and writes it to global 59.
void neighborhoodListsItsLotsAndUpdatesClasses() {
    ts2::sim::LuaRuntime runtime;
    runtime.load({}, {compileScript("Lots", R"(
        local ids = Neighborhood.new():getLotIds()
        SetTemp(0, table.getn(ids))
        SetTemp(1, ids[1] * 100 + ids[2])
    )"), compileScript("Class", "SetTemp(0, Neighborhood.new():updateLotClass(10))"),
                      compileScript("NoLot", "Neighborhood.new():updateLotClass(99)")});
    CHECK(runtime.problems.empty());
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->id = 2;
    hood->lotTypes = {{10, std::uint8_t{1}}, {29, std::uint8_t{0}}, {40, std::uint8_t{0}}};
    hood->lotNeighborhoods = {{10, 2}, {29, 2}, {40, 7}};
    ts2::sim::World world;
    world.setNeighborhood(hood);
    std::array<std::int16_t, 8> temps{};
    ts2::sim::ScriptCall lots;
    CHECK(runScript(runtime, "Lots", lots, world, temps) && temps[0] == 2 && temps[1] == 1029);

    constexpr std::uint32_t kCommunityLotController = 0x0CCA243B;
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(kCommunityLotController));
    std::vector<std::int16_t> tuning(31, 0);
    tuning[0] = tuning[1] = 1000;
    tuning[3] = 1;  // the middle class from 1000
    tuning[4] = 5;  // the high from 5000
    tuning[6] = 30;
    code.addConstants(kObjectGroup, 0x101B, tuning);
    world.setLotStanding(10, 2000, false);
    std::array<std::int16_t, 64> globals{};
    const auto update = [&](const char* name) {
        ts2::sim::ScriptCall call;
        call.globals = globals.data();
        call.globalCount = globals.size();
        const bool ran = runScript(runtime, name, call, world, temps, &code);
        return std::tuple{ran, call.errorCode, call.unsupported.empty()};
    };
    CHECK(update("Class") == std::tuple(true, std::int16_t{0}, true));
    CHECK(temps[0] == 10 && globals[59] == 0x2000 && world.lotStanding(10) == 2000);
    CHECK(update("NoLot") == std::tuple(false, std::int16_t{0x9B}, true));
    tuning[6] = 100;
    code.addConstants(kObjectGroup, 0x101B, tuning);
    CHECK(update("Class") == std::tuple(false, std::int16_t{0}, false));
}

// CachedNeighbor:getBio gives the bio of the character file until a script changes it, and
// nGameState.GetCurrentState the state of a lot that is loading or played.
void scriptsReadBiosAndTheGameState() {
    ts2::sim::LuaRuntime runtime;
    runtime.load({}, {compileScript("Bio", R"(
        SetScriptReturnValue(CachedNeighbor.new(8):getBio() == Expected)
    )"), compileScript("NoBio", "SetScriptReturnValue(CachedNeighbor.new(9):getBio() == nil)"),
                      compileScript("State", "SetScriptReturnValue(nGameState.GetCurrentState() == 199895234)"),
                      compileScript("Was", "Expected = 'Was born.'"), compileScript("Now", "Expected = 'Moved.'")});
    CHECK(runtime.problems.empty());
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {8, 9};
    hood->neighbors[8].guid = 0x1008;
    hood->neighbors[9].guid = 0x1009;
    ts2::sim::World world;
    world.setNeighborhood(hood);
    MemoryCodeSource code;
    auto type = typed(0x1008, ts2::sim::kPersonType);
    type.fields[ts2::objd::field::kCatalogStringsId] = 0x2000;
    code.addObjectType(kSimGroup, type);
    code.addCatalogStrings(kSimGroup, 0x2000, {"Ann", "Was born.", "Smith"});
    std::array<std::int16_t, 8> temps{};
    const auto isTrue = [&](const char* name) {
        ts2::sim::ScriptCall call;
        return runScript(runtime, name, call, world, temps, &code) && call.returnValue;
    };
    CHECK(isTrue("Was") && isTrue("Bio") && isTrue("NoBio"));
    world.setNeighborBio(8, "Moved.");
    CHECK(isTrue("Now") && isTrue("Bio"));
    CHECK(isTrue("State"));
    world.setLoadingLot(true);
    CHECK(!isTrue("State"));
}

// nUI.ShowTextNotification fills in the text's tokens and takes the picture from the text, or from the
// object type it is given. It gives -1 back whatever it shows.
void scriptsShowTextNotifications() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Show", R"(
        SetTemp(0, nUI.ShowTextNotification(1, "Local $Local:0", 1817229926, 7, 300, 4))
        nUI.ShowTextNotification(0, "Plain")
        nUI.ShowTextNotification(9, "No such style")
        SetTemp(1, nUI.ShowTextNotification(0))
    )")});
    CHECK(runtime->problems.empty());
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(kFridgeGuid));
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Show"});
    code.add(kObjectGroup, 0x1000, bhav({luaScriptCall(1)}, 0, 1));
    ts2::sim::World world;
    world.setScripts(runtime);
    auto& object = world.create(kObjectGroup, typed(kFridgeGuid));
    Vm vm(code, {}, &world);
    CHECK(vm.run(object, 0x1000).outcome == Outcome::True);
    CHECK(object.thread.temps[0] == -1 && object.thread.temps[1] == -1);
    const auto& shown = world.notifications();
    CHECK(shown.size() == 2);
    if (shown.size() == 2) {
        CHECK(shown[0].text == "Local 0" && shown[0].style == 1 && shown[0].objectType == kFridgeGuid && shown[0].extra == 7);
        CHECK(shown[0].timeout == 255 && shown[0].priority == 4);
        CHECK(shown[1].text == "Plain" && shown[1].objectType == 0 && shown[1].neighbor == 0 && shown[1].timeout == 0);
    }
}

// nUI's progress dialog functions hand the window's id, whether it pauses and the control to show to
// the app, and say true but for a control an open window doesn't have.
void scriptsOpenProgressWindows() {
    ts2::sim::LuaRuntime runtime;
    runtime.load({}, {compileScript("Progress", R"(
        SetTemp(0, (nUI.OpenProgressDialog(1224740949, true) and 1 or 0) + (nUI.OpenProgressDialog(5) and 10 or 0) +
                   (nUI.ShowProgressDialogControl(7, false) and 100 or 0) + (nUI.CloseProgressDialog() and 1000 or 0))
    )")});
    CHECK(runtime.problems.empty());
    ts2::sim::World world;
    std::array<std::int16_t, 8> temps{};
    ts2::sim::ScriptCall alone;
    CHECK(runScript(runtime, "Progress", alone, world, temps) && temps[0] == 1111);
    using Change = ts2::sim::World::ProgressWindow;
    std::vector<Change> seen;
    world.setProgressWindows([&](const Change& change) {
        seen.push_back(change);
        return false;
    });
    ts2::sim::ScriptCall shown;
    CHECK(runScript(runtime, "Progress", shown, world, temps) && temps[0] == 1011);
    CHECK(seen.size() == 4);
    if (seen.size() == 4) {
        CHECK(seen[0].action == Change::Do::Open && seen[0].id == 0x49001055 && seen[0].flag);
        CHECK(seen[1].id == 5 && !seen[1].flag);
        CHECK(seen[2].action == Change::Do::ShowControl && seen[2].id == 7 && !seen[2].flag);
        CHECK(seen[3].action == Change::Do::Close);
    }
}

// Every script function the game registers is there.
void allScriptFunctionsAreThere() {
    const auto functions = ts2::sim::scriptFunctions();
    CHECK(functions.size() == 415);
    for (const auto& f : functions) {
        CHECK(f.implemented);
    }
}

// nWorld.HasSolidFloor: whether the point's quarter of its tile (split along both diagonals) has a
// floor pattern. Off the grid or without floors, no. HasSolidGround is the same above the ground
// storey, which needs no pattern. Both are false where the surface is cut out.
void hasSolidFloorReadsTheFloorQuarter() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Floor", R"(
        SetTemp(0, (nWorld.HasSolidFloor(3, 4, 0) and 1 or 0) + (nWorld.HasSolidFloor(3.9, 4.5, 0) and 10 or 0) +
                   (nWorld.HasSolidFloor(3.5, 4.9, 0) and 100 or 0) + (nWorld.HasSolidFloor(99, 4, 0) and 1000 or 0))
        SetTemp(3, (nWorld.HasSolidGround(8, 4, 0) and 1 or 0) + (nWorld.HasSolidGround(9, 4, 0) and 10 or 0) +
                   (nWorld.HasSolidFloor(8, 4, 1) and 100 or 0))
        SetTemp(2, (nWorld.HasSolidGround(3, 4, 0) and 1 or 0) + (nWorld.HasSolidGround(3.9, 4.5, 1) and 10 or 0) +
                   (nWorld.HasSolidGround(3, 4, 1) and 100 or 0) + (nWorld.HasSolidGround(-1, 4, 0) and 1000 or 0))
        local x, y, level = nWorld.GetObjectTile(GetStackObjectId())
        local here = nWorld.GetObjectsOnTile(x, y, level)
        SetTemp(1, table.getn(here) * 100 + here[1])
        SetScriptReturnValue(true)
    )")});
    CHECK(runtime->problems.empty());
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Floor"});
    Instruction in = luaScriptCall(1);
    code.add(kObjectGroup, 0x1000, bhav({in}));
    ts2::sim::World world;
    world.setScripts(runtime);
    world.setFloorPattern([](int level, int x, int y, int quarter) -> std::optional<std::uint16_t> {
        if (level == 1 && x == 8) return std::uint16_t{7};
        if ((level != 0 && level != 1) || x != 3 || y != 4) return std::nullopt;
        return quarter == 0 ? std::uint16_t{0} : quarter == 2 ? std::uint16_t{7} : std::uint16_t{0};
    });
    world.setSurface([](int, int x, int, int) { return x != 8; });
    auto& object = world.create(kObjectGroup, typed(kFridgeGuid));
    auto& other = world.create(kObjectGroup, typed(kChairGuid));
    auto& hidden = world.create(kObjectGroup, typed(kChairGuid));
    object.x = other.x = hidden.x = 5 << 16;
    object.y = other.y = hidden.y = 6 << 16;
    object.level = other.level = hidden.level = 1;
    object.tile = other.tile = hidden.tile = ts2::sim::Tile{5, 6, 1};
    hidden.data[0x38] = 0x04;
    object.thread.stackObjectId = other.id;
    Vm vm(code, {}, &world);
    CHECK(vm.run(object, 0x1000).outcome == Outcome::True && object.thread.temps[0] == 10);
    CHECK(object.thread.temps[1] == 200 + object.id && object.thread.temps[2] == 11 && object.thread.temps[3] == 10);
}

// CachedPerson:isQueuedObjAdvertisingForX: true when an interaction in the Sim's queue advertises the
// motive for the Sim's age group. Motives 2 and 10-12 never count.
void queuedInteractionAdvertisingIsSeen() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Queued", R"(
        local p = CachedPerson.new(GetStackObjectId())
        SetTemp(0, (p:isQueuedObjAdvertisingForX(5) and 1 or 0) + (p:isQueuedObjAdvertisingForX(6) and 10 or 0) +
                   (p:isQueuedObjAdvertisingForX(2) and 100 or 0))
        SetScriptReturnValue(true)
    )")});
    CHECK(runtime->problems.empty());
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Queued"});
    auto fridgeType = typed(kFridgeGuid);
    fridgeType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    ts2::ttab::InteractionTable table;
    table.interactions.resize(1);
    table.interactions[0].stringIndex = 3;
    table.interactions[0].motives.resize(1);
    table.interactions[0].motives[0].resize(16);
    table.interactions[0].motives[0][5].delta = 40;
    table.interactions[0].motives[0][2].min = 10;
    code.addInteractionTable(kObjectGroup, 0x80, table);
    Instruction in = luaScriptCall(1);
    code.add(kObjectGroup, 0x1000, bhav({in}));
    ts2::sim::World world;
    world.setScripts(runtime);
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    sim.personData[0x3A] = 30;
    auto& fridge = world.create(kObjectGroup, fridgeType);
    ts2::sim::QueuedInteraction q;
    q.object = fridge.id;
    q.index = 3;
    sim.queue.push_back(q);
    sim.thread.stackObjectId = sim.id;
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True && sim.thread.temps[0] == 1);

    constexpr std::int16_t kLargeDog = 1;
    table.interactions[0].moreMotives.resize(8);
    table.interactions[0].moreMotives[0].resize(16);
    table.interactions[0].moreMotives[0][6].push_back({0, 5, 0});
    code.addInteractionTable(kObjectGroup, 0x80, table);
    sim.personData[0xBA] = kLargeDog;
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True && sim.thread.temps[0] == 10);
}

// CachedPerson:getQueuedInteractionObjectId and getQueuedInteractionId give the object and table index
// of a queued interaction, counted from 0, and raise a script check error past the queue's end.
void queuedInteractionObjectIsRead() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("QueuedObject", R"(
        local p = CachedPerson.new(GetStackObjectId())
        SetTemp(0, p:getQueuedInteractionObjectId(1))
        SetTemp(2, p:getQueuedInteractionId(0))
        SetTemp(1, p:getQueuedInteractionObjectId(2))
        SetScriptReturnValue(true)
    )")});
    CHECK(runtime->problems.empty());
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"QueuedObject"});
    code.add(kObjectGroup, 0x1000, bhav({luaScriptCall(1)}));
    ts2::sim::World world;
    world.setScripts(runtime);
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    for (const std::int16_t object : {std::int16_t{40}, std::int16_t{41}}) {
        ts2::sim::QueuedInteraction q;
        q.object = object;
        q.index = static_cast<std::int16_t>(object - 33);
        sim.queue.push_back(q);
    }
    sim.thread.stackObjectId = sim.id;
    Vm vm(code, {}, &world);
    CHECK(scriptRaisesError(world, [&] { return vm.run(sim, 0x1000); }) && sim.thread.temps[0] == 41 && sim.thread.temps[2] == 7);
}

// The main queue and the sub-interactions are counted and read apart: a nested entry is in neither the
// main queue's count nor its numbering. Cancelling by number takes the main queue's entry.
void mainAndSubQueuesAreReadApart() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Queues", R"(
        local p = CachedPerson.new(GetStackObjectId())
        SetTemp(0, p:getNumQueuedInteractions() * 10 + p:getNumSubQueuedInteractions())
        SetTemp(1, p:getQueuedInteractionObjectId(1))
        SetTemp(2, p:getQueuedSubInteractionObjectId(0) * 100 + p:getQueuedSubInteractionId(0))
        SetTemp(3, p:cancelQueuedInteraction(1))
        SetTemp(4, p:getNumQueuedInteractions())
        p:setMotive(3, 12.5)
        p:setMotive(4, 500)
        SetTemp(5, p:getMotive(3) * 2 + p:getMotive(4))
        SetScriptReturnValue(true)
    )"), compileScript("PastSub", "CachedPerson.new(GetStackObjectId()):getQueuedSubInteractionId(1)"),
                       compileScript("BadMotive", "CachedPerson.new(GetStackObjectId()):getMotive(16)")});
    CHECK(runtime->problems.empty());
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Queues", "PastSub", "BadMotive"});
    for (std::uint8_t i = 1; i <= 3; ++i) {
        code.add(kObjectGroup, static_cast<std::uint16_t>(0x0FFF + i), bhav({luaScriptCall(i)}));
    }
    ts2::sim::World world;
    world.setScripts(runtime);
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    for (const std::int16_t object : {std::int16_t{40}, std::int16_t{41}, std::int16_t{42}}) {
        ts2::sim::QueuedInteraction q;
        q.id = static_cast<std::uint32_t>(object);
        q.object = object;
        q.index = static_cast<std::int16_t>(object - 33);
        q.nested = object == 41;
        sim.queue.push_back(q);
    }
    sim.thread.stackObjectId = sim.id;
    Vm vm(code, {}, &world);
    CHECK(scriptRaisesError(world, [&] { return vm.run(sim, 0x1001); }));
    CHECK(scriptRaisesError(world, [&] { return vm.run(sim, 0x1002); }));
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    const auto& t = sim.thread.temps;
    CHECK(t[0] == 21 && t[1] == 42 && t[2] == 4108 && t[3] == 1 && t[4] == 1 && t[5] == 125);
}

// CachedNeighbor reads and writes the neighbor's own person data (0 outside 0-230) and gives its
// GUID as a signed number.
void cachedNeighborScriptsReadTheNeighbor() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Neighbor", R"(
        local n = CachedNeighbor.new(8)
        n:setPersonData(5, 77)
        n:setPersonData(300, 1)
        SetTemp(0, n:getPersonData(5))
        SetTemp(1, n:getPersonData(-1) + n:getPersonData(231))
        SetTemp(2, n:getOutfitProperty(1, 0) * 100 + n:getOutfitProperty(1, 1) * 10 + n:getOutfitProperty(1, 2))
        SetTemp(3, n:getOutfitProperty(1, 8) + n:getOutfitProperty(1, 12) + n:getOutfitProperty(1, 5) * 10 + n:getOutfitProperty(1, 3))
        SetScriptReturnValue(n:getGUID() == -2147483640)
    )")});
    CHECK(runtime->problems.empty());
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Neighbor"});
    code.addObjectType(kSimGroup, typed(0x80000008, ts2::sim::kPersonType));
    code.addAgeData(kSimGroup, {{"haircolor", "00000003-0000-0000-0000-000000000000"},
                                {"skincolor", "B6EE1DBC-5BB3-4146-8315-02BD64EDA707"},
                                {"eyecolor", "00000000-0000-0000-0000-000000000000"},
                                {"species", "0"}});
    Instruction in = luaScriptCall(1);
    code.add(kObjectGroup, 0x1000, bhav({in}));
    ts2::sim::World world;
    world.setScripts(runtime);
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {8};
    hood->neighbors[8].guid = 0x80000008;
    hood->neighbors[8].personData.assign(231, 0);
    world.setNeighborhood(hood);
    world.setOutfitProperty([](std::int16_t neighbor, std::uint16_t category, std::uint16_t property) -> std::optional<std::int16_t> {
        return neighbor == 8 && category == 1 && property == 5 ? std::optional<std::int16_t>(std::int16_t{1}) : std::nullopt;
    });
    auto& object = world.create(kObjectGroup, typed(kFridgeGuid));
    Vm vm(code, {}, &world);
    CHECK(vm.run(object, 0x1000).outcome == Outcome::True);
    CHECK(object.thread.temps[0] == 77 && object.thread.temps[1] == 0);
    CHECK(object.thread.temps[2] == 471 && object.thread.temps[3] == 10);
    CHECK((*world.neighborPersonData(8))[5] == 77);
}

// CachedNeighbor:getFullName gives the first name, a space and the surname, or the one of them a
// neighbor has. A surname taken while playing replaces the character's. A neighbor whose character
// is missing has an empty name.
void cachedNeighborFullNameJoinsTheNames() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Names", R"(
        local ok = CachedNeighbor.new(8):getFullName() == "Mors Ravenwood"
        ok = ok and CachedNeighbor.new(9):getFullName() == "Rex"
        ok = ok and CachedNeighbor.new(10):getFullName() == "Bella Goth"
        ok = ok and CachedNeighbor.new(11):getFullName() == ""
        ok = ok and CachedNeighbor.new(8):getName() == "Mors" and CachedNeighbor.new(10):getSurname() == "Goth"
        ok = ok and CachedNeighbor.new(11):getName() == nil
        SetScriptReturnValue(ok)
    )")});
    CHECK(runtime->problems.empty());
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Names"});
    const std::array<std::pair<std::uint32_t, std::vector<std::string>>, 3> characters{{
        {0x7F000208, {"Mors", "", "Ravenwood"}}, {0x7F000209, {"Rex", "", ""}}, {0x7F00020A, {"Bella", "", "Pleasant"}}}};
    for (std::uint32_t i = 0; i < characters.size(); ++i) {
        code.addObjectType(characters[i].first, typed(0x0D000008 + i, ts2::sim::kPersonType));
        code.addCatalogStrings(characters[i].first, 0, characters[i].second);
    }
    code.add(kObjectGroup, 0x1000, bhav({luaScriptCall(1)}));
    ts2::sim::World world;
    world.setScripts(runtime);
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {8, 9, 10, 11};
    for (const std::int16_t id : {std::int16_t{8}, std::int16_t{9}, std::int16_t{10}, std::int16_t{11}}) {
        hood->neighbors[id].guid = 0x0D000000u + static_cast<std::uint32_t>(id);
        hood->neighbors[id].personData.assign(231, 0);
    }
    world.setNeighborhood(hood);
    world.setNeighborSurname(10, "Goth");
    auto& object = world.create(kObjectGroup, typed(kFridgeGuid));
    Vm vm(code, {}, &world);
    CHECK(vm.run(object, 0x1000).outcome == Outcome::True);
}

// GetString and GetStringBySelector read a line (from 1) of a string table in a group, named
// directly or by an object type's GUID. A missing line is an empty string. An unknown GUID stops
// the script.
void getStringReadsAStringTableLine() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Strings", R"(
        local guid = 2448406415
        local ok = GetStringBySelector(512, 2, guid) == "%s's Cauldron"
        ok = ok and GetStringBySelector(512, 0, guid) == "" and GetStringBySelector(512, 3, guid) == ""
        ok = ok and GetString(512, 1, 2130707712) == "%s's Broom"
        SetScriptReturnValue(ok)
    )"), compileScript("BadGuid", "GetStringBySelector(512, 1, 7)")});
    CHECK(runtime->problems.empty());
    constexpr std::uint32_t kWitchGroup = 0x7F000500;
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Strings", "BadGuid"});
    code.addObjectType(kWitchGroup, typed(0x91EFB78F));
    code.addStrings(kWitchGroup, 0x200, {"%s's Broom", "%s's Cauldron"});
    code.add(kObjectGroup, 0x1000, bhav({luaScriptCall(1)}));
    code.add(kObjectGroup, 0x1001, bhav({luaScriptCall(2)}));
    ts2::sim::World world;
    world.setScripts(runtime);
    auto& object = world.create(kObjectGroup, typed(kFridgeGuid));
    Vm vm(code, {}, &world);
    CHECK(vm.run(object, 0x1000).outcome == Outcome::True);
    CHECK(vm.run(object, 0x1001).outcome != Outcome::True);
}

// ObjectManager:getObjectDefinitionGUIDs gives the list of definitions as a table from 1, each GUID
// an unsigned number.
void objectDefinitionGuidsAreATableFromOne() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Definitions", R"(
        local t = ObjectManager.new():getObjectDefinitionGUIDs()
        SetScriptReturnValue(table.getn(t) == 2 and t[1] == 2448406415 and t[2] == 305419896)
    )")});
    CHECK(runtime->problems.empty());
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Definitions"});
    code.definitionGuids = {0x91EFB78F, 0x12345678};
    code.add(kObjectGroup, 0x1000, bhav({luaScriptCall(1)}));
    ts2::sim::World world;
    world.setScripts(runtime);
    auto& object = world.create(kObjectGroup, typed(kFridgeGuid));
    Vm vm(code, {}, &world);
    CHECK(vm.run(object, 0x1000).outcome == Outcome::True);
}

// The game's list of definitions holds only those of some packages (the newest snapshot, stuff packs,
// bundles). A type read only from another package is still a type but isn't in the list.
void definitionListKeepsTheListedPackages() {
    const std::filesystem::path root = std::filesystem::temp_directory_path() / ("neots2-definition-list-" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(root);
    const auto definition = [](std::uint32_t guid) {
        std::vector<std::uint8_t> bytes(64 + 2 * 0x48, 0);
        const auto set = [&](std::size_t field, std::uint16_t v) {
            bytes[64 + 2 * field] = static_cast<std::uint8_t>(v);
            bytes[64 + 2 * field + 1] = static_cast<std::uint8_t>(v >> 8);
        };
        set(ts2::objd::field::kType, 4);
        set(ts2::objd::field::kGuid1, static_cast<std::uint16_t>(guid));
        set(ts2::objd::field::kGuid2, static_cast<std::uint16_t>(guid >> 16));
        return bytes;
    };
    const auto write = [&](const char* name, std::uint32_t group, std::vector<std::uint32_t> guids) {
        std::ofstream out(root / name, std::ios::binary);
        ts2::dbpf::PackageWriter writer(out);
        for (const std::uint32_t guid : guids) {
            writer.add({ts2::types::kObjectDefinition, group++, 0x80, 0}, definition(guid), false, 0);
        }
        writer.finish(0);
    };
    write("older.package", 0x7F000300, {0x11111111, 0x22222222});
    write("newer.package", 0x7F000400, {0x33333333, 0x22222222});
    {
        ts2::content::ResourceIndex index;
        CHECK(index.addPackage(root / "older.package") && index.addPackage(root / "newer.package"));
        ts2::sim::IndexCodeSource code(index);
        CHECK(code.objectDefinitionGuids().size() == 3);
        code.setDefinitionPackages([](std::size_t package) { return package == 1; });
        const auto listed = code.objectDefinitionGuids();
        CHECK(listed.size() == 2 && std::ranges::find(listed, 0x11111111u) == listed.end());
        CHECK(std::ranges::find(listed, 0x22222222u) != listed.end() && std::ranges::find(listed, 0x33333333u) != listed.end());
        CHECK(code.objectType(0x11111111) != nullptr);
    }
    std::error_code error;
    std::filesystem::remove_all(root, error);
}

// The list of definitions runs as the game's: by the packages' rank, then from the last package back
// to the first, each package's definitions in the order their data sits in the file, and a definition
// an override replaced at the end.
void definitionListFollowsTheGamesOrder() {
    const std::filesystem::path root = std::filesystem::temp_directory_path() / ("neots2-definition-order-" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(root);
    const auto definition = [](std::uint32_t guid) {
        std::vector<std::uint8_t> bytes(64 + 2 * 0x48, 0);
        const auto set = [&](std::size_t field, std::uint16_t v) {
            bytes[64 + 2 * field] = static_cast<std::uint8_t>(v);
            bytes[64 + 2 * field + 1] = static_cast<std::uint8_t>(v >> 8);
        };
        set(ts2::objd::field::kType, 4);
        set(ts2::objd::field::kGuid1, static_cast<std::uint16_t>(guid));
        set(ts2::objd::field::kGuid2, static_cast<std::uint16_t>(guid >> 16));
        return bytes;
    };
    std::uint32_t group = 0x7F000500;  // every resource has its own key
    const auto write = [&](const char* name, std::vector<std::uint32_t> guids, bool dataReversed) {
        ts2::dbpf::PackageImage image;
        for (const std::uint32_t guid : guids) {
            image.resources.push_back(ts2::dbpf::storeResource({ts2::types::kObjectDefinition, group++, 0x80, 0}, definition(guid)));
            image.dataOrder.push_back(image.dataOrder.size());
        }
        if (dataReversed) {
            std::ranges::reverse(image.dataOrder);
        }
        const auto bytes = ts2::dbpf::writeImage(image);
        std::ofstream(root / name, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    };
    write("first.package", {0xAAAAAAAA, 0xBBBBBBBB}, true);
    write("second.package", {0xCCCCCCCC}, false);
    write("third.package", {0xDDDDDDDD}, false);
    write("override.package", {0xBBBBBBBB}, false);
    {
        ts2::content::ResourceIndex index;
        for (const char* name : {"first.package", "second.package", "third.package", "override.package"}) {
            CHECK(index.addPackage(root / name));
        }
        ts2::sim::IndexCodeSource code(index);
        code.setOverridePackages([](std::size_t package) { return package == 3; });
        CHECK((code.objectDefinitionGuids() == std::vector<std::uint32_t>{0xDDDDDDDD, 0xCCCCCCCC, 0xAAAAAAAA, 0xBBBBBBBB}));
        code.setDefinitionPackages([](std::size_t package) { return package < 3; }, [](std::size_t package) { return package == 1 ? 0 : 1; });
        CHECK((code.objectDefinitionGuids() == std::vector<std::uint32_t>{0xCCCCCCCC, 0xDDDDDDDD, 0xAAAAAAAA, 0xBBBBBBBB}));
    }
    std::error_code error;
    std::filesystem::remove_all(root, error);
}

// A Sim whose SLOT has fewer entries than its template's, with OBJD field 0x2C unlike the
// template's, takes the template's slots, as the game does for character files older than an
// expansion pack. One whose field 0x2C matches keeps its own.
void simsTakeTheirTemplatesNewerSlots() {
    const std::filesystem::path root = std::filesystem::temp_directory_path() / ("neots2-template-slots-" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(root);
    constexpr std::uint32_t kTemplate = 0x7FD96B54, kOldSim = 0x11111111, kMatchingSim = 0x22222222;
    constexpr std::uint16_t kSlotsId = 0x80;
    const auto definition = [](std::uint32_t guid, std::uint16_t type, std::uint32_t original, std::uint16_t compared) {
        std::vector<std::uint8_t> bytes(64 + 2 * 0x6C, 0);
        const auto set = [&](std::size_t field, std::uint16_t v) {
            bytes[64 + 2 * field] = static_cast<std::uint8_t>(v);
            bytes[64 + 2 * field + 1] = static_cast<std::uint8_t>(v >> 8);
        };
        set(ts2::objd::field::kType, type);
        set(ts2::objd::field::kGuid1, static_cast<std::uint16_t>(guid));
        set(ts2::objd::field::kGuid2, static_cast<std::uint16_t>(guid >> 16));
        set(ts2::objd::field::kSlotsId, kSlotsId);
        set(0x2C, compared);
        set(0x46, static_cast<std::uint16_t>(original));
        set(0x47, static_cast<std::uint16_t>(original >> 16));
        return bytes;
    };
    // A SLOT of `targets` target slots after one container slot.
    const auto slots = [](std::uint32_t targets) {
        std::vector<std::uint8_t> bytes(64, 0);
        const auto put = [&](std::uint32_t v) {
            for (int i = 0; i < 4; ++i) bytes.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
        };
        for (const std::uint32_t v : {ts2::types::kSlots, 0x47u, 0u, targets + 1}) {
            put(v);
        }
        for (std::uint32_t i = 0; i <= targets; ++i) {
            std::vector<std::uint8_t> entry(78, 0);
            entry[0] = i == 0 ? 0 : 4;
            bytes.insert(bytes.end(), entry.begin(), entry.end());
        }
        return bytes;
    };
    {
        std::ofstream out(root / "objects.package", std::ios::binary);
        ts2::dbpf::PackageWriter writer(out);
        writer.add({ts2::types::kObjectDefinition, 0x7F000500, 0x80, 0}, definition(kTemplate, 0x10, 0, 0x9D5), false, 0);
        writer.add({ts2::types::kSlots, 0x7F000500, kSlotsId, 0}, slots(5), false, 0);
        writer.add({ts2::types::kObjectDefinition, 0x7F000600, 0x80, 0}, definition(kOldSim, 2, kTemplate, 0x2B), false, 0);
        writer.add({ts2::types::kSlots, 0x7F000600, kSlotsId, 0}, slots(3), false, 0);
        writer.add({ts2::types::kObjectDefinition, 0x7F000700, 0x80, 0}, definition(kMatchingSim, 2, kTemplate, 0x9D5), false, 0);
        writer.add({ts2::types::kSlots, 0x7F000700, kSlotsId, 0}, slots(3), false, 0);
        writer.finish(0);
    }
    {
        ts2::content::ResourceIndex index;
        CHECK(index.addPackage(root / "objects.package"));
        ts2::sim::IndexCodeSource code(index);
        const auto* old = code.objectType(kOldSim);
        const auto* matching = code.objectType(kMatchingSim);
        CHECK(old != nullptr && old->targetSlots.size() == 5 && old->containerSlots == 1);
        CHECK(matching != nullptr && matching->targetSlots.size() == 3);
        CHECK(code.objectType(kTemplate)->targetSlots.size() == 5);
    }
    std::error_code error;
    std::filesystem::remove_all(root, error);
}

// The definition list keeps the install's newest objects.package and its other packages, and
// Downloads outside a Characters folder. A Downloads name with no form in the system code page
// must not stop the lot from loading.
void definitionPackagesTakeAnyFileName() {
    const std::filesystem::path root = std::filesystem::temp_directory_path() / ("neots2-definition-packages-" + std::to_string(std::random_device{}()));
    const std::filesystem::path install = root / "install";
    const std::filesystem::path downloads = root / "Downloads";
    std::filesystem::create_directories(install / "old" / "Objects");
    std::filesystem::create_directories(install / "new" / "Objects");
    std::filesystem::create_directories(downloads);
    std::filesystem::create_directories(root / "Characters");
    const std::filesystem::path files[] = {
        install / "old" / "Objects" / "Objects.package", install / "new" / "Objects" / "objects.package", install / "new" / "bundle.package",
        downloads / std::filesystem::path(u8"\u4E2D\u6587.package"), root / "Characters" / "N001_User00001.package"};
    ts2::content::ResourceIndex index;
    for (const auto& file : files) {
        {
            std::ofstream out(file, std::ios::binary);
            ts2::dbpf::PackageWriter writer(out);
            writer.finish(0);
        }
        CHECK(index.addPackage(file));
    }
    const auto listed = ts2::sim::definitionPackages(index, install);
    CHECK(!listed(0) && listed(1) && listed(2) && listed(3) && !listed(4));
    std::error_code error;
    std::filesystem::remove_all(root, error);
}

// Neighborhood:isApartmentDoor is false off apartment lots. On one (type 8 or 9) it is true for an
// object of category 0x1A (data 0x3B) whose OBJD field 0x4B is 0xCC.
void apartmentDoorIsFalseOffApartmentLots() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Door", "SetScriptReturnValue(not Neighborhood.new():isApartmentDoor(GetTemp(0)))")});
    CHECK(runtime->problems.empty());
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Door"});
    Instruction in = luaScriptCall(1);
    code.add(kObjectGroup, 0x1000, bhav({in}));
    ts2::sim::World world;
    world.setScripts(runtime);
    auto apartmentDoor = typed(kChairGuid);
    apartmentDoor.fields[0x4B] = 0xCC;
    auto& door = world.create(kObjectGroup, apartmentDoor);
    door.data[0x3B] = 0x1A;
    door.thread.temps[0] = door.id;
    Vm vm(code, {}, &world);
    CHECK(vm.run(door, 0x1000).outcome == Outcome::True);
    for (const std::uint8_t lot : {std::uint8_t{8}, std::uint8_t{9}}) {
        world.setLotType(lot);
        door.thread.temps[0] = door.id;
        CHECK(vm.run(door, 0x1000).outcome == Outcome::False);
    }
    door.data[0x3B] = 0x1B;
    door.thread.temps[0] = door.id;
    CHECK(vm.run(door, 0x1000).outcome == Outcome::True);
    door.data[0x3B] = 0x1A;
    door.definition.fields[0x4B] = 0xCD;
    door.thread.temps[0] = door.id;
    CHECK(vm.run(door, 0x1000).outcome == Outcome::True);
    door.thread.temps[0] = 999;
    CHECK(vm.run(door, 0x1000).outcome == Outcome::True);
}

// Neighborhood:getApartmentLinkedLots, getApartmentLinkedFamilies, getApartmentLinkedControlRooms and
// getRoommateId list one value of each apartment lived in, keyed from 0, a building's own and an
// apartment's its building's (Belladonna Cove's Sentinel Apartments, lot 76, with apartments 149 and
// 150). Other lots give an empty table, and a lot the neighborhood doesn't place is error 0x9B.
// getAptBaseLot gives an apartment's building, 0 for the building itself.
void neighborhoodListsLinkedApartments() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Linked", R"(
        local n = Neighborhood.new()
        local lots = n:getApartmentLinkedLots(149)
        local families = n:getApartmentLinkedFamilies(76)
        SetTemp(0, lots[0])
        SetTemp(1, lots[1])
        SetTemp(2, families[0] * 100 + families[1])
        SetTemp(3, n:getApartmentLinkedControlRooms(76)[1])
        SetTemp(4, n:getRoommateId(150)[0])
        SetTemp(5, n:getAptBaseLot(150) * 10 + n:getAptBaseLot(76))
        SetScriptReturnValue(lots[2] == nil and next(n:getApartmentLinkedLots(5)) == nil)
    )"), compileScript("NoLot", "Neighborhood.new():getApartmentLinkedFamilies(77)")});
    CHECK(runtime->problems.empty());
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->lotTypes = {{5, std::uint8_t{0}}, {76, std::uint8_t{8}}, {149, std::uint8_t{9}}, {150, std::uint8_t{9}}};
    hood->lotBuildings = {{149, 76}, {150, 76}};
    hood->apartments[76] = {{149, 10, 0x12, 0}, {150, 9, 3, 7}};
    ts2::sim::World world;
    world.setNeighborhood(hood);
    std::array<std::int16_t, 8> temps{};
    ts2::sim::ScriptCall call;
    call.world = &world;
    call.temps = &temps;
    CHECK(runtime->run("Linked", call) && call.returnValue);
    CHECK(temps[0] == 149 && temps[1] == 150 && temps[2] == 1009 && temps[3] == 3 && temps[4] == 0 && temps[5] == 760);
    ts2::sim::ScriptCall noLot;
    noLot.world = &world;
    CHECK(!runtime->run("NoLot", noLot) && noLot.errorCode == 0x9B);
    // An apartment whose building chain loops gives nothing rather than running on.
    hood->lotTypes[76] = 9;
    hood->lotBuildings[76] = 149;
    CHECK(world.lotApartments(149).empty());
}

// What scripts change of lots and of a family's vacation is read back at once and written by a save,
// the lot's other fields kept: an apartment's changes of a tenant land in its building.
void lotChangesOfScriptsAreSaved() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Change", R"(
        local n = Neighborhood.new()
        n:setLotOwner(5, 8)
        n:setMaxApartments(76, 3)
        n:setAptMaxRent(76, 2282)
        n:setAptMinRent(76, 1972)
        local known = n:setAptControlRoom(149, 9, 18) and n:setRoommateId(76, 9, 7)
        local unknown = n:setAptControlRoom(149, 77, 18) or n:setRoommateId(5, 9, 7)
        SetTemp(0, n:getLotOwner(5))
        SetTemp(1, n:getApartmentLinkedControlRooms(76)[1])
        SetTemp(2, n:getLotValue(5) / 1000)
        local f = CachedFamily.new(9)
        f:setVacationLotId(5)
        SetTemp(3, f:getVacationLotId() * 10 + f:getCurrentLotId())
        SetScriptReturnValue(known and not unknown)
    )"), compileScript("Back", R"(
        local f = CachedFamily.new(9)
        f:setVacationLotId(0)
        SetTemp(3, f:getVacationLotId() * 1000 + f:getCurrentLotId())
    )"), compileScript("NoLot", "Neighborhood.new():setLotOwner(77, 8)"), compileScript("NoValue", "Neighborhood.new():getLotValue(76)")});
    CHECK(runtime->problems.empty());
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->lotTypes = {{5, std::uint8_t{0}}, {12, std::uint8_t{0}}, {76, std::uint8_t{8}}, {149, std::uint8_t{9}}};
    hood->lotBuildings = {{149, 76}};
    hood->apartments[76] = {{150, 10, 2, 0}, {149, 9, 3, 0}};
    hood->familyLots[9] = 149;
    ts2::sim::World world;
    world.setNeighborhood(hood);
    world.setLotNumber(12);
    std::array<std::int16_t, 8> temps{};
    ts2::sim::ScriptCall call;
    call.world = &world;
    call.temps = &temps;
    call.lotWorth = [](std::int32_t lot) { return lot == 5 ? std::optional<std::int32_t>(24000) : std::nullopt; };
    CHECK(runtime->run("Change", call) && call.returnValue);
    CHECK(temps[0] == 8 && temps[1] == 18 && temps[2] == 24 && temps[3] == 55);
    for (const char* name : {"NoLot", "NoValue"}) {
        ts2::sim::ScriptCall bad;
        bad.world = &world;
        CHECK(!runtime->run(name, bad) && bad.errorCode == 0x9B);
    }

    ts2::nhood::LotDescriptionRecord shop, stay, building;
    shop.own.name = "Shop";
    shop.owner = 3;
    stay.own.flags = 0x80;
    building.own.rest.fill(1);
    building.entries = {{150, 10, 2, 0}, {149, 9, 3, 0}};
    ts2::fami::Family family;
    family.version = ts2::fami::kWrittenVersion;
    family.lot = 149;
    family.currentLot = 149;
    ts2::dbpf::PackageImage image;
    const auto put = [&](std::uint32_t type, std::uint32_t instance, const std::vector<std::uint8_t>& bytes) {
        image.dataOrder.push_back(image.resources.size());
        image.resources.push_back(ts2::dbpf::storeResource({type, 0xFFFFFFFF, instance, 0}, bytes));
    };
    put(ts2::nhood::kLotDescriptionType, 5, ts2::nhood::writeLotDescriptionRecord(shop));
    put(ts2::nhood::kLotDescriptionType, 12, ts2::nhood::writeLotDescriptionRecord(stay));
    put(ts2::nhood::kLotDescriptionType, 76, ts2::nhood::writeLotDescriptionRecord(building));
    put(ts2::fami::kType, 9, ts2::fami::write(family));
    const auto body = [&](std::size_t i) {
        const auto& r = image.resources[i];
        return r.compressed ? ts2::qfs::decompress(r.bytes) : r.bytes;
    };
    auto elsewhere = image;
    CHECK(ts2::sim::fillNeighborhoodPackage(image, {}, 12, world, {}).changedLots == 3);
    const auto shopAfter = ts2::nhood::readLotDescriptionRecord(body(0));
    CHECK(shopAfter && shopAfter->owner == 8 && shopAfter->own.name == "Shop");
    const auto stayAfter = ts2::nhood::readLotDescriptionRecord(body(1));
    CHECK(stayAfter && stayAfter->own.flags == 0xC0);
    const auto buildingAfter = ts2::nhood::parseLotDescription(body(2));
    CHECK(buildingAfter.apartments == 3 && buildingAfter.highestRent == 2282 && buildingAfter.lowestRent == 1972);
    CHECK(buildingAfter.tenants.size() == 2 && buildingAfter.tenants[0].controlRoom == 2 && buildingAfter.tenants[1].controlRoom == 18 &&
          buildingAfter.tenants[1].roommate == 7 && buildingAfter.tenants[0].roommate == 0);
    const auto familyAfter = ts2::fami::parse(body(3));
    CHECK(familyAfter.vacationLot == 5 && familyAfter.currentLot == 5 && familyAfter.lot == 149);
    // Another neighborhood's package takes only the lots.
    CHECK(ts2::sim::saveLotChanges(elsewhere, world) == 3 && elsewhere.resources[3].bytes == ts2::dbpf::storeResource({}, ts2::fami::write(family)).bytes);

    // Back home, the lot it stayed at loses its mark.
    CHECK(runtime->run("Back", call) && temps[3] == 149);
    CHECK(world.lotChanges().at(5).flagsCleared == 0x40);
}

void lotsHaveAClass() {
    MemoryCodeSource code;
    auto controller = typed(0x0CCA243B);
    code.addObjectType(kObjectGroup, controller);
    const auto run = [&](std::int32_t lot, std::shared_ptr<ts2::sim::SavedNeighborhood> hood, auto step) {
        ts2::sim::World world;
        world.setNeighborhood(hood);
        world.setLotNumber(lot);
        std::vector<std::int16_t> globals(60, 0);
        step(world, globals);
        return std::tuple(world.lotStanding(lot), static_cast<int>(globals[59]), world.lotChanges());
    };
    const auto load = [&](ts2::sim::World& world, std::vector<std::int16_t>& globals) { ts2::sim::classLoadedLot(world, code, globals); };
    const auto place = [](ts2::sim::SavedNeighborhood& hood, std::int32_t lot, std::uint8_t type, std::int32_t x, std::uint32_t standing) {
        hood.lotTypes[lot] = type;
        hood.lotRects[lot] = {x, 40, x + 3, 43};
        hood.lotNeighborhoods[lot] = 1;
        hood.lotStandings[lot] = {standing, false};
    };
    auto shops = std::make_shared<ts2::sim::SavedNeighborhood>();
    place(*shops, 10, 1, 20, 0);
    place(*shops, 11, 1, 28, 5);
    CHECK(std::get<1>(run(10, shops, load)) == 0);
    code.addConstants(kObjectGroup, 0x101B, {50, 100, 0, 1000, 1000, 0, 30, 60, 1000, 0, 20, 2000, 75, 0, 0, 150, 300, 0, 1000, 1000, 0,
                                             21, 22, 23, 24, 45, 75, 0, 1000, 1000, 0});

    const auto [standing, flag, changes] = run(10, shops, load);
    CHECK(standing == 78000 && flag == 0x4000);
    CHECK(changes.at(10).flagsSet == 0x4000 && changes.at(10).flagsCleared == 0x3000 && changes.at(10).standing == std::pair(78000u, true));
    ts2::nhood::LotInfoRecord info;
    info.flags = 0x2023;
    ts2::sim::applyLotChanges(info, changes.at(10));
    CHECK(info.flags == 0x4023 && info.rest[17] == 0xB0 && info.rest[18] == 0x30 && info.rest[19] == 1 && info.rest[21] == 1);

    auto far = std::make_shared<ts2::sim::SavedNeighborhood>(*shops);
    place(*far, 11, 1, 29, 0);
    CHECK(std::get<0>(run(10, far, load)) == 60000 && std::get<1>(run(10, far, load)) == 0x2000);
    auto mixed = std::make_shared<ts2::sim::SavedNeighborhood>(*shops);
    place(*mixed, 11, 0, 22, 30000);
    place(*mixed, 12, 0, 23, 0);
    place(*mixed, 13, 8, 23, 900000);
    CHECK(std::get<0>(run(10, mixed, load)) == 51000);
    mixed->lotNeighborhoods[11] = 2;
    CHECK(std::get<0>(run(10, mixed, load)) == 60000);

    auto home = std::make_shared<ts2::sim::SavedNeighborhood>();
    place(*home, 5, 0, 20, 0);
    home->familyLots[4] = 5;
    home->familyMembers[4] = {1, 2};
    const auto save = [&](ts2::sim::World& world, std::vector<std::int16_t>& globals) {
        ts2::sim::classSavedLot(world, code, globals, 30, 140000);
    };
    CHECK(std::get<0>(run(5, home, save)) == 136600 && std::get<1>(run(5, home, save)) == 0x4000);
    home->lotStandings[5] = {40000, true};
    CHECK(std::get<0>(run(5, home, save)) == 40000 && std::get<1>(run(5, home, save)) == 0x1000);

    auto street = std::make_shared<ts2::sim::SavedNeighborhood>();
    place(*street, 36, 0, 20, 37518);
    place(*street, 47, 1, 24, 0);
    place(*street, 73, 1, 16, 0);
    street->familyLots[3] = 36;
    street->familyMembers[3] = {1, 2, 3};
    CHECK(std::get<0>(run(36, street, load)) == 37518 && std::get<1>(run(36, street, load)) == 0x2000);
    const auto loadAndSave = [&](ts2::sim::World& world, std::vector<std::int16_t>& globals) {
        ts2::sim::classLoadedLot(world, code, globals);
        ts2::sim::classSavedLot(world, code, globals, 30, 21777);
    };
    CHECK(std::get<0>(run(36, street, loadAndSave)) == 37548 && std::get<1>(run(36, street, loadAndSave)) == 0x1000);

    auto flats = std::make_shared<ts2::sim::SavedNeighborhood>();
    place(*flats, 76, 8, 20, 0);
    place(*flats, 149, 9, 20, 0);
    flats->lotBuildings = {{149, 76}};
    flats->apartments[76] = {{150, 10, 2, 0}, {149, 9, 3, 0}};
    flats->familyLots = {{9, 149}, {10, 150}};
    CHECK(std::get<0>(run(149, flats, save)) == 66600 && std::get<1>(run(149, flats, save)) == 0x1000);
}

// Scripts make, read, change and remove a lot's business, and a save writes it into the package that
// places the lot.
void scriptsKeepBusinesses() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Open", R"(
        local had = nBusiness.LotHasBusiness(5)
        local made = nBusiness.CreateBusiness(5)
        local b = BusinessInfo.new(5)
        b:setRank(3)
        b:setHighestRank(4)
        b:setWholesaleMultiplier(0.5)
        b:setBusinessFlags(4294967295)
        local day = b:getCurrentPnLData()
        day:setHoursInPeriod(6)
        day:spendAmount(6, 500)
        day:refundAmount(1, 800)
        local profit, income, expenses, hours = b:getTotals()
        SetTemp(0, profit)
        SetTemp(1, income)
        SetTemp(2, expenses)
        SetTemp(3, hours)
        local c = b:addCustomer(8)
        c:setLoyalty(250)
        b:addCustomer(8):setLoyaltyStars(2)
        c:addUsedObjectGUID(111)
        c:addUsedObjectGUID(222)
        SetTemp(4, c:returnUsedObjectGUIDs()[1] * 10 + c:getUsedObjectGUID(0) / 111)
        b:addEmployee(-3):setFairWage(57)
        SetTemp(5, b:getEmployeeIds()[1] * 1000 + b:getAllCustomerData()[8]:getLoyalty())
        SetTemp(6, b:getAllEmployeeData()[-3]:getId())
        SetScriptReturnValue(not had and made and nBusiness.LotHasBusiness(5) and b:isCustomer(8) and not b:isEmployee(8)
            and b:getBusinessFlags() == 4294967295 and b:getWholesaleMultiplier() == 0.5)
    )"), compileScript("Close", "SetScriptReturnValue(nBusiness.RemoveBusiness(5) and not nBusiness.RemoveBusiness(5))"),
                         compileScript("Twice", "nBusiness.CreateBusiness(5)"), compileScript("NoLot", "nBusiness.LotHasBusiness(99)"),
                         compileScript("NoBusiness", "BusinessInfo.new(12)"), compileScript("Direct", "CustomerData.new(5)"),
                         compileScript("Gone", R"(
        local b = BusinessInfo.new(5)
        local c = b:getCustomerDataById(8)
        b:removeCustomer(8)
        c:getLoyalty()
    )"), compileScript("NoCustomer", "BusinessInfo.new(5):getCustomerDataById(77)"),
                         compileScript("WrongSelf", "BusinessInfo.getRank(CachedFamily)"),
                         compileScript("BadIndex", "BusinessInfo.new(5):getCustomerDataById(8):getUsedServiceId(10)"),
                         compileScript("NotOwned", "SetScriptReturnValue(nBusiness.LotHasBusiness(99))")});
    CHECK(runtime->problems.empty());
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->lotTypes = {{5, std::uint8_t{0}}, {12, std::uint8_t{0}}};
    hood->businesses[12] = std::nullopt;  // a record that can't be read
    ts2::sim::World world;
    world.setNeighborhood(hood);
    CHECK(!world.createBusiness(12) && world.changedBusinesses().empty());
    std::array<std::int16_t, 8> temps{};
    ts2::sim::ScriptCall call;
    call.world = &world;
    call.temps = &temps;
    // Without Open for Business no lot has one, whatever the lot.
    runtime->installedPacks = 1;
    CHECK(runtime->run("NotOwned", call) && !call.returnValue);
    runtime->installedPacks = 1 | 8;
    CHECK(runtime->run("Open", call) && call.returnValue);
    CHECK(temps[0] == 300 && temps[1] == 800 && temps[2] == 500 && temps[3] == 6);
    CHECK(temps[4] == 2221 && temps[5] == -2750 && temps[6] == -3);
    for (const char* name : {"Twice", "NoLot", "NoBusiness", "Direct", "NoCustomer", "WrongSelf", "BadIndex"}) {
        ts2::sim::ScriptCall bad;
        bad.world = &world;
        CHECK(!runtime->run(name, bad) && bad.errorCode == 0x9B);
    }

    ts2::dbpf::PackageImage places, other;
    const auto put = [](ts2::dbpf::PackageImage& image, std::uint32_t type, std::uint32_t instance, const std::vector<std::uint8_t>& bytes) {
        image.dataOrder.push_back(image.resources.size());
        image.resources.push_back(ts2::dbpf::storeResource({type, 0xFFFFFFFF, instance, 0}, bytes));
    };
    put(places, ts2::nhood::kLotDescriptionType, 5, ts2::nhood::writeLotDescriptionRecord({}));
    put(other, ts2::nhood::kLotDescriptionType, 12, ts2::nhood::writeLotDescriptionRecord({}));
    const auto kept = [](const ts2::dbpf::PackageImage& image) {
        for (const auto& r : image.resources) {
            if (r.key.type == ts2::business::kType && r.key.instance == 5 && r.key.group == 0xFFFFFFFF) {
                return std::optional(ts2::business::parse(r.compressed ? ts2::qfs::decompress(r.bytes) : r.bytes));
            }
        }
        return std::optional<ts2::business::Business>{};
    };
    CHECK(ts2::sim::saveLotChanges(places, world) == 1 && ts2::sim::saveLotChanges(other, world) == 0 && !kept(other));
    CHECK(kept(places) == *world.business(5) && places.resources.size() == 2);
    // A neighbor the save leaves out is no customer either, and a second save replaces the record.
    CHECK(ts2::sim::saveBusinesses(places, world, {8}) == 1 && places.resources.size() == 2);
    CHECK(kept(places) && kept(places)->customers.empty() && kept(places)->employees.size() == 1);

    ts2::sim::ScriptCall gone;
    gone.world = &world;
    CHECK(!runtime->run("Gone", gone) && gone.errorCode == 0x9B);
    CHECK(runtime->run("Close", call) && call.returnValue && world.business(5) == nullptr);
    CHECK(ts2::sim::saveLotChanges(places, world) == 1 && !kept(places) && places.resources.size() == 1);
}

// What is spent and earned and the hours go into the books of the business on the lot being played:
// with Open for Business, at home or on a community lot the trip's household owns.
void businessBooksTheDay() {
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->lotTypes = {{5, std::uint8_t{1}}, {12, std::uint8_t{0}}};
    hood->lotIds = {5, 12};
    hood->lotOwners[5] = 8;
    hood->familyLots[9] = 12;
    hood->neighborIds = {8};
    hood->neighbors[8].personData.assign(0x50, 0);
    hood->neighbors[8].personData[0x3D] = 9;
    hood->businesses[5] = ts2::business::Business{};
    hood->businesses[12] = ts2::business::Business{};
    ts2::sim::World world;
    world.setNeighborhood(hood);
    world.setLotNumber(12);
    std::vector<std::int16_t> globals(0x60, 0);
    ts2::sim::setFunds(globals, 1000);
    ts2::sim::spendFunds(&world, globals, 3, 100);
    CHECK(ts2::sim::funds(globals) == 900 && world.changedBusinesses().empty());  // no Open for Business
    globals[ts2::sim::global::kGameEdition] = 8;
    ts2::sim::spendFunds(&world, globals, 3, 100);
    ts2::sim::spendFunds(&world, globals, 2, -50);
    ts2::sim::countBusinessHour(world, globals, false);
    CHECK(ts2::sim::funds(globals) == 850);
    const ts2::business::Business* home = world.business(12);
    CHECK(!world.householdBudget);
    CHECK(home->periods.back().amount(3) == 100 && home->periods.back().amount(2) == -50 && home->periods.back().hours == 1);
    // The hour that ends at midnight belongs to the day it ends.
    ts2::sim::countBusinessHour(world, globals, true);
    CHECK(home->periods.size() == 2 && home->periods[0].hours == 2 && home->periods[1].hours == 0);
    globals[ts2::sim::global::kGameEdition] = 0;
    world.householdBudget.emplace();
    ts2::sim::spendFunds(&world, globals, 3, 40);
    ts2::sim::spendFunds(&world, globals, 3, -10);
    CHECK(world.householdBudget->amounts[0][3] == 30 && home->periods.back().amount(3) == 0);
    globals[ts2::sim::global::kGameEdition] = 8;

    // On the shop's lot, owned by the trip's household or by someone else.
    world.setLotNumber(5);
    world.setLotType(1);
    ts2::sim::World::LotTrip trip{true, false, 1, 12};
    CHECK(world.tripOwnsLot(trip));
    world.setLotTrip(trip);
    CHECK(ts2::sim::currentBusiness(world, globals) == nullptr && !world.saveLotEnabled());
    trip.ownsLot = true;
    world.setLotTrip(trip);
    CHECK(ts2::sim::currentBusiness(world, globals) == world.business(5) && world.saveLotEnabled());
    world.pickGuestHousehold();
    CHECK(world.lotHousehold() == world.familyAtHomeOn(12) && world.lotHousehold());
    trip.homeLot = 13;
    CHECK(!world.tripOwnsLot(trip));
    CHECK(!world.tripOwnsLot({false, false, 1, 12}));
}

// CachedNeighbor:setName, setSurname and setBio change a Sim with a character file, saved later, and
// are error 0x9B for one without. addMemberClothing gives the family the Sim's outfits.
void scriptsRenameSims() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Rename", R"(
        local n = CachedNeighbor.new(8)
        n:setName("Servo")
        n:setSurname("Goth")
        n:setBio("Beep.")
        local f = CachedFamily.new(3)
        SetScriptReturnValue(f:addMemberClothing(8) and not f:addMemberClothing(77))
    )"), compileScript("NotOwn", "CachedNeighbor.new(9):setName('Servo')")});
    CHECK(runtime->problems.empty());
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {8, 9};
    hood->neighbors[8].guid = 0x0D000008;
    hood->neighbors[9].guid = 0x0D000009;
    hood->familyLots[3] = 1;
    ts2::sim::World world;
    world.setNeighborhood(hood);
    world.setHasCharacterFile([](std::int16_t neighbor) { return neighbor == 8; });
    const ts2::scenegraph::Link top{0xEBCF3E27, 1, 2, 3};
    world.setNeighborOutfits([&](std::int16_t) { return std::vector{top}; });
    ts2::sim::ScriptCall call;
    call.world = &world;
    CHECK(runtime->run("Rename", call) && call.returnValue);
    CHECK(world.neighborFirstName(8) == "Servo" && world.neighborSurname(8) == "Goth" && world.neighborBio(8) == "Beep.");
    CHECK(world.renamedFirstNames().contains(8) && world.renamedSurnames().contains(8));
    CHECK(world.familyWardrobe(3).size() == 1 && world.familyWardrobeHas(3, top));
    ts2::sim::ScriptCall notOwn;
    notOwn.world = &world;
    CHECK(!runtime->run("NotOwn", notOwn) && notOwn.errorCode == 0x9B && !world.neighborFirstName(9));
}

// Inventory:copyToken copies a token from another inventory. createTokenFromObject archives an object
// that stays on the lot, also once it is sold, and getTokenArchiveGUIDS names what the archive holds.
void inventoryScriptsCopyTokensAndObjects() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Copy", R"(
        local to = Inventory.new(Inventory.kTypeLot, 10)
        local from = Inventory.new(Inventory.kTypeNeighbor, 8)
        from:addTokenWithCategory(4242, 3, 5, 6)
        local copied = to:copyToken(0, Inventory.kTypeNeighbor, 8) and from:copyToken(0)
        local missing = to:copyToken(4, Inventory.kTypeNeighbor, 8)
        local token = to:getSingularTokensByCategory(3)[1]
        SetTemp(0, token:getProperty(2) * 10 + from:countTokens() + table.getn(from:getSingularTokensByCategory(3)))
        SetTemp(1, to:createTokenFromObject(GetTemp(7)))
        SetTemp(2, to:createTokenFromObject(999))
        SetTemp(3, table.getn(to:getTokenArchiveGUIDS(1)) * 10 + table.getn(to:getTokenArchiveGUIDS(2)))
        SetScriptReturnValue(copied and not missing and to:getTokenArchiveGUIDS(2)[1] == to:getTokenAtIndex(2):getGUID())
    )")});
    CHECK(runtime->problems.empty());
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Copy"});
    Instruction in;
    in.opcode = 0x007E;
    in.operands[0] = 0x30;
    in.operands[1] = 0x01;
    in.operands[2] = 1;
    in.operands[4] = 0x01;
    in.trueTarget = T;
    in.falseTarget = F;
    code.add(kObjectGroup, 0x1000, bhav({in}));
    auto record = std::make_shared<ts2::ngbh::Neighborhood>();
    record->neighbors[8];
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->record = record;
    hood->lotNeighborhoods[10] = 1;
    ts2::sim::World world;
    world.setScripts(runtime);
    world.setNeighborhood(hood);
    auto& fridge = world.create(kObjectGroup, typed(kFridgeGuid));
    auto& object = world.create(kObjectGroup, typed(kFridgeGuid));
    object.thread.temps[7] = fridge.id;
    Vm vm(code, {}, &world);
    CHECK(vm.run(object, 0x1000).outcome == Outcome::True);
    const auto& t = object.thread.temps;
    CHECK(t[0] == 64 && t[1] == 1 && t[2] == -1 && t[3] == 1);
    const auto& pending = world.pendingArchives();
    CHECK(pending.size() == 1 && pending[0].copied && pending[0].state.size() == 1 && !fridge.removed);
    CHECK(!world.inPendingArchive(fridge.id));
}

// nWorld.FindLocationForObject puts an object by another one, in its room and sight and clear of
// other objects by a tile. A missing object is error 0x9B.
void findLocationForObjectKeepsClear() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Find", "SetScriptReturnValue(nWorld.FindLocationForObject(GetTemp(0), GetTemp(1)))")});
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Find"});
    Instruction in;
    in.opcode = 0x007E;
    in.operands[0] = 0x30;
    in.operands[1] = 0x01;
    in.operands[2] = 1;
    in.operands[4] = 0x01;
    in.trueTarget = T;
    in.falseTarget = F;
    code.add(kObjectGroup, 0x1000, bhav({in}));
    ts2::sim::World world;
    world.setScripts(runtime);
    auto& near = world.create(kObjectGroup, typed(kFridgeGuid));
    near.tile = ts2::sim::Tile{3, 4, 1};
    near.x = 3 * 65536 + 32768;
    near.y = 4 * 65536 + 32768;
    near.level = 1;
    auto& placed = world.create(kObjectGroup, typed(kFridgeGuid));
    auto& runner = world.create(kObjectGroup, typed(kFridgeGuid));
    runner.thread.temps[0] = placed.id;
    runner.thread.temps[1] = near.id;
    // A wall runs along x = 3, on the near side of the first tiles tried.
    ts2::sim::WallTiles walls;
    walls.add(0, 3, 0, 3, 8);
    world.setSightWalls(walls);
    std::vector<float> borders;
    world.setObjectInTheWay([&](const ts2::sim::SimObject&, float x, float, std::int32_t, std::int16_t, float border) {
        borders.push_back(border);
        return x < 5.0f;
    });
    Vm vm(code, {}, &world);
    CHECK(vm.run(runner, 0x1000).outcome == Outcome::True);
    CHECK(placed.tile && placed.tile->x == 5 && placed.tile->level == 1);
    CHECK(!borders.empty() && std::ranges::all_of(borders, [](float b) { return b == 1.0f; }));
    world.setObjectInTheWay([](const ts2::sim::SimObject&, float, float, std::int32_t, std::int16_t, float) { return true; });
    const auto stays = placed.tile;
    CHECK(vm.run(runner, 0x1000).outcome == Outcome::False && placed.tile == stays);
    runner.thread.temps[1] = 999;
    CHECK(scriptRaisesError(world, [&] { return vm.run(runner, 0x1000); }));
}

// Neighborhood:getNIDsApartment gives the first apartment door, by id, that belongs to the neighbor:
// its attribute 13 is the neighbor's family below 32000, or attribute 15 is the neighbor's id. 0 for
// none, off apartment lots and for a neighbor the neighborhood doesn't have. isNeighborsApartment
// asks it of one door.
void neighborhoodFindsANeighborsApartmentDoor() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Door", "SetTemp(0, Neighborhood.new():getNIDsApartment(GetTemp(1)))"),
                        compileScript("Owns", "SetScriptReturnValue(Neighborhood.new():isNeighborsApartment(GetTemp(1), GetTemp(2)))")});
    CHECK(runtime->problems.empty());
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {8};
    hood->neighbors[8].guid = 0x80000008;
    hood->neighbors[8].personData.assign(231, 0);
    hood->neighbors[8].personData[0x3D] = 10;
    ts2::sim::World world;
    world.setNeighborhood(hood);
    world.setLotType(9);
    auto doorType = typed(kChairGuid);
    doorType.fields[0x4B] = 0xCC;
    doorType.fields[ts2::objd::field::kNumAttributes] = 17;
    auto& other = world.create(kObjectGroup, doorType);
    other.data[0x3B] = 0x1A;
    other.attributes[13] = 11;
    auto& door = world.create(kObjectGroup, doorType);
    door.data[0x3B] = 0x1A;
    door.attributes[13] = 10;
    std::array<std::int16_t, 8> temps{};
    temps[1] = 8;
    ts2::sim::ScriptCall call;
    call.world = &world;
    call.temps = &temps;
    CHECK(runtime->run("Door", call) && temps[0] == door.id);
    // isNeighborsApartment asks the same of one door.
    temps[2] = door.id;
    call.returnValue = false;
    CHECK(runtime->run("Owns", call) && call.returnValue);
    temps[2] = other.id;
    CHECK(runtime->run("Owns", call) && !call.returnValue);
    // A game family (32000 up) needs the neighbor's own id in attribute 15 as well.
    hood->neighbors[8].personData[0x3D] = 32001;
    door.attributes[13] = 32001;
    CHECK(runtime->run("Door", call) && temps[0] == 0);
    door.attributes[15] = 8;
    CHECK(runtime->run("Door", call) && temps[0] == door.id);
    world.setLotType(0);
    CHECK(runtime->run("Door", call) && temps[0] == 0);
    world.setLotType(9);
    temps[1] = 9;
    CHECK(runtime->run("Door", call) && temps[0] == 0);
}

// LightingManager:setPlacementRoomLightPercent sets a room's light percent over the lot's saved ones,
// unchecked, and returns true. Rooms without one are at 100, and the outdoors (room 0) always is.
void lightingManagerSetsRoomLightPercents() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Dim", "SetScriptReturnValue(LightingManager.new():setPlacementRoomLightPercent(GetTemp(0), GetTemp(1)))")});
    CHECK(runtime->problems.empty());
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->lotRoomLights[149] = {{std::int16_t{2}, std::int16_t{40}}, {std::int16_t{5}, std::int16_t{0}}};
    ts2::sim::World world;
    world.setNeighborhood(hood);
    world.setLotNumber(149);
    ts2::wallgraph::WallGraph regions = squareRoom(false);
    for (auto& wall : regions.walls) {
        wall.rightRoom = 3;
    }
    ts2::sim::RoomMap rooms(squareRoom(true));
    rooms.assignLayer(0, ts2::sim::RoomMap(regions));
    world.setRooms(std::move(rooms));
    CHECK(world.roomLightPercent(2) == 40 && world.roomLightPercent(3) == 100 && world.roomLightPercent(0) == 100);
    std::array<std::int16_t, 8> temps{6, 150};
    ts2::sim::ScriptCall call;
    call.world = &world;
    call.temps = &temps;
    call.returnValue = false;
    CHECK(runtime->run("Dim", call) && call.returnValue);
    CHECK(world.roomLightPercent(3) == 150 && world.roomLightPercent(6) == 100 && world.roomLightPercent(2) == 40 && world.roomLightsVersion() == 1);
    CHECK(world.roomLightPercents().size() == 3 && hood->lotRoomLights[149].size() == 2);
    temps = {99, 40};
    CHECK(runtime->run("Dim", call) && call.returnValue && world.roomLightPercents().size() == 3);
}

// CachedFamily.new takes a family of the neighborhood (error 0x9A for any other), whose id, three
// saved lots and last saved funds its getters read. A save during the run sets the funds. A script
// may mark its result cacheable, and naming a temp past 7 is error 2.
void cachedFamilyReadsTheSavedLots() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Family", R"(
        local family = CachedFamily.new(3)
        SetTemp(0, family:getId())
        SetTemp(1, family:getLotId())
        SetTemp(2, family:getCurrentLotId())
        SetTemp(3, family:getVacationLotId())
        SetCacheable(true)
        SetCacheableTemps(4)
        SetTemp(4, family:getLastSavedFunds())
        SetTemp(5, family:getFunds())
        SetTemp(6, family:IsAFamilyInThisLot(12) * 10 + family:IsAFamilyInThisLot(10))
        local ok = family:getName() == "Broke" and family:isNeighborInFamily(8) and not family:isNeighborInFamily(9)
        SetTemp(7, ok and 1 or 0)
        SetScriptReturnValue(true)
    )"), compileScript("Missing", "CachedFamily.new(4)"), compileScript("BadTemp", "SetCacheableTemps(0, 8)")});
    CHECK(runtime->problems.empty());
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Family", "Missing", "BadTemp"});
    Instruction in;
    in.opcode = 0x007E;
    in.operands[4] = 0x01;
    in.trueTarget = T;
    in.falseTarget = F;
    in.operands[0] = 0x30;
    in.operands[1] = 0x01;
    for (std::uint8_t i = 1; i <= 3; ++i) {
        in.operands[2] = i;
        code.add(kObjectGroup, static_cast<std::uint16_t>(0x0FFF + i), bhav({in}));
    }
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->familySavedFunds[3] = 1234;
    hood->familyLots[3] = 10;
    hood->familyCurrentLots[3] = 12;
    hood->familyVacationLots[3] = 77;
    hood->familyFunds[3] = 900;
    hood->familyNames[3] = "Broke";
    hood->familyMembers[3] = {0x0D000008};
    hood->neighborIds = {8, 9};
    hood->neighbors[8].guid = 0x0D000008;
    hood->neighbors[9].guid = 0x0D000009;
    // Also staying on lot 12, but listed after family 3.
    hood->familyLots[2] = 10;
    hood->familyCurrentLots[2] = 12;
    ts2::sim::World world;
    world.setScripts(runtime);
    world.setNeighborhood(hood);
    auto& object = world.create(kObjectGroup, typed(kFridgeGuid));
    Vm vm(code, {}, &world);
    CHECK(vm.run(object, 0x1000).outcome == Outcome::True);
    const auto& t = object.thread.temps;
    CHECK(t[0] == 3 && t[1] == 10 && t[2] == 12 && t[3] == 77 && t[4] == 1234);
    CHECK(t[5] == 900 && t[6] == 29 && t[7] == 1);
    CHECK(scriptRaisesError(world, [&] { return vm.run(object, 0x1001); }));
    world.setFamilyLastSavedFunds(3, 500);
    CHECK(vm.run(object, 0x1000).outcome == Outcome::True && object.thread.temps[4] == 500);
    CHECK(world.familyLastSavedFunds(3) == 500 && !world.familyLastSavedFunds(4));
    CHECK(scriptRaisesError(world, [&] { return vm.run(object, 0x1002); }));
}

// ObjectDefinition.new takes the GUID of an object type (error 0x7A for any other), and getField and
// get32BitField both read its fields as GetObjectDefinitionField does (error 0x23 past them).
void objectDefinitionReadsFields() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Fields", R"(
        local definition = ObjectDefinition.new(1817229926)
        SetTemp(0, definition:getField(9))
        SetTemp(1, definition:get32BitField(9))
        SetTemp(2, definition:get32BitField(203) / 65536)
        SetScriptReturnValue(true)
    )"), compileScript("MissingType", "ObjectDefinition.new(5)"),
           compileScript("BadField", "ObjectDefinition.new(1817229926):getField(108)")});
    CHECK(runtime->problems.empty());
    MemoryCodeSource code;
    auto fridgeType = typed(kFridgeGuid);
    fridgeType.fields[0x47] = 7;
    code.addObjectType(kObjectGroup, fridgeType);
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Fields", "MissingType", "BadField"});
    Instruction in;
    in.opcode = 0x007E;
    in.operands[4] = 0x01;
    in.trueTarget = T;
    in.falseTarget = F;
    in.operands[0] = 0x30;
    in.operands[1] = 0x01;
    for (std::uint8_t i = 1; i <= 3; ++i) {
        in.operands[2] = i;
        code.add(kObjectGroup, static_cast<std::uint16_t>(0x0FFF + i), bhav({in}));
    }
    ts2::sim::World world;
    world.setScripts(runtime);
    auto& object = world.create(kObjectGroup, fridgeType);
    Vm vm(code, {}, &world);
    CHECK(vm.run(object, 0x1000).outcome == Outcome::True);
    const auto& t = object.thread.temps;
    CHECK(t[0] == 4 && t[1] == 4 && t[2] == 7);
    CHECK(scriptRaisesError(world, [&] { return vm.run(object, 0x1001); }));
    CHECK(scriptRaisesError(world, [&] { return vm.run(object, 0x1002); }));
}

// CachedFamily:getMembers lists the neighbor ids of the family's Sims in its order, without members
// who have no neighbor or exist only in family trees. getNumMembers counts every member.
void cachedFamilyListsItsMembers() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Members", R"(
        local family = CachedFamily.new(3)
        local members = family:getMembers()
        SetTemp(0, table.getn(members))
        SetTemp(1, members[1])
        SetTemp(2, members[2])
        SetTemp(3, family:getNumMembers())
        SetScriptReturnValue(true)
    )")});
    CHECK(runtime->problems.empty());
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(0x0D000005, 0x11));
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Members"});
    code.add(kObjectGroup, 0x1000, bhav({luaScriptCall(1)}));
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {3, 5, 8};
    hood->neighbors[3].guid = 0x0D000003;
    hood->neighbors[5].guid = 0x0D000005;
    hood->neighbors[8].guid = 0x0D000008;
    hood->familyLots[3] = 10;
    hood->familyMembers[3] = {0x0D000008, 0x0D000099, 0x0D000005, 0, 0x0D000003};
    ts2::sim::World world;
    world.setScripts(runtime);
    world.setNeighborhood(hood);
    auto& object = world.create(kObjectGroup, typed(kFridgeGuid));
    Vm vm(code, {}, &world);
    CHECK(vm.run(object, 0x1000).outcome == Outcome::True);
    const auto& t = object.thread.temps;
    CHECK(t[0] == 2 && t[1] == 8 && t[2] == 3 && t[3] == 5);
}

// CachedPerson:getFriendsRequiredForPromtion: the career's friends for the next level less the
// credits of the Sim's neighbor tokens, never below 0, and 0 past the table's end or with no career.
void friendsForPromotionCountTokenCredits() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Friends", R"(
        SetTemp(0, CachedPerson.new(GetStackObjectId()):getFriendsRequiredForPromtion())
        SetScriptReturnValue(true)
    )")});
    CHECK(runtime->problems.empty());
    constexpr std::uint32_t kCareer = 0x0C000001, kOtherCareer = 0x0C000002;
    constexpr std::uint32_t kCredit = 0x53FEA775, kDebit = 0x74BF3B69;
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(kCareer));
    code.addConstants(kObjectGroup, 0x1003, {0, 0, 1, 4, 6});
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Friends"});
    code.add(kObjectGroup, 0x1000, bhav({luaScriptCall(1)}));
    ts2::sim::World world;
    world.setScripts(runtime);
    world.setNeighborhood(std::make_shared<ts2::sim::SavedNeighborhood>());
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    sim.personData[0x1F] = 8;
    sim.personData[0x59] = static_cast<std::int16_t>(kCareer & 0xFFFF);
    sim.personData[0x5A] = static_cast<std::int16_t>(kCareer >> 16);
    sim.thread.stackObjectId = sim.id;
    auto& tokens = world.inventory(ts2::sim::InventoryKind::Neighbor, 8)->singular;
    const auto token = [&](std::uint32_t guid, std::vector<std::int16_t> values, std::uint16_t flags = 0, std::uint16_t category = 0) {
        tokens.push_back(std::make_shared<ts2::sim::InventoryToken>(ts2::sim::InventoryToken{guid, flags, 0, 0, category, std::move(values)}));
    };
    const auto low = static_cast<std::int16_t>(kCareer & 0xFFFF), high = static_cast<std::int16_t>(kCareer >> 16);
    token(kCredit, {0, static_cast<std::int16_t>(kOtherCareer & 0xFFFF), high});  // 1
    token(kCredit, {2, low, high});                                                // 1, its career
    token(kCredit, {1, low, high});                                                // 2
    token(kCredit, {3, low, high});                                                // none
    token(kCredit, {0}, 1);                                                        // flags set: none
    token(kDebit, {});                                                             // -1
    token(kDebit, {}, 0, 2);                                                       // category set: none
    Vm vm(code, {}, &world);
    const auto friendsAtLevel = [&](std::int16_t level) {
        sim.personData[0x39] = level;
        CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
        return sim.thread.temps[0];
    };
    CHECK(friendsAtLevel(2) == 1);
    CHECK(friendsAtLevel(3) == 3);
    CHECK(friendsAtLevel(1) == 0);
    CHECK(friendsAtLevel(4) == 0);
    sim.personData[0x5A] = 0;
    sim.personData[0x59] = 0;
    CHECK(friendsAtLevel(2) == 0);
}

// CachedPerson:unlockVacationCollectible(n) sets bit n - 1 of the Sim's 64 collectible bits and
// returns true. Above 32 it sets bit n - 33 of the upper half, wrapping as the game's shift does.
void unlockVacationCollectibleSetsItsBit() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Unlock", R"(
        local p = CachedPerson.new(GetStackObjectId())
        if p:unlockVacationCollectible(1) and p:unlockVacationCollectible(5) and
           p:unlockVacationCollectible(33) and p:unlockVacationCollectible(64) and
           p:unlockVacationCollectible(66) then
            SetScriptReturnValue(true)
        end
    )")});
    CHECK(runtime->problems.empty());
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Unlock"});
    code.add(kObjectGroup, 0x1000, bhav({luaScriptCall(1)}));
    ts2::sim::World world;
    world.setScripts(runtime);
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    sim.thread.stackObjectId = sim.id;
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    CHECK(sim.vacationCollectibles[0] == 0x11u && sim.vacationCollectibles[1] == 0x80000003u);
}

// Neighborhood:isApartmentResident: a Sim with person data 0x20 = 8, only on apartment lots (types 8
// and 9). Other Sims and objects that aren't Sims are not.
void apartmentResidentsAreSimsOfType8OnApartmentLots() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Residents", R"(
        local hood = Neighborhood.new()
        SetTemp(0, (hood:isApartmentResident(1) and 1 or 0) + (hood:isApartmentResident(2) and 10 or 0) +
                   (hood:isApartmentResident(3) and 100 or 0) + (hood:isApartmentResident(99) and 1000 or 0))
        SetScriptReturnValue(true)
    )")});
    CHECK(runtime->problems.empty());
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Residents"});
    Instruction in = luaScriptCall(1);
    code.add(kObjectGroup, 0x1000, bhav({in}));
    ts2::sim::World world;
    world.setScripts(runtime);
    auto& resident = world.create(kSimGroup, typed(0x51515151, ts2::sim::kPersonType));  // 1
    auto& visitor = world.create(kSimGroup, typed(0x51515152, ts2::sim::kPersonType));   // 2
    auto& chair = world.create(kObjectGroup, typed(kChairGuid));                          // 3
    resident.personData[0x20] = 8;
    visitor.personData[0x20] = 0;
    Vm vm(code, {}, &world);
    CHECK(vm.run(chair, 0x1000).outcome == Outcome::True && chair.thread.temps[0] == 0);
    world.setLotType(9);
    CHECK(vm.run(chair, 0x1000).outcome == Outcome::True && chair.thread.temps[0] == 1);
    world.setLotType(8);
    CHECK(vm.run(chair, 0x1000).outcome == Outcome::True && chair.thread.temps[0] == 1);
}

// GetNeighborRelationship gives a neighbor's variable towards another as the unsigned 32-bit value
// saved, false past the end. With `create` a missing variable is added as 0. A missing neighbor
// is error 0x37.
void neighborRelationshipsReadAsSaved() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Rel", R"(
        SetTemp(0, GetNeighborRelationship(1, 9, 1) / 16384)
        SetTemp(1, GetNeighborRelationship(1, 9, 2) == 4294967291 and 1 or 0)
        SetTemp(2, GetNeighborRelationship(1, 9, 5) == false and 1 or 0)
        SetTemp(3, GetNeighborRelationship(9, 1, 3, true) == 0 and 1 or 0)
        SetScriptReturnValue(true)
    )"), compileScript("Missing", "GetNeighborRelationship(1, 77, 0)")});
    CHECK(runtime->problems.empty());
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {1, 9};
    hood->relationships[{std::int16_t{1}, std::int16_t{9}}] = {10, 49152, -5};
    ts2::sim::World world;
    world.setNeighborhood(hood);
    std::array<std::int16_t, 8> temps{};
    ts2::sim::ScriptCall call;
    call.world = &world;
    call.temps = &temps;
    CHECK(runtime->run("Rel", call));
    CHECK(temps[0] == 3 && temps[1] == 1 && temps[2] == 1 && temps[3] == 1);
    CHECK(world.neighborRelationshipSize(9, 1) == 4);
    ts2::sim::ScriptCall missing;
    missing.world = &world;
    CHECK(!runtime->run("Missing", missing) && missing.errorCode == 0x37);
}

// SetNeighborRelationship sets a variable as a 16-bit number, adding missing ones as 0 first. A
// negative index sets nothing, and a missing neighbor is error 0x37.
void neighborRelationshipsAreSet() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Set", R"(
        SetNeighborRelationship(1, 9, 1, 70000)
        SetNeighborRelationship(9, 1, 2, -3)
        SetNeighborRelationship(9, 1, -1, 5)
        SetScriptReturnValue(true)
    )"), compileScript("Missing", "SetNeighborRelationship(1, 77, 0, 1)")});
    CHECK(runtime->problems.empty());
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {1, 9};
    hood->relationships[{std::int16_t{1}, std::int16_t{9}}] = {10, 20, 30};
    ts2::sim::World world;
    world.setNeighborhood(hood);
    std::array<std::int16_t, 8> temps{};
    ts2::sim::ScriptCall call;
    call.world = &world;
    call.temps = &temps;
    CHECK(runtime->run("Set", call));
    CHECK((world.neighborRelationship(1, 9) == std::vector<std::int32_t>{10, 4464, 30}));
    CHECK((world.neighborRelationship(9, 1) == std::vector<std::int32_t>{0, 0, -3}));
    ts2::sim::ScriptCall missing;
    missing.world = &world;
    CHECK(!runtime->run("Missing", missing) && missing.errorCode == 0x37);
}

// The room graph joins the rooms on the two sides of a wall a Sim may walk over (a walk-over fence)
// both ways. A room the room map lacks reaches nothing, and the start is always reached.
void roomGraphJoinsRoomsOverWalkOverFences() {
    const auto g = squareRoom(false);
    ts2::sim::World world;
    world.setRooms(ts2::sim::RoomMap(g));
    MemoryCodeSource code;
    const auto none = [](const ts2::sim::RoomLink&) { return false; };
    const auto walled = ts2::sim::roomGraph(world, code, {});
    CHECK((ts2::sim::reachableRooms(walled, world, 5, none) == std::set<std::int16_t>{5}));
    const std::vector<ts2::sim::WallPiece> fence{{g.points[0], g.points[1], 0x12345678}};
    const auto fenced = ts2::sim::roomGraph(world, code, fence);
    CHECK((ts2::sim::reachableRooms(fenced, world, 5, none) == std::set<std::int16_t>{0, 5}));
    CHECK((ts2::sim::reachableRooms(fenced, world, 0, none) == std::set<std::int16_t>{0, 5}));
    CHECK(ts2::sim::reachableRooms(fenced, world, 9, none).empty());
    CHECK(ts2::sim::reachableRooms(fenced, world, -1, none).empty());
}

// A portal is open without its check when bits 0x04 and 0x08 of its owner's object data 0x16 are
// clear. Otherwise the check decides. Ways go one way unless the graph has them both ways.
void reachableRoomsOpenPortalsByTheirFlags() {
    ts2::sim::World world;
    auto& open = world.create(kObjectGroup, definition("Open door", 0));
    auto& checked = world.create(kObjectGroup, definition("Checked door", 0));
    auto& shut = world.create(kObjectGroup, definition("Shut door", 0));
    checked.data[0x16] = 0x04;
    shut.data[0x16] = 0x08;
    ts2::sim::RoomGraph graph;
    for (const std::int32_t room : {1, 2, 3, 4, 5}) {
        graph.links[room];
    }
    graph.links[1].push_back({1, 2, 0, {}, {}});
    graph.links[2].push_back({2, 3, open.id, {}, {}});
    graph.links[3].push_back({3, 4, checked.id, {}, {}});
    graph.links[4].push_back({4, 5, shut.id, {}, {}});
    std::vector<std::int16_t> asked;
    const auto check = [&](const ts2::sim::RoomLink& link) {
        asked.push_back(link.owner);
        return link.owner == checked.id;
    };
    CHECK((ts2::sim::reachableRooms(graph, world, 1, check) == std::set<std::int16_t>{1, 2, 3, 4}));
    CHECK((asked == std::vector<std::int16_t>{checked.id, shut.id}));
    CHECK((ts2::sim::reachableRooms(graph, world, 3, check) == std::set<std::int16_t>{3, 4}));
}

// A portal links the rooms at its ends in each way one of its slots names the other. A multi-tile
// stair named one way links only that way, a modular stair's top part (OBJD type 12) both ways.
void roomGraphLinksPortalsAsTheirSlotsNameThem() {
    constexpr std::uint32_t kStairGuid = 0x5717A125, kModularGuid = 0x5717A126;
    MemoryCodeSource code;
    auto stair = typed(kStairGuid, 10);
    stair.fields[ts2::objd::field::kMultiTileMasterId] = 7;
    auto modular = typed(kModularGuid, 12);
    modular.fields[ts2::objd::field::kMultiTileMasterId] = 8;
    code.addObjectType(kObjectGroup, stair);
    code.addObjectType(kObjectGroup, modular);
    ts2::sim::World world;
    world.setRooms(ts2::sim::RoomMap(squareRoom(false)));
    auto& lead = world.create(kObjectGroup, stair);
    auto& top = world.create(kObjectGroup, modular);
    lead.data[0x1D] = 5;
    top.data[0x1D] = 5;
    const auto portal = [](std::int16_t owner, bool forward, bool backward) {
        ts2::sim::StairPortal p;
        p.owner = owner;
        p.from = {2.0f, 2.0f, 1, owner, 0, std::nullopt};  // inside the square, room 5
        p.to = {5.5f, 5.5f, 1, owner, 1, std::nullopt};    // the yard, room 0
        p.forward = forward;
        p.backward = backward;
        return p;
    };
    const auto none = [](const ts2::sim::RoomLink&) { return false; };
    const auto reach = [&](const std::vector<ts2::sim::StairPortal>& portals, std::int32_t from) {
        return ts2::sim::reachableRooms(ts2::sim::roomGraph(world, code, {}, portals), world, from, none);
    };
    CHECK((reach({portal(lead.id, true, false)}, 5) == std::set<std::int16_t>{0, 5}));
    CHECK((reach({portal(lead.id, true, false)}, 0) == std::set<std::int16_t>{0}));
    CHECK((reach({portal(lead.id, true, true)}, 0) == std::set<std::int16_t>{0, 5}));
    CHECK((reach({portal(top.id, true, false)}, 0) == std::set<std::int16_t>{0, 5}));
    lead.data[0x1D] = -1;  // an owner in no room gives no ways
    CHECK((reach({portal(lead.id, true, true)}, 5) == std::set<std::int16_t>{5}));
}

// CachedPerson:isAccessibleRoom(room): whether the Sim reaches the room from its own.
void cachedPersonsReachRooms() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Rooms", R"(
        local p = CachedPerson.new(GetStackObjectId())
        SetTemp(0, p:isAccessibleRoom(0) and 1 or 0)
        SetTemp(1, p:isAccessibleRoom(5) and 1 or 0)
        SetTemp(2, p:isAccessibleRoom(7) and 1 or 0)
        SetScriptReturnValue(true)
    )")});
    CHECK(runtime->problems.empty());
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Rooms"});
    code.add(kObjectGroup, 0x1000, bhav({luaScriptCall(1)}));
    const auto g = squareRoom(false);
    ts2::sim::World world;
    world.setScripts(runtime);
    world.setRooms(ts2::sim::RoomMap(g));
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    sim.data[0x1D] = 5;
    sim.thread.stackObjectId = sim.id;
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True);
    CHECK(sim.thread.temps[0] == 0 && sim.thread.temps[1] == 1 && sim.thread.temps[2] == 0);
    world.setRoomJoiningWalls({{g.points[0], g.points[1], 0x12345678}});
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True);
    CHECK(sim.thread.temps[0] == 1 && sim.thread.temps[1] == 1 && sim.thread.temps[2] == 0);
}

// Neighborhood:getLotOwner gives the owner its description names. A lot the neighborhood doesn't place is error 0x9B for both.
void neighborhoodReadsLotOwners() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Owner", R"(
        local n = Neighborhood.new()
        SetTemp(0, n:getLotOwner(29))
        SetTemp(1, n:getWitchLotType())
        SetTemp(2, (n:isHobbyFlagSet(29, 6) and 1 or 0) + (n:isHobbyFlagSet(29, 5) and 10 or 0) + (n:isHobbyFlagSet(10, 6) and 100 or 0))
        SetTemp(3, n:getLotName(29) == "Peerless Park" and 1 or 0)
        SetScriptReturnValue(true)
    )"), compileScript("NoLot", "Neighborhood.new():getLotOwner(99)"),
                       compileScript("NoHobby", "Neighborhood.new():isHobbyFlagSet(29, 11)")});
    CHECK(runtime->problems.empty());
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->lotTypes[10] = 0;
    hood->lotTypes[29] = 1;
    hood->lotTypes[40] = 10;
    hood->lotOwners = {{10, 0}, {29, 160}};
    hood->lotHobbies[29] = 0x20;
    hood->lotNames[29] = "Peerless Park";
    ts2::sim::World world;
    world.setNeighborhood(hood);
    world.setLotNumber(10);
    std::array<std::int16_t, 8> temps{};
    ts2::sim::ScriptCall call;
    call.world = &world;
    call.temps = &temps;
    CHECK(runtime->run("Owner", call) && temps[0] == 160 && temps[1] == 0);
    CHECK(temps[2] == 1 && temps[3] == 1);
    ts2::sim::ScriptCall noHobby;
    noHobby.world = &world;
    CHECK(!runtime->run("NoHobby", noHobby) && noHobby.errorCode == 0x9B);
    ts2::sim::ScriptCall noLot;
    noLot.world = &world;
    CHECK(!runtime->run("NoLot", noLot) && noLot.errorCode == 0x9B);
    world.setLotNumber(40);
    ts2::sim::ScriptCall witch;
    witch.world = &world;
    witch.temps = &temps;
    hood->lotNames[40] = "palace of neverending light";
    CHECK(runtime->run("Owner", witch) && temps[1] == 0);
    world.setWitchLotNames([] { return std::array<std::string, 2>{"Fortress of Eternal Darkness", "Palace of Neverending Light"}; });
    CHECK(runtime->run("Owner", witch) && temps[1] == 0);
    hood->lotNames[40] = "Palace of Neverending Light";
    CHECK(runtime->run("Owner", witch) && temps[1] == 2);
    hood->lotNames[40] = "Fortress of Eternal Darkness";
    CHECK(runtime->run("Owner", witch) && temps[1] == 1);
    hood->lotNames[40] = "My Lot";
    CHECK(runtime->run("Owner", witch) && temps[1] == 0);
}

// Neighborhood:getLotIdsInAllNeighborhoods lists the lots of the neighborhood and its
// sub-neighborhoods from key 1, getLotType gives a lot's type and getNeighborhoodIdFromLotId the
// neighborhood that places it. A lot without either is error 0x9B. The phone's "Count Community Lots"
// (Generic Sims Call 0x1B) counts the lots of type 1.
void neighborhoodListsLotsOfAllNeighborhoods() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Lots", R"(
        local n = Neighborhood.new()
        local ids = n:getLotIdsInAllNeighborhoods()
        SetTemp(0, table.getn(ids))
        SetTemp(1, ids[1] * 100 + ids[3])
        SetTemp(2, n:getLotType(29))
        SetTemp(3, n:getNeighborhoodIdFromLotId(40))
        SetScriptReturnValue(true)
    )"), compileScript("NoType", "Neighborhood.new():getLotType(99)"),
                       compileScript("NoHood", "Neighborhood.new():getNeighborhoodIdFromLotId(10)")});
    CHECK(runtime->problems.empty());
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->lotTypes[10] = 0;
    hood->lotTypes[29] = 1;
    hood->lotTypes[40] = 1;
    hood->lotNeighborhoods = {{29, 2}, {40, 7}};
    ts2::sim::World world;
    world.setNeighborhood(hood);
    std::array<std::int16_t, 8> temps{};
    ts2::sim::ScriptCall call;
    call.world = &world;
    call.temps = &temps;
    CHECK(runtime->run("Lots", call));
    CHECK(temps[0] == 3 && temps[1] == 1040 && temps[2] == 1 && temps[3] == 7);
    for (const char* name : {"NoType", "NoHood"}) {
        ts2::sim::ScriptCall missing;
        missing.world = &world;
        CHECK(!runtime->run(name, missing) && missing.errorCode == 0x9B);
    }
    CHECK(world.communityLotCount() == 2);
}

// kQuery_ForPartsofMultiTileObject lists every part of the given object's multi-tile object (they
// share the lead's id in object data 0x13), highest id first. An object that isn't multi-tile is an error.
void objectManagerListsMultiTileParts() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Parts", R"(
        local om = ObjectManager.new()
        local parts = om:getObjectIds(ObjectManager.kQuery_ForPartsofMultiTileObject, 2)
        SetTemp(0, table.getn(parts))
        SetTemp(1, parts[1] * 100 + parts[2] * 10 + parts[3])
        SetScriptReturnValue(true)
    )"), compileScript("NotMultiTile", "ObjectManager.new():getObjectIds(ObjectManager.kQuery_ForPartsofMultiTileObject, 4)")});
    CHECK(runtime->problems.empty());
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Parts", "NotMultiTile"});
    Instruction in;
    in.opcode = 0x007E;
    in.operands[4] = 0x01;
    in.trueTarget = T;
    in.falseTarget = F;
    in.operands[0] = 0x30;
    in.operands[1] = 0x01;
    for (std::uint8_t i = 1; i <= 2; ++i) {
        in.operands[2] = i;
        code.add(kObjectGroup, static_cast<std::uint16_t>(0x0FFF + i), bhav({in}));
    }
    ts2::sim::World world;
    world.setScripts(runtime);
    auto part = typed(kFridgeGuid);
    part.fields[ts2::objd::field::kMultiTileMasterId] = 7;
    for (int i = 0; i < 3; ++i) {
        world.create(kObjectGroup, part).data[0x13] = 1;  // ids 1-3, led by 1
    }
    world.create(kObjectGroup, typed(kChairGuid));          // id 4, on its own
    Vm vm(code, {}, &world);
    auto& me = *world.find(1);
    CHECK(vm.run(me, 0x1000).outcome == Outcome::True);
    CHECK(me.thread.temps[0] == 3 && me.thread.temps[1] == 321);
    CHECK(scriptRaisesError(world, [&] { return vm.run(me, 0x1001); }));
}

// getDistanceBetweenObjects gives the distance in tiles, as Get Distance To does, with a storey
// counting as 10 tiles. A missing object is an error.
void objectManagerGivesTheDistanceBetweenObjects() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Distance", R"(
        local om = ObjectManager.new()
        SetTemp(0, om:getDistanceBetweenObjects(1, 2) * 100)
        SetTemp(1, om:getDistanceBetweenObjects(1, 3))
        SetScriptReturnValue(true)
    )"), compileScript("Missing", "ObjectManager.new():getDistanceBetweenObjects(9, 1)")});
    CHECK(runtime->problems.empty());
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Distance", "Missing"});
    Instruction in;
    in.opcode = 0x007E;
    in.operands[4] = 0x01;
    in.trueTarget = T;
    in.falseTarget = F;
    in.operands[0] = 0x30;
    in.operands[1] = 0x01;
    for (std::uint8_t i = 1; i <= 2; ++i) {
        in.operands[2] = i;
        code.add(kObjectGroup, static_cast<std::uint16_t>(0x0FFF + i), bhav({in}));
    }
    ts2::sim::World world;
    world.setScripts(runtime);
    const auto place = [&](float x, float y, std::int16_t level) {
        auto& o = world.create(kObjectGroup, typed(kFridgeGuid));
        o.x = static_cast<std::int32_t>(x * 65536);
        o.y = static_cast<std::int32_t>(y * 65536);
        o.level = level;
        return &o;
    };
    auto& me = *place(1.5f, 1.5f, 1);  // 1
    place(4.5f, 5.5f, 1);              // 2, 3 by 4 tiles away
    place(1.5f, 1.5f, 2);              // 3, the storey above
    Vm vm(code, {}, &world);
    CHECK(vm.run(me, 0x1000).outcome == Outcome::True);
    CHECK(me.thread.temps[0] == 500);
    CHECK(me.thread.temps[1] == 10);
    CHECK(scriptRaisesError(world, [&] { return vm.run(me, 0x1001); }));
}

// getDirectionToObject gives one of 8 directions from the first object to the second, as Get
// Direction To does. A missing object is an error.
void objectManagerGivesTheDirectionToAnObject() {
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Direction", R"(
        local om = ObjectManager.new()
        SetTemp(0, om:getDirectionToObject(1, 2) * 100 + om:getDirectionToObject(2, 1) * 10 + om:getDirectionToObject(1, 3))
        SetScriptReturnValue(true)
    )"), compileScript("Missing", "ObjectManager.new():getDirectionToObject(1, 9)")});
    CHECK(runtime->problems.empty());
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Direction", "Missing"});
    Instruction in;
    in.opcode = 0x007E;
    in.operands[4] = 0x01;
    in.trueTarget = T;
    in.falseTarget = F;
    in.operands[0] = 0x30;
    in.operands[1] = 0x01;
    for (std::uint8_t i = 1; i <= 2; ++i) {
        in.operands[2] = i;
        code.add(kObjectGroup, static_cast<std::uint16_t>(0x0FFF + i), bhav({in}));
    }
    ts2::sim::World world;
    world.setScripts(runtime);
    const auto place = [&](float x, float y) {
        auto& o = world.create(kObjectGroup, typed(kFridgeGuid));
        o.x = static_cast<std::int32_t>(x * 65536);
        o.y = static_cast<std::int32_t>(y * 65536);
        return &o;
    };
    auto& me = *place(4.5f, 4.5f);  // 1
    place(7.5f, 4.5f);              // 2, along +x
    place(5.5f, 5.5f);              // 3, between +x and +y
    Vm vm(code, {}, &world);
    CHECK(vm.run(me, 0x1000).outcome == Outcome::True);
    CHECK(me.thread.temps[0] == 263);
    CHECK(scriptRaisesError(world, [&] { return vm.run(me, 0x1001); }));
}

// GetCatalogName gives line 0 of a type's catalog strings and GetCatalogDescription line 1, or the
// name when there is no line 1. A type without catalog strings gives nil, and an unknown GUID is an
// error.
void catalogNameScriptsReadTheCatalogStrings() {
    constexpr std::uint32_t kVase = 0x31EF82E6, kSim = 0x51515151, kBare = 0x0E0E0E0E;
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({}, {compileScript("Names", R"(
        local vase, sim, bare = 837780198, 1364283729, 235802126
        local ok = GetCatalogName(vase) == "Holiday Hyacinth" and GetCatalogDescription(vase) == "Nordic flowers"
        ok = ok and GetCatalogName(sim) == "Ann" and GetCatalogDescription(sim) == "Ann"
        ok = ok and GetCatalogName(bare) == nil and GetCatalogDescription(bare) == nil
        SetScriptReturnValue(ok)
    )"), compileScript("BadGuid", "GetCatalogName(1)")});
    CHECK(runtime->problems.empty());
    MemoryCodeSource code;
    auto withStrings = [](std::uint32_t guid, std::uint16_t set) {
        auto d = typed(guid);
        d.fields[ts2::objd::field::kCatalogStringsId] = set;
        return d;
    };
    code.addObjectType(kObjectGroup, withStrings(kVase, 0x81));
    code.addObjectType(kObjectGroup, withStrings(kSim, 0x82));
    code.addObjectType(kObjectGroup, withStrings(kBare, 0x83));
    code.addCatalogStrings(kObjectGroup, 0x81, {"Holiday Hyacinth", "Nordic flowers"});
    code.addCatalogStrings(kObjectGroup, 0x82, {"Ann"});
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Names", "BadGuid"});
    Instruction in;
    in.opcode = 0x007E;
    in.operands[4] = 0x01;
    in.trueTarget = T;
    in.falseTarget = F;
    in.operands[0] = 0x30;
    in.operands[1] = 0x01;
    for (std::uint8_t i = 1; i <= 2; ++i) {
        in.operands[2] = i;
        code.add(kObjectGroup, static_cast<std::uint16_t>(0x0FFF + i), bhav({in}));
    }
    ts2::sim::World world;
    world.setScripts(runtime);
    auto& vase = world.create(kObjectGroup, withStrings(kVase, 0x81));
    Vm vm(code, {}, &world);
    CHECK(vm.run(vase, 0x1000).outcome == Outcome::True);
    CHECK(scriptRaisesError(world, [&] { return vm.run(vase, 0x1001); }));
}

// ObjectManager answers object and neighbor lookups. Id lists come back as Lua arrays in id order,
// leaving out objects whose data 0x38 has 0x1 or 0x4 set unless the caller asks for them.
void objectManagerScriptsFindObjects() {
    constexpr std::uint32_t kSimGuid = 0x51515151;
    auto runtime = std::make_shared<ts2::sim::LuaRuntime>();
    runtime->load({compileScript("Guids", "FridgeGuid = 1817229926 SimGuid = 1364283729")},
                  {compileScript("Lookups", R"(
        local om = ObjectManager.new()
        local fridges = om:getObjectIds(ObjectManager.kQuery_ByGUID, FridgeGuid)
        local all = om:getObjectIds(ObjectManager.kQuery_All, true)
        local byField = om:getObjectIds(ObjectManager.kQuery_ByObjectDataField, 16, 4)
        local people = om:getPersonIds()
        local dogs = om:getPersonIds(false, ObjectManager.kSpeciesFlag_DogLarge)
        local hood = om:getNeighborIds()
        local humans, hoodDogs, named = om:getNeighborIds(1), om:getNeighborIds(2), om:getNeighborIds("x")
        SetTemp(6, table.getn(humans) * 100 + table.getn(hoodDogs) * 10 + table.getn(named))
        SetTemp(1, table.getn(fridges) * 100 + fridges[1])
        SetTemp(2, table.getn(all))
        SetTemp(3, byField[1])
        SetTemp(4, table.getn(people) * 100 + table.getn(dogs) * 10 + table.getn(hood))
        SetTemp(5, om:getObjectIdFromGUID(FridgeGuid) * 10 + om:getPersonIdFromGUID(SimGuid))
        SetTemp(7, table.getn(om:getObjectIds(ObjectManager.kQuery_ByAccessibleRooms, 8)))
        local related, unknown = om:getNeighborsWithRelationship(3), om:getNeighborsWithRelationship(9)
        SetTemp(0, table.getn(related) * 100 + related[1] * 10 + table.getn(unknown))
        SetScriptReturnValue(om:verifyObjectId(1) and not om:verifyObjectId(99) and om:verifyNeighborId(8) and
                             not om:verifyNeighborId(9) and om:isValidObjectGUID(FridgeGuid) and
                             not om:isValidObjectGUID(1) and om:getObjectGUIDFromObjectId(1) == FridgeGuid)
    )"), compileScript("BadGuid", "ObjectManager.new():getObjectIdFromGUID(1)"),
           compileScript("MissingObject", "ObjectManager.new():getObjectGUIDFromObjectId(99)"),
           compileScript("AccessFromNobody", "ObjectManager.new():getObjectIds(ObjectManager.kQuery_ByAccessibleRooms, 9)")});
    CHECK(runtime->problems.empty());

    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(kFridgeGuid));
    code.addObjectType(kObjectGroup, typed(kSimGuid, ts2::sim::kPersonType));
    code.addObjectType(kObjectGroup, typed(0x0D000005, 0x11));
    code.addStrings(ts2::sim::kGlobalGroup, 0x130, {"Lookups", "BadGuid", "MissingObject", "AccessFromNobody"});
    Instruction in;
    in.opcode = 0x007E;
    in.operands[4] = 0x01;
    in.trueTarget = T;
    in.falseTarget = F;
    in.operands[0] = 0x30;
    in.operands[1] = 0x01;
    for (std::uint8_t i = 1; i <= 4; ++i) {
        in.operands[2] = i;
        code.add(kObjectGroup, static_cast<std::uint16_t>(0x0FFF + i), bhav({in}));
    }

    ts2::sim::World world;
    world.setScripts(runtime);
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {3, 5, 8};
    hood->neighbors[3].guid = 0x0D000003;
    hood->neighbors[5].guid = 0x0D000005;  // object type 0x11: never listed
    hood->neighbors[8].guid = kSimGuid;
    hood->neighbors[8].personData.assign(0xBB, 0);
    hood->neighbors[8].personData[0xBA] = 1;  // a large dog
    world.setNeighborhood(hood);
    world.neighborRelationship(3, 8).push_back(25);  // 3 knows 8, nobody else
    world.neighborRelationship(3, 5).push_back(10);  // family-tree-only, never listed
    auto& fridge = world.create(kObjectGroup, typed(kFridgeGuid));         // 1
    auto& hidden = world.create(kObjectGroup, typed(kFridgeGuid));         // 2
    auto& sim = world.create(kObjectGroup, typed(kSimGuid, ts2::sim::kPersonType));  // 3, a large dog
    hidden.data[0x38] = 0x04;
    sim.data[0x10] = 4;
    sim.personData[0xBA] = 1;
    Vm vm(code, {}, &world);

    CHECK(vm.run(fridge, 0x1000).outcome == Outcome::True);
    const auto& t = fridge.thread.temps;
    CHECK(t[1] == 101 && t[2] == 3 && t[3] == 3 && t[4] == 112 && t[5] == 13 && t[6] == 112);
    CHECK(scriptRaisesError(world, [&] { return vm.run(fridge, 0x1001); }));
    CHECK(scriptRaisesError(world, [&] { return vm.run(fridge, 0x1002); }));
    // The neighbor's Sim stands in no room the lot's room graph has, so it reaches none. An unknown
    // neighbor is an error.
    CHECK(t[7] == 0);
    CHECK(t[0] == 180);
    CHECK(scriptRaisesError(world, [&] { return vm.run(fridge, 0x1003); }));
}

} // namespace

std::vector<Test> vmScriptTests() {
    return {
        {"tokens taken out take their archive along", tokensTakenOutTakeTheirArchiveAlong},
        {"Manage Inventory puts the stack object away", manageInventoryPutsTheStackObjectAway},
        {"graves are listed under their lot's neighborhood", gravesAreListedUnderTheirLotsNeighborhood},
        {"death memories without an owner are no gossip", ownerlessDeathMemoriesAreNoGossip},
        {"restored objects are told of new ids", restoredObjectsAreToldOfNewIds},
        {"Manage Inventory takes an object out", manageInventoryTakesAnObjectOut},
        {"Taking out what stays on the lot makes a copy", takingOutWhatStaysOnTheLotMakesACopy},
        {"Manage Inventory copies a token with its objects", manageInventoryCopiesATokenWithItsObjects},
        {"imported inventories run their tree once and are archived again", importedInventoriesRunTheirTreeOnceAndAreArchivedAgain},
        {"paintings keep their picture in an inventory", paintingsKeepTheirPictureInAnInventory},
        {"saved object archives are copied as they are", savedArchivesAreCopiedAsTheyAre},
        {"stored objects keep their looks", storedObjectsKeepTheirLooks},
        {"stored objects keep their names", storedObjectsKeepTheirNames},
        {"Manage Inventory adds counts to another inventory", manageInventoryAddsCountsToAnotherInventory},
        {"CachedNeighbor scripts read the neighbor", cachedNeighborScriptsReadTheNeighbor},
        {"CachedNeighbor full name joins the names", cachedNeighborFullNameJoinsTheNames},
        {"catalog name scripts read the catalog strings", catalogNameScriptsReadTheCatalogStrings},
        {"object definition GUIDs are a table from one", objectDefinitionGuidsAreATableFromOne},
        {"GetString reads a string table line", getStringReadsAStringTableLine},
        {"definition list keeps the listed packages", definitionListKeepsTheListedPackages},
        {"definition list follows the game's order", definitionListFollowsTheGamesOrder},
        {"Sims take their template's newer slots", simsTakeTheirTemplatesNewerSlots},
        {"definition packages take any file name", definitionPackagesTakeAnyFileName},
        {"CachedPerson sees queued interactions that advertise a motive", queuedInteractionAdvertisingIsSeen},
        {"CachedPerson reads a queued interaction's object", queuedInteractionObjectIsRead},
        {"CachedPerson reads the main and the sub queue apart", mainAndSubQueuesAreReadApart},
        {"nWorld's ground checks read water, pools and decks", groundChecksReadWaterPoolsAndDecks},
        {"nWorld gives a wall side's tile and direction", wallSidesGiveTheirTileAndDirection},
        {"nWorld lists an object's tiles and finds walls between points", objectTilesAndWallsBetween},
        {"ObjectError and ObjectAssert stop a script with its own message", scriptsRaiseTheirOwnErrors},
        {"nWorld knows the lot's size, roofs, walls and an object's tiles", scriptsAskAboutTheLotsShape},
        {"nWorld moves objects to walls", scriptsMoveObjectsToWalls},
        {"inventories remove tokens by GUID and copy counts", inventoriesRemoveByGuidAndCopyCounts},
        {"neighborhood lists its own lots and updates classes", neighborhoodListsItsLotsAndUpdatesClasses},
        {"scripts read bios and the game's state", scriptsReadBiosAndTheGameState},
        {"scripts show text notifications", scriptsShowTextNotifications},
        {"scripts open progress windows", scriptsOpenProgressWindows},
        {"every script function the game registers is there", allScriptFunctionsAreThere},
        {"nWorld.HasSolidFloor reads the floor quarter", hasSolidFloorReadsTheFloorQuarter},
        {"nWorld.HasStage reads the platform region", hasStageReadsThePlatformRegion},
        {"A Sim stands higher on a stage", aSimStandsHigherOnAStage},
        {"an object on a fence top is on a stage by its corner", aFenceTopIsOnAStageByItsCorner},
        {"pool water is the pool's region", poolWaterIsThePoolsRegion},
        {"nWorld.GetNumWallSections is the room wall count", numWallSectionsIsTheRoomWallCount},
        {"nWorld's lot size comes from the world bounds", lotSizeComesFromTheWorldBounds},
        {"ObjectManager lists a multi-tile object's parts", objectManagerListsMultiTileParts},
        {"ObjectManager gives the direction to an object", objectManagerGivesTheDirectionToAnObject},
        {"ObjectManager gives the distance between objects", objectManagerGivesTheDistanceBetweenObjects},
        {"Neighborhood:isApartmentDoor tests the category and OBJD field 0x4B", apartmentDoorIsFalseOffApartmentLots},
        {"Neighborhood lists an apartment lot's linked apartments", neighborhoodListsLinkedApartments},
        {"lot changes of scripts are saved", lotChangesOfScriptsAreSaved},
        {"scripts keep businesses", scriptsKeepBusinesses},
        {"lots have a class", lotsHaveAClass},
        {"a business books the day", businessBooksTheDay},
        {"scripts rename Sims", scriptsRenameSims},
        {"inventory scripts copy tokens and objects", inventoryScriptsCopyTokensAndObjects},
        {"nWorld.FindLocationForObject keeps clear", findLocationForObjectKeepsClear},
        {"Neighborhood:getNIDsApartment finds a neighbor's apartment door", neighborhoodFindsANeighborsApartmentDoor},
        {"LightingManager sets room light percents", lightingManagerSetsRoomLightPercents},
        {"Neighborhood:isApartmentResident needs an apartment lot", apartmentResidentsAreSimsOfType8OnApartmentLots},
        {"CachedFamily reads the saved lots", cachedFamilyReadsTheSavedLots},
        {"ObjectDefinition reads fields", objectDefinitionReadsFields},
        {"CachedFamily lists its members", cachedFamilyListsItsMembers},
        {"CachedPerson friends for promotion count token credits", friendsForPromotionCountTokenCredits},
        {"CachedPerson unlockVacationCollectible sets its bit", unlockVacationCollectibleSetsItsBit},
        {"Neighborhood reads lot owners", neighborhoodReadsLotOwners},
        {"neighborhood lists the lots of all its neighborhoods", neighborhoodListsLotsOfAllNeighborhoods},
        {"neighbor relationships read as saved", neighborRelationshipsReadAsSaved},
        {"neighbor relationships are set", neighborRelationshipsAreSet},
        {"the room graph joins rooms over walk-over fences", roomGraphJoinsRoomsOverWalkOverFences},
        {"reachable rooms open portals by their flags", reachableRoomsOpenPortalsByTheirFlags},
        {"cached persons reach rooms", cachedPersonsReachRooms},
        {"the room graph links portals as their slots name them", roomGraphLinksPortalsAsTheirSlotsNameThem},
        {"Lua script primitive runs scripts", luaScriptPrimitiveRunsScripts},
        {"ObjectManager scripts find objects", objectManagerScriptsFindObjects},
        {"data table scripts keep values", dataTableScriptsKeepValues},
        {"object scripts read and write values", objectScriptsReadAndWriteValues},
        {"scripts multiply the tested advertisements", scriptsMultiplyTheTestedAdvertisements},
        {"scripts unlock gift rewards", scriptsUnlockGiftRewards},
        {"scripts run trees by name", scriptsRunTreesByName},
        {"RunTreeWithGuid runs another type's tree", scriptsRunTreesOfAnotherType},
        {"MoveObjectToLocation faces the object its number", scriptsMoveObjectsFacingTheirNumber},
        {"MoveObjectToLocation only where the placement test passes", scriptsMoveObjectsOnlyWhereTheyFit},
        {"scripts go on after a nested script", scriptsGoOnAfterANestedScript},
        {"GetLoadBearingRoomAtLocation gives the tile's region", loadBearingRoomIsTheTilesRegion},
        {"definition fields as scripts number them", definitionFieldsAsScriptsNumberThem},
        {"scripts subscribe objects to messages", scriptsSubscribeToMessages},
        {"message subscriptions are bounded", messageSubscriptionsAreBounded},
        {"messages of one group are found at once", messagesOfOneGroupAreFoundAtOnce},
        {"messages reach objects in the game's order", messagesReachObjectsInTheGamesOrder},
        {"messages run the trees of their names", messagesRunTheTreesOfTheirNames},
        {"inventory scripts use saved tokens", inventoryScriptsUseSavedTokens},
        {"Manage Inventory changes tokens", manageInventoryChangesTokens},
        {"Lua primitive runs descriptions", luaScriptPrimitiveRunsDescriptions},
        {"NeighborhoodManager reads neighborhoods", neighborhoodManagerReadsNeighborhoods},
        {"neighborhood load drops neighbors without a Sim", neighborhoodLoadDropsNeighborsWithoutASim},
        {"Temporary Token reads the token reference", temporaryTokenReadsTheTokenReference},
        {"saved data tables are read", savedDataTablesAreRead},
        {"script globals are looked up raw", scriptGlobalsAreLookedUpRaw},
        {"script memory runs out inside functions", scriptMemoryRunsOutInsideFunctions},
        {"scripts are true unless they say otherwise", scriptsAreTrueUnlessTheySayOtherwise},
        {"scripts can't make userdata", scriptsCantMakeUserdata},
        {"scripts can't start coroutines", scriptsCantStartCoroutines},
        {"scripts can't change class metatables", scriptsCantChangeClassMetatables},
        {"shared tables copy within a limit", sharedTablesCopyWithinALimit},
        {"patterns stop within limits", patternsStopWithinLimits},
        {"slot redirections skip within their range", slotRedirectionsSkipWithinTheirRange},
        {"Buy mode sorts goods by lot", buyModeSortsGoodsByLot},
    };
}
