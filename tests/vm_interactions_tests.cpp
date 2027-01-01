// Interactions: queues, pie menus, autonomy's picks, wants, motives and running trees.
#include "test_support.hpp"

#include "content/animation_lists.hpp"
#include "formats/fami.hpp"
#include "sim/chemistry.hpp"
#include "sim/clock.hpp"
#include "sim/cheats.hpp"
#include "sim/create_sim_events.hpp"
#include "sim/create_sim_ties.hpp"
#include "sim/create_sim_tree_layout.hpp"
#include "sim/find_best_interaction.hpp"
#include "sim/find_best_object.hpp"
#include "sim/forget_object.hpp"
#include "sim/game_sort.hpp"
#include "sim/hood_save_detail.hpp"
#include "sim/lot_world.hpp"
#include "sim/object_model.hpp"
#include "sim/object_turn.hpp"
#include "sim/vm_execution.hpp"
#include "sorted_choices_data.hpp"
#include "sorted_wants_data.hpp"

#include <array>
#include <bit>
#include <climits>
#include <filesystem>
#include <fstream>
#include <set>
#include <variant>

namespace {

// Generic call 0x3C queues a skin for the scene: with temp 0 = 0 the Sim's own from DNA gene 6, else
// gene 2, otherwise the stack object's table text. No text or the all-zero GUID is false. A Sim
// without a character file is true with nothing queued, and an object is false.
void setSkinQueuesTheSkinForTheScene() {
    MemoryCodeSource code;
    Instruction setSkin = call(0x0001, T, F);
    setSkin.operands[0] = 0x3C;
    code.add(kObjectGroup, 0x1000, bhav({setSkin}));
    code.addObjectType(kObjectGroup, typed(kFridgeGuid));
    code.addStrings(kObjectGroup, 0x303A, {"", "{6BAF064A-85AD-4E37-8D81-A987E9F8DA46}", "00000000-0000-0000-0000-000000000000"});
    SmallWorld w;  // Sims 5 and 7 are of type 0x51515151, object 2 a fridge
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {3};
    hood->neighbors[3].guid = 0x51515151;
    hood->neighbors[3].genes[ts2::sim::kSkinAllelesGene] = {"00000004-0000-0000-0000-000000000000", "00000001-0000-0000-0000-000000000000"};
    w.world.setNeighborhood(hood);
    Vm vm(code, {}, &w.world);
    auto& sim = *w.world.find(5);
    auto& temps = sim.thread.temps;
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True && sim.skinChanges.empty());  // no character file
    w.world.setHasCharacterFile([](std::int16_t) { return true; });
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    hood->neighbors[3].genes[ts2::sim::kSkinGene] = {"00000002-0000-0000-0000-000000000000", ""};
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    sim.thread.stackObjectId = 2;
    temps[0] = 0x303A;
    temps[1] = 1;
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    temps[1] = 2;
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::False);
    temps[1] = 0;
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::False);
    CHECK((sim.skinChanges == std::vector<std::string>{"00000004-0000-0000-0000-000000000000", "00000002-0000-0000-0000-000000000000",
                                                       "6baf064a-85ad-4e37-8d81-a987e9f8da46"}));
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::False);

    hood->neighbors[3].genes.clear();
    sim.skinChanges.clear();
    temps[0] = 0;
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::False && w.world.givenGenes().empty());
    constexpr std::uint32_t kOwnGroup = 0x7F5A5A5A;
    code.addObjectType(kOwnGroup, typed(0x51515151, ts2::sim::kPersonType));
    code.addAgeData(kOwnGroup, {{"skincolor", "00000003-0000-0000-0000-000000000000"}});
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True && w.world.givenGenes().contains(3));
    CHECK((sim.skinChanges == std::vector<std::string>{"00000003-0000-0000-0000-000000000000"}));
}

// Generic call 0x02 makes the stack object my running interaction's queue icon, and changes nothing
// while I run none. A missing stack object, or me not being a Sim, is an error.
void setIconCallGivesTheRunningInteractionTheStackObject() {
    MemoryCodeSource code;
    Instruction setIcon = call(0x0001, T, F);
    setIcon.operands[0] = 0x02;
    code.add(kObjectGroup, 0x1000, bhav({setIcon}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    auto& sim = *w.world.find(5);
    sim.thread.stackObjectId = 2;
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True && sim.actionIconObject == 0);
    sim.running = ts2::sim::QueuedInteraction{};
    sim.actionIconGuid = 0x1234;
    sim.actionIconIndex = 3;
    sim.thread.stackObjectId = 2;
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    CHECK(sim.actionIconObject == 2 && sim.actionIconGuid == 0 && sim.actionIconIndex == 0);
    sim.thread.stackObjectId = 99;
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::Error);
    w.controller->thread.stackObjectId = 2;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::Error);
}

// Generic call 0x4E queues a special outfit look for the scene to put on a Sim or take off: the
// collection's instance from temps 1 and 0, on when temp 2 isn't 0. An object that isn't a Sim is an error.
void specialOutfitLookIsQueuedForTheScene() {
    MemoryCodeSource code;
    Instruction toggle = call(0x0001, T, F);
    toggle.operands[0] = 0x4E;
    code.add(kObjectGroup, 0x1000, bhav({toggle}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    auto& sim = *w.world.find(5);
    sim.thread.temps[0] = static_cast<std::int16_t>(0x96BA);
    sim.thread.temps[1] = static_cast<std::int16_t>(0xD242);
    sim.thread.temps[2] = 1;
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    sim.thread.temps[2] = 0;
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    CHECK(sim.lookToggles.size() == 2 && sim.lookToggles[0].collection == 0xD24296BA && sim.lookToggles[0].on && !sim.lookToggles[1].on);
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::Error);
    CHECK(w.controller->lookToggles.empty());
}

void menuLinesNamingANeighborKeepTemp0() {
    MemoryCodeSource code;
    auto stoolType = typed(kFridgeGuid);
    stoolType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    ts2::ttab::InteractionTable table;
    table.interactions.resize(1);
    table.interactions[0].action = 0x1000;
    table.interactions[0].test = 0x1010;
    table.interactions[0].flags = 0x40;
    code.addInteractionTable(kObjectGroup, 0x80, table);
    code.addInteractionStrings(kObjectGroup, 0x80, {"Change"});
    code.addStrings(kObjectGroup, 0x12E, {"$fullname/Leo"});
    Instruction offer = call(0x0032, T, E);
    offer.operands[14] = 1;
    code.add(kObjectGroup, 0x1010, bhav({expr(owner::kStackObjectId, 0, op::kAssign, owner::kLiteral, 9, 1, E),
                                         expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 55, 2, E), offer}));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& stool = world.create(kObjectGroup, stoolType);
    sim.personData[0x3A] = 30;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {9};
    hood->neighbors[9].personData.assign(0xE7, 0);
    world.setNeighborhood(hood);
    world.setNeighborFirstName(9, "Mary");
    world.setNeighborSurname(9, "Sue");
    Vm vm(code, {}, &world);
    const auto menu = ts2::sim::pieMenu(vm, code, sim, stool);
    CHECK(menu.choices.size() == 1 && menu.choices[0].name == "Mary Sue/Leo");
    CHECK(menu.choices.size() == 1 && menu.choices[0].params[0] == 9 && menu.choices[0].params[1] == 55);
}

void vampireCallSetsTheBitAndTheLook() {
    MemoryCodeSource code;
    Instruction toggle = call(0x0001, T, F);
    toggle.operands[0] = 0x45;
    code.add(kObjectGroup, 0x1000, bhav({toggle}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    auto& sim = *w.world.find(5);
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighbors[9].guid = 0x51515151;
    w.world.setNeighborhood(hood);
    sim.personData[0x54] = 1;
    sim.thread.temps[0] = 1;
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True && sim.personData[0x54] == 1 && sim.lookToggles.empty());
    w.world.setHasCharacterFile([](std::int16_t) { return true; });
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True && vm.run(sim, 0x1000).outcome == Outcome::True);
    CHECK(sim.personData[0x54] == 5 && sim.lookToggles.size() == 1 && sim.lookToggles[0].vampire && sim.lookToggles[0].on);
    CHECK(sim.faceOverrides.size() == 2 && sim.faceOverrides[0].on);
    sim.thread.temps[0] = 0;
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True && sim.personData[0x54] == 1);
    CHECK(sim.lookToggles.size() == 2 && !sim.lookToggles[1].on && sim.faceOverrides.size() == 4 && !sim.faceOverrides[3].on);
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::Error);
}

// Generic call 0x48 only floats a transaction's money over an object for the interface: true, for a
// missing object too.
void transactionMoneyFloatIsTrue() {
    MemoryCodeSource code;
    Instruction floatMoney = call(0x0001, T, F);
    floatMoney.operands[0] = 0x48;
    code.add(kObjectGroup, 0x1000, bhav({floatMoney}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    auto& temps = w.controller->thread.temps;
    temps[1] = 250;
    temps[2] = 2;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
    temps[2] = 99;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
}

// Generic call 0x43 is true only while the Sim of the neighbor in temp 0 walks a route, which then
// keeps the caller and temps 1-3 for its pause. An unknown neighbor is an error, and so is one whose
// Sim isn't on the lot.
void pauseAlongRouteAsksAWalkingSim() {
    MemoryCodeSource code;
    Instruction pause = call(0x0001, T, F);
    pause.operands[0] = 0x43;
    code.add(kObjectGroup, 0x1000, bhav({pause}));
    SmallWorld w;  // Sims 5 and 7 are of type 0x51515151
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {3, 4};
    hood->neighbors[3].guid = 0x51515151;
    hood->neighbors[4].guid = 0x52;
    w.world.setNeighborhood(hood);
    Vm vm(code, {}, &w.world);
    auto& temps = w.controller->thread.temps;
    temps[0] = 3;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::False);
    auto& walker = *w.world.find(5);
    walker.thread.frames.push_back({});
    walker.thread.frames.back().group = kObjectGroup;
    walker.thread.frames.back().instance = 0x1001;
    walker.thread.frames.back().pc = 2;
    walker.walking.emplace();
    walker.walking->group = kObjectGroup;
    walker.walking->tree = 0x1001;
    walker.walking->pc = 2;
    temps[1] = 11;
    temps[3] = 13;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
    CHECK(walker.walking->pause && walker.walking->pause->caller == w.controller->id && walker.walking->pause->words[0] == 11 &&
          walker.walking->pause->words[2] == 13);
    temps[0] = 4;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::Error);
    temps[0] = 9;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::Error);
}

// Generic call 0x51 (dug-up cosmetics) is always false, as the game's is.
void giveCosmeticsIsFalse() {
    MemoryCodeSource code;
    Instruction give = call(0x0001, T, F);
    give.operands[0] = 0x51;
    code.add(kObjectGroup, 0x1000, bhav({give}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    auto& sim = *w.world.find(5);
    sim.thread.temps[0] = 5;
    sim.thread.temps[1] = 3;
    sim.thread.temps[2] = -1;
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::False);
}

// Generic call 0x2E queues the hair named by entry temp 1 of string table temp 0, found in the stack
// object's group, its semi-global group, then (temp 3 set or no stack object) the global group.
// Generic call 0x2F queues taking it off. An object that isn't a Sim is an error once text is found.
void hairOverrideIsQueuedForTheScene() {
    MemoryCodeSource code;
    Instruction set = call(0x0001, T, F);
    set.operands[0] = 0x2E;
    Instruction clear = call(0x0001, T, F);
    clear.operands[0] = 0x2F;
    code.add(kObjectGroup, 0x1000, bhav({set}));
    code.add(kObjectGroup, 0x1001, bhav({clear}));
    code.addObjectType(kObjectGroup, typed(kFridgeGuid));
    code.addStrings(kObjectGroup, 0x3039, {"own 0", "own 1"});
    code.addStrings(kSemiGroup, 0x3039, {"", "", "", "", "", "semi 5"});
    code.addStrings(ts2::sim::kGlobalGroup, 0x3039, {"", "", "", "", "", "", "", "global 7"});
    SmallWorld w;  // object 2 is a fridge, 5 a Sim
    Vm vm(code, {}, &w.world);
    auto& sim = *w.world.find(5);
    auto& temps = sim.thread.temps;
    const auto run = [&](std::int16_t stack, std::int16_t entry, std::int16_t global, std::uint16_t tree = 0x1000) {
        sim.thread.stackObjectId = stack;
        temps[0] = 0x3039;
        temps[1] = entry;
        temps[3] = global;
        return vm.run(sim, tree).outcome;
    };
    CHECK(run(2, 1, 0) == Outcome::True);
    CHECK(run(2, 5, 0) == Outcome::True);
    CHECK(run(2, 7, 0) == Outcome::False);
    CHECK(run(2, 7, 1) == Outcome::True);
    CHECK(run(99, 7, 0) == Outcome::True);
    CHECK(run(99, 9, 1) == Outcome::False);
    CHECK(run(2, 0, 0, 0x1001) == Outcome::True);
    CHECK((sim.hairOverrides == std::vector<std::optional<std::string>>{"own 1", "semi 5", "global 7", "global 7", std::nullopt}));
    w.controller->thread.stackObjectId = 2;
    w.controller->thread.temps[0] = 0x3039;
    w.controller->thread.temps[1] = 0;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::Error);
    CHECK(vm.run(*w.controller, 0x1001).outcome == Outcome::Error);
    CHECK(w.controller->hairOverrides.empty());
}

// Generic call 0x35 queues a face overlay on the stack object's face (temp 2 = 1) or off it. The text
// is looked up from the object in temp 4 as call 0x2E looks it up from the stack object. No text or
// no stack object is false, and a stack object that isn't a Sim is an error.
void faceOverrideIsQueuedForTheScene() {
    MemoryCodeSource code;
    Instruction set = call(0x0001, T, F);
    set.operands[0] = 0x35;
    code.add(kObjectGroup, 0x1000, bhav({set}));
    code.addObjectType(kObjectGroup, typed(kFridgeGuid));
    code.addStrings(kObjectGroup, 0x303A, {"own 0", "own 1"});
    code.addStrings(ts2::sim::kGlobalGroup, 0x303A, {"", "", "global 2"});
    SmallWorld w;  // object 2 is a fridge, 5 a Sim
    Vm vm(code, {}, &w.world);
    auto& sim = *w.world.find(5);
    auto& temps = sim.thread.temps;
    const auto run = [&](std::int16_t source, std::int16_t stack, std::int16_t entry, std::int16_t on) {
        sim.thread.stackObjectId = stack;
        temps[0] = 0x303A;
        temps[1] = entry;
        temps[2] = on;
        temps[3] = 0;
        temps[4] = source;
        return vm.run(sim, 0x1000).outcome;
    };
    CHECK(run(2, 5, 1, 1) == Outcome::True);
    CHECK(run(2, 5, 0, 0) == Outcome::True);
    CHECK(run(2, 5, 2, 1) == Outcome::False);  // the fridge has no such entry, and temp 3 is 0
    CHECK(run(99, 5, 2, 2) == Outcome::True);  // no source object: the global group, and 2 is off
    CHECK(run(2, 99, 1, 1) == Outcome::False);
    CHECK(sim.faceOverrides.size() == 3);
    CHECK(sim.faceOverrides[0].family == "own 1" && sim.faceOverrides[0].on);
    CHECK(sim.faceOverrides[1].family == "own 0" && !sim.faceOverrides[1].on);
    CHECK(sim.faceOverrides[2].family == "global 2" && !sim.faceOverrides[2].on);
    CHECK(run(2, 2, 1, 1) == Outcome::Error);
}

// Generic call 0x30 maps the neighbor id in temp 0 through the lot's remap table into temp 1, -1
// when the lot has none or the id isn't in it.
void remappedNeighborIdComesFromTheRemapTable() {
    MemoryCodeSource code;
    Instruction remap = call(0x0001, T, F);
    remap.operands[0] = 0x30;
    code.add(kObjectGroup, 0x1000, bhav({remap}));
    SmallWorld w;
    auto& temps = w.controller->thread.temps;
    Vm vm(code, {}, &w.world);
    auto remapped = [&](std::int16_t id) {
        temps[0] = id;
        temps[1] = 5;
        CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
        return temps[1];
    };
    CHECK(remapped(12) == -1);
    w.world.setNeighborRemap(ts2::sim::World::NeighborRemap{{12, 0x151}, {0xFFFFFFFF, 3}, {7, 0x12345}});
    CHECK(remapped(12) == 0x151);
    CHECK(remapped(-1) == 3);
    CHECK(remapped(7) == 0x2345);
    CHECK(remapped(13) == -1);
    w.world.setNeighborRemap(std::nullopt);
    CHECK(remapped(12) == -1);
}

// Generic call 0x20: temp 1 = 1 when the object in temp 3 has a whole outfit in the category in
// temp 0 (a number turned into the category's flag), else 0. A missing object has none.
void outfitsInformationAsksTheSimsLooks() {
    MemoryCodeSource code;
    Instruction ask = call(0x0001, T, F);
    ask.operands[0] = 0x20;
    code.add(kObjectGroup, 0x1000, bhav({ask}));
    SmallWorld w;
    auto& temps = w.controller->thread.temps;
    Vm vm(code, {}, &w.world);
    temps[3] = 3;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::Unsupported);
    std::vector<std::uint32_t> asked;
    w.world.setHasOutfit([&](const ts2::sim::SimObject& object, std::uint32_t category) -> std::optional<bool> {
        asked.push_back(category);
        return object.id == 3 && category == 8;
    });
    auto has = [&](std::int16_t who, std::int16_t number) {
        temps[0] = number;
        temps[1] = 5;
        temps[3] = who;
        CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
        return temps[1];
    };
    CHECK(has(3, 2) == 1);  // formal
    CHECK(has(3, 0) == 0 && has(3, 7) == 0 && has(3, -4) == 0 && has(3, 13) == 0);
    CHECK(has(999, 2) == 0);
    CHECK((asked == std::vector<std::uint32_t>{8, 1, 1, 1, 0x1000}));
    // Temp 3 = 0 counts the current family's wardrobe outfits, for the age in temp 1 and the gender in temp 2.
    temps[3] = 0;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::Error);  // no such family
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->familyLots[6] = 10;
    w.world.setNeighborhood(hood);
    vm.globals[0x09] = 6;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::Unsupported);  // without the wardrobes
    std::vector<std::array<std::uint32_t, 4>> counted;
    w.world.setWardrobeOutfits([&](std::uint32_t family, std::uint32_t age, std::uint32_t gender, std::uint32_t category) {
        counted.push_back({family, age, gender, category});
        return 3u;
    });
    const auto count = [&](std::int16_t years, std::int16_t gender, std::int16_t number) {
        temps[0] = number;
        temps[1] = years;
        temps[2] = gender;
        temps[3] = 0;
        CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
        return temps[1];
    };
    CHECK(count(30, 0, 2) == 3);
    count(-1, 1, 0);
    count(16, 7, 0);
    count(0, 0, 0);
    CHECK((counted == std::vector<std::array<std::uint32_t, 4>>{{6, 0x08, 2, 8}, {6, 0x40, 1, 1}, {6, 0x04, 0xFFFFFFFF, 1}, {6, 0xFFFFFFFF, 2, 1}}));
}

// Generic calls 0x0A and 0x0B list and unlist the running object as keeping Build and Buy mode off.
// Each 0x0A adds an entry, and deleting the object drops them all.
void buildBuyCallsListTheRunningObject() {
    MemoryCodeSource code;
    Instruction disable = call(0x0001, T, F);
    disable.operands[0] = 0x0A;
    Instruction enable = call(0x0001, T, F);
    enable.operands[0] = 0x0B;
    code.add(kObjectGroup, 0x1000, bhav({disable}));
    code.add(kObjectGroup, 0x1001, bhav({enable}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    auto* fridge = w.world.find(2);
    CHECK(vm.run(*w.controller, 0x1001).outcome == Outcome::True);
    CHECK(!w.world.buildBuyBlocked());
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
    CHECK(vm.run(*fridge, 0x1000).outcome == Outcome::True);
    CHECK(vm.run(*w.controller, 0x1001).outcome == Outcome::True);
    CHECK(vm.run(*w.controller, 0x1001).outcome == Outcome::True);
    CHECK(w.world.buildBuyBlocked());
    CHECK(vm.run(*fridge, 0x1000).outcome == Outcome::True);
    w.world.remove(*fridge);
    CHECK(w.world.buildBuyBlocked());
    w.world.purge();
    CHECK(!w.world.buildBuyBlocked());
}

void callToShowTheLotIsTakenOnce() {
    MemoryCodeSource code;
    Instruction show = call(0x0001, T, F);
    show.operands[0] = 0x25;
    code.add(kObjectGroup, 0x1000, bhav({show}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    CHECK(!w.world.takeShowLot());
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
    CHECK(w.world.takeShowLot());
    CHECK(!w.world.takeShowLot());
}

// Generic call 0x0D makes every other Sim forget the stack object at once: queued interactions on it
// go, and a Sim whose current interaction object it is gets reset.
void abortInteractionsTellsEverySim() {
    MemoryCodeSource code;
    Instruction abort = call(0x0001, T, F);
    abort.operands[0] = 0x0D;
    code.add(kObjectGroup, 0x1000, bhav({abort}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    auto& queuer = *w.world.find(5);
    auto& user = *w.world.find(7);
    ts2::sim::QueuedInteraction q;
    q.object = 2;
    q.group = kObjectGroup;
    q.action = 0x1000;
    queuer.queue.push_back(q);
    q.object = 4;
    queuer.queue.push_back(q);
    queuer.data[0x5A] = 2;
    user.personData[0x50] = 2;
    std::vector<std::int16_t> reset;
    CHECK(vm.runEvent(*w.controller, kObjectGroup, 0x1000, 2, {}).outcome == Outcome::Unsupported);
    vm.resetSim = [&](ts2::sim::SimObject& sim) { reset.push_back(sim.id); };
    q.object = 2;
    queuer.queue.push_back(q);
    queuer.data[0x5A] = 2;
    CHECK(vm.runEvent(*w.controller, kObjectGroup, 0x1000, 2, {}).outcome == Outcome::True);
    CHECK(queuer.queue.size() == 1 && queuer.queue[0].object == 4 && queuer.data[0x5A] == 0);
    CHECK((reset == std::vector<std::int16_t>{7}));
    reset.clear();
    w.world.orderList({7, 5});
    user.personData[0x50] = queuer.personData[0x50] = 2;
    CHECK(vm.runEvent(*w.controller, kObjectGroup, 0x1000, 2, {}).outcome == Outcome::True);
    CHECK((reset == std::vector<std::int16_t>{7, 5}));
    queuer.personData[0x50] = 0;
    reset = {7};
    // A Sim is reset while its own code runs too.
    user.personData[0x50] = 2;
    CHECK(vm.runEvent(user, kObjectGroup, 0x1000, 2, {}).outcome == Outcome::True);
    CHECK((reset == std::vector<std::int16_t>{7, 7}));
    CHECK(vm.runEvent(*w.controller, kObjectGroup, 0x1000, 99, {}).outcome == Outcome::Error);
}

// Generic call 0x31 tests the stack object where it stands with footprint index temp 0, then puts
// its own footprint index back.
void fitsWithFootprintTestsTheOtherFootprint() {
    MemoryCodeSource code;
    Instruction test = call(0x0001, T, F);
    test.operands[0] = 0x31;
    code.add(kObjectGroup, 0x1000, bhav({test}));
    SmallWorld w;
    auto* chair = w.world.find(3);
    chair->x = 5 * 65536 + 32768;
    chair->y = 7 * 65536 + 32768;
    chair->level = 1;
    chair->data[9] = 2;
    std::vector<std::int16_t> tested;
    w.world.setObjectFits([&](const ts2::sim::SimObject& placed, float x, float y, std::int32_t level, std::int16_t) {
        tested.push_back(placed.data[9]);
        return x == 5.5f && y == 7.5f && level == 1 && placed.data[9] == 3;
    });
    w.controller->thread.stackObjectId = chair->id;
    Vm vm(code, {}, &w.world);
    w.controller->thread.temps[0] = 2;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
    CHECK(tested.empty());
    w.controller->thread.temps[0] = 3;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
    w.controller->thread.temps[0] = 4;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::False);
    CHECK((tested == std::vector<std::int16_t>{3, 4}));
    CHECK(chair->data[9] == 2);
}

// Generic call 0x27 is true for a Sim (temp 0 below 10) or a known neighbor in temp 1. Debug is true.
void recalcWantsAndDebugCarryOn() {
    MemoryCodeSource code;
    Instruction recalc = call(0x0001, T, F);
    recalc.operands[0] = 0x27;
    code.add(kObjectGroup, 0x1000, bhav({recalc}));
    code.add(kObjectGroup, 0x1001, bhav({call(0x0073, T, F)}));
    SmallWorld w;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {3};
    w.world.setNeighborhood(hood);
    Vm vm(code, {}, &w.world);
    CHECK(vm.run(*w.world.find(5), 0x1000).outcome == Outcome::True);
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::Error);
    w.controller->thread.temps[0] = 14;
    w.controller->thread.temps[1] = 3;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
    w.controller->thread.temps[1] = 4;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::Error);
    CHECK(vm.run(*w.controller, 0x1001).outcome == Outcome::True);
}

// Generic calls 0x36-0x3A change and read the want slots of the neighbor in temp 0. A slot count is
// the list's length, a list that grows queues the neighbor for new wants, and 0x39 sets 4, 3 and 1.
void wantSlotCallsChangeTheLists() {
    MemoryCodeSource code;
    for (std::uint8_t c = 0x36; c <= 0x3A; ++c) {
        Instruction slots = call(0x0001, T, F);
        slots.operands[0] = c;
        code.add(kObjectGroup, static_cast<std::uint16_t>(0x1000 + c - 0x36), bhav({slots}));
    }
    SmallWorld w;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {3};
    w.world.setNeighborhood(hood);
    Vm vm(code, {}, &w.world);
    auto& temps = w.controller->thread.temps;
    temps[0] = 3;
    const auto run = [&](std::uint16_t tree) { return vm.run(*w.controller, tree).outcome; };
    CHECK(run(0x1004) == Outcome::True && temps[1] == 4 && temps[2] == 3 && temps[3] == 1);
    CHECK(run(0x1000) == Outcome::True && run(0x1001) == Outcome::True && run(0x1002) == Outcome::True);
    CHECK(w.world.neighborWants(3).size() == 5 && w.world.neighborFears(3).size() == 4 && w.world.wantSlots(3).holds == 2);
    CHECK(w.world.wantsState().queue.contains(3) && w.world.wantSlotsChanged(3));
    temps[0] = 3;
    CHECK(run(0x1004) == Outcome::True && temps[1] == 5 && temps[2] == 4 && temps[3] == 2);
    CHECK(run(0x1003) == Outcome::True && w.world.neighborWants(3).size() == 4 && w.world.wantSlots(3).holds == 1);
    temps[0] = 9;
    CHECK(run(0x1000) == Outcome::Error);
}

// Generic call 0x00 asks the app to leave the lot for the neighborhood in temp 0 and is true.
void exitLotAsksToLeave() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({call(0x0001, T, F)}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    w.controller->thread.temps[0] = 7;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
    CHECK(w.world.takeExitLot() == std::optional<std::uint16_t>{std::uint16_t{7}} && !w.world.takeExitLot());
}

// Generic calls 0x28, 0x1A and 0x14 as the game ran them on a trip from home lot 10 to community
// lot 31 of neighborhood 2 and back: refused while lot changes are off, the trip starts as home is
// left, saving is off on the community lot, and going home ends the trip.
void travelGoesToLotAndHome() {
    MemoryCodeSource code;
    for (const auto& [tree, generic] : {std::pair{0x1000, 0x28}, std::pair{0x1001, 0x1A}, std::pair{0x1002, 0x14}}) {
        Instruction in = call(0x0001, T, F);
        in.operands[0] = static_cast<std::uint8_t>(generic);
        code.add(kObjectGroup, static_cast<std::uint16_t>(tree), bhav({in}));
    }
    SmallWorld w;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->familyLots[6] = 10;
    hood->familyCurrentLots[6] = 10;
    w.world.setNeighborhood(hood);
    w.world.setLotNumber(10);
    Vm vm(code, {}, &w.world);
    vm.globals[0x28] = 2;
    vm.globals[ts2::sim::global::kBudgetLow] = 4389;
    auto& temps = w.controller->thread.temps;
    const auto run = [&](std::uint16_t tree) { return vm.run(*w.controller, tree).outcome; };
    temps[0] = 0;
    CHECK(run(0x1000) == Outcome::True && !w.world.transitionsEnabled() && !w.world.saveLotEnabled());
    temps[0] = 0;
    temps[1] = 31;
    CHECK(run(0x1001) == Outcome::True && temps[2] == -1 && !w.world.takeTravel());
    temps[0] = 1;
    CHECK(run(0x1000) == Outcome::True && w.world.transitionsEnabled() && w.world.saveLotEnabled());
    temps[0] = 0;
    temps[1] = 31;
    CHECK(run(0x1001) == Outcome::True && temps[2] == 1);
    const auto out = w.world.takeTravel();
    CHECK(out && out->lot == 31 && out->neighborhood == 2 && out->flags == 0x7900);
    const auto trip = w.world.lotTrip();
    CHECK(trip.onTrip && trip.homeNeighborhood == 2 && trip.homeLot == 10 && !w.world.tripEnded());

    w.world.setLotNumber(31);
    w.world.setLotType(1);
    CHECK(!w.world.saveLotEnabled());
    temps[0] = 6;
    CHECK(run(0x1002) == Outcome::True && temps[2] == 1);
    const auto back = w.world.takeTravel();
    CHECK(back && back->lot == 10 && back->neighborhood == 2 && back->flags == 0x3100 && w.world.tripEnded());
    CHECK(w.world.familyFunds(6) == 4389 && w.world.familyLastSavedFunds(6) == 4389);
    temps[0] = 9;
    CHECK(run(0x1002) == Outcome::Error);
}

void familiesOnVacationGoBackToTheirLodging() {
    MemoryCodeSource code;
    Instruction home = call(0x0001, T, F);
    home.operands[0] = 0x14;
    code.add(kObjectGroup, 0x1000, bhav({home}));
    const auto goesTo = [&](std::int32_t from, std::int16_t neighborhood) {
        SmallWorld w;
        auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
        hood->familyLots[6] = 10;
        hood->familyCurrentLots[6] = 40;
        hood->familyVacationLots[6] = 40;
        std::map<std::int32_t, ts2::nhoodid::NeighborhoodId> all;
        all[2].type = 1;
        all[4].type = 7;
        hood->allNeighborhoods = std::make_shared<const std::map<std::int32_t, ts2::nhoodid::NeighborhoodId>>(std::move(all));
        w.world.setNeighborhood(hood);
        w.world.setLotNumber(from);
        w.world.setLotTrip({true, false, 2, 10});
        Vm vm(code, {}, &w.world);
        vm.globals[0x28] = neighborhood;
        w.controller->thread.temps[0] = 6;
        CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
        const auto travel = w.world.takeTravel();
        return travel ? travel->lot : 0;
    };
    CHECK(goesTo(41, 4) == 40);
    CHECK(goesTo(40, 4) == 10);
    CHECK(goesTo(41, 2) == 10);
}

// Generic call 0x2D gives the stack object's Sim the surname of the Sim in temp 0, saved later.
void copyLastNameGivesTheSurname() {
    MemoryCodeSource code;
    Instruction copy = call(0x0001, T, F);
    copy.operands[0] = 0x2D;
    code.add(kObjectGroup, 0x1000, bhav({copy}));
    SmallWorld w;  // Sims 5 and 7 are of type 0x51515151
    const std::int16_t other = w.world.create(kObjectGroup, typed(0x52, ts2::sim::kPersonType)).id;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {3, 4};
    hood->neighbors[3].guid = 0x51515151;
    hood->neighbors[4].guid = 0x52;
    w.world.setNeighborhood(hood);
    w.world.setNeighborSurname(4, "Goth");
    Vm vm(code, {}, &w.world);
    w.controller->thread.stackObjectId = 5;
    w.controller->thread.temps[0] = other;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
    CHECK(w.world.neighborSurname(3) == std::optional<std::string>{"Goth"} && w.world.renamedSurnames().contains(3));
    w.controller->thread.temps[0] = 99;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::Error);

    // An object that isn't a Sim takes no name, and the call is still true.
    w.controller->thread.stackObjectId = 2;
    w.controller->thread.temps[0] = other;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True && w.world.renamedSurnames().size() == 1);
}

// Gosub Found Action's modes 1 to 3 keep the Sim at the instruction, higher ones are an error, and
// only a Sim can run it.
void gosubFoundActionModes() {
    MemoryCodeSource code;
    for (std::uint8_t mode = 1; mode <= 4; ++mode) {
        Instruction gosub = primitiveCall(0x001E, T, F);
        gosub.operands[0] = mode;
        code.add(kObjectGroup, static_cast<std::uint16_t>(0x1000 + mode), bhav({gosub}));
    }
    for (int mode = 1; mode <= 4; ++mode) {
        SmallWorld w;
        ts2::sim::SimObject& sim = *w.world.find(5);
        Vm vm(code, {}, &w.world);
        sim.thread.stackObjectId = 2;
        const auto expected = mode <= 3 ? Outcome::Sleeping : Outcome::Error;
        CHECK(vm.run(sim, kObjectGroup, static_cast<std::uint16_t>(0x1000 + mode)).outcome == expected);
    }
    SmallWorld w;
    ts2::sim::SimObject& sim = *w.world.find(5);
    Vm vm(code, {}, &w.world);
    w.controller->thread.stackObjectId = 2;
    CHECK(vm.run(*w.controller, 0x1001).reason == "primitive not supported for this type of object");
    sim.thread.stackObjectId = 0;
    CHECK(vm.run(sim, kObjectGroup, 0x1001).outcome == Outcome::Error);
}

// Generic call 0x23 gives the lot description's type of a placed lot, -1 for a lot not placed.
void zoningTypeReadsThePlacedLotsType() {
    MemoryCodeSource code;
    Instruction zoning = call(0x0001, T, F);
    zoning.operands[0] = 0x23;
    code.add(kObjectGroup, 0x1000, bhav({zoning}));
    SmallWorld w;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->lotTypes = {{10, std::uint8_t{0}}, {29, std::uint8_t{2}}};
    w.world.setNeighborhood(hood);
    Vm vm(code, {}, &w.world);
    auto& temps = w.controller->thread.temps;
    temps[0] = 29;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True && temps[1] == 2);
    temps[0] = 11;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True && temps[1] == -1);
}

// Generic call 0x17 ends the family tie between the neighbors in temps 0 and 1: each loses its first
// tie to the other, of any type, and both must be neighbors.
void removeFamilyTieEndsTheTieBothWays() {
    using ts2::famt::TieType;
    MemoryCodeSource code;
    Instruction remove = call(0x0001, T, F);
    remove.operands[0] = 0x17;
    code.add(kObjectGroup, 0x1000, bhav({remove}));
    SmallWorld w;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {3, 4, 6};
    hood->familyTies[3] = {{2, 4}, {4, 6}, {2, 4}};  // spouse 4 twice, child 6
    w.world.setNeighborhood(hood);
    Vm vm(code, {}, &w.world);
    w.controller->thread.temps[0] = 3;
    w.controller->thread.temps[1] = 4;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
    CHECK(w.world.familyTies(3, TieType::Spouse) == std::vector<std::int16_t>{4});  // only the first goes
    CHECK(w.world.familyTies(3, TieType::Child) == std::vector<std::int16_t>{6});
    CHECK(w.world.hasFamilyTies(4) && hood->familyTies.at(3).size() == 3);  // the saved record is untouched
    w.controller->thread.temps[1] = 5;
    CHECK(vm.run(*w.controller, 0x1000).reason == "neighbor not found");
}

// Generic call 0x26 unlinks the neighbor in temp 0 when its Sim has a character file of its own:
// its Sims on the lot go, it loses its relationships both ways and its family, and person data 0xA5
// marks it. It is always true.
void unlinkCharacterDeletesItsSims() {
    MemoryCodeSource code;
    Instruction unlink = call(0x0001, T, F);
    unlink.operands[0] = 0x26;
    code.add(kObjectGroup, 0x1000, bhav({unlink}));
    SmallWorld w;  // Sims 5 and 7 are of type 0x51515151
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {3, 4, 6};
    hood->neighbors[3].guid = 0x51515151;
    hood->neighbors[3].personData.assign(ts2::sim::kNeighborPersonDataCount, 0);
    hood->neighbors[3].personData[0x3D] = 9;
    hood->neighbors[4].guid = 0x42;
    hood->neighbors[6].guid = 0x43;
    const std::int16_t unlinked = 3, other = 4, third = 6;
    hood->relationships[std::pair{unlinked, other}] = {1};
    hood->relationships[std::pair{other, unlinked}] = {2};
    hood->relationships[std::pair{other, third}] = {3};
    w.world.setNeighborhood(hood);
    w.world.neighborRelationship(6, 3) = {4};
    w.world.setHasCharacterFile([](std::int16_t id) { return id != 4; });
    Vm vm(code, {}, &w.world);
    w.controller->thread.temps[0] = 4;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
    CHECK(w.world.neighborRelationshipSize(4, 3) == 1 && !w.world.unlinkedNeighbor(4));
    // A grave being deleted keeps its Sim.
    w.controller->thread.temps[0] = 3;
    w.controller->definition.fields.resize(ts2::objd::field::kShowsName + 1, 0);
    w.controller->definition.fields[ts2::objd::field::kShowsName] = 1;
    w.controller->deleting = true;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
    CHECK(w.world.find(5) != nullptr && w.world.neighborRelationshipSize(3, 4) == 1 && !w.world.unlinkedNeighbor(3));
    w.controller->deleting = false;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
    CHECK(w.world.find(5) == nullptr && w.world.find(7) == nullptr && w.world.find(3) != nullptr);
    CHECK(w.world.neighborRelationshipSize(3, 4) == 0 && w.world.neighborRelationshipSize(4, 3) == 0);
    CHECK(w.world.neighborRelationshipSize(6, 3) == 0 && w.world.neighborRelationshipSize(4, 6) == 1);
    CHECK(w.world.neighborPersonValue(3, 0xA5) == 1 && w.world.neighborPersonValue(3, 0x3D) == 0);
    CHECK(w.world.unlinkedNeighbor(3) && hood->relationships.size() == 3);  // the saved record is untouched
    w.controller->thread.temps[0] = 8;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
}

// Generic call 0x15 makes the neighbor in temp 0 the child of the neighbor in temp 1: the first
// parent given is the father, who also makes his other children its siblings, the second the
// mother, and a third is refused.
void addChildTiesTheBabyToItsParents() {
    using ts2::famt::TieType;
    MemoryCodeSource code;
    Instruction add = call(0x0001, T, F);
    add.operands[0] = 0x15;
    code.add(kObjectGroup, 0x1000, bhav({add}));
    SmallWorld w;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {3, 4, 5, 6, 9};
    hood->familyTies[3] = {{4, 6}};  // 3 already has child 6
    hood->familyTies[6] = {{0, 3}};
    w.world.setNeighborhood(hood);
    Vm vm(code, {}, &w.world);
    auto addChild = [&](std::int16_t child, std::int16_t parent) {
        w.controller->thread.temps[0] = child;
        w.controller->thread.temps[1] = parent;
        return vm.run(*w.controller, 0x1000).outcome;
    };
    CHECK(addChild(9, 3) == Outcome::True && addChild(9, 4) == Outcome::True && addChild(9, 5) == Outcome::True);
    CHECK(w.world.familyTies(9, TieType::Father) == std::vector<std::int16_t>{3});
    CHECK(w.world.familyTies(9, TieType::Mother) == std::vector<std::int16_t>{4});
    CHECK(w.world.familyTies(9, TieType::Sibling) == std::vector<std::int16_t>{6});
    CHECK(w.world.familyTies(6, TieType::Sibling) == std::vector<std::int16_t>{9});
    CHECK((w.world.familyTies(3, TieType::Child) == std::vector<std::int16_t>{6, 9}));
    CHECK(w.world.familyTies(4, TieType::Child) == std::vector<std::int16_t>{9});
    CHECK(w.world.familyTies(5, TieType::Child).empty());
    CHECK(addChild(9, 9) == Outcome::True && w.world.familyTies(9, TieType::Father) == std::vector<std::int16_t>{3});
    CHECK(addChild(9, 7) == Outcome::Error);
}

void multiTilePartsUseTheirMastersTable() {
    constexpr std::uint32_t kMaster = 0x0A0A0A0A, kPart = 0x0B0B0B0B, kBroken = 0x0C0C0C0C;
    MemoryCodeSource code;
    auto master = typed(kMaster);
    master.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    auto part = typed(kPart);
    part.fields[ts2::objd::field::kInteractionTableId] = 0xFFFF;
    auto broken = typed(kBroken);
    broken.fields[ts2::objd::field::kInteractionTableId] = 0x9000;  // top bit set: no table
    code.addObjectType(kObjectGroup, master);
    code.addObjectType(kObjectGroup, part);
    code.addObjectType(kObjectGroup, broken);
    code.setMultiTileMaster(kPart, kMaster);
    code.setMultiTileMaster(kBroken, kMaster);
    ts2::ttab::InteractionTable table;
    table.interactions.resize(3);
    code.addInteractionTable(kObjectGroup, 0x80, table);
    ts2::sim::World world;
    const auto found = ts2::sim::interactionsOf(code, world.create(kObjectGroup, part));
    CHECK(found.table && found.table->interactions.size() == 3 && found.group == kObjectGroup);
    CHECK(!ts2::sim::interactionsOf(code, world.create(kObjectGroup, broken)).table);
}

// OverrideTreeTable gives an object another interaction table, kept in object data 0x6B as
// kind << 8 | instance. Kind 1 is the semi-global group. A table the group lacks takes the override
// off. Generic Sims Call 0x47 does the same, but is false while a Sim uses the object. A change makes
// every other Sim forget the object.
void treeTableOverrideReplacesTheTable() {
    constexpr std::uint32_t kLamp = 0x0D0D0D0D;
    MemoryCodeSource code;
    auto lampType = typed(kLamp);
    lampType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    code.addObjectType(kObjectGroup, lampType);
    ts2::ttab::InteractionTable own, semi;
    own.interactions.resize(3);
    semi.interactions.resize(5);
    code.addInteractionTable(kObjectGroup, 0x80, own);
    code.addInteractionTable(kSemiGroup, 0x81, semi);
    ts2::sim::World world;
    auto& lamp = world.create(kObjectGroup, lampType);
    CHECK(ts2::sim::overrideTreeTable(code, lamp, 0x81, 1));
    auto found = ts2::sim::interactionsOf(code, lamp);
    CHECK(found.table && found.table->interactions.size() == 5 && found.group == kSemiGroup && found.instance == 0x81);
    CHECK(lamp.data[0x6B] == 0x181);
    CHECK(!ts2::sim::overrideTreeTable(code, lamp, 0x81, 1));
    CHECK(ts2::sim::overrideTreeTable(code, lamp, 0x99, 0));
    CHECK(lamp.data[0x6B] == 0 && ts2::sim::interactionsOf(code, lamp).table->interactions.size() == 3);

    Instruction overrideCall = primitiveCall(0x0001, T, F);
    overrideCall.operands[0] = 0x47;
    code.add(kObjectGroup, 0x1000, bhav({overrideCall}));
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    sim.thread.temps[0] = lamp.id;
    sim.thread.temps[1] = 0x81;
    sim.thread.temps[2] = 1;
    lamp.data[0x3E] = 1;  // in use
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::False && lamp.data[0x6B] == 0);
    lamp.data[0x3E] = 0;
    // Another Sim waiting to use the lamp forgets it once its table changes.
    auto& other = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    ts2::sim::QueuedInteraction waiting;
    waiting.object = lamp.id;
    waiting.id = 7;
    other.queue.push_back(waiting);
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True && lamp.data[0x6B] == 0x181);
    CHECK(other.queue.empty());
    other.queue.push_back(waiting);
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::False && other.queue.size() == 1);
}

// Find Best Interaction scores each advertising line a Sim may use by how much happier it would make
// it, divided by distance. The best that passes its check is the pick: the stack object, with my
// object data 0x14 its id. It runs once a tick.
void findBestInteractionPicksTheHappiestNearLine() {
    constexpr std::uint32_t kSnack = 0x0E0F0E0F;
    MemoryCodeSource code;
    // Steep curves, so one advertised point is worth a lot of happiness.
    code.addStrings(ts2::sim::kGlobalGroup, 0x28B, std::vector<std::string>(16, "(-100;0) (100;2000)"));
    ts2::fcns::Tunings tunings;
    tunings.values.push_back({"random selection count", 1.0f});  // always the best
    code.setTunings(tunings);
    auto snackType = typed(kSnack);
    snackType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    snackType.fields[0x19] = 1;  // can be owned
    code.addObjectType(kObjectGroup, snackType);
    ts2::ttab::InteractionTable table;
    auto line = [](std::uint32_t id, std::int16_t hunger) {
        ts2::ttab::Interaction l;
        l.stringIndex = id;
        l.action = static_cast<std::uint16_t>(0x1000 + id);
        l.flags = 0x40;  // adults
        l.autonomy = 50;
        l.attenuationCode = 4;  // high: 0.1 a tile
        l.motives.assign(1, std::vector<ts2::ttab::MotiveEffect>(16));
        l.motives[0][7] = {0, hunger, 0};
        return l;
    };
    table.interactions.push_back(line(5, 1000));
    table.interactions.back().flags |= 0x440000;  // its own queue icon, and it counts towards owning
    table.interactions.back().iconGuid = 0xABCD1234;
    table.interactions.back().iconIndex = 2;
    table.interactions.push_back(line(6, 5000));
    table.interactions.back().flags |= 0x80;  // a debug line: never autonomous
    table.interactions.push_back(line(7, 3000));
    table.interactions.back().test = 0x1003;  // the best, but its check fails
    table.interactions.push_back(line(8, 5000));
    table.interactions.back().autonomy = 200;  // above the Sim's autonomy level
    code.addInteractionTable(kObjectGroup, 0x80, table);
    code.add(kObjectGroup, 0x1003, bhav({expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 0, F, F)}));
    code.add(kObjectGroup, 0x1100, bhav({primitiveCall(0x0003, T, F)}));
    // Line 5's action tree: notes its stack object in temp 0 and my current interaction in temps 1-2.
    code.add(kObjectGroup, 0x1005, bhav({
        expr(owner::kTemp, 0, op::kAssign, owner::kStackObjectId, 0, 1, F),
        expr(owner::kTemp, 1, op::kAssign, owner::kMyPersonData, 0x50, 2, F),
        expr(owner::kTemp, 2, op::kAssign, owner::kMyPersonData, 0x15, T, F),
    }));
    code.add(kObjectGroup, 0x1101, bhav({primitiveCall(0x001E, T, F)}));
    Instruction pushChoice = primitiveCall(0x000D, T, F);
    pushChoice.operands[2] = 1;
    pushChoice.operands[14] = 2;
    code.add(kObjectGroup, 0x1102, bhav({pushChoice}));

    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    sim.personData[0x3A] = 27;   // adult
    sim.personData[0x24] = 100;  // autonomy level
    sim.motives.fill(50);
    sim.motives[7] = -50;
    sim.x = sim.y = 10 << 16;
    auto& far = world.create(kObjectGroup, snackType);
    far.x = 20 << 16;
    far.y = 10 << 16;
    auto& near = world.create(kObjectGroup, snackType);
    near.x = 11 << 16;
    near.y = 10 << 16;
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1100).outcome == Outcome::True);
    CHECK(sim.thread.stackObjectId == near.id && sim.data[0x14] == 5 && sim.personData[0x35] == near.id);
    // Gosub Found Action runs the pick's action tree on the Sim's stack, with the object as stack
    // object, and its queue icon is the one its line names, as a pie menu choice's would be.
    sim.thread.stackObjectId = near.id;
    CHECK(vm.run(sim, 0x1101).outcome == Outcome::True && sim.thread.temps[0] == near.id);
    // The line counts towards owning its object, whose type can be owned, up to 100.
    const auto owned = [&] {
        const auto* values = world.relationshipIfAny(near.id, sim.personData[0x1F]);
        return values != nullptr && values->size() == 2 ? (*values)[1] : -1;
    };
    CHECK(owned() == 1);
    world.relationship(near.id, sim.personData[0x1F])[1] = 99;
    for (int i = 0; i < 2; ++i) {
        sim.thread.stackObjectId = near.id;
        CHECK(vm.run(sim, 0x1101).outcome == Outcome::True && owned() == 100);
    }
    CHECK(sim.actionIconGuid == 0xABCD1234 && sim.actionIconIndex == 2 && sim.actionIconObject == near.id);
    CHECK(sim.thread.temps[1] == near.id && sim.thread.temps[2] == 5 && sim.personData[0x50] == 0);
    sim.thread.stackObjectId = 0;
    CHECK(vm.run(sim, 0x1101).outcome == Outcome::Error);
    CHECK(vm.run(sim, 0x1100).outcome == Outcome::False && sim.data[0x14] == -1);  // once a tick
    world.countTick();
    sim.motives[7] = 100;  // nothing left to gain
    CHECK(vm.run(sim, 0x1100).outcome == Outcome::False && sim.data[0x14] == -1);
    // With Free Will off (global 0x1E) a selectable Sim of the household picks nothing, but one with
    // bit 0x800 of person data 0x54 or that isn't selectable still does.
    sim.motives[7] = -50;
    vm.globals[ts2::sim::global::kFreeWill] = 0;
    sim.personData[0x9E] = 1;
    world.countTick();
    CHECK(vm.run(sim, 0x1100).outcome == Outcome::False && sim.data[0x14] == -1);
    sim.personData[0x54] = 0x800;
    world.countTick();
    CHECK(vm.run(sim, 0x1100).outcome == Outcome::True && sim.data[0x14] == 5);
    sim.personData[0x54] = 0;
    sim.personData[0x9E] = 0;
    world.countTick();
    CHECK(vm.run(sim, 0x1100).outcome == Outcome::True);
    sim.personData[0x9E] = 1;
    vm.globals[ts2::sim::global::kFreeWill] = 1;
    world.countTick();
    CHECK(vm.run(sim, 0x1100).outcome == Outcome::True);
    CHECK(sim.personData[0x35] == near.id);
    auto& pusher = world.create(kObjectGroup, typed(0x52525252));
    pusher.thread.stackObjectId = sim.id;
    CHECK(vm.run(pusher, 0x1102).outcome == Outcome::True);
    CHECK(sim.queue.size() == 1 && sim.queue.front().object == near.id && sim.queue.front().index == 5);
    CHECK(vm.run(sim, 0x1100).outcome == Outcome::False && sim.personData[0x35] == -1);
}

// A pet searches with its own kind: lines with its kind's flag, its own advertisements and its
// curves (small dogs 0x293). It likes lines on a Sim more when its relationship flags (value 1)
// towards that Sim have bit 0x800: 1 + global constant 0x15B entry 11 / 100.
void findBestInteractionWorksForPets() {
    constexpr std::uint32_t kBowl = 0x0E0F0E0F, kOwner = 0x0D0D0D0D;
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x293, std::vector<std::string>(16, "(-100;0) (100;2000)"));
    code.addConstants(ts2::sim::kGlobalGroup, 0x15B, std::vector<std::int16_t>(12, 100));
    ts2::fcns::Tunings tunings;
    tunings.values.push_back({"random selection count", 1.0f});
    code.setTunings(tunings);
    auto line = [](std::uint32_t id, std::uint32_t flags, std::size_t motive, std::int16_t value) {
        ts2::ttab::Interaction l;
        l.stringIndex = id;
        l.action = static_cast<std::uint16_t>(0x1000 + id);
        l.flags = flags;
        l.autonomy = 50;
        l.attenuationCode = 4;
        l.motives.assign(1, std::vector<ts2::ttab::MotiveEffect>(16, {0, 5000, 0}));  // humans only
        l.moreMotives.assign(3, std::vector<std::vector<ts2::ttab::MotiveEffect>>(16));
        l.moreMotives[2][motive].assign(1, ts2::ttab::MotiveEffect{0, value, 0});  // no personality: the range
        return l;
    };
    auto bowlType = typed(kBowl);
    bowlType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    code.addObjectType(kObjectGroup, bowlType);
    ts2::ttab::InteractionTable bowlTable;
    bowlTable.interactions.push_back(line(5, 0x40, 7, 9000));         // adult humans' flag
    bowlTable.interactions.push_back(line(6, 0x10000000, 13, 9000));  // small dogs, motive 13: nothing
    bowlTable.interactions.push_back(line(7, 0x10000000, 7, 1000));   // small dogs, hunger
    code.addInteractionTable(kObjectGroup, 0x80, bowlTable);
    auto ownerType = typed(kOwner, ts2::sim::kPersonType);
    ownerType.fields[ts2::objd::field::kInteractionTableId] = 0x81;
    code.addObjectType(kObjectGroup, ownerType);
    ts2::ttab::InteractionTable ownerTable;
    ownerTable.interactions.push_back(line(8, 0x10000000, 7, 600));
    code.addInteractionTable(kObjectGroup, 0x81, ownerTable);
    code.add(kObjectGroup, 0x1100, bhav({primitiveCall(0x0003, T, F)}));

    ts2::sim::World world;
    auto& dog = world.create(kObjectGroup, typed(0x17DDADE2, ts2::sim::kPersonType));
    dog.personData[0xBA] = 2;  // small dog
    dog.personData[0x3A] = 27;
    dog.personData[0x24] = 100;
    dog.personData[0x1F] = 1;
    dog.motives.fill(50);
    dog.motives[7] = -50;
    dog.x = dog.y = 10 << 16;
    auto& bowl = world.create(kObjectGroup, bowlType);
    bowl.x = 11 << 16;
    bowl.y = 10 << 16;
    auto& owner = world.create(kObjectGroup, ownerType);
    owner.personData[0x3A] = 27;
    owner.personData[0x1F] = 2;
    owner.x = 10 << 16;
    owner.y = 11 << 16;
    Vm vm(code, {}, &world);
    CHECK(vm.run(dog, 0x1100).outcome == Outcome::True && dog.data[0x14] == 7 && dog.thread.stackObjectId == bowl.id);
    world.countTick();
    world.neighborRelationship(1, 2) = {0, 0x800};
    CHECK(vm.run(dog, 0x1100).outcome == Outcome::True && dog.data[0x14] == 8 && dog.thread.stackObjectId == owner.id);
}

// A visitor (person data 0x20 not 0) is refused every line without flag 0x01 when the line is
// checked, as a resident is not, so it picks the best line visitors may use.
void findBestInteractionKeepsVisitorsToTheirLines() {
    constexpr std::uint32_t kSnack = 0x0E0F0E0F;
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x28B, std::vector<std::string>(16, "(-100;0) (100;2000)"));
    ts2::fcns::Tunings tunings;
    tunings.values.push_back({"random selection count", 1.0f});
    code.setTunings(tunings);
    auto snackType = typed(kSnack);
    snackType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    code.addObjectType(kObjectGroup, snackType);
    ts2::ttab::InteractionTable table;
    auto line = [](std::uint32_t id, std::int16_t hunger, std::uint32_t flags) {
        ts2::ttab::Interaction l;
        l.stringIndex = id;
        l.action = static_cast<std::uint16_t>(0x1000 + id);
        l.flags = flags;
        l.autonomy = 50;
        l.attenuationCode = 4;
        l.motives.assign(1, std::vector<ts2::ttab::MotiveEffect>(16));
        l.motives[0][7] = {0, hunger, 0};
        return l;
    };
    table.interactions.push_back(line(5, 5000, 0x40));         // adults, residents only
    table.interactions.push_back(line(6, 1000, 0x40 | 0x01));  // adults, visitors too
    code.addInteractionTable(kObjectGroup, 0x80, table);
    code.add(kObjectGroup, 0x1100, bhav({primitiveCall(0x0003, T, F)}));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    sim.personData[0x3A] = 27;
    sim.personData[0x24] = 100;
    sim.motives.fill(50);
    sim.motives[7] = -50;
    sim.x = sim.y = 10 << 16;
    auto& snack = world.create(kObjectGroup, snackType);
    snack.x = 11 << 16;
    snack.y = 10 << 16;
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1100).outcome == Outcome::True && sim.data[0x14] == 5);
    world.countTick();
    sim.personData[0x20] = 1;
    CHECK(vm.run(sim, 0x1100).outcome == Outcome::True && sim.data[0x14] == 6);
}

// Find Best Interaction leaves out objects in rooms the Sim can't reach from its own, unless it keeps
// to one room (operand flag 0x02), where only that room counts.
void findBestInteractionKeepsToReachableRooms() {
    constexpr std::uint32_t kSnack = 0x0E0F0E0F;
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x28B, std::vector<std::string>(16, "(-100;0) (100;2000)"));
    ts2::fcns::Tunings tunings;
    tunings.values.push_back({"random selection count", 1.0f});
    code.setTunings(tunings);
    auto snackType = typed(kSnack);
    snackType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    code.addObjectType(kObjectGroup, snackType);
    ts2::ttab::InteractionTable table;
    ts2::ttab::Interaction line;
    line.stringIndex = 5;
    line.action = 0x1005;
    line.flags = 0x40;
    line.autonomy = 50;
    line.attenuationCode = 4;
    line.motives.assign(1, std::vector<ts2::ttab::MotiveEffect>(16));
    line.motives[0][7] = {0, 5000, 0};
    table.interactions.push_back(line);
    code.addInteractionTable(kObjectGroup, 0x80, table);
    code.add(kObjectGroup, 0x1100, bhav({primitiveCall(0x0003, T, F)}));
    auto inRoom = primitiveCall(0x0003, T, F);
    inRoom.operands[3] = 0x02;
    code.add(kObjectGroup, 0x1101, bhav({inRoom}));
    const auto g = squareRoom(false);
    ts2::sim::World world;
    world.setRooms(ts2::sim::RoomMap(g));
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    sim.personData[0x3A] = 27;
    sim.personData[0x24] = 100;
    sim.motives.fill(50);
    sim.motives[7] = -50;
    sim.x = sim.y = 10 << 16;
    sim.data[0x1D] = 5;
    auto& snack = world.create(kObjectGroup, snackType);
    snack.x = 11 << 16;
    snack.y = 10 << 16;
    snack.data[0x1D] = 0;
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1100).outcome == Outcome::False);
    world.countTick();
    world.setRoomJoiningWalls({{g.points[0], g.points[1], 0x12345678}});
    CHECK(vm.run(sim, 0x1100).outcome == Outcome::True && sim.thread.stackObjectId == snack.id);
    // Keeping to the room in temp 0: the snack's room, reachable or not.
    world.setRoomJoiningWalls({});
    world.countTick();
    sim.thread.temps[0] = 0;
    CHECK(vm.run(sim, 0x1101).outcome == Outcome::True && sim.thread.stackObjectId == snack.id);
}

// A pick autonomy remembers scores times its line's memory multiplier on the same object, so the
// Sim tries the farther snack next. Once the memory's time is up the nearer one wins again.
void findBestInteractionRemembersItsPicks(bool memoryOff) {
    constexpr std::uint32_t kSnack = 0x0E0F0E0F;
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x28B, std::vector<std::string>(16, "(-100;0) (100;2000)"));
    ts2::fcns::Tunings tunings;
    tunings.values.push_back({"random selection count", 1.0f});
    tunings.values.push_back({"max duration autonomy memory ", 10.0f});
    if (memoryOff) {
        tunings.values.push_back({"autonomy deactivate Memory", 1.0f});
    }
    code.setTunings(tunings);
    auto snackType = typed(kSnack);
    snackType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    code.addObjectType(kObjectGroup, snackType);
    ts2::ttab::InteractionTable table;
    ts2::ttab::Interaction line;
    line.stringIndex = 5;
    line.action = 0x1005;
    line.flags = 0x40;  // adults
    line.autonomy = 50;
    line.attenuationCode = 4;  // high: 0.1 a tile
    line.motives.assign(1, std::vector<ts2::ttab::MotiveEffect>(16));
    line.motives[0][7] = {0, 1000, 0};
    table.interactions.push_back(line);
    code.addInteractionTable(kObjectGroup, 0x80, table);
    code.add(kObjectGroup, 0x1100, bhav({primitiveCall(0x0003, T, F)}));

    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    sim.personData[0x3A] = 27;   // adult
    sim.personData[0x24] = 100;  // autonomy level
    sim.motives.fill(50);
    sim.motives[7] = -50;
    sim.x = sim.y = 10 << 16;
    auto& near = world.create(kObjectGroup, snackType);
    near.x = 11 << 16;
    near.y = 10 << 16;
    auto& far = world.create(kObjectGroup, snackType);
    far.x = 13 << 16;
    far.y = 10 << 16;
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1100).outcome == Outcome::True && sim.personData[0x35] == near.id);
    world.countTick();
    CHECK(vm.run(sim, 0x1100).outcome == Outcome::True && sim.personData[0x35] == (memoryOff ? near.id : far.id));
    for (int i = 0; i < 10; ++i) {
        world.countTick();
    }
    CHECK(vm.run(sim, 0x1100).outcome == Outcome::True && sim.personData[0x35] == near.id);
}

// The social bias: a Sim keeps away from the places near a Sim it is furious at and is drawn to
// those near a Sim it is attracted to, by the tokens in its neighbor inventory.
void findBestInteractionWeighsTheSocialBias() {
    constexpr std::uint32_t kSnack = 0x0E0F0E0F;
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x28B, std::vector<std::string>(16, "(-100;0) (100;2000)"));
    ts2::fcns::Tunings tunings;
    tunings.values.push_back({"random selection count", 1.0f});
    tunings.values.push_back({"max duration autonomy memory ", 0.0f});  // no memory
    tunings.values.push_back({"min autonomy score for family", 0.001f});
    code.setTunings(tunings);
    auto snackType = typed(kSnack);
    snackType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    code.addObjectType(kObjectGroup, snackType);
    ts2::ttab::InteractionTable table;
    ts2::ttab::Interaction line;
    line.stringIndex = 5;
    line.action = 0x1005;
    line.flags = 0x40;  // adults
    line.autonomy = 50;
    line.attenuationCode = 4;  // high: 0.1 a tile
    line.motives.assign(1, std::vector<ts2::ttab::MotiveEffect>(16));
    line.motives[0][7] = {0, 1000, 0};
    table.interactions.push_back(line);
    code.addInteractionTable(kObjectGroup, 0x80, table);
    code.add(kObjectGroup, 0x1100, bhav({primitiveCall(0x0003, T, F)}));

    ts2::sim::World world;
    auto person = [&](std::int16_t neighbor, int x) -> ts2::sim::SimObject& {
        auto& s = world.create(kObjectGroup, typed(0x51515100u + static_cast<std::uint32_t>(neighbor), ts2::sim::kPersonType));
        s.personData[0x3A] = 27;  // adult
        s.personData[0x1F] = neighbor;
        s.x = x << 16;
        s.y = 10 << 16;
        return s;
    };
    auto& sim = person(3, 10);
    sim.personData[0x24] = 100;  // autonomy level
    sim.motives.fill(50);
    sim.motives[7] = -50;
    auto& near = world.create(kObjectGroup, snackType);
    near.x = 11 << 16;
    near.y = 10 << 16;
    auto& far = world.create(kObjectGroup, snackType);
    far.x = 13 << 16;
    far.y = 10 << 16;
    person(7, 11);  // by the near snack
    person(9, 13);  // by the far one
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1100).outcome == Outcome::True && sim.personData[0x35] == near.id);

    auto& tokens = world.inventory(ts2::sim::InventoryKind::Neighbor, 3)->singular;
    tokens.push_back(std::make_shared<ts2::sim::InventoryToken>(ts2::sim::InventoryToken{0xCF505AB0, 0, 0, 0, 0, {7, 0, 100}}));
    world.countTick();
    CHECK(vm.run(sim, 0x1100).outcome == Outcome::True && sim.personData[0x35] == far.id);

    tokens.clear();
    tokens.push_back(std::make_shared<ts2::sim::InventoryToken>(ts2::sim::InventoryToken{0x2F4D6811, 0, 0, 0, 0, {100, 9}}));
    world.countTick();
    CHECK(vm.run(sim, 0x1100).outcome == Outcome::True && sim.personData[0x35] == far.id);

    // On an outing with Sim 9.
    tokens.clear();
    tokens.push_back(std::make_shared<ts2::sim::InventoryToken>(ts2::sim::InventoryToken{0xEF5079E1, 0, 0, 0, 0, {100, 9}}));
    world.countTick();
    CHECK(vm.run(sim, 0x1100).outcome == Outcome::True && sim.personData[0x35] == far.id);
}

// A Sim running a joinable interaction offers the line its joining index names, checked with param 1 set.
void findBestInteractionOffersToJoin() {
    constexpr std::uint32_t kTv = 0x0E0F0E12, kSimType = 0x51515301;
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x28B, std::vector<std::string>(16, "(-100;0) (100;2000)"));
    ts2::fcns::Tunings tunings;
    tunings.values.push_back({"random selection count", 1.0f});
    tunings.values.push_back({"max duration autonomy memory ", 0.0f});
    tunings.values.push_back({"min autonomy score for family", 0.001f});
    code.setTunings(tunings);
    auto line = [](std::uint32_t id, std::uint16_t action, std::uint16_t test, std::int16_t fun) {
        ts2::ttab::Interaction l;
        l.stringIndex = id;
        l.action = action;
        l.test = test;
        l.flags = 0x40;  // adults
        l.autonomy = 50;
        l.attenuationCode = 4;
        l.motives.assign(1, std::vector<ts2::ttab::MotiveEffect>(16));
        l.motives[0][7] = {0, fun, 0};
        return l;
    };
    auto tvType = typed(kTv);
    tvType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    code.addObjectType(kObjectGroup, tvType);
    ts2::ttab::InteractionTable tvTable;
    auto watch = line(5, 0x1005, 0, 500);
    watch.flags |= 0x2;
    watch.joiningIndex = 6;
    tvTable.interactions.push_back(watch);
    tvTable.interactions.push_back(line(6, 0x1006, 0x1003, 1000));  // its check wants param 1 set
    code.addInteractionTable(kObjectGroup, 0x80, tvTable);
    auto simType = typed(kSimType, ts2::sim::kPersonType);
    simType.fields[ts2::objd::field::kInteractionTableId] = 0x81;
    code.addObjectType(kObjectGroup, simType);
    ts2::ttab::InteractionTable simTable;
    simTable.interactions.push_back(line(7, 0x1007, 0x1004, 100));  // a social whose check fails
    code.addInteractionTable(kObjectGroup, 0x81, simTable);
    code.add(kObjectGroup, 0x1003, bhav({expr(owner::kParam, 1, op::kNotEqual, owner::kLiteral, 0, T, F)}));
    code.add(kObjectGroup, 0x1004, bhav({expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 0, F, F)}));
    code.add(kObjectGroup, 0x1100, bhav({primitiveCall(0x0003, T, F)}));

    ts2::sim::World world;
    auto person = [&](std::int16_t neighbor, int x) -> ts2::sim::SimObject& {
        auto& s = world.create(kObjectGroup, simType);
        s.personData[0x3A] = 27;
        s.personData[0x1F] = neighbor;
        s.personData[0x24] = 100;
        s.x = x << 16;
        s.y = 10 << 16;
        return s;
    };
    auto& sim = person(3, 10);
    sim.motives.fill(50);
    sim.motives[7] = -50;
    auto& tv = world.create(kObjectGroup, tvType);
    tv.x = 12 << 16;
    tv.y = 10 << 16;
    auto& watcher = person(4, 13);
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1100).outcome == Outcome::True && sim.personData[0x35] == tv.id && sim.data[0x14] == 5);

    ts2::sim::QueuedInteraction watching;
    watching.object = tv.id;
    watching.index = 5;
    watcher.running = watching;
    world.countTick();
    CHECK(vm.run(sim, 0x1100).outcome == Outcome::True && sim.personData[0x35] == tv.id && sim.data[0x14] == 6);
}

// An object owned by the Sim scores more, unless the ownership bias is 0 as shipped.
void findBestInteractionWeighsOwnership(bool shippedBias) {
    constexpr std::uint32_t kSnack = 0x0E0F0E13;
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x28B, std::vector<std::string>(16, "(-100;0) (100;2000)"));
    ts2::fcns::Tunings tunings;
    tunings.values.push_back({"random selection count", 1.0f});
    tunings.values.push_back({"max duration autonomy memory ", 0.0f});
    tunings.values.push_back({"min autonomy score for family", 0.001f});
    if (shippedBias) {
        tunings.values.push_back({"autonomy ownership bias", 0.0f});
    }
    code.setTunings(tunings);
    auto snackType = typed(kSnack);
    snackType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    snackType.fields[0x19] = 1;
    code.addObjectType(kObjectGroup, snackType);
    ts2::ttab::InteractionTable table;
    ts2::ttab::Interaction line;
    line.stringIndex = 5;
    line.action = 0x1005;
    line.flags = 0x40;
    line.autonomy = 50;
    line.attenuationCode = 4;
    line.motives.assign(1, std::vector<ts2::ttab::MotiveEffect>(16));
    line.motives[0][7] = {0, 1000, 0};
    table.interactions.push_back(line);
    code.addInteractionTable(kObjectGroup, 0x80, table);
    code.add(kObjectGroup, 0x1100, bhav({primitiveCall(0x0003, T, F)}));

    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515401, ts2::sim::kPersonType));
    sim.personData[0x3A] = 27;
    sim.personData[0x1F] = 3;
    sim.personData[0x24] = 100;
    sim.x = 10 << 16;
    sim.y = 10 << 16;
    sim.motives.fill(50);
    sim.motives[7] = -50;
    auto& near = world.create(kObjectGroup, snackType);
    near.x = 11 << 16;
    near.y = 10 << 16;
    auto& far = world.create(kObjectGroup, snackType);
    far.x = 13 << 16;
    far.y = 10 << 16;
    world.relationship(far.id, 3) = {0, 5};
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1100).outcome == Outcome::True && sim.personData[0x35] == (shippedBias ? near.id : far.id));
}

// With Seasons, a very hot Sim likes an outdoor snack half as much.
void findBestInteractionWeighsTemperature(bool seasons, std::int16_t warmth, bool outdoorPicked) {
    constexpr std::uint32_t kSnack = 0x0E0F0E14, kReceptivityGroup = 0x7F000003;
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x28B, std::vector<std::string>(16, "(-100;0) (100;2000)"));
    ts2::fcns::Tunings tunings;
    tunings.values.push_back({"random selection count", 1.0f});
    tunings.values.push_back({"max duration autonomy memory ", 0.0f});
    tunings.values.push_back({"min autonomy score for family", 0.001f});
    code.setTunings(tunings);
    code.addObjectType(kReceptivityGroup, typed(0xD216EE01));
    code.addConstants(kReceptivityGroup, 0x1016, {50, 75, 100, 75, 50});
    code.addConstants(ts2::sim::kGlobalGroup, 0x17F, {85, 30, -30, -85, 0});
    auto snackType = typed(kSnack);
    snackType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    code.addObjectType(kObjectGroup, snackType);
    ts2::ttab::InteractionTable table;
    ts2::ttab::Interaction line;
    line.stringIndex = 5;
    line.action = 0x1005;
    line.flags = 0x40;
    line.autonomy = 50;
    line.attenuationCode = 4;
    line.motives.assign(1, std::vector<ts2::ttab::MotiveEffect>(16));
    line.motives[0][7] = {0, 1000, 0};
    table.interactions.push_back(line);
    code.addInteractionTable(kObjectGroup, 0x80, table);
    code.add(kObjectGroup, 0x1100, bhav({primitiveCall(0x0003, T, F)}));

    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515501, ts2::sim::kPersonType));
    sim.personData[0x3A] = 27;
    sim.personData[0x24] = 100;
    sim.personData[0x14] = warmth;
    sim.x = 10 << 16;
    sim.y = 10 << 16;
    sim.motives.fill(50);
    sim.motives[7] = -50;
    auto& outdoor = world.create(kObjectGroup, snackType);
    outdoor.x = 11 << 16;
    outdoor.y = 10 << 16;
    auto& indoor = world.create(kObjectGroup, snackType);
    indoor.x = 13 << 16;
    indoor.y = 10 << 16;
    indoor.data[0x1D] = 1;
    Vm vm(code, {}, &world);
    vm.globals[ts2::sim::global::kGameEdition] = seasons ? 0x81 : 0x01;
    CHECK(vm.run(sim, 0x1100).outcome == Outcome::True && sim.personData[0x35] == (outdoorPicked ? outdoor.id : indoor.id));
}

void findBestInteractionIgnoresFarEnvironment(std::int16_t room, std::uint16_t test, bool picked) {
    constexpr std::uint32_t kPlant = 0x0E0F0E15;
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x28B, std::vector<std::string>(16, "(-100;0) (100;2000)"));
    ts2::fcns::Tunings tunings;
    tunings.values.push_back({"random selection count", 1.0f});
    tunings.values.push_back({"min autonomy score for family", 0.001f});
    code.setTunings(tunings);
    auto plantType = typed(kPlant);
    plantType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    code.addObjectType(kObjectGroup, plantType);
    ts2::ttab::InteractionTable table;
    ts2::ttab::Interaction line;
    line.stringIndex = 5;
    line.action = 0x1005;
    line.test = test;
    line.flags = 0x40;
    line.autonomy = 50;
    line.motives.assign(1, std::vector<ts2::ttab::MotiveEffect>(16));
    line.motives[0][13] = {1000, 1000, 0};
    table.interactions.push_back(line);
    code.addInteractionTable(kObjectGroup, 0x80, table);
    code.add(kObjectGroup, 0x1003, bhav({expr(0x1C, 2, op::kAssign, owner::kLiteral, 0, T, F)}));
    code.add(kObjectGroup, 0x1004, bhav({expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 0, T, F)}));
    code.add(kObjectGroup, 0x1100, bhav({primitiveCall(0x0003, T, F)}));

    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515502, ts2::sim::kPersonType));
    sim.personData[0x3A] = 27;
    sim.personData[0x24] = 100;
    sim.x = sim.y = 10 << 16;
    sim.motives.fill(50);
    auto& plant = world.create(kObjectGroup, plantType);
    plant.x = 11 << 16;
    plant.y = 10 << 16;
    plant.data[0x1D] = room;
    Vm vm(code, {}, &world);
    CHECK((vm.run(sim, 0x1100).outcome == Outcome::True) == picked);
}

// Autonomy skips an object whose tile is outside the lot's bounds.
void findBestInteractionSkipsObjectsOffTheLot(bool bounded) {
    constexpr std::uint32_t kSnack = 0x0E0F0E15;
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x28B, std::vector<std::string>(16, "(-100;0) (100;2000)"));
    ts2::fcns::Tunings tunings;
    tunings.values.push_back({"random selection count", 1.0f});
    tunings.values.push_back({"max duration autonomy memory ", 0.0f});
    tunings.values.push_back({"min autonomy score for family", 0.001f});
    code.setTunings(tunings);
    auto snackType = typed(kSnack);
    snackType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    code.addObjectType(kObjectGroup, snackType);
    ts2::ttab::InteractionTable table;
    ts2::ttab::Interaction line;
    line.stringIndex = 5;
    line.action = 0x1005;
    line.flags = 0x40;
    line.autonomy = 50;
    line.attenuationCode = 4;
    line.motives.assign(1, std::vector<ts2::ttab::MotiveEffect>(16));
    line.motives[0][7] = {0, 1000, 0};
    table.interactions.push_back(line);
    code.addInteractionTable(kObjectGroup, 0x80, table);
    code.add(kObjectGroup, 0x1100, bhav({primitiveCall(0x0003, T, F)}));

    ts2::sim::World world;
    if (bounded) {
        world.setTileBounds(ts2::sim::World::TileBounds{.minX = 0, .minY = 0, .maxX = 20, .maxY = 10, .minLevel = -1, .maxLevel = 4});
    }
    auto& sim = world.create(kObjectGroup, typed(0x51515502, ts2::sim::kPersonType));
    sim.personData[0x3A] = 27;
    sim.personData[0x24] = 100;
    sim.x = 10 << 16;
    sim.y = 10 << 16;
    sim.level = 1;
    sim.motives.fill(50);
    sim.motives[7] = -50;
    auto& near = world.create(kObjectGroup, snackType);
    near.x = 11 << 16;  // the bounds' y 11, past their last tile 10
    near.y = 10 << 16;
    near.level = 1;
    auto& far = world.create(kObjectGroup, snackType);
    far.x = 6 << 16;
    far.y = 10 << 16;
    far.level = 1;
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1100).outcome == Outcome::True && sim.personData[0x35] == (bounded ? far.id : near.id));
}

void autonomyTakesTheOtherDistanceFormula() {
    for (const auto& [formula, tuning, picks] : {std::tuple{0.0f, 0.0f, true}, std::tuple{1.0f, 0.0f, false}, std::tuple{1.0f, 2.0f, true}}) {
        constexpr std::uint32_t kSnack = 0x0E0F0E16;
        MemoryCodeSource code;
        code.addStrings(ts2::sim::kGlobalGroup, 0x28B, std::vector<std::string>(16, "(-100;0) (100;2000)"));
        ts2::fcns::Tunings tunings;
        tunings.values.push_back({"autonomy attenuation formula", formula});
        tunings.values.push_back({"autonomy attenuation tuning", tuning});
        code.setTunings(tunings);
        auto snackType = typed(kSnack);
        snackType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
        code.addObjectType(kObjectGroup, snackType);
        ts2::ttab::InteractionTable table;
        ts2::ttab::Interaction line;
        line.stringIndex = 5;
        line.action = 0x1005;
        line.flags = 0x40;
        line.autonomy = 50;
        line.attenuationCode = 4;
        line.motives.assign(1, std::vector<ts2::ttab::MotiveEffect>(16));
        line.motives[0][7] = {0, 1000, 0};
        table.interactions.push_back(line);
        code.addInteractionTable(kObjectGroup, 0x80, table);
        code.add(kObjectGroup, 0x1100, bhav({primitiveCall(0x0003, T, F)}));
        ts2::sim::World world;
        auto& sim = world.create(kObjectGroup, typed(0x51515503, ts2::sim::kPersonType));
        sim.personData[0x3A] = 27;
        sim.personData[0x24] = 100;
        sim.motives.fill(50);
        sim.motives[7] = -50;
        sim.x = sim.y = 10 << 16;
        auto& snack = world.create(kObjectGroup, snackType);
        snack.x = 11 << 16;
        snack.y = 10 << 16;
        Vm vm(code, {}, &world);
        CHECK(vm.run(sim, 0x1100).outcome == (picks ? Outcome::True : Outcome::False));
    }
}

// The relationships panel's chemistry level, with the shipped "Attraction Tuning".
void chemistryLevelsFollowTheAttractionScores() {
    std::vector<std::int16_t> tuning(46, 0);
    const std::int16_t first[]{1, 35, 90, -25, -55, -75};
    std::copy(std::begin(first), std::end(first), tuning.begin());
    tuning[45] = 50;
    auto pair = [](std::int16_t mine, std::int16_t theirs) {
        ts2::sim::ChemistryPair p;
        p.flags = static_cast<std::int16_t>(0x8000);
        p.mine = mine;
        p.theirs = theirs;
        p.age[0] = p.age[1] = 27;
        p.gender[0] = 0;
        p.gender[1] = 1;
        p.likesMale[1] = 100;
        p.likesFemale[0] = 100;
        return p;
    };
    auto level = [&](const ts2::sim::ChemistryPair& p) { return ts2::sim::chemistryOf(p, tuning).level; };
    CHECK(level(pair(100, 80)) == 7);
    CHECK(level(pair(60, 50)) == 6);
    CHECK(level(pair(20, 10)) == 5);
    CHECK(level(pair(0, 0)) == 4);
    CHECK(level(pair(60, -30)) == 3);   // a score under -25 takes 50 off the mean
    CHECK(level(pair(-30, 0)) == 2);
    CHECK(level(pair(-50, -60)) == 1);
    CHECK(ts2::sim::chemistryOf(pair(60, 50), tuning).key == 55);

    auto p = pair(100, 80);
    p.flags = 0;
    CHECK(level(p) == 0);
    p = pair(100, 80);
    p.likesMale[1] = 0;
    CHECK(level(p) == 0);
    p = pair(100, 80);
    p.age[1] = 17;  // a teen
    CHECK(level(p) == 0);
    p = pair(100, 80);
    p.age[0] = 8;  // a child
    p.family = true;
    CHECK(level(p) == 4);
    p.flags |= 0x08;  // married
    CHECK(level(p) == 0);
}

// On an outing, a joinable line is worth more where a Sim of the same group runs it.
void findBestInteractionJoinsTheGroup() {
    constexpr std::uint32_t kSnack = 0x0E0F0E10;
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x28B, std::vector<std::string>(16, "(-100;0) (100;2000)"));
    ts2::fcns::Tunings tunings;
    tunings.values.push_back({"random selection count", 1.0f});
    tunings.values.push_back({"max duration autonomy memory ", 0.0f});
    tunings.values.push_back({"min autonomy score for family", 0.001f});
    code.setTunings(tunings);
    auto snackType = typed(kSnack);
    snackType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    code.addObjectType(kObjectGroup, snackType);
    ts2::ttab::InteractionTable table;
    ts2::ttab::Interaction line;
    line.stringIndex = 5;
    line.action = 0x1005;
    line.flags = 0x40 | 0x2;
    line.autonomy = 50;
    line.attenuationCode = 4;
    line.motives.assign(1, std::vector<ts2::ttab::MotiveEffect>(16));
    line.motives[0][7] = {0, 1000, 0};
    table.interactions.push_back(line);
    code.addInteractionTable(kObjectGroup, 0x80, table);
    code.add(kObjectGroup, 0x1100, bhav({primitiveCall(0x0003, T, F)}));

    ts2::sim::World world;
    auto person = [&](std::int16_t neighbor, int x) -> ts2::sim::SimObject& {
        auto& s = world.create(kObjectGroup, typed(0x51515200u + static_cast<std::uint32_t>(neighbor), ts2::sim::kPersonType));
        s.personData[0x3A] = 27;
        s.personData[0x1F] = neighbor;
        s.x = x << 16;
        s.y = 10 << 16;
        // In Sim 9's group, with no pull toward Sim 9.
        world.inventory(ts2::sim::InventoryKind::Neighbor, neighbor)->singular.push_back(
            std::make_shared<ts2::sim::InventoryToken>(ts2::sim::InventoryToken{0xEF5079E1, 0, 0, 0, 0, {0, 9}}));
        return s;
    };
    auto& sim = person(3, 10);
    sim.personData[0x24] = 100;
    sim.motives.fill(50);
    sim.motives[7] = -50;
    auto& near = world.create(kObjectGroup, snackType);
    near.x = 11 << 16;
    near.y = 10 << 16;
    auto& far = world.create(kObjectGroup, snackType);
    far.x = 13 << 16;
    far.y = 10 << 16;
    auto& mate = person(7, 30);
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1100).outcome == Outcome::True && sim.personData[0x35] == near.id);

    mate.running = ts2::sim::QueuedInteraction{};
    mate.personData[0xA4] = 1;
    mate.personData[0x50] = far.id;
    mate.personData[0x15] = 5;
    world.countTick();
    CHECK(vm.run(sim, 0x1100).outcome == Outcome::True && sim.personData[0x35] == far.id);
}

// A check tree autonomy runs before scoring offers lines with Add/Change the Action String. Each
// is weighed as a candidate of its own with the params it was offered with, even when the check
// then fails, and Gosub Found Action runs the line's tree with those params and that name.
// A line whose check offers lines is not a candidate itself, whether its check passes or not: only
// what it offered is, with its own name and params.
void weighOfferedLines(bool checkPasses) {
    constexpr std::uint32_t kToy = 0x0E0F0E11;
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x28B, std::vector<std::string>(16, "(-100;0) (100;2000)"));
    ts2::fcns::Tunings tunings;
    tunings.values.push_back({"random selection count", 1.0f});
    code.setTunings(tunings);
    auto toyType = typed(kToy);
    toyType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    code.addObjectType(kObjectGroup, toyType);
    code.addStrings(kObjectGroup, 0x12E, {"Play Tag"});
    ts2::ttab::InteractionTable table;
    ts2::ttab::Interaction line;
    line.stringIndex = 5;
    line.action = 0x1005;
    line.test = 0x1003;
    line.flags = 0x40;  // adults
    line.autonomy = 50;
    line.attenuationCode = 4;
    line.motives.assign(1, std::vector<ts2::ttab::MotiveEffect>(16));
    line.motives[0][7] = {0, 1000, 0};
    table.interactions.push_back(line);
    code.addInteractionTable(kObjectGroup, 0x80, table);
    Instruction offer;
    offer.opcode = 0x0032;
    offer.trueTarget = 2;
    offer.falseTarget = E;
    offer.operands[14] = 1;  // "Play Tag"
    code.add(kObjectGroup, 0x1003, bhav({
        expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 42, 1, E),
        offer,
        expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 0, checkPasses ? T : F, checkPasses ? T : F),
    }));
    code.add(kObjectGroup, 0x1005, bhav({
        expr(owner::kTemp, 1, op::kAssign, owner::kParam, 1, 1, F),
        expr(owner::kTemp, 2, op::kAssign, owner::kParam, 0, T, F),
    }));
    code.add(kObjectGroup, 0x1100, bhav({primitiveCall(0x0003, T, F)}));
    code.add(kObjectGroup, 0x1101, bhav({primitiveCall(0x001E, T, F)}));
    Instruction push = primitiveCall(0x000D, T, F);
    push.operands[2] = 2;
    push.operands[3] = 0x20;
    push.operands[14] = 0x02;
    code.add(kObjectGroup, 0x1102, bhav({push}));

    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    sim.personData[0x3A] = 27;
    sim.personData[0x24] = 100;
    sim.motives.fill(50);
    sim.motives[7] = -50;
    sim.x = sim.y = 10 << 16;
    auto& toy = world.create(kObjectGroup, toyType);
    toy.x = 11 << 16;
    toy.y = 10 << 16;
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1100).outcome == Outcome::True && sim.thread.stackObjectId == toy.id && sim.data[0x14] == 5);
    CHECK(sim.foundName == "Play Tag" && sim.foundParams[0] == toy.id && sim.foundParams[1] == 42);
    CHECK(vm.run(sim, 0x1101).outcome == Outcome::True && sim.thread.temps[1] == 42 && sim.thread.temps[2] == toy.id);
    CHECK(sim.actionString == "Play Tag" && sim.interactionPartner == toy.id);

    sim.foundIcon = {sim.id, 0x1234, 3};
    sim.thread.stackObjectId = sim.id;
    CHECK(vm.run(sim, 0x1102).outcome == (checkPasses ? Outcome::True : Outcome::False));
    if (checkPasses) {
        CHECK(sim.queue.size() == 1 && sim.queue[0].object == toy.id && sim.queue[0].args[0] == toy.id && sim.queue[0].args[1] == 42);
        CHECK(sim.queue[0].partner == sim.id && sim.queue[0].iconGuid == 0x1234 && sim.queue[0].iconIndex == 3);
    }
}

void findBestInteractionWeighsOfferedLines() {
    weighOfferedLines(false);
    weighOfferedLines(true);
}

// A check tree that writes its line's advertisement runs before the line is scored, and the line
// is scored as the tree left it.
void findBestInteractionScoresWhatCheckTreesAdvertise() {
    constexpr std::uint32_t kToy = 0x0E0F0E10;
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x28B, std::vector<std::string>(16, "(-100;0) (100;2000)"));
    ts2::fcns::Tunings tunings;
    tunings.values.push_back({"random selection count", 1.0f});
    code.setTunings(tunings);
    auto toyType = typed(kToy);
    toyType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    code.addObjectType(kObjectGroup, toyType);
    ts2::ttab::InteractionTable table;
    for (std::uint32_t id : {1u, 2u}) {
        ts2::ttab::Interaction l;
        l.stringIndex = id;
        l.action = static_cast<std::uint16_t>(0x1000 + id);
        l.flags = 0x40;
        l.autonomy = 50;
        l.attenuationCode = 1;
        l.motives.assign(1, std::vector<ts2::ttab::MotiveEffect>(16));
        l.motives[0][15] = {0, static_cast<std::int16_t>(id == 1 ? 1000 : 1), 0};
        table.interactions.push_back(l);
    }
    table.interactions[1].test = 0x1010;  // raises line 2's fun advertisement to 5000
    code.addInteractionTable(kObjectGroup, 0x80, table);
    code.add(kObjectGroup, 0x1010, bhav({expr(ts2::sim::owner::kCheckTreeAdRange, 15, op::kAssign, owner::kLiteral, 5000, T, E)}));
    code.add(kObjectGroup, 0x1100, bhav({primitiveCall(0x0003, T, F)}));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    sim.personData[0x3A] = 27;
    sim.personData[0x24] = 100;
    sim.motives.fill(-50);
    sim.x = sim.y = 5 << 16;
    world.create(kObjectGroup, toyType).x = 6 << 16;
    sim.thread.temps[0] = 77;
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1100).outcome == Outcome::True && sim.data[0x14] == 2);
    CHECK(sim.thread.temps[0] == 77);  // the Sim keeps its own temps
}

// Check trees that change the line they test run before it is scored: assigning to its
// advertisement, Lua, the action string, functional and named trees, also in a tree they call.
void checkTreeKindsFindTreesThatChangeTheLine() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({expr(0x0C, 2, op::kGreater, owner::kLiteral, 0, T, F)}));  // only reads
    code.add(kObjectGroup, 0x1001, bhav({expr(0x1C, 2, op::kAssign, owner::kLiteral, 5, T, F)}));
    code.add(kObjectGroup, 0x1002, bhav({primitiveCall(0x0032, T, F)}));
    code.add(kObjectGroup, 0x1003, bhav({call(0x1002, T, F)}));
    code.add(kObjectGroup, 0x1004, bhav({call(0x1004, T, F), call(0x1000, T, F)}));  // calls itself
    ts2::sim::CheckTreeKinds kinds(code);
    CHECK(!kinds.changesLine(kObjectGroup, 0x1000));
    CHECK(kinds.changesLine(kObjectGroup, 0x1001));
    CHECK(kinds.changesLine(kObjectGroup, 0x1002));
    CHECK(kinds.changesLine(kObjectGroup, 0x1003));
    CHECK(!kinds.changesLine(kObjectGroup, 0x1004));
    CHECK(!kinds.changesLine(kObjectGroup, 0x1FFF));  // missing
}

void advertisersListObjectsByMotive() {
    constexpr std::uint32_t kFridge = 0x0D0D0D0D, kDebugOnly = 0x0E0E0E0E, kHidden = 0x0F0F0F0F;
    MemoryCodeSource code;
    auto fridge = typed(kFridge);
    fridge.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    auto debugOnly = typed(kDebugOnly);
    debugOnly.fields[ts2::objd::field::kInteractionTableId] = 0x81;
    auto hidden = typed(kHidden);
    hidden.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    hidden.fields[8] = 1;  // field 8 above 0: never advertises
    code.addObjectType(kObjectGroup, fridge);
    code.addObjectType(kObjectGroup, debugOnly);
    code.addObjectType(kObjectGroup, hidden);

    ts2::ttab::InteractionTable table;
    table.interactions.resize(3);
    for (auto& line : table.interactions) {
        line.autonomy = 50;
        line.motives.assign(2, std::vector<ts2::ttab::MotiveEffect>(16));
    }
    table.interactions[0].motives[0][7] = {0, 20, 0};    // adults: hunger
    table.interactions[2].motives[0][7] = {-5, 0, 3};    // a negative advertisement counts too
    table.interactions[2].motives[1][15] = {0, 0, 4};    // a type alone doesn't count for humans
    table.interactions[1].motives[0][11] = {10, 10, 0};  // motive 11 is never advertised
    code.addInteractionTable(kObjectGroup, 0x80, table);
    auto debugTable = table;
    for (auto& line : debugTable.interactions) {
        line.flags = 0x80;
    }
    code.addInteractionTable(kObjectGroup, 0x81, debugTable);

    ts2::sim::World world;
    const auto& f = world.create(kObjectGroup, fridge);
    world.create(kObjectGroup, debugOnly);
    world.create(kObjectGroup, hidden);
    const auto ads = ts2::sim::Advertisers::build(world, code);
    const auto& hunger = ads.advertising(0, 7);
    CHECK(hunger.size() == 1 && hunger[0].object == f.id);
    CHECK(hunger.size() == 1 && hunger[0].lines == std::vector<std::uint16_t>({0, 2}));
    CHECK(ads.advertising(1, 15).empty());
    CHECK(ads.advertising(0, 11).empty());
    CHECK(ads.counts(0)[7] == 1 && ads.counts(1)[7] == 0);

    // The three lowest motives with advertisers, lowest first. Ties go to the lower motive.
    std::array<float, ts2::sim::kMotiveCount> motives{};
    motives.fill(50);
    motives[7] = -40;
    motives[3] = -90;  // Mood is never chosen
    motives[8] = motives[9] = -10;
    motives[15] = 0;
    std::array<std::size_t, ts2::sim::kMotiveCount> counts{};
    counts.fill(1);
    CHECK(ts2::sim::worstMotives(motives, true, counts, 0) == ((1 << 7) | (1 << 8) | (1 << 9)));
    CHECK(ts2::sim::worstMotives(motives, true, counts, 1 << 8) == ((1 << 7) | (1 << 9) | (1 << 15)));
    counts[7] = 0;
    CHECK(ts2::sim::worstMotives(motives, true, counts, 0) == ((1 << 8) | (1 << 9) | (1 << 15)));
}

// Notify the Stack Object out of Idle zeroes the waiting frame's param 0: a Sleep counted there ends,
// one counted in another param goes on.
void notifyOutOfIdleEndsASleep() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({sleepFor(0, T)}, 2));
    code.add(kObjectGroup, 0x1001, bhav({sleepFor(1, T)}, 2));
    code.add(kObjectGroup, 0x1002, bhav({primitiveCall(0x0031, T, E)}));
    ts2::sim::World world;
    auto& sleeper = world.create(kObjectGroup, typed(kFridgeGuid));
    auto& other = world.create(kObjectGroup, typed(kFridgeGuid));
    auto& notifier = world.create(kObjectGroup, typed(kFridgeGuid));
    Vm vm(code, {}, &world);
    const std::int16_t args[] = {50, 50};
    CHECK(vm.run(sleeper, 0x1000, args).outcome == Outcome::Sleeping);
    CHECK(vm.run(other, 0x1001, args).outcome == Outcome::Sleeping);
    notifier.thread.stackObjectId = sleeper.id;
    CHECK(vm.run(notifier, 0x1002).outcome == Outcome::True);
    CHECK(sleeper.thread.sleepTicks == 0 && sleeper.thread.frames.back().params[0] == 0);
    notifier.thread.stackObjectId = other.id;
    CHECK(vm.run(notifier, 0x1002).outcome == Outcome::True);
    CHECK(other.thread.sleepTicks == 0 && other.thread.frames.back().params[0] == 0);
}

void interactionRunsObjectCodeInTheSimsThread() {
    MemoryCodeSource code;
    code.addConstants(kObjectGroup, 0x1002, {4});
    code.add(kObjectGroup, 0x1001, bhav({
        expr(owner::kStackObjectAttribute, 0, op::kSubtract, owner::kConstant, (0x02 << 7) | 0, 1, E),
        expr(owner::kMyPersonData, 0x0A, op::kAdd, owner::kLiteral, 1, T, E),
    }));
    code.add(kObjectGroup, 0x1000, bhav({call(0x1001, T, E)}));

    ts2::sim::World world;
    auto& sim = world.create(kSimGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& fridge = world.create(kObjectGroup, typed(kFridgeGuid));
    fridge.attributes[0] = 20;
    sim.thread.stackObjectId = fridge.id;

    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True);
    CHECK(fridge.attributes[0] == 16);
    CHECK(sim.personData[0x0A] == 1);
    CHECK(fridge.thread.frames.empty());
}

void genericCallsShowMoneyAndNewBodies() {
    MemoryCodeSource code;
    std::uint16_t tree = 0x1000;
    for (const std::uint8_t call : std::array<std::uint8_t, 3>{0x1C, 0x48, 0x2A}) {
        Instruction in = primitiveCall(0x0001, T, F);
        in.operands[0] = call;
        code.add(kObjectGroup, tree++, bhav({in}));
    }
    ts2::sim::World world;
    auto& till = world.create(kObjectGroup, typed(0x0BADF00D));
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    const auto run = [&](std::uint16_t which, std::int16_t t0, std::int16_t t1, std::int16_t t2) {
        till.thread = {};
        till.thread.stackObjectId = sim.id;
        till.thread.temps[0] = t0;
        till.thread.temps[1] = t1;
        till.thread.temps[2] = t2;
        return vm.run(till, kObjectGroup, which).outcome;
    };
    CHECK(run(0x1000, 25, sim.id, 0) == Outcome::True && run(0x1000, 25, sim.id, -4) == Outcome::True);
    CHECK(run(0x1000, 25, 99, 1) == Outcome::True && run(0x1001, -2, -500, till.id) == Outcome::True);
    const auto shown = world.takeMoneyShown();
    CHECK(shown.size() == 3 && shown[0].amount == 25 && shown[1].amount == -100 && shown[2].amount == -20500);
    CHECK(shown[0].object == sim.id && shown[2].object == till.id && world.takeMoneyShown().empty());
    CHECK(run(0x1002, 0, 0, 0) == Outcome::True && world.takeNewBodies() == std::set<std::int16_t>{sim.id});
    sim.thread.stackObjectId = till.id;
    CHECK(vm.run(sim, kObjectGroup, 0x1002).outcome == Outcome::Error);
}

void presentationOnlyGenericCallsContinue() {
    MemoryCodeSource code;
    Instruction centerView = primitiveCall(0x0001, 1, F);
    centerView.operands[0] = 0x01;
    Instruction preloadClothing = primitiveCall(0x0001, T, F);
    preloadClothing.operands[0] = 0x1E;
    code.add(kObjectGroup, 0x1000, bhav({centerView, preloadClothing}));
    ThreadState t;
    CHECK(runPrivate(code, t, 0x1000).outcome == Outcome::True);
}

void genericCallHidesTheInterface() {
    MemoryCodeSource code;
    Instruction hide = primitiveCall(0x0001, T, F);
    hide.operands[0] = 0x2C;
    code.add(kObjectGroup, 0x1000, bhav({hide}));
    ts2::sim::World world;
    auto& object = world.create(kObjectGroup, typed(0x0BADF00D));
    Vm vm(code, {}, &world);
    for (const bool hidden : {true, false}) {
        object.thread.temps[0] = hidden ? 1 : 0;
        CHECK(vm.run(object, kObjectGroup, 0x1000).outcome == Outcome::True && world.interfaceHidden() == hidden);
    }
}

void otherGenericCallsReportTheirId() {
    MemoryCodeSource code;
    Instruction unimplemented = primitiveCall(0x0001, T, F);
    unimplemented.operands[0] = 0x0C;
    code.add(kObjectGroup, 0x1000, bhav({unimplemented}));
    ThreadState t;
    const RunResult r = runPrivate(code, t, 0x1000);
    CHECK(r.outcome == Outcome::Unsupported);
    CHECK(r.detail == "0x0C");

    // A number the game doesn't have is its own error.
    for (const int call : {0x07, 0x10, 0x55, 0xFF}) {
        Instruction invalid = primitiveCall(0x0001, T, F);
        invalid.operands[0] = static_cast<std::uint8_t>(call);
        code.add(kObjectGroup, 0x1001, bhav({invalid}));
        ThreadState u;
        const RunResult error = runPrivate(code, u, 0x1001);
        CHECK(error.outcome == Outcome::Error && error.reason == "invalid global sim call");
    }
}

Behavior named(const char* name, std::vector<Instruction> code, std::uint8_t args = 0,
               std::uint8_t locals = 0) {
    Behavior b = bhav(std::move(code), args, locals);
    b.name = name;
    return b;
}

Instruction runTreeByName(std::uint8_t nameIndex, std::uint8_t flags, std::uint8_t how,
                          std::uint16_t t, std::uint16_t f) {
    Instruction in = primitiveCall(0x001C, t, f);
    in.operands[2] = flags;
    in.operands[4] = static_cast<std::uint8_t>(nameIndex + 1);
    in.operands[5] = how;
    return in;
}

struct NamedTreeSetup {
    MemoryCodeSource code;
    ts2::sim::World world;
    ts2::sim::SimObject* sim;
    ts2::sim::SimObject* fridge;
    NamedTreeSetup() {
        code.addStrings(kSimGroup, 0x12F, {"Restock", "Missing Tree"});
        code.addConstants(kObjectGroup, 0x1002, {10});
        code.addConstants(kSimGroup, 0x1002, {1000});
        code.add(kObjectGroup, 0x1005, named("Restock", {
            expr(owner::kStackObjectAttribute, 0, op::kAdd, owner::kParam, 0, 1, E),
            expr(owner::kStackObjectAttribute, 0, op::kAdd, owner::kConstant, (0x02 << 7) | 0, T, E),
        }, 1));
        sim = &world.create(kSimGroup, typed(0x51515151, ts2::sim::kPersonType));
        fridge = &world.create(kObjectGroup, typed(kFridgeGuid));
        sim->thread.stackObjectId = fridge->id;
    }
};

void runTreeByNameRunsTheStackObjectsTree() {
    NamedTreeSetup s;
    Instruction call = runTreeByName(0, 0x10, 0x00, 1, F);
    call.operands[6] = owner::kLiteral;
    call.operands[7] = 3;
    s.code.add(kSimGroup, 0x1000, named("Caller", {
        call,
        expr(owner::kTemp, 0, op::kAssign, owner::kConstant, (0x02 << 7) | 0, T, E),
    }));
    Vm vm(s.code, {}, &s.world);
    CHECK(vm.run(*s.sim, 0x1000).outcome == Outcome::True);
    CHECK(s.fridge->attributes[0] == 13);
    CHECK(s.sim->thread.temps[0] == 1000);
}

// Run on the stack object (mode 1), a tree still runs on an object removed this tick, as a Sim's
// cleanup boosts its mood from an object in its slot it has just removed.
void runTreeByNameRunsOnAStackObjectRemovedThisTick() {
    NamedTreeSetup s;
    Instruction call = runTreeByName(0, 0x10, 0x01, T, F);
    call.operands[6] = owner::kLiteral;
    call.operands[7] = 3;
    s.code.add(kSimGroup, 0x1000, named("Caller", {call}));
    s.world.remove(*s.fridge);
    Vm vm(s.code, {}, &s.world);
    CHECK(vm.run(*s.sim, 0x1000).outcome == Outcome::True);
    CHECK(s.fridge->attributes[0] == 13);
}

// A tree a Sim pushes by name (modes 2 and 3) runs on its stack object and puts that object in the
// Sim's use list: its use count (object data 0x3E) is one more while the tree runs.
void runTreeByNamePushPutsTheObjectInUse() {
    for (const std::uint8_t mode : {std::uint8_t{0x02}, std::uint8_t{0x03}}) {
        NamedTreeSetup s;
        s.code.addStrings(kSimGroup, 0x12F, {"Restock", "Missing Tree", "Count"});
        s.code.add(kObjectGroup, 0x1006, named("Count", {
            expr(owner::kStackObjectAttribute, 0, op::kAssign, owner::kStackObjectData, 0x3E, T, E),
        }));
        s.code.addObjectType(kObjectGroup, typed(kFridgeGuid));
        s.code.add(kSimGroup, 0x1000, named("Caller", {runTreeByName(2, 0x00, mode, T, F)}));
        s.sim->thread.temps[0] = static_cast<std::int16_t>(kFridgeGuid & 0xFFFF);
        s.sim->thread.temps[1] = static_cast<std::int16_t>(kFridgeGuid >> 16);
        s.fridge->data[0x3E] = 0;
        Vm vm(s.code, {}, &s.world);
        CHECK(vm.run(*s.sim, 0x1000).outcome == Outcome::True);
        CHECK(s.fridge->attributes[0] == 1 && s.fridge->data[0x3E] == 0);
    }
}

void runTreeByNameTakesFalseWhenTheTreeIsMissing() {
    NamedTreeSetup s;
    s.code.add(kSimGroup, 0x1000, named("Caller", {runTreeByName(1, 0x00, 0x00, T, F)}));
    Vm vm(s.code, {}, &s.world);
    CHECK(vm.run(*s.sim, 0x1000).outcome == Outcome::False);
}

void runTreeByNameCanPassTheCallersParams() {
    NamedTreeSetup s;
    s.code.add(kSimGroup, 0x1000, named("Caller", {runTreeByName(0, 0x20, 0x00, T, F)}, 1));
    Vm vm(s.code, {}, &s.world);
    const std::int16_t args[] = {5};
    CHECK(vm.run(*s.sim, 0x1000, args).outcome == Outcome::True);
    CHECK(s.fridge->attributes[0] == 15);
}

void apartmentResidentsSleepByTheirOwnJobLevel() {
    constexpr std::uint32_t kApartmentResidents = 0x7F5B142F;
    NamedTreeSetup s;
    s.code.addStrings(kApartmentResidents, 0x12F, {"Restock"});
    s.code.addStrings(kSimGroup, 0x12F, {"Restock"});
    Instruction call = runTreeByName(0, 0x10, 0x02, T, F);
    call.operands[6] = owner::kStackObjectPersonData;
    call.operands[7] = 0x39;
    s.code.add(kApartmentResidents, 0x1017, named("Asleep", {call}, 1));
    s.code.add(kSimGroup, 0x1017, named("Asleep", {call}, 1));
    auto& residents = s.world.create(kApartmentResidents, typed(kChairGuid));
    residents.thread.stackObjectId = s.fridge->id;
    s.sim->personData[0x39] = 6;
    Vm vm(s.code, {}, &s.world);
    const std::int16_t args[] = {s.sim->id};
    CHECK(vm.run(residents, 0x1017, args).outcome == Outcome::True && s.fridge->attributes[0] == 16);
    CHECK(vm.run(*s.sim, 0x1017, args).outcome == Outcome::Error);
}

// Without either argument flag the called tree gets my temps as its params.
void runTreeByNamePassesTheTempsWithoutFlags() {
    NamedTreeSetup s;
    s.code.add(kSimGroup, 0x1000, named("Caller", {
        expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 7, 1, E),
        runTreeByName(0, 0x00, 0x02, T, F),
    }));
    Vm vm(s.code, {}, &s.world);
    CHECK(vm.run(*s.sim, 0x1000).outcome == Outcome::True);
    CHECK(s.fridge->attributes[0] == 17);
}

// An object run at once that runs a tree on itself passes its running temps, as a baby put on the
// floor turns an eighth at a time ("Snap - Left" sets temp 0 for "CT - Snap Me").
void runTreeByNameOnMyselfPassesMyRunningTemps() {
    NamedTreeSetup s;
    const std::vector<std::string> names{"Restock", "Missing Tree", "Turn", "Set"};
    s.code.addStrings(kSimGroup, 0x12F, names);
    s.code.addStrings(kObjectGroup, 0x12F, names);
    s.code.add(kObjectGroup, 0x1006, named("Turn", {
        expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 4, 1, E),
        runTreeByName(3, 0x00, 0x01, T, F),
    }));
    s.code.add(kObjectGroup, 0x1007, named("Set", {
        expr(owner::kStackObjectAttribute, 0, op::kAssign, owner::kParam, 0, T, E),
    }, 1));
    s.code.add(kSimGroup, 0x1000, named("Caller", {runTreeByName(2, 0x00, 0x01, T, F)}));
    s.fridge->thread.temps[0] = 9;
    Vm vm(s.code, {}, &s.world);
    CHECK(vm.run(*s.sim, 0x1000).outcome == Outcome::True);
    CHECK(s.fridge->attributes[0] == 4);
}

// A tree with more than four params gets as many temps as it takes (a jealousy trigger's setup
// reads its second Sim from param 5).
void runTreeByNamePassesEveryTempTheTreeTakes() {
    NamedTreeSetup s;
    s.code.addStrings(kSimGroup, 0x12F, {"Restock", "Missing Tree", "Setup"});
    s.code.add(kObjectGroup, 0x1007, named("Setup", {
        expr(owner::kStackObjectAttribute, 1, op::kAssign, owner::kParam, 5, 1, E),
        expr(owner::kStackObjectAttribute, 2, op::kAssign, owner::kParam, 6, T, E),
    }, 7));
    s.code.add(kSimGroup, 0x1000, named("Caller", {
        expr(owner::kTemp, 5, op::kAssign, owner::kLiteral, 386, 1, E),
        expr(owner::kTemp, 6, op::kAssign, owner::kLiteral, 9, 2, E),
        runTreeByName(2, 0x00, 0x00, T, F),
    }));
    Vm vm(s.code, {}, &s.world);
    CHECK(vm.run(*s.sim, 0x1000).outcome == Outcome::True);
    CHECK(s.fridge->attributes[1] == 386 && s.fridge->attributes[2] == 9);
}

// Flag 0x02 reads the name from the code owner's semi-global table, not its own.
void runTreeByNameReadsTheSemiGlobalNames() {
    NamedTreeSetup s;
    s.code.addStrings(kObjectGroup, 0x12F, {"Missing Tree"});
    s.code.addStrings(kSemiGroup, 0x12F, {"Missing Tree", "Restock"});
    Instruction call = runTreeByName(1, 0x12, 0x00, T, F);
    call.operands[6] = owner::kLiteral;
    call.operands[7] = 2;
    s.code.add(kObjectGroup, 0x1000, named("Caller", {call}));
    s.fridge->thread.stackObjectId = s.fridge->id;
    Vm vm(s.code, {}, &s.world);
    CHECK(vm.run(*s.fridge, 0x1000).outcome == Outcome::True);
    CHECK(s.fridge->attributes[0] == 12);
}

// The tree is looked up in the stack object's own, semi-global and global trees, in that order.
// Flag 0x08 leaves out the semi-global trees and flag 0x04 the global ones.
void runTreeByNameSkipsTheGroupsItsFlagsName() {
    NamedTreeSetup s;
    s.code.addStrings(kSimGroup, 0x12F, {"Restock", "Missing Tree", "Shared", "Global Only"});
    s.code.add(kSemiGroup, 0x2001, named("Shared", {
        expr(owner::kStackObjectAttribute, 0, op::kAssign, owner::kLiteral, 1, T, E)}));
    s.code.add(ts2::sim::kGlobalGroup, 0x0101, named("Shared", {
        expr(owner::kStackObjectAttribute, 0, op::kAssign, owner::kLiteral, 2, T, E)}));
    s.code.add(ts2::sim::kGlobalGroup, 0x0102, named("Global Only", {
        expr(owner::kStackObjectAttribute, 0, op::kAssign, owner::kLiteral, 3, T, E)}));
    s.code.add(kSimGroup, 0x1000, named("Both", {runTreeByName(2, 0x00, 0x00, T, F)}));
    s.code.add(kSimGroup, 0x1001, named("No Semi-Global", {runTreeByName(2, 0x08, 0x00, T, F)}));
    s.code.add(kSimGroup, 0x1002, named("Neither", {runTreeByName(2, 0x0C, 0x00, T, F)}));
    s.code.add(kSimGroup, 0x1003, named("No Global", {runTreeByName(3, 0x04, 0x00, T, F)}));
    Vm vm(s.code, {}, &s.world);
    CHECK(vm.run(*s.sim, 0x1000).outcome == Outcome::True && s.fridge->attributes[0] == 1);
    CHECK(vm.run(*s.sim, 0x1001).outcome == Outcome::True && s.fridge->attributes[0] == 2);
    s.fridge->attributes[0] = 0;
    CHECK(vm.run(*s.sim, 0x1002).outcome == Outcome::False && s.fridge->attributes[0] == 0);
    CHECK(vm.run(*s.sim, 0x1003).outcome == Outcome::False && s.fridge->attributes[0] == 0);
}

void viewedArtWithoutAHobbyCountsAsArts() {
    constexpr std::uint32_t kArtTrees = 0x7F18E0F0;
    NamedTreeSetup s;
    s.code.addStrings(kArtTrees, 0x12F, {"CT - View - Enthusiasm in T0"});
    s.code.add(kArtTrees, 0x201E, named("CT - View - Enthusiasm in T0", {
        expr(owner::kStackObjectAttribute, 0, op::kAssign, owner::kLiteral, 205, T, E)}));
    s.code.add(kArtTrees, 0x2001, named("Interaction - View", {runTreeByName(0, 0x04, 0x00, T, F)}));
    s.code.add(kArtTrees, 0x2002, named("Another line", {runTreeByName(0, 0x04, 0x00, T, F)}));
    Vm vm(s.code, {}, &s.world);
    CHECK(vm.run(*s.sim, kArtTrees, 0x2002).outcome == Outcome::False && s.fridge->attributes[0] != 205);
    CHECK(vm.run(*s.sim, kArtTrees, 0x2001).outcome == Outcome::True && s.fridge->attributes[0] == 205);
}

// Mode 1 runs the stack object's tree at once as the stack object, its params from the stack object's
// temps. A tree that waits leaves the stack object to be reset and is false.
void runTreeByNameRunsOnTheStackObjectsStack() {
    NamedTreeSetup s;
    s.code.addStrings(kSimGroup, 0x12F, {"Restock", "Nap"});
    s.code.add(kObjectGroup, 0x1006, named("Nap", {sleepFor(0, T)}, 1));
    s.code.add(kSimGroup, 0x1000, named("Caller", {
        runTreeByName(0, 0x00, 0x01, 1, F),
        expr(owner::kTemp, 1, op::kAssign, owner::kLiteral, 5, T, E),
    }));
    s.code.add(kSimGroup, 0x1001, named("Napper", {runTreeByName(1, 0x00, 0x01, T, F)}));
    s.sim->thread.temps[0] = 100;
    s.fridge->thread.temps[0] = 4;
    Vm vm(s.code, {}, &s.world);
    CHECK(vm.run(*s.sim, 0x1000).outcome == Outcome::True);
    CHECK(s.fridge->attributes[0] == 14 && s.sim->thread.temps[1] == 5);
    CHECK(vm.run(*s.sim, 0x1001).outcome == Outcome::False);
    CHECK(s.fridge->failedRun.has_value());
}

// Run Tree by Name modes 0 and 1 count their steps from 0, and the caller's count goes on from
// where it was: two runs of about 500 steps each fit under a limit of 1,000.
void runTreeByNameAtOnceCountsItsOwnSteps() {
    for (const std::uint8_t mode : {std::uint8_t{0x00}, std::uint8_t{0x01}}) {
        NamedTreeSetup s;
        s.code.addStrings(kSimGroup, 0x12F, {"Spend"});
        s.code.addStrings(kObjectGroup, 0x12F, {"Spend"});
        s.code.add(kObjectGroup, 0x1007, named("Spend", {
            expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 0, 1, E),
            expr(owner::kTemp, 0, op::kIncrementAndLess, owner::kLiteral, 500, 1, T),
        }));
        s.code.add(kSimGroup, 0x1000, named("Caller", {runTreeByName(0, 0x00, mode, 1, F), runTreeByName(0, 0x00, mode, T, F)}));
        Vm vm(s.code, {1000, 64}, &s.world);
        CHECK(vm.run(*s.sim, 0x1000).outcome == Outcome::True);
    }
}

// Mode 0 runs the tree at once as me, on my temps. A tree that waits leaves me to be reset and is
void runTreeByNameInMyStackRunsAtOnce() {
    NamedTreeSetup s;
    s.code.addStrings(kSimGroup, 0x12F, {"Restock", "Nap"});
    s.code.add(kObjectGroup, 0x1006, named("Nap", {sleepFor(0, T)}, 1));
    s.code.add(kSimGroup, 0x1000, named("Napper", {
        runTreeByName(1, 0x00, 0x00, T, 1),
        expr(owner::kTemp, 1, op::kAssign, owner::kLiteral, 5, F, E),
    }));
    s.sim->thread.temps[0] = 4;
    Vm vm(s.code, {}, &s.world);
    CHECK(vm.run(*s.sim, 0x1000).outcome == Outcome::Sleeping);
    CHECK(s.sim->thread.temps[1] == 0 && s.sim->failedRun.has_value());
    CHECK(s.sim->failedRun && s.sim->failedRun->instance == 0x1006 && s.sim->failedRun->line == 0);
    CHECK(!s.fridge->failedRun.has_value());
    s.code.add(kSimGroup, 0x1002, named("Stopper", {runTreeByName(1, 0x00, 0x00, T, E)}));
    s.sim->failedRun.reset();
    s.sim->thread = {};
    s.sim->thread.stackObjectId = s.fridge->id;
    s.sim->thread.temps[0] = 4;
    CHECK(vm.run(*s.sim, 0x1002).outcome == Outcome::Sleeping);
    CHECK(s.sim->failedRun.has_value() && s.sim->thread.frames.size() == 1);
    s.sim->failedRun.reset();
    s.sim->thread = {};
    s.sim->thread.stackObjectId = s.fridge->id;
    s.sim->thread.temps[0] = 4;
    CHECK(vm.runOnObjectNow(*s.sim, kSimGroup, 0x1000, s.fridge->id, {}).outcome == Outcome::False);
    CHECK(s.sim->thread.temps[1] == 0 && s.sim->failedRun.has_value());
    // Until I am reset, another run at once as me runs nothing and is false.
    s.code.add(kSimGroup, 0x1001, named("Restocker", {runTreeByName(0, 0x00, 0x00, T, F)}));
    s.sim->thread = {};
    s.sim->thread.stackObjectId = s.fridge->id;
    CHECK(vm.run(*s.sim, 0x1001).outcome == Outcome::False && s.fridge->attributes[0] == 0);
}

void runTreeByNameOnTheStackObjectRunsTheTreeItFound() {
    NamedTreeSetup s;
    s.code.addStrings(kSimGroup, 0x12F, {"Odd"});
    s.code.add(kObjectGroup, 0x0800, named("Odd", {expr(owner::kStackObjectAttribute, 0, op::kAssign, owner::kLiteral, 7, T, E)}));
    s.code.add(kSimGroup, 0x1000, named("Caller", {runTreeByName(0, 0x00, 0x01, T, F)}));
    Vm vm(s.code, {}, &s.world);
    CHECK(vm.run(*s.sim, 0x1000).outcome == Outcome::True);
    CHECK(s.fridge->attributes[0] == 7);
}

void runTreeByNameOtherModesReportThemselves() {
    NamedTreeSetup s;
    s.code.add(kSimGroup, 0x1000, named("Caller", {runTreeByName(0, 0x00, 0x04, T, F)}));
    Vm vm(s.code, {}, &s.world);
    const RunResult r = vm.run(*s.sim, 0x1000);
    CHECK(r.outcome == Outcome::Error);
    CHECK(r.reason == "bad parameter to call named tree");
}

// Mode 2 pushes the stack object's tree onto my stack. Mode 3 runs a tree of the
// object type whose GUID is in temps 0 and 1, with the stack object as its stack object.
void runTreeByNamePushesOntoMyStack() {
    NamedTreeSetup s;
    s.code.addObjectType(kObjectGroup, typed(kFridgeGuid));
    Instruction push = runTreeByName(0, 0x10, 0x02, 1, F);
    push.operands[6] = owner::kLiteral;
    push.operands[7] = 4;
    s.code.add(kSimGroup, 0x1000, named("Caller", {push, expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 1, T, E)}));
    s.code.add(kSimGroup, 0x1001, named("Typed caller", {
        expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, static_cast<std::uint16_t>(kFridgeGuid & 0xFFFF), 1, E),
        expr(owner::kTemp, 1, op::kAssign, owner::kLiteral, static_cast<std::uint16_t>(kFridgeGuid >> 16), 2, E),
        [] {
            Instruction in = runTreeByName(0, 0x10, 0x03, T, F);
            in.operands[6] = owner::kLiteral;
            in.operands[7] = 2;
            return in;
        }(),
    }));
    s.code.add(kSimGroup, 0x1002, named("Bad GUID", {
        expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 0x1234, 1, E),
        runTreeByName(0, 0x10, 0x03, T, F),
    }));
    Vm vm(s.code, {}, &s.world);
    CHECK(vm.run(*s.sim, 0x1000).outcome == Outcome::True);
    CHECK(s.fridge->attributes[0] == 14 && s.sim->thread.temps[0] == 1);
    CHECK(vm.run(*s.sim, 0x1001).outcome == Outcome::True);
    CHECK(s.fridge->attributes[0] == 26);
    const RunResult bad = vm.run(*s.sim, 0x1002);
    CHECK(bad.outcome == Outcome::Error && bad.reason == "you sent me a crappy GUID, please fix it");
}

Instruction pushInteraction(std::uint8_t index, std::uint8_t objectParam, std::uint8_t priority,
                            std::uint16_t t, std::uint16_t f) {
    Instruction in;
    in.opcode = 0x000D;
    in.trueTarget = t;
    in.falseTarget = f;
    in.operands[0] = index;
    in.operands[1] = objectParam;
    in.operands[2] = priority;
    return in;
}

// Push Interaction queues interaction N of the object in a param onto the stack object (a Sim),
// after its test tree agrees (on a copy of its line, whose advertisements it may read). Failures
// leave a reason in my object data 0x34.
void pushInteractionQueuesForTheSim() {
    MemoryCodeSource code;
    auto fridgeType = typed(kFridgeGuid);
    fridgeType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    ts2::ttab::InteractionTable table;
    table.interactions.resize(4);
    table.interactions[0].action = 0x1000;
    table.interactions[3].action = 0x1000;
    table.interactions[3].test = 0x1006;
    table.interactions[3].stringIndex = 3;
    table.interactions[1].action = 0x1001;
    table.interactions[1].test = 0x1002;
    table.interactions[1].stringIndex = 1;
    table.interactions[2].action = 0x1000;
    table.interactions[2].test = 0x1003;
    table.interactions[2].stringIndex = 2;
    for (auto& line : table.interactions) {
        line.flags = 0x40;
    }
    code.addInteractionTable(kObjectGroup, 0x80, table);
    code.add(kObjectGroup, 0x1002, bhav({expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 0, F, F)}));
    code.add(kObjectGroup, 0x1003, bhav({expr(owner::kTemp, 0, op::kAssign, ts2::sim::owner::kCheckTreeAdRange, 9, T, E)}));
    code.add(kObjectGroup, 0x1104, bhav({pushInteraction(2, 0, 1, T, F)}, 1));
    code.add(kObjectGroup, 0x1100, bhav({pushInteraction(0, 0, 1, T, F)}, 1));
    code.add(kObjectGroup, 0x1107, bhav({pushInteraction(1, 0, 3, T, F)}, 1));
    Instruction asksFirst = pushInteraction(1, 0, 3, T, F);
    asksFirst.operands[3] = 0x20;
    code.add(kObjectGroup, 0x1101, bhav({asksFirst}, 1));
    code.add(kObjectGroup, 0x1102, bhav({pushInteraction(0, 0, 0, T, F)}, 1));
    code.add(kObjectGroup, 0x1103, bhav({pushInteraction(5, 0, 1, T, F)}, 1));
    code.add(kObjectGroup, 0x1105, bhav({pushInteraction(0, 4, 1, T, F)}, 1));
    code.add(kObjectGroup, 0x1006, bhav({expr(owner::kMyData, 0x32, op::kAssign, owner::kLiteral, 1, T, E)}));
    asksFirst = pushInteraction(3, 0, 1, T, F);
    asksFirst.operands[3] = 0x20;
    code.add(kObjectGroup, 0x1106, bhav({asksFirst}, 1));

    ts2::sim::World world;
    auto& controller = world.create(kObjectGroup, typed(0x0BADF00D));
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& fridge = world.create(kObjectGroup, fridgeType);
    controller.thread.stackObjectId = sim.id;
    controller.thread.temps[1] = fridge.id;  // not where the object is taken from
    sim.personData[0x3A] = 30;
    const std::array<std::int16_t, 1> onFridge{fridge.id};
    Vm vm(code, {}, &world);
    CHECK(vm.run(controller, kObjectGroup, 0x1100, onFridge).outcome == Outcome::True);
    CHECK(sim.queue.size() == 1 && sim.queue[0].object == fridge.id && sim.queue[0].action == 0x1000 &&
          sim.queue[0].priority == 100);
    CHECK(sim.personData[0x4F] == fridge.id && sim.personData[0x2D] == 0);  // the next queued interaction
    // The test starts the Sim's object data 0x32 at 0 and gives flags 0x0C, tested and passed, with
    // 0x10 when the check tree sets it.
    sim.data[0x32] = 3;
    const RunResult tested = vm.run(controller, kObjectGroup, 0x1106, onFridge);
    CHECK(tested.outcome == Outcome::True && sim.queue.size() == 2 && sim.queue.back().testFlags == 0x1C);
    if (sim.queue.size() == 2) {
        sim.queue.pop_back();
    }
    CHECK(sim.queue[0].testFlags == 0x0C);
    CHECK(vm.run(controller, kObjectGroup, 0x1101, onFridge).outcome == Outcome::False && controller.data[0x34] == 2);
    CHECK(vm.run(controller, kObjectGroup, 0x1107, onFridge).outcome == Outcome::True && sim.queue.size() == 2);
    sim.queue.pop_back();
    CHECK(vm.run(controller, kObjectGroup, 0x1104, onFridge).outcome == Outcome::True && sim.queue.size() == 2);
    sim.queue.pop_back();
    const RunResult missing = vm.run(controller, kObjectGroup, 0x1103, onFridge);
    CHECK(missing.outcome == Outcome::Error && missing.reason == "reference to tree table entry that does not exist");
    constexpr std::uint32_t kArtTrees = 0x7F18E0F0;
    code.add(kArtTrees, 0x201D, bhav({pushInteraction(5, 0, 1, T, F)}, 1));
    CHECK(vm.run(controller, kArtTrees, 0x201D, onFridge).outcome == Outcome::False);
    const std::array<std::int16_t, 1> onController{controller.id};
    CHECK(vm.run(controller, kArtTrees, 0x201D, onController).outcome == Outcome::False);
    CHECK(vm.run(controller, kObjectGroup, 0x1100, onController).outcome == Outcome::Error);
    // Byte 1 names a param: one the tree doesn't have is an error.
    const RunResult noParam = vm.run(controller, kObjectGroup, 0x1105, onFridge);
    CHECK(noParam.outcome == Outcome::Error && noParam.reason == "param index out of range");

    // A Sim pushing with its own priority needs one.
    sim.thread.stackObjectId = sim.id;
    CHECK(vm.run(sim, kObjectGroup, 0x1102, onFridge).outcome == Outcome::False && sim.data[0x34] == 1);
    sim.personData[0x21] = 40;
    CHECK(vm.run(sim, kObjectGroup, 0x1102, onFridge).outcome == Outcome::True && sim.queue.back().priority == 40);
    // A Sim's push takes the saved autonomous mark (flag 0x400) of the interaction it runs, and an
    // object's push has none.
    CHECK(!sim.queue.back().markedAutonomous && !sim.queue.front().markedAutonomous);
    sim.queue.pop_back();
    ts2::sim::QueuedInteraction running;
    running.markedAutonomous = true;
    sim.running = ts2::sim::Boxed<ts2::sim::QueuedInteraction>(running);
    CHECK(vm.run(sim, kObjectGroup, 0x1102, onFridge).outcome == Outcome::True && sim.queue.back().markedAutonomous);
    sim.running.reset();
    sim.queue.front().index = 1;
    // The priority 100 push drops the waiting priority 40 one.
    CHECK(vm.run(controller, kObjectGroup, 0x1100, onFridge).outcome == Outcome::True && sim.personData[0x2D] == 1);
    CHECK(sim.queue.size() == 2 && sim.queue.back().priority == 100);

    for (int i = 0; i < 5; ++i) {
        CHECK(vm.run(controller, kObjectGroup, 0x1100, onFridge).outcome == Outcome::True);
    }
    CHECK(sim.queue.size() == 7);
    CHECK(vm.run(controller, kObjectGroup, 0x1100, onFridge).outcome == Outcome::False && controller.data[0x34] == 3);
}

// Push Interaction byte 3 bit 0 takes the Sim it is with, its queue icon, from local [byte 4]. When
// no object has that id it has no icon and the queue leaves it out, as with the pregnancy
// controller's "*Stop Morning Sickness".
void pushWithNoSuchPartnerHasNoIcon() {
    MemoryCodeSource code;
    auto fridgeType = typed(kFridgeGuid);
    fridgeType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    ts2::ttab::InteractionTable table;
    table.interactions.resize(1);
    table.interactions[0].action = 0x1000;
    table.interactions[0].flags = 0x40;
    code.addInteractionTable(kObjectGroup, 0x80, table);
    Instruction push = pushInteraction(0, 0, 3, T, F);
    push.operands[3] = 0x01;
    push.operands[4] = 1;
    code.add(kObjectGroup, 0x1100, bhav({push}, 1, 2));
    code.add(kObjectGroup, 0x1101, bhav({expr(owner::kLocal, 1, op::kAssign, owner::kParam, 0, 1, E), push}, 1, 2));

    ts2::sim::World world;
    auto& controller = world.create(kObjectGroup, typed(0x0BADF00D));
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& fridge = world.create(kObjectGroup, fridgeType);
    controller.thread.stackObjectId = sim.id;
    sim.personData[0x3A] = 30;
    const std::array<std::int16_t, 1> onFridge{fridge.id};
    Vm vm(code, {}, &world);
    CHECK(vm.run(controller, kObjectGroup, 0x1100, onFridge).outcome == Outcome::True);
    CHECK(sim.queue.size() == 1 && sim.queue[0].object == fridge.id && sim.queue[0].icon() == 0);
    CHECK(vm.run(controller, kObjectGroup, 0x1101, onFridge).outcome == Outcome::True);
    CHECK(sim.queue.size() == 2 && sim.queue[1].icon() == fridge.id);
}

// A pushed line with flag 0x4 isn't queued: it runs to its end in the push, as the Sim, with the
// push's priority in the Sim's Priority person data. Then that and the Sim's temps are put back.
// Another such push from inside it fails with object data 0x34 = 6.
void pushRunsFlag4LinesAtOnce() {
    MemoryCodeSource code;
    auto fridgeType = typed(kFridgeGuid);
    fridgeType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    ts2::ttab::InteractionTable table;
    table.interactions.resize(1);
    table.interactions[0].action = 0x1000;
    table.interactions[0].flags = 0x444;
    code.addInteractionTable(kObjectGroup, 0x80, table);
    // The action keeps the Sim's priority in its attribute 0, sets temp 0 and pushes itself again.
    Instruction again = pushInteraction(0, 0, 1, T, T);
    again.operands[3] = 0x02;  // the object from local 0
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kStackObjectAttribute, 0, op::kAssign, owner::kMyPersonData, 0x21, 1, E),
        expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 7, 2, E),
        expr(owner::kLocal, 0, op::kAssign, owner::kStackObjectId, 0, 3, E),
        expr(owner::kStackObjectId, 0, op::kAssign, owner::kMyData, 0x0B, 4, E),  // my object id
        again,
    }, 0, 1));
    code.add(kObjectGroup, 0x1100, bhav({pushInteraction(0, 0, 3, T, F)}, 1));

    ts2::sim::World world;
    auto& controller = world.create(kObjectGroup, typed(0x0BADF00D));
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& fridge = world.create(kObjectGroup, fridgeType);
    controller.thread.stackObjectId = sim.id;
    sim.personData[0x3A] = 30;
    sim.personData[0x21] = 20;
    sim.thread.temps[0] = 3;
    const std::array<std::int16_t, 1> onFridge{fridge.id};
    Vm vm(code, {}, &world);
    const RunResult r = vm.run(controller, kObjectGroup, 0x1100, onFridge);
    CHECK(r.outcome == Outcome::True);
    CHECK(sim.queue.empty() && fridge.attributes[0] == 50);
    CHECK(sim.personData[0x21] == 20 && sim.thread.temps[0] == 3 && !world.runningAtOnce());
    CHECK(sim.data[0x34] == 6);  // the push from inside it
}

void pushedInteractionsKeepTheShownNameAndTheMark() {
    MemoryCodeSource code;
    auto fridgeType = typed(kFridgeGuid);
    fridgeType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    ts2::ttab::InteractionTable table;
    table.interactions.resize(1);
    table.interactions[0].action = 0x1000;
    table.interactions[0].flags = 0x40;
    code.addInteractionTable(kObjectGroup, 0x80, table);
    code.addInteractionStrings(kObjectGroup, 0x80, {"Turn On"});
    for (const std::uint8_t flags : {std::uint8_t{0x00}, std::uint8_t{0x08}, std::uint8_t{0x04}, std::uint8_t{0x0C}}) {
        Instruction push = pushInteraction(0, 0, 3, T, F);
        push.operands[3] = flags;
        code.add(kObjectGroup, static_cast<std::uint16_t>(0x1100 + flags), bhav({push}, 1));
    }
    ts2::sim::World world;
    auto& controller = world.create(kObjectGroup, typed(0x0BADF00D));
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& fridge = world.create(kObjectGroup, fridgeType);
    sim.personData[0x3A] = 30;
    controller.thread.stackObjectId = sim.thread.stackObjectId = sim.id;
    const std::array<std::int16_t, 1> onFridge{fridge.id};
    Vm vm(code, {}, &world);
    const auto push = [&](ts2::sim::SimObject& by, std::uint16_t tree) {
        sim.queue.clear();
        const bool pushed = vm.run(by, kObjectGroup, tree, onFridge).outcome == Outcome::True && sim.queue.size() == 1;
        return pushed ? sim.queue.front() : ts2::sim::QueuedInteraction{};
    };
    sim.actionString = "Cook";
    CHECK(push(sim, 0x110C).name == "Turn On");  // nothing runs
    ts2::sim::QueuedInteraction running;
    sim.running = ts2::sim::Boxed<ts2::sim::QueuedInteraction>(running);
    CHECK(!push(sim, 0x1108).markedAutonomous && sim.queue.front().keepsShownName && sim.queue.front().name == "Turn On");
    CHECK(push(sim, 0x1104).name == "Turn On" && !sim.running->nameShown);
    CHECK(push(sim, 0x110C).name == "Cook" && sim.running->nameShown);
    sim.running->nameShown = false;
    world.setRunningAtOnce(ts2::sim::World::RunningAtOnce{sim.id, "Dance"});
    CHECK(push(sim, 0x110C).name == "Dance" && sim.running->nameShown);
    world.setRunningAtOnce(std::nullopt);
    CHECK(!push(controller, 0x1108).markedAutonomous);
    sim.running->markedAutonomous = true;
    CHECK(push(sim, 0x1100).markedAutonomous && !sim.queue.front().keepsShownName);
    world.setRunningAtOnce(ts2::sim::World::RunningAtOnce{sim.id, "Dance"});
    CHECK(push(sim, 0x1108).name == "Dance" && push(sim, 0x1100).name == "Turn On");
    world.setRunningAtOnce(std::nullopt);
}

// A flag 0x4 line whose tree waits leaves the Sim it ran on to be reset, not the object that pushed
// it, and the pusher goes on.
void pushedLineThatWaitsLeavesTheSimToReset() {
    MemoryCodeSource code;
    auto fridgeType = typed(kFridgeGuid);
    fridgeType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    ts2::ttab::InteractionTable table;
    table.interactions.resize(1);
    table.interactions[0].action = 0x1000;
    table.interactions[0].flags = 0x444;
    code.addInteractionTable(kObjectGroup, 0x80, table);
    code.add(kObjectGroup, 0x1000, bhav({sleepFor(0, T)}, 1));
    Instruction push = pushInteraction(0, 0, 3, T, F);
    push.operands[14] = 0x01;  // my params as its args: the fridge's id, ticks to sleep
    code.add(kObjectGroup, 0x1100, bhav({push}, 1));

    ts2::sim::World world;
    auto& controller = world.create(kObjectGroup, typed(0x0BADF00D));
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& fridge = world.create(kObjectGroup, fridgeType);
    controller.thread.stackObjectId = sim.id;
    sim.personData[0x3A] = 30;
    const std::array<std::int16_t, 1> onFridge{fridge.id};
    Vm vm(code, {}, &world);
    CHECK(vm.run(controller, kObjectGroup, 0x1100, onFridge).outcome == Outcome::True);
    CHECK(sim.failedRun.has_value() && !controller.failedRun.has_value() && !world.runningAtOnce());
    // Until it is reset, a run at once on it runs nothing and is false.
    controller.thread = {};
    controller.thread.stackObjectId = sim.id;
    CHECK(vm.run(controller, kObjectGroup, 0x1100, onFridge).outcome == Outcome::True && sim.thread.frames.empty());
}

void pairedPartsHandTheirInteractionsOn() {
    constexpr std::uint32_t kEnd = 0x0A0A0A0A, kMiddle = 0x0B0B0B0B, kOther = 0x0C0C0C0C;
    MemoryCodeSource code;
    const auto part = [](std::uint32_t guid, std::uint16_t group) {
        auto type = typed(guid);
        type.fields[ts2::objd::field::kInteractionTableId] = 0x80;
        type.fields[ts2::objd::field::kMultiTileMasterId] = 4;
        type.fields[ts2::objd::field::kInteractionGroup] = group;
        type.fields[ts2::objd::field::kNumAttributes] = 12;
        return type;
    };
    ts2::ttab::InteractionTable table;
    table.interactions.resize(1);
    table.interactions[0].action = 0x1000;
    table.interactions[0].flags = 0x40;
    code.addInteractionTable(kObjectGroup, 0x80, table);
    code.add(kObjectGroup, 0x1100, bhav({pushInteraction(0, 0, 1, T, F)}, 1));

    ts2::sim::World world;
    auto& controller = world.create(kObjectGroup, typed(0x0BADF00D));
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    sim.personData[0x3A] = 30;
    auto& end = world.create(kObjectGroup, part(kEnd, 1));
    auto& middle = world.create(kObjectGroup, part(kMiddle, 0xFFFF));
    auto& otherArch = world.create(kObjectGroup, part(kMiddle, 0xFFFF));
    auto& single = world.create(kObjectGroup, part(kOther, 1));
    single.definition.fields[ts2::objd::field::kMultiTileMasterId] = 0;
    for (auto* o : {&end, &middle}) {
        o->data[ts2::sim::kLeadTileField] = end.id;
    }
    otherArch.data[ts2::sim::kLeadTileField] = otherArch.id;
    CHECK(world.interactionPart(end) == middle.id && world.interactionPart(middle) == middle.id);
    CHECK(world.interactionPart(single) == single.id);  // only multi-tile parts are paired

    controller.thread.stackObjectId = sim.id;
    const std::array<std::int16_t, 1> onEnd{end.id};
    Vm vm(code, {}, &world);
    CHECK(vm.run(controller, kObjectGroup, 0x1100, onEnd).outcome == Outcome::True);
    CHECK(sim.queue.size() == 1 && sim.queue[0].object == end.id);
    const auto chosen = ts2::sim::queuedChoice(code, world, end, ts2::sim::PieChoice{});
    CHECK(chosen && chosen->object == middle.id);

    // The menu's check trees look at that part too, so either part offers what its state allows: a
    // stereo's Turn On checks its lead's attribute 10, whichever half is clicked.
    table.interactions[0].test = 0x1200;
    table.interactions[0].stringIndex = 0;
    table.interactions[0].flags = 0x40;  // adults
    sim.queue.clear();
    code.addInteractionTable(kObjectGroup, 0x80, table);
    code.addInteractionStrings(kObjectGroup, 0x80, {"Turn On"});
    code.add(kObjectGroup, 0x1200, bhav({expr(owner::kStackObjectAttribute, 10, op::kEquals, owner::kLiteral, 0, T, F)}));
    sim.personData[0x3A] = 30;
    middle.attributes[10] = 1;
    CHECK(ts2::sim::pieMenu(vm, code, sim, end).choices.empty() && ts2::sim::pieMenu(vm, code, sim, middle).choices.empty());
    middle.attributes[10] = 0;
    end.attributes[10] = 1;
    CHECK(ts2::sim::pieMenu(vm, code, sim, end).choices.size() == 1);

    // A part with no partner keeps its interactions.
    middle.definition.fields[ts2::objd::field::kInteractionGroup] = 2;
    CHECK(world.interactionPart(end) == end.id);
}

// A check tree that pushes its own interaction runs that check tree again: nested check trees stop
// at the nesting limit instead of overflowing the stack.
void checkTreesNestOnlySoDeep() {
    MemoryCodeSource code;
    auto fridgeType = typed(kFridgeGuid);
    fridgeType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    ts2::ttab::InteractionTable table;
    table.interactions.resize(1);
    table.interactions[0].action = 0x1000;
    table.interactions[0].test = 0x1002;
    table.interactions[0].flags = 0x40;
    code.addInteractionTable(kObjectGroup, 0x80, table);
    code.add(kObjectGroup, 0x1000, bhav({expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 0, T, T)}));
    Instruction push = pushInteraction(0, 0, 1, T, F);
    push.operands[3] |= 0x20;
    code.add(kObjectGroup, 0x1002, bhav({expr(owner::kStackObjectId, 0, op::kAssign, owner::kTemp, 2, 1, F),
                                         expr(owner::kParam, 0, op::kAssign, owner::kTemp, 3, 2, F), push}, 1));
    code.add(kObjectGroup, 0x1100, bhav({push}, 1));

    ts2::sim::World world;
    auto& controller = world.create(kObjectGroup, typed(0x0BADF00D));
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& fridge = world.create(kObjectGroup, fridgeType);
    controller.thread.stackObjectId = sim.id;
    sim.personData[0x3A] = 30;
    sim.thread.temps[2] = sim.id;
    sim.thread.temps[3] = fridge.id;
    Vm vm(code, {}, &world);
    const std::array<std::int16_t, 1> onFridge{fridge.id};
    CHECK(vm.run(controller, kObjectGroup, 0x1100, onFridge).outcome == Outcome::False);
    CHECK(sim.queue.empty() && sim.failedRun.has_value() && !controller.failedRun.has_value());
}

void aFailedCheckResetsItsSimNotTheCaller() {
    MemoryCodeSource code;
    auto fridgeType = typed(kFridgeGuid);
    fridgeType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    ts2::ttab::InteractionTable table;
    table.interactions.resize(4);
    for (std::uint16_t i = 0; i < 4; ++i) {
        table.interactions[i].stringIndex = i;
        table.interactions[i].flags = 0x40;
        table.interactions[i].action = 0x1000;
    }
    table.interactions[0].test = table.interactions[2].test = 0x1001;
    table.interactions[1].test = 0x1002;
    code.addInteractionTable(kObjectGroup, 0x80, table);
    code.add(kObjectGroup, 0x1000, bhav({expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 0, T, T)}));
    code.add(kObjectGroup, 0x1001, bhav({expr(owner::kMyData, 0x21, op::kAdd, owner::kLiteral, 1, T, E)}));
    code.add(kObjectGroup, 0x1002, bhav({expr(owner::kTemp, 0, op::kIsFlagSet, owner::kLiteral, 17, T, T)}));
    Instruction push = pushInteraction(0, 0, 1, T, F);
    push.operands[3] |= 0x20;
    code.add(kObjectGroup, 0x1100, bhav({push}, 1));
    push.operands[0] = 1;
    code.add(kObjectGroup, 0x1101, bhav({push}, 1));

    ts2::sim::World world;
    auto& controller = world.create(kObjectGroup, typed(0x0BADF00D));
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& fridge = world.create(kObjectGroup, fridgeType);
    controller.thread.stackObjectId = sim.id;
    sim.personData[0x3A] = 30;
    const std::array<std::int16_t, 1> onFridge{fridge.id};
    Vm vm(code, {}, &world);

    const auto menu = ts2::sim::pieMenu(vm, code, sim, fridge);
    CHECK(menu.choices.size() == 2 && menu.choices[0].interaction == 0 && menu.choices[1].interaction == 3);
    CHECK(sim.data[0x21] == 1 && sim.failedRun.has_value());
    CHECK(vm.run(controller, kObjectGroup, 0x1100, onFridge).outcome == Outcome::False && sim.data[0x21] == 1);

    sim.failedRun.reset();
    CHECK(vm.run(controller, kObjectGroup, 0x1100, onFridge).outcome == Outcome::True && sim.queue.size() == 1);
    CHECK(vm.run(controller, kObjectGroup, 0x1101, onFridge).outcome == Outcome::False && sim.queue.size() == 1);
    CHECK(sim.failedRun.has_value() && !controller.failedRun.has_value());
}

Instruction idleForInput(std::uint16_t counterParam, bool mayStart, bool immediate, std::uint16_t t,
                         std::uint16_t f) {
    Instruction in;
    in.opcode = 0x0011;
    in.trueTarget = t;
    in.falseTarget = f;
    in.operands[0] = static_cast<std::uint8_t>(counterParam);
    in.operands[2] = mayStart ? 1 : 0;
    in.operands[4] = immediate ? 1 : 0;
    return in;
}

// Idle for Input: waits, counting a parameter down each tick, and starts the first queued
// interaction (its action tree, with the object as stack object) when one is waiting.
void idleForInputStartsQueuedInteractions() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kStackObjectAttribute, 0, op::kAdd, owner::kLiteral, 7, 1, E),  // the interaction
        expr(owner::kTemp, 2, op::kAssign, owner::kMyPersonData, 0x50, 2, E),
        expr(owner::kTemp, 3, op::kAssign, owner::kMyPersonData, 0x66, 3, E),
        expr(owner::kTemp, 4, op::kAssign, owner::kMyPersonData, 0x21, 4, E),
        expr(owner::kTemp, 5, op::kAssign, owner::kMyPersonData, 0xA6, F, E),
    }));
    code.add(kObjectGroup, 0x1100, bhav({
        idleForInput(0, true, false, 1, E),
        expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 1, T, E),
    }, 1));
    code.add(kObjectGroup, 0x1101, bhav({idleForInput(0, false, true, T, E)}));
    code.add(kObjectGroup, 0x1102, bhav({idleForInput(0, false, false, T, E)}, 1));

    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& fridge = world.create(kObjectGroup, typed(kFridgeGuid));
    Vm vm(code, {}, &world);

    // Nothing queued: waits as many ticks as the parameter says, then goes on.
    const std::array<std::int16_t, 1> twoTicks{2};
    CHECK(vm.run(sim, kObjectGroup, 0x1100, twoTicks).outcome == Outcome::Sleeping);
    CHECK(vm.resume(sim).outcome == Outcome::Sleeping);
    CHECK(vm.resume(sim).outcome == Outcome::True && sim.thread.temps[0] == 1);

    // Something queued above the Sim's Priority (person data 0x21): it starts and the count becomes
    // 0, so when it ends the primitive runs again and is true at once, even though the interaction
    // returned false. At or below it, the Sim keeps waiting.
    ts2::sim::QueuedInteraction q;
    q.object = fridge.id;
    q.group = kObjectGroup;
    q.action = 0x1000;
    q.index = 3;
    q.priority = 50;
    q.markedAutonomous = true;
    sim.queue.push_back(q);
    sim.personData[0x4F] = fridge.id;
    sim.personData[0x21] = 50;
    sim.thread.temps[0] = 0;
    CHECK(vm.run(sim, kObjectGroup, 0x1100, twoTicks).outcome == Outcome::Sleeping && sim.queue.size() == 1);
    sim.personData[0x21] = 0;
    CHECK(vm.resume(sim).outcome == Outcome::True && (sim.data[8] & 0x40) == 0);
    CHECK(fridge.attributes[0] == 7 && sim.queue.empty() && sim.thread.temps[0] == 1 && sim.personData[0x4F] == 0);
    // While it ran my person data named it ("ci: Current Interaction Object ID", "... Running ..."). Now it is 0.
    CHECK(sim.thread.temps[2] == fridge.id && sim.thread.temps[3] == 3);
    CHECK(sim.personData[0x15] == 0 && sim.personData[0x50] == 0 && sim.personData[0x66] == 0 && sim.personData[0x67] == 0);
    // While it ran my "Priority" and "Interaction Autonomous" held its priority and flag. Now they are 0.
    CHECK(sim.thread.temps[4] == 50 && sim.thread.temps[5] == 1 && sim.personData[0x21] == 0 && sim.personData[0xA6] == 0);

    // Immediate mode with nothing queued is just true. Without "may start" a waiting one stays.
    CHECK(vm.run(sim, kObjectGroup, 0x1101).outcome == Outcome::True);
    sim.queue.push_back(q);
    CHECK(vm.run(sim, kObjectGroup, 0x1102, twoTicks).outcome == Outcome::True && sim.queue.size() == 1);

    // When an interaction it started ends, a continuation at the head of the queue starts at
    // once. Anything else ends the primitive, as does a continuation while the Sim carries
    // something (semi-attribute 0x22).
    const std::array<std::int16_t, 1> noTicks{0};
    sim.queue.clear();
    fridge.attributes[0] = 0;
    sim.queue.push_back(q);
    ts2::sim::QueuedInteraction next = q;
    next.continuation = true;
    sim.queue.push_back(next);
    sim.personData[0x21] = 0;
    CHECK(vm.run(sim, kObjectGroup, 0x1100, noTicks).outcome == Outcome::True);
    CHECK(fridge.attributes[0] == 14 && sim.queue.empty());
    sim.queue.push_back(q);
    sim.queue.push_back(q);
    CHECK(vm.run(sim, kObjectGroup, 0x1100, noTicks).outcome == Outcome::True);
    CHECK(fridge.attributes[0] == 21 && sim.queue.size() == 1);
    sim.queue.clear();
    sim.queue.push_back(q);
    sim.queue.push_back(next);
    sim.semiAttributes[0x22] = 1;
    CHECK(vm.run(sim, kObjectGroup, 0x1100, noTicks).outcome == Outcome::True);
    CHECK(fridge.attributes[0] == 28 && sim.queue.size() == 1 && sim.personData[0x48] == 1);
    sim.semiAttributes[0x22] = 0;

    sim.queue.clear();
    sim.queue.push_back(q);
    sim.queue.back().holdsContinuations = true;
    sim.queue.push_back(next);
    CHECK(vm.run(sim, kObjectGroup, 0x1100, noTicks).outcome == Outcome::True);
    CHECK(fridge.attributes[0] == 35 && sim.queue.size() == 1);
    CHECK(!sim.running && sim.interrupted && sim.interrupted->object == fridge.id && sim.interrupted->holdsContinuations);
    CHECK(sim.interrupted && sim.interrupted->resultWhenLeft == std::optional<bool>(true));
}

void theInterruptedInteractionIsKeptWhenItIsOnAnObject() {
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    std::array<std::int16_t, 64> globals{};
    ts2::sim::QueuedInteraction first, second, onNothing;
    first.object = 77;
    second.object = 78;
    second.iconObject = 79;
    ts2::sim::vm_detail::startRunning(sim, first, globals);
    CHECK(!sim.interrupted);
    ts2::sim::vm_detail::startRunning(sim, second, globals);
    CHECK(sim.interrupted && sim.interrupted->object == 77 && sim.interrupted->resultWhenLeft == std::optional<bool>(false));
    sim.thread.lastResult = true;
    ts2::sim::vm_detail::startRunning(sim, onNothing, globals);
    CHECK(sim.interrupted && sim.interrupted->object == 78 && sim.interrupted->resultWhenLeft == std::optional<bool>(true));
    ts2::sim::vm_detail::startRunning(sim, first, globals);
    CHECK(sim.interrupted && sim.interrupted->object == 78);
    ts2::sim::forgetInterrupted(sim, 79);
    CHECK(sim.interrupted && sim.interrupted->icon() == 0 && sim.interrupted->lostIcon);
    ts2::sim::forgetInterrupted(sim, 77);
    CHECK(sim.interrupted.has_value());
    ts2::sim::forgetInterrupted(sim, 78);
    CHECK(!sim.interrupted);
}

// Push Interaction byte 3 bit 7 keeps the pushed interaction's link number, bit 6 links a later push
// with it, as "Pickup - Do Carry Sim" links the carrier's "Hold Youngster" with the baby's "Be
// Held". When one ends, is cancelled or fails its start check, the other leaves its queue, or,
// already running, its Sim's person data 0x6E becomes 1.
void linkedInteractionsDropEachOther() {
    MemoryCodeSource code;
    auto fridgeType = typed(kFridgeGuid);
    fridgeType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    ts2::ttab::InteractionTable table;
    table.interactions.resize(2);
    table.interactions[0].action = 0x1000;
    table.interactions[0].flags = 0x40;  // adults
    table.interactions[1].action = 0x1000;
    table.interactions[1].test = 0x1001;
    table.interactions[1].stringIndex = 1;
    table.interactions[1].flags = 0x40;
    code.addInteractionTable(kObjectGroup, 0x80, table);
    code.add(kObjectGroup, 0x1000, bhav({expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 0, T, T)}));
    // Line 1 passes its test while the fridge's attribute 0 is 0.
    code.add(kObjectGroup, 0x1001, bhav({expr(owner::kStackObjectAttribute, 0, op::kEquals, owner::kLiteral, 0, T, F)}));
    Instruction keep = pushInteraction(0, 0, 1, T, F);  // the link number goes to temp 3
    keep.operands[3] = 0x80;
    keep.operands[11] = owner::kTemp;
    keep.operands[12] = 3;
    code.add(kObjectGroup, 0x1110, bhav({keep}, 1));
    Instruction link = pushInteraction(0, 0, 1, T, F);  // linked with the one in temp 3
    link.operands[3] = 0x40;
    link.operands[8] = owner::kTemp;
    link.operands[9] = 3;
    code.add(kObjectGroup, 0x1111, bhav({link}, 1));
    Instruction keepLine1 = keep;
    keepLine1.operands[0] = 1;
    code.add(kObjectGroup, 0x1112, bhav({keepLine1}, 1));
    code.add(kObjectGroup, 0x1102, bhav({idleForInput(0, true, false, T, E)}, 1));

    ts2::sim::World world;
    auto& controller = world.create(kObjectGroup, typed(0x0BADF00D));
    auto& carrier = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& baby = world.create(kObjectGroup, typed(0x51515152, ts2::sim::kPersonType));
    auto& fridge = world.create(kObjectGroup, fridgeType);
    carrier.personData[0x3A] = 30;
    baby.personData[0x3A] = 30;
    const std::array<std::int16_t, 1> onFridge{fridge.id};
    const std::array<std::int16_t, 1> noTicks{0};
    Vm vm(code, {}, &world);
    const auto pushPair = [&](std::uint16_t first) {
        controller.thread.stackObjectId = carrier.id;
        CHECK(vm.run(controller, kObjectGroup, first, onFridge).outcome == Outcome::True);
        controller.thread.stackObjectId = baby.id;
        CHECK(vm.run(controller, kObjectGroup, 0x1111, onFridge).outcome == Outcome::True);
    };

    pushPair(0x1110);
    CHECK(carrier.queue.size() == 1 && baby.queue.size() == 1);
    if (carrier.queue.size() != 1 || baby.queue.size() != 1) {
        return;
    }
    CHECK(carrier.queue[0].linkId != 0 && controller.thread.temps[3] == static_cast<std::int16_t>(carrier.queue[0].linkId));
    CHECK(baby.queue[0].linkedId == carrier.queue[0].linkId && carrier.queue[0].linkedId == baby.queue[0].linkId);
    CHECK(vm.cancelInteraction(carrier, carrier.queue[0].id) && carrier.queue.empty() && baby.queue.empty());

    // The carrier's runs and ends: the baby's waiting one leaves, and starting cleared 0x6E.
    pushPair(0x1110);
    carrier.personData[0x6E] = 1;
    CHECK(vm.run(carrier, kObjectGroup, 0x1102, noTicks).outcome == Outcome::True);
    CHECK(!carrier.running && carrier.queue.empty() && baby.queue.empty() && carrier.personData[0x6E] == 0);
    CHECK(carrier.personData[0x6D] != 0);

    // The carrier's fails its start check (and Idle for Input waits a tick): the baby's leaves too.
    pushPair(0x1112);
    fridge.attributes[0] = 1;
    CHECK(vm.run(carrier, kObjectGroup, 0x1102, noTicks).outcome == Outcome::Sleeping);
    CHECK(!carrier.running && carrier.queue.empty() && baby.queue.empty());
    fridge.attributes[0] = 0;

    // The baby's already runs: it stays, and the baby learns its partner is gone.
    pushPair(0x1110);
    baby.running = baby.queue[0];
    baby.queue.clear();
    CHECK(vm.cancelInteraction(carrier, carrier.queue[0].id));
    CHECK(baby.running && baby.personData[0x6E] == 1 && baby.running->linkedId == 0);

    // A link number no interaction has links nothing.
    controller.thread.temps[3] = 999;
    controller.thread.stackObjectId = baby.id;
    CHECK(vm.run(controller, kObjectGroup, 0x1111, onFridge).outcome == Outcome::True);
    CHECK(baby.queue.size() == 1 && baby.queue[0].linkId == 0 && baby.queue[0].linkedId == 0);

    baby.queue.clear();
    baby.running.reset();
    pushPair(0x1110);
    Instruction unknown;
    unknown.opcode = 0x1FFF;
    unknown.trueTarget = unknown.falseTarget = T;
    code.add(kObjectGroup, 0x1003, bhav({unknown}));
    std::vector<ts2::objf::Function> functions(8);
    functions[4].action = 0x1003;
    code.addFunctions(kObjectGroup, functions);
    code.addObjectType(kObjectGroup, fridgeType);
    carrier.running = carrier.queue[0];
    carrier.queue.clear();
    CHECK(vm.cancelInteraction(carrier, carrier.running->id) && carrier.running->cancelled && baby.queue.empty());
}

// What the queue shows: Push Interaction's icon (an object type from temps 4 and 5 with the index in
// byte 15) and the line's nested flag, the interaction a Sim runs while its tree runs, and the
// player's cancel, which takes a waiting interaction out at once and marks the running one.
void queuedInteractionsShowAndCancel() {
    MemoryCodeSource code;
    auto fridgeType = typed(kFridgeGuid);
    fridgeType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    ts2::ttab::InteractionTable table;
    table.interactions.resize(2);
    table.interactions[0].action = 0x1000;
    table.interactions[0].flags = 0x40 | 0x4000;  // adults, takes sub-interactions
    table.interactions[1].action = 0x1000;
    table.interactions[1].stringIndex = 1;
    table.interactions[1].flags = 0x8000 | 0x40;
    code.addInteractionTable(kObjectGroup, 0x80, table);
    // The interaction waits two ticks (its first argument) before it ends.
    code.add(kObjectGroup, 0x1000, bhav({idleForInput(0, false, false, T, E)}));
    Instruction withIcon = pushInteraction(0, 1, 1, T, F);  // the fridge in param 1
    withIcon.operands[14] = 0x01 | 0x04;
    withIcon.operands[15] = 3;
    code.add(kObjectGroup, 0x1100, bhav({withIcon}, 2));
    code.add(kObjectGroup, 0x1101, bhav({pushInteraction(1, 1, 1, T, F)}, 2));
    code.add(kObjectGroup, 0x1102, bhav({idleForInput(0, true, false, T, E)}, 1));
    code.add(kObjectGroup, 0x1103, bhav({idleForInput(0, false, true, T, E)}));
    Instruction nestedWithArgs = pushInteraction(1, 1, 1, T, F);
    nestedWithArgs.operands[14] = 0x01;
    code.add(kObjectGroup, 0x1104, bhav({nestedWithArgs}, 2));

    ts2::sim::World world;
    auto& controller = world.create(kObjectGroup, typed(0x0BADF00D));
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& fridge = world.create(kObjectGroup, fridgeType);
    controller.thread.stackObjectId = sim.id;
    controller.thread.temps[4] = 0x5678;
    controller.thread.temps[5] = 0x1234;
    Vm vm(code, {}, &world);
    const std::array<std::int16_t, 2> twoTicksOnFridge{2, fridge.id};
    sim.personData[0x3A] = 30;  // an adult
    // A nested line waits only while the Sim runs an interaction whose line has flag 0x4000.
    ts2::sim::QueuedInteraction takingSubs;
    takingSubs.object = fridge.id;
    takingSubs.group = kObjectGroup;
    takingSubs.index = 0;
    CHECK(vm.run(controller, kObjectGroup, 0x1100, twoTicksOnFridge).outcome == Outcome::True);
    CHECK(vm.run(controller, kObjectGroup, 0x1101, twoTicksOnFridge).outcome == Outcome::Error && !sim.queue.back().nested);
    sim.running = takingSubs;
    CHECK(vm.run(controller, kObjectGroup, 0x1101, twoTicksOnFridge).outcome == Outcome::True);
    CHECK(vm.run(controller, kObjectGroup, 0x1101, twoTicksOnFridge).outcome == Outcome::True);
    sim.running.reset();
    CHECK(sim.queue.size() == 3);
    CHECK(sim.queue[0].iconGuid == 0x12345678 && sim.queue[0].iconIndex == 3 && !sim.queue[0].nested);
    CHECK(sim.queue[1].iconGuid == 0 && sim.queue[1].nested);
    CHECK(sim.queue[0].id == 1 && sim.queue[1].id == 2 && sim.queue[2].id == 3);

    // A waiting one leaves at once.
    CHECK(vm.cancelInteraction(sim, 2) && sim.queue.size() == 2 && sim.queue[1].id == 3);
    CHECK(!vm.cancelInteraction(sim, 2));
    CHECK(vm.cancelInteraction(sim, 3) && sim.queue.size() == 1);

    // The first starts: it runs until its tree returns, its icon the Sim's action icon.
    CHECK(vm.run(sim, kObjectGroup, 0x1102).outcome == Outcome::Sleeping);
    CHECK(sim.running && sim.running->id == 1 && sim.queue.empty());
    CHECK(sim.actionIconGuid == 0x12345678 && sim.actionIconIndex == 3 && sim.actionIconObject == fridge.id);
    // A pushed interaction is named from its line as it is made, as the game's saves show.
    CHECK(!sim.actionString.empty() && sim.actionString == sim.running->name);
    sim.personData[0x21] = 100;
    CHECK(vm.cancelInteraction(sim, 1) && sim.running->cancelled && sim.personData[0x21] == 0);
    // Its Idle for Input is true at once now, so its tree finishes.
    CHECK(vm.resume(sim).outcome == Outcome::True && !sim.running);

    // A nested one waits in the sub-queue: person data 0x1A counts it, 0x4D/0x4E name it and
    // 0x4B/0x4C the running interaction. Started at once (byte 4 bit 0) it is the running
    // sub-interaction until its tree returns. Meanwhile 0x9D and the running pair (0x66/0x67) name
    // it and the current pair (0x15/0x50) keeps the interaction. Then 0x9D is 0 and the running
    // pair copies the current one.
    sim.running = takingSubs;
    sim.personData[0x15] = 7;
    sim.personData[0x50] = controller.id;
    CHECK(vm.run(controller, kObjectGroup, 0x1104, twoTicksOnFridge).outcome == Outcome::True);
    CHECK(sim.personData[0x1A] == 1 && sim.personData[0x4D] == 1 && sim.personData[0x4E] == fridge.id);
    CHECK(sim.personData[0x4B] == fridge.id && sim.personData[0x4C] == 0);
    CHECK(vm.run(sim, kObjectGroup, 0x1103).outcome == Outcome::Sleeping);
    CHECK(sim.runningSub && sim.runningSub->id == 4);
    CHECK(sim.personData[0x9D] == fridge.id && sim.personData[0x66] == 1 && sim.personData[0x67] == fridge.id);
    CHECK(sim.personData[0x1A] == 0 && sim.personData[0x4D] == 0 && sim.personData[0x4E] == 0);
    CHECK(sim.personData[0x15] == 7 && sim.personData[0x50] == controller.id);
    CHECK(vm.resume(sim).outcome == Outcome::Sleeping);
    CHECK(vm.resume(sim).outcome == Outcome::True && !sim.runningSub);
    CHECK(sim.personData[0x9D] == 0 && sim.personData[0x66] == 7 && sim.personData[0x67] == controller.id);
    sim.running.reset();
    CHECK(vm.run(controller, kObjectGroup, 0x1100, twoTicksOnFridge).outcome == Outcome::True);
    CHECK(vm.run(sim, kObjectGroup, 0x1102).outcome == Outcome::Sleeping);
    CHECK(sim.running && sim.personData[0x9D] == 0);
}

void cancellingRunsQueueSkippedFirst() {
    constexpr std::uint32_t kSimGuid = 0x51515151;
    MemoryCodeSource code;
    auto fridgeType = typed(kFridgeGuid);
    fridgeType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    auto simType = typed(kSimGuid, ts2::sim::kPersonType);
    simType.fields[ts2::objd::field::kInteractionTableId] = 0x81;
    ts2::ttab::InteractionTable own;
    own.interactions.resize(1);
    own.interactions[0].stringIndex = 0x21;
    own.interactions[0].action = 0x1001;
    code.addInteractionTable(kObjectGroup, 0x81, own);
    std::vector<ts2::objf::Function> functions(5);
    functions[4].action = 0x1000;
    code.addFunctions(kObjectGroup, functions);
    code.add(kObjectGroup, 0x1000,
             bhav({expr(owner::kMyAttribute, 0, op::kAdd, owner::kLiteral, 1, 1, E),
                   expr(owner::kMyAttribute, 1, op::kAssign, owner::kStackObjectPersonData, 0x4F, T, E)}));
    code.addObjectType(kObjectGroup, fridgeType);
    code.addObjectType(kObjectGroup, simType);

    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, simType);
    auto& fridge = world.create(kObjectGroup, fridgeType);
    Vm vm(code, {}, &world);
    const auto on = [&](bool nested, std::int16_t priority) {
        ts2::sim::QueuedInteraction q;
        q.object = fridge.id;
        q.group = kObjectGroup;
        q.priority = priority;
        q.nested = nested;
        return q;
    };
    vm.queueInteraction(sim, on(false, 50));
    CHECK(vm.cancelInteraction(sim, sim.queue.back().id) && sim.queue.empty());
    CHECK(fridge.attributes[0] == 1 && fridge.attributes[1] == fridge.id && sim.personData[0x4F] == 0);
    CHECK(!vm.cancelInteraction(sim, 1));

    sim.running = on(false, 50);
    sim.running->id = 40;
    sim.runningSub = on(true, 50);
    sim.runningSub->id = 41;
    sim.personData[0x15] = 7;
    sim.personData[0x50] = fridge.id;
    CHECK(vm.cancelInteraction(sim, 40) && sim.running->cancelled && sim.runningSub->cancelled);
    CHECK(sim.personData[0x66] == 7 && sim.personData[0x67] == fridge.id);
    vm.queueInteraction(sim, on(true, 50));
    vm.queueInteraction(sim, on(true, 50));
    vm.queueInteraction(sim, on(false, 50));
    vm.queueInteraction(sim, on(false, 10));
    CHECK(vm.cancelInteraction(sim, 40) && sim.queue.size() == 2 && !sim.queue[0].nested);
    CHECK(fridge.attributes[0] == 3 && sim.personData[0x1A] == 0);

    sim.personData[0x47] = 1;
    CHECK(vm.cancelInteraction(sim, 40) && sim.queue.size() == 2 && fridge.attributes[0] == 4);
    CHECK(sim.queue[0].priority == 50 && sim.queue[1].object == sim.id && sim.queue[1].index == 0x21 && sim.queue[1].priority == 20);
    CHECK(sim.queue[1].icon() == 0 && sim.queue[1].iconGuid == 0);
}

void anInteractionsMotiveChangesEndWithIt() {
    MemoryCodeSource code;
    auto fridgeType = typed(kFridgeGuid);
    fridgeType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    ts2::ttab::InteractionTable table;
    table.interactions.resize(1);
    table.interactions[0].action = 0x1000;
    table.interactions[0].flags = 0x40;
    code.addInteractionTable(kObjectGroup, 0x80, table);
    code.add(kObjectGroup, 0x1000, bhav({idleForInput(0, false, false, T, E)}));
    Instruction push = pushInteraction(0, 1, 1, T, F);
    push.operands[14] = 0x01;
    code.add(kObjectGroup, 0x1100, bhav({push}, 2));
    code.add(kObjectGroup, 0x1102, bhav({idleForInput(0, true, false, T, E)}, 1));
    ts2::sim::World world;
    auto& controller = world.create(kObjectGroup, typed(0x0BADF00D));
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& fridge = world.create(kObjectGroup, fridgeType);
    sim.personData[0x3A] = 30;
    controller.thread.stackObjectId = sim.id;
    Vm vm(code, {}, &world);
    const std::array<std::int16_t, 2> onFridge{2, fridge.id};
    CHECK(vm.run(controller, kObjectGroup, 0x1100, onFridge).outcome == Outcome::True);
    sim.motiveChanges = {{5, 1.0f, 100.0f}};
    sim.personData[0x27] = 1;
    CHECK(vm.run(sim, kObjectGroup, 0x1102).outcome == Outcome::Sleeping && sim.running);
    CHECK(sim.motiveChanges.empty() && sim.personData[0x27] == 0);
    sim.motiveChanges = {{5, 1.0f, 100.0f}};
    for (int i = 0; i < 4 && sim.running; ++i) {
        vm.resume(sim);
    }
    CHECK(!sim.running && sim.motiveChanges.empty());
}

// Push Interaction counts each queue apart: 7 waiting interactions refuse another with object data
// 0x34 = 3, 5 waiting sub-interactions refuse another with 4, and neither limit holds the other.
void pushInteractionLimitsEachQueue() {
    MemoryCodeSource code;
    auto fridgeType = typed(kFridgeGuid);
    fridgeType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    ts2::ttab::InteractionTable table;
    table.interactions.resize(2);
    table.interactions[0].action = 0x1000;
    table.interactions[0].flags = 0x4000 | 0x40;
    table.interactions[1].action = 0x1000;
    table.interactions[1].stringIndex = 1;
    table.interactions[1].flags = 0x8000 | 0x40;
    code.addInteractionTable(kObjectGroup, 0x80, table);
    code.add(kObjectGroup, 0x1000, bhav({expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 0, T, E)}));
    code.add(kObjectGroup, 0x1100, bhav({pushInteraction(0, 1, 1, T, F)}, 2));
    code.add(kObjectGroup, 0x1101, bhav({pushInteraction(1, 1, 1, T, F)}, 2));

    ts2::sim::World world;
    auto& controller = world.create(kObjectGroup, typed(0x0BADF00D));
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& fridge = world.create(kObjectGroup, fridgeType);
    controller.thread.stackObjectId = sim.id;
    ts2::sim::QueuedInteraction running;
    running.object = fridge.id;
    running.group = kObjectGroup;
    sim.running = running;
    sim.personData[0x3A] = 30;
    Vm vm(code, {}, &world);
    const std::array<std::int16_t, 2> onFridge{0, fridge.id};
    for (int i = 0; i < 5; ++i) {
        CHECK(vm.run(controller, kObjectGroup, 0x1101, onFridge).outcome == Outcome::True);
    }
    CHECK(vm.run(controller, kObjectGroup, 0x1101, onFridge).outcome == Outcome::False && controller.data[0x34] == 4);
    for (int i = 0; i < 7; ++i) {
        CHECK(vm.run(controller, kObjectGroup, 0x1100, onFridge).outcome == Outcome::True);
    }
    CHECK(vm.run(controller, kObjectGroup, 0x1100, onFridge).outcome == Outcome::False && controller.data[0x34] == 3);
    CHECK(sim.queue.size() == 12);
    std::ranges::find(sim.queue, false, &ts2::sim::QueuedInteraction::nested)->priority = 1;
    CHECK(vm.run(controller, kObjectGroup, 0x1100, onFridge).outcome == Outcome::True);
}

// Push Interaction puts a continuation (byte 3 bit 2) first in the queue. Any other push goes last,
// after it drops every waiting interaction from the first one with a lower priority on, so a low
// priority social pushed onto a cook waits behind the cooking's continuation.
void pushInteractionOrdersTheQueue() {
    MemoryCodeSource code;
    auto fridgeType = typed(kFridgeGuid);
    fridgeType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    ts2::ttab::InteractionTable table;
    table.interactions.resize(1);
    table.interactions[0].action = 0x1000;
    table.interactions[0].flags = 0x40;
    code.addInteractionTable(kObjectGroup, 0x80, table);
    code.add(kObjectGroup, 0x1000, bhav({expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 0, T, E)}));
    code.add(kObjectGroup, 0x1100, bhav({pushInteraction(0, 0, 2, T, F)}, 1));  // low
    code.add(kObjectGroup, 0x1101, bhav({pushInteraction(0, 0, 3, T, F)}, 1));  // medium
    auto continuation = pushInteraction(0, 0, 2, T, F);
    continuation.operands[3] = 0x04;
    code.add(kObjectGroup, 0x1102, bhav({continuation}, 1));

    ts2::sim::World world;
    auto& controller = world.create(kObjectGroup, typed(0x0BADF00D));
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& fridge = world.create(kObjectGroup, fridgeType);
    controller.thread.stackObjectId = sim.id;
    sim.personData[0x3A] = 30;
    const std::array<std::int16_t, 1> onFridge{fridge.id};
    Vm vm(code, {}, &world);
    CHECK(vm.run(controller, kObjectGroup, 0x1100, onFridge).outcome == Outcome::True);
    CHECK(vm.run(controller, kObjectGroup, 0x1102, onFridge).outcome == Outcome::True);
    CHECK(sim.queue.size() == 2 && sim.queue[0].continuation && !sim.queue[1].continuation);
    CHECK(sim.personData[0x48] == 1);  // the next queued one is a continuation
    // An equal priority keeps what waits, a higher one drops it all from the first lower one on.
    CHECK(vm.run(controller, kObjectGroup, 0x1100, onFridge).outcome == Outcome::True && sim.queue.size() == 3);
    CHECK(vm.run(controller, kObjectGroup, 0x1101, onFridge).outcome == Outcome::True);
    CHECK(sim.queue.size() == 1 && sim.queue[0].priority == 50 && sim.personData[0x48] == 0);
}

void aPlayersPickDropsLessUrgentOnes() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1200, bhav({expr(owner::kMyAttribute, 0, op::kAdd, owner::kLiteral, 1, T, E)}));
    std::vector<ts2::objf::Function> functions(5);
    functions[4].action = 0x1200;
    code.addFunctions(kObjectGroup, functions);
    code.addObjectType(kObjectGroup, typed(kFridgeGuid));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& fridge = world.create(kObjectGroup, typed(kFridgeGuid));
    fridge.attributes.resize(1);
    Vm vm(code, {}, &world);
    ts2::sim::QueuedInteraction waiting;
    waiting.object = fridge.id;
    waiting.priority = 50;
    vm.queueInteraction(sim, waiting);
    waiting.priority = 20;
    vm.queueInteraction(sim, waiting);
    waiting.nested = true;
    vm.queueInteraction(sim, waiting);
    CHECK(sim.queue.size() == 3 && fridge.attributes[0] == 0);
    waiting.nested = false;
    waiting.priority = 50;
    vm.queueInteraction(sim, waiting);
    CHECK(sim.queue.size() == 3 && fridge.attributes[0] == 1);
    CHECK(sim.queue[0].priority == 50 && sim.queue[1].nested && sim.queue[2].priority == 50 && sim.queue[2].id == 4);
}

void giveBirthIsQueuedOnce() {
    constexpr std::uint32_t kPregnancyController = 0x7F1D0F49;
    MemoryCodeSource code;
    auto type = typed(0x0BADF00D);
    type.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    ts2::ttab::InteractionTable table;
    table.interactions.resize(1);
    table.interactions[0].action = 0x1000;
    table.interactions[0].stringIndex = 4;
    table.interactions[0].flags = 0x40;
    for (const std::uint32_t group : {kPregnancyController, kObjectGroup}) {
        code.addInteractionTable(group, 0x80, table);
        code.add(group, 0x1000, bhav({expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 0, T, E)}));
        code.add(group, 0x1100, bhav({pushInteraction(4, 0, 1, T, F)}, 1));
    }
    ts2::sim::World world;
    auto& pregnancy = world.create(kPregnancyController, type);
    auto& other = world.create(kObjectGroup, type);
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    sim.personData[0x3A] = 30;
    pregnancy.thread.stackObjectId = other.thread.stackObjectId = sim.id;
    Vm vm(code, {}, &world);
    const auto push = [&](ts2::sim::SimObject& from) {
        return vm.run(from, from.group, 0x1100, std::array<std::int16_t, 1>{from.id}).outcome == Outcome::True;
    };
    CHECK(push(other) && push(pregnancy) && sim.queue.size() == 2);
    CHECK(push(pregnancy) && sim.queue.size() == 2);
    CHECK(push(other) && sim.queue.size() == 3);
    sim.queue.clear();
    CHECK(push(pregnancy) && sim.queue.size() == 1);
}

// Idle for Input takes a sub-interaction (nested) in immediate mode and any other one otherwise, and
// tests each again as it leaves the queue. One that fails is dropped and its object's Queue Skipped
// function runs, as the object with the Sim as stack object: then a sub-interaction is true and an
// interaction waits a tick. One whose object is gone is dropped without it. Autonomy's pick is
// tested with param 0 set and the object's lockout (data 0x19).
void idleForInputTestsWhatStarts() {
    MemoryCodeSource code;
    auto fridgeType = typed(kFridgeGuid);
    fridgeType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    ts2::ttab::InteractionTable table;
    table.interactions.resize(2);
    for (auto& line : table.interactions) {
        line.action = 0x1000;
        line.test = 0x1010;
        line.flags = 0x40;  // adults
    }
    table.interactions[1].stringIndex = 1;
    table.interactions[1].flags |= 0x8000;
    code.addInteractionTable(kObjectGroup, 0x80, table);
    code.addObjectType(kObjectGroup, fridgeType);
    std::vector<ts2::objf::Function> functions(5);
    functions[4].action = 0x1020;
    code.addFunctions(kObjectGroup, functions);
    // The action counts its runs in the fridge's attribute 0. The check keeps its param 0 in
    // attribute 2 and passes while attribute 1 is 0. Queue Skipped keeps its stack object in attribute 3.
    code.add(kObjectGroup, 0x1000, bhav({expr(owner::kStackObjectAttribute, 0, op::kAdd, owner::kLiteral, 1, T, E)}));
    code.add(kObjectGroup, 0x1010, bhav({expr(owner::kStackObjectAttribute, 2, op::kAssign, owner::kParam, 0, 1, E),
                                         expr(owner::kStackObjectAttribute, 1, op::kEquals, owner::kLiteral, 0, T, F)},
                                        4));
    code.add(kObjectGroup, 0x1020, bhav({expr(owner::kMyAttribute, 3, op::kAssign, owner::kStackObjectId, 0, T, E)}));
    code.add(kObjectGroup, 0x1100, bhav({idleForInput(0, true, false, T, E)}, 1));
    code.add(kObjectGroup, 0x1101, bhav({idleForInput(0, false, true, T, E)}));

    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& fridge = world.create(kObjectGroup, fridgeType);
    sim.personData[0x3A] = 30;  // an adult
    Vm vm(code, {}, &world);
    const auto waiting = [&](std::uint16_t line, auto source) {
        ts2::sim::QueuedInteraction q;
        q.object = fridge.id;
        q.group = kObjectGroup;
        q.index = line;
        q.action = 0x1000;
        q.priority = 50;
        q.nested = line == 1;
        q.source = source;
        return q;
    };
    constexpr auto kScript = ts2::sim::QueuedInteraction::Source::Script;
    constexpr auto kAutonomy = ts2::sim::QueuedInteraction::Source::Autonomy;
    const std::array<std::int16_t, 1> threeTicks{3};

    // Immediate mode starts the waiting sub-interaction behind an interaction, and leaves that one.
    sim.queue = {waiting(0, kScript), waiting(1, kScript)};
    CHECK(vm.run(sim, kObjectGroup, 0x1101).outcome == Outcome::True);
    CHECK(fridge.attributes[0] == 1 && sim.queue.size() == 1 && !sim.queue[0].nested);
    CHECK(sim.personData[0x9D] == 0 && fridge.attributes[2] == 0);
    sim.queue.clear();

    // A sub-interaction that fails its test: true, and the sub-queue's person data are cleared.
    fridge.attributes[1] = 1;
    sim.queue = {waiting(1, kScript)};
    CHECK(vm.run(sim, kObjectGroup, 0x1101).outcome == Outcome::True);
    CHECK(sim.queue.empty() && fridge.attributes[0] == 1 && fridge.attributes[3] == sim.id && sim.personData[0x9D] == 0);

    // An interaction that fails its test waits a tick, its count kept.
    fridge.attributes[3] = 0;
    sim.personData[0x9D] = fridge.id;
    sim.queue = {waiting(0, kScript)};
    CHECK(vm.run(sim, kObjectGroup, 0x1100, threeTicks).outcome == Outcome::Sleeping);
    CHECK(sim.queue.empty() && fridge.attributes[0] == 1 && fridge.attributes[3] == sim.id && sim.personData[0x9D] == 0);
    CHECK(sim.thread.frames.back().params[0] == 3);
    sim.thread.frames.clear();

    // One whose object is gone is dropped and waits a tick too, with no Queue Skipped.
    fridge.attributes[1] = 0;
    fridge.attributes[3] = 0;
    sim.queue = {waiting(0, kScript)};
    sim.queue[0].object = 999;
    CHECK(vm.run(sim, kObjectGroup, 0x1100, threeTicks).outcome == Outcome::Sleeping);
    CHECK(sim.queue.empty() && fridge.attributes[3] == 0);
    sim.thread.frames.clear();

    // Autonomy's pick fails on the object's lockout, a script's push doesn't.
    fridge.data[0x19] = 5;
    sim.queue = {waiting(0, kAutonomy)};
    CHECK(vm.run(sim, kObjectGroup, 0x1100, threeTicks).outcome == Outcome::Sleeping);
    CHECK(sim.queue.empty() && fridge.attributes[0] == 1 && fridge.attributes[3] == sim.id);
    sim.thread.frames.clear();
    sim.queue = {waiting(0, kScript)};
    CHECK(vm.run(sim, kObjectGroup, 0x1100, threeTicks).outcome == Outcome::True);
    CHECK(fridge.attributes[0] == 2 && fridge.attributes[2] == 0);
    fridge.data[0x19] = 0;
    sim.queue = {waiting(0, kAutonomy)};
    CHECK(vm.run(sim, kObjectGroup, 0x1100, threeTicks).outcome == Outcome::True);
    CHECK(fridge.attributes[0] == 3 && fridge.attributes[2] == 1);
}

void savedTimersComeBack() {
    MemoryCodeSource code;
    ts2::sim::World world;
    auto& chair = world.create(kObjectGroup, typed(kChairGuid));
    ts2::xobj::SavedObject saved;
    saved.tail.emplace();
    saved.tail->timers.assign(300, {7, 0x2001, 12, 1, 60, 25, {1, 2, 3}});
    ts2::sim::ObjectType type;
    type.group = kObjectGroup;
    type.definition = typed(kChairGuid);
    CHECK(ts2::sim::applySavedState(chair, saved, code, type).size() == 1 && chair.timers.size() == ts2::sim::kMaxObjectTimers);
    const auto& timer = chair.timers.front();
    CHECK(timer.id == 7 && timer.tree == 0x2001 && timer.setter == 12 && timer.flags == ts2::sim::ObjectTimer::kRepeats);
    CHECK(timer.interval == 60 && timer.countdown == 25 && timer.args[2] == 3);
}

void countsGoDownInAnObjectsTurn() {
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& chair = world.create(kObjectGroup, typed(kChairGuid));
    CHECK(ts2::sim::countsWhileAsleep(sim) && !ts2::sim::countsWhileAsleep(chair));
    chair.data[0x57] = 2;
    CHECK(!ts2::sim::countsWhileAsleep(chair));
    chair.data[0x19] = 1;
    CHECK(ts2::sim::countsWhileAsleep(chair));
    ts2::sim::countTicksDown(chair);
    CHECK(chair.data[0x19] == 0 && chair.data[0x57] == 1);
    ts2::sim::countTicksDown(chair);
    ts2::sim::countTicksDown(chair);
    CHECK(chair.data[0x19] == 0 && chair.data[0x57] == 0);
    CHECK(!ts2::sim::isSwitchedOff(chair));
    chair.data[0x38] = 0x08;
    CHECK(!ts2::sim::isSwitchedOff(chair));
    chair.data[0x38] = 0x04;
    CHECK(ts2::sim::isSwitchedOff(chair));
}

void aTreeRunAtOnceThatFailsLeavesItsObjectInError() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({expr(owner::kMyData, 0x21, op::kAdd, owner::kLiteral, 1, 1, E),
                                         expr(owner::kTemp, 0, op::kIsFlagSet, owner::kLiteral, 17, T, T)}));
    code.add(kObjectGroup, 0x1001, bhav({primitiveCall(0x0000, T, E)}));
    ts2::sim::World world;
    auto& chair = world.create(kObjectGroup, typed(kChairGuid));
    Vm vm(code, {}, &world);
    CHECK(vm.runEvent(chair, kObjectGroup, 0x1000, 0, {}).outcome == Outcome::Error);
    CHECK(chair.failedRun.has_value() && chair.data[0x21] == 1);
    CHECK(vm.runEvent(chair, kObjectGroup, 0x1000, 0, {}).outcome == Outcome::False && chair.data[0x21] == 1);
    chair.failedRun.reset();
    CHECK(vm.runEvent(chair, kObjectGroup, 0x1FFF, 0, {}).outcome == Outcome::False && !chair.failedRun);
    code.add(kObjectGroup, 0x1002, bhav({primitiveCall(0x1FFF, T, F)}));
    CHECK(vm.runEvent(chair, kObjectGroup, 0x1002, 0, {}).outcome == Outcome::MissingCode && chair.failedRun.has_value());
    chair.failedRun.reset();
    const std::int16_t ticks[] = {5};
    CHECK(vm.runOnce(chair, kObjectGroup, 0x1001, ticks).outcome == Outcome::Sleeping && chair.failedRun.has_value());
}

void onTimerSetsChangesAndRemovesTimers() {
    Instruction set;
    set.opcode = 0x007A;
    set.trueTarget = T;
    set.falseTarget = F;
    set.operands = {5, 0, 0, 0x01, 0x20, 0x02, 0x07, 11, 0, 0x07, 22, 0, 0x07, 33, 0, 0};
    Instruction change = set;
    change.operands[0] = 9;
    change.operands[5] = 0x04;
    change.operands[15] = 1;
    Instruction remove = set;
    remove.operands[15] = 2;
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1100, bhav({set}));
    code.add(kObjectGroup, 0x1101, bhav({change}));
    code.add(kObjectGroup, 0x1102, bhav({remove}));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& chair = world.create(kObjectGroup, typed(kChairGuid));
    sim.thread.stackObjectId = chair.id;
    Vm vm(code, {}, &world);

    CHECK(vm.run(sim, kObjectGroup, 0x1100).outcome == Outcome::True && chair.timers.size() == 1);
    const auto& timer = chair.timers.front();
    CHECK(timer.id == 1 && sim.thread.temps[0] == 1 && timer.setter == sim.id && timer.tree == 0x2001);
    CHECK(timer.countdown == 5 && timer.interval == 5 && timer.flags == ts2::sim::ObjectTimer::kRepeats);
    CHECK(timer.args[0] == 11 && timer.args[1] == 22 && timer.args[2] == 33 && timer.args[3] == 0);

    CHECK(vm.run(sim, kObjectGroup, 0x1101).outcome == Outcome::True);
    CHECK(timer.interval == 9 && timer.countdown == 9 && timer.flags == ts2::sim::ObjectTimer::kStartedOver && timer.setter == sim.id);
    CHECK(vm.run(sim, kObjectGroup, 0x1102).outcome == Outcome::True && chair.timers.empty());
    // Another set gets a new id.
    CHECK(vm.run(sim, kObjectGroup, 0x1100).outcome == Outcome::True && chair.timers.size() == 1 && sim.thread.temps[0] == 2);
}

// Each message handler counts its steps from 0: two of about 500 steps each fit under a limit of 1,000.
void messageHandlersCountTheirOwnSteps() {
    constexpr std::uint32_t kReceiverGroup = 0x7F000003;
    using namespace ts2::sim;
    Instruction direct;
    direct.opcode = 0x0077;
    direct.trueTarget = 1;
    direct.falseTarget = F;
    direct.operands = {0, 5, 0, 0, 0x02, owner::kLiteral, 0, 0, 1, owner::kLiteral, 7, 0, owner::kLiteral, 0, 0, owner::kLiteral};
    Instruction again = direct;
    again.trueTarget = T;
    MemoryCodeSource code;
    code.add(kReceiverGroup, 0x1001, bhav({expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 0, 1, E),
                                           expr(owner::kTemp, 0, op::kIncrementAndLess, owner::kLiteral, 500, 1, T)}));
    std::vector<ts2::objf::Function> functions(0x25);
    functions[0x24].action = 0x1001;
    code.addFunctions(kReceiverGroup, functions);
    code.addObjectType(kReceiverGroup, typed(kChairGuid));
    World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, kPersonType));
    auto& receiver = world.create(kReceiverGroup, typed(kChairGuid));
    direct.operands[6] = again.operands[6] = static_cast<std::uint8_t>(receiver.id);
    code.add(kObjectGroup, 0x1100, bhav({direct, again}));
    Vm vm(code, {1000, 64}, &world);
    CHECK(vm.run(sim, kObjectGroup, 0x1100).outcome == Outcome::True);
    CHECK(!sim.failedRun.has_value());
}

void messageRunsTheReceiversHandlerOnMe() {
    constexpr std::uint32_t kReceiverGroup = 0x7F000003;
    using namespace ts2::sim;
    Instruction direct;
    direct.opcode = 0x0077;
    direct.trueTarget = T;
    direct.falseTarget = F;
    direct.operands = {0, 5, 0, 0, 0x02, owner::kLiteral, 0, 0, 1, owner::kLiteral, 7, 0, owner::kLiteral, 0, 0, owner::kLiteral};
    Instruction toRoom = direct;
    toRoom.operands[3] = 7;  // every object
    toRoom.operands[4] = 0;  // in my room
    Instruction toNobody = toRoom;
    toNobody.operands[3] = 6;  // objects that aren't Sims
    toNobody.operands[0] = 1;  // on my level
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1100, bhav({direct}));
    code.add(kObjectGroup, 0x1101, bhav({toRoom}));
    code.add(kObjectGroup, 0x1102, bhav({toNobody}));
    // The handler sees the message as params and the receiver as stack object, on my temps.
    code.add(kReceiverGroup, 0x1001, bhav({expr(owner::kTemp, 1, op::kAssign, owner::kParam, 3, 1, E),
                                           expr(owner::kTemp, 2, op::kAssign, owner::kStackObjectId, 0, T, E)}));
    std::vector<ts2::objf::Function> functions(0x25);
    functions[0x24].action = 0x1001;
    code.addFunctions(kReceiverGroup, functions);
    code.addObjectType(kReceiverGroup, typed(kChairGuid));
    code.addObjectType(kObjectGroup, typed(0x51515151, kPersonType));
    World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, kPersonType));
    auto& near = world.create(kReceiverGroup, typed(kChairGuid));
    auto& far = world.create(kReceiverGroup, typed(kChairGuid));
    sim.data[0x1D] = near.data[0x1D] = 3;
    far.data[0x1D] = 4;
    far.level = 2;
    Vm vm(code, {}, &world);

    direct.operands[6] = static_cast<std::uint8_t>(far.id);
    code.add(kObjectGroup, 0x1100, bhav({direct}));
    CHECK(vm.run(sim, kObjectGroup, 0x1100).outcome == Outcome::True);
    CHECK(sim.thread.temps[1] == 7 && sim.thread.temps[2] == far.id);
    sim.thread.temps = {};
    CHECK(vm.run(sim, kObjectGroup, 0x1101).outcome == Outcome::True && sim.thread.temps[2] == near.id);
    sim.thread.temps = {};
    CHECK(vm.run(sim, kObjectGroup, 0x1102).outcome == Outcome::True && sim.thread.temps[2] == near.id);
    far.data[0x1D] = 3;
    CHECK(vm.run(sim, kObjectGroup, 0x1101).outcome == Outcome::True && sim.thread.temps[2] == near.id);
    sim.level = 3;  // no object on my level
    CHECK(vm.run(sim, kObjectGroup, 0x1102).outcome == Outcome::False);
    Instruction toSims = toRoom;
    toSims.operands[3] = 1;
    code.add(kObjectGroup, 0x1103, bhav({toSims}));
    code.addObjectType(kReceiverGroup, typed(0x51515153, kPersonType));
    auto& first = world.create(kReceiverGroup, typed(0x51515153, kPersonType));
    auto& second = world.create(kReceiverGroup, typed(0x51515153, kPersonType));
    first.data[0x1D] = second.data[0x1D] = 3;
    CHECK(vm.run(sim, kObjectGroup, 0x1103).outcome == Outcome::True && sim.thread.temps[2] == second.id);
    world.orderList({static_cast<std::uint32_t>(second.id), static_cast<std::uint32_t>(first.id)});
    CHECK(vm.run(sim, kObjectGroup, 0x1103).outcome == Outcome::True && sim.thread.temps[2] == first.id);
    functions[0x24].action = 0x1FFF;
    code.addFunctions(kReceiverGroup, functions);
    sim.thread.temps = {};
    CHECK(vm.run(sim, kObjectGroup, 0x1101).outcome == Outcome::True && sim.thread.temps[2] == 0 && !sim.failedRun);
}

// Message filters 3 and 4: the receivers indoors and the ones outdoors.
void messageCanGoIndoorsOrOutdoors() {
    constexpr std::uint32_t kReceiverGroup = 0x7F000003;
    using namespace ts2::sim;
    MemoryCodeSource code;
    for (const std::uint8_t where : {std::uint8_t{3}, std::uint8_t{4}}) {
        Instruction in = primitiveCall(0x0077, T, F);
        in.operands = {where, 0, 0, 7, 0, 0, 0, 0, 1, owner::kLiteral, 0, 0, owner::kLiteral, 0, 0, owner::kLiteral};
        code.add(kObjectGroup, static_cast<std::uint16_t>(0x1100 + where), bhav({in}));
    }
    code.add(kReceiverGroup, 0x1001, bhav({expr(owner::kTemp, 0, op::kAdd, owner::kStackObjectId, 0, T, E)}));
    std::vector<ts2::objf::Function> functions(0x25);
    functions[0x24].action = 0x1001;
    code.addFunctions(kReceiverGroup, functions);
    code.addObjectType(kReceiverGroup, typed(kChairGuid));
    World world;
    world.setRooms(RoomMap(squareRoom(false)));
    auto& sim = world.create(kObjectGroup, typed(0x51515151, kPersonType));
    auto& inside = world.create(kReceiverGroup, typed(kChairGuid));
    auto& outside = world.create(kReceiverGroup, typed(kChairGuid));
    inside.tile = Tile{2, 2, 1};
    outside.tile = Tile{4, 4, 1};
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, kObjectGroup, 0x1103).outcome == Outcome::True && sim.thread.temps[0] == inside.id);
    sim.thread.temps = {};
    CHECK(vm.run(sim, kObjectGroup, 0x1104).outcome == Outcome::True && sim.thread.temps[0] == outside.id);
}

void objectHidingLeavesOutWhatIsUnderCover() {
    using namespace ts2::sim;
    World world;
    world.setWeatherRegions(RoomMap(squareRoom(false)));
    auto& chair = world.create(kObjectGroup, typed(kChairGuid));
    const auto put = [](SimObject& object, int x, int y) {
        object.x = x * 65536 + 32768;
        object.y = y * 65536 + 32768;
        object.level = 1;
    };
    put(chair, 2, 2);
    CHECK(!hiddenUnderCover(world, chair, 1));
    int quarter = 3;
    int floorX = 2, floorY = 2;
    world.setFloorPattern([&](int level, int x, int y, int q) {
        return std::optional(static_cast<std::uint16_t>(level == 1 && x == floorX && y == floorY && q == quarter ? 5 : 0));
    });
    CHECK(hiddenUnderCover(world, chair, 1) && hiddenUnderCover(world, chair, 2));
    CHECK(!hiddenUnderCover(world, chair, 0));
    chair.data[0x3B] = 8;
    CHECK(!hiddenUnderCover(world, chair, 1));
    chair.data[0x3B] = 0;
    for (const std::int16_t flags : {std::int16_t{1}, std::int16_t{2}}) {
        chair.data[0x62] = flags;
        CHECK(!hiddenUnderCover(world, chair, 1));
    }
    chair.data[0x62] = 4;
    CHECK(hiddenUnderCover(world, chair, 1));
    put(chair, 1, 2);
    floorX = 1;
    CHECK(!hiddenUnderCover(world, chair, 1));
    floorX = 2;
    floorY = 1;
    CHECK(hiddenUnderCover(world, chair, 1));
    floorY = 2;
    put(chair, 4, 4);
    CHECK(!hiddenUnderCover(world, chair, 1));
    for (const std::uint16_t type : {std::uint16_t{2}, std::uint16_t{8}, std::uint16_t{9}, std::uint16_t{10}, std::uint16_t{11}, std::uint16_t{12}}) {
        auto& kept = world.create(kObjectGroup, typed(kChairGuid, type));
        put(kept, 2, 2);
        CHECK(!hiddenUnderCover(world, kept, 1));
    }
}

// Find Best Object for Function: of the objects serving the function (their OBJf entry), the one
// whose rating, halved every 5 tiles away, is highest and whose check tree passes becomes the stack
// object. The room flags narrow the search.
void findBestObjectPicksTheBestRatedNearest() {
    constexpr std::uint32_t kPickyGroup = 0x7F000003;
    constexpr std::uint16_t kSit = 0x1A;  // the OBJf entry for "sit", rated by object data 0x1A
    auto find = [](std::uint8_t flags) {
        Instruction in;
        in.opcode = 0x000E;
        in.trueTarget = T;
        in.falseTarget = F;
        in.operands[0] = 0x08;  // sit
        in.operands[2] = flags;
        return in;
    };
    std::vector<ts2::objf::Function> sits(0x1B);
    sits[kSit].action = 0x1001;
    std::vector<ts2::objf::Function> pickySits = sits;
    pickySits[kSit].check = 0x1000;

    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({find(0)}));
    code.add(kObjectGroup, 0x1001, bhav({find(0x04)}));
    code.add(kObjectGroup, 0x1002, bhav({find(0x14)}));
    code.add(kPickyGroup, 0x1000, bhav({expr(owner::kLiteral, 0, op::kEquals, owner::kLiteral, 1, T, F)}));  // fails
    code.addObjectType(kObjectGroup, typed(kChairGuid));
    code.addObjectType(kPickyGroup, typed(0x0C0C0C0C));
    code.addFunctions(kObjectGroup, sits);
    code.addFunctions(kPickyGroup, pickySits);

    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto place = [](ts2::sim::SimObject& o, int x, int y, std::int16_t rating, std::int16_t room) {
        o.x = x * 65536;
        o.y = y * 65536;
        o.data[0x1A] = rating;
        o.data[0x1D] = room;
    };
    place(sim, 0, 0, 0, 1);
    auto& farGood = world.create(kObjectGroup, typed(kChairGuid));
    place(farGood, 10, 0, 100, 1);  // 100 / 3 = 33.3
    auto& nearPlain = world.create(kObjectGroup, typed(kChairGuid));
    place(nearPlain, 0, 0, 40, 2);  // 40, but in another room
    auto& unrated = world.create(kObjectGroup, typed(kChairGuid));
    place(unrated, 1, 0, 0, 1);
    auto& picky = world.create(kPickyGroup, typed(0x0C0C0C0C));
    place(picky, 1, 0, 100, 1);  // the best, but its check tree fails
    Vm vm(code, {}, &world);

    ThreadState& t = sim.thread;
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True && t.stackObjectId == nearPlain.id);
    CHECK(vm.run(sim, kObjectGroup, 0x1001).outcome == Outcome::True && t.stackObjectId == farGood.id);
    CHECK(sim.data[0x42] == 100);  // the function score of the last object rated
    ts2::sim::WallTiles wall;
    wall.add(0, 5, 0, 5, 3);
    world.setSightWalls(wall);
    CHECK(vm.run(sim, kObjectGroup, 0x1001).outcome == Outcome::True && t.stackObjectId == farGood.id);
    CHECK(vm.run(sim, kObjectGroup, 0x1002).outcome == Outcome::False);
    world.setSightWalls({});
    CHECK(vm.run(sim, kObjectGroup, 0x1002).outcome == Outcome::True && t.stackObjectId == farGood.id);
    farGood.data[0x08] = 0x20;
    CHECK(vm.run(sim, kObjectGroup, 0x1001).outcome == Outcome::False);
    farGood.data[0x08] = 0x200;
    CHECK(vm.run(sim, kObjectGroup, 0x1001).outcome == Outcome::False);
    farGood.data[0x08] = 0;
    ts2::fcns::Tunings slowFall;
    slowFall.values.push_back({"functional half value distance", 50.0f});
    code.setTunings(slowFall);
    Vm tuned(code, {}, &world);
    CHECK(tuned.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True && t.stackObjectId == farGood.id);

    sim.personData[0x1F] = 1;
    auto& foe = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    foe.personData[0x1F] = 2;
    place(foe, 0, 0, 0, 2);
    auto furious = std::make_shared<ts2::sim::InventoryToken>();
    furious->guid = 0xCF505AB0;
    furious->properties = {2, 0, 100};
    world.inventory(ts2::sim::InventoryKind::Neighbor, 1)->singular.push_back(furious);
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True && t.stackObjectId == farGood.id);

    // Nothing serves a function no object has.
    sits[kSit] = {};
    code.addFunctions(kObjectGroup, sits);
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::False);
}

void findBestObjectWeighsOwnership(bool shippedBias) {
    Instruction find;
    find.opcode = 0x000E;
    find.trueTarget = T;
    find.falseTarget = F;
    find.operands[0] = 0x08;
    std::vector<ts2::objf::Function> sits(0x1B);
    sits[0x1A].action = 0x1001;
    MemoryCodeSource code;
    if (shippedBias) {
        ts2::fcns::Tunings tunings;
        tunings.values.push_back({"autonomy ownership bias", 0.0f});
        code.setTunings(tunings);
    }
    auto chair = typed(kChairGuid);
    chair.fields[0x19] = 1;
    code.add(kObjectGroup, 0x1000, bhav({find}));
    code.addObjectType(kObjectGroup, chair);
    code.addFunctions(kObjectGroup, sits);
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    sim.x = sim.y = 0;
    sim.personData[0x1F] = 3;
    const auto place = [&](int x) -> ts2::sim::SimObject& {
        auto& o = world.create(kObjectGroup, chair);
        o.x = x;
        o.y = 0;
        o.data[0x1A] = 100;
        return o;
    };
    const auto& near = place(65536);
    const auto& mine = place(65536 * 5 / 4);
    world.relationship(mine.id, 3) = {0, 1};
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True && sim.thread.stackObjectId == (shippedBias ? near.id : mine.id));
}

void findBestObjectAsksForRoomsOnlyWithACandidate() {
    std::vector<ts2::objf::Function> sits(0x1B);
    sits[0x1A].action = 0x1001;
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(kChairGuid));
    code.addFunctions(kObjectGroup, sits);
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    for (int i = 0; i < 2; ++i) {
        auto& chair = world.create(kObjectGroup, typed(kChairGuid));
        chair.data[0x1A] = 50;
        chair.data[0x1D] = 1;
    }
    std::array<std::uint8_t, 16> operands{};
    operands[0] = 0x08;
    const std::array<std::int16_t, 8> temps{};
    int asked = 0;
    const ts2::sim::FunctionSearch search{world, code, sim, operands, temps, sim, {}, 5, 10, [&] {
        ++asked;
        return std::set<std::int16_t>{2};
    }};
    CHECK(!ts2::sim::findBestObjectForFunction(search) && asked == 1);
    code.addFunctions(kObjectGroup, {});
    CHECK(!ts2::sim::findBestObjectForFunction(search) && asked == 1);
}

void portalChecksLeaveTheSimsTemps() {
    constexpr std::uint32_t kPortalGuid = 0x50FA0011, kPortalGroup = 0x7F000014;
    Instruction find;
    find.opcode = 0x000E;
    find.trueTarget = T;
    find.falseTarget = F;
    find.operands[0] = 0x08;
    std::vector<ts2::objf::Function> sits(0x1B), portals(16);
    sits[0x1A].action = 0x1001;
    portals[15].action = 0x1002;
    portals[15].check = 0x1001;
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({find}));
    code.add(kPortalGroup, 0x1001, bhav({expr(owner::kTemp, 3, op::kAssign, owner::kLiteral, 9, T, E)}));
    code.addObjectType(kObjectGroup, typed(kChairGuid));
    code.addFunctions(kObjectGroup, sits);
    ts2::slot::Entry slot;
    slot.type = ts2::slot::kRoutingSlot;
    code.addObjectType(kPortalGroup, typed(kPortalGuid, 4), {slot});
    code.addFunctions(kPortalGroup, portals);
    ts2::sim::World world;
    world.setRooms(ts2::sim::RoomMap(squareRoom(false)));
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& chair = world.create(kObjectGroup, typed(kChairGuid));
    chair.data[0x1A] = 50;
    auto& inside = world.create(kPortalGroup, typed(kPortalGuid, 4));
    auto& yard = world.create(kPortalGroup, typed(kPortalGuid, 4));
    ts2::sim::snapTo(world, inside, ts2::sim::SnapTarget{2 << 16, 2 << 16, 1, std::nullopt});
    ts2::sim::snapTo(world, yard, ts2::sim::SnapTarget{5 << 16, 5 << 16, 1, std::nullopt});
    inside.data[0x16] = 0x04;
    inside.data[0x5A] = yard.id;
    inside.data[0x5B] = static_cast<std::int16_t>(kPortalGuid & 0xFFFF);
    inside.data[0x5C] = static_cast<std::int16_t>(kPortalGuid >> 16);
    sim.data[0x1D] = inside.data[0x1D] = 5;
    chair.data[0x1D] = 0;
    sim.thread.temps[3] = 4;
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True && sim.thread.stackObjectId == chair.id && sim.thread.temps[3] == 4);
    code.add(kPortalGroup, 0x1001, bhav({expr(owner::kTemp, 3, op::kAssign, owner::kLiteral, 9, F, E)}));
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::False && sim.thread.temps[3] == 4);
}

void petsNoticeWhatDrawsThemMost() {
    constexpr std::uint16_t kAwareness = 0x2A;
    Instruction find;
    find.opcode = 0x000E;
    find.trueTarget = T;
    find.falseTarget = F;
    find.operands[0] = 0x17;
    std::vector<ts2::objf::Function> functions(0x36);
    functions[kAwareness].check = 0x1001;
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({find}));
    code.add(kObjectGroup, 0x1001, bhav({expr(owner::kStackObjectData, 0x70, op::kAssign, owner::kStackObjectData, 0x1A, T, E)}));
    code.addObjectType(kObjectGroup, typed(kChairGuid));
    code.addFunctions(kObjectGroup, functions);
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& near = world.create(kObjectGroup, typed(kChairGuid));
    auto& loud = world.create(kObjectGroup, typed(kChairGuid));
    loud.x = 65536;
    near.data[0x1A] = 5;
    loud.data[0x1A] = 8;
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True && sim.thread.stackObjectId == near.id);
    sim.personData[0xBA] = 1;
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True && sim.thread.stackObjectId == loud.id);
    near.data[0x1A] = loud.data[0x1A] = 0;
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::False);
}

// A tree a Sim runs with Run Functional Tree puts the object in the Sim's use list, as an
// interaction does: its use count (object data 0x3E) is one more while the tree runs, and the frame
// runs on the object. The count goes back when the tree returns.
void runFunctionalTreePutsTheObjectInUse() {
    Instruction run;
    run.opcode = 0x0014;
    run.trueTarget = T;
    run.falseTarget = F;
    run.operands[0] = 8;  // sit
    std::vector<ts2::objf::Function> functions(0x1B);
    functions[0x1A].action = 0x1001;
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({run}));
    code.add(kObjectGroup, 0x1001, bhav({expr(owner::kStackObjectAttribute, 0, op::kAssign, owner::kStackObjectData, 0x3E, T, E)}));
    code.addObjectType(kObjectGroup, typed(kChairGuid));
    code.addFunctions(kObjectGroup, functions);
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& chair = world.create(kObjectGroup, typed(kChairGuid));
    chair.data[0x3E] = 0;
    Vm vm(code, {}, &world);
    sim.thread.stackObjectId = chair.id;
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True);
    CHECK(chair.attributes[0] == 1 && chair.data[0x3E] == 0);
}

// Run Functional Tree: calls the stack object's action tree for the function (its OBJf entry), with
// the object as stack object and its group's code. It is false when it has none.
void runFunctionalTreeCallsTheObjectsTree() {
    auto run = [](std::uint16_t function) {
        Instruction in;
        in.opcode = 0x0014;
        in.trueTarget = T;
        in.falseTarget = F;
        in.operands[0] = static_cast<std::uint8_t>(function);
        return in;
    };
    std::vector<ts2::objf::Function> functions(0x1B);
    functions[0x1A].action = 0x1001;  // sit
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({run(8)}));
    code.add(kObjectGroup, 0x1002, bhav({run(0)}));  // prepare food: the chair has none
    code.add(kObjectGroup, 0x1001, bhav({
        expr(owner::kStackObjectAttribute, 0, op::kAssign, owner::kLiteral, 9, T, E),
    }));
    code.addObjectType(kObjectGroup, typed(kChairGuid));
    code.addFunctions(kObjectGroup, functions);

    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& chair = world.create(kObjectGroup, typed(kChairGuid));
    std::ranges::fill(chair.attributes, std::int16_t{0});
    Vm vm(code, {}, &world);
    sim.thread.stackObjectId = chair.id;
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True && chair.attributes[0] == 9);
    sim.thread.stackObjectId = chair.id;
    CHECK(vm.run(sim, kObjectGroup, 0x1002).outcome == Outcome::False);

    // With byte 2 bit 0 the object becomes the running interaction's queue icon, picture 0.
    Instruction withIcon = run(8);
    withIcon.operands[2] = 0x01;
    code.add(kObjectGroup, 0x1003, bhav({withIcon}));
    sim.running = ts2::sim::QueuedInteraction{};
    sim.actionIconGuid = 0x1234;
    sim.actionIconIndex = 3;
    sim.thread.stackObjectId = chair.id;
    CHECK(vm.run(sim, kObjectGroup, 0x1003).outcome == Outcome::True);
    CHECK(sim.actionIconObject == chair.id && sim.actionIconGuid == 0 && sim.actionIconIndex == 0);

    // Without byte 2 bit 1 the tree's params are my temps: a stove's Cook reads the cook type in param 0.
    code.add(kObjectGroup, 0x1001, bhav({
        expr(owner::kStackObjectAttribute, 0, op::kAssign, owner::kParam, 0, T, E),
    }, 1));
    sim.thread.temps[0] = 6;
    sim.thread.stackObjectId = chair.id;
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True && chair.attributes[0] == 6);
}

// The pie menu: each interaction line the Sim's age allows whose check tree agrees, named from the
// table's pie-menu strings and ordered by what the check tree set in my data 0x68. A check tree
// adding action strings offers those lines instead of its own, and leaves the Sim's temps alone.
void pieMenuOffersWhatChecksAllow() {
    auto offer = [](std::uint16_t index, std::uint8_t flagsHigh, std::uint16_t next) {
        Instruction in;
        in.opcode = 0x0032;
        in.trueTarget = next;
        in.falseTarget = E;
        in.operands[3] = flagsHigh;
        in.operands[14] = static_cast<std::uint8_t>(index);
        return in;
    };
    MemoryCodeSource code;
    auto chairType = typed(kFridgeGuid);
    chairType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    ts2::ttab::InteractionTable table;
    table.interactions.resize(7);
    for (std::size_t i = 0; i < table.interactions.size(); ++i) {
        table.interactions[i].action = 0x1000;
        table.interactions[i].flags = 0x40;  // adults
        table.interactions[i].stringIndex = static_cast<std::uint32_t>(i);
    }
    table.interactions[1].test = 0x1010;
    table.interactions[2].flags = 0x10;  // children
    table.interactions[3].flags = 0x40 | 0x80;  // debug
    table.interactions[4].test = 0x1011;
    table.interactions[5].test = 0x1012;
    table.interactions[6].test = 0x1013;
    code.addInteractionTable(kObjectGroup, 0x80, table);
    code.addInteractionStrings(kObjectGroup, 0x80, {"Use", "Never", "Play", "Debug", "Sit", "", "Hidden"});
    code.addStrings(kObjectGroup, 0x12E, {"Red", "Blue"});
    code.add(kObjectGroup, 0x1010, bhav({expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 99, F, F)}));
    code.add(kObjectGroup, 0x1011, bhav({expr(owner::kMyData, 0x68, op::kAssign, owner::kLiteral, 5, 1, E),
                                         expr(owner::kMyData, 0x65, op::kAssign, owner::kLiteral, 2, T, E)}));
    code.add(kObjectGroup, 0x1012, bhav({expr(owner::kMyData, 0x65, op::kAssign, owner::kLiteral, 4, 1, E), offer(1, 0, 2),
                                         expr(owner::kMyData, 0x65, op::kAssign, owner::kLiteral, 0, 3, E), offer(2, 0x01, T)}));
    code.add(kObjectGroup, 0x1013, bhav({expr(owner::kMyData, 0x32, op::kAssign, owner::kLiteral, 1, T, E)}));

    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& chair = world.create(kObjectGroup, chairType);
    sim.personData[0x3A] = 30;
    sim.thread.temps[0] = 7;
    Vm vm(code, {}, &world);
    auto menu = ts2::sim::pieMenu(vm, code, sim, chair);
    CHECK(menu.problems.empty());
    CHECK(menu.choices.size() == 4);
    if (menu.choices.size() == 4) {
        CHECK(menu.choices[0].name == "Sit" && menu.choices[0].order == 5 && menu.choices[0].interaction == 4);
        // Data 0x65 as its check tree left it gives its icons, here the second one (the pie script's kIcon1).
        CHECK(menu.choices[0].iconFlags == 2 && !menu.choices[0].nested && menu.choices[1].iconFlags == 0);
        CHECK(menu.choices[1].name == "Use" && menu.choices[1].interaction == 0);
        // Line 1's check tree left 99 in temp 0 for the ones after it.
        CHECK(menu.choices[2].name == "Red" && menu.choices[2].interaction == 5 && menu.choices[2].params[1] == 99);
        CHECK(menu.choices[3].name == "Blue" && menu.choices[3].disabled == ts2::sim::OfferedAction::Disabled::Propagating);
    }
    CHECK(sim.thread.temps[0] == 7);
    CHECK(sim.actionString.empty());

    // Debug lines alone, named as any other line, on a shift-click with testing cheats.
    menu = ts2::sim::pieMenu(vm, code, sim, chair, {.debug = true});
    // The game's own "Force Error" comes last, with its global tree and an id no table line has.
    CHECK(menu.choices.size() == 2 && menu.choices[0].name == "Debug" && menu.choices[1].name == "Force Error");
    if (menu.choices.size() == 2) {
        const auto forced = ts2::sim::queuedChoice(code, world, chair, menu.choices[1]);
        CHECK(forced && forced->action == 0x02DA && forced->index == 0xFFFE && forced->object == chair.id);
        CHECK(ts2::sim::runsAtOnce(code, chair, menu.choices[1]) && !ts2::sim::runsAtOnce(code, chair, menu.choices[0]));
    }

    auto& other = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    other.personData[0x3A] = 30;
    auto otherType = typed(kChairGuid);
    otherType.fields[ts2::objd::field::kInteractionTableId] = 0x81;
    auto& game = world.create(kObjectGroup, otherType);
    ts2::ttab::InteractionTable games;
    games.interactions.resize(2);
    for (std::size_t i = 0; i < games.interactions.size(); ++i) {
        games.interactions[i].action = static_cast<std::uint16_t>(0x1001 + i);
        games.interactions[i].flags = 0x40;
        games.interactions[i].stringIndex = static_cast<std::uint32_t>(i);
    }
    games.interactions[0].flags |= 0x2;
    games.interactions[0].joiningIndex = 1;
    games.interactions[1].test = 0x1014;
    code.addInteractionTable(kObjectGroup, 0x81, games);
    code.addInteractionStrings(kObjectGroup, 0x81, {"Play", "Join"});
    code.add(kObjectGroup, 0x1014, bhav({expr(owner::kParam, 1, op::kEquals, owner::kLiteral, 1, 1, F),
                                         expr(owner::kMyData, 0x68, op::kAssign, owner::kParam, 2, T, E)}, 4));
    const auto personTable = [&](std::uint16_t id) {
        auto type = typed(0x51515151, ts2::sim::kPersonType);
        type.fields[ts2::objd::field::kInteractionTableId] = id;
        return type;
    };
    auto& friendly = world.create(kObjectGroup, personTable(0x82));
    friendly.personData[0x3A] = 30;
    code.addInteractionTable(kObjectGroup, 0x82, ts2::ttab::InteractionTable{});
    const auto play = [&](ts2::sim::SimObject& who) {
        ts2::sim::QueuedInteraction playing;
        playing.object = game.id;
        playing.group = kObjectGroup;
        playing.index = 0;
        playing.action = 0x1001;
        who.running = playing;
    };
    CHECK(ts2::sim::pieMenu(vm, code, sim, friendly).choices.empty());
    play(friendly);
    menu = ts2::sim::pieMenu(vm, code, sim, friendly);
    CHECK(menu.choices.size() == 1 && menu.choices[0].name == "Join" && menu.choices[0].joined && menu.choices[0].order == friendly.id);
    if (menu.choices.size() == 1 && menu.choices[0].joined) {
        CHECK(menu.choices[0].joined->sim == sim.id && menu.choices[0].joined->object == game.id);
        const auto joins = ts2::sim::queuedChoice(code, world, game, menu.choices[0]);
        CHECK(joins && joins->joining && joins->object == game.id && joins->index == 1 && joins->action == 0x1002);
    }
    friendly.running.reset();
    play(sim);
    menu = ts2::sim::pieMenu(vm, code, sim, friendly);
    CHECK(menu.choices.size() == 1 && menu.choices[0].joined && menu.choices[0].joined->sim == friendly.id && menu.choices[0].order == 0);
    CHECK(ts2::sim::pieMenu(vm, code, friendly, friendly).choices.empty());
    CHECK(ts2::sim::pieMenu(vm, code, sim, other).choices.empty());
    sim.running.reset();

    // Children see the children's line. Nothing is offered by an object with its interactions off.
    sim.personData[0x3A] = 10;
    menu = ts2::sim::pieMenu(vm, code, sim, chair, {.firstOnly = true});
    CHECK(menu.choices.size() == 1 && menu.choices[0].name == "Play");
    chair.data[0x57] = 1;
    CHECK(ts2::sim::pieMenu(vm, code, sim, chair).choices.empty());
}

// The cheat window's commands as the game's cheat system runs them: names without case, boolProp with
// true, on, false or off, help listing the commands not hidden, and "Unknown command" for any other.
void cheatWindowRunsTheGamesCommands() {
    using ts2::sim::CheatResult;
    using ts2::sim::runCheat;
    ts2::sim::CheatProperties properties;
    CHECK(!properties.testingCheats());
    auto result = runCheat(properties, nullptr, "boolProp testingCheatsEnabled true");
    CHECK(result.ok && result.output.empty() && properties.testingCheats());
    result = runCheat(properties, nullptr, "BOOLPROP testingcheatsenabled false");
    CHECK(result.ok && !properties.testingCheats());
    CHECK(runCheat(properties, nullptr, "boolProp testingCheatsEnabled on").ok && properties.testingCheats());
    CHECK(runCheat(properties, nullptr, "boolProp testingCheatsEnabled off").ok && !properties.testingCheats());
    // A value boolProp doesn't take changes nothing.
    properties.set("testingCheatsEnabled", true);
    CHECK(!runCheat(properties, nullptr, "boolProp testingCheatsEnabled maybe").ok && properties.testingCheats());
    CHECK(!runCheat(properties, nullptr, "boolProp testingCheatsEnabled").ok);
    const std::vector<std::string> help{
        "TSCheatSystem: addNeighborToFamilyCheat: Usage:  addNeighborToFamilyCheat <on|off>",
        "TSCheatSystem: AgeSimsCheat        : Usage:  AgeSimsCheat <on|off>",
        "TSCheatSystem: aging               : [on|off] - Turns aging on or off",
        "TSCheatSystem: aspirationLevel     : Sets the aspiration level of the selected sim [0-5].",
        "TSCheatSystem: aspirationPoints    : [num] give the selected sim some extra aspiration reward points.",
        "TSCheatSystem: bloom               : [R G B X] Changes color of screen visual. RGB is color [0,1], and X is the bloom amount [0,1]. Must use 'boolProp enablePostProcessing true' first.",
        "TSCheatSystem: bugJarTimeDecay     : [on|off] - toggle if bugs in jar can live forever or not",
        "TSCheatSystem: changeLotClassification: [low | middle | high ]",
        "TSCheatSystem: changeLotZoning     : [residential | community | greek | dorm | secretsociety | secretvacationlot | hotel | secrethobbylot | apartmentbase | apartmentsublot | secretwitchlot ] changes the zoning type of the lot.",
        "TSCheatSystem: clearLotClassValue  : [clears lotclass value and override flag ]",
        "TSCheatSystem: deleteAllAwnings    : Remove all awnings",
        "TSCheatSystem: deleteAllFences     : Remove all fences",
        "TSCheatSystem: deleteAllHalfwalls  : Remove all half walls that can be deleted",
        "TSCheatSystem: deleteAllObjects    : [arg] doors/windows/stairs",
        "TSCheatSystem: deleteAllWalls      : Remove all walls that can be deleted",
        "TSCheatSystem: disablePuppyKittenAging: [on|off] - turns the disabling of puppy/kitten aging on or off",
        "TSCheatSystem: expand              : Expands or contracts the output portion of the cheat console.",
        "TSCheatSystem: faceBlendLimits     : [-on|-off] turns on / off facial blending limits",
        "TSCheatSystem: familyFunds         : Use 'familyFunds [familyName][value]' to set the amount of funds.  Use 'familyFunds [familyName] [+/-][value]' to add/subtract from current funds.",
        "TSCheatSystem: filmGrain           : [X] X is the film grain value [0,1]. Must use 'boolProp enablePostProcessing true' first.",
        "TSCheatSystem: forcetwins          : Force the selected pregnant sim to have twins.",
        "TSCheatSystem: help                : [wildcard] [-all]  Logs this help output.",
        "TSCheatSystem: individualRoofSlopeAngle: Slope Angle in Degrees [15 - 75] (45 is default)",
        "TSCheatSystem: letterBox           : [X] letterbox the screen (add black borders on top and bottom). X is the letterbox value [0,0.4]. Must use 'boolProp enablePostProcessing true' first.",
        "TSCheatSystem: lockAspiration      : lockAspiration [on/off]: Locks/Unlocks the aspiration score of sims on the lot.",
        "TSCheatSystem: maxMotives          : Sets all the motives to maximum for all sims on the lot",
        "TSCheatSystem: modifyNeighborhoodTerrain: [on/off] toggle neighborhood terrain modification. Use cursor to select terrain, 'p'/'['/']'/'\\' to smooth, raise, lower, and level terrain respectively.",
        "TSCheatSystem: motiveDecay         : motiveDecay [on/off]: Turns motive decay on/off for all sims on the lot ",
        "TSCheatSystem: moveObjects         : [on|off] Allows user to move objects that are normally unmoveable.",
        "TSCheatSystem: PlumbBobToggle      : Toggle the showing of plumbBob",
        "TSCheatSystem: roofSlopeAngle      : Slope Angle in Degrees [15 - 75] (45 is default)",
        "TSCheatSystem: setHighestAllowedLevel: [level] Sets the highest allowed level",
        "TSCheatSystem: setHour             : [0-23] sets the hour of the day",
        "TSCheatSystem: setLotLightingFile  : [filename.txt] or [clear] override some of the parameters present in the lighting.txt file with filename.txt file present in lights folder, clear clears if any file is present",
        "TSCheatSystem: setQuarterTilePlacement: args: [on | off] Turns quarter tile placement on/off.",
        "TSCheatSystem: showHeadlines       : [on|off] - Shows/Hides all thought bubbles, speech ballons etc",
        "TSCheatSystem: slowMotion          : [0-8] slows the animation timer (0=normal speed)",
        "TSCheatSystem: stretchSkeleton     : [factor] stretches skeleton of the selected Sim - factor=1.0 indicates no stretch (factor<1.0 makes shorter, factor>1.0 makes taller.",
        "TSCheatSystem: terrainType         : Changes terrain type (Temperate/Desert/Dirt/Concrete)",
        "TSCheatSystem: unlockCareerRewards : Unlocks all career reward objects for the selected sim.",
        "TSCheatSystem: vignette            : [centerX centerY X] Blur rendering from specified center (upper left is 0,0, lower right is 1,1).  X is the amoung of blurring [0,1]. Must use 'boolProp enablePostProcessing true' first.",
        "TSCheatSystem: vsync               : [on|off] Enables/disables vertical sync - can improve performance, but will sometimes cause visual artifacts if off"};
    result = runCheat(properties, nullptr, "help");
    CHECK(result.ok && result.output == help);
    const std::vector<std::string> unknown{"Unknown command"};
    result = runCheat(properties, nullptr, "rosebud");
    CHECK(!result.ok && result.output == unknown);
    CHECK(runCheat(properties, nullptr, "Expand").window == CheatResult::Window::Expand);
    CHECK(runCheat(properties, nullptr, "hide").window == CheatResult::Window::Hide);
    CHECK(runCheat(properties, nullptr, "   ").ok);
    CHECK(!runCheat(properties, nullptr, std::string(5000, 'a')).ok);
}

void helpTakesANamePattern() {
    using ts2::sim::runCheat;
    using Lines = std::vector<std::string>;
    ts2::sim::CheatProperties properties;
    const auto help = [&](const std::string& words) { return runCheat(properties, nullptr, "help " + words); };
    CHECK((help("MOVE*").output == Lines{"TSCheatSystem: moveObjects         : [on|off] Allows user to move objects that are normally unmoveable."}));
    CHECK((help("?ging").output == Lines{"TSCheatSystem: aging               : [on|off] - Turns aging on or off"}));
    CHECK(help("delete*all*s").output.size() == 5);
    for (const char* nothing : {"move", "motherLode", "aging?", "perf*"}) {
        CHECK(help(nothing).ok && help(nothing).output.empty());
    }
    CHECK(!help("a b").ok && !help("-all move*").ok);
    const auto full = help("help").output;
    CHECK(full.size() == 5 && full[0] == "TSCheatSystem: help                : help [<nameOrPattern:string>]" && full[3] == "   -all");
    CHECK(help("h*lp -all").output == full && help("-all").output.size() == help("").output.size() + 4);
    CHECK((help("help -all -html").output == Lines{"TSCheatSystem: help                : no description"}));
    CHECK(help(std::string(500, '*') + "q").output.empty());
}

void silentCheatsSayNothing() {
    using ts2::sim::runCheat;
    ts2::sim::CheatProperties properties;
    properties.gameVersion = "NeoTS2 v1";
    CHECK((runCheat(properties, nullptr, "gameversion").output == std::vector<std::string>{"GameVersion: NeoTS2 v1"}));
    for (const char* name : {"perfLog all on", "METRICSREPORT", "PITextCvt", "argSpecTest"}) {
        const auto result = runCheat(properties, nullptr, name);
        CHECK(result.ok && result.output.empty() && result.unknown.empty());
    }
    CHECK(ts2::sim::typedLine("move_objects_ on_off") == "moveobjects on_off" && ts2::sim::typedLine("mother_lode") == "motherlode");
    CHECK(ts2::sim::typedLine("_kaching_") == "kaching" && ts2::sim::typedLine(" a_b") == " a_b" && ts2::sim::typedLine("").empty());
    CHECK(runCheat(properties, nullptr, "setHighestAllowedLevel 7").ok && properties.highestLevel == 7);
    CHECK(runCheat(properties, nullptr, "setHighestAllowedLevel 99").ok && properties.highestLevel == ts2::content::kHighestAllowedLevel);
    CHECK(!runCheat(properties, nullptr, "setHighestAllowedLevel").ok && properties.highestLevel == ts2::content::kHighestAllowedLevel);
    CHECK(runCheat(properties, nullptr, "setHighestAllowedLevel 2").ok && properties.highestLevel == ts2::content::kHighestOpenedLevel);
}

void runTakesAFileOfCheats() {
    using ts2::sim::runCheat;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "neots2-run-cheats-test";
    fs::remove_all(root);
    fs::create_directories(root);
    const auto write = [&](const char* name, const std::string& text) { std::ofstream(root / name, std::ios::binary) << text; };
    const auto line = [&](const char* name) { return "run \"" + (root / name).string() + "\""; };
    write("good.cheat", "kaChing\nrun inner.cheat\nmove_objects on\nroofSlopeAngle 30\nhelp aging\nhistory -file x\n#< open");
    write("inner.cheat", "kaChing\nterrainType Desert\nexpand");
    write("bad.cheat", "kaChing\nsetHour noon\nkaChing");
    write("away.cheat", line("inner.cheat"));
    ts2::sim::CheatProperties properties;
    ts2::sim::World world;
    std::array<std::int16_t, 256> globals{};
    ts2::sim::setFunds(globals, 0);
    ts2::sim::CheatLot lot{world, globals};
    auto result = runCheat(properties, &lot, line("good.cheat"));
    CHECK(result.ok && ts2::sim::funds(globals) == 2000 && properties.script.isTyped() && properties.script.openComments == 0);
    CHECK(result.lines.size() == 2 && result.lines[0].window == ts2::sim::CheatResult::Window::Expand && result.lines[1].request && result.lines[1].request->number == 30);
    CHECK(result.reported && result.output.size() == 3 && result.output[0].find("move_objects") != std::string::npos);
    result = runCheat(properties, &lot, line("bad.cheat"));
    CHECK(!result.ok && ts2::sim::funds(globals) == 3000 && (result.output == std::vector<std::string>{"bad.cheat line 2 has an error"}));
    CHECK(!runCheat(properties, &lot, line("away.cheat")).ok && ts2::sim::funds(globals) == 3000);
    result = runCheat(properties, &lot, line("gone.cheat"));
    CHECK(!result.ok && result.output.size() == 1);
    CHECK(runCheat(properties, &lot, "run").ok && runCheat(properties, &lot, "run a b").ok);
    write("loop.cheat", "run loop.cheat");
    CHECK(!runCheat(properties, &lot, line("loop.cheat")).ok && properties.script.nesting == 0);
    fs::remove_all(root);
}

void cheatHistoryKeepsToItsOwnFiles() {
    using ts2::sim::historyFile;
    using ts2::sim::readHistory;
    using ts2::sim::runCheat;
    namespace fs = std::filesystem;
    ts2::sim::CheatProperties properties;
    auto asked = runCheat(properties, nullptr, "history -max 5 -file mine").history;
    CHECK(asked && asked->most == 5u && asked->file == "mine");
    asked = runCheat(properties, nullptr, "history -max 0-1").history;
    CHECK(asked && asked->most == 1000u && !asked->file);
    CHECK(runCheat(properties, nullptr, "history").ok && !runCheat(properties, nullptr, "history").history && runCheat(properties, nullptr, "history -dos").ok);
    for (const char* bad : {"history mine", "history -file", "history -file a b", "history -max x", "history -other"}) {
        CHECK(!runCheat(properties, nullptr, bad).ok);
    }
    CHECK(runCheat(properties, nullptr, "alias keep \"history -file mine\"").ok && !runCheat(properties, nullptr, "keep").ok);

    const fs::path root = fs::temp_directory_path() / "neots2-cheat-history-test";
    fs::remove_all(root);
    for (const char* bad : {"", "..", "../a", "a/b", "a\\b", "C:a", ".hidden", "nul", "COM1.log", "con .x"}) {
        CHECK(!historyFile(root, bad));
    }
    CHECK(!historyFile({}, "mine") && historyFile(root, "Mine.TXT") == root / "Mine.TXT" && historyFile(root, "mine.cheat") == root / "mine.cheat.txt");
    const fs::path file = *historyFile(root, "mine");
    const std::vector<std::string> lines{"kaching", "help move*"};
    CHECK(readHistory(file) && readHistory(file)->empty());
    CHECK(ts2::sim::writeHistory(file, lines) && readHistory(file) == lines);
    CHECK(ts2::sim::writeHistory(file, {}) && readHistory(file)->empty());
    std::ofstream(file) << "my own notes";
    CHECK(!readHistory(file) && !ts2::sim::writeHistory(file, lines) && fs::file_size(file) == 12);
    fs::remove_all(root);
}

void cheatValuesAreSums() {
    using ts2::sim::cheatNumber;
    using ts2::sim::cheatSwitch;
    using ts2::sim::cheatWholeNumber;
    CHECK(cheatSwitch("1") == true && cheatSwitch("0") == false && cheatSwitch("2-2") == false && cheatSwitch("-0.5") == true);
    CHECK(cheatSwitch("tr") == true && cheatSwitch("o") == false && !cheatSwitch("True") && !cheatSwitch("ON") && !cheatSwitch("trues") && !cheatSwitch(""));
    CHECK(cheatNumber("1 + 2 * 3") == 7.0f && cheatNumber("(1+2)*3") == 9.0f && cheatNumber("7 % 4 - --1") == 2.0f && cheatNumber(".5e1") == 5.0f);
    CHECK(cheatNumber("2 > 1 ? 5 : 6") == 5.0f && cheatNumber("not 1 or 3 != 3 or 2 <= 2") == 1.0f && cheatNumber("1 = 1 and off") == 0.0f);
    CHECK(cheatNumber("sqrt(9)") == 3.0f && cheatNumber("pow(2, 3)") == 8.0f && cheatNumber("floor(pi)") == 3.0f);
    CHECK(!cheatNumber("1/0") && !cheatNumber("1 2") && !cheatNumber("(1") && !cheatNumber("1,2") && !cheatNumber("1 == 1") && !cheatNumber("sqrt(0-1)"));
    CHECK(!cheatNumber("noon") && !cheatNumber("nan") && !cheatNumber("0x10") && !cheatNumber("rnd(1, 2)"));
    CHECK(!cheatNumber(std::string(100'000, '(')) && !cheatNumber(std::string(100'000, '-')));
    CHECK(cheatWholeNumber("7.5") == 8 && cheatWholeNumber("6.5") == 6 && cheatWholeNumber("7.6") == 8 && cheatWholeNumber("1e30") == INT_MAX);
}

void cheatLinesHoldTheScriptLanguage() {
    using ts2::sim::runCheat;
    using Value = ts2::sim::CheatProperties::Value;
    ts2::sim::CheatProperties properties;
    const auto run = [&](const std::string& line) { return runCheat(properties, nullptr, line).ok; };
    CHECK(run("boolProp testingCheatsEnabled 1 # on") && properties.testingCheats());
    CHECK(run("boolProp \"testingCheatsEnabled\" (1 - 1)") && !properties.testingCheats());
    for (const char* bad : {"boolProp testingCheatsEnabled \"1", "boolProp testingCheatsEnabled (1", "boolProp testingCheatsEnabled 1)", "boolProp testingCheatsEnabled 1 -",
                            "boolProp testingCheatsEnabled 1 1", "boolProp -a testingCheatsEnabled 1"}) {
        CHECK(!run(bad) && !properties.testingCheats());
    }
    CHECK(run("intProp visitors 7.6") && properties.value("Visitors") == Value(std::uint32_t{7}));
    CHECK(run("sintProp low 0-2.5") && properties.value("low") == Value(std::int32_t{-2}));
    CHECK(run("floatProp some 2.5") && properties.value("some") == Value(2.5f) && !properties.get("some"));

    CHECK(run("alias tc \"boolProp testingCheatsEnabled\" \"Testing\"") && run("TC on") && properties.testingCheats());
    CHECK(run("alias bye hide *hidden") && runCheat(properties, nullptr, "bye").window == ts2::sim::CheatResult::Window::Hide);
    CHECK(run("alias loop loop") && !run("loop") && !run("alias alone"));
    const auto help = runCheat(properties, nullptr, "help").output;
    CHECK(std::ranges::find(help, "TSCheatSystem: tc                  : Testing") != help.end());
    CHECK(std::ranges::none_of(help, [](const std::string& line) { return line.find("hidden") != std::string::npos; }));

    CHECK(run("set name testingCheatsEnabled") && run("set value 1+1") && run("boolProp ${name} $value-2") == false);
    CHECK(run("boolProp ${name} ($value-2)") && !properties.testingCheats());
    CHECK(run("seti value 3.4") && properties.script.variables.at("value") == "3" && run("setb value 5") && properties.script.variables.at("value") == "1");
    CHECK(run("set price 5$$") && properties.script.variables.at("price") == "5$" && !run("set a $missing") && !run("set a ${value") && !run("set a $"));

    CHECK(run("if (intProp(visitors) = 7 and varExists(value))") && run("tc on") && run("else") && run("tc off") && run("endif"));
    CHECK(properties.testingCheats());
    CHECK(run("if 0") && run("if nonsense") && run("tc off") && run("endif") && run("elseif 1") && run("intProp visitors 1") && run("else") && run("tc off") && run("endif"));
    CHECK(properties.testingCheats() && properties.value("visitors") == Value(std::uint32_t{1}));
    CHECK(!run("endif") && !run("else") && !run("if boolProp(neverSet)"));
    CHECK(run("#< a comment") && run("tc off") && run("ends #> hide") && properties.testingCheats() && !run("#>"));
}

void startupCheatFilesRun() {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "neots2-startup-cheats-test";
    fs::remove_all(root);
    const fs::path config = root / "Config";
    fs::create_directories(config / "more");
    const auto write = [](const fs::path& file, const std::string& text) { std::ofstream(file, std::ios::binary) << text; };
    const auto isOn = [](const ts2::sim::CheatProperties& properties, const char* name) { return properties.value(name) == ts2::sim::CheatProperties::Value(true); };
    write(config / "global.cheat", "# shipped\r\nalias exit hide \"Hide\"\r\n\r\nif 1\r\nif 0\r\n");
    write(config / "user.cheat", "boolProp a on\nmoney 5\ndefine macro\nboolProp inMacro on\nenddef\nboolProp b on\ninclude more\\inner.cheat\nsinclude gone.cheat\nboolProp c 1 1\nboolProp d on");
    write(config / "more" / "inner.cheat", "boolProp inner on\rinclude ../../outside.cheat\rboolProp late on\r");
    write(root / "outside.cheat", "boolProp outside on");
    ts2::sim::CheatProperties properties;
    const std::vector<fs::path> files{config / "missing.cheat", config / "global.cheat", config / "user.cheat"};
    ts2::sim::runStartupCheats(properties, files);
    CHECK(properties.script.aliases.contains("exit") && properties.script.blocks.empty() && properties.script.folder.empty());
    CHECK(isOn(properties, "a") && isOn(properties, "b") && isOn(properties, "inner"));
    CHECK(!properties.value("late") && !properties.value("d") && !properties.value("outside") && !properties.value("inMacro"));
    CHECK(!ts2::sim::runCheat(properties, nullptr, "include user.cheat").ok);

    write(config / "user.cheat", "ignoreErrors true\ninclude user.cheat\nboolProp c 1 1\nboolProp d on");
    ts2::sim::runStartupCheats(properties, files);
    CHECK(isOn(properties, "d") && !properties.value("c") && properties.script.nesting == 0);
    fs::remove_all(root);
}

// snapObjectsToGrid starts on. setQuarterTilePlacement takes only a single "on" or "off", in any case.
void familyFundsCheatChangesAHousehold() {
    using ts2::sim::runCheat;
    ts2::sim::CheatProperties properties;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->familyNames = {{1, "Goth"}, {2, "Pleasant"}, {3, "goth"}};
    hood->familyLots = {{1, 20}, {2, 21}, {3, 0}};
    hood->familyFunds = {{1, 500}, {2, 600}, {3, 700}};
    hood->familyRanks = {{1, 9}, {2, 8}, {3, 4}};
    ts2::sim::World world;
    world.setNeighborhood(hood);
    world.setLotNumber(21);
    std::array<std::int16_t, 256> globals{};
    ts2::sim::setFunds(globals, 12000);
    ts2::sim::CheatLot lot{world, globals};
    CHECK(runCheat(properties, &lot, "familyfunds GOTH 25000").ok && world.familyFunds(1) == 25000 && world.familyLastSavedFunds(1) == 25000);
    CHECK(world.familyFunds(3) == 700 && ts2::sim::funds(globals) == 12000);
    CHECK(runCheat(properties, &lot, "familyFunds Goth -30000").ok && world.familyFunds(1) == -5000);
    CHECK(runCheat(properties, &lot, "familyFunds Goth +9999999").ok && world.familyFunds(1) == 9994999);
    CHECK(runCheat(properties, &lot, "familyFunds Goth +9999999").ok && world.familyFunds(1) == 9999999);
    CHECK(runCheat(properties, &lot, "familyFunds Pleasant +500").ok && ts2::sim::funds(globals) == 12500 && world.familyFunds(2) == 12500);
    for (const char* nothing : {"familyFunds Goth", "familyFunds Goth 0", "familyFunds Goth +", "familyFunds Goth 12345678", "familyFunds Goth 5x",
                                "familyFunds Broke 5"}) {
        CHECK(runCheat(properties, &lot, nothing).ok && world.familyFunds(1) == 9999999);
    }
    const auto asked = runCheat(properties, nullptr, "familyFunds \"Goth\" -40").familyFunds;
    CHECK(asked && asked->family == "Goth" && asked->amount == -40 && asked->add);

    ts2::content::Neighborhood neighborhood;
    ts2::fami::Family family;
    family.funds = 300;
    family.funds2 = 200;
    neighborhood.families[1] = family;
    neighborhood.familyNames[1] = "Goth";
    ts2::dbpf::PackageImage package;
    package.resources.push_back(ts2::dbpf::storeResource({ts2::fami::kType, 0xFFFFFFFF, 1, 0}, ts2::fami::write(family)));
    CHECK(asked && ts2::sim::changeFamilyFunds(package, neighborhood, *asked));
    const auto written = ts2::fami::parse(ts2::sim::hoodsave::bodyOf(package.resources[0]));
    CHECK(written.funds == 260 && written.funds2 == 260);
    CHECK(!ts2::sim::changeFamilyFunds(package, neighborhood, {"Goth", 260, false}));
    CHECK(!ts2::sim::changeFamilyFunds(package, neighborhood, {"Broke", 5, false}));
}

void cheatWindowSetsTheHandsSnap() {
    using ts2::sim::runCheat;
    ts2::sim::CheatProperties properties;
    CHECK(properties.snapObjectsToGrid() && !properties.quarterTilePlacement());
    CHECK(runCheat(properties, nullptr, "boolProp snapobjectstogrid false").ok && !properties.snapObjectsToGrid());
    CHECK(runCheat(properties, nullptr, "boolProp snapObjectsToGrid true").ok && properties.snapObjectsToGrid());
    CHECK(runCheat(properties, nullptr, "setQuarterTilePlacement ON").ok && properties.quarterTilePlacement());
    CHECK(runCheat(properties, nullptr, "setquartertileplacement true").ok && properties.quarterTilePlacement());
    CHECK(runCheat(properties, nullptr, "setQuarterTilePlacement off extra").ok && properties.quarterTilePlacement());
    CHECK(runCheat(properties, nullptr, "setQuarterTilePlacement off").ok && !properties.quarterTilePlacement());
    CHECK(runCheat(properties, nullptr, "boolProp quarterTilePlacementEnabled on").ok && properties.quarterTilePlacement());
    CHECK(!properties.eighthTurns());
    CHECK(runCheat(properties, nullptr, "boolProp allow45DegreeAngleOfRotation true").ok && properties.eighthTurns());
    CHECK(runCheat(properties, nullptr, "modifyNeighborhoodTerrain on").ok && properties.modifyNeighborhoodTerrain);
    CHECK(!runCheat(properties, nullptr, "modifyNeighborhoodTerrain maybe").ok && properties.modifyNeighborhoodTerrain);
    CHECK(runCheat(properties, nullptr, "modifyneighborhoodterrain off").ok && !properties.modifyNeighborhoodTerrain);
    CHECK(runCheat(properties, nullptr, "terrainType Desert").terrainType == "Desert");
    CHECK(runCheat(properties, nullptr, "terrainType").ok && !runCheat(properties, nullptr, "terrainType").terrainType);
    CHECK(properties.faceBlendLimits && runCheat(properties, nullptr, "faceBlendLimits off").ok && properties.faceBlendLimits);
    CHECK(runCheat(properties, nullptr, "faceblendlimits -OFF").ok && !properties.faceBlendLimits);
    CHECK(runCheat(properties, nullptr, "faceBlendLimits").ok && !properties.faceBlendLimits);
    CHECK(runCheat(properties, nullptr, "faceBlendLimits -off -on").ok && properties.faceBlendLimits);
    CHECK(runCheat(properties, nullptr, "moveObjects maybe").ok);
    CHECK(runCheat(properties, nullptr, "moveobjects on").ok && !properties.moveObjects);
}

// bloom, vignette and letterBox take their numbers only with enablePostProcessing on, each kept within its
// limits, and turning it off puts them back. slowMotion sets the clock's step for 0 to 8. PlumbBobToggle
// runs the plumbob's own tree.
void filmingCheatsSetTheView() {
    using ts2::sim::runCheat;
    ts2::sim::CheatProperties properties;
    CHECK(runCheat(properties, nullptr, "letterBox 0.1").ok && properties.film.letterBox == 0);
    CHECK(runCheat(properties, nullptr, "boolProp enablePostProcessing true").ok && properties.postProcessing());
    CHECK(runCheat(properties, nullptr, "letterbox 0.1").ok && properties.film.letterBox == 0.1f);
    CHECK(runCheat(properties, nullptr, "letterBox 3").ok && properties.film.letterBox == 0.4f);
    CHECK(runCheat(properties, nullptr, "letterBox 0.1 0.2").ok && properties.film.letterBox == 0.4f);
    CHECK(!runCheat(properties, nullptr, "letterBox wide").ok && properties.film.letterBox == 0.4f);
    CHECK(runCheat(properties, nullptr, "filmGrain 2").ok && properties.film.grain == 1);
    CHECK(runCheat(properties, nullptr, "bloom 0.2 0.1 -1 0.8").ok && properties.film.bloom == (std::array<float, 4>{0.2f, 0.1f, 0, 0.8f}));
    CHECK(runCheat(properties, nullptr, "vignette 0.5 0.4 1").ok && properties.film.vignette == (std::array<float, 3>{0.5f, 0.4f, 1}));
    CHECK(runCheat(properties, nullptr, "boolProp enablePostProcessing false").ok && properties.film.letterBox == 0 && properties.film.vignette[2] == 0 && properties.film.grain == 0);

    CHECK(runCheat(properties, nullptr, "slowMotion 1").ok && properties.slowMotionStepMs == 84);
    CHECK(runCheat(properties, nullptr, "slowMotion 99").ok && properties.slowMotionStepMs == 1);
    CHECK(runCheat(properties, nullptr, "slowMotion").ok && properties.slowMotionStepMs == 1);
    CHECK(!runCheat(properties, nullptr, "slowMotion very").ok && properties.slowMotionStepMs == 1);
    CHECK(runCheat(properties, nullptr, "slowMotion 1.6").ok && properties.slowMotionStepMs == 42);
    CHECK(runCheat(properties, nullptr, "slowMotion -1").ok && properties.slowMotionStepMs == 1);
    CHECK(runCheat(properties, nullptr, "slowMotion 0").ok && properties.slowMotionStepMs == 200);

    ts2::sim::World world;
    std::array<std::int16_t, 256> globals{};
    std::string ran;
    const ts2::sim::CheatLot noTrees{world, globals};
    ts2::sim::CheatLot lot = noTrees;
    CHECK(runCheat(properties, &lot, "PlumbBobToggle").ok);
    lot.runTree = [&](std::uint32_t guid, const std::string& tree) { ran = guid == 0xF37E5AE0 ? tree : ""; };
    CHECK(runCheat(properties, &lot, "plumbbobtoggle").ok && ran == "PlumbBobToggle - Cheat");
}

// maxMotives sets motives 0-15 to 100 on every Sim, all but 2 and 10-13. motiveDecay off sets person
// data 0x1D to 2 and on to 0. lockAspiration on sets person data 0xC1 to 1 and off to 0. Objects
// that aren't Sims are left alone, and without a lot nothing changes.
void lotCheatsSetEverySim() {
    using ts2::sim::runCheat;
    ts2::sim::CheatProperties properties;
    ts2::sim::World world;
    std::array<std::int16_t, 256> globals{};
    ts2::sim::CheatLot lot{world, globals};
    auto& first = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& fridge = world.create(kObjectGroup, typed(kFridgeGuid));
    auto& second = world.create(kObjectGroup, typed(0x51515152, ts2::sim::kPersonType));
    for (auto* sim : {&first, &second}) {
        sim->motives.fill(-50.0f);
    }
    CHECK(runCheat(properties, nullptr, "maxMotives").ok && first.motives[0] == -50.0f);
    CHECK(runCheat(properties, &lot, "MAXMOTIVES").ok);
    for (const auto* sim : {&first, &second}) {
        for (std::size_t motive = 0; motive < ts2::sim::kMotiveCount; ++motive) {
            const bool kept = motive == 2 || (motive >= 10 && motive <= 13);
            CHECK(sim->motives[motive] == (kept ? -50.0f : 100.0f));
        }
    }
    CHECK(runCheat(properties, &lot, "motiveDecay off").ok && first.personData[0x1D] == 2 && second.personData[0x1D] == 2);
    CHECK(fridge.personData[0x1D] == 0);
    CHECK(runCheat(properties, &lot, "motiveDecay true").ok && first.personData[0x1D] == 0);
    CHECK(runCheat(properties, &lot, "lockAspiration on").ok && first.personData[0xC1] == 1 && second.personData[0xC1] == 1);
    CHECK(runCheat(properties, &lot, "lockAspiration false").ok && second.personData[0xC1] == 0);
    // Without a word the game does nothing and the line is done. A word it doesn't take fails.
    CHECK(runCheat(properties, &lot, "lockAspiration on").ok);
    CHECK(runCheat(properties, &lot, "lockAspiration").ok && first.personData[0xC1] == 1);
    CHECK(!runCheat(properties, &lot, "lockAspiration maybe").ok && first.personData[0xC1] == 1);
    CHECK(!runCheat(properties, &lot, "moveObjects").ok);
    CHECK(!runCheat(properties, &lot, "moveObjects maybe").ok && !runCheat(properties, &lot, "moveObjects on on").ok);
    CHECK(runCheat(properties, &lot, "moveObjects on").ok && properties.moveObjects);
    CHECK(runCheat(properties, &lot, "MOVEOBJECTS off").ok && !properties.moveObjects);
    // setHour sets the hour, minute 0, global 0x1D to 30 and the Time Of Day. 24 and up change nothing.
    globals[0x00] = 9;
    globals[0x05] = 41;
    globals[0x01] = 12;
    CHECK(runCheat(properties, &lot, "setHour 19").ok && globals[0x00] == 19 && globals[0x05] == 0 && globals[0x1D] == 30);
    CHECK(globals[0x04] == 2 && globals[0x01] == 12);
    CHECK(runCheat(properties, &lot, "sethour 6").ok && globals[0x00] == 6 && globals[0x04] == 3);
    CHECK(runCheat(properties, &lot, "setHour 24").ok && globals[0x00] == 6 && runCheat(properties, &lot, "setHour -1").ok && globals[0x00] == 6);
    CHECK(runCheat(properties, &lot, "setHour 6+6").ok && globals[0x00] == 12 && runCheat(properties, &lot, "setHour 5.6").ok && globals[0x00] == 6);
    CHECK(!runCheat(properties, &lot, "setHour noon").ok && globals[0x00] == 6);
    CHECK(runCheat(properties, nullptr, "setHour 3").ok);
    ts2::sim::setFunds(globals, 700);
    CHECK(runCheat(properties, &lot, "kaching").ok && ts2::sim::funds(globals) == 1700);
    CHECK(runCheat(properties, &lot, "MOTHERLODE").ok && ts2::sim::funds(globals) == 51700);
    ts2::sim::setFunds(globals, 9999000);
    CHECK(runCheat(properties, &lot, "kaChing").ok && ts2::sim::funds(globals) == 9999999);
    CHECK(runCheat(properties, nullptr, "motherlode").ok && ts2::sim::funds(globals) == 9999999);
}

// A Shift-click marks every part with the clicked object's lead. A debug line (interaction table flag
// 0x80) starts only when it isn't autonomy's, the object is marked and testingCheatsEnabled is on.
// Then no other line starts.
void debugLinesStartFromShiftClickedObjects() {
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& lead = world.create(kObjectGroup, typed(kFridgeGuid));
    auto& part = world.create(kObjectGroup, typed(kFridgeGuid));
    auto& other = world.create(kObjectGroup, typed(kFridgeGuid));
    lead.data[0x13] = lead.id;
    part.data[0x13] = lead.id;
    sim.personData[0x3A] = 30;  // an adult
    world.markShiftClick(part, true);
    CHECK(lead.shiftClicked && part.shiftClicked && !other.shiftClicked);

    ts2::ttab::Interaction plain;
    plain.flags = 0x40;  // adults
    ts2::ttab::Interaction debug = plain;
    debug.flags |= 0x80;
    CHECK(!ts2::sim::mayStartLine(debug, sim, lead, false, false));
    CHECK(ts2::sim::mayStartLine(plain, sim, lead, false, false));
    CHECK(ts2::sim::mayStartLine(debug, sim, lead, false, false, true));
    CHECK(!ts2::sim::mayStartLine(plain, sim, lead, false, false, true));
    world.markShiftClick(lead, false);
    CHECK(!lead.shiftClicked && !part.shiftClicked);
}

// A line with interaction table flag 0x4 (the lights' Turn On and Turn Off) runs at once when picked:
// as the Sim, on its object, with the menu's priority and not counted as autonomous meanwhile. The
// Sim's queue, temps and person data are as before. A line no longer offered does nothing.
void choicesFlaggedToRunAtOnceSkipTheQueue() {
    MemoryCodeSource code;
    auto lampType = typed(kFridgeGuid);
    lampType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    ts2::ttab::InteractionTable table;
    table.interactions.resize(2);
    table.interactions[0].action = 0x1000;
    table.interactions[0].flags = 0x40 | 0x4;
    table.interactions[1].action = 0x1000;
    table.interactions[1].flags = 0x40;
    table.interactions[1].stringIndex = 1;
    code.addInteractionTable(kObjectGroup, 0x80, table);
    code.addInteractionStrings(kObjectGroup, 0x80, {"Turn Off", "Dispose"});
    code.add(kObjectGroup, 0x1000, bhav({expr(owner::kStackObjectData, 1, op::kAssign, owner::kMyPersonData, 0x21, 1, E),
                                         expr(owner::kStackObjectData, 2, op::kAssign, owner::kMyPersonData, 0xA6, 2, E),
                                         expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 9, T, E)}));

    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& lamp = world.create(kObjectGroup, lampType);
    sim.personData[0x3A] = 30;
    sim.personData[0x21] = 7;
    sim.personData[0xA6] = 1;
    sim.thread.temps[0] = 3;
    Vm vm(code, {}, &world);
    const auto menu = ts2::sim::pieMenu(vm, code, sim, lamp);
    CHECK(menu.choices.size() == 2);
    if (menu.choices.size() != 2) return;
    CHECK(ts2::sim::runsAtOnce(code, lamp, menu.choices[0]) && !ts2::sim::runsAtOnce(code, lamp, menu.choices[1]));
    const auto r = ts2::sim::runAtOnce(vm, code, world, sim, lamp, menu.choices[0]);
    CHECK(r.outcome == ts2::sim::Outcome::True);
    CHECK(lamp.data[1] == 50 && lamp.data[2] == 0);
    CHECK(sim.personData[0x21] == 7 && sim.personData[0xA6] == 1 && sim.thread.temps[0] == 3 && sim.queue.empty());

    lamp.data[1] = 0;
    lamp.data[0x57] = 1;  // the lamp's interactions are off now
    CHECK(ts2::sim::runAtOnce(vm, code, world, sim, lamp, menu.choices[0]).outcome == ts2::sim::Outcome::False && lamp.data[1] == 0);
}

// A multi-tile part whose definition names table 0xFFFF offers its master's table, with the texts
// of that table (a bed's foot shows "Relax" as its head does).
void multiTilePartsUseTheirMastersTexts() {
    constexpr std::uint32_t kPartGuid = 0x51515152;
    MemoryCodeSource code;
    auto headType = typed(kFridgeGuid);
    headType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    auto footType = typed(kPartGuid);
    footType.fields[ts2::objd::field::kInteractionTableId] = 0xFFFF;
    code.addObjectType(kObjectGroup, headType);
    code.addObjectType(kObjectGroup, footType);
    code.setMultiTileMaster(kPartGuid, kFridgeGuid);
    ts2::ttab::InteractionTable table;
    table.interactions.resize(1);
    table.interactions[0].action = 0x1000;
    table.interactions[0].flags = 0x40;
    code.addInteractionTable(kObjectGroup, 0x80, table);
    code.addInteractionStrings(kObjectGroup, 0x80, {"Relax"});
    code.add(kObjectGroup, 0x1000, bhav({expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 1, T, E)}));

    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& head = world.create(kObjectGroup, headType);
    auto& foot = world.create(kObjectGroup, footType);
    sim.personData[0x3A] = 30;
    Vm vm(code, {}, &world);
    for (auto* part : {&head, &foot}) {
        const auto menu = ts2::sim::pieMenu(vm, code, sim, *part);
        CHECK(menu.choices.size() == 1 && menu.choices[0].name == "Relax");
        CHECK(ts2::sim::interactionName(code, *part, 0) == "Relax");
    }
}

// A sub-interaction line (flag 0x8000) is offered only while the Sim's running interaction has a line
// with flag 0x4000 and fewer than 5 sub-interactions wait. They wait apart from the main queue and
// don't use up its 7 places. The flags are the double bed's: Relax takes sub-interactions, and Cuddle
// is one.
void subInteractionsAreOfferedWhileTheRunningLineTakesThem() {
    MemoryCodeSource code;
    auto bedType = typed(kFridgeGuid);
    bedType.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    code.addObjectType(kObjectGroup, bedType);
    ts2::ttab::InteractionTable table;
    table.interactions.resize(2);
    table.interactions[0].action = 0x1000;
    table.interactions[0].flags = 0x3C007C53;
    table.interactions[1].action = 0x1000;
    table.interactions[1].stringIndex = 1;
    table.interactions[1].flags = 0x00008C41;
    code.addInteractionTable(kObjectGroup, 0x80, table);
    code.addInteractionStrings(kObjectGroup, 0x80, {"Relax", "Cuddle"});
    code.add(kObjectGroup, 0x1000, bhav({expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 1, T, E)}));

    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& bed = world.create(kObjectGroup, bedType);
    sim.personData[0x3A] = 30;
    Vm vm(code, {}, &world);
    const auto names = [&] {
        std::vector<std::string> out;
        for (const auto& c : ts2::sim::pieMenu(vm, code, sim, bed).choices) {
            out.push_back(c.name);
        }
        return out;
    };
    using Names = std::vector<std::string>;
    CHECK(names() == Names{"Relax"});

    ts2::sim::QueuedInteraction relax;
    relax.object = bed.id;
    relax.group = kObjectGroup;
    relax.index = 0;
    sim.running = relax;
    CHECK(ts2::sim::takesSubInteractions(code, world, sim));
    CHECK(names() == (Names{"Relax", "Cuddle"}));
    // The menu marks a sub-interaction with its ring icon.
    const auto offered = ts2::sim::pieMenu(vm, code, sim, bed).choices;
    CHECK(offered.size() == 2 && !offered[0].nested && offered[1].nested);

    ts2::sim::QueuedInteraction waiting;
    waiting.object = bed.id;
    waiting.priority = 100;
    waiting.nested = true;
    sim.queue.assign(4, waiting);
    CHECK(names() == (Names{"Relax", "Cuddle"}));
    sim.queue.push_back(waiting);
    CHECK(names() == Names{"Relax"});

    // Seven in the main queue leave no room there, whatever waits in the sub-queue.
    sim.queue.resize(4);
    waiting.nested = false;
    sim.queue.insert(sim.queue.end(), 6, waiting);
    CHECK(names() == (Names{"Relax", "Cuddle"}));
    sim.queue.push_back(waiting);
    CHECK(names() == Names{"Cuddle"});
    sim.queue.back().noIconObject = true;
    CHECK(names() == (Names{"Relax", "Cuddle"}));

    // A running line without flag 0x4000 takes none.
    sim.queue.clear();
    relax.index = 1;
    sim.running = relax;
    CHECK(!ts2::sim::takesSubInteractions(code, world, sim));
    CHECK(names() == Names{"Relax"});
}

// Test Sim Interacting With (0x25) is true when one of my interactions runs on the stack object. A
// check tree run on that object doesn't count, so a Sim can be offered "Join" on a chess board it
// isn't using, and the Sim playing on it is told apart from one looking at its pie menu.
void testSimInteractingWithCountsOnlyInteractions() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({primitiveCall(0x0025, T, F)}));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& board = world.create(kObjectGroup, typed(kFridgeGuid));
    auto& other = world.create(kObjectGroup, typed(kFridgeGuid));
    code.addObjectType(kObjectGroup, typed(kFridgeGuid));
    Vm vm(code, {}, &world);
    ts2::ttab::Interaction line;
    std::vector<ts2::sim::OfferedAction> offered;
    CHECK(vm.runCheck(sim, kObjectGroup, 0x1000, board.id, {}, line, offered).outcome == Outcome::False);
    // A tree that isn't an interaction, running on the board, doesn't make me its user either.
    ts2::sim::Frame called;
    called.runningOnId = board.id;
    sim.thread.frames.push_back(called);
    CHECK(vm.runCheck(sim, kObjectGroup, 0x1000, board.id, {}, line, offered).outcome == Outcome::False);
    ts2::sim::Frame playing;
    playing.runsInteraction = true;
    playing.inUseList = true;
    playing.runningOnId = board.id;
    sim.thread.frames.insert(sim.thread.frames.begin(), playing);
    CHECK(vm.runCheck(sim, kObjectGroup, 0x1000, board.id, {}, line, offered).outcome == Outcome::True);
    CHECK(vm.runCheck(sim, kObjectGroup, 0x1000, other.id, {}, line, offered).outcome == Outcome::False);
}

// A check tree reads and changes the advertisement of the line it tests for the Sim's age group (a
// copy: the table stays as it is). The stack object's functions and slots by temp are read too.
void checkTreeOwnersReadTheTestedLine() {
    MemoryCodeSource code;
    ts2::ttab::Interaction line;
    line.motives.resize(2);
    line.motives[0].resize(3);
    line.motives[0][2] = {30, 5, 4};  // adults: min, range, personality type
    line.motives[1].resize(3);
    line.motives[1][2] = {60, 0, 0};  // children
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kTemp, 1, op::kAssign, ts2::sim::owner::kCheckTreeAdMin, 2, 1, E),
        expr(owner::kTemp, 2, op::kAssign, ts2::sim::owner::kCheckTreeAdPersonality, 2, 2, E),
        expr(ts2::sim::owner::kCheckTreeAdRange, 9, op::kAssign, owner::kLiteral, 40, 3, E),
        expr(owner::kTemp, 3, op::kAssign, ts2::sim::owner::kCheckTreeAdRange, 9, 4, E),
        expr(owner::kTemp, 4, op::kAssign, ts2::sim::owner::kStackObjectHasFunction, 1, 5, E),
        expr(owner::kTemp, 5, op::kAssign, ts2::sim::owner::kStackObjectHasFunction, 0, 6, E),
        expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 1, 7, E),
        expr(owner::kTemp, 6, op::kAssign, ts2::sim::owner::kStackObjectSlotByTemp, 0, T, E),
    }));
    code.add(kObjectGroup, 0x1001, bhav({expr(owner::kTemp, 1, op::kAssign, ts2::sim::owner::kCheckTreeAdMin, 16, T, E)}));
    code.add(kObjectGroup, 0x1002, bhav({
        expr(ts2::sim::owner::kCheckTreeAdRange, 9, op::kAssign, owner::kLiteral, 40, 1, E),
        expr(owner::kTemp, 1, op::kAssign, ts2::sim::owner::kCheckTreeAdMin, 2, 2, E),
        expr(owner::kTemp, 3, op::kAssign, ts2::sim::owner::kCheckTreeAdRange, 9, T, E),
    }));
    code.addFunctions(kObjectGroup, {{0x10, 0}, {0x11, 0x12}});
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& counter = world.create(kObjectGroup, typed(kFridgeGuid), 2);
    code.addObjectType(kObjectGroup, typed(kFridgeGuid));
    counter.slots[1] = sim.id;
    sim.personData[0x3A] = 30;
    Vm vm(code, {}, &world);
    const auto& t = sim.thread.temps;
    // Before any line is tested, as in a function's check tree, they use an empty line whose values start at 0.
    sim.thread.temps[1] = 7;
    CHECK(vm.run(sim, kObjectGroup, 0x1002).outcome == Outcome::True && t[1] == 0 && t[3] == 40);
    std::vector<ts2::sim::OfferedAction> offered;
    CHECK(vm.runCheck(sim, kObjectGroup, 0x1000, counter.id, {}, line, offered).outcome == Outcome::True);
    CHECK(t[1] == 30 && t[2] == 4 && t[3] == 40 && t[4] == 1 && t[5] == 0 && t[6] == sim.id);
    CHECK(line.motives[0].size() == 3);  // the table's own line is left alone
    sim.personData[0x3A] = 10;
    CHECK(vm.runCheck(sim, kObjectGroup, 0x1000, counter.id, {}, line, offered).outcome == Outcome::True && t[1] == 60);
    CHECK(vm.runCheck(sim, kObjectGroup, 0x1001, counter.id, {}, line, offered).reason == "advertisement motive out of range");
    CHECK(vm.runCheck(counter, kObjectGroup, 0x1000, counter.id, {}, line, offered).reason ==
          "advertisement for something that is not a human Sim");
}

// Add/Change the Action String: the text (counted from 1) from table 0x12E (own group, then
// semi-global, then global), or an icon. A missing text is an error.
void actionStringSetsTextAndIcon() {
    auto text = [](std::uint16_t index, std::uint8_t flags) {
        Instruction in;
        in.opcode = 0x0032;
        in.trueTarget = T;
        in.falseTarget = E;
        in.operands[2] = flags;
        in.operands[14] = static_cast<std::uint8_t>(index);
        return in;
    };
    MemoryCodeSource code;
    code.addStrings(ts2::sim::kGlobalGroup, 0x12E, {"Eat", "Sleep"});
    code.addStrings(kObjectGroup, 0x12E, {"", "Snack"});
    code.add(kObjectGroup, 0x1000, bhav({text(2, 0)}));
    code.add(kObjectGroup, 0x1001, bhav({text(1, 0)}));
    code.add(kObjectGroup, 0x1002, bhav({text(2, 0x04)}));
    code.add(kObjectGroup, 0x1003, bhav({text(8, 0)}));
    code.add(kObjectGroup, 0x1005, bhav({text(0, 0)}));
    code.add(kObjectGroup, 0x1004, bhav({[] {
        Instruction in;
        in.opcode = 0x0032;
        in.trueTarget = T;
        in.falseTarget = E;
        in.operands[9] = 1;
        in.operands[11] = owner::kLiteral;
        in.operands[12] = 2;
        return in;
    }()}));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    world.create(kObjectGroup, typed(kFridgeGuid));
    Vm vm(code, {}, &world);
    // With nothing running there is nothing to change.
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True && sim.actionString.empty());
    sim.running = ts2::sim::QueuedInteraction{};
    sim.running->id = 1;
    CHECK(vm.run(sim, kObjectGroup, 0x1000).outcome == Outcome::True && sim.actionString == "Snack");
    CHECK(vm.run(sim, kObjectGroup, 0x1001).outcome == Outcome::True && sim.actionString == "Eat");
    CHECK(vm.run(sim, kObjectGroup, 0x1002).outcome == Outcome::True && sim.actionString == "Sleep");
    const RunResult missing = vm.run(sim, kObjectGroup, 0x1003);
    CHECK(missing.outcome == Outcome::Error && missing.reason == "missing action string in table");
    CHECK(vm.run(sim, kObjectGroup, 0x1005).reason == "missing action string in table");  // counted from 1
    CHECK(vm.run(sim, kObjectGroup, 0x1004).outcome == Outcome::True && sim.actionIconObject == 2);
    // A candidate's check tree sets the candidate's icon instead, picture 0 counting as 1.
    sim.actionIconObject = 0;
    ts2::sim::InteractionIcon icon;
    std::vector<ts2::sim::OfferedAction> offered;
    CHECK(vm.runCheck(sim, kObjectGroup, 0x1004, 0, {}, ts2::ttab::Interaction{}, offered, &icon).outcome == Outcome::True);
    CHECK(icon.object == 2 && icon.guid == 0 && icon.index == 1 && sim.actionIconObject == 0);
    // The text's tokens are filled in from the tree, also for a line a check tree offers.
    code.addStrings(kObjectGroup, 0x12E, {"", "Snack", "Eat $Local:0 $Unknown"});
    code.add(kObjectGroup, 0x1006, bhav({text(3, 0)}, 0, 1));
    CHECK(vm.run(sim, kObjectGroup, 0x1006).outcome == Outcome::True && sim.actionString == "Eat 0 $Unknown");
    offered.clear();
    CHECK(vm.runCheck(sim, kObjectGroup, 0x1006, 0, {}, ts2::ttab::Interaction{}, offered, &icon).outcome == Outcome::True);
    CHECK(offered.size() == 1 && offered[0].name == "Eat 0 $Unknown");
}

Instruction wantSatisfy(std::uint32_t guid, std::uint8_t argOwner, std::uint16_t arg, std::uint16_t value,
                        std::uint16_t t, std::uint16_t f) {
    Instruction in;
    in.opcode = 0x007C;
    in.trueTarget = t;
    in.falseTarget = f;
    in.operands[0] = owner::kStackObjectId;
    for (std::size_t i = 0; i < 4; ++i) {
        in.operands[3 + i] = static_cast<std::uint8_t>(guid >> (8 * i));
    }
    in.operands[7] = argOwner;
    in.operands[8] = static_cast<std::uint8_t>(arg);
    in.operands[9] = static_cast<std::uint8_t>(arg >> 8);
    in.operands[10] = owner::kLiteral;
    in.operands[11] = static_cast<std::uint8_t>(value);
    in.operands[12] = static_cast<std::uint8_t>(value >> 8);
    return in;
}

void wantsWithoutASimCountNoRelationship(bool needed) {
    constexpr std::uint32_t kSimGuid = 0x51515151, kTrigger = 0x0DDD0001, kChild = 0x0DDD0002;
    MemoryCodeSource code;
    ts2::sim::World world;
    world.create(kObjectGroup, typed(kSimGuid, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {27, 31};
    hood->neighbors[27].guid = kSimGuid;
    hood->neighbors[31].guid = 0x52525252;
    ts2::swaf::Want held;
    held.id = 27;
    held.guid = 0x0DDD0009;
    held.flags = 1;
    hood->wants[27] = {held};
    ts2::swaf::Want trigger;
    trigger.id = 27;
    trigger.guid = kTrigger;
    trigger.type = 1;
    trigger.argument = 31;
    trigger.tail = {1000, 0, 0};
    hood->wantHistories[27].time = 1000;
    hood->wantHistories[27].records[kTrigger] = {trigger};
    world.setNeighborhood(hood);
    auto defs = std::make_shared<ts2::content::WantDefinitions>();
    using ts2::content::WantArgument;
    using ts2::content::WantOperator;
    defs->byGuid[kTrigger] = {kTrigger, "trigger", WantArgument::Sim, WantOperator::None, 0, ""};
    defs->byGuid[kChild] = {kChild, "talk", WantArgument::None, WantOperator::None, 750, ""};
    defs->byGuid[kChild].influence = 40;
    defs->byGuid[0x0DDD0009] = {0x0DDD0009, "held", WantArgument::None, WantOperator::None, 100, ""};
    world.setWantDefinitions(defs);
    auto trees = std::make_shared<std::vector<ts2::want_trees::Tree>>(1);
    auto& tree = trees->front();
    tree.id = 0x6DCE563C;
    tree.nodes.resize(2);
    tree.nodes[0].wantId = kTrigger;
    tree.nodes[0].children = {1};
    tree.nodes[1].wantId = kChild;
    tree.nodes[1].parent = 0;
    tree.nodes[1].visible = true;
    auto& relationship = tree.nodes[1].ads[static_cast<std::size_t>(ts2::want_trees::AdKind::Relationship)];
    relationship.weight = 10;
    relationship.superZero = needed;
    relationship.min = -100;
    relationship.max = 100;
    tree.nodes[1].lifetime = 2;
    tree.nodes[1].minScore = 10;
    tree.nodes[1].maxScore = 50;
    world.setWantTrees(trees);
    ts2::sim::queueWantRefill(world, 27, 3);
    ts2::sim::finishWantRefill({world, code, vm, 1}, 27);
    const auto& wants = world.neighborWants(27);
    const bool offered = std::ranges::any_of(wants, [&](const auto& w) { return w.guid == kChild; });
    CHECK(offered == !needed);
}

// The wants manager offers a Sim new wants from the want trees: a satisfied trigger want in the
// history leads to its node's visible children. A child's want takes the first empty place with
// its node's points, a Sim argument from the trigger, and a score between the node's least and most
// times how far its lifetime has run. A trigger older than the child's lifetime offers nothing.
void wantTreesOfferNewWants() {
    constexpr std::uint32_t kSimGuid = 0x51515151, kTrigger = 0x0DDD0001, kChild = 0x0DDD0002;
    MemoryCodeSource code;
    ts2::sim::World world;
    world.create(kObjectGroup, typed(kSimGuid, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {27, 31};
    hood->neighbors[27].guid = kSimGuid;
    hood->neighbors[31].guid = 0x52525252;
    ts2::swaf::Want held;
    held.id = 27;
    held.guid = 0x0DDD0009;
    held.flags = 1;
    hood->wants[27] = {held};
    ts2::swaf::Want trigger;
    trigger.id = 27;
    trigger.guid = kTrigger;
    trigger.type = 1;
    trigger.argument = 31;
    trigger.tail = {1000, 0, 0};
    hood->wantHistories[27].time = 1000;
    hood->wantHistories[27].records[kTrigger] = {trigger};
    world.setNeighborhood(hood);
    auto defs = std::make_shared<ts2::content::WantDefinitions>();
    using ts2::content::WantArgument;
    using ts2::content::WantOperator;
    defs->byGuid[kTrigger] = {kTrigger, "trigger", WantArgument::Sim, WantOperator::None, 0, ""};
    defs->byGuid[kChild] = {kChild, "talk", WantArgument::Sim, WantOperator::None, 750, ""};
    defs->byGuid[kChild].influence = 40;
    defs->byGuid[0x0DDD0009] = {0x0DDD0009, "held", WantArgument::None, WantOperator::None, 100, ""};
    world.setWantDefinitions(defs);
    auto trees = std::make_shared<std::vector<ts2::want_trees::Tree>>(1);
    auto& tree = trees->front();
    tree.id = 0x6DCE563C;
    tree.nodes.resize(2);
    tree.nodes[0].wantId = kTrigger;
    tree.nodes[0].children = {1};
    tree.nodes[1].wantId = kChild;
    tree.nodes[1].parent = 0;
    tree.nodes[1].visible = true;
    tree.nodes[1].inheritSubject = true;
    tree.nodes[1].lifetime = 2;  // hours
    tree.nodes[1].minScore = 10;
    tree.nodes[1].maxScore = 50;
    world.setWantTrees(trees);

    // One stage a tick: the pick, the candidates, the scores, the fill, then the end.
    ts2::sim::queueWantRefill(world, 27, 3);
    const auto& wants = world.neighborWants(27);
    for (int tick = 1; tick <= 3; ++tick) {
        ts2::sim::stepWants({world, code, vm, 1});
        CHECK((wants.size() < 2 || wants[1].guid == 0) && world.wantsState().queue.empty() && ts2::sim::wantRefillWaiting(world, 27));
    }
    ts2::sim::stepWants({world, code, vm, 1});
    CHECK(wants.size() == 4 && wants[0].guid == 0x0DDD0009 && wants[1].guid == kChild);
    CHECK(wants[1].type == 1 && wants[1].argument == 31 && wants[1].tail.size() == 3 && wants[1].tail[1] == 750 && wants[1].tail[2] == 40);
    CHECK(wants[2].guid == 0 && !ts2::sim::wantRefillWaiting(world, 27) && world.wantsState().clock == 8);
    // The next Sim is taken a tick after the fill.
    ts2::sim::queueWantRefill(world, 27, 3);
    ts2::sim::stepWants({world, code, vm, 1});
    CHECK(world.wantsState().queue.size() == 1 && !world.wantsState().refill);

    // Two hours and more after the trigger, the child is past its lifetime.
    world.neighborWants(27)[1] = {};
    ts2::sim::wantHistory(world, 27).time = 1000 + 2 * 3600;
    for (int tick = 0; tick < 5; ++tick) {
        ts2::sim::stepWants({world, code, vm, 1});
    }
    CHECK(world.neighborWants(27)[1].guid == 0);
}

// A refill marks the records its trees have no use for, the next one skips those still of no use, and
// a save drops them. Of one node's records about the same Sim only the newest counts. The start want
// and Memorable wants stay.
void unusedWantRecordsAreDropped() {
    constexpr std::uint32_t kTrigger = 0x0DDD0001, kChild = 0x0DDD0002, kMemorable = 0x0DDD0003, kSimGuid = 0x51515151;
    MemoryCodeSource code;
    ts2::sim::World world;
    Vm vm(code, {}, &world);
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {27, 31};
    hood->neighbors[27].guid = kSimGuid;
    hood->neighbors[31].guid = 0x52525252;
    const auto record = [](std::uint32_t guid, std::int32_t time) {
        ts2::swaf::Want want;
        want.id = 27;
        want.guid = guid;
        want.type = 1;
        want.argument = 31;
        want.tail = {time, 0, 0};
        return want;
    };
    auto& history = hood->wantHistories[27];
    history.time = 2000;
    history.records[kTrigger] = {record(kTrigger, 1000), record(kTrigger, 1500)};
    history.records[kChild] = {record(kChild, 500)};
    history.records[kMemorable] = {record(kMemorable, 600)};
    world.setNeighborhood(hood);
    auto defs = std::make_shared<ts2::content::WantDefinitions>();
    using ts2::content::WantArgument;
    using ts2::content::WantOperator;
    for (const std::uint32_t guid : {kTrigger, kChild, kMemorable}) {
        defs->byGuid[guid] = {guid, "want", WantArgument::Sim, WantOperator::None, 750, ""};
    }
    defs->byGuid[kMemorable].level = ts2::content::WantLevel::Memorable;
    defs->byGuid[ts2::sim::kHistoryStartWant] = {ts2::sim::kHistoryStartWant, "start", WantArgument::None, WantOperator::None, 0, ""};
    world.setWantDefinitions(defs);
    auto trees = std::make_shared<std::vector<ts2::want_trees::Tree>>(1);
    auto& tree = trees->front();
    tree.nodes.resize(2);
    tree.nodes[0].wantId = kTrigger;
    tree.nodes[0].children = {1};
    tree.nodes[1].wantId = kChild;
    tree.nodes[1].parent = 0;
    tree.nodes[1].visible = true;
    tree.nodes[1].inheritSubject = true;
    tree.nodes[1].lifetime = 2;  // hours
    tree.nodes[1].minScore = 10;
    tree.nodes[1].maxScore = 50;
    world.setWantTrees(trees);
    const auto refill = [&] {
        ts2::sim::queueWantRefill(world, 27, 3);
        ts2::sim::finishWantRefill({world, code, vm, 1}, 27);
    };
    auto& records = ts2::sim::wantHistory(world, 27).records;

    // The child's own record is older than the triggers, so the child is offered all the same.
    refill();
    CHECK(world.neighborWants(27)[0].guid == kChild);
    CHECK(records[kTrigger][0].flags == 8 && records[kTrigger][1].flags == 0 && records[kChild][0].flags == 8);
    CHECK(records[kMemorable][0].flags == 0 && records[ts2::sim::kHistoryStartWant].front().flags == 0);
    refill();
    CHECK(records[kTrigger][0].flags == 0x18 && records[kTrigger][1].flags == 0 && records[kChild][0].flags == 0x18);
    ts2::sim::prepareWantsForSave({world, code, vm, 1});
    CHECK(records[kTrigger].size() == 1 && records[kTrigger][0].tail[0] == 1500);
    CHECK(records.contains(kChild) && records[kChild].empty() && records[kMemorable].size() == 1);
    // Past the child's lifetime the trigger leads nowhere.
    ts2::sim::wantHistory(world, 27).time = 1500 + 2 * 3600;
    refill();
    CHECK(records[kTrigger][0].flags == 8);

    ts2::sim::wantHistory(world, 27).time = 2000;
    records[kTrigger].clear();
    records[kChild].clear();
    for (std::int32_t i = 1; i <= 700; ++i) {
        records[kTrigger].push_back(record(kTrigger, i));
        records[kChild].push_back(record(kChild, 1000 + i));
    }
    refill();
    CHECK(records[kTrigger][1].flags == 8 && records[kChild][0].flags == 8 && records[kChild].back().flags == 0);
}

void objectWantsMetWithoutAnObjectAreHad() {
    constexpr std::uint32_t kTrigger = 0x0DDD0001, kBuy = 0x0DDD0002, kRack = 0x0DDD0010, kOther = 0x0DDD0011;
    using ts2::content::WantArgument;
    using ts2::content::WantOperator;
    const auto offeredAfter = [&](std::int32_t object) {
        MemoryCodeSource code;
        ts2::sim::World world;
        Vm vm(code, {}, &world);
        auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
        hood->neighborIds = {27};
        hood->neighbors[27].guid = 0x51515151;
        const auto record = [](std::uint32_t guid, WantArgument kind, std::int32_t argument, std::int32_t time) {
            ts2::swaf::Want want;
            want.id = 27;
            want.guid = guid;
            want.type = static_cast<std::uint8_t>(kind);
            want.argument = argument;
            want.tail = {time, 0, 0};
            return want;
        };
        auto& history = hood->wantHistories[27];
        history.time = 2000;
        history.records[kTrigger] = {record(kTrigger, WantArgument::None, 0, 1000)};
        history.records[kBuy] = {record(kBuy, WantArgument::Object, object, 1500)};
        world.setNeighborhood(hood);
        auto defs = std::make_shared<ts2::content::WantDefinitions>();
        defs->byGuid[kTrigger] = {kTrigger, "trigger", WantArgument::None, WantOperator::None, 0, ""};
        defs->byGuid[kBuy] = {kBuy, "buy", WantArgument::Object, WantOperator::None, 500, ""};
        world.setWantDefinitions(defs);
        auto trees = std::make_shared<std::vector<ts2::want_trees::Tree>>(1);
        auto& tree = trees->front();
        tree.nodes.resize(2);
        tree.nodes[0].wantId = kTrigger;
        tree.nodes[0].visible = false;
        tree.nodes[0].children = {1};
        tree.nodes[1].wantId = kBuy;
        tree.nodes[1].parent = 0;
        tree.nodes[1].objectField = kRack;
        tree.nodes[1].lifetime = 24;  // hours
        world.setWantTrees(trees);
        ts2::sim::queueWantRefill(world, 27, 3);
        ts2::sim::finishWantRefill({world, code, vm, 1}, 27);
        const ts2::swaf::Want& first = world.neighborWants(27)[0];
        return first.guid == kBuy && first.argument == static_cast<std::int32_t>(kRack);
    };
    CHECK(!offeredAfter(0));
    CHECK(!offeredAfter(kRack));
    CHECK(offeredAfter(kOther));
}

// A Sim that comes with the lot is queued for new wants when it has no lifetime want or too few
// places, and not when it has them all. Pets are left alone.
void simsWithoutWantsAreQueued() {
    constexpr std::uint32_t kLifetime = 0x0DDD0004, kSimGuid = 0x51515151;
    MemoryCodeSource code;
    ts2::sim::World world;
    Vm vm(code, {}, &world);
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {27};
    hood->neighbors[27].guid = kSimGuid;
    hood->wantSlots[27] = {0, 0, 1};
    ts2::swaf::Want lifetime;
    lifetime.id = 27;
    lifetime.guid = kLifetime;
    hood->lifetimeWants[27] = lifetime;
    world.setNeighborhood(hood);
    auto defs = std::make_shared<ts2::content::WantDefinitions>();
    defs->byGuid[kLifetime] = {kLifetime, "lifetime", ts2::content::WantArgument::None, ts2::content::WantOperator::None, 0, ""};
    world.setWantDefinitions(defs);
    world.setWantTrees(std::make_shared<std::vector<ts2::want_trees::Tree>>());
    auto& sim = world.create(kObjectGroup, typed(kSimGuid, ts2::sim::kPersonType));
    const ts2::sim::WantContext context{world, code, vm, 1};
    auto& queue = world.wantsState().queue;

    sim.personData[0xBA] = 1;
    ts2::sim::loadSimWants(context, sim);
    CHECK(queue.empty());
    sim.personData[0xBA] = 0;
    ts2::sim::loadSimWants(context, sim);
    CHECK(queue.size() == 1 && queue.at(27) == 3 && world.wantSlots(27).wants == 4 && world.wantSlots(27).fears == 3);
    queue.clear();
    ts2::sim::loadSimWants(context, sim);
    CHECK(queue.empty() && world.lifetimeWant(27) != nullptr);
    // A lifetime want of a pack that isn't installed goes.
    ts2::sim::loadSimWants({world, code, vm, 2}, sim);
    CHECK(queue.size() == 1 && world.lifetimeWant(27) == nullptr);
}

// A lifetime want met by an event gives its points and influence once and stays with its time. The
// influence keeps to what the Sim's level holds, and the Boundless Influence perk multiplies it.
void lifetimeWantsGivePointsOnce() {
    constexpr std::uint32_t kLifetime = 0x8E9560EB, kSimGuid = 0x51515151;
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kStackObjectId, 0, op::kAssign, owner::kLiteral, 1, 1, E),
        wantSatisfy(kLifetime, owner::kLiteral, 120, 0, T, F),
    }));
    code.addConstants(ts2::sim::kGlobalGroup, 0x156, {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 5});
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(kSimGuid, ts2::sim::kPersonType));
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {27};
    hood->neighbors[27].guid = kSimGuid;
    ts2::swaf::Want want;
    want.id = 27;
    want.guid = kLifetime;
    want.value = 100;
    want.tail = {0, 25000, 10000};
    hood->lifetimeWants[27] = want;
    world.setNeighborhood(hood);
    auto defs = std::make_shared<ts2::content::WantDefinitions>();
    defs->byGuid[kLifetime] = {kLifetime, "cash", ts2::content::WantArgument::None, ts2::content::WantOperator::GreaterThanOrEquals, 25000, ""};
    defs->influenceLevels = ts2::content::parseInfluenceCurve("<influenceTuning curve=\"(0;0) (1;2000) (2;4000) (3;6000) (4;8000) (5;10000)\"/>")->inverse();
    world.setWantDefinitions(defs);
    sim.personData[0xB0] = 3;
    sim.personData[0xB2] = 100;
    Vm vm(code, {}, &world);

    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    CHECK(sim.personData[0xA1] == 2500 && sim.personData[0xB2] == 8000);
    const auto* met = world.lifetimeWant(27);
    CHECK(met != nullptr && met->tail[0] > 0 && met->tail[0] == ts2::sim::wantHistory(world, 27).time);
    CHECK(ts2::sim::wantHistory(world, 27).records.at(kLifetime)[0].tail[1] == 25000);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::False && sim.personData[0xA1] == 2500);

    // With the perk 300 points count five times, and a lifetime want's fill the level.
    world.neighborDataTables(27)[1].values[ts2::sim::DataValue::ofString("Boundless Influence")] = ts2::sim::DataValue::ofBool(true);
    sim.personData[0xB2] = 100;
    want.tail[2] = 300;
    world.setLifetimeWant(27, want);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True && sim.personData[0xB2] == 1600);
    want.tail[2] = 10000;
    world.setLifetimeWant(27, want);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True && sim.personData[0xB2] == 8000);
    // Influence lost stops at the points the Sim keeps.
    sim.personData[0xB1] = 50;
    want.tail[2] = -9000;
    world.setLifetimeWant(27, want);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True && sim.personData[0xB2] == 50);
}

// Generic Sims Call 0x27 on a neighbor who is not on the lot: its history's clock is set and moved in
// hours, its history starts again, wants that may no longer be offered go and queue it, and it gets
// the next lifetime want or any.
void scriptsChangeWantHistories() {
    constexpr std::uint32_t kMet = 0x0DDD0001, kKnown = 0x0DDD0002, kOtherPack = 0x0DDD0003, kFirst = 0x0DDD0011, kSecond = 0x0DDD0012;
    MemoryCodeSource code;
    ts2::sim::World world;
    auto& object = world.create(kObjectGroup, typed(0x0BADF00D));
    Instruction recalc;
    recalc.opcode = 0x0001;
    recalc.trueTarget = T;
    recalc.falseTarget = F;
    recalc.operands[0] = 0x27;
    code.add(kObjectGroup, 0x1000, bhav({recalc}));
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {27};
    hood->neighbors[27].guid = 0x51515151;
    hood->neighbors[27].personData.assign(0xE0, 0);
    const auto want = [](std::uint32_t guid, std::uint8_t flags) {
        ts2::swaf::Want w;
        w.id = 27;
        w.guid = guid;
        w.flags = flags;
        w.tail = {500, 0, 0};
        return w;
    };
    hood->wants[27] = {want(kKnown, 0), want(kOtherPack, 0), want(kOtherPack, 1)};
    hood->wantHistories[27].time = 1000;
    hood->wantHistories[27].records[kMet] = {want(kMet, 0)};
    world.setNeighborhood(hood);
    using ts2::content::WantArgument;
    using ts2::content::WantOperator;
    auto defs = std::make_shared<ts2::content::WantDefinitions>();
    defs->byGuid[kMet] = {kMet, "met", WantArgument::None, WantOperator::None, 0, ""};
    defs->byGuid[kKnown] = {kKnown, "known", WantArgument::None, WantOperator::None, 0, ""};
    defs->byGuid[kOtherPack] = {kOtherPack, "pack", WantArgument::None, WantOperator::None, 0, ""};
    defs->byGuid[kOtherPack].gameVersionFlags = 2;
    defs->byGuid[kFirst] = {kFirst, "cash", WantArgument::None, WantOperator::None, 25000, ""};
    defs->byGuid[kSecond] = {kSecond, "chef", WantArgument::Career, WantOperator::None, 25000, ""};
    defs->byGuid[kSecond].influence = 10000;
    defs->lifetimeWants = ts2::content::parseLifetimeWants(
        "<want guid=\"0x5\"/><lifetimeWants><want guid=\"0x0ddd0011\" number=\"100\"/> <!-- Cash -->"
        "<want guid=\"0x0DDD0003\"/><want object=\"0xEC9EBD5F\" guid=\"0x0DDD0012\"\tnumber=\"10\"/><want number=\"4\"/></lifetimeWants>");
    CHECK(defs->lifetimeWants.size() == 3);
    world.setWantDefinitions(defs);
    Vm vm(code, {}, &world);
    vm.globals[ts2::sim::global::kGameEdition] = 1;
    world.wantsState().clock = 40;
    const auto call = [&](std::int16_t mode, std::int16_t value) {
        object.thread.temps[0] = mode;
        object.thread.temps[1] = 27;
        object.thread.temps[2] = value;
        return vm.run(object, 0x1000).outcome == Outcome::True;
    };
    const auto& history = ts2::sim::wantHistory(world, 27);
    CHECK(call(15, 48) && history.time == 48 * 3600 && history.lastClock == 40);
    CHECK(call(15, 0) && history.time == 48 * 3600);
    CHECK(call(16, -24) && history.time == 24 * 3600 && history.records.contains(kMet));

    // The want of a pack that isn't installed goes, but not the held one.
    const auto& wants = world.neighborWants(27);
    CHECK(call(14, 0) && wants[0].guid == kKnown && wants[0].tail[0] == 0 && wants[1].guid == 0 && wants[2].guid == kOtherPack);
    CHECK(world.wantsState().queue.contains(27) && world.wantsState().queue.at(27) == 3);

    CHECK(call(11, 0) && history.records.size() == 1 && history.records.contains(ts2::sim::kHistoryStartWant) && history.time == 1);

    // The want after none is the first, after the last the first again. The other pack's is left out.
    CHECK(call(17, 1) && world.lifetimeWant(27)->guid == kFirst && world.lifetimeWant(27)->value == 100);
    CHECK(call(17, 1));
    const auto* chef = world.lifetimeWant(27);
    CHECK(chef->guid == kSecond && chef->type == 5 && chef->argument == static_cast<std::int32_t>(0xEC9EBD5F) && chef->value == 10);
    CHECK((chef->tail == std::vector<std::int32_t>{0, 25000, 10000}));
    CHECK(call(17, 2) && world.lifetimeWant(27)->guid == kFirst);
    CHECK(call(17, 0) && world.lifetimeWant(27) != nullptr && world.lifetimeWantChanged(27));

    // The score is written to the person data of a neighbor elsewhere.
    CHECK(call(13, 120) && world.neighborPersonValue(27, 0xA2) == 120);
    object.thread.temps[0] = 11;
    object.thread.temps[1] = 99;
    CHECK(vm.run(object, 0x1000).outcome == Outcome::Error);
}

// An event about a Sim saved without its kind, with the Sim as its value, gets its Sim back. Records
// of wants about nothing, or whose value is no Sim, stay as they are.
void wantHistoryNamesLostSims() {
    constexpr std::uint32_t kKnowSim = 0x0DDD0001, kPlain = 0x0DDD0002;
    ts2::sim::World world;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {27, 31};
    hood->neighbors[27].guid = 0x51515151;
    hood->neighbors[31].guid = 0x52525252;
    const auto record = [](std::uint32_t guid, std::int16_t value) {
        ts2::swaf::Want w;
        w.id = 27;
        w.guid = guid;
        w.value = value;
        w.tail = {1000, 0, 0};
        return w;
    };
    hood->wantHistories[27].records[kKnowSim] = {record(kKnowSim, 31), record(kKnowSim, 99)};
    hood->wantHistories[27].records[kPlain] = {record(kPlain, 31)};
    world.setNeighborhood(hood);
    auto defs = std::make_shared<ts2::content::WantDefinitions>();
    using ts2::content::WantArgument;
    using ts2::content::WantOperator;
    defs->byGuid[kKnowSim] = {kKnowSim, "know", WantArgument::Sim, WantOperator::None, 0, ""};
    defs->byGuid[kPlain] = {kPlain, "plain", WantArgument::None, WantOperator::None, 0, ""};
    world.setWantDefinitions(defs);
    const auto& records = ts2::sim::wantHistory(world, 27).records;
    const auto& known = records.at(kKnowSim);
    CHECK(known[0].type == 1 && known[0].argument == 31 && known[0].value == 0);
    CHECK(known[1].type == 0 && known[1].argument == 0 && known[1].value == 99);
    CHECK(records.at(kPlain)[0].type == 0 && records.at(kPlain)[0].value == 31);
}

// A want offered again goes back to its place in the lists saved when the Sim was queued, even when
// the lists changed since. Only a Sim not queued yet has them saved, and only for levels 0 and 1.
void wantRefillUsesTheSavedLists() {
    ts2::sim::World world;
    std::vector<ts2::swaf::Want> wants(4), fears(3);
    ts2::swaf::Want w;
    w.id = 27;
    w.guid = 0x0DDD0001;
    w.tail = {500, 0, 0};
    wants[2] = w;
    world.neighborWants(27) = wants;
    world.neighborFears(27) = fears;
    ts2::sim::queueWantRefill(world, 27, 3);
    CHECK(!world.wantsState().savedLists.contains(27));
    world.wantsState().queue.clear();
    ts2::sim::queueWantRefill(world, 27, 1);
    CHECK(world.wantsState().savedLists.at(27).first[2].guid == 0x0DDD0001);
    world.neighborWants(27)[2] = {};
    ts2::sim::queueWantRefill(world, 27, 0);
    CHECK(world.wantsState().savedLists.at(27).first[2].guid == 0x0DDD0001 && world.wantsState().queue.at(27) == 0);

    world.wantsState().queue.clear();
    world.neighborWants(27)[0] = w;
    ts2::sim::saveWantsForRefill(world, 27);
    CHECK(world.wantsState().savedLists.at(27).first[0].tail[0] == 500 && world.neighborWants(27)[0].tail[0] == 0);
}

void wantSatisfyNamesTheWholeObject() {
    constexpr std::uint32_t kSim = 0x51515151, kMaster = 0x0A000010, kPart = 0x0A000011, kBowl = 0x0DDD0003, kBuy = 0x0DDD0004;
    constexpr std::int16_t kCategory = 12;
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({wantSatisfy(kBowl, owner::kLiteral, 2, 0, T, F)}));
    code.add(kObjectGroup, 0x1001, bhav({wantSatisfy(kBuy, owner::kLiteral, 2, 0, T, F)}));
    auto master = typed(kMaster), part = typed(kPart);
    master.fields[ts2::objd::field::kMultiTileMasterId] = part.fields[ts2::objd::field::kMultiTileMasterId] = 5;
    master.fields[ts2::objd::field::kMultiTileSubIndex] = 0xFFFF;
    master.fields[0x2F] = kCategory;
    code.addObjectType(kObjectGroup, master);
    code.addObjectType(kObjectGroup, part);
    code.setMultiTileMaster(kPart, kMaster);
    ts2::sim::World world;
    const std::int16_t simId = world.create(kObjectGroup, typed(kSim, ts2::sim::kPersonType)).id;
    CHECK(world.create(kObjectGroup, part).id == 2);
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {27};
    hood->neighbors[27].guid = kSim;
    const auto want = [](std::uint32_t guid, ts2::content::WantArgument type, std::int32_t argument) {
        ts2::swaf::Want w;
        w.id = 27;
        w.guid = guid;
        w.type = static_cast<std::uint8_t>(type);
        w.argument = argument;
        return w;
    };
    using ts2::content::WantArgument;
    using ts2::content::WantOperator;
    hood->wants[27] = {want(kBowl, WantArgument::Object, kMaster), want(kBuy, WantArgument::Category, kCategory)};
    world.setNeighborhood(hood);
    auto defs = std::make_shared<ts2::content::WantDefinitions>();
    defs->byGuid[kBowl] = {kBowl, "bowl", WantArgument::Object, WantOperator::None, 500, ""};
    defs->byGuid[kBuy] = {kBuy, "buy", WantArgument::Category, WantOperator::None, 500, ""};
    world.setWantDefinitions(defs);
    Vm vm(code, {}, &world);
    const auto run = [&](std::uint16_t tree) { return vm.runOnObjectNow(*world.find(simId), kObjectGroup, tree, simId, {}).outcome; };
    CHECK(run(0x1000) == Outcome::True);
    CHECK(run(0x1001) == Outcome::True);
    CHECK(ts2::sim::wantHistory(world, 27).records.at(kBowl)[0].argument == static_cast<std::int32_t>(kMaster));
}

// Want Satisfy matches the stack object's Sim's current wants: by want GUID, then by argument
// (0 in the want accepts any) and the definition's operator. Matched wants leave the list.
void wantSatisfyMatchesCurrentWants() {
    constexpr std::uint32_t kSimGuidA = 0x51515151;
    constexpr std::uint32_t kAnySimWant = 0xADA6814F, kSkillWant = 0x2DCA4468, kLevelWant = 0x0DDDDDDD,
                            kListWant = 0x0EEEEEEE;
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kStackObjectId, 0, op::kAssign, owner::kLiteral, 1, 1, E),
        wantSatisfy(kAnySimWant, owner::kStackObjectId, 0, 0, T, F),
    }));
    code.add(kObjectGroup, 0x1001, bhav({
        expr(owner::kStackObjectId, 0, op::kAssign, owner::kLiteral, 1, 1, E),
        wantSatisfy(kSkillWant, owner::kLiteral, 15, 7, T, F),
    }));
    code.add(kObjectGroup, 0x1002, bhav({
        expr(owner::kStackObjectId, 0, op::kAssign, owner::kLiteral, 1, 1, E),
        wantSatisfy(kLevelWant, owner::kLiteral, 6, 0, T, F),
    }));
    code.add(kObjectGroup, 0x1003, bhav({
        expr(owner::kStackObjectId, 0, op::kAssign, owner::kLiteral, 1, 1, E),
        wantSatisfy(0x0BADF00D, owner::kLiteral, 0, 0, T, F),
    }));
    code.add(kObjectGroup, 0x1004, bhav({
        expr(owner::kStackObjectId, 0, op::kAssign, owner::kLiteral, 1, 1, E),
        wantSatisfy(kListWant, owner::kLiteral, 0, 0, T, F),
    }));

    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(kSimGuidA, ts2::sim::kPersonType));
    CHECK(sim.id == 1);
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::Unsupported);

    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {27};
    hood->neighbors[27].guid = kSimGuidA;
    auto want = [](std::uint32_t guid, std::uint8_t type, std::int32_t argument, std::int16_t value) {
        ts2::swaf::Want w;
        w.id = 27;
        w.guid = guid;
        w.type = type;
        w.argument = argument;
        w.value = value;
        return w;
    };
    hood->wants[27] = {want(kAnySimWant, 1, 0, 0), want(kSkillWant, 4, 15, 8), want(kLevelWant, 0, 0, 5)};
    world.setNeighborhood(hood);
    auto defs = std::make_shared<ts2::content::WantDefinitions>();
    using ts2::content::WantArgument;
    using ts2::content::WantOperator;
    defs->byGuid[kAnySimWant] = {kAnySimWant, "any Sim", WantArgument::Sim, WantOperator::None, 3000, ""};
    defs->byGuid[kSkillWant] = {kSkillWant, "skill", WantArgument::Skill, WantOperator::None, 2500, ""};
    defs->byGuid[kLevelWant] = {kLevelWant, "level", WantArgument::None, WantOperator::GreaterThanOrEquals, 500, ""};
    defs->byGuid[kListWant] = {kListWant, "family", WantArgument::None, WantOperator::None, 500, "CT - nID Array - Family"};
    world.setWantDefinitions(defs);

    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);   // a want for any Sim, satisfied by itself
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::False);  // ...and gone from the list
    CHECK(vm.run(sim, 0x1001).outcome == Outcome::False);  // skill 15 but level 7, the want says 8
    CHECK(vm.run(sim, 0x1002).outcome == Outcome::True);   // 6 >= 5
    // Satisfied wants leave empty places (GUID 0) in the Sim's 4 slots, every satisfy goes into the
    // history, and a satisfied want queues the Sim for new wants.
    const auto filled = [](const std::vector<ts2::swaf::Want>& list) { return std::count_if(list.begin(), list.end(), [](const auto& w) { return w.guid != 0; }); };
    CHECK(world.neighborWants(27).size() == 4 && filled(world.neighborWants(27)) == 1 && hood->wants[27].size() == 3);
    CHECK(world.neighborWants(27)[1].guid == kSkillWant);
    const auto& history = ts2::sim::wantHistory(world, 27).records;
    CHECK(history.at(kAnySimWant).size() == 2 && history.at(kSkillWant).size() == 1 && history.at(kLevelWant).size() == 1);
    CHECK(ts2::sim::recordTime(history.at(kAnySimWant)[0]) < ts2::sim::recordTime(history.at(kAnySimWant)[1]));
    CHECK(history.at(kAnySimWant)[0].tail[1] == 0 && world.wantsState().queue.at(27) == 3);
    const RunResult unknown = vm.run(sim, 0x1003);
    CHECK(unknown.outcome == Outcome::Error && unknown.reason == "data number out of range");
    CHECK(vm.run(sim, 0x1004).outcome == Outcome::False);  // no Wants - Controller on the lot: no Sims
}

void fulfilledWantsGoToTheListedSimsAndLeaveThePlaceEmpty() {
    constexpr std::uint32_t kSkillWant = 0x2DCA4468, kListWant = 0x0EEEEEEE;
    constexpr std::uint32_t kControllerGuid = 0x6D9E58F0, kCheckTreesGuid = 0x8D92DD2E, kCheckTreesGroup = 0x7F739728;
    using ts2::content::WantArgument;
    using ts2::content::WantOperator;
    MemoryCodeSource code;
    code.addObjectType(kCheckTreesGroup, typed(kCheckTreesGuid));
    ts2::sim::World world;
    auto& controller = world.create(kObjectGroup, typed(kControllerGuid));
    auto& list = world.create(kObjectGroup, typed(0x0BADF00D));
    list.arrays = {{27}};
    Behavior tree = bhav({
        expr(owner::kTemp, 1, op::kAssign, owner::kParam, 0, 1, E),
        expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, static_cast<std::uint16_t>(list.id), T, E),
    }, 1);
    tree.name = "CT - nID Array - Family";
    code.add(kCheckTreesGroup, 0x1096, tree);
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {27, 28};
    hood->neighbors[27].guid = 0x51515151;
    hood->neighbors[28].guid = 0x52525252;
    const auto want = [](std::uint16_t id, std::uint32_t guid, std::uint8_t type, std::int32_t argument, std::int16_t value) {
        ts2::swaf::Want w;
        w.id = id;
        w.guid = guid;
        w.type = type;
        w.argument = argument;
        w.value = value;
        return w;
    };
    hood->wants[27] = {want(27, kSkillWant, 4, 15, 8), want(27, kListWant, 1, 28, 0), want(27, kSkillWant, 4, 12, 8)};
    hood->wants[28] = {want(28, kListWant, 1, 28, 0)};
    world.setNeighborhood(hood);
    auto defs = std::make_shared<ts2::content::WantDefinitions>();
    defs->byGuid[kSkillWant] = {kSkillWant, "skill", WantArgument::Skill, WantOperator::None, 2500, ""};
    defs->byGuid[kListWant] = {kListWant, "family", WantArgument::Sim, WantOperator::None, 500, "CT - nID Array - Family"};
    world.setWantDefinitions(defs);
    Vm vm(code, {}, &world);

    vm.fulfilWant(27, world.neighborWants(27)[0]);
    CHECK(world.neighborWants(27)[0].guid == 0 && world.neighborWants(27)[2].guid == kSkillWant && world.wantsState().queue.at(27) == 3);
    vm.fulfilWant(27, world.neighborWants(27)[1]);
    CHECK(controller.thread.temps[1] == 28);
    CHECK(world.neighborWants(27)[1].guid == 0 && world.neighborWants(28)[0].guid == kListWant);
    vm.fulfilWant(27, want(27, 0x0BADF00D, 0, 0, 0));
    CHECK(world.neighborWants(27)[2].guid == kSkillWant);
}

// The age levels of the want tuning: an age with an unknown name goes on with the previous age's table, a threshold
// with no known name is stored as the first one, a missing score is the lowest score, scores keep to the game's range
// and every table ends strictly increasing.
void wantTuningLevelsFollowTheGamesLoader() {
    const auto levels = ts2::content::parseAspirationLevels(
        "<levels><age name=\"Adult\">"
        "<threshold name=\"rock bottom\" score=\"-9999999\"/><threshold name=\"severe failure\" score=\"0x10\"/>"
        "<threshold name=\"neutral\" score=\"5\"/><threshold name=\"bronze\" score=\"3000\"/>"
        "<threshold name=\"silver\" score=\"4000\"/><threshold name=\"gold\" score=\"9999999\"/>"
        "<threshold name=\"perfect\" score=\"9999999\"/></age>"
        "<age name=\"Nobody\"><threshold name=\"neutral\" score=\"50\"/><threshold name=\"odd\" score=\"-4000\"/>"
        "<threshold name=\"perfect\"/></age></levels>");
    const auto& adult = levels.at(0);
    CHECK(adult[0] == -4000);  // the first threshold, then the unnamed one
    CHECK(adult[1] == 16 && adult[2] == 50 && adult[3] == 3000 && adult[4] == 4000);
    CHECK(adult[5] == 327670 && adult[6] == 327671);  // the range's top, then one above it
    CHECK(levels.size() == 1);

    // An age named twice keeps what its first element stored.
    const auto twice = ts2::content::parseAspirationLevels(
        "<levels><age name=\"Teen\"><threshold name=\"gold\" score=\"900\"/></age>"
        "<age name=\"Teen\"><threshold name=\"bronze\" score=\"100\"/></age></levels>");
    CHECK(twice.at(3)[3] == 100 && twice.at(3)[5] == 900);
}

// The lifetime wants of the want tuning by aspiration flag, in the file's order. An aspiration the game doesn't
// name and a want outside an aspiration are left out.
void wantTuningLifetimeGoalsByAspiration() {
    const auto goals = ts2::content::parseLifetimeGoals(
        "<lifetimeGoals><aspiration name=\"Family\"><want guid=\"0x4da6a0e0\"/> <!-- Get Engaged -->"
        "<want guid=\"0x0d9acdd3\"/></aspiration><want guid=\"0x11\"/>"
        "<aspiration name=\"Nobody\"><want guid=\"0x22\"/></aspiration>"
        "<aspiration name=\"GrilledCheese\"><want guid=\"bad\"/><want guid=\"0x33\"/></aspiration></lifetimeGoals>");
    CHECK(goals.size() == 2);
    CHECK((goals.at(2) == std::vector<std::uint32_t>{0x4da6a0e0, 0x0d9acdd3}));
    CHECK((goals.at(0x100) == std::vector<std::uint32_t>{0x33}));
}

// The game's sort puts the best scores first and keeps its own order for equal scores. Twenty equal scores come out
// in the reverse order, as the first split swaps the two ends inwards and the insertion sort leaves equals alone.
// Ranges of 16 or fewer keep the order of equal scores.
void gameSortKeepsTheGamesOrderOfEqualScores() {
    struct Entry {
        float score;
        int id;
    };
    const auto better = [](const Entry& a, const Entry& b) { return b.score < a.score; };

    std::vector<Entry> equal;
    for (int i = 0; i < 20; ++i) {
        equal.push_back({5.0f, i});
    }
    ts2::sim::gameSort(equal.begin(), equal.end(), better);
    bool reversed = true;
    for (int i = 0; i < 20; ++i) {
        reversed = reversed && equal[static_cast<std::size_t>(i)].id == 19 - i;
    }
    CHECK(reversed);

    // A list of 491 want candidates as the game held it, 441 of them with a score another one has, and the order the
    // game's own sort left them in.
    std::vector<Entry> captured;
    for (std::size_t i = 0; i < std::size(ts2::test_data::kWantScores); ++i) {
        captured.push_back({std::bit_cast<float>(ts2::test_data::kWantScores[i]), static_cast<int>(i)});
    }
    ts2::sim::gameSort(captured.begin(), captured.end(), better);
    bool sameAsGame = captured.size() == std::size(ts2::test_data::kWantsAfter);
    for (std::size_t i = 0; sameAsGame && i < captured.size(); ++i) {
        sameAsGame = captured[i].id == ts2::test_data::kWantsAfter[i];
    }
    CHECK(sameAsGame);

    std::vector<Entry> small;
    for (int i = 0; i < 16; ++i) {
        small.push_back({static_cast<float>(i % 3), i});
    }
    ts2::sim::gameSort(small.begin(), small.end(), better);
    bool stable = true;
    for (std::size_t i = 1; i < small.size(); ++i) {
        stable = stable && small[i - 1].score >= small[i].score &&
                 (small[i - 1].score != small[i].score || small[i - 1].id < small[i].id);
    }
    CHECK(stable);

    // Any size and any ties: sorted, nothing lost, and the same input gives the same order.
    std::uint32_t seed = 12345;
    for (int size : {0, 1, 2, 17, 33, 100, 500, 3000}) {
        std::vector<Entry> list;
        for (int i = 0; i < size; ++i) {
            seed = seed * 1664525u + 1013904223u;
            list.push_back({static_cast<float>((seed >> 16) % 7), i});
        }
        auto again = list;
        ts2::sim::gameSort(list.begin(), list.end(), better);
        ts2::sim::gameSort(again.begin(), again.end(), better);
        bool sorted = true, same = true;
        std::vector<int> seen(static_cast<std::size_t>(size), 0);
        for (std::size_t i = 0; i < list.size(); ++i) {
            sorted = sorted && (i == 0 || list[i - 1].score >= list[i].score);
            same = same && list[i].id == again[i].id;
            ++seen[static_cast<std::size_t>(list[i].id)];
        }
        CHECK(sorted && same && std::count(seen.begin(), seen.end(), 1) == size);
    }
}

// The sort of an autonomous Sim's choices is the game's quicksort. Three equal scores come out as 1, 2, 0, as it moves
// the last-going one to the end each time. Nine equal scores stay as they are, as it finds nothing to swap.
void gameQsortKeepsTheGamesOrderOfEqualScores() {
    struct Entry {
        float score;
        int id;
    };
    const auto order = [](const Entry& a, const Entry& b) { return ts2::sim::compareChoiceScores(a.score, b.score); };
    const auto ids = [](const std::vector<Entry>& list) {
        std::vector<int> out;
        for (const Entry& e : list) {
            out.push_back(e.id);
        }
        return out;
    };

    std::vector<Entry> three = {{2.0f, 0}, {2.0f, 1}, {2.0f, 2}};
    ts2::sim::gameQsort(three.begin(), three.end(), order);
    CHECK(ids(three) == (std::vector<int>{1, 2, 0}));

    std::vector<Entry> nine;
    for (int i = 0; i < 9; ++i) {
        nine.push_back({2.0f, i});
    }
    ts2::sim::gameQsort(nine.begin(), nine.end(), order);
    CHECK(ids(nine) == (std::vector<int>{0, 1, 2, 3, 4, 5, 6, 7, 8}));

    // Two lists as the game held them, with their order after the game's own sort.
    for (const auto& captured : ts2::test_data::kSortedChoices) {
        std::vector<Entry> list;
        for (int i = 0; i < captured.count; ++i) {
            list.push_back({std::bit_cast<float>(captured.scores[i]), i});
        }
        ts2::sim::gameQsort(list.begin(), list.end(), order);
        bool sameAsGame = true;
        for (int i = 0; i < captured.count; ++i) {
            sameAsGame = sameAsGame && list[static_cast<std::size_t>(i)].id == captured.after[i];
        }
        CHECK(sameAsGame);
    }

    // Scores within a ten millionth count as equal, and the best come first otherwise.
    CHECK(ts2::sim::compareChoiceScores(0.0f, 5.0e-8f) == 0);
    CHECK(ts2::sim::compareChoiceScores(0.0f, 2.0e-7f) == 1);
    CHECK(ts2::sim::compareChoiceScores(2.0e-7f, 0.0f) == -1);
    std::vector<Entry> close = {{1.0f, 0}, {5.0f, 1}, {1.0f, 2}};
    ts2::sim::gameQsort(close.begin(), close.end(), order);
    CHECK(close[0].id == 1);

    // Any size and any ties: best first, nothing lost, and the same input gives the same order.
    std::uint32_t seed = 777;
    for (int size : {0, 1, 2, 8, 9, 17, 100, 700, 5000}) {
        std::vector<Entry> list;
        for (int i = 0; i < size; ++i) {
            seed = seed * 1664525u + 1013904223u;
            list.push_back({static_cast<float>((seed >> 16) % 9), i});
        }
        auto again = list;
        ts2::sim::gameQsort(list.begin(), list.end(), order);
        ts2::sim::gameQsort(again.begin(), again.end(), order);
        bool sorted = true, same = true;
        std::vector<int> seen(static_cast<std::size_t>(size), 0);
        for (std::size_t i = 0; i < list.size(); ++i) {
            sorted = sorted && (i == 0 || list[i - 1].score >= list[i].score);
            same = same && list[i].id == again[i].id;
            ++seen[static_cast<std::size_t>(list[i].id)];
        }
        CHECK(sorted && same && std::count(seen.begin(), seen.end(), 1) == size);
    }
}

// A satisfied want gives the Sim its aspiration points, within its age's levels, and its feedbackTree runs on the
// Wants - Controller with the Sim, the points and the score before them as params. It runs for a failed match too,
// with nothing given, and a person data 0xC1 holds the score but not the lifetime total.
// The Aspiration Meter popup names the highest level whose threshold a score meets, from failure
// (0) to gold (5).
void aspirationBandsFollowTheLevels() {
    const std::array<std::int32_t, 7> levels{-2000, -1000, 0, 500, 1000, 1500, 2000};
    CHECK(ts2::sim::aspirationBand(levels, -1500) == 0 && ts2::sim::aspirationBand(levels, -1000) == 1);
    CHECK(ts2::sim::aspirationBand(levels, 0) == 2 && ts2::sim::aspirationBand(levels, 499) == 2);
    CHECK(ts2::sim::aspirationBand(levels, 500) == 3 && ts2::sim::aspirationBand(levels, 1999) == 5 && ts2::sim::aspirationBand(levels, 9000) == 5);
}

// Generic call 0x27 mode 2 sets the Sim's aspiration level and the score it stands for, mode 3 the
// score in tens and its level. The Therapist ends aspiration failure with mode 2 and -75.
void recalcWantsSetsTheAspirationScore() {
    constexpr std::size_t kLifeStage = 0x3A, kLevel = 0xA0, kScore = 0xA2, kHeld = 0xC1;
    MemoryCodeSource code;
    Instruction recalc = call(0x0001, T, F);
    recalc.operands[0] = 0x27;
    code.add(kObjectGroup, 0x1000, bhav({recalc}));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    sim.personData[kLifeStage] = 20;
    sim.personData[kScore] = -200;
    sim.personData[kLevel] = -100;
    auto defs = std::make_shared<ts2::content::WantDefinitions>();
    defs->aspirationLevels[ts2::sim::wantAgeCode(20)] = {-2000, -1000, 0, 500, 1000, 1500, 2000};
    world.setWantDefinitions(defs);
    Vm vm(code, {}, &world);
    const auto run = [&](std::int16_t mode, std::int16_t value) {
        sim.thread.temps[0] = mode;
        sim.thread.temps[1] = value;
        return vm.run(sim, 0x1000).outcome;
    };
    // -75 is half way from rock bottom (-2000) to -50 (-1000).
    CHECK(run(2, -75) == Outcome::True && sim.personData[kLevel] == -75 && sim.personData[kScore] == -150);
    // 1200 is two fifths of the way from 1000 (50) to 1500 (75).
    CHECK(run(3, 120) == Outcome::True && sim.personData[kScore] == 120 && sim.personData[kLevel] == 60);
    // A level past 100 is kept at 100 and the score at the highest level.
    CHECK(run(2, 150) == Outcome::True && sim.personData[kLevel] == 100 && sim.personData[kScore] == 200);
    // Person data 0xC1 holds the score.
    sim.personData[kHeld] = 1;
    CHECK(run(2, -75) == Outcome::True && sim.personData[kLevel] == 100 && sim.personData[kScore] == 200);
}

void wantSatisfyGivesPointsAndRunsItsFeedback() {
    constexpr std::uint32_t kSimGuid = 0x51515151, kControllerGuid = 0x6D9E58F0, kCheckTreesGuid = 0x8D92DD2E;
    constexpr std::uint32_t kCheckTreesGroup = 0x7F739728, kWant = 0x0EEEEEEE;
    constexpr std::size_t kLifeStage = 0x3A, kLevel = 0xA0, kLifetime = 0xA1, kScore = 0xA2, kHeld = 0xC1;
    MemoryCodeSource code;
    code.addObjectType(kCheckTreesGroup, typed(kCheckTreesGuid));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(kSimGuid, ts2::sim::kPersonType));
    auto& controller = world.create(kObjectGroup, typed(kControllerGuid));
    sim.personData[kLifeStage] = 20;
    sim.personData[kScore] = 100;
    sim.personData[kLifetime] = 5;
    Behavior tree = bhav({
        expr(owner::kTemp, 0, op::kAssign, owner::kParam, 0, 1, E),
        expr(owner::kTemp, 1, op::kAssign, owner::kParam, 8, 2, E),
        expr(owner::kTemp, 2, op::kAssign, owner::kParam, 9, 3, E),
        expr(owner::kTemp, 3, op::kAssign, owner::kParam, 11, 4, E),
        expr(owner::kTemp, 4, op::kAssign, owner::kParam, 12, 5, E),
        expr(owner::kTemp, 5, op::kAssign, owner::kParam, 14, T, E),
    }, 15);
    tree.name = "CT - Handle Feedback";
    code.add(kCheckTreesGroup, 0x1003, tree);
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kStackObjectId, 0, op::kAssign, owner::kLiteral, 1, 1, E),
        wantSatisfy(kWant, owner::kLiteral, 0, 0, T, F),
    }));

    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {27};
    hood->neighbors[27].guid = kSimGuid;
    ts2::swaf::Want slot;
    slot.id = 27;
    slot.guid = kWant;
    slot.tail = {0, 750, 40};
    hood->wants[27] = {slot};
    world.setNeighborhood(hood);
    auto defs = std::make_shared<ts2::content::WantDefinitions>();
    defs->byGuid[kWant] = {kWant, "want", ts2::content::WantArgument::None, ts2::content::WantOperator::None, 750, ""};
    defs->byGuid[kWant].feedbackTree = "CT - Handle Feedback";
    defs->aspirationLevels[ts2::sim::wantAgeCode(20)] = {-2000, -1000, 0, 500, 1000, 1500, 2000};
    world.setWantDefinitions(defs);

    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    CHECK(sim.personData[kScore] == 175 && sim.personData[kLifetime] == 80);
    CHECK(sim.personData[kLevel] == 88);  // 1750 is half way from 1500 (75) to 2000 (100)
    const auto& t = controller.thread.temps;
    CHECK(t[0] == 27 && t[1] == 1 && t[2] == 750 && t[3] == 100 && t[5] == 40);
    CHECK(t[4] == 50);  // the level of the 1000 it had before

    // Nothing left to match: nothing is given, and the tree is told so with the points it would be worth.
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::False);
    CHECK(sim.personData[kScore] == 175 && t[1] == 0 && t[2] == 750 && t[3] == 175);

    // The score is held but the lifetime total still grows.
    world.neighborWants(27)[0] = slot;
    sim.personData[kHeld] = 1;
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    CHECK(sim.personData[kScore] == 175 && sim.personData[kLifetime] == 155);

    // The score stops at the age's highest level.
    world.neighborWants(27)[0] = slot;
    world.neighborWants(27)[0].tail[1] = 30000;
    sim.personData[kHeld] = 0;
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    CHECK(sim.personData[kScore] == 200 && sim.personData[kLevel] == 100);
}

// A want with a Sim list tree: the tree (a "Wants - Check Trees" one, by name) runs on the Wants -
// Controller with the Sim as param 0 and leaves in temp 0 an object whose array 0 lists the Sims.
// Each listed Sim's matching wants are satisfied, and the primitive is false.
void wantSatisfyWithASimListSatisfiesTheListedSims() {
    constexpr std::uint32_t kSimGuid = 0x51515151, kControllerGuid = 0x6D9E58F0, kCheckTreesGuid = 0x8D92DD2E;
    constexpr std::uint32_t kCheckTreesGroup = 0x7F739728, kListWant = 0x0EEEEEEE;
    MemoryCodeSource code;
    code.addObjectType(kCheckTreesGroup, typed(kCheckTreesGuid));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(kSimGuid, ts2::sim::kPersonType));
    auto& controller = world.create(kObjectGroup, typed(kControllerGuid));
    auto& list = world.create(kObjectGroup, typed(0x0BADF00D));
    list.arrays = {{28, 29}};
    Behavior tree = bhav({
        expr(owner::kTemp, 1, op::kAssign, owner::kParam, 0, 1, E),
        expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, static_cast<std::uint16_t>(list.id), T, E),
    }, 1);
    tree.name = "CT - nID Array - Sims I Know";
    code.add(kCheckTreesGroup, 0x1096, tree);
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kStackObjectId, 0, op::kAssign, owner::kLiteral, 1, 1, E),
        wantSatisfy(kListWant, owner::kLiteral, 0, 0, T, F),
    }));

    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {27, 28, 29, 30};
    hood->neighbors[27].guid = kSimGuid;
    // A Sim's wants are satisfied only when it has person data.
    for (const std::int16_t id : {std::int16_t{28}, std::int16_t{29}, std::int16_t{30}}) {
        hood->neighbors[id].guid = 0x52525200u + static_cast<std::uint32_t>(id);
    }
    auto want = [](std::int16_t id) {
        ts2::swaf::Want w;
        w.id = static_cast<std::uint16_t>(id);
        w.guid = kListWant;
        return w;
    };
    hood->wants[27] = {want(27)};
    hood->wants[28] = {want(28)};
    hood->wants[29] = {want(29)};
    hood->wants[30] = {want(30)};
    world.setNeighborhood(hood);
    auto defs = std::make_shared<ts2::content::WantDefinitions>();
    defs->byGuid[kListWant] = {kListWant, "met", ts2::content::WantArgument::None, ts2::content::WantOperator::None, 500,
                               "CT - nID Array - Sims I Know"};
    world.setWantDefinitions(defs);

    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::False);
    CHECK(controller.thread.temps[1] == 27);  // the tree ran on the controller with the Sim as param 0
    const auto filled = [](const std::vector<ts2::swaf::Want>& list) { return std::count_if(list.begin(), list.end(), [](const auto& w) { return w.guid != 0; }); };
    CHECK(filled(world.neighborWants(28)) == 0 && filled(world.neighborWants(29)) == 0);
    CHECK(filled(world.neighborWants(27)) == 1 && filled(world.neighborWants(30)) == 1);
}

// The Family Tree page puts Sims without ties in rows by age, and a family as a tree joined by lines.
void createSimFamilyTreeLayout() {
    using namespace ts2::sim::castie;
    const auto at = [](const TreeLayout& l, std::int16_t id, int x, int y) { return l.nodes.at(id).left == x && l.nodes.at(id).top == y; };
    const Member elder{60, 1, {}}, adult{30, 1, {}}, child{10, 1, {}}, toddler{2, 1, {}};
    // 1 e elder, 2 b, 3 a and 4 c adults, 5 d child, 6 f toddler.
    Household h;
    h[1] = elder;
    h[2] = h[3] = h[4] = adult;
    h[5] = child;
    h[6] = toddler;
    const TreeLayout rows = layoutTree(h, 50, 46);
    CHECK(at(rows, 1, 0, 0) && at(rows, 2, 0, 83) && at(rows, 3, 50, 83) && at(rows, 4, 100, 83) && at(rows, 5, 0, 166) && at(rows, 6, 50, 166));
    CHECK(rows.width == 150 && rows.height == 212 && rows.lines.empty());

    apply(h, 2, 3, Choice::Spouse);
    apply(h, 5, 2, Choice::ChildOf);
    apply(h, 6, 5, Choice::Sibling);
    apply(h, 1, 2, Choice::ParentOf);
    const TreeLayout tree = layoutTree(h, 50, 46);
    CHECK(at(tree, 1, 0, 0) && at(tree, 2, 0, 83) && at(tree, 3, 50, 83) && at(tree, 5, 0, 166) && at(tree, 6, 50, 166) && at(tree, 4, 100, 83));
    CHECK(tree.width == 150 && tree.height == 212);
    const auto has = [&](LinePiece::Kind kind, int left, int top, int right, int bottom) {
        return std::any_of(tree.lines.begin(), tree.lines.end(), [&](const LinePiece& p) {
            return p.kind == kind && p.rect.left == left && p.rect.top == top && p.rect.right == right && p.rect.bottom == bottom;
        });
    };
    // The elder down to b, the couple down to their children, the bracket over the children and the
    // one under the couple.
    CHECK(has(LinePiece::Kind::Vertical, 22, 46, 28, 83) && has(LinePiece::Kind::Vertical, 47, 136, 53, 159));
    CHECK(has(LinePiece::Kind::Horizontal, 29, 159, 71, 162) && has(LinePiece::Kind::Horizontal, 29, 133, 71, 136));

    // A broken file's child ties that loop, and a node of no width, still lay out.
    Household loop;
    loop[1] = Member{30, 1, {{4, 2}, {0, 2}}};
    loop[2] = Member{30, 1, {{4, 1}, {0, 1}}};
    const TreeLayout looped = layoutTree(loop, 0, 46);
    CHECK(looped.nodes.size() == 2);
}

// The Family Tree page offers ties by age, and a choice gives the dragged Sim the target's family.
void createSimFamilyTreeTies() {
    using namespace ts2::sim::castie;
    // Accepting a Sim whose age moved into, out of or between the adult ages cuts its ties.
    CHECK(ageChangeCutsTies(8, 0x10) && ageChangeCutsTies(0x40, 8) && ageChangeCutsTies(4, 8) && ageChangeCutsTies(8, 2));
    CHECK(!ageChangeCutsTies(1, 4) && !ageChangeCutsTies(2, 1) && !ageChangeCutsTies(8, 8));
    using T = ts2::famt::Tie;
    const auto has = [](const Household& h, std::int16_t sim, std::uint32_t type, std::int16_t other) {
        const auto& ties = h.at(sim).ties;
        return std::any_of(ties.begin(), ties.end(), [&](const T& t) { return t.type == type && t.other == other; });
    };
    const Member adult{30, 1, {}}, elder{60, 1, {}}, child{10, 1, {}}, teen{17, 1, {}};
    CHECK((offered(adult, adult, false) == std::vector<Choice>{Choice::Roomie, Choice::Sibling, Choice::Spouse}));
    CHECK((offered(adult, adult, true) == std::vector<Choice>{Choice::Roomie, Choice::Sibling}));
    CHECK((offered(child, adult, false) == std::vector<Choice>{Choice::Roomie, Choice::ChildOf}));
    CHECK((offered(adult, child, false) == std::vector<Choice>{Choice::Roomie, Choice::ParentOf}));
    CHECK((offered(elder, child, false) == std::vector<Choice>{Choice::Roomie}));
    CHECK((offered(child, teen, false) == std::vector<Choice>{Choice::Roomie, Choice::Sibling}));
    CHECK(preselected(child, adult) == Choice::ChildOf && preselected(elder, child) == Choice::Roomie && preselected(child, teen) == Choice::Sibling);
    CHECK(!opensChooser(Member{30, 1, {}}, Member{30, 8, {}}) && opensChooser(Member{30, 2, {}}, Member{30, 4, {}}));

    // A couple (1, 2), then a child (3) dragged onto the mother: both become its parents.
    Household h;
    h[1] = h[2] = adult;
    h[3] = h[4] = child;
    apply(h, 2, 1, Choice::Spouse);
    CHECK(has(h, 1, 2, 2) && has(h, 2, 2, 1) && current(h, 2, 1) == Choice::Spouse);
    apply(h, 3, 2, Choice::ChildOf);
    CHECK(has(h, 3, 0, 2) && has(h, 3, 1, 1) && has(h, 2, 4, 3) && has(h, 1, 4, 3) && current(h, 3, 2) == Choice::ChildOf);
    // A second child as a sibling of the first takes the same parents.
    apply(h, 4, 3, Choice::Sibling);
    CHECK(has(h, 4, 0, 2) && has(h, 4, 1, 1) && has(h, 4, 3, 3) && has(h, 3, 3, 4) && has(h, 1, 4, 4));
    // Dragging the father onto the mother as a roomie takes every tie he had.
    apply(h, 1, 2, Choice::Roomie);
    CHECK(h.at(1).ties.empty() && !has(h, 2, 2, 1) && !has(h, 3, 1, 1) && !has(h, 4, 1, 1));
    // The page copies a Sim's ties spouse first, then parents, siblings and children.
    const auto copy = pageCopy({T{4, 9}, T{3, 8}, T{1, 7}, T{2, 6}, T{0, 5}});
    CHECK(copy.size() == 5 && copy[0].other == 6 && copy[1].other == 5 && copy[2].other == 7 && copy[3].other == 8 && copy[4].other == 9);
}

void parentsAreFoundAmongFamilyTies() {
    using ts2::sim::castie::hasParent;
    std::map<std::int16_t, std::vector<ts2::famt::Tie>> ties;
    ties[1] = {{4, 2}, {2, 3}};
    ties[2] = {{3, 5}, {0, 1}};
    ties[4] = {{1, 99}};
    CHECK(!hasParent(&ties, 1) && hasParent(&ties, 2) && hasParent(&ties, 4));
    CHECK(!hasParent(&ties, 7) && !hasParent(nullptr, 2));
}

// An age event replaces one still waiting, and a new Sim clears all that wait.
void createSimEventsReplaceWaitingOnes() {
    using ts2::sim::CreateSimEvent;
    using ts2::sim::lookEvent;
    CHECK(!lookEvent(~0u, 4) && lookEvent(6) == CreateSimEvent::Age && lookEvent(4) == CreateSimEvent::Gender && lookEvent(0x28) == CreateSimEvent::Hair);
    CHECK(!lookEvent(9) && !lookEvent(1) && lookEvent(1, 4) == CreateSimEvent::Top && lookEvent(1, 16) == CreateSimEvent::Bottom);
    ts2::sim::CreateSimEvents events;
    events.raise(CreateSimEvent::Age, 5);
    events.raise(CreateSimEvent::Gender, 5);
    events.raise(CreateSimEvent::Gender, 5);
    events.raise(CreateSimEvent::Age, 5);
    CHECK(events.next()->event == CreateSimEvent::Gender && events.next()->event == CreateSimEvent::Gender);
    CHECK(events.next()->event == CreateSimEvent::Age && !events.next());
    events.raise(CreateSimEvent::Age, 5);
    events.raise(CreateSimEvent::EditSim, 6);
    const auto edit = events.next();
    CHECK(edit && edit->event == CreateSimEvent::EditSim && edit->sim == 6 && edit->place == 0 && events.empty());
    events.raise(CreateSimEvent::ViewJewelry, 6, 4);
    const auto rings = events.next();
    CHECK(rings && rings->event == CreateSimEvent::ViewJewelry && rings->place == 4);
}

void createPetEventsKeepTheirParameter() {
    using ts2::sim::CreateSimEvent;
    static_assert(static_cast<std::int16_t>(CreateSimEvent::PetCamera) == 100);
    ts2::sim::CreateSimEvents events;
    events.raise(CreateSimEvent::PetCamera, 5, 4);
    events.raise(CreateSimEvent::PetCamera, 5, 4);
    events.raise(CreateSimEvent::Personality, 5);
    events.raise(CreateSimEvent::Personality, 5);
    events.raise(CreateSimEvent::DoneEditSim, 5);
    events.raise(CreateSimEvent::SimDeleted, 5, 1);
    for (int i = 0; i < 2; ++i) {
        const auto view = events.next();
        CHECK(view && view->event == CreateSimEvent::PetCamera && view->sim == 5 && view->place == 4);
    }
    CHECK(events.next()->event == CreateSimEvent::Personality && events.next()->event == CreateSimEvent::Personality);
    const auto deleted = events.next();
    CHECK(deleted && deleted->event == CreateSimEvent::SimDeleted && deleted->place == 1 && events.empty());

    using ts2::sim::petPersonalityChanged;
    CHECK(petPersonalityChanged(0x400) && petPersonalityChanged(0x480));
    CHECK(!petPersonalityChanged(0x80) && !petPersonalityChanged(0x402) && !petPersonalityChanged(~0u) && !petPersonalityChanged(0));
}

void motivesAreClampedAndNeedAPerson() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kMyMotives, 5, op::kAssign, owner::kLiteral, 60, 1, E),
        expr(owner::kMyMotives, 5, op::kAdd, owner::kLiteral, 70, 2, E),
        expr(owner::kStackObjectMotives, 3, op::kAssign, owner::kLiteral, static_cast<std::uint16_t>(-500), 3, E),
        expr(owner::kTemp, 2, op::kAssign, owner::kLiteral, 3, 4, E),
        expr(owner::kTemp, 0, op::kAssign, owner::kStackObjectMotiveByTemp, 2, T, E),
    }));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& other = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    sim.thread.stackObjectId = other.id;
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    CHECK(sim.motives[5] == 100.0f);
    CHECK(other.motives[3] == -100.0f);
    CHECK(sim.thread.temps[0] == -100);

    MemoryCodeSource bad;
    bad.add(kObjectGroup, 0x1000, bhav({expr(owner::kMyMotives, 16, op::kAssign, owner::kLiteral, 1, T, E)}));
    Vm badVm(bad, {}, &world);
    CHECK(badVm.run(sim, 0x1000).outcome == Outcome::Error);
}

} // namespace

std::vector<Test> vmInteractionTests() {
    return {
        {"Set Skin queues the skin for the scene", setSkinQueuesTheSkinForTheScene},
        {"set icon call gives the running interaction the stack object", setIconCallGivesTheRunningInteractionTheStackObject},
        {"special outfit look is queued for the scene", specialOutfitLookIsQueuedForTheScene},
        {"menu lines naming a neighbor keep temp 0", menuLinesNamingANeighborKeepTemp0},
        {"generic call 0x45 makes a Sim a vampire and back", vampireCallSetsTheBitAndTheLook},
        {"want slot calls change the lists", wantSlotCallsChangeTheLists},
        {"zoning type reads the placed lot's type", zoningTypeReadsThePlacedLotsType},
        {"exit lot asks to leave", exitLotAsksToLeave},
        {"travel goes to a lot and home", travelGoesToLotAndHome},
        {"copy last name gives the surname", copyLastNameGivesTheSurname},
        {"Gosub Found Action modes", gosubFoundActionModes},
        {"hair override is queued for the scene", hairOverrideIsQueuedForTheScene},
        {"face override is queued for the scene", faceOverrideIsQueuedForTheScene},
        {"transaction money float is true", transactionMoneyFloatIsTrue},
        {"Give Cosmetics is false", giveCosmeticsIsFalse},
        {"Pause Along Route asks a walking Sim", pauseAlongRouteAsksAWalkingSim},
        {"recalc wants and Debug carry on", recalcWantsAndDebugCarryOn},
        {"recalc wants sets the aspiration score", recalcWantsSetsTheAspirationScore},
        {"Remove Family Tie ends the tie both ways", removeFamilyTieEndsTheTieBothWays},
        {"Unlink Character deletes its Sims", unlinkCharacterDeletesItsSims},
        {"Add Child ties the baby to its parents", addChildTiesTheBabyToItsParents},
        {"remapped neighbor id comes from the remap table", remappedNeighborIdComesFromTheRemapTable},
        {"Get Outfits Information asks the Sim's looks", outfitsInformationAsksTheSimsLooks},
        {"fits with footprint tests the other footprint", fitsWithFootprintTestsTheOtherFootprint},
        {"Build and Buy calls list the running object", buildBuyCallsListTheRunningObject},
        {"The call to show the lot is taken once", callToShowTheLotIsTakenOnce},
        {"families on vacation go back to their lodging", familiesOnVacationGoBackToTheirLodging},
        {"abort interactions tells every Sim", abortInteractionsTellsEverySim},
        {"multi-tile parts use their master's interaction table", multiTilePartsUseTheirMastersTable},
        {"advertisers list objects by motive", advertisersListObjectsByMotive},
        {"Find Best Interaction picks the happiest near line", findBestInteractionPicksTheHappiestNearLine},
        {"Find Best Interaction works for pets", findBestInteractionWorksForPets},
        {"Find Best Interaction keeps visitors to their lines", findBestInteractionKeepsVisitorsToTheirLines},
        {"Find Best Interaction keeps to reachable rooms", findBestInteractionKeepsToReachableRooms},
        {"Find Best Interaction remembers its picks", [] { findBestInteractionRemembersItsPicks(false); }},
        {"Find Best Interaction forgets with memory deactivated", [] { findBestInteractionRemembersItsPicks(true); }},
        {"Find Best Interaction weighs the social bias", findBestInteractionWeighsTheSocialBias},
        {"Find Best Interaction joins the outing group", findBestInteractionJoinsTheGroup},
        {"chemistry levels follow the attraction scores", chemistryLevelsFollowTheAttractionScores},
        {"Find Best Interaction skips objects off the lot", [] { findBestInteractionSkipsObjectsOffTheLot(true); }},
        {"Autonomy takes the other distance formula", autonomyTakesTheOtherDistanceFormula},
        {"Find Best Interaction takes the nearer object without lot bounds", [] { findBestInteractionSkipsObjectsOffTheLot(false); }},
        {"Find Best Interaction offers to join a Sim's interaction", findBestInteractionOffersToJoin},
        {"Find Best Interaction prefers what a Sim owns", [] { findBestInteractionWeighsOwnership(false); }},
        {"Find Best Interaction leaves ownership off with the shipped bias", [] { findBestInteractionWeighsOwnership(true); }},
        {"Find Best Interaction keeps a hot Sim indoors with Seasons", [] { findBestInteractionWeighsTemperature(true, 90, false); }},
        {"Find Best Interaction takes an outdoor object at a mild temperature", [] { findBestInteractionWeighsTemperature(true, 0, true); }},
        {"Find Best Interaction takes Environment in the same room", [] { findBestInteractionIgnoresFarEnvironment(0, 0x1003, true); }},
        {"Find Best Interaction leaves Environment in another room", [] { findBestInteractionIgnoresFarEnvironment(1, 0x1003, false); }},
        {"Find Best Interaction takes far Environment behind a plain check", [] { findBestInteractionIgnoresFarEnvironment(1, 0x1004, true); }},
        {"Find Best Interaction ignores temperature without Seasons", [] { findBestInteractionWeighsTemperature(false, 90, true); }},
        {"Find Best Interaction weighs offered lines", findBestInteractionWeighsOfferedLines},
        {"Want Satisfy gives points and runs its feedback", wantSatisfyGivesPointsAndRunsItsFeedback},
        {"aspiration bands follow the levels", aspirationBandsFollowTheLevels},
        {"Want tuning levels follow the game's loader", wantTuningLevelsFollowTheGamesLoader},
        {"Want tuning lifetime goals by aspiration", wantTuningLifetimeGoalsByAspiration},
        {"The game's sort keeps its order of equal scores", gameSortKeepsTheGamesOrderOfEqualScores},
        {"The game's quicksort keeps its order of equal scores", gameQsortKeepsTheGamesOrderOfEqualScores},
        {"check tree kinds find trees that change the line", checkTreeKindsFindTreesThatChangeTheLine},
        {"Find Best Interaction scores what check trees advertise", findBestInteractionScoresWhatCheckTreesAdvertise},
        {"Want Satisfy names the whole object", wantSatisfyNamesTheWholeObject},
        {"Want Satisfy matches current wants", wantSatisfyMatchesCurrentWants},
        {"fulfilled wants go to the listed Sims and leave their place empty", fulfilledWantsGoToTheListedSimsAndLeaveThePlaceEmpty},
        {"want refills use the saved lists", wantRefillUsesTheSavedLists},
        {"unused want records are dropped", unusedWantRecordsAreDropped},
        {"object wants met without an object are had", objectWantsMetWithoutAnObjectAreHad},
        {"sims without wants are queued", simsWithoutWantsAreQueued},
        {"lifetime wants give points once", lifetimeWantsGivePointsOnce},
        {"scripts change want histories", scriptsChangeWantHistories},
        {"want trees offer new wants", wantTreesOfferNewWants},
        {"wants without a Sim count no relationship", [] { wantsWithoutASimCountNoRelationship(true); }},
        {"wants without a Sim still score", [] { wantsWithoutASimCountNoRelationship(false); }},
        {"a want history names lost Sims", wantHistoryNamesLostSims},
        {"Want Satisfy with a Sim list satisfies the listed Sims", wantSatisfyWithASimListSatisfiesTheListedSims},
        {"Push Interaction queues for the Sim", pushInteractionQueuesForTheSim},
        {"Push Interaction with no such partner has no icon", pushWithNoSuchPartnerHasNoIcon},
        {"Push Interaction runs flag 0x4 lines at once", pushRunsFlag4LinesAtOnce},
        {"pushed interactions keep the shown name and the autonomous mark", pushedInteractionsKeepTheShownNameAndTheMark},
        {"a pushed line that waits leaves the Sim to reset", pushedLineThatWaitsLeavesTheSimToReset},
        {"paired multi-tile parts hand their interactions on", pairedPartsHandTheirInteractionsOn},
        {"check trees nest only so deep", checkTreesNestOnlySoDeep},
        {"a failed check resets its Sim, not the caller", aFailedCheckResetsItsSimNotTheCaller},
        {"Idle for Input starts queued interactions", idleForInputStartsQueuedInteractions},
        {"Idle for Input tests what starts", idleForInputTestsWhatStarts},
        {"the interrupted interaction is kept when it is on an object", theInterruptedInteractionIsKeptWhenItIsOnAnObject},
        {"Push Interaction limits each queue", pushInteractionLimitsEachQueue},
        {"a player's pick drops less urgent ones", aPlayersPickDropsLessUrgentOnes},
        {"Push Interaction orders the queue", pushInteractionOrdersTheQueue},
        {"Give Birth is queued once", giveBirthIsQueuedOnce},
        {"queued interactions show and cancel", queuedInteractionsShowAndCancel},
        {"cancelling runs Queue Skipped first", cancellingRunsQueueSkippedFirst},
        {"an interaction's motive changes end with it", anInteractionsMotiveChangesEndWithIt},
        {"linked interactions drop each other", linkedInteractionsDropEachOther},
        {"On Timer sets, changes and removes timers", onTimerSetsChangesAndRemovesTimers},
        {"a tree run at once that fails leaves its object in error", aTreeRunAtOnceThatFailsLeavesItsObjectInError},
        {"saved timers come back", savedTimersComeBack},
        {"counts go down in an object's turn", countsGoDownInAnObjectsTurn},
        {"Message runs the receiver's handler on me", messageRunsTheReceiversHandlerOnMe},
        {"Message can go to objects indoors or outdoors", messageCanGoIndoorsOrOutdoors},
        {"Object Hiding leaves out what is under cover", objectHidingLeavesOutWhatIsUnderCover},
        {"Find Best Object picks the best rated nearest", findBestObjectPicksTheBestRatedNearest},
        {"Find Best Object weighs ownership", [] { findBestObjectWeighsOwnership(false); }},
        {"Find Best Object weighs ownership by the shipped bias", [] { findBestObjectWeighsOwnership(true); }},
        {"Find Best Object asks for rooms only with a candidate", findBestObjectAsksForRoomsOnlyWithACandidate},
        {"portal checks leave the Sim's temps", portalChecksLeaveTheSimsTemps},
        {"pets notice what draws them most", petsNoticeWhatDrawsThemMost},
        {"Run Functional Tree calls the object's tree", runFunctionalTreeCallsTheObjectsTree},
        {"Run Functional Tree puts the object in use", runFunctionalTreePutsTheObjectInUse},
        {"Add/Change the Action String sets text and icon", actionStringSetsTextAndIcon},
        {"pie menu offers what checks allow", pieMenuOffersWhatChecksAllow},
        {"cheat window runs the game's commands", cheatWindowRunsTheGamesCommands},
        {"help takes a name pattern", helpTakesANamePattern},
        {"silent cheats say nothing", silentCheatsSayNothing},
        {"run takes a file of cheats", runTakesAFileOfCheats},
        {"cheat history keeps to its own files", cheatHistoryKeepsToItsOwnFiles},
        {"cheat values are sums", cheatValuesAreSums},
        {"cheat lines hold the script language", cheatLinesHoldTheScriptLanguage},
        {"startup cheat files run", startupCheatFilesRun},
        {"familyFunds changes a household's money", familyFundsCheatChangesAHousehold},
        {"cheat window sets the hand's snap", cheatWindowSetsTheHandsSnap},
        {"filming cheats set the view, the clock and the plumbob", filmingCheatsSetTheView},
        {"lot cheats set every Sim's motives and fields, and the hour", lotCheatsSetEverySim},
        {"debug lines start from Shift-clicked objects", debugLinesStartFromShiftClickedObjects},
        {"choices flagged to run at once skip the queue", choicesFlaggedToRunAtOnceSkipTheQueue},
        {"multi-tile parts use their master's texts", multiTilePartsUseTheirMastersTexts},
        {"sub-interactions are offered while the running line takes them", subInteractionsAreOfferedWhileTheRunningLineTakesThem},
        {"Test Sim Interacting With counts only interactions", testSimInteractingWithCountsOnlyInteractions},
        {"check tree owners read the tested line", checkTreeOwnersReadTheTestedLine},
        {"Run Tree by Name runs the stack object's tree", runTreeByNameRunsTheStackObjectsTree},
        {"Run Tree by Name runs on a stack object removed this tick", runTreeByNameRunsOnAStackObjectRemovedThisTick},
        {"Run Tree by Name pushes put the object in use", runTreeByNamePushPutsTheObjectInUse},
        {"Run Tree by Name takes false when the tree is missing", runTreeByNameTakesFalseWhenTheTreeIsMissing},
        {"apartment residents sleep by their own job level", apartmentResidentsSleepByTheirOwnJobLevel},
        {"Run Tree by Name can pass the caller's params", runTreeByNameCanPassTheCallersParams},
        {"Notify out of Idle ends a Sleep counted in param 0", notifyOutOfIdleEndsASleep},
        {"Run Tree by Name passes the temps without flags", runTreeByNamePassesTheTempsWithoutFlags},
        {"Run Tree by Name passes every temp the tree takes", runTreeByNamePassesEveryTempTheTreeTakes},
        {"Run Tree by Name on myself passes my running temps", runTreeByNameOnMyselfPassesMyRunningTemps},
        {"Run Tree by Name reads the semi-global names", runTreeByNameReadsTheSemiGlobalNames},
        {"Run Tree by Name skips the groups its flags name", runTreeByNameSkipsTheGroupsItsFlagsName},
        {"art without a hobby counts as arts when viewed", viewedArtWithoutAHobbyCountsAsArts},
        {"Run Tree by Name runs on the stack object's stack", runTreeByNameRunsOnTheStackObjectsStack},
        {"Run Tree by Name other modes report themselves", runTreeByNameOtherModesReportThemselves},
        {"Run Tree by Name at once counts its own steps", runTreeByNameAtOnceCountsItsOwnSteps},
        {"Run Tree by Name in my stack runs at once", runTreeByNameInMyStackRunsAtOnce},
        {"message handlers count their own steps", messageHandlersCountTheirOwnSteps},
        {"Run Tree by Name on the stack object runs the tree it found", runTreeByNameOnTheStackObjectRunsTheTreeItFound},
        {"Run Tree by Name pushes onto my stack", runTreeByNamePushesOntoMyStack},
        {"motives are clamped and need a person", motivesAreClampedAndNeedAPerson},
        {"interaction runs object code in the Sim's thread", interactionRunsObjectCodeInTheSimsThread},
        {"Generic Sims Calls show money and ask for new bodies", genericCallsShowMoneyAndNewBodies},
        {"presentation-only Generic Sims Calls continue", presentationOnlyGenericCallsContinue},
        {"a tree table override replaces the interaction table", treeTableOverrideReplacesTheTable},
        {"a Generic Sims Call hides the interface", genericCallHidesTheInterface},
        {"other Generic Sims Calls report their id", otherGenericCallsReportTheirId},
        {"Create a Sim events replace waiting ones", createSimEventsReplaceWaitingOnes},
        {"Create a Pet events keep their parameter", createPetEventsKeepTheirParameter},
        {"Create a Sim family tree ties follow the game", createSimFamilyTreeTies},
        {"parents are found among family ties", parentsAreFoundAmongFamilyTies},
        {"Create a Sim family tree is laid out as the game does", createSimFamilyTreeLayout},
    };
}
