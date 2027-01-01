// Primitives that find, make, compare and remove objects, neighbors and relationships.
#include "content/building_value.hpp"
#include "content/lot_pictures.hpp"
#include "content/trip_booking.hpp"
#include "content/vacation_mementos.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/hash.hpp"
#include "formats/propset.hpp"
#include "formats/qfs.hpp"
#include "formats/rcol.hpp"
#include "formats/scenegraph.hpp"
#include "sim/cheats.hpp"
#include "sim/create_sim.hpp"
#include "sim/delete_rules.hpp"
#include "sim/lot_changes.hpp"
#include "sim/lot_clearing.hpp"
#include "sim/lot_residents.hpp"
#include "sim/forget_object.hpp"
#include "sim/global_objects.hpp"
#include "sim/hood_save.hpp"
#include "sim/lot_save_detail.hpp"
#include "sim/lot_value.hpp"
#include "sim/lua_runtime.hpp"
#include "sim/lifetime_benefits.hpp"
#include "sim/made_person.hpp"
#include "sim/naming_rules.hpp"
#include "sim/object_model.hpp"
#include "sim/object_reset.hpp"
#include "sim/object_surroundings.hpp"
#include "sim/overlay_events.hpp"
#include "sim/recolour_rows.hpp"
#include "sim/selection.hpp"
#include "sim/snap.hpp"
#include "sim/own_texts.hpp"
#include "sim/food_contest.hpp"
#include "sim/sewn_outfit.hpp"
#include "sim/spellbook.hpp"
#include "sim/stair_railing.hpp"
#include "sim/step_over.hpp"
#include "sim/stored_objects.hpp"
#include "sim/synth_songs.hpp"
#include "sim/tile_objects.hpp"
#include "test_support.hpp"

namespace {

Instruction testObjectType(std::uint32_t guid, std::uint8_t idOwner, std::uint16_t idData,
                           std::uint16_t t, std::uint16_t f) {
    Instruction in;
    in.opcode = 0x0020;
    in.trueTarget = t;
    in.falseTarget = f;
    for (std::size_t i = 0; i < 4; ++i) {
        in.operands[i] = static_cast<std::uint8_t>(guid >> (8 * i));
    }
    in.operands[4] = static_cast<std::uint8_t>(idData);
    in.operands[5] = static_cast<std::uint8_t>(idData >> 8);
    in.operands[6] = idOwner;
    return in;
}

// What only a Sim uses takes no room on other objects. The person data is made on its first write,
// and a walk, a running interaction and the like are boxed. They read, write and copy as the plain
// arrays and optionals they replace.
void aSimObjectKeepsWhatOnlySimsUseOnTheHeap() {
    ts2::sim::World world;
    auto& chair = world.create(kObjectGroup, typed(0x51515152));
    const auto& readOnly = chair;
    CHECK(readOnly.personData[0x3A] == 0 && readOnly.personData.size() == 256 && !chair.personData.allocated());  // a look is not a write
    CHECK(!chair.walking && !chair.running && !chair.runningSub && !chair.turning && !chair.walkTail && !chair.postRoute && !chair.reaching);
    chair.personData[0x3A] = 27;  // a write makes it
    CHECK(chair.personData.allocated() && readOnly.personData[0x3A] == 27 && readOnly.personData[0x3B] == 0);
    auto copy = chair;  // a copy has a copy of the values
    copy.personData[0x3A] = 5;
    CHECK(chair.personData[0x3A] == 27 && copy.personData[0x3A] == 5);
    chair.running.emplace().object = 7;
    CHECK(chair.running && chair.running->object == 7 && !chair.runningSub);
    auto moved = chair;
    chair.running->object = 8;
    CHECK(moved.running->object == 7 && chair.running->object == 8);
    chair.running = std::nullopt;
    CHECK(!chair.running && moved.running);
    moved.running.reset();
    CHECK(!moved.running);
    const ts2::sim::Boxed<int> empty;
    CHECK(!empty.has_value() && empty.value_or(3) == 3 && empty == std::nullopt);
    ts2::sim::Boxed<int> one = 4;
    one = 9;
    CHECK(*one == 9 && one.value_or(3) == 9 && one != std::nullopt);
}

constexpr std::size_t kDeleteContainerField = 2, kDeleteFlagsField = 0x2B, kDeleteUseCountField = 0x3E;
constexpr std::size_t kDeleteCategoryField = 0x3B, kDeleteValueFlagsField = 0x6A;

ts2::sim::SimObject& movableObject(ts2::sim::World& world, std::uint32_t guid, std::uint16_t type = 4) {
    auto& object = world.create(kObjectGroup, typed(guid, type), 2);
    object.data[kDeleteFlagsField] = 0x02 | 0x08;
    return object;
}

void putInside(ts2::sim::SimObject& container, ts2::sim::SimObject& object) {
    container.slots[1] = object.id;
    object.data[kDeleteContainerField] = container.id;
}

std::optional<bool> noCheckTree() { return std::nullopt; }

void protectedObjectsCantBeDeleted() {
    ts2::sim::World world;
    auto& bills = movableObject(world, 0x51515152);
    const std::array parts{bills.id};
    CHECK(ts2::sim::deleteRefusal(world, bills, parts, false, noCheckTree) == 0);
    CHECK(ts2::sim::moveRefusal(world, bills, parts, true) == 0x26 && ts2::sim::deleteRefusal(world, bills, parts, true, noCheckTree) == 0x26);
    bills.data[kDeleteFlagsField] = 0x02;
    CHECK(ts2::sim::moveRefusal(world, bills, parts, false) == 0);
    CHECK(ts2::sim::deleteRefusal(world, bills, parts, false, noCheckTree) == 0x24);
    bills.data[kDeleteValueFlagsField] = 0x02;
    CHECK(ts2::sim::deleteRefusal(world, bills, parts, false, noCheckTree) == 0);
    bills.data[kDeleteFlagsField] = 0;
    CHECK(ts2::sim::deleteRefusal(world, bills, parts, false, noCheckTree) == 0x26);
    bills.data[kDeleteCategoryField] = 0xA7;
    CHECK(ts2::sim::deleteRefusal(world, bills, parts, false, noCheckTree) == 0);
}

void anObjectsCheckTreeDecidesWhetherItIsDeleted() {
    ts2::sim::World world;
    auto& fridge = movableObject(world, 0x51515152);
    putInside(fridge, movableObject(world, 0x51515153));
    fridge.data[kDeleteFlagsField] = 0x02;
    const std::array parts{fridge.id};
    CHECK(ts2::sim::deleteRefusal(world, fridge, parts, false, [] { return std::optional(true); }) == 0);
    CHECK(ts2::sim::deleteRefusal(world, fridge, parts, false, [] { return std::optional(false); }) == 0x24);
    fridge.data[kDeleteUseCountField] = 1;
    CHECK(ts2::sim::deleteRefusal(world, fridge, parts, false, [] { return std::optional(true); }) == 0x27);
    CHECK(ts2::sim::deleteRefusal(world, fridge, parts, false, [] { return std::optional(false); }) == 0x24);
}

void objectsWithContentsCantBeDeleted() {
    ts2::sim::World world;
    auto& table = movableObject(world, 0x51515152);
    auto& otherPart = movableObject(world, 0x51515153);
    auto& lamp = movableObject(world, 0x51515154);
    putInside(otherPart, lamp);
    const std::array parts{table.id, otherPart.id};
    otherPart.slots[0] = lamp.id;
    CHECK(ts2::sim::directContents(world, otherPart).size() == 1);
    CHECK(ts2::sim::moveRefusal(world, table, parts, false) == 0);
    CHECK(ts2::sim::deleteRefusal(world, table, parts, false, noCheckTree) == 0x38);
    table.data[kDeleteCategoryField] = 0x25;
    CHECK(ts2::sim::deleteRefusal(world, table, parts, false, noCheckTree) == 0x38);
    table.data[kDeleteValueFlagsField] = 0x02;
    CHECK(ts2::sim::deleteRefusal(world, table, parts, false, noCheckTree) == 0);
    table.data[kDeleteValueFlagsField] = 0;
    lamp.data[kDeleteUseCountField] = 1;
    CHECK(ts2::sim::moveRefusal(world, table, parts, false) == 0x3A);
    CHECK(ts2::sim::deleteRefusal(world, table, parts, false, noCheckTree) == 0x38);
    lamp.data[kDeleteContainerField] = 0;
    CHECK(ts2::sim::deleteRefusal(world, table, parts, false, noCheckTree) == 0);
}

void simsInSlotsAreFoundThroughOtherSlots() {
    ts2::sim::World world;
    auto& sofa = movableObject(world, 0x51515152);
    auto& tray = movableObject(world, 0x51515153);
    const std::array parts{sofa.id};
    putInside(sofa, tray);
    putInside(tray, sofa);
    CHECK(!ts2::sim::simInSlots(world, parts));
    auto& sim = movableObject(world, 0x51515154, 2);
    putInside(tray, sim);
    CHECK(ts2::sim::simInSlots(world, parts) && ts2::sim::moveRefusal(world, sofa, parts, false) == 0x39);
    sofa.data[kDeleteFlagsField] = 0x02 | 0x08 | 0x80;
    CHECK(ts2::sim::moveRefusal(world, sofa, parts, false) == 0);
}

// "My slot" / "stack object's slot" (owners 0x14 / 0x10): the object held in a container slot.
void slotOwnersReadTheHeldObject() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kTemp, 0, op::kAssign, ts2::sim::owner::kMySlot, 1, 1, E),
        expr(owner::kStackObjectId, 0, op::kAssign, owner::kMyData, 0x0B, 2, E),
        expr(owner::kTemp, 1, op::kAssign, ts2::sim::owner::kStackObjectSlot, 0, T, E),
    }));
    code.add(kObjectGroup, 0x1001, bhav({
        expr(owner::kTemp, 0, op::kAssign, ts2::sim::owner::kMySlot, 2, T, E),
    }));
    ts2::sim::World world;
    auto& counter = world.create(kObjectGroup, typed(kFridgeGuid), 2);
    auto& plate = world.create(kObjectGroup, typed(kChairGuid));
    counter.slots[1] = plate.id;
    CHECK(counter.slots.size() == 2 && plate.slots.empty());
    Vm vm(code, {}, &world);
    CHECK(vm.run(counter, 0x1000).outcome == Outcome::True);
    CHECK(counter.thread.temps[0] == plate.id && counter.thread.temps[1] == 0);
    const RunResult out = vm.run(counter, 0x1001);
    CHECK(out.outcome == Outcome::Error && out.reason == "slot number out of range");
}

// Find Location For placing a Sim by itself: the centre of its own tile, facing the first allowed
// direction (here only the Sim's own). With no facing allowed it keeps its own.
void findLocationForCentresASimOnItsTile() {
    MemoryCodeSource code;
    Instruction find = call(0x0010, T, F);
    const std::uint8_t operands[10] = {0, 0, 0x0A, 0xFE, owner::kMyData, 0x0B, 0, owner::kMyData, 0x0B, 0};
    std::copy(std::begin(operands), std::end(operands), find.operands.begin());
    code.add(kObjectGroup, 0x1000, bhav({find}));
    find.operands[3] = 0xFF;
    code.add(kObjectGroup, 0x1001, bhav({find}));
    SmallWorld w;
    ts2::sim::SimObject& sim = *w.world.find(5);
    sim.tile = ts2::sim::Tile{3, 4, 1};
    sim.x = 3 * 65536 + 100;
    sim.y = 4 * 65536 + 60000;
    sim.data[1] = 2;
    Vm vm(code, {}, &w.world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    CHECK(sim.x == 3 * 65536 + 32768 && sim.y == 4 * 65536 + 32768 && sim.data[1] == 2);
    sim.data[1] = 3;
    CHECK(vm.run(sim, 0x1001).outcome == Outcome::True && sim.data[1] == 3);
    // Mode 1 takes the stack object out of the slot it was in and out of the world. It keeps the
    // object's use count and data 0x08 bit 0x20: a book put away waits for its reader to finish.
    Instruction stay = call(0x0010, T, F);
    stay.operands = {1, 0, 0x02};
    code.add(kObjectGroup, 0x1002, bhav({stay}));
    sim.thread.stackObjectId = 2;
    auto& held = *w.world.find(2);
    sim.slots.assign(2, 0);
    sim.slots[0] = held.id;
    held.data[2] = sim.id;
    held.data[3] = 0;
    held.data[8] = 0x120;
    held.data[0x3E] = 1;
    CHECK(vm.run(sim, 0x1002).outcome == Outcome::True && held.x == ts2::sim::kOffLot && held.y == ts2::sim::kOffLot && !held.tile);
    CHECK(sim.slots[0] == 0 && held.data[2] == 0 && held.data[3] == -1);
    CHECK(held.data[8] == 0x20 && held.data[0x3E] == 1 && held.data[0x1D] == -1);
    // A Sim taken out of the world takes what it wears with it, still worn and in no room.
    held.x = sim.x;
    held.y = sim.y;
    held.data[0x1D] = sim.data[0x1D] = 4;
    sim.slots[0] = held.id;
    held.data[2] = sim.id;
    held.data[3] = 0;
    sim.thread.stackObjectId = sim.id;
    CHECK(vm.run(sim, 0x1002).outcome == Outcome::True && sim.x == ts2::sim::kOffLot && sim.data[0x1D] == -1);
    CHECK(sim.slots[0] == held.id && held.data[2] == sim.id && held.x == ts2::sim::kOffLot && held.y == ts2::sim::kOffLot &&
          held.data[0x1D] == -1);
}

// Find Location For "on level ground" (flag 0x10) clears bit 0x100 of the placed object's data 0x2A
// when it finds a place, and leaves the data as it was when it finds none.
void findLocationForOnLevelGroundClearsAPlacementBit() {
    MemoryCodeSource code;
    Instruction find = call(0x0010, T, F);
    const std::uint8_t operands[10] = {0, 0, 0x1A, 0, owner::kMyData, 0x0B, 0, owner::kMyData, 0x0B, 0};
    std::copy(std::begin(operands), std::end(operands), find.operands.begin());
    code.add(kObjectGroup, 0x1000, bhav({find}));
    find.operands[3] = 0x55;  // only diagonal turns allowed
    code.add(kObjectGroup, 0x1001, bhav({find}));
    SmallWorld w;
    ts2::sim::SimObject& sim = *w.world.find(5);
    sim.tile = ts2::sim::Tile{3, 4, 1};
    sim.x = 3 * 65536 + 32768;
    sim.y = 4 * 65536 + 32768;
    sim.data[0x2A] = 0x0181;
    Vm vm(code, {}, &w.world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True && sim.data[0x2A] == 0x0081);
    sim.data[0x2A] = 0x0181;
    sim.data[1] = 0;
    sim.data[0x17] = 2;  // a Sim that never faces diagonally: nowhere to go
    CHECK(vm.run(sim, 0x1001).outcome == Outcome::False && sim.data[0x2A] == 0x0181);
}

void findLocationForSkipsDiagonalWallsAndLockedTiles() {
    MemoryCodeSource code;
    Instruction find = call(0x0010, T, F);
    const std::uint8_t operands[10] = {0, 0, 0x0E, 0xFE, owner::kMyData, 0x0B, 0, owner::kMyData, 0x0B, 0};
    std::copy(std::begin(operands), std::end(operands), find.operands.begin());
    code.add(kObjectGroup, 0x1000, bhav({find}));
    find.operands[2] = 0x0A;
    code.add(kObjectGroup, 0x1001, bhav({find}));
    SmallWorld w;
    ts2::sim::SimObject& sim = *w.world.find(5);
    const auto stand = [&] {
        sim.tile = ts2::sim::Tile{3, 4, 1};
        sim.x = 3 * 65536 + 32768;
        sim.y = 4 * 65536 + 32768;
        sim.level = 1;
    };
    const auto at = [&](int x, int y) { return sim.x >> 16 == x && sim.y >> 16 == y; };
    w.world.setLockedTile([](int, int y, int x) { return std::optional<bool>(x == 3 && y == 4); });
    Vm vm(code, {}, &w.world);
    stand();
    CHECK(vm.run(sim, 0x1001).outcome == Outcome::True && at(3, 4));
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True && !at(3, 4));
    w.world.setLockedTile({});
    ts2::sim::WallTiles walls;
    walls.add(0, 3, 4, 4, 5);
    w.world.setWalls(walls);
    stand();
    CHECK(vm.run(sim, 0x1001).outcome == Outcome::True && !at(3, 4));
}

// A Sim reset leaves a standing Sim in its slot and moves a seated one out of it, keeping its
// facing, to the first tile the search finds: its own when nothing is in the way, else the next.
void aSimResetMovesASeatedSimOutOfItsSlot() {
    SmallWorld w;
    ts2::sim::SimObject& sim = *w.world.find(5);
    ts2::sim::SimObject& chair = *w.world.find(3);
    chair.slots.assign(1, 0);
    chair.data[0x1C] = 1;  // capacity
    MemoryCodeSource code;
    ts2::slot::Entry anyHeight;
    anyHeight.containerKind = 13;
    code.addObjectType(kObjectGroup, typed(kChairGuid), {}, {anyHeight});
    sim.data[4] = 1;
    const auto seat = [&] {
        chair.slots[0] = sim.id;
        sim.data[2] = chair.id;
        sim.data[3] = 0;
        sim.x = 3 * 65536 + 100;
        sim.y = 4 * 65536 + 60000;
        sim.level = 1;
        sim.tile.reset();
        sim.data[1] = 3;
    };
    ts2::sim::SimRandom rng{1};
    seat();
    ts2::sim::placeAfterReset(w.world, sim, code, rng);
    CHECK(chair.slots[0] == sim.id && sim.data[2] == chair.id && sim.data[3] == 0 && sim.x == 3 * 65536 + 100);
    seat();
    sim.personData[0] = 1;  // Sitting?
    ts2::sim::placeAfterReset(w.world, sim, code, rng);
    CHECK(chair.slots[0] == 0 && sim.data[2] == 0 && sim.data[3] == -1);
    CHECK(sim.x == 3 * 65536 + 32768 && sim.y == 4 * 65536 + 32768 && sim.tile && sim.data[1] == 3);
    // A standing Sim that no longer fits the slot leaves it too, and the tile in the way is passed by.
    w.world.setObjectInTheWay([](const ts2::sim::SimObject&, float x, float y, std::int32_t, std::int16_t, float) {
        return static_cast<int>(x) == 3 && static_cast<int>(y) == 4;
    });
    seat();
    sim.personData[0] = 0;
    sim.data[0x1B] = 2;  // bigger than the chair holds
    ts2::sim::placeAfterReset(w.world, sim, code, rng);
    CHECK(chair.slots[0] == 0 && sim.data[2] == 0 && sim.tile && !(sim.tile->x == 3 && sim.tile->y == 4) && sim.data[1] == 3);
    sim.data[0x1B] = 0;
    const auto stays = [&](const ts2::sim::SlotRefuser& refuses = {}) {
        seat();
        ts2::sim::placeAfterReset(w.world, sim, code, rng, refuses);
        return chair.slots[0] == sim.id && sim.data[2] == chair.id;
    };
    CHECK(stays());
    CHECK(!stays([](ts2::sim::SimObject&, const ts2::sim::SimObject&, std::int16_t) { return true; }));
    sim.data[4] = 0;
    CHECK(!stays());
    sim.data[4] = 1;
    sim.data[0x2A] = 8;
    chair.data[1] = 2;
    CHECK(!stays());
    chair.data[1] = 3;
    CHECK(stays());
}

void aSimResetBringsASimBackToTheLotsMiddle() {
    SmallWorld w;
    ts2::sim::SimObject& sim = *w.world.find(5);
    MemoryCodeSource code;
    ts2::sim::SimRandom rng{1};
    sim.x = sim.y = ts2::sim::kOffLot;
    sim.level = 1;
    ts2::sim::placeAfterReset(w.world, sim, code, rng);
    CHECK(sim.x == ts2::sim::kOffLot);
    w.world.setRooms(ts2::sim::RoomMap(squareRoom(false)));
    ts2::sim::placeAfterReset(w.world, sim, code, rng);
    CHECK(sim.x == 3 * 65536 + 32768 && sim.y == 3 * 65536 + 32768 && sim.level == 1 && sim.tile);
    w.world.setObjectInTheWay([](const ts2::sim::SimObject&, float, float, std::int32_t, std::int16_t, float) { return true; });
    sim.x = 7 * 65536;
    ts2::sim::placeAfterReset(w.world, sim, code, rng);
    CHECK(sim.x == 3 * 65536 + 32768 && sim.y == 3 * 65536 + 32768);
}

// A Sim reset leaves no object named as the current or running interaction's, so an id the
// interaction's object had can't point at another object later.
void aSimResetForgetsItsInteractionObject() {
    SmallWorld w;
    ts2::sim::SimObject& sim = *w.world.find(5);
    MemoryCodeSource code;
    ts2::sim::ObjectType type;
    type.definition = sim.definition;
    ts2::sim::SimRandom rng{1};
    sim.personData[0x15] = 5;
    sim.personData[0x50] = 596;
    sim.personData[0x66] = 5;
    sim.personData[0x67] = 596;
    sim.personData[0x9D] = 0;
    for (const std::size_t field : {0x21, 0xA6, 0xA4, 0x47, 0x6E, 0x49}) {
        sim.personData[field] = 100;
    }
    ts2::sim::resetSim(w.world, sim, type, code, rng);
    CHECK(sim.personData[0x50] == 0 && sim.personData[0x66] == 0 && sim.personData[0x67] == 0);
    CHECK(sim.personData[0x4B] == 0 && sim.personData[0x4E] == 0 && sim.personData[0x1A] == 0);
    CHECK(sim.personData[0x15] == -1 && sim.personData[0x21] == 0 && sim.personData[0xA6] == 0);
    CHECK(sim.personData[0xA4] == 0 && sim.personData[0x47] == 0 && sim.personData[0x6E] == 0 && sim.personData[0x49] == 0);
    ts2::sim::resetSim(w.world, sim, type, code, rng);
    CHECK(sim.simResets == 2);
    // A reset between a dresser's choice and the change keeps the worn outfit.
    sim.personData[0x08] = 2;
    ts2::sim::resetSim(w.world, sim, type, code, rng);
    CHECK(sim.personData[0x08] == 0);
    sim.wornOutfit = std::int16_t{8};
    sim.personData[0x08] = 2;
    ts2::sim::resetSim(w.world, sim, type, code, rng);
    CHECK(sim.personData[0x08] == 8);
}

// A reset takes a Sim's pushed walk sets off, except, while the Sim is in a container, those pushed
// to stay. The entry its walks last took goes with its set.
void aSimResetTakesItsWalkSetsOff() {
    SmallWorld w;
    ts2::sim::SimObject& sim = *w.world.find(5);
    MemoryCodeSource code;
    ts2::sim::ObjectType type;
    type.definition = sim.definition;
    ts2::sim::SimRandom rng{1};
    const auto push = [&] {
        sim.walkSets.assign(2, {});
        sim.walkSets[0].staysInContainer = true;
        sim.walkEntry = 4;
    };
    push();
    sim.data[2] = 0;
    ts2::sim::resetSim(w.world, sim, type, code, rng);
    CHECK(sim.walkSets.empty() && sim.walkEntry == ts2::sim::kNoWalkEntry);
    push();
    sim.walkEntry = 2;
    auto& chair = w.world.create(kObjectGroup, typed(0x52525252));
    sim.data[2] = chair.id;
    ts2::sim::resetSim(w.world, sim, type, code, rng);
    CHECK(sim.walkSets.size() == 1 && sim.walkSets[0].staysInContainer && sim.walkEntry == 2);
}

void savedRoutesComeBack() {
    Instruction go;
    go.opcode = 0x002D;
    go.trueTarget = T;
    go.falseTarget = F;
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(0x1000, ts2::sim::kPersonType));
    code.addObjectType(kObjectGroup, typed(0x7C4));
    code.addObjectType(kObjectGroup, typed(0x2000));
    for (const std::uint16_t tree : {std::uint16_t{0x1100}, std::uint16_t{0x1101}, std::uint16_t{0x1102}}) {
        code.add(kObjectGroup, tree, bhav({tree == 0x1101 ? expr(owner::kMyPersonData, 0xF0, op::kAssign, owner::kLiteral, 1, T, T) : go}));
    }
    ts2::content::Lot lot;
    std::uint16_t index = 0;
    for (const std::uint32_t guid : {0x1000u, 0x7C4u, 0x2000u}) {
        ts2::objt::Entry entry;
        entry.guid = guid;
        entry.index = ++index;
        lot.types.entries.push_back(entry);
        ts2::content::LotObject saved;
        saved.id = index;
        saved.type = entry;
        saved.state.tail.emplace();
        lot.objects.push_back(saved);
    }
    for (const std::int16_t tree : {std::int16_t{0x1100}, std::int16_t{0x1101}, std::int16_t{0x1102}}) {
        ts2::xobj::StackFrame frame;
        frame.codeOwner = 1;
        frame.treeId = tree;
        lot.objects[0].state.tail->stack.push_back(frame);
    }
    lot.savedDestinations[1] = {2, 3, 2, 9, 0xFFFF};
    lot.savedDestinations[3] = {2};
    lot.savedRoutePauses[1] = {5, 6, 7, 0xFFFF};
    ts2::lotrecords::RouteObject outer, inner, aside;
    outer.tree = 0x1100;
    inner.tree = 0x1102;
    aside.target = 2;
    const auto resumed = [&](std::vector<ts2::lotrecords::RouteObject> routes) {
        lot.savedRoutes[1] = std::move(routes);
        ts2::sim::World world;
        ts2::sim::buildWorld(lot, code, world);
        const auto* sim = world.find(1);
        CHECK(sim != nullptr && sim->destinations == std::vector<std::int16_t>{2} && world.find(3)->destinations.empty());
        return sim != nullptr ? sim->thread.frames : std::vector<ts2::sim::Frame>{};
    };
    auto frames = resumed({outer, inner});
    CHECK(frames.size() == 3 && frames[0].resumedRoute && !frames[1].resumedRoute && frames[2].resumedRoute);
    CHECK(frames.size() == 3 && frames[1].callerReruns && !frames[2].callerReruns && !frames[0].resumedPause && frames[2].resumedPause);
    lot.objects[0].state.tail->stack.pop_back();
    frames = resumed({outer, aside});
    CHECK(frames.size() == 2 && frames[0].resumedRoute && frames[1].callerReruns);
    CHECK(frames.size() == 2 && frames[0].resumedPause == (std::array<std::int16_t, 4>{5, 6, 7, -1}));
}

void aSavedSubInteractionEndsWhenItReturns() {
    Instruction idle;
    idle.opcode = 0x0011;
    idle.trueTarget = T;
    idle.falseTarget = F;
    idle.operands[4] = 1;
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(0x1000, ts2::sim::kPersonType));
    code.addObjectType(kLampGroup, typed(0x2000));
    code.add(kObjectGroup, 0x1100, bhav({idle}));
    code.add(kObjectGroup, 0x1101, bhav({expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 1, F, F)}));
    ts2::content::Lot lot;
    std::uint16_t index = 0;
    for (const std::uint32_t guid : {0x1000u, 0x2000u}) {
        ts2::objt::Entry entry;
        entry.guid = guid;
        entry.index = ++index;
        lot.types.entries.push_back(entry);
        ts2::content::LotObject saved;
        saved.id = index;
        saved.type = entry;
        saved.state.tail.emplace();
        lot.objects.push_back(saved);
    }
    auto& sim = lot.objects[0].state;
    auto& person = sim.person.emplace();
    person.personData.assign(0x100, 0);
    person.personData[0x15] = 7;
    person.personData[0x50] = 9;
    person.personData[0x67] = person.personData[0x9D] = 2;
    auto& getIn = person.state.runningSub.emplace();
    getIn.actor = 1;
    getIn.target = 2;
    getIn.tree = 0x1101;
    getIn.id = 5;
    person.state.runs = {{1, 1, false}, {2, 2, false}};
    for (const std::int16_t tree : {std::int16_t{0x1100}, std::int16_t{0x1101}}) {
        ts2::xobj::StackFrame frame;
        frame.codeOwner = 1;
        frame.treeId = tree;
        frame.value2 = tree == 0x1101 ? 2 : 1;
        sim.tail->stack.push_back(frame);
    }
    const auto over = [](const ts2::sim::SimObject& s) {
        return !s.runningSub && s.personData[0x9D] == 0 && s.personData[0x66] == 7 && s.personData[0x67] == 9;
    };
    ts2::sim::TypeOwners owners;
    owners.indexByGroup[kObjectGroup] = 1;
    for (const std::uint16_t count : {std::uint16_t{1}, std::uint16_t{0}, std::uint16_t{2}}) {
        person.state.subStartCount = count;
        ts2::sim::World world;
        ts2::sim::buildWorld(lot, code, world);
        auto& loaded = *world.find(1);
        CHECK(loaded.runningSub && loaded.thread.frames.size() == 2 && loaded.thread.frames[1].inUseList);
        const auto record = ts2::sim::objectRecord(sim, loaded, owners);
        CHECK(record.person->state.runningSub && record.person->state.subStartCount == 1 && record.tail->stack.at(0).value3 == 0);
        Vm vm(code, {}, &world);
        CHECK(vm.resume(loaded).outcome == Outcome::False && over(loaded) && !ts2::sim::forgetObject(loaded, 2));
        CHECK(ts2::sim::objectRecord(sim, loaded, owners).person->state.subStartCount == 0);
    }
    sim.tail->stack.pop_back();
    person.state.runs.pop_back();
    ts2::sim::World world;
    ts2::sim::buildWorld(lot, code, world);
    CHECK(over(*world.find(1)));
}

// A lot's saved walk sets come back onto the Sim and go into the next save the same.
void savedWalkSetsComeBack() {
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(0x1000, ts2::sim::kPersonType));
    ts2::content::Lot lot;
    ts2::objt::Entry entry;
    entry.guid = 0x1000;
    entry.index = 1;
    lot.types.entries.push_back(entry);
    ts2::content::LotObject saved;
    saved.id = 1;
    saved.type = entry;
    lot.objects.push_back(saved);
    constexpr std::uint32_t kStays = ts2::cobject::kWalkSetStays;
    ts2::cobject::SavedWalks walks;
    walks.entry = 4;
    walks.sets = {{2 | kStays, {{"a-sneak", 1.0f}}}, {3 | kStays, {{"a-sneakRun", 1.7f}}}, {4, {}}, {5, {{"a-run", 1.0f}}}, {6, {}}};
    lot.savedWalks[1] = walks;
    ts2::sim::World world;
    ts2::sim::buildWorld(lot, code, world);
    const auto* sim = world.find(1);
    CHECK(sim != nullptr && sim->walkSets.size() == 2 && sim->walkSets[0].staysInContainer && !sim->walkSets[1].staysInContainer);
    CHECK(sim != nullptr && sim->walkEntry == 4);
    if (sim == nullptr) {
        return;
    }
    ts2::cobject::Record record;
    record.chain = ts2::cobject::Chain::Person;
    const auto part = ts2::sim::lot_save_detail::sceneRecord(record, *sim, world, 0, nullptr).locomotable;
    CHECK(part.value == 4 && part.sets.size() == 4);
    if (part.sets.size() == 4) {
        CHECK(part.sets[0].id == (2 | kStays) && part.sets[1].id == (3 | kStays) && part.sets[2].id == 4 && part.sets[3].id == 5);
        CHECK(part.sets[1].clips.size() == 1 && part.sets[1].clips[0].first == "a-sneakRun_anim" &&
              part.sets[1].clips[0].second == std::bit_cast<std::uint32_t>(1.7f));
    }
    // An entry past the list is the Sim's own run, as a new Sim has it.
    lot.savedWalks[1] = {0xFFFFFFFF, {}};
    ts2::sim::World other;
    ts2::sim::buildWorld(lot, code, other);
    CHECK(other.find(1) != nullptr && other.find(1)->walkEntry == ts2::sim::kOwnRunEntry && other.find(1)->walkSets.empty());
}

void theLastClipComesBackAndIsSaved() {
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(0x1000, ts2::sim::kPersonType));
    ts2::content::Lot lot;
    ts2::objt::Entry entry;
    entry.guid = 0x1000;
    entry.index = 1;
    lot.types.entries.push_back(entry);
    ts2::content::LotObject saved;
    saved.id = 1;
    saved.type = entry;
    lot.objects.push_back(saved);
    lot.savedLastClips[1] = {126573, 126339, 0.0f};
    lot.savedClock = 126689;
    ts2::sim::World world;
    ts2::sim::buildWorld(lot, code, world);
    auto* sim = world.find(1);
    CHECK(sim != nullptr && sim->lastClip.has_value() && sim->lastFoot == 0);
    if (sim == nullptr || !sim->lastClip) {
        return;
    }
    const double now = world.clockMs();
    CHECK(sim->lastClip->endMs == now - 116 && sim->lastClip->fadeOutMs == now - 350 && !sim->lastClip->walkGoneMs);

    ts2::cobject::Record record;
    record.chain = ts2::cobject::Chain::Person;
    record.animatable.settings = {1, 2, 3, 4, 5, 0xFFDF9429, 0xDEF0BD4C};
    ts2::sim::lot_save_detail::ClipHandles handles;
    handles.savedTick = 126689;
    using Settings = std::array<std::uint32_t, 7>;
    const auto written = [&](double at) -> Settings {
        return ts2::sim::lot_save_detail::sceneRecord(record, *sim, world, at, nullptr, &handles).animatable.settings;
    };
    CHECK((written(now) == Settings{0, 0, 126573, 126339, 0, 0xFFDF9429, 0xDEF0BD4C}));
    CHECK(written(now + 1000)[2] == 125573);
    sim->lastClip.reset();
    sim->lastFoot = 0.5f;
    sim->lastStarted = "a-stairs-up-stop-R";
    CHECK((written(now) == Settings{0, 0, 0x7FFFFF00, 0x7FFFFF00, std::bit_cast<std::uint32_t>(0.5f), 0xFF5F9C91, 0x649E7725}));

    lot.savedLastClips[1] = {ts2::cobject::SavedLastClip::kNoTick, ts2::cobject::SavedLastClip::kNoTick, 7.0f};
    ts2::sim::World other;
    ts2::sim::buildWorld(lot, code, other);
    CHECK(other.find(1) != nullptr && !other.find(1)->lastClip && other.find(1)->lastFoot == 0.5f);
}

// A Sim who goes takes its head slot holder with it, and what the holder holds goes too. A Sim in
// an NPC template's slot is taken out and reset instead.
void removedObjectsTakeWhatTheirSlotsHold() {
    SmallWorld w;
    ts2::sim::SimObject& sim = *w.world.find(5);
    ts2::sim::SimObject& holder = *w.world.find(2);
    ts2::sim::SimObject& held = *w.world.find(4);
    const auto put = [](ts2::sim::SimObject& object, ts2::sim::SimObject& container, std::int16_t slot) {
        container.slots.resize(std::max<std::size_t>(container.slots.size(), static_cast<std::size_t>(slot) + 1), 0);
        container.slots[static_cast<std::size_t>(slot)] = object.id;
        object.data[2] = container.id;
        object.data[3] = slot;
    };
    put(holder, sim, 2);
    put(held, holder, 0);
    int resets = 0;
    const auto reset = [&](ts2::sim::SimObject&) { ++resets; };
    w.world.remove(sim);
    ts2::sim::removeSlotContents(w.world, reset);
    CHECK(holder.removed && held.removed && !w.world.find(6)->removed && resets == 0);

    ts2::sim::SimObject& npcTemplate = w.world.create(kObjectGroup, typed(0x10101010, 0x10));
    ts2::sim::SimObject& other = *w.world.find(7);
    put(other, npcTemplate, 0);
    w.world.remove(npcTemplate);
    ts2::sim::removeSlotContents(w.world, reset);
    CHECK(!other.removed && other.data[2] == 0 && other.data[3] == -1 && npcTemplate.slots[0] == 0 && resets == 1);

    for (const bool takenOut : {false, true}) {
        ts2::sim::SimObject& platter = w.world.create(kObjectGroup, typed(0x10101011));
        ts2::sim::SimObject& food = w.world.create(kObjectGroup, typed(0x10101012));
        put(food, platter, 0);
        w.world.addPendingArchive({w.world.nextArchiveId(0), 0, {{platter.definition.guid(), {platter.id}}, {food.definition.guid(), {food.id}}}});
        w.world.remove(platter);
        if (takenOut) {
            w.world.restoreKept(platter);
        }
        ts2::sim::removeSlotContents(w.world, reset);
        CHECK(platter.keptForArchive != takenOut && food.keptForArchive != takenOut && food.removed != takenOut);
        CHECK(ts2::sim::slotHolder(w.world, food) == platter.id);
    }
}

// Johnny's drop: the stack object goes next to the Sim in local 0, whose own tile isn't empty.
void findLocationForSkipsTheSimsTile() {
    MemoryCodeSource code;
    Instruction find = call(0x0010, T, F);
    const std::uint8_t operands[10] = {2, 0, 0x0D, 0, owner::kStackObjectId, 0, 0, owner::kLocal, 0, 0};
    std::copy(std::begin(operands), std::end(operands), find.operands.begin());
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kLocal, 0, op::kAssign, owner::kMyData, 0x0B, 1, E),
        find,
    }, 0, 1));
    SmallWorld w;
    ts2::sim::SimObject& sim = *w.world.find(5);
    sim.tile = ts2::sim::Tile{3, 4, 1};
    sim.x = 3 * 65536 + 32768;
    sim.y = 4 * 65536 + 32768;
    sim.thread.stackObjectId = 2;
    Vm vm(code, {}, &w.world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    const ts2::sim::SimObject& placed = *w.world.find(2);
    CHECK(placed.x == 2 * 65536 + 32768 && placed.y == 4 * 65536 + 32768);
    CHECK(placed.tile && placed.tile->x == 2 && placed.tile->y == 4);
    CHECK(placed.data[1] >= 0 && placed.data[1] < 8);

    ts2::sim::SimObject& other = *w.world.find(1);
    const auto takesTileWith = [&](std::uint8_t level, std::int16_t placementFlags, std::int16_t surfaceFlags) {
        other.tile = ts2::sim::Tile{2, 4, level};
        other.data[8] = placementFlags;
        other.data[0x2A] = surfaceFlags;
        CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
        return placed.x >> 16 == 2 && placed.y >> 16 == 4;
    };
    CHECK(!takesTileWith(1, 0, 0));
    CHECK(takesTileWith(2, 0, 0));
    CHECK(takesTileWith(1, 0x02, 0));
    CHECK(takesTileWith(1, 0x04, 0));
    CHECK(takesTileWith(1, 0, 0x2000));
}

void findLocationForNeedsItsReferenceToTakeAnObjectAway() {
    MemoryCodeSource code;
    SmallWorld w;
    ts2::sim::SimObject& placed = *w.world.find(2);
    placed.x = placed.y = 32768;
    const auto takeAway = [&](std::uint8_t reference) {
        Instruction find = call(0x0010, T, F);
        const std::uint8_t operands[10] = {1, 0, 0x08, 0, owner::kLiteral, 2, 0, owner::kLiteral, reference, 0};
        std::copy(std::begin(operands), std::end(operands), find.operands.begin());
        code.add(kObjectGroup, 0x1000, bhav({find}));
        Vm vm(code, {}, &w.world);
        return vm.run(*w.controller, 0x1000).outcome;
    };
    CHECK(takeAway(99) == Outcome::Error && placed.x == 32768);
    CHECK(takeAway(1) == Outcome::True && placed.x == ts2::sim::kOffLot);
}

void findLocationForTakesEveryPartOutOfTheWorld() {
    constexpr std::int32_t kSpot = 5 * 65536 + 32768;
    MemoryCodeSource code;
    SmallWorld w;
    const auto part = [&](std::uint32_t guid, std::uint16_t subIndex) -> ts2::sim::SimObject& {
        auto d = typed(guid);
        d.fields[ts2::objd::field::kMultiTileMasterId] = 3;
        d.fields[ts2::objd::field::kMultiTileSubIndex] = subIndex;
        return w.world.create(kObjectGroup, d);
    };
    auto& lead = part(0x0B000001, 0);
    auto& side = part(0x0B000002, 1);
    auto& other = part(0x0B000003, 0);
    lead.data[ts2::sim::kLeadTileField] = side.data[ts2::sim::kLeadTileField] = lead.id;
    other.data[ts2::sim::kLeadTileField] = other.id;
    for (auto* o : {&lead, &other}) {
        ts2::sim::snapTo(w.world, *o, {kSpot, kSpot, 1, std::int16_t{2}});
    }
    Instruction find = call(0x0010, T, F);
    const std::uint8_t operands[10] = {1, 0, 0x08, 0, owner::kLiteral, static_cast<std::uint8_t>(side.id), 0, owner::kLiteral, 1, 0};
    std::copy(std::begin(operands), std::end(operands), find.operands.begin());
    code.add(kObjectGroup, 0x1000, bhav({find}));
    Vm vm(code, {}, &w.world);
    CHECK(side.x != ts2::sim::kOffLot);
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
    CHECK(lead.x == ts2::sim::kOffLot && side.x == ts2::sim::kOffLot && other.x == kSpot);
}

// Find Location For flag 0x40 (the flies around a reference) starts in front of the reference: the walk
// goes round from its facing, and a start tile that isn't that way from the reference's position gives
// way to the tile in front, while one that is stays.
void findLocationForStartsInFrontOfTheReference() {
    MemoryCodeSource code;
    Instruction find = call(0x0010, T, F);
    find.operands[0] = 2;
    find.operands[2] = 0x40;
    code.add(kObjectGroup, 0x1000, bhav({find}));
    find.operands[2] = 0x42;
    code.add(kObjectGroup, 0x1001, bhav({find}));
    SmallWorld w;
    ts2::sim::SimObject& sim = *w.world.find(5);
    sim.tile = ts2::sim::Tile{3, 4, 1};
    sim.x = 3 * 65536 + 32768;
    sim.y = 4 * 65536 + 32768;
    sim.data[1] = 2;
    sim.thread.stackObjectId = 2;
    Vm vm(code, {}, &w.world);
    const ts2::sim::SimObject& placed = *w.world.find(2);
    // My own tile is taken, so the first step goes my way (+x) rather than the default walk's -x.
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    CHECK(placed.x == 4 * 65536 + 32768 && placed.y == 4 * 65536 + 32768);
    // My tile's centre is no direction from my position, which counts as the +x+y diagonal: facing +x
    // moves the walk in front of me, facing the diagonal keeps my tile.
    CHECK(vm.run(sim, 0x1001).outcome == Outcome::True);
    CHECK(placed.x == 4 * 65536 + 32768 && placed.y == 4 * 65536 + 32768);
    sim.data[1] = 3;
    CHECK(vm.run(sim, 0x1001).outcome == Outcome::True);
    CHECK(placed.x == 3 * 65536 + 32768 && placed.y == 4 * 65536 + 32768);
    // Facing -y from the tile's top edge: the tile's centre lies +y, so the walk moves to the tile above.
    sim.data[1] = 0;
    sim.y = 4 * 65536;
    CHECK(vm.run(sim, 0x1001).outcome == Outcome::True);
    CHECK(placed.x == 3 * 65536 + 32768 && placed.y == 3 * 65536 + 32768);
}

// Find Location For mode 3 (a car's driver placed by its portal) walks the line the reference faces,
// both ways in turn: 1 tile ahead, 1 back, 2 ahead... and never round. Mode 4 turns the line a quarter.
void findLocationForWalksTheReferencesLine() {
    MemoryCodeSource code;
    Instruction find = call(0x0010, T, F);
    find.operands[0] = 3;
    code.add(kObjectGroup, 0x1000, bhav({find}));
    find.operands[0] = 4;
    code.add(kObjectGroup, 0x1001, bhav({find}));
    SmallWorld w;
    ts2::sim::SimObject& sim = *w.world.find(5);
    sim.tile = ts2::sim::Tile{3, 4, 1};
    sim.x = 3 * 65536 + 32768;
    sim.y = 4 * 65536 + 32768;
    sim.data[1] = 2;
    sim.thread.stackObjectId = 2;
    Vm vm(code, {}, &w.world);
    const ts2::sim::SimObject& placed = *w.world.find(2);
    // My own tile is taken, so the first tile is the one ahead (+x).
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    CHECK(placed.x == 4 * 65536 + 32768 && placed.y == 4 * 65536 + 32768);
    // With that one taken too, the tile behind comes next, not the ones beside me.
    w.world.find(3)->tile = ts2::sim::Tile{4, 4, 1};
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    CHECK(placed.x == 2 * 65536 + 32768 && placed.y == 4 * 65536 + 32768);
    // Mode 4: the line +y.
    CHECK(vm.run(sim, 0x1001).outcome == Outcome::True);
    CHECK(placed.x == 3 * 65536 + 32768 && placed.y == 5 * 65536 + 32768);
}

// Jill's floor sit marker: Find Location For mode 8 puts the stack object on the first spot of global
// slot 0x37 by me that it may face, facing the slot's way (-1: my own facing on my spot, away from me
// elsewhere). An object refusing diagonals skips a spot it would face diagonally. No spots is false,
// a slot past the list is an error, and without the lot's route grid it is unsupported.
void findLocationForPlacesByAGlobalSlot() {
    MemoryCodeSource code;
    Instruction find = call(0x0010, T, F);
    find.operands = {8, 0, 0x0A, 0, owner::kStackObjectId, 0, 0, owner::kMyData, 0x0B, 0, 0x37};
    code.add(kObjectGroup, 0x1000, bhav({find}));
    code.globals.resize(0x38);
    code.globals[0x37].type = ts2::slot::kRoutingSlot;
    code.globals[0x37].routingFlags = 0x41000;
    code.globals[0x37].facing = -1;
    SmallWorld w;
    ts2::sim::SimObject& sim = *w.world.find(5);
    sim.tile = ts2::sim::Tile{3, 4, 1};
    sim.x = 3 * 65536 + 16384;
    sim.y = 4 * 65536 + 49152;
    sim.data[1] = 2;
    sim.thread.stackObjectId = 2;
    Vm vm(code, {}, &w.world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::Unsupported);

    std::vector<std::pair<float, float>> spots;
    w.world.setPlacementSpots([&](const ts2::sim::SimObject& placed, const ts2::sim::SimObject& owner, const ts2::slot::Entry& slot,
                                  std::span<const std::optional<ts2::sim::ModelBone>>) {
        CHECK(placed.id == 2 && owner.id == sim.id && &slot == &code.globals[0x37]);
        return spots;
    });
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::False);
    spots = {{3.25f, 4.75f}};
    ts2::sim::SimObject& marker = *w.world.find(2);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    CHECK(marker.x == sim.x && marker.y == sim.y && marker.data[1] == 2 && marker.tile && marker.tile->x == 3);
    spots = {{4.25f, 3.75f}, {3.25f, 2.75f}};
    marker.data[0x17] = 2;
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    CHECK(marker.x == 3 * 65536 + 16384 && marker.y == 2 * 65536 + 49152 && marker.data[1] == 0);

    code.globals[0x37].objectFlags = 0x20000;
    code.globals[0x37].bone = 0;
    code.addStrings(ts2::sim::kGlobalGroup, 0x90, {"Seat_A"});
    w.world.setModelBones([](std::int16_t, const std::string& name) -> std::optional<ts2::sim::ModelBone> {
        return name == "seat_a" ? std::optional<ts2::sim::ModelBone>({0.5f, 0.25f, 1.5f}) : std::nullopt;
    });
    const auto joint = ts2::sim::routingSlotTarget(sim, code.globals[0x37], ts2::sim::ModelBone{0.5f, 0.25f, 1.5f});
    CHECK(joint.has_value());
    std::size_t jointsSeen = 0;
    w.world.setPlacementSpots([&](const ts2::sim::SimObject&, const ts2::sim::SimObject&, const ts2::slot::Entry&,
                                  std::span<const std::optional<ts2::sim::ModelBone>> joints) {
        jointsSeen = joints.size();
        return std::vector<std::pair<float, float>>{{joint->x / 65536.0f, joint->y / 65536.0f}};
    });
    marker.data[0x17] = 0;
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    CHECK(jointsSeen == 1 && marker.x == joint->x && marker.y == joint->y && marker.data[1] == joint->facing);
    code.globals[0x37].routingFlags = 0;
    for (int again = 0; again < 8; ++again) {
        marker.data[1] = static_cast<std::int16_t>(again);
        CHECK(vm.run(sim, 0x1000).outcome == Outcome::True && marker.data[1] == joint->facing);
    }
    code.globals[0x37].routingFlags = 0x41000;

    // A part of a multi-tile object other than its lead takes its joints from the lead's model, placed
    // where the lead stands.
    std::optional<ts2::sim::ModelBone> seen;
    w.world.setPlacementSpots([&](const ts2::sim::SimObject&, const ts2::sim::SimObject&, const ts2::slot::Entry&,
                                  std::span<const std::optional<ts2::sim::ModelBone>> joints) {
        seen = joints.empty() ? std::nullopt : joints[0];
        return std::vector<std::pair<float, float>>{};
    });
    sim.data[0x13] = 2;
    vm.run(sim, 0x1000);
    const auto viaPart = seen ? ts2::sim::routingSlotTarget(sim, code.globals[0x37], seen) : std::nullopt;
    const auto viaLead = ts2::sim::routingSlotTarget(marker, code.globals[0x37], ts2::sim::ModelBone{0.5f, 0.25f, 1.5f});
    CHECK(viaPart && viaLead && std::abs(viaPart->x - viaLead->x) <= 2 && std::abs(viaPart->y - viaLead->y) <= 2 && seen->yaw == 1.5f);
    sim.data[0x13] = 0;

    find.operands[10] = 0x38;
    code.add(kObjectGroup, 0x1001, bhav({find}));
    CHECK(vm.run(sim, 0x1001).outcome == Outcome::Error);
}

// Find Location For modes 5 and 6 place by the reference's routing slot whose number is in the param
// (5) or the local (6) that bytes 10-11 name, as a carried baby is put down by its drop spot. A param or
// local past the frame's is an error, and so is a number past the reference's slots.
void findLocationForTakesTheSlotNumberFromAParamOrLocal() {
    MemoryCodeSource code;
    ts2::slot::Entry slot;
    slot.type = ts2::slot::kRoutingSlot;
    slot.facing = -1;
    code.addObjectType(kObjectGroup, typed(kFridgeGuid), {slot, slot});
    const auto& slots = code.objectType(kFridgeGuid)->routingSlots;
    Instruction find = call(0x0010, T, F);
    find.operands = {6, 0, 0x08, 0, owner::kMyData, 0x0B, 0, owner::kStackObjectId, 0, 0, 1};
    code.add(kObjectGroup, 0x1000, bhav({expr(owner::kLocal, 1, op::kAssign, owner::kLiteral, 1, 1, E), find}, 0, 2));
    find.operands[0] = 5;
    code.add(kObjectGroup, 0x1001, bhav({find}, 2));
    find.operands[10] = 4;
    code.add(kObjectGroup, 0x1002, bhav({find}, 2));
    SmallWorld w;
    ts2::sim::SimObject& sim = *w.world.find(5);
    sim.thread.stackObjectId = 2;
    const ts2::slot::Entry* seen = nullptr;
    w.world.setPlacementSpots([&](const ts2::sim::SimObject&, const ts2::sim::SimObject&, const ts2::slot::Entry& s,
                                  std::span<const std::optional<ts2::sim::ModelBone>>) {
        seen = &s;
        return std::vector<std::pair<float, float>>{{3.5f, 4.5f}};
    });
    Vm vm(code, {}, &w.world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True && seen == &slots[1]);
    CHECK(sim.x == 3 * 65536 + 32768 && sim.y == 4 * 65536 + 32768);
    const std::array<std::int16_t, 2> first{0, 0}, second{0, 1}, past{0, 2};
    CHECK(vm.run(sim, 0x1001, first).outcome == Outcome::True && seen == &slots[0]);
    CHECK(vm.run(sim, 0x1001, second).outcome == Outcome::True && seen == &slots[1]);
    CHECK(vm.run(sim, 0x1001, past).outcome == Outcome::Error);
    CHECK(vm.run(sim, 0x1002, first).outcome == Outcome::Error);
}

// Make New Character adds a neighbor with the age, gender and species from my locals and puts its id
// in the stack object's array 0. Ids: the first free one from the counter (one past the highest),
// or, past the neighbor count, the first gap from 1.
void makeNewCharacterAddsANeighbor() {
    constexpr std::uint32_t kTemplatePerson = 0x7FD96B54, kTemplateDog = 0x0F83C946;
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(kTemplatePerson, 0x10));
    code.addObjectType(kObjectGroup, typed(kTemplateDog, 0x10));
    Instruction make = primitiveCall(0x0013, T, F);
    make.operands = {0, 0, 1, 0, 0, 0, 0, 0, 0, 0x00, 0, 0, 0, 0, 2, 0};  // skin, age, gender, ..., species
    SmallWorld w;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {3, 8};
    w.world.setNeighborhood(hood);
    w.controller->arrays.assign(1, {7, 7});
    auto wants = std::make_shared<ts2::content::WantDefinitions>();
    wants->aspirationLevels[ts2::sim::wantAgeCode(19)] = {-2000, -1000, 700, 900, 1000, 1500, 2000};
    w.world.setWantDefinitions(wants);
    // Human first names and surnames, by gender. The pets' tables are missing.
    w.world.setNameTables({{0x96, {"Ted"}}, {0x97, {"Ann", "Brittany"}}, {0x98, {"Smith"}}, {0xCC, {"Wendland"}}});
    // The human tables in other languages too: a German list for the surnames alone.
    w.world.setLanguageNameTables({{0x96, {{"Ted"}}}, {0x97, {{"Ann", "Brittany"}}}, {0x98, {{"Smith"}}}, {0xCC, {{"Wendland"}, {}, {}, {"Scheuer"}}}});
    // 2026-10-16 13:28:30, past one wrap of the 29-bit count.
    w.world.setGuidClock([] { return std::int64_t{0x37DE4D7E}; });
    Vm vm(code, {}, &w.world);
    auto make1 = [&](std::int16_t age, std::int16_t gender, std::int16_t species) {
        code.add(kObjectGroup, 0x1001, bhav({
            expr(owner::kLocal, 0, op::kAssign, owner::kLiteral, static_cast<std::uint16_t>(age), 1, E),
            expr(owner::kLocal, 1, op::kAssign, owner::kLiteral, static_cast<std::uint16_t>(gender), 2, E),
            expr(owner::kLocal, 2, op::kAssign, owner::kLiteral, static_cast<std::uint16_t>(species), 3, E),
            expr(owner::kStackObjectId, 0, op::kAssign, owner::kLiteral, 1, 4, E),
            make,
        }, 0, 3));
        return vm.run(*w.controller, 0x1001);
    };
    CHECK(make1(0x40, 1, 0).outcome == Outcome::True);
    CHECK(w.controller->arrays[0] == std::vector<std::int16_t>{9});
    const auto* made = w.world.neighbor(9);
    CHECK(made != nullptr && made->personData[0x3A] == 19 && made->personData[0xAF] == 1 && made->personData[0x41] == 1);
    CHECK(w.world.neighborPersonValue(9, 0xA0) == 0 && w.world.neighborPersonValue(9, 0xA2) == 70);
    // She is named from the female tables. A dog gets no names without the pets' tables.
    CHECK(w.world.neighborFirstName(9) && !w.world.neighborFirstName(9)->empty() && w.world.neighborSurname(9) == "Wendland");
    // Her names in every language: the German surname, US English's elsewhere.
    const auto* names = w.world.neighborLanguageNames(9);
    CHECK(names != nullptr && names->size() == 44 && (*names)[0].first == *w.world.neighborFirstName(9) && (*names)[0].second == "Wendland" &&
          (*names)[3].second == "Scheuer" && (*names)[2].second == "Wendland" && (*names)[43].first == (*names)[0].first);
    CHECK(make1(4, 2, 1).outcome == Outcome::True && w.controller->arrays[0] == std::vector<std::int16_t>{10});
    made = w.world.neighbor(10);
    CHECK(made != nullptr && made->personData[0x3A] == 16 && made->personData[0x41] == 0 && made->personData[0xBA] == 1);
    CHECK(!w.world.neighborFirstName(10) && !w.world.neighborSurname(10) && w.world.neighborLanguageNames(10) == nullptr);
    // Each new Sim is a person made from its species' template, under a GUID of its own.
    const auto* person = code.objectType(w.world.neighbor(9)->guid);
    const auto* dog = code.objectType(made->guid);
    CHECK(person != nullptr && dog != nullptr && person != dog);
    // Its low 29 bits are the clock's count, and the second Sim's, made in the same second, one past it.
    CHECK((w.world.neighbor(9)->guid & 0x1FFFFFFF) == 0x17DE4D7E && (made->guid & 0x1FFFFFFF) == 0x17DE4D7F);
    CHECK(person->definition.field(0x09) == 2 && person->definition.guid() == w.world.neighbor(9)->guid);
    CHECK(person->definition.field(0x1D) == person->definition.field(0x0E) && person->definition.field(0x1E) == person->definition.field(0x0F));
    CHECK((static_cast<std::uint32_t>(person->definition.field(0x47)) << 16 | person->definition.field(0x46)) == kTemplatePerson);
    CHECK((static_cast<std::uint32_t>(dog->definition.field(0x47)) << 16 | dog->definition.field(0x46)) == kTemplateDog);
    CHECK(make1(8, 1, 3).outcome == Outcome::False);  // no cat template
    CHECK(hood->neighborIds.size() == 2);  // the saved neighborhood itself is untouched
    CHECK(make1(8, 1, 4).outcome == Outcome::Error);  // species out of range
    w.controller->arrays.clear();
    CHECK(make1(8, 1, 0).outcome == Outcome::Error);  // no object arrays

    // "Add to family" (Generic Sims Call 4): neighbor 9 (the stack object) joins family 32767, which
    Instruction add = primitiveCall(0x0001, T, F);
    add.operands[0] = 0x04;
    code.add(kObjectGroup, 0x1002, bhav({
        expr(owner::kStackObjectId, 0, op::kAssign, owner::kLiteral, 9, 1, E),
        expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 32767, 2, E),
        add,
    }));
    CHECK(vm.run(*w.controller, 0x1002).outcome == Outcome::True);
    CHECK(w.world.neighborPersonValue(9, 0x3D) == 32767 && w.world.hasFamily(32767));
    CHECK(vm.run(*w.controller, 0x1002).outcome == Outcome::True);
    CHECK(w.world.neighborPersonValue(9, 0x3D) == 32767 && w.world.hasFamily(32767));
}

const std::string kLight = "00000001-0000-0000-0000-000000000000", kMedium = "00000002-0000-0000-0000-000000000000",
                  kMediumDark = "00000003-0000-0000-0000-000000000000", kDark = "00000004-0000-0000-0000-000000000000",
                  kAlien = "6baf064a-85ad-4e37-8d81-a987e9f8da46";
const std::string kBlack = "00000001-0000-0000-0000-000000000000", kBlond = "00000003-0000-0000-0000-000000000000";
const std::string kBrownEyes = "32dee745-b6ce-419f-9e86-ae93802d2682", kBlueEyes = "e43f3360-3a08-4755-8b83-a0d37a6c424b";

// The base game's skin, hair and eye values that the tests use.
ts2::content::GeneticsCatalog testGeneticsCatalog() {
    ts2::content::GeneticsCatalog c;
    c.skins = {{kLight, 0.1f}, {kMedium, 0.3f}, {kMediumDark, 0.6f}, {kDark, 0.9f}, {kAlien, 0}};
    c.hairs = {{kBlack, 1}, {kBlond, 2}};
    c.eyes = {{kBrownEyes, 1}, {kBlueEyes, 2}};
    return c;
}

// A Sim made from the professor or count template has its first name formatted with the title in
// each language (Live text 0xCA and 0xCB, rows counted from 1), the US English title where a
// language has none. A template with definition field 0x30 set keeps its name and gets no surname.
void makeNewCharacterTitlesAndKeptNames() {
    constexpr std::uint32_t kProfessor = 0x8EA1056C, kCount = 0xCF99CB2E, kWorker = 0x7F118C4F;
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(kProfessor, 0x10));
    code.addObjectType(kObjectGroup, typed(kCount, 0x10));
    auto worker = typed(kWorker, 0x10);
    worker.fields[0x30] = 1;
    code.addObjectType(kObjectGroup, worker);
    Instruction make = primitiveCall(0x0013, T, F);
    make.operands = {0, 0, 1, 0, 0, 0, 0, 0, 0, 0x08, 0, 0, 0, 0, 2, 0};
    SmallWorld w;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {3};
    w.world.setNeighborhood(hood);
    w.controller->arrays.assign(1, {7});
    w.world.setNameTables({{0x96, {"Ted"}}, {0x97, {"Ann"}}, {0x98, {"Smith"}}, {0xCC, {"Wendland"}}});
    std::vector<std::string> countTitles(0x12);
    countTitles.insert(countTitles.end(), {"Count %s", "Contessa %s"});
    // Swedish (language 9) has a title of its own with no first name in it.
    w.world.setLanguageNameTables({{0x96, {{"Ted"}}}, {0x97, {{"Ann"}, {}, {"Anne"}}}, {0x98, {{"Smith"}}}, {0xCC, {{"Wendland"}}},
                                   {0xCA, {{"Prof. %s", "Prof. %s"}, {}, {}, {}, {}, {}, {}, {}, {"Professor", "Professor"}}},
                                   {0xCB, {countTitles}}});
    w.world.setGuidClock([] { return std::int64_t{0x37DE4D7E}; });
    Vm vm(code, {}, &w.world);
    auto make1 = [&](std::uint32_t templ, std::int16_t gender) {
        code.add(kObjectGroup, 0x1001, bhav({
            expr(owner::kLocal, 0, op::kAssign, owner::kLiteral, 0x40, 1, E),
            expr(owner::kLocal, 1, op::kAssign, owner::kLiteral, static_cast<std::uint16_t>(gender), 2, E),
            expr(owner::kLocal, 2, op::kAssign, owner::kLiteral, 0, 3, E),
            expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, static_cast<std::uint16_t>(templ), 4, E),
            expr(owner::kTemp, 1, op::kAssign, owner::kLiteral, static_cast<std::uint16_t>(templ >> 16), 5, E),
            expr(owner::kStackObjectId, 0, op::kAssign, owner::kLiteral, 1, 6, E),
            make,
        }, 0, 6));
        CHECK(vm.run(*w.controller, 0x1001).outcome == Outcome::True && w.controller->arrays[0].size() == 1);
        return w.controller->arrays[0][0];
    };
    const std::int16_t prof = make1(kProfessor, 1);
    const auto* names = w.world.neighborLanguageNames(prof);
    CHECK(w.world.neighborFirstName(prof) == "Prof. Ann" && w.world.neighborSurname(prof) == "Wendland");
    CHECK(names != nullptr && (*names)[0].first == "Prof. Ann" && (*names)[2].first == "Prof. Anne" && (*names)[8].first == "Professor");
    const std::int16_t count = make1(kCount, 2);
    CHECK(w.world.neighborFirstName(count) == "Count Ted");
    const std::int16_t contessa = make1(kCount, 1);
    CHECK(w.world.neighborFirstName(contessa) == "Contessa Ann");
    const std::int16_t kept = make1(kWorker, 1);
    CHECK(w.world.neighborSurname(kept) == "" && w.world.neighborLanguageNames(kept) == nullptr);
}

// A baby's genes as the game draws them: hair and eyes take the more dominant colour first, skin
// shows a catalog skin between the parents' and keeps their alleles in gene 2, an alien skin (0) is
// shown as passed and leads when its parent's two skins match, and the face regions follow their
// odds (one in two from the carrier, two in three from the other parent). Parents carry gene 2 as
// well as gene 6, as every Sim's DNA does.
// A baby's personality spends 2500 to 3500 points, no trait above 1000, and its zodiac sign is the
// nearest of the twelve. The two trait sets are of babies the game made, with signs 10 and 1.
void babyPersonalityFollowsTheGameRules() {
    for (std::uint32_t seed = 1; seed <= 200; ++seed) {
        ts2::sim::SimRandom random(seed);
        const auto personality = ts2::sim::childPersonality([&](bool fromA, std::size_t) { return static_cast<std::int16_t>(fromA ? 900 : 200); },
                                                            random, true);
        int total = 0;
        bool inRange = personality.size() == 5;
        for (const auto& [trait, value] : personality) {
            total += value;
            inRange = inRange && value >= 0 && value <= 1000 && value % 100 == 0;
        }
        CHECK(inRange && total >= 2500 && total <= 3500);
    }
    const auto traits = [](std::int16_t outgoing, std::int16_t nice, std::int16_t playful, std::int16_t neat, std::int16_t active) {
        return ts2::sim::Personality{{6, outgoing}, {2, nice}, {5, playful}, {7, neat}, {3, active}};
    };
    CHECK(ts2::sim::zodiacSign(traits(500, 1000, 700, 1000, 300)) == 10);
    CHECK(ts2::sim::zodiacSign(traits(1000, 100, 400, 1000, 1000)) == 1);
}

// A Sim Make New Character makes takes its sign's personality and aspiration: the game's townie
// Brenda (Aries, sign 1) holds copy 500, 300, 600, 800, 300 and aspiration 16. Up to a child the
// aspiration is Grow Up, and a pet gets its sign's value instead of a personality.
void madeSimsTakeTheirSignsPersonality() {
    ts2::sim::SimRandom random(1234);
    std::vector<std::int16_t> pd(231, 0);
    pd[0x3A] = 19;
    pd[0x41] = 1;
    const std::string regions = ts2::sim::fillMadeSimPersonData(pd, 0x3805E5A8, random);
    const std::int16_t sign = pd[0x46];
    CHECK(sign >= 1 && sign <= 12 && pd[0x58] == static_cast<std::int16_t>(0xE5A8));
    const auto personality = ts2::sim::signPersonality(sign);
    for (const auto& [trait, value] : personality) {
        CHECK(pd[trait] == value);
    }
    CHECK(pd[0x2F] == pd[7] && pd[0x30] == pd[2] && pd[0x31] == pd[3] && pd[0x32] == pd[6] && pd[0x33] == pd[5]);
    CHECK(pd[0x2E] == ts2::sim::signAspiration(sign, 19) && regions.size() <= 52);
    const auto aries = ts2::sim::signPersonality(1);
    CHECK(aries.at(7) == 500 && aries.at(2) == 300 && aries.at(3) == 600 && aries.at(6) == 800 && aries.at(5) == 300);
    CHECK(ts2::sim::signAspiration(1, 19) == 16 && ts2::sim::signAspiration(1, 3) == 0x40 && ts2::sim::signAspiration(13, 19) == 0);
    std::vector<std::int16_t> pet(231, 0);
    pet[0xBA] = 1;
    CHECK(ts2::sim::fillMadeSimPersonData(pet, 7, random).empty() && pet[0xC7] == ts2::sim::signPetValue(pet[0x46]) && pet[2] == 0);
}

void madePersonKeepsItsPointsAndSign() {
    ts2::sim::MadePerson person;
    person.setSign(1);
    CHECK(person.traits == (std::array<std::int16_t, 5>{800, 300, 300, 500, 600}) && person.pointsLeft() == 0);
    person.setSign(13);
    CHECK(person.sign == 1);
    person.setTrait(1, 900);
    CHECK(person.traits[1] == 300 && person.sign == 1);
    person.setTrait(0, 200);
    CHECK(person.pointsLeft() == 600);
    person.setTrait(1, 1000);
    CHECK(person.traits[1] == 900 && person.pointsLeft() == 0 && person.sign != 1);
    person.setTrait(5, 100);
    CHECK(person.pointsLeft() == 0);
    person.aspiration = 4;
    person.turnOns = {14, 34, 15};
    std::vector<std::int16_t> pd(0xCB, 0);
    person.toPersonData(pd);
    CHECK(pd[6] == 200 && pd[2] == 900 && pd[0x2E] == 4 && pd[0x46] == person.sign);
    CHECK(pd[0xB6] == 0x2000 && pd[0xB7] == 0 && pd[0xC9] == 8 && pd[0xB8] == 0 && pd[0xB9] == 1 && pd[0xCA] == 0);
    CHECK(ts2::sim::MadePerson::fromPersonData(pd) == person);
    std::vector<std::int16_t> few(4, 0);
    person.toPersonData(few);
    CHECK(few[2] == 900 && ts2::sim::MadePerson::fromPersonData(few).turnOns == (std::array<int, 3>{}));
}

void theDiceStartAPersonOver() {
    ts2::sim::MadePerson person;
    person.setSign(4);
    person.setFitness(ts2::sim::MadePerson::kFatFitness);
    person.aspiration = 4;
    person.turnOns = {14, 34, 15};
    person.bio = "Likes cake.";
    person.startOver(1);
    CHECK(person.sign == 1 && person.traits == (std::array<std::int16_t, 5>{800, 300, 300, 500, 600}));
    CHECK(person.traitCopy == (std::array<std::int16_t, 5>{500, 300, 600, 800, 300}));
    std::vector<std::int16_t> pd(0xCB, 0);
    person.toPersonData(pd);
    CHECK(pd[0x2F] == 500 && pd[0x33] == 300 && ts2::sim::MadePerson::fromPersonData(pd).traitCopy == person.traitCopy);
    CHECK(person.aspiration == 0 && person.fitness == 500 && person.bodyFlags == 0);
    CHECK(person.turnOns == (std::array<int, 3>{14, 34, 15}) && person.bio == "Likes cake.");
}

void eachPersonalityStepHasItsSound() {
    using ts2::sim::traitStepSound;
    CHECK(traitStepSound(0).empty() && traitStepSound(-100).empty() && traitStepSound(150).empty() && traitStepSound(1100).empty());
    CHECK(traitStepSound(100) == "ui_cas_personalityone" && traitStepSound(700) == "ui_cas_personalityseven");
    CHECK(traitStepSound(1000) == "ui_cas_personalityten");
}

void madePetLeavesTheSimsTraitsAlone() {
    ts2::sim::MadePet pet;
    pet.sign = 6;
    pet.traits = 0x211;
    std::vector<std::int16_t> pd(231, 7);
    ts2::sim::writePetPersonData(pet, pd);
    CHECK(pd[0x46] == 6 && pd[0xC7] == 0x211 && pd[0x52] == 500 && pd[0x51] == 0 && pd[0x2E] == 0);
    CHECK(std::count(pd.begin(), pd.end(), std::int16_t{7}) == 226);
    std::vector<std::int16_t> few(0x47, 7);
    ts2::sim::writePetPersonData(pet, few);
    CHECK(few[0x46] == 6 && few[0x2E] == 0);
    CHECK(ts2::sim::petAgeFlag(3) == 8 && ts2::sim::petAgeFlag(4) == 0x10);
}

void madeSimIsCheckedInTheGamesOrder() {
    using ts2::sim::madeSimProblem;
    using ts2::sim::MadeSimProblem;
    constexpr int kChild = 2, kAdult = 8;
    ts2::sim::MadePerson person;
    CHECK(madeSimProblem(person, kAdult, "", "", false) == MadeSimProblem::Aspiration);
    CHECK(madeSimProblem(person, kChild, "", "", false) == MadeSimProblem::Points);
    person.aspiration = 1;
    person.turnOns = {1, 2, 0};
    CHECK(madeSimProblem(person, kAdult, "", "", false) == MadeSimProblem::TurnOns);
    person.turnOns[2] = 3;
    CHECK(madeSimProblem(person, kAdult, "", "", false) == MadeSimProblem::Points);
    person.setSign(5);
    CHECK(madeSimProblem(person, kAdult, "", "", false) == MadeSimProblem::FirstName);
    CHECK(madeSimProblem(person, kAdult, "Ada", "", false) == MadeSimProblem::None);
    CHECK(madeSimProblem(person, kAdult, "Ada", "", true) == MadeSimProblem::LastName);
    CHECK(madeSimProblem(person, kAdult, "A?", "B*", true) == MadeSimProblem::FirstNameLetters);
    CHECK(madeSimProblem(person, kAdult, "Ada", "B*", true) == MadeSimProblem::LastNameLetters);
}

void babyGenesFollowTheGameRules() {
    using ts2::sim::Gene;
    using ts2::sim::Genome;
    const auto catalog = testGeneticsCatalog();
    const std::string allRegions = "nose,brow,mouth,eyes,jaw,ears,";
    Genome a{{1, {kBlack, kBlack}}, {2, {kLight, kLight}}, {3, {kBlueEyes, kBlueEyes}}, {6, {kLight, kLight}},
             {5, {allRegions, ""}}};
    Genome b{{1, {kBlond, kBlond}}, {2, {kDark, kDark}}, {3, {kBrownEyes, kBrownEyes}}, {6, {kDark, kDark}},
             {5, {"", ""}}};
    std::set<std::string> shownSkins;
    int noseFromA = 0;
    constexpr int kRuns = 3000;
    for (std::uint32_t seed = 0; seed < kRuns; ++seed) {
        ts2::sim::SimRandom random(seed);
        const Genome child = ts2::sim::childGenome(a, b, catalog, random);
        CHECK(child.at(1) == (Gene{kBlack, kBlond}) && child.at(3) == (Gene{kBrownEyes, kBlueEyes}));
        CHECK(child.at(2) == (Gene{kLight, kDark}) && child.at(6).dominant == child.at(6).recessive);
        shownSkins.insert(child.at(6).dominant);
        noseFromA += child.at(5).dominant.find("nose") != std::string::npos ? 1 : 0;
    }
    CHECK(shownSkins == (std::set<std::string>{kLight, kMedium, kMediumDark, kDark}));
    CHECK(noseFromA > kRuns * 45 / 100 && noseFromA < kRuns * 55 / 100);

    // A region only the other parent passes dominant stays two times in three, one both pass always.
    std::swap(a[5], b[5]);
    int noseFromB = 0;
    for (std::uint32_t seed = 0; seed < kRuns; ++seed) {
        ts2::sim::SimRandom random(seed);
        noseFromB += ts2::sim::childGenome(a, b, catalog, random).at(5).dominant.find("nose") != std::string::npos ? 1 : 0;
    }
    CHECK(noseFromB > kRuns * 62 / 100 && noseFromB < kRuns * 72 / 100);
    noseFromB = 0;
    for (std::uint32_t seed = 0; seed < kRuns; ++seed) {
        ts2::sim::SimRandom random(seed);
        const Genome child = ts2::sim::childGenome(a, b, catalog, random, nullptr, {}, ts2::sim::FaceDraw::CreateSim);
        noseFromB += child.at(5).dominant.find("nose") != std::string::npos ? 1 : 0;
    }
    CHECK(noseFromB > kRuns * 45 / 100 && noseFromB < kRuns * 55 / 100);
    a[5] = b[5];
    ts2::sim::SimRandom once(7);
    CHECK(ts2::sim::childGenome(a, b, catalog, once).at(5).dominant == allRegions);

    // A pure alien's skin leads, whichever parent carried the baby.
    for (std::uint32_t seed = 0; seed < 50; ++seed) {
        const Genome alien{{2, {kAlien, kAlien}}, {6, {kAlien, kAlien}}}, human{{2, {kMedium, kMedium}}, {6, {kMedium, kMedium}}};
        ts2::sim::SimRandom r1(seed), r2(seed);
        CHECK(ts2::sim::childGenome(alien, human, catalog, r1).at(6) == (Gene{kAlien, kMedium}));
        CHECK(ts2::sim::childGenome(human, alien, catalog, r2).at(2) == (Gene{kAlien, kMedium}));
    }
}

// Each gene either parent has costs an allele draw from each parent first (the carrier's first),
// then genes 7-15 one more for their order. The six face regions draw last.
void babyGenesDrawInTheGamesOrder() {
    const ts2::sim::Genome a{{7, {"p", "q"}}}, b{{7, {"r", "s"}}};
    ts2::sim::SimRandom expected(1234);
    auto coin = [&] { return ((static_cast<std::uint64_t>(expected()) * 100) >> 32) < 50; };
    const std::string fromA = coin() ? "p" : "q";
    const std::string fromB = coin() ? "r" : "s";
    const ts2::sim::Gene gene = coin() ? ts2::sim::Gene{fromA, fromB} : ts2::sim::Gene{fromB, fromA};
    for (int region = 0; region < 6; ++region) {
        expected();
    }
    ts2::sim::SimRandom random(1234);
    const auto child = ts2::sim::childGenome(a, b, testGeneticsCatalog(), random);
    CHECK(child.at(7) == gene && random.state() == expected.state());
    ts2::sim::SimRandom faceless(1234);
    const auto plain = ts2::sim::childGenome(a, b, testGeneticsCatalog(), faceless, nullptr, {{5, {"own,", ""}}}, ts2::sim::FaceDraw::None);
    for (int region = 0; region < 6; ++region) {
        faceless();
    }
    CHECK(plain.at(7) == gene && plain.at(5).dominant == "own," && faceless.state() == expected.state());
    const auto read = ts2::sim::genomeFromProperties({{"1", "x"}, {"268435457", "y"}, {"5", "mouth,"}, {"16", "q"}, {"name", "z"}});
    CHECK(read.size() == 2 && read.at(1) == (ts2::sim::Gene{"x", "y"}) && read.at(5).dominant == "mouth,");
}

void missingColoursBecomeTheGamesDefaults() {
    ts2::sim::SimRandom random(5), expected(5);
    const auto genes = ts2::sim::genomeFromColours("", "00000000-0000-0000-0000-000000000000", kBlueEyes, true, random);
    CHECK(genes.at(6).dominant == "00000002-0000-0000-0000-000000000000" && genes.at(2) == genes.at(6));
    CHECK(genes.at(1).recessive == "00000001-0000-0000-0000-000000000000");
    CHECK(genes.at(3) == (ts2::sim::Gene{kBlueEyes, kBlueEyes}));
    CHECK(genes.at(5).dominant == ts2::sim::drawnFaceRegions(true, expected) && random.state() == expected.state());
}

// Make New Character with two neighbor-id parents: temp 0 babies of their species go into array 0,
// then it waits a tick and is true. With only the mother marked (person data 0xA5) the unmarked
// father stands for both in the genes and the baby takes his opposite gender and its name by it.
// It takes the first parent's surname, the played one or else its character's. A count outside 1-10
// and parents of two species are errors.
void makeNewCharacterMakesBabiesOfTwoParents() {
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(0x7FD96B54, 0x10));
    Instruction make = primitiveCall(0x0013, T, F);
    // Parent 2 is literal 8 (bytes 3-5), parent 1 literal 3 (bytes 6-8), flags 0x07.
    make.operands = {0, 0, 0, owner::kLiteral, 8, 0, owner::kLiteral, 3, 0, 0x07, 0, 0, 0, 0, 0, 1};
    SmallWorld w;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {3, 8};
    for (const std::int16_t id : {std::int16_t{3}, std::int16_t{8}}) {
        hood->neighbors[id].guid = 0x0D000000u + static_cast<std::uint32_t>(id);
        hood->neighbors[id].personData.assign(0xE7, 0);
    }
    // The mother's character is Ana Patel, the father's Jo Jones.
    for (const auto& [id, surname] : {std::pair{3, "Patel"}, std::pair{8, "Jones"}}) {
        auto parent = typed(0x0D000000u + static_cast<std::uint32_t>(id), 2);
        parent.fields[ts2::objd::field::kCatalogStringsId] = 0x7D0;
        const std::uint32_t group = 0x7F0000A0u + static_cast<std::uint32_t>(id);
        code.addObjectType(group, parent);
        code.addCatalogStrings(group, 0x7D0, {"Parent", "", surname});
    }
    hood->neighbors[3].personData[0x41] = 1;  // the mother
    hood->neighbors[3].personData[0xA5] = 1;
    hood->neighbors[3].genes[1] = {kBlond, kBlond};
    hood->neighbors[8].genes[1] = {kBlack, kBlack};
    w.world.setNeighborhood(hood);
    auto wants = std::make_shared<ts2::content::WantDefinitions>();
    wants->aspirationLevels[ts2::sim::wantAgeCode(1)] = {-2000, -1000, 700, 900, 1000, 1500, 2000};
    w.world.setWantDefinitions(wants);
    w.world.setNewbornNames({.babies = {"Baby Boy", "Baby Girl"}, .puppies = {"Male Puppy", "Female Puppy"}, .kittens = {"Male Kitten", "Female Kitten"}});
    const ts2::content::GeneticsCatalog catalog = testGeneticsCatalog();
    w.world.setGeneticsCatalog([&] { return &catalog; });
    w.controller->arrays.assign(1, {7});
    Vm vm(code, {}, &w.world);
    auto makeBabies = [&](std::int16_t count) {
        code.add(kObjectGroup, 0x1001, bhav({
            expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, static_cast<std::uint16_t>(count), 1, E),
            expr(owner::kStackObjectId, 0, op::kAssign, owner::kLiteral, 1, 2, E),
            make,
        }));
        return vm.run(*w.controller, 0x1001);
    };
    CHECK(makeBabies(2).outcome == Outcome::Sleeping && w.controller->arrays[0].size() == 2);
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);
    for (const auto id : w.controller->arrays[0]) {
        const auto* baby = w.world.neighbor(static_cast<std::int16_t>(id));
        CHECK(baby != nullptr && baby->personData[0x3A] == 1 && baby->personData[0xBA] == 0 && baby->personData[0x41] == 1);
        CHECK(w.world.neighborPersonValue(static_cast<std::int16_t>(id), 0xA2) == 70);
        CHECK(baby != nullptr && baby->personData[0x52] == 500 && code.objectType(baby->guid) != nullptr);
        CHECK(w.world.neighborFirstName(static_cast<std::int16_t>(id)) == "Baby Girl");
        CHECK(w.world.neighborSurname(static_cast<std::int16_t>(id)) == "Patel");
        CHECK(baby != nullptr && baby->genes.at(1) == (ts2::sim::Gene{kBlack, kBlack}));
    }
    w.world.setHasFaceShape([](std::int16_t) { return false; });
    CHECK(makeBabies(1).outcome == Outcome::Sleeping && vm.resume(*w.controller).outcome == Outcome::True);
    const auto* faceless = w.world.neighbor(static_cast<std::int16_t>(w.controller->arrays[0].back()));
    CHECK(faceless != nullptr && faceless->facePicks.empty() && faceless->genes.at(1).dominant == kBlack);
    w.world.setNeighborGenes(8, {});
    w.world.setNeighborSurname(3, "Curious");
    CHECK(makeBabies(1).outcome == Outcome::Sleeping && vm.resume(*w.controller).outcome == Outcome::True);
    CHECK(w.world.neighborSurname(static_cast<std::int16_t>(w.controller->arrays[0].back())) == "Curious");
    CHECK(makeBabies(0).outcome == Outcome::Error);
    CHECK(makeBabies(11).outcome == Outcome::Error);
    w.world.neighborPersonData(8)->at(0xBA) = 3;  // a cat
    CHECK(makeBabies(1).outcome == Outcome::Error);
}

// "Add to family" with family 0 joins the household living on the lot (the first family the game
// lists whose home is this lot) and leaves temp 0 at 0. The Sim's GUID is added after the family's members. A lot no
// family lives on stops as unsupported.
void addToFamilyZeroJoinsTheLotsHousehold() {
    Instruction add = primitiveCall(0x0001, T, F);
    add.operands[0] = 0x04;
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kStackObjectId, 0, op::kAssign, owner::kLiteral, 9, 1, E),
        expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 0, 2, E),
        add,
    }));
    SmallWorld w;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {9};
    hood->neighbors[9].guid = 0x0D000009;
    hood->neighbors[9].personData.assign(0xE7, 0);
    hood->familyLots[1] = 4;
    hood->familyLots[6] = 10;
    hood->familyMembers[6] = {0x0D000001};
    // Of two families on the lot, the higher rank is listed first, then the higher id.
    hood->familyLots[9] = 10;
    hood->familyRanks[6] = 1;
    w.world.setNeighborhood(hood);
    w.world.setLotNumber(10);
    Vm vm(code, {}, &w.world);
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
    CHECK(w.world.neighborPersonValue(9, 0x3D) == 6 && w.controller->thread.temps[0] == 0);
    const auto members = w.world.familyMemberGuids(6);
    CHECK(members.size() == 2 && members[0] == 0x0D000001 && members[1] == 0x0D000009);
    w.world.setLotNumber(5);
    w.world.neighborPersonData(9)->at(0x3D) = 0;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::Sleeping);  // waits for a household
}

void neighborsHaveTheirHomeLotsName() {
    SmallWorld w;
    CHECK(w.world.homeLotName(1).empty());
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    for (std::int16_t id = 1; id <= 5; ++id) {
        hood->neighbors[id].guid = 0x0D000000u + static_cast<std::uint32_t>(id);
    }
    hood->familyMembers = {{1, {0x0D000001}}, {2, {0x0D000002}}, {3, {0x0D000003}}, {4, {0x0D000004}}};
    hood->familyLots = {{1, 12}, {2, 0}, {3, 31}, {4, 32}};
    const std::uint8_t home = 0, building = 8, apartment = 9;
    hood->lotTypes = {{12, home}, {31, apartment}, {32, apartment}, {40, building}};
    hood->lotNames = {{12, "165 Sim Lane"}, {31, "Flat 1"}, {32, "Flat 2"}, {40, "Gothier Towers"}};
    hood->lotBuildings = {{12, 40}, {31, 40}, {32, 41}};
    w.world.setNeighborhood(hood);
    CHECK(w.world.homeLotName(1) == "165 Sim Lane" && w.world.homeLotName(2).empty());
    CHECK(w.world.homeLotName(3) == "Gothier Towers" && w.world.homeLotName(4) == "Flat 2");
    CHECK(w.world.homeLotName(5).empty() && w.world.homeLotName(6).empty());
    CHECK(w.world.shownLotName(31) == "Gothier Towers" && w.world.shownLotName(32) == "Flat 2");
    CHECK(w.world.shownLotName(12) == "165 Sim Lane" && !w.world.shownLotName(0) && !w.world.shownLotName(99));
}

void addToAnUnknownFamilyMakesANewOne() {
    Instruction add = primitiveCall(0x0001, T, F);
    add.operands[0] = 0x04;
    MemoryCodeSource code;
    for (std::int16_t kind = 0; kind < 3; ++kind) {
        code.add(kObjectGroup, static_cast<std::uint16_t>(0x1000 + kind), bhav({
            expr(owner::kStackObjectId, 0, op::kAssign, owner::kLiteral, 9, 1, E),
            expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 0xFFFF, 2, E),
            expr(owner::kTemp, 1, op::kAssign, owner::kLiteral, static_cast<std::uint16_t>(kind), 3, E),
            add,
        }));
    }
    for (std::int16_t kind = 0; kind < 3; ++kind) {
        for (std::int16_t place = 1; place < 3; ++place) {
            SmallWorld w;
            auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
            hood->neighborIds = {9};
            hood->neighbors[9].guid = 0x0D000009;
            hood->neighbors[9].personData.assign(0xE7, 0);
            hood->neighbors[9].personData[0x3D] = 2;
            hood->familyLots = {{1, 4}, {2, 10}, {4, 0}};
            hood->familyMembers[2] = {0x0D000009, 0x0D000001};
            w.world.setNeighborhood(hood);
            w.world.setLotNumber(10);
            w.world.renameSurname(9, "Rai");
            Vm vm(code, {}, &w.world);
            vm.globals[0x36] = place;
            CHECK(vm.run(*w.controller, static_cast<std::uint16_t>(0x1000 + kind)).outcome == Outcome::True);
            CHECK(w.world.neighborPersonValue(9, 0x3D) == 3 && w.world.familyName(3) == "Rai");
            CHECK(w.world.familyFunds(3) == 20000 && w.world.madeFamilies() == std::set<std::uint32_t>{3});
            CHECK(w.world.studentHousehold(3) == ((kind == 0 ? place : kind) == 2));
            const auto members = w.world.familyMemberGuids(3);
            CHECK(members.size() == 1 && members[0] == 0x0D000009);
            CHECK(w.world.familyMemberGuids(2).size() == 1);
        }
    }
}

void lotsOpenWithTheHouseholdsFunds() {
    ts2::sim::World world;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->familyAlbums = {{1, 0}, {6, 0x2d7b3372}};
    hood->familyLots = {{1, 4}, {3, 0}, {6, 10}};
    hood->familyFunds = {{1, 500}, {3, 77}, {6, 83947}};
    world.setNeighborhood(hood);
    CHECK(world.familyAlbum(6) == 0x2d7b3372 && world.familyAlbum(1) == 0 && !world.familyAlbumSet(1));
    world.setFamilyAlbum(1, 7);
    CHECK(world.familyAlbum(1) == 7 && world.familyAlbumSet(1) == 7u);
    world.setLotNumber(10);
    CHECK(world.openingFunds() == 83947);
    world.setLotNumber(18);
    CHECK(world.openingFunds() == 0);
    world.setLotTrip({true, false, 2, 10});
    CHECK(world.openingFunds() == 83947);
    world.setFamilyFunds(6, 83900);
    CHECK(world.openingFunds() == 83900);
    world.setLotNumber(4);
    CHECK(world.openingFunds() == 500);
    world.setLotTrip({true, false, 2, 5});
    world.setLotNumber(18);
    CHECK(world.openingFunds() == 0);
    hood->familyCurrentLots = {{1, 4}, {6, 14}};
    world.setLotTrip({});
    world.setLotNumber(14);
    CHECK(world.openingFunds() == 0 && !world.lotHousehold());
    world.setLotType(5);
    world.pickGuestHousehold();
    CHECK(world.openingFunds() == 83900 && world.lotHousehold() == 6u && !world.lotIsHome());
    hood->familyCurrentLots = {{1, 4}, {6, 18}};
    CHECK(world.lotHousehold() == 6u);
    world.setLotType(1);
    world.pickGuestHousehold();
    CHECK(!world.lotHousehold());
}

void theGameSpeedWaitsForTheCutscene() {
    Instruction speed = primitiveCall(0x0001, T, F);
    speed.operands[0] = 0x12;
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({speed}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    vm.globals.fill(1);
    w.world.cutscene().emplace();
    w.controller->thread.temps[0] = 3;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True && vm.globals[ts2::sim::global::kSpeed] == 3);
    w.world.cutscene()->playing = true;
    w.controller->thread.temps[0] = 2;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::Sleeping && vm.globals[ts2::sim::global::kSpeed] == 3);
    w.world.cutscene().reset();
    CHECK(vm.resume(*w.controller).outcome == Outcome::True && vm.globals[ts2::sim::global::kSpeed] == 2);
}

void notificationsDontWaitForTheCutscene() {
    Instruction stop = primitiveCall(0x0024, T, F);
    stop.operands[5] = 9;
    Instruction hint = stop;
    hint.operands[5] = 0x16;
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({stop}));
    code.add(kObjectGroup, 0x1001, bhav({hint}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    w.world.cutscene().emplace();
    CHECK(vm.run(*w.controller, 0x1000).outcome != Outcome::Sleeping);
    CHECK(vm.run(*w.controller, 0x1001).outcome == Outcome::Sleeping);
    w.world.cutscene().reset();
}

void addToFamilyLeavesTheOldFamily() {
    Instruction add = primitiveCall(0x0001, T, F);
    add.operands[0] = 0x04;
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kStackObjectId, 0, op::kAssign, owner::kLiteral, 9, 1, E),
        expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 0, 2, E),
        add,
    }));
    const ts2::scenegraph::Link worn{0xEBCF3E27, 1, 2, 3};
    const auto join = [&](SmallWorld& w, std::vector<std::uint32_t> oldMembers, std::uint8_t lotType, std::int16_t oldFamily = 4) {
        auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
        hood->neighborIds = {9};
        hood->neighbors[9].guid = 0x0D000009;
        hood->neighbors[9].personData.assign(0xE7, 0);
        hood->neighbors[9].personData[0x3D] = oldFamily;
        hood->familyLots = {{4, 20}, {6, 10}};
        hood->familyFunds[4] = 700;
        hood->familyMembers = {{4, std::move(oldMembers)}, {6, {0x0D000001}}};
        hood->lotTypes[10] = 0;
        hood->lotTypes[20] = lotType;
        hood->lotOwners[20] = 9;
        auto record = std::make_shared<ts2::ngbh::Neighborhood>();
        record->neighbors[9].singular = {{.guid = 0x0EAA2454, .properties = {20}}, {.guid = 0x2EAA244C, .properties = {21}}, {.guid = 0x12345678, .properties = {20}}};
        record->neighbors[8].singular = {{.guid = 0x2EAA244C, .properties = {20}}};
        record->neighbors[7].singular = {{.guid = 0x2EAA244C, .properties = {21}}};
        record->lots[20].singular = {{.guid = 0x14602CE5, .properties = {0, 2, 0, 1, 250}}};
        hood->record = std::move(record);
        w.world.setNeighborhood(hood);
        w.world.setLotNumber(10);
        w.world.setNeighborOutfits([&](std::int16_t neighbor) {
            return neighbor == 9 ? std::vector{worn} : std::vector<ts2::scenegraph::Link>{};
        });
        Vm vm(code, {}, &w.world);
        return vm.run(*w.controller, 0x1000).outcome;
    };
    {
        SmallWorld w;
        CHECK(join(w, {0x0D000008, 0x0D000009}, 0) == Outcome::True);
        CHECK(w.world.familyWardrobe(6) == std::vector{worn} && w.world.addedToWardrobes().contains(6));
        CHECK(w.world.neighborPersonValue(9, 0x3D) == 6 && w.world.familyMemberGuids(6).size() == 2);
        CHECK(w.world.familyMemberGuids(4).size() == 1 && w.world.familyLotIds(4)->home == 20 && w.world.lotChanges().empty());
        CHECK(w.world.removedFamilies().empty());
    }
    {
        SmallWorld w;
        CHECK(join(w, {0x0D000009}, 0) == Outcome::True);
        CHECK(w.world.neighborPersonValue(9, 0x3D) == 6 && w.world.familyMemberGuids(6).size() == 2);
        CHECK(!w.world.hasFamily(4) && !w.world.familyAtHomeOn(20) && w.world.removedFamilies().contains(4));
        CHECK(w.world.lotChanges().at(20).flagsSet == 8 && w.world.placedLotOwner(20) == 0);
    }
    {
        SmallWorld w;
        using ts2::sim::InventoryKind;
        CHECK(join(w, {0x0D000009}, 3) == Outcome::True);
        CHECK(!w.world.hasFamily(4) && w.world.neighborPersonValue(9, 0x3D) == 6 && w.controller->thread.temps[0] == 700);
        CHECK(w.world.placedLotType(20) == std::uint8_t{0} && w.world.placedLotOwner(20) == 0 && w.world.lotChanges().at(20).flagsSet == 8);
        CHECK(w.world.usedInventories().size() == 2);
        CHECK(w.world.inventory(InventoryKind::Neighbor, 9)->singular.size() == 2 && w.world.inventory(InventoryKind::Neighbor, 8)->singular.empty());
    }
    {
        SmallWorld w;  // out of an apartment
        CHECK(join(w, {0x0D000009}, 9) == Outcome::True);
        CHECK(!w.world.hasFamily(4) && w.world.lotChanges().at(20).flagsSet == 8 && w.world.placedLotOwner(20) == 0);
        CHECK(w.controller->thread.temps[0] == 700 + 10250 && w.world.familyFunds(6) == 0);
    }
    {
        SmallWorld w;
        w.world.setSavedLotMoneyReader([](std::int32_t) { return ts2::sim::World::SavedLotMoney{.funds = 0, .value = 9000}; });
        CHECK(join(w, {0x0D000009}, 0) == Outcome::True && w.controller->thread.temps[0] == 9700);
    }
    {
        SmallWorld w;
        CHECK(join(w, {0x0D000008}, 0) == Outcome::False);
        CHECK(w.world.familyWardrobe(6).empty());
    }
    {
        SmallWorld w;
        CHECK(join(w, {0x0D000008}, 0, 0) == Outcome::True && w.world.familyWardrobe(6) == std::vector{worn});
    }
}

void addToFamilyTakesItsOwnMemberAgain() {
    Instruction add = primitiveCall(0x0001, T, F);
    add.operands[0] = 0x04;
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kStackObjectId, 0, op::kAssign, owner::kLiteral, 9, 1, E),
        expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 4, 2, E),
        add,
    }));
    const auto join = [&](SmallWorld& w, std::vector<std::uint32_t> members, std::int32_t playedLot) {
        auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
        hood->neighborIds = {9};
        hood->neighbors[9].guid = 0x0D000009;
        hood->neighbors[9].personData.assign(0xE7, 0);
        hood->neighbors[9].personData[0x3D] = 4;
        hood->neighbors[9].personData[0x43] = 5;
        hood->familyLots = {{4, 20}};
        hood->familyFunds[4] = 700;
        hood->familyMembers = {{4, std::move(members)}};
        hood->lotTypes[20] = 0;
        w.world.setNeighborhood(hood);
        w.world.setNeighborOutfits([](std::int16_t) { return std::vector{ts2::scenegraph::Link{0xEBCF3E27, 1, 2, 3}}; });
        w.world.setLotNumber(playedLot);
        w.world.setSavedLotMoneyReader([](std::int32_t) { return ts2::sim::World::SavedLotMoney{.funds = 0, .value = 9000}; });
        Vm vm(code, {}, &w.world);
        return vm.run(*w.controller, 0x1000).outcome;
    };
    {
        SmallWorld w;
        CHECK(join(w, {0x0D000009, 0x0D000008}, 10) == Outcome::True && w.controller->thread.temps[0] == 0);
        CHECK(std::ranges::equal(w.world.familyMemberGuids(4), std::vector<std::uint32_t>{0x0D000008, 0x0D000009}));
        CHECK(w.world.neighborPersonValue(9, 0x3D) == 4 && w.world.neighborPersonValue(9, 0x43) == 0);
        CHECK(w.world.familyLotIds(4)->home == 20 && w.world.familyWardrobe(4).size() == 1);
    }
    {
        SmallWorld w;
        CHECK(join(w, {0x0D000009}, 10) == Outcome::True && w.controller->thread.temps[0] == 9700);
        CHECK(w.world.familyMemberGuids(4).size() == 1 && w.world.removedFamilies().empty());
        CHECK(w.world.familyLotIds(4)->home == 0 && w.world.familyFunds(4) == 9700 && w.world.familyLastSavedFunds(4) == 9700);
    }
    {
        SmallWorld w;
        CHECK(join(w, {0x0D000009}, 20) == Outcome::Sleeping && w.world.familyLotIds(4)->home == 20);
    }
}

void aMovedOutLotLosesItsFurnishings() {
    MemoryCodeSource code;
    ts2::sim::World world;
    const auto add = [&](std::uint32_t guid, std::uint16_t type = 4) -> ts2::sim::SimObject& {
        code.addObjectType(kObjectGroup, typed(guid, type));
        return world.create(kObjectGroup, typed(guid, type));
    };
    const std::int16_t table = add(0x10).id;
    ts2::sim::SimObject& plate = add(0x11);
    plate.data[0x02] = table;
    ts2::sim::SimObject& sink = add(0x12);
    sink.data[0x2B] = 0x10;
    ts2::sim::SimObject& car = add(0x13);
    car.data[0x02] = sink.id;
    car.data[0x3B] = 103;
    const std::int16_t sim = add(0x14, ts2::sim::kPersonType).id;
    add(0xF37E5AE0);
    auto controller = typed(0x15, 7);
    controller.fields[0x2A] = 1;
    code.addObjectType(kObjectGroup, controller);
    ts2::sim::SimObject& made = world.create(kObjectGroup, controller);
    made.data[0x2B] = 0x10;
    CHECK(ts2::sim::objectsLeftBehind(world, code, true) == std::vector<std::int16_t>({table, car.id, sim, made.id}));
    CHECK(ts2::sim::objectsLeftBehind(world, code, false) == std::vector<std::int16_t>({car.id, sim, made.id}));
    const auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->familyLots[7] = 16;
    world.setNeighborhood(hood);
    world.setLotNumber(16);
    CHECK(!ts2::sim::householdIsOnLot(world));
    world.find(sim)->personData[0x3D] = 7;
    CHECK(ts2::sim::householdIsOnLot(world));
}

// "Remove from family" (Generic Sims Call 0x06), as the Grim Reaper runs it on a Sim who died: the
// neighbor in the stack object leaves its family, and when its Sim was selected, control passes to
// the selectable family Sim that came onto the lot first.
void removeFromFamilyPassesControl() {
    Instruction remove = primitiveCall(0x0001, T, F);
    remove.operands[0] = 0x06;
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kStackObjectId, 0, op::kAssign, owner::kLiteral, 9, 1, E),
        remove,
    }));
    ts2::sim::World world;
    ts2::sim::SimObject& controller = world.create(kObjectGroup, typed(0x0BADF00D));
    const auto person = [&](std::uint32_t guid, std::int16_t neighbor) -> ts2::sim::SimObject& {
        ts2::sim::SimObject& s = world.create(kObjectGroup, typed(guid, ts2::sim::kPersonType));
        s.personData[0x1F] = neighbor;
        s.personData[0x3D] = 6;
        s.personData[0x9E] = 1;
        return s;
    };
    ts2::sim::SimObject& dead = person(0x0D000009, 9);   // id 2
    ts2::sim::SimObject& later = person(0x0D000008, 8);  // id 3
    world.remove(controller);
    world.purge();
    ts2::sim::SimObject& first = person(0x0D000007, 7);  // takes the free id 1, but came last
    ts2::sim::SimObject& replacement = world.create(kObjectGroup, typed(0x0BADF00D));
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {7, 8, 9};
    for (const std::int16_t id : std::initializer_list<std::int16_t>{7, 8, 9}) {
        hood->neighbors[id].guid = 0x0D000000u + static_cast<std::uint32_t>(id);
        hood->neighbors[id].personData.assign(0xE7, 0);
        hood->neighbors[id].personData[0x3D] = 6;
    }
    hood->familyLots[6] = 10;
    hood->familyMembers[6] = {0x0D000007, 0x0D000008, 0x0D000009};
    world.setNeighborhood(hood);
    Vm vm(code, {}, &world);
    vm.globals[ts2::sim::global::kSelectedPerson] = dead.id;
    CHECK(vm.run(replacement, 0x1000).outcome == Outcome::True);
    CHECK(world.neighborPersonValue(9, 0x3D) == 0 && dead.personData[0x3D] == 0);
    const auto members = world.familyMemberGuids(6);
    CHECK(members.size() == 2 && members[0] == 0x0D000007 && members[1] == 0x0D000008);
    CHECK(vm.globals[ts2::sim::global::kSelectedPerson] == later.id && first.id < later.id);
    // Out of the family, it can't leave again.
    CHECK(vm.run(replacement, 0x1000).outcome == Outcome::False);
}

// "Set Selected Sim" (Generic Sims Call 0x19) gives control to the Sim in temp 0, or to none for 0.
// A Sim that can't be selected, or one control passes over (a baby), leaves the selection as it was.
// A Generic Sims Call tree: sets temps 0 to 4, then makes call `call`.
void addGenericCallTree(MemoryCodeSource& code, std::uint16_t instance, std::uint8_t call, std::array<std::int16_t, 5> temps) {
    std::vector<Instruction> tree;
    for (std::uint16_t i = 0; i < temps.size(); ++i) {
        tree.push_back(expr(owner::kTemp, i, op::kAssign, owner::kLiteral, static_cast<std::uint16_t>(temps[i]), static_cast<std::uint16_t>(i + 1), E));
    }
    Instruction in = primitiveCall(0x0001, T, F);
    in.operands[0] = call;
    tree.push_back(in);
    code.add(kObjectGroup, instance, bhav(tree));
}

// Generic Sims Call 0x22 measures between the centres of two lots of the neighborhood that places
// the lot being played, in whole tiles. A lot it doesn't place gives 0x7FFF.
void lotDistanceMeasuresBetweenLotCentres() {
    ts2::content::Neighborhood loaded;
    loaded.lotShapes[10] = {4, 4, std::nullopt, 0, 0, 0, 0};
    loaded.lotShapes[11] = {5, 3, std::nullopt, 5, 6, 1, 0};  // placed a quarter turn round: 3 by 5
    loaded.lotShapes[12] = {4, 4, std::nullopt, 0, 0, 0, 0};
    loaded.lotNeighborhoods = {{10, 1}, {11, 1}, {12, 2}};
    loaded.identity = ts2::nhoodid::NeighborhoodId{};
    loaded.identity->id = 1;
    MemoryCodeSource code;
    const auto hood = ts2::sim::savedNeighborhood(loaded, code);
    CHECK((hood->lotRects.at(11) == std::array<std::int32_t, 4>{5, 6, 8, 11}));
    ts2::sim::World world;
    world.setNeighborhood(hood);
    world.setLotNumber(10);
    addGenericCallTree(code, 0x1000, 0x22, {10, 11, 0, 0, 0});
    addGenericCallTree(code, 0x1001, 0x22, {10, 12, 0, 0, 0});
    addGenericCallTree(code, 0x1002, 0x22, {99, 10, 0, 0, 0});
    ts2::sim::SimObject& runner = world.create(kObjectGroup, typed(0x0BADF00D));
    Vm vm(code, {}, &world);
    CHECK(vm.run(runner, 0x1000).outcome == Outcome::True && runner.thread.temps[2] == 7);  // centres (2, 2) and (6, 8)
    CHECK(vm.run(runner, 0x1001).outcome == Outcome::True && runner.thread.temps[2] == 0x7FFF);
    CHECK(vm.run(runner, 0x1002).outcome == Outcome::True && runner.thread.temps[2] == 0x7FFF);
}

// Generic Sims Call 0x3E reads a family's funds scaled by a percent, rounded half to even, and sets
// them. The household playing the lot keeps them in the Budget globals. -2 is the lowest family id.
void familyFundsAreReadAndSet() {
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->familyLots = {{3, 0}, {5, 0}, {7, 10}};
    hood->familyFunds = {{3, 100}, {5, 12345}, {7, 999}};
    ts2::sim::World world;
    world.setNeighborhood(hood);
    world.setLotNumber(10);
    MemoryCodeSource code;
    addGenericCallTree(code, 0x1000, 0x3E, {5, 0, 0, 0, 100});
    addGenericCallTree(code, 0x1001, 0x3E, {5, 0, 0, 0, 50});
    addGenericCallTree(code, 0x1002, 0x3E, {5, 1, 3, 500, 100});
    addGenericCallTree(code, 0x1003, 0x3E, {-2, 0, 0, 0, 33});
    addGenericCallTree(code, 0x1004, 0x3E, {7, 0, 0, 0, 100});
    addGenericCallTree(code, 0x1005, 0x3E, {7, 1, 4, 1, 100});
    addGenericCallTree(code, 0x1006, 0x3E, {99, 0, 0, 0, 100});
    ts2::sim::SimObject& runner = world.create(kObjectGroup, typed(0x0BADF00D));
    Vm vm(code, {}, &world);
    const auto& t = runner.thread.temps;
    CHECK(vm.run(runner, 0x1000).outcome == Outcome::True && t[2] == 1 && t[3] == 2345);
    CHECK(vm.run(runner, 0x1001).outcome == Outcome::True && t[2] == 0 && t[3] == 6172);
    CHECK(vm.run(runner, 0x1002).outcome == Outcome::True && world.familyFunds(5) == 30500);
    CHECK(vm.run(runner, 0x1003).outcome == Outcome::True && t[2] == 0 && t[3] == 33);
    vm.globals[ts2::sim::global::kBudgetHigh] = 2;
    vm.globals[ts2::sim::global::kBudgetLow] = 0;
    CHECK(vm.run(runner, 0x1004).outcome == Outcome::True && t[2] == 2 && t[3] == 0);
    CHECK(vm.run(runner, 0x1005).outcome == Outcome::True && vm.globals[ts2::sim::global::kBudgetHigh] == 4 &&
          vm.globals[ts2::sim::global::kBudgetLow] == 1 && world.familyFunds(7) == 40001);
    CHECK(vm.run(runner, 0x1006).outcome == Outcome::Error);
    // A save writes the funds a script gave another family, and its last saved funds stay.
    ts2::fami::Family saved;
    saved.version = ts2::fami::kWrittenVersion;
    saved.funds = 12345;
    saved.funds2 = 777;
    ts2::dbpf::PackageImage neighborhood;
    neighborhood.resources = {ts2::dbpf::storeResource({ts2::fami::kType, 0xFFFFFFFF, 5, 0}, ts2::fami::write(saved))};
    neighborhood.dataOrder = {0};
    ts2::sim::fillNeighborhoodPackage(neighborhood, {}, 10, world, vm.globals);
    const auto& stored = neighborhood.resources[0];
    const ts2::fami::Family written = ts2::fami::parse(stored.compressed ? ts2::qfs::decompress(stored.bytes) : stored.bytes);
    CHECK(written.funds == 30500 && written.funds2 == 777);
}

// A neighborhood of family 6 (home lot 10: neighbors 8, a man of 30, and 9) and family 7 (neighbor 5).
std::shared_ptr<ts2::sim::SavedNeighborhood> twoFamilies() {
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {5, 8, 9};
    for (const std::int16_t id : std::initializer_list<std::int16_t>{5, 8, 9}) {
        hood->neighbors[id].guid = 0x0D000000u + static_cast<std::uint32_t>(id);
        hood->neighbors[id].personData.assign(0xE7, 0);
        hood->neighbors[id].personData[0x3D] = id == 5 ? 7 : 6;
    }
    hood->familyLots = {{6, 10}, {7, 0}};
    hood->familyFunds = {{6, 100}, {7, 12345}};
    return hood;
}

// Generic Sims Calls 0x05 (a family moving in brings its money), 0x16 (two neighbors become
// spouses), 0x24 (the family at home on a lot) and 0x4A (a template lot's id here).
void familyCallsOfMovingInAndMarrying() {
    ts2::sim::World world;
    const auto hood = twoFamilies();
    world.setNeighborhood(hood);
    world.setLotNumber(10);
    world.setLotRemap({{3, 12}});
    MemoryCodeSource code;
    addGenericCallTree(code, 0x1000, 0x05, {7, 0, 0, 0, 0});
    addGenericCallTree(code, 0x1001, 0x05, {99, 0, 0, 0, 0});
    addGenericCallTree(code, 0x1002, 0x16, {8, 5, 0, 0, 0});
    addGenericCallTree(code, 0x1003, 0x16, {8, 77, 0, 0, 0});
    addGenericCallTree(code, 0x1004, 0x24, {10, 0, 0, 0, 0});
    addGenericCallTree(code, 0x1005, 0x24, {11, 0, 0, 0, 0});
    addGenericCallTree(code, 0x1006, 0x4A, {3, 0, 0, 0, 0});
    addGenericCallTree(code, 0x1007, 0x4A, {4, 0, 0, 0, 0});
    ts2::sim::SimObject& runner = world.create(kObjectGroup, typed(0x0BADF00D));
    Vm vm(code, {}, &world);
    const auto& t = runner.thread.temps;
    ts2::sim::setFunds(vm.globals, 500);
    CHECK(vm.run(runner, 0x1000).outcome == Outcome::True && ts2::sim::funds(vm.globals) == 12845);
    CHECK(vm.run(runner, 0x1001).outcome == Outcome::False && ts2::sim::funds(vm.globals) == 12845);
    CHECK(vm.run(runner, 0x1002).outcome == Outcome::True);
    CHECK(world.familyTies(8, ts2::famt::TieType::Spouse) == std::vector<std::int16_t>{5});
    CHECK(world.familyTies(5, ts2::famt::TieType::Spouse) == std::vector<std::int16_t>{8});
    CHECK(vm.run(runner, 0x1003).outcome == Outcome::Error);
    CHECK(vm.run(runner, 0x1004).outcome == Outcome::True && t[1] == 6);
    CHECK(vm.run(runner, 0x1005).outcome == Outcome::True && t[1] == -1);
    CHECK(vm.run(runner, 0x1006).outcome == Outcome::True && t[1] == 12);
    CHECK(vm.run(runner, 0x1007).outcome == Outcome::True && t[1] == -1);
}

// Generic Sims Calls 0x52 to 0x54 and 0x3D put clothes in the wardrobe of a neighbor's family, and
// 0x4C tells whether one of the lot's work outfits suits a Sim.
void wardrobeAndWorkOutfitCalls() {
    ts2::sim::World world;
    world.setNeighborhood(twoFamilies());
    MemoryCodeSource code;
    const ts2::scenegraph::Link coat{0xEBCF3E27, 0x1C050000, 0x00012345, 0};
    const ts2::scenegraph::Link dress{0xEBCF3E27, 0x1C050000, 0x00000077, 0};
    code.resources = {coat};
    const auto clothesTree = [&](std::uint16_t instance, std::uint8_t call, std::int16_t neighbor) {
        const std::array<std::uint16_t, 8> temps{0, static_cast<std::uint16_t>(neighbor), 0x0001, 0x2345, 0x1C05, 0x0000, 0xEBCF, 0x3E27};
        std::vector<Instruction> tree;
        for (std::uint16_t i = 0; i < temps.size(); ++i) {
            tree.push_back(expr(owner::kTemp, i, op::kAssign, owner::kLiteral, temps[i], static_cast<std::uint16_t>(i + 1), E));
        }
        Instruction in = primitiveCall(0x0001, T, F);
        in.operands[0] = call;
        tree.push_back(in);
        code.add(kObjectGroup, instance, bhav(tree));
    };
    clothesTree(0x1000, 0x53, 8);
    clothesTree(0x1001, 0x52, 8);
    clothesTree(0x1002, 0x54, 8);
    clothesTree(0x1003, 0x52, 44);
    addGenericCallTree(code, 0x1004, 0x3D, {0x0010, 0x0D01, 8, 0, 0});
    addGenericCallTree(code, 0x1005, 0x4C, {2, 2, 0, 0, 0});
    addGenericCallTree(code, 0x1006, 0x4C, {3, 2, 0, 0, 0});
    addGenericCallTree(code, 0x1007, 0x4C, {4, 2, 0, 0, 0});
    for (const std::uint32_t guid : {0x0D000008u, 0x0D010010u}) {
        code.addObjectType(kObjectGroup, typed(guid));
    }
    ts2::sim::SimObject& runner = world.create(kObjectGroup, typed(0x0BADF00D));
    ts2::sim::SimObject& man = world.create(kObjectGroup, typed(0x0D000008, ts2::sim::kPersonType));
    CHECK(man.id == 2);
    man.personData[0x3A] = 30;
    Vm vm(code, {}, &world);
    CHECK(vm.run(runner, 0x1000).outcome == Outcome::False);
    CHECK(vm.run(runner, 0x1001).outcome == Outcome::True && world.familyWardrobeHas(6, coat));
    CHECK(vm.run(runner, 0x1000).outcome == Outcome::True);
    CHECK(vm.run(runner, 0x1002).outcome == Outcome::True);
    code.resources.clear();
    CHECK(vm.run(runner, 0x1002).outcome == Outcome::False);
    CHECK(vm.run(runner, 0x1003).outcome == Outcome::Error);

    CHECK(vm.run(runner, 0x1004).outcome == Outcome::Unsupported);  // nothing can read looks
    ts2::sim::World::OutfitObjectClothes clothes{true, true, {dress}};
    world.setOutfitObjectClothes([&](std::uint32_t guid, std::int16_t neighbor) {
        CHECK(guid == 0x0D010010 && neighbor == 8);
        return clothes;
    });
    CHECK(vm.run(runner, 0x1004).outcome == Outcome::True && world.familyWardrobeHas(6, dress));
    clothes = {true, false, {}};
    CHECK(vm.run(runner, 0x1004).outcome == Outcome::Error);
    clothes = {};
    CHECK(vm.run(runner, 0x1004).outcome == Outcome::False);

    world.setLotOutfits({{2, {{{"age", "8"}, {"gender", "2"}}, {}}}, {3, {{{"age", "8"}, {"gender", "1"}}, {}}}});
    CHECK(vm.run(runner, 0x1005).outcome == Outcome::True);
    CHECK(vm.run(runner, 0x1006).outcome == Outcome::False);  // a woman's
    CHECK(vm.run(runner, 0x1007).outcome == Outcome::False);  // the lot has none
    man.personData[0xAF] = 1;                                 // a young adult
    CHECK(vm.run(runner, 0x1005).outcome == Outcome::False);
}

// Generic Sims Call 0x12 pauses the game (0), lets it run (1) or sets its speed (2 and up), 0x29
// gives a Sim zits and 0x42 puts person data at a share of a range.
void speedZitsAndScaledPersonData() {
    ts2::sim::World world;
    MemoryCodeSource code;
    addGenericCallTree(code, 0x1000, 0x12, {0, 0, 0, 0, 0});
    addGenericCallTree(code, 0x1001, 0x12, {1, 0, 0, 0, 0});
    addGenericCallTree(code, 0x1002, 0x12, {3, 0, 0, 0, 0});
    Instruction zits = primitiveCall(0x0001, T, F);
    zits.operands[0] = 0x29;
    code.add(kObjectGroup, 0x1003, bhav({expr(owner::kStackObjectId, 0, op::kAssign, owner::kLiteral, 1, 1, E),
                                         expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 1, 2, E), zits}));
    Instruction scale = primitiveCall(0x0001, T, F);
    scale.operands[0] = 0x42;
    code.add(kObjectGroup, 0x1004, bhav({scale}, 4));
    ts2::sim::SimObject& sim = world.create(kObjectGroup, typed(0x0D000008, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    const auto& g = vm.globals;
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True && g[ts2::sim::global::kPaused] == 1);
    CHECK(vm.run(sim, 0x1002).outcome == Outcome::True && g[ts2::sim::global::kPaused] == 1 && g[ts2::sim::global::kSpeed] == 3);
    CHECK(vm.run(sim, 0x1001).outcome == Outcome::True && g[ts2::sim::global::kPaused] == 0 && g[ts2::sim::global::kSpeed] == 3);
    CHECK(vm.run(sim, 0x1003).outcome == Outcome::True && sim.faceOverrides.size() == 1 && sim.faceOverrides[0].on);
    sim.personData[0x10] = 250;
    const std::array<std::int16_t, 4> range{0x0B, -100, 100, 0x10};
    CHECK(vm.run(sim, 0x1004, range).outcome == Outcome::True && sim.personData[0x0B] == -50);
    const std::array<std::int16_t, 4> tooWide{0x0B, -1002, 100, 0x10};
    CHECK(vm.run(sim, 0x1004, tooWide).outcome == Outcome::True && sim.personData[0x0B] == -50);
}

// Generic Sims Call 0x4F starts an object over: its data and attributes go back to a new object's,
// Init runs at once and Main from its next turn. Where it stands stays.
void anObjectStartsOver() {
    MemoryCodeSource code;
    addGenericCallTree(code, 0x1000, 0x4F, {2, 0, 0, 0, 0});
    addGenericCallTree(code, 0x1001, 0x4F, {1, 0, 0, 0, 0});
    addGenericCallTree(code, 0x1002, 0x4F, {99, 0, 0, 0, 0});
    code.addObjectType(kObjectGroup, typed(0x51515152));
    ts2::sim::World world;
    ts2::sim::SimObject& runner = world.create(kObjectGroup, typed(0x51515152));
    ts2::sim::SimObject& fridge = world.create(kObjectGroup, typed(0x51515152));
    fridge.attributes.assign(8, 5);
    fridge.semiAttributes[0] = 5;
    fridge.data[0x08] = 4;
    fridge.data[0x01] = 2;
    fridge.x = 12 << 16;
    Vm vm(code, {}, &world);
    CHECK(vm.run(runner, 0x1000).outcome == Outcome::True);
    CHECK(fridge.attributes == std::vector<std::int16_t>(8, 0) && fridge.semiAttributes[0] == 0);
    CHECK(fridge.data[0x08] == 0 && fridge.data[0x01] == 2 && fridge.x == 12 << 16);
    CHECK(vm.run(runner, 0x1002).outcome == Outcome::True);
    // Its own code: the object has no Main here, so its run is over, and what follows never runs.
    runner.attributes.assign(8, 5);
    CHECK(vm.run(runner, 0x1001).outcome == Outcome::True);
    CHECK(runner.attributes == std::vector<std::int16_t>(8, 0) && runner.thread.frames.empty());
}

// An object that starts itself over goes straight on in its new Main, from a called tree too. From a
// tree run at once, Main runs in that tree's place, which may not wait.
void anObjectStartsItselfOver() {
    MemoryCodeSource code;
    addGenericCallTree(code, 0x1000, 0x4F, {1, 0, 0, 0, 0});
    // 0x1001 calls 0x1000 and would then mark data 0x31.
    Instruction call;
    call.opcode = 0x1000;
    call.trueTarget = call.falseTarget = 1;
    code.add(kObjectGroup, 0x1001, bhav({call, expr(owner::kMyData, 0x31, op::kAssign, owner::kLiteral, 7, T, F)}));
    // Main counts in the global 0x20, which outlasts the reset, and sleeps.
    code.add(kObjectGroup, 0x1002, bhav({expr(owner::kGlobal, 0x20, op::kAdd, owner::kLiteral, 1, 1, F),
                                         expr(owner::kParam, 0, op::kAssign, owner::kLiteral, 5, 2, F), primitiveCall(0x0000, T, F)}));
    std::vector<ts2::objf::Function> functions(0x30);
    functions[1].action = 0x1002;
    code.addFunctions(kObjectGroup, functions);
    code.addObjectType(kObjectGroup, typed(0x51515152));
    ts2::sim::World world;
    ts2::sim::SimObject& object = world.create(kObjectGroup, typed(0x51515152));
    Vm vm(code, {}, &world);
    CHECK(vm.run(object, 0x1001).outcome == Outcome::Sleeping);
    CHECK(vm.globals[0x20] == 1 && object.data[0x31] == 0 && !object.failedRun);
    CHECK(object.thread.frames.size() == 1 && object.thread.frames[0].instance == 0x1002);

    const RunResult nested = vm.runOnObjectNow(object, kObjectGroup, 0x1001, object.id, {});
    CHECK(nested.outcome == Outcome::False && object.failedRun && vm.globals[0x20] == 2 && object.data[0x31] == 0);
}

// The land part of a lot's value counts the lot's tiles less a row along each road side, and halves
// round as the game's sum rounds them (97.5 just under its float gives 97).
void landValueLeavesOutTheRoadRows() {
    CHECK(ts2::sim::landValue(4, 4, 4) == 6800);   // 30 x 40 tiles
    CHECK(ts2::sim::landValue(4, 5, 1) == 8700);   // 30 x 50, 97.5 -> 97
    CHECK(ts2::sim::landValue(5, 6, 2) == 15200);  // 50 x 50, 162.5 -> 162
    CHECK(ts2::sim::landValue(3, 2, 8) == 900);    // 30 x 10, 19.5 -> 19
    CHECK(ts2::sim::landValue(3, 3, 0) == 4800);
}

// The object parts of a lot's value add sale values: furnishings apart from objects with a build
// type and modular stairs. Off-lot objects, controllers and parts other than the lead count nothing.
void objectsValueSplitsFurnishingsFromBuildObjects() {
    MemoryCodeSource code;
    ts2::sim::World world;
    const auto place = [&](ts2::objd::ObjectDefinition definition, std::int16_t value) -> ts2::sim::SimObject& {
        code.addObjectType(kObjectGroup, definition);
        auto& object = world.create(kObjectGroup, std::move(definition));
        object.tile = ts2::sim::Tile{1, 1, 1};
        object.data[0x13] = object.id;
        object.data[0x29] = value;
        object.data[0x2B] = 0x0A;
        return object;
    };
    place(typed(0x0A000001), 100);  // a furnishing
    auto window = typed(0x0A000002, 9);
    window.fields[0x45] = 2;
    place(window, 300).data[0x2B] = 0x1A;
    place(typed(0x0A000003, 11), 40).data[0x2B] = 0x1A;  // a modular stair piece
    place(typed(0x0A000004), 1000).tile.reset();       // off the lot
    place(typed(0x0A000005, 7), 500);                   // a controller
    auto& sold = place(typed(0x0A000006), 80);
    sold.data[0x6A] = 1;
    sold.data[0x69] = 60;
    sold.data[0x0F] = 1;                                // halved: 30
    auto part = typed(0x0A000007);
    part.fields[ts2::objd::field::kMultiTileMasterId] = 1;
    place(part, 900).data[0x13] = 1;                    // not its own lead
    const auto value = ts2::sim::objectsValue(world, code);
    CHECK(value.furnishings == 130);
    CHECK(value.buildObjects == 340);
    CHECK(value.stairPieces.size() == 1);
    CHECK(ts2::sim::railingsOf(1) == 0 && ts2::sim::railingsOf(2) == 1 && ts2::sim::railingsOf(3) == 1 && ts2::sim::railingsOf(4) == 2);
    auto lead = typed(0x0A000008);
    lead.fields[ts2::objd::field::kMultiTileMasterId] = 2;
    const std::int16_t leadId = place(lead, 6500).id;
    auto& panel = place(typed(0x0A000009), 0);
    panel.definition.fields[ts2::objd::field::kMultiTileMasterId] = 2;
    panel.data[0x13] = leadId;
    CHECK(ts2::sim::objectsValue(world, code).furnishings == 6630);
    panel.data[0x0F] = 1000;
    CHECK(ts2::sim::objectsValue(world, code).furnishings == 3380);
    // Worthless (object data 0x6A bit 2) beats a sale price.
    sold.data[0x6A] = 3;
    CHECK(ts2::sim::saleValue(sold) == 0);
}

void stairRailingsGoOnThePointersSide() {
    using namespace ts2::sim;
    CHECK(railingSide(4.0f, 5.0f, 4.5f, 5.5f, 0, false) == 1 && railingSide(5.0f, 5.0f, 4.5f, 5.5f, 0, false) == 0);
    CHECK(railingSide(4.5f, 5.0f, 4.5f, 5.5f, 2, false) == 1 && railingSide(4.5f, 5.5f, 4.5f, 5.5f, 2, false) == 0);
    CHECK(railingSide(4.5f, 5.0f, 4.5f, 5.5f, 4, false) == 1 && railingSide(4.0f, 5.0f, 4.5f, 5.5f, 4, false) == 0);
    CHECK(railingSide(4.5f, 5.5f, 4.5f, 5.5f, 6, false) == 1 && railingSide(4.5f, 5.0f, 4.5f, 5.5f, 6, false) == 0);
    CHECK(railingSide(4.0f, 5.0f, 4.5f, 5.5f, 0, true) == 0 && railingSide(5.0f, 5.0f, 4.5f, 5.5f, 0, true) == 1);
    CHECK(startingRailings(0, false) == 1 && startingRailings(0, true) == 4 && startingRailings(3, true) == 3);
    CHECK(withRailing(1, 0) == 2 && withRailing(1, 1) == 3 && withRailing(2, 1) == 4 && withRailing(3, 0) == 4);
    CHECK(withRailing(2, 0) == 2 && withRailing(3, 1) == 3 && withRailing(4, 0) == 4);
    CHECK(withoutRailing(4, 0) == 3 && withoutRailing(4, 1) == 2 && withoutRailing(2, 0) == 1 && withoutRailing(3, 1) == 1);
    CHECK(withoutRailing(2, 1) == 2 && withoutRailing(3, 0) == 3 && withoutRailing(1, 0) == 1);
}

void objectsValueFindsTelephoneBabyAndComputer() {
    MemoryCodeSource code;
    ts2::sim::World world;
    auto& device = world.create(kObjectGroup, typed(0x0A000001));
    auto& person = world.create(kObjectGroup, typed(0x0A000002, ts2::sim::kPersonType));
    person.personData[0x3A] = 2;
    const auto found = [&] {
        const auto value = ts2::sim::objectsValue(world, code);
        return std::array{value.telephone, value.baby, value.computer};
    };
    CHECK((found() == std::array{false, false, false}));
    device.data[0x3B] = 1;
    person.personData[0x3A] = 1;
    CHECK((found() == std::array{true, true, false}));
    device.data[0x3B] = 30;
    person.personData[0xBA] = 1;
    CHECK((found() == std::array{false, false, true}));
}

// On a 2 x 2 lot: a wall, a wall with no counted tile beside it, a half wall where a platform's side
// can go, and floors on two tiles, one of them locked.
void buildingValueSumsWallsCoveringsAndFloors() {
    using namespace ts2::content;
    const auto grid = [](std::size_t elementSize) {
        ts2::array3d::Array3D g;
        g.width = g.height = 2;
        g.levels = 1;
        g.elementSize = elementSize;
        g.elements.assign(4 * elementSize, 0);
        return g;
    };
    Lot lot;
    lot.worldBounds = WorldBounds{0, 0, 0, 1, 1, 0};
    auto floors = grid(8), surfaces = grid(4), locked = grid(1);
    for (const std::size_t tile : {0u, 3u}) {
        for (std::size_t q = 0; q < 4; ++q) {
            floors.elements[tile * 8 + q * 2] = 5;
            surfaces.elements[tile * 4 + q] = 1;
        }
    }
    surfaces.elements[3] = 0;  // three quarters on the first tile
    locked.elements[3] = 1;
    lot.grids = {{kFloorGridInstance, floors}, {kSurfaceGridInstance, surfaces}, {kLockedTileGridInstance, locked}};
    lot.floorPatterns[5].name = "0000000a";
    // Pattern id 0 can be a real pattern. The scripts' own patterns cost nothing.
    lot.wallPatterns[0].name = "0000000b";
    lot.wallPatterns[1].name = "blank";
    const auto point = [](std::int32_t id, float x, float y) {
        ts2::wallgraph::Point p;
        p.id = id;
        p.x = x;
        p.y = y;
        return p;
    };
    const auto wall = [](std::int32_t id, std::int32_t from, std::int32_t to) {
        ts2::wallgraph::Wall w;
        w.id = id;
        w.from = from;
        w.to = to;
        return w;
    };
    ts2::wallgraph::WallGraph graph;
    graph.points = {point(1, 0, 0), point(2, 1, 0), point(3, 2, 1), point(4, 2, 2), point(5, 0, 1), point(6, 1, 1)};
    graph.walls = {wall(1, 1, 2), wall(2, 3, 4), wall(3, 5, 6)};
    lot.wallLayers[24] = graph;
    const auto covering = [](std::uint32_t id, std::uint32_t type, std::uint16_t left, std::uint16_t right) {
        ts2::walllayer::Entry e;
        e.wall = id;
        e.type = type;
        e.left = left;
        e.right = right;
        return e;
    };
    constexpr std::uint32_t kHalfWall = 0x20000;
    lot.savedWallCoverings = {covering(1, 1, 0, 1), covering(2, 1, 0, 0), covering(3, kHalfWall, 0, 0)};
    BuildScripts scripts;
    scripts.wallStyles[1].mayChangeSurface = true;
    BuildingPrices prices;
    prices.wallStyles = {{1, 70}, {kHalfWall, 25}};
    prices.wallCoverings = {{0x0B, 8}};
    prices.floorCoverings = {{0x0A, 10}};
    // 70 + 8 for the wall, 25 for the half wall and 3 quarters of 10 for the floor.
    CHECK(buildingValue(lot, scripts, prices) == 110);
    // The platform's side under the half wall is charged as another half wall.
    ts2::wallgraph::WallGraph stage;
    stage.points = {point(1, 1, 1), point(2, 0, 1)};
    stage.walls = {wall(1, 1, 2)};
    lot.stageWalls = stage;
    CHECK(buildingValue(lot, scripts, prices) == 135);
    // A corner no lot can have leaves its wall out.
    lot.stageWalls->points[0].x = std::numeric_limits<float>::quiet_NaN();
    lot.stageWalls->points[1].y = 1e30f;
    CHECK(buildingValue(lot, scripts, prices) == 110);
    // A wall graph or bounds that can't be read leave the value unknown, not 0.
    lot.problems = {{24, "wall graph"}};
    CHECK(!buildingValue(lot, scripts, prices));
    lot.problems.clear();
    const auto bounds = std::exchange(lot.worldBounds, std::nullopt);
    CHECK(!buildingValue(lot, scripts, prices));
    lot.worldBounds = bounds;
    CHECK(hasBuilding(lot, scripts));
    lot.wallLayers.clear();
    CHECK(hasBuilding(lot, scripts));
    lot.grids[kLockedTileGridInstance].elements.assign(4, 1);
    CHECK(!hasBuilding(lot, scripts));
    // Broken bounds end at the grid.
    lot.worldBounds->maxX = 0x7FFFFFFF;
    CHECK(!hasBuilding(lot, scripts));
}

// Generic Sims Call 0x32 shares out the funds a neighbor's family lot saved, or the family's worth.
void neighborFamilyShareReadsTheSavedFunds() {
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    const auto addNeighbor = [&](std::int16_t id, std::uint32_t guid) { hood->neighbors[id].guid = guid; };
    addNeighbor(20, 0x0D0000A0);
    addNeighbor(21, 0x0D0000A1);
    addNeighbor(22, 0x0D0000A2);
    addNeighbor(23, 0x0D0000A3);
    addNeighbor(24, 0x0D0000A4);
    addNeighbor(25, 0x0D0000A5);
    addNeighbor(26, 0x0D0000A6);
    // Neighbor 20 is also listed by family 2, which the game lists after family 7 (a lower rank).
    hood->familyMembers = {{2, {0x0D0000A0}}, {3, {0x0D0000A4}}, {7, {0x0D0000A0}}, {8, {0x0D0000A2}}, {9, {0x0D0000A3}}, {10, {0x0D0000A5}}, {11, {0x0D0000A6}}};
    hood->familyRanks = {{2, 4}, {7, 9}};
    hood->familyLots = {{2, 12}, {3, 10}, {7, 11}, {8, 12}, {9, 14}, {10, 15}, {11, 16}};
    hood->familyFunds = {{7, 5000}, {9, 400}};
    for (const std::int32_t lot : {10, 11, 12, 15, 16}) {
        hood->lotTypes[lot] = 0;
    }
    hood->lotTypes[14] = 9;
    hood->businesses[15] = ts2::business::Business{};
    hood->businesses[15]->rank = 3;
    hood->businesses[16] = std::nullopt;  // an unreadable record
    ts2::sim::World world;
    world.setNeighborhood(hood);
    world.setLotNumber(10);
    world.setSavedLotMoneyReader([](std::int32_t lot) -> std::optional<ts2::sim::World::SavedLotMoney> {
        if (lot == 11) {
            return ts2::sim::World::SavedLotMoney{12347, 80000};
        }
        if (lot == 10 || lot >= 14) {
            return ts2::sim::World::SavedLotMoney{1000, 50000};
        }
        return std::nullopt;
    });
    MemoryCodeSource code;
    const auto shareTree = [&](std::uint16_t instance, std::array<std::int16_t, 6> temps) {
        std::vector<Instruction> tree;
        for (std::uint16_t i = 0; i < temps.size(); ++i) {
            tree.push_back(expr(owner::kTemp, i, op::kAssign, owner::kLiteral, static_cast<std::uint16_t>(temps[i]), static_cast<std::uint16_t>(i + 1), E));
        }
        Instruction in = primitiveCall(0x0001, T, F);
        in.operands[0] = 0x32;
        tree.push_back(in);
        code.add(kObjectGroup, instance, bhav(tree));
    };
    shareTree(0x1000, {0, 20, 25, 7, 7, 0});
    shareTree(0x1001, {1, 20, 25, 7, 7, 0});
    shareTree(0x1002, {0, 20, 100, 7, 7, 1});
    shareTree(0x1003, {0, 21, 100, 7, 7, 0});
    shareTree(0x1004, {0, 22, 100, 7, 7, 0});
    shareTree(0x1005, {0, 23, 100, 7, 7, 1});
    shareTree(0x1006, {0, 99, 100, 7, 7, 0});
    shareTree(0x1007, {0, 20, 0, 7, 7, 0});
    shareTree(0x1008, {0, 24, 100, 7, 7, 1});
    shareTree(0x1009, {0, 25, 100, 7, 7, 1});
    shareTree(0x100A, {0, 26, 100, 7, 7, 1});
    ts2::sim::SimObject& runner = world.create(kObjectGroup, typed(0x0BADF00D));
    Vm vm(code, {}, &world);
    vm.globals[ts2::sim::global::kBudgetHigh] = 2;
    vm.globals[ts2::sim::global::kBudgetLow] = 0;
    const auto& t = runner.thread.temps;
    CHECK(vm.run(runner, 0x1000).outcome == Outcome::True && t[3] == 0 && t[4] == 3087);
    CHECK(vm.globals[ts2::sim::global::kBudgetHigh] == 2 && vm.globals[ts2::sim::global::kBudgetLow] == 0);
    CHECK(vm.run(runner, 0x1001).outcome == Outcome::True && t[3] == 0 && t[4] == 3087);
    CHECK(vm.globals[ts2::sim::global::kBudgetHigh] == 2 && vm.globals[ts2::sim::global::kBudgetLow] == 3087);
    CHECK(vm.run(runner, 0x1002).outcome == Outcome::True && t[3] == 8 && t[4] == 5000);
    CHECK(vm.run(runner, 0x1003).outcome == Outcome::True && t[3] == 7 && t[4] == 7);
    CHECK(vm.run(runner, 0x1004).outcome == Outcome::True && t[3] == 7 && t[4] == 7);
    CHECK(vm.run(runner, 0x1005).outcome == Outcome::True && t[3] == 0 && t[4] == 400);
    CHECK(vm.run(runner, 0x1006).outcome == Outcome::Error);
    CHECK(vm.run(runner, 0x1007).outcome == Outcome::True && t[3] == 7 && t[4] == 7);
    CHECK(vm.run(runner, 0x1008).outcome == Outcome::Unsupported);
    CHECK(vm.run(runner, 0x1009).outcome == Outcome::True && t[3] == 5 && t[4] == 3);
    CHECK(vm.run(runner, 0x100A).outcome == Outcome::Unsupported);
    // The household playing the lot has the live funds and the lot's value as it stands.
    world.setLotValueParts(ts2::sim::LotValueParts{6800, 1000, 200, 101});
    CHECK(vm.run(runner, 0x1008).outcome == Outcome::True && t[3] == 3 && t[4] == 1167);
    // In a college neighborhood a house is worth the tuning's share of its value (0.25 without the tuning).
    vm.globals[0x36] = 2;
    CHECK(vm.run(runner, 0x1002).outcome == Outcome::True && t[3] == 2 && t[4] == 5000);
}

void setSelectedSimPassesControl() {
    MemoryCodeSource code;
    const auto selectTree = [&](std::uint16_t instance, std::int16_t target) {
        Instruction select = primitiveCall(0x0001, T, F);
        select.operands[0] = 0x19;
        code.add(kObjectGroup, instance, bhav({expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, target, 1, E), select}));
    };
    ts2::sim::World world;
    ts2::sim::SimObject& runner = world.create(kObjectGroup, typed(0x0BADF00D));
    const auto person = [&](std::uint32_t guid, std::int16_t selectionFlags) -> ts2::sim::SimObject& {
        ts2::sim::SimObject& s = world.create(kObjectGroup, typed(guid, ts2::sim::kPersonType));
        s.personData[0x9E] = selectionFlags;
        return s;
    };
    const ts2::sim::SimObject& adult = person(0x0D000001, 1);
    const ts2::sim::SimObject& baby = person(0x0D000002, 3);
    const ts2::sim::SimObject& visitor = person(0x0D000003, 0);
    selectTree(0x1000, adult.id);
    selectTree(0x1001, baby.id);
    selectTree(0x1002, visitor.id);
    selectTree(0x1003, 0);
    selectTree(0x1004, runner.id);
    selectTree(0x1005, 99);
    Vm vm(code, {}, &world);
    auto& selected = vm.globals[ts2::sim::global::kSelectedPerson];
    CHECK(vm.run(runner, 0x1000).outcome == Outcome::True && selected == adult.id);
    CHECK(vm.run(runner, 0x1001).outcome == Outcome::True && selected == adult.id);
    CHECK(vm.run(runner, 0x1002).outcome == Outcome::True && selected == adult.id);
    CHECK(vm.run(runner, 0x1003).outcome == Outcome::True && selected == 0);
    CHECK(vm.run(runner, 0x1004).outcome == Outcome::Error);
    CHECK(vm.run(runner, 0x1005).outcome == Outcome::Error);
}

// Neighbor data field 6 ("house number") is the lot of the neighbor's family (person data 0x3D).
void neighborHouseNumberIsTheFamilysLot() {
    ts2::sim::World world;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {8, 9};
    hood->neighbors[8].personData.assign(0x40, 0);
    hood->neighbors[8].personData[0x3D] = 3;
    hood->neighbors[9].personData.assign(0x40, 0);
    hood->familyLots[3] = 10;
    world.setNeighborhood(hood);
    CHECK(world.neighborData(8, 6) == std::int16_t{10} && world.neighborData(9, 6) == std::int16_t{0});
}

void neighborDataTellsTheHouseholdBeingPlayed() {
    ts2::sim::World world;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {8, 9};
    hood->neighbors[8].guid = 0x108;
    hood->neighbors[9].guid = 0x109;
    hood->familyLots = {{3, 10}, {4, 10}, {5, 11}};
    hood->familyRanks = {{3, 1}, {4, 2}, {5, 3}};
    hood->familyMembers = {{3, {0x109}}, {4, {0x108}}};
    world.setNeighborhood(hood);
    const auto played = [&](std::int32_t lot) {
        world.setLotNumber(lot);
        return std::array{world.neighborData(8, 1).value_or(-1), world.neighborData(9, 1).value_or(-1)};
    };
    CHECK((played(10) == std::array<std::int16_t, 2>{1, 0}));
    CHECK((played(12) == std::array<std::int16_t, 2>{0, 0}));
    world.setLotTrip({true, false, 2, 10});
    CHECK((played(12) == std::array<std::int16_t, 2>{1, 0}));
}

void simsWhoMovedAwayLeaveTheLot() {
    constexpr std::size_t kType = 0x20, kAge = 0x3A, kFamily = 0x3D, kHomeLot = 0x43, kFlags = 0x54;
    ts2::sim::World world;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {1, 2, 3, 4, 5, 6, 7};
    const std::array<std::int16_t, 7> families{3, 4, 5, 3, 0, 32001, 4};
    const std::array<std::int16_t, 7> ages{30, 30, 30, 16, 30, 30, 30};
    hood->familyLots = {{0, 0}, {3, 10}, {4, 11}, {5, 0}, {32001, 0}};
    hood->familyMembers = {{3, {0x101, 0x104}}, {4, {0x102, 0x107}}, {5, {0x103}}};
    std::vector<std::int16_t> ids;
    for (std::int16_t i = 1; i <= 7; ++i) {
        const auto at = static_cast<std::size_t>(i - 1);
        const std::uint32_t guid = 0x100u + static_cast<std::uint32_t>(i);
        auto& neighbor = hood->neighbors[i];
        neighbor.guid = guid;
        neighbor.personData.assign(231, 0);
        neighbor.personData[kAge] = ages[at];
        neighbor.personData[kFamily] = families[at];
        auto& sim = world.create(kObjectGroup, typed(guid, ts2::sim::kPersonType));
        sim.personData[kAge] = i == 4 ? 15 : 30;
        sim.personData[kType] = i == 2 ? 0 : 1;
        ids.push_back(sim.id);
    }
    world.setNeighborhood(hood);
    world.setLotNumber(10);
    const auto saved = ts2::sim::simsAsSaved(world);
    ts2::sim::linkSimsToNeighbors(world);
    ts2::sim::countInHousehold(world);
    CHECK(world.find(ids[0])->personData[kType] == 0 && world.find(ids[6])->personData[kType] == 1);
    const auto leaving = [&] { return ts2::sim::simsWhoLeft(world, saved, [](const ts2::sim::SimObject&) { return true; }); };
    CHECK((leaving() == std::vector<std::int16_t>{ids[1], ids[2], ids[3], ids[4]}));
    CHECK(ts2::sim::simsWhoLeft(world, saved, [](const ts2::sim::SimObject&) { return false; }).empty());
    world.find(ids[4])->personData[kHomeLot] = 10;
    world.find(ids[1])->personData[kFlags] = 0x800;
    CHECK((leaving() == std::vector<std::int16_t>{ids[2], ids[3]}));
    world.find(ids[1])->personData[kFlags] = 0;
    world.setLotType(5);
    CHECK((leaving() == std::vector<std::int16_t>{ids[2], ids[3]}));
}

void templatePeopleAndAbsentSimsAreNotKept() {
    MemoryCodeSource code;
    ts2::content::Lot lot;
    const std::array<std::uint16_t, 4> kinds{0x10, 0x11, ts2::sim::kPersonType, 0};
    for (std::size_t i = 0; i < kinds.size(); ++i) {
        ts2::objt::Entry entry;
        entry.guid = 0x1000 + static_cast<std::uint32_t>(i);
        entry.index = static_cast<std::uint16_t>(i + 1);
        code.addObjectType(kObjectGroup, typed(entry.guid, kinds[i]));
        lot.types.entries.push_back(entry);
        ts2::content::LotObject saved;
        saved.id = static_cast<std::uint16_t>(i + 1);
        saved.type = entry;
        lot.objects.push_back(saved);
    }
    ts2::sim::World world;
    ts2::sim::buildWorld(lot, code, world);
    CHECK(world.find(1) == nullptr && world.find(2) == nullptr && world.find(3) != nullptr && world.find(4) != nullptr);
}

// "Neighbor in stack object" (owner 0x18): fields computed from the neighbor whose id is in the
// stack object. Field 1: whether the neighbor is in the family living on this lot. Fields 7, 8 and 10
// are bits 0, 1 and 3 of the flags of the neighbor's family, only while that family has a lot. Field 9 is
// how many neighbors with a family of their own are friends of one of its members.
void neighborFieldsComeFromTheNeighbor() {
    constexpr std::uint32_t kNeighborGuid = 0x0A000101;
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kStackObjectId, 0, op::kAssign, owner::kParam, 0, 1, E),
        expr(owner::kTemp, 0, op::kAssign, ts2::sim::owner::kNeighborInStackObject, 0, 2, E),
        expr(owner::kTemp, 1, op::kAssign, ts2::sim::owner::kNeighborInStackObject, 2, 3, E),
        expr(owner::kTemp, 2, op::kAssign, ts2::sim::owner::kNeighborInStackObject, 4, 4, E),
        expr(owner::kTemp, 3, op::kAssign, ts2::sim::owner::kNeighborInStackObject, 11, T, E),
    }, 1));
    code.add(kObjectGroup, 0x1001, bhav({
        expr(owner::kStackObjectId, 0, op::kAssign, owner::kParam, 0, 1, E),
        expr(owner::kTemp, 0, op::kAssign, ts2::sim::owner::kNeighborInStackObject, 1, 2, E),
        expr(owner::kTemp, 1, op::kAssign, ts2::sim::owner::kNeighborInStackObject, 9, T, E),
    }, 1));
    code.add(kObjectGroup, 0x1002, bhav({
        expr(owner::kStackObjectId, 0, op::kAssign, owner::kParam, 0, 1, E),
        expr(owner::kTemp, 4, op::kAssign, ts2::sim::owner::kNeighborInStackObject, 7, 2, E),
        expr(owner::kTemp, 5, op::kAssign, ts2::sim::owner::kNeighborInStackObject, 8, 3, E),
        expr(owner::kTemp, 6, op::kAssign, ts2::sim::owner::kNeighborInStackObject, 10, T, E),
    }, 1));
    ts2::sim::World world;
    auto& me = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& neighborSim = world.create(kObjectGroup, typed(kNeighborGuid, ts2::sim::kPersonType));
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {14, 15};
    std::vector<std::int16_t> personData(231, 0);
    personData[0x3A] = 19;
    personData[0x3D] = 3;
    hood->neighbors[14] = {kNeighborGuid, personData};
    personData[0x3D] = 4;
    hood->neighbors[15] = {0x0A000102, personData};
    hood->familyLots = {{3, 5}, {4, 0}};
    hood->familyFlags = {{3, 0x9}, {4, 0xB}};
    hood->familyMembers = {{3, {kNeighborGuid}}, {4, {0x0A000102}}};
    // 14 and 15 are friends both ways (relationship value 1 bit 0x10).
    const std::int16_t a = 14, b = 15;
    const std::pair fromA{a, b}, fromB{b, a};
    hood->relationships[fromA] = std::vector<std::int32_t>(10, 0);
    hood->relationships[fromA][1] = 0x10;
    hood->relationships[fromB] = hood->relationships[fromA];
    world.setNeighborhood(hood);
    world.setLotNumber(5);
    Vm vm(code, {}, &world);

    const std::int16_t onLot[] = {14};
    CHECK(vm.run(me, 0x1000, onLot).outcome == Outcome::True);
    CHECK(me.thread.temps[0] == neighborSim.id && me.thread.temps[1] == 19 && me.thread.temps[2] == 0 &&
          me.thread.temps[3] == 0);
    const std::int16_t elsewhere[] = {15};
    CHECK(vm.run(me, 0x1000, elsewhere).outcome == Outcome::True);
    CHECK(me.thread.temps[0] == 0 && me.thread.temps[1] == 19);
    const std::int16_t unknown[] = {99};
    CHECK(vm.run(me, 0x1000, unknown).outcome == Outcome::True);
    CHECK(me.thread.temps[0] == 0 && me.thread.temps[1] == 0);
    CHECK(vm.run(me, 0x1002, onLot).outcome == Outcome::True);
    CHECK(me.thread.temps[4] == 1 && me.thread.temps[5] == 0 && me.thread.temps[6] == 1);
    world.setFamilyHomeFlags(3, ts2::sim::World::kHasBaby);
    CHECK(vm.run(me, 0x1002, onLot).outcome == Outcome::True);
    CHECK(me.thread.temps[4] == 0 && me.thread.temps[5] == 1 && me.thread.temps[6] == 0);
    CHECK(world.familyFlags(3) == 2 && world.familyFlags(4) == 0xB);
    CHECK(vm.run(me, 0x1002, elsewhere).outcome == Outcome::True);  // no lot: no flags
    CHECK(me.thread.temps[4] == 0 && me.thread.temps[5] == 0 && me.thread.temps[6] == 0);
    CHECK(vm.run(me, 0x1001, onLot).outcome == Outcome::True && me.thread.temps[0] == 1 && me.thread.temps[1] == 1);
    CHECK(vm.run(me, 0x1001, elsewhere).outcome == Outcome::True && me.thread.temps[0] == 0 && me.thread.temps[1] == 1);
    hood->relationships[fromA][3] = 1;  // value 3 set: not friends
    CHECK(vm.run(me, 0x1001, onLot).outcome == Outcome::True && me.thread.temps[1] == 0);
}

Instruction arrayOp(std::uint8_t op, std::uint8_t whose, std::uint16_t array, std::uint8_t valueOwner,
                    std::uint16_t valueData, std::uint8_t iteratorOwner, std::uint16_t iteratorData,
                    std::uint16_t t, std::uint16_t f) {
    Instruction in = primitiveCall(0x0076, t, f);
    in.operands[1] = op;
    in.operands[2] = whose;
    in.operands[3] = static_cast<std::uint8_t>(array);
    in.operands[4] = static_cast<std::uint8_t>(array >> 8);
    in.operands[5] = valueOwner;
    in.operands[6] = static_cast<std::uint8_t>(valueData);
    in.operands[7] = static_cast<std::uint8_t>(valueData >> 8);
    in.operands[8] = iteratorOwner;
    in.operands[9] = static_cast<std::uint8_t>(iteratorData);
    in.operands[10] = static_cast<std::uint8_t>(iteratorData >> 8);
    return in;
}

// Array Operation on "my" object arrays. A new object has as many arrays as OBJD field 59.
void arrayOperationsWorkOnObjectArrays() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({
        arrayOp(5, 0, 1, owner::kLiteral, 30, 0, 0, 1, E),                // push back 30
        arrayOp(4, 0, 1, owner::kLiteral, 10, 0, 0, 2, E),                // push front 10
        arrayOp(5, 0, 1, owner::kLiteral, 20, 0, 0, 3, E),                // push back 20: 10 30 20
        arrayOp(13, 0, 1, 0, 0, 0, 0, 4, E),                              // sort ascending: 10 20 30
        arrayOp(1, 0, 1, owner::kTemp, 0, 0, 0, 5, E),                    // size -> temp 0
        expr(owner::kTemp, 1, op::kAssign, owner::kLiteral, 0, 6, E),
        arrayOp(10, 0, 1, owner::kLiteral, 30, owner::kTemp, 1, 7, E),    // find 30 -> temp 1
        arrayOp(12, 0, 1, 0, 0, 0, 0, 8, E),                              // sort descending: 30 20 10
        arrayOp(9, 0, 1, 0, 0, owner::kLiteral, 0, 9, E),                 // remove at 0: 20 10
        arrayOp(10, 0, 1, owner::kLiteral, 99, owner::kTemp, 1, E, T),    // find 99: false
    }));
    code.add(kObjectGroup, 0x1001, bhav({arrayOp(0, 0, 2, 0, 0, 0, 0, T, E)}));          // array 2: none
    code.add(kObjectGroup, 0x1002, bhav({arrayOp(7, 0, 0, 0, 0, 0, 0, T, E)}));          // remove from empty
    code.add(kObjectGroup, 0x1003, bhav({arrayOp(9, 0, 0, 0, 0, owner::kLiteral, 3, T, E)}));
    auto definition = typed(kFridgeGuid);
    definition.fields.resize(60, 0);
    definition.fields[59] = 2;
    ts2::sim::World world;
    auto& a = world.create(kObjectGroup, definition);
    CHECK(a.arrays.size() == 2);
    Vm vm(code, {}, &world);
    CHECK(vm.run(a, 0x1000).outcome == Outcome::True);
    CHECK(a.thread.temps[0] == 3 && a.thread.temps[1] == 2);
    CHECK(a.arrays[1] == (std::vector<std::int16_t>{20, 10}));
    const RunResult bad = vm.run(a, 0x1001);
    CHECK(bad.outcome == Outcome::Error && bad.reason == "bad object array");
    CHECK(vm.run(a, 0x1002).reason == "array iterator does not exist");
    CHECK(vm.run(a, 0x1003).reason == "array iterator does not exist");

    // Owners 0x29 / 0x2B: array 1's iterator, and its element at the iterator (array 1 is 20 10).
    code.add(kObjectGroup, 0x1004, bhav({
        expr(ts2::sim::owner::kMyArrayIterator, 1, op::kAssign, owner::kLiteral, 1, 1, E),
        expr(owner::kTemp, 2, op::kAssign, ts2::sim::owner::kMyArrayAtIterator, 1, 2, E),
        expr(ts2::sim::owner::kMyArrayAtIterator, 1, op::kAssign, owner::kLiteral, 77, T, E),
    }));
    code.add(kObjectGroup, 0x1005, bhav({
        expr(ts2::sim::owner::kMyArrayIterator, 1, op::kAssign, owner::kLiteral, 5, 1, E),
        expr(owner::kTemp, 2, op::kAssign, ts2::sim::owner::kMyArrayAtIterator, 1, T, E),
    }));
    CHECK(vm.run(a, 0x1004).outcome == Outcome::True);
    CHECK(a.thread.temps[2] == 10 && a.arrays[1][1] == 77 && a.arrayIterators[1] == 1);
    CHECK(vm.run(a, 0x1005).reason == "array iterator does not exist");

    // Owner 0x2D: array 1's element at temp 0, read and written. Past its end it is an error.
    code.add(kObjectGroup, 0x1007, bhav({
        expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 0, 1, E),
        expr(owner::kTemp, 2, op::kAssign, ts2::sim::owner::kMyArrayAtTemp, 1, 2, E),
        expr(ts2::sim::owner::kMyArrayAtTemp, 1, op::kAssign, owner::kLiteral, 55, 3, E),
        expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 2, 4, E),
        expr(owner::kTemp, 3, op::kAssign, ts2::sim::owner::kMyArrayAtTemp, 1, T, E),
    }));
    const RunResult pastEnd = vm.run(a, 0x1007);
    CHECK(a.thread.temps[2] == 20 && a.arrays[1][0] == 55 && pastEnd.reason == "array element does not exist");

    // A full array (its size would no longer fit 16 bits) takes no more elements.
    code.add(kObjectGroup, 0x1006, bhav({arrayOp(5, 0, 1, owner::kLiteral, 1, 0, 0, T, E)}));
    a.arrays[1].assign(INT16_MAX - 1, 0);
    CHECK(vm.run(a, 0x1006).outcome == Outcome::True);
    const RunResult full = vm.run(a, 0x1006);
    CHECK(full.outcome == Outcome::Error && full.reason == "array is full");
    CHECK(a.arrays[1].size() == INT16_MAX);
}

// "Verify Neighbor ID in Stack Object": the stack object holds a neighbor id.
void verifyNeighborChecksTheNeighborhood() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kStackObjectId, 0, op::kAssign, owner::kParam, 0, 1, E),
        setToNext(0x1D, owner::kStackObjectId, 0, 0, T, F),
    }, 1));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    const std::int16_t known[] = {7};
    const std::int16_t unknown[] = {8};
    const RunResult noHood = vm.run(*w.controller, 0x1000, known);
    CHECK(noHood.outcome == Outcome::Unsupported && noHood.reason == "Set to Next needs the neighborhood");
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {1, 7, 300};
    w.world.setNeighborhood(hood);
    CHECK(vm.run(*w.controller, 0x1000, known).outcome == Outcome::True);
    CHECK(vm.run(*w.controller, 0x1000, unknown).outcome == Outcome::False);
    CHECK(w.controller->thread.stackObjectId == 8);
}

void testObjectTypeComparesGuids() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kStackObjectId, 0, op::kAssign, owner::kLiteral, 2, 1, E),
        testObjectType(kFridgeGuid, owner::kStackObjectId, 0, 2, F),
        expr(owner::kLocal, 0, op::kAssign, owner::kLiteral, 3, 3, E),
        testObjectType(kFridgeGuid, owner::kLocal, 0, F, T),
    }, 0, 1));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
}

// Flag 0x01 compares the GUID the object's type was cloned from (OBJD fields 0x46-0x47), when
// that type exists, instead of its own.
void testObjectTypeComparesTheOriginalGuid() {
    constexpr std::uint32_t kRecolorGuid = 0x0D0D0D0D;
    auto original = [](std::uint16_t t, std::uint16_t f) {
        Instruction in = testObjectType(kFridgeGuid, owner::kStackObjectId, 0, t, f);
        in.operands[7] = 0x01;
        return in;
    };
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({original(T, F)}));
    code.add(kObjectGroup, 0x1001, bhav({testObjectType(kFridgeGuid, owner::kStackObjectId, 0, T, F)}));
    code.addObjectType(kObjectGroup, typed(kFridgeGuid));
    ts2::sim::World world;
    auto& me = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto recolor = typed(kRecolorGuid);
    recolor.fields[0x46] = static_cast<std::uint16_t>(kFridgeGuid);
    recolor.fields[0x47] = static_cast<std::uint16_t>(kFridgeGuid >> 16);
    auto& fridge = world.create(kObjectGroup, recolor);
    Vm vm(code, {}, &world);
    me.thread.stackObjectId = fridge.id;
    CHECK(vm.run(me, kObjectGroup, 0x1000).outcome == Outcome::True);
    me.thread.stackObjectId = fridge.id;
    CHECK(vm.run(me, kObjectGroup, 0x1001).outcome == Outcome::False);
}

// The GUID 0x4C7CAB2B stands for the type of my Temporary Token.
void testObjectTypeComparesMyTokensGuid() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({testObjectType(0x4C7CAB2B, owner::kStackObjectId, 0, T, F)}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    w.controller->tokenSource.guidLow = static_cast<std::int16_t>(kFridgeGuid & 0xFFFF);
    w.controller->tokenSource.guidHigh = static_cast<std::int16_t>(kFridgeGuid >> 16);
    w.controller->thread.stackObjectId = 2;  // a fridge
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
    w.controller->thread.stackObjectId = 3;  // a chair
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::False);
}

// A Sim made during play has as many container slots as the person it was made from, when newer
// packs give that person more than the Sim's own copy has. A Sim's Cleanup empties slot 19.
void madeSimsHaveTheirOriginalPersonsSlots() {
    constexpr std::uint32_t kTemplate = 0x0E0E0E0E, kSim = 0x0F0F0F0F;
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(kTemplate, ts2::sim::kPersonType), {}, std::vector<ts2::slot::Entry>(23));
    auto sim = typed(kSim, ts2::sim::kPersonType);
    sim.fields[0x46] = static_cast<std::uint16_t>(kTemplate);
    sim.fields[0x47] = static_cast<std::uint16_t>(kTemplate >> 16);
    code.addObjectType(kObjectGroup, sim, {}, std::vector<ts2::slot::Entry>(19));
    code.addObjectType(kObjectGroup, typed(kFridgeGuid), {}, std::vector<ts2::slot::Entry>(2));
    ts2::sim::World world;
    Vm vm(code, {}, &world);
    const ts2::sim::SimObject* made = vm.create(kSim);
    CHECK(made != nullptr && made->slots.size() == 23 && made->data[ts2::sim::kSlotCountField] == 23);
    const ts2::sim::SimObject* fridge = vm.create(kFridgeGuid);
    CHECK(fridge != nullptr && fridge->slots.size() == 2);
}

// As a lot loads it gets one object of each global type (OBJD type 7 with bit 1 of field 0x2A) out
// of the world: a missing one is made, and only the first of two in the object list is kept. Other
// types, and global types without the bit, are left alone.
void lotLoadMakesOneOfEachGlobalObject() {
    constexpr std::uint32_t kMissing = 0x0A0A0A0A, kTwice = 0x0B0B0B0B, kWithoutBit = 0x0C0C0C0C, kPlain = 0x0D0D0D0D;
    constexpr std::size_t kMadeOnLoadField = 0x2A, kRoomField = 0x1D;
    MemoryCodeSource code;
    for (const std::uint32_t guid : {kMissing, kTwice, kWithoutBit, kPlain}) {
        auto definition = typed(guid, guid == kPlain ? 4 : 7);
        definition.fields[kMadeOnLoadField] = guid == kWithoutBit ? 2 : 1;
        code.addObjectType(kObjectGroup, definition);
        code.definitionGuids.push_back(guid);
    }
    ts2::sim::World world;
    auto& first = world.create(kObjectGroup, typed(kTwice, 7));
    auto& second = world.create(kObjectGroup, typed(kTwice, 7));
    world.orderList({static_cast<std::uint32_t>(first.id), static_cast<std::uint32_t>(second.id)});  // as saved
    Vm vm(code, {}, &world);
    ts2::sim::makeGlobalObjects(world, code, vm);
    std::vector<std::uint32_t> kinds;
    const ts2::sim::SimObject* made = nullptr;
    world.nextAfter(0, [&](const ts2::sim::SimObject& o) {
        kinds.push_back(o.definition.guid());
        if (o.definition.guid() == kMissing) {
            made = &o;
        }
        return false;
    });
    CHECK(kinds.size() == 2 && world.find(first.id) == &first && world.find(second.id) == nullptr);
    CHECK(made != nullptr && made->data[kRoomField] == -1);
}

void createSimLotsLeaveOutMarkedGlobalObjects() {
    constexpr std::uint32_t kMade = 0x0A0A0A0A, kLeftOut = 0x0B0B0B0B, kSaved = 0x0C0C0C0C;
    MemoryCodeSource code;
    for (const std::uint32_t guid : {kMade, kLeftOut, kSaved}) {
        auto definition = typed(guid, 7);
        definition.fields[0x2A] = 1;
        definition.fields[0x1A] = guid == kMade ? 0 : 1;
        code.addObjectType(kObjectGroup, definition);
        code.definitionGuids.push_back(guid);
    }
    for (const bool createSim : {true, false}) {
        ts2::sim::World world;
        world.setCreateSimLot(createSim);
        const auto saved = static_cast<std::uint32_t>(world.create(kObjectGroup, typed(kSaved, 7)).id);
        world.orderList({saved});
        Vm vm(code, {}, &world);
        ts2::sim::makeGlobalObjects(world, code, vm);
        std::set<std::uint32_t> kinds;
        world.nextAfter(0, [&](const ts2::sim::SimObject& o) {
            kinds.insert(o.definition.guid());
            return false;
        });
        CHECK(kinds == (createSim ? std::set{kMade} : std::set{kMade, kLeftOut, kSaved}));
    }
}

// A Sim made during play is a visitor (person data 0x20 = 1) unless it belongs to the lot's
// household. Any other Person Type it already has is kept.
void madeSimsAreVisitorsUnlessHousehold() {
    constexpr std::uint32_t kGuest = 0x0E0E0E0E, kResident = 0x0F0F0F0F, kFamily = 7;
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(kGuest, ts2::sim::kPersonType));
    code.addObjectType(kObjectGroup, typed(kResident, ts2::sim::kPersonType));
    code.addObjectType(kObjectGroup, typed(kFridgeGuid));
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->familyLots[kFamily] = 12;
    hood->familyMembers[kFamily] = {kResident};
    ts2::sim::World world;
    world.setNeighborhood(hood);
    world.setLotNumber(12);
    Vm vm(code, {}, &world);
    const ts2::sim::SimObject* guest = vm.create(kGuest);
    const ts2::sim::SimObject* resident = vm.create(kResident);
    CHECK(guest != nullptr && guest->personData[0x20] == 1);
    CHECK(resident != nullptr && resident->personData[0x20] == 0);
}

// A part of a multi-tile object matches its master's GUID too, as the sunken hot tub's Get In Tub
// needs for the seat it gets in at. Any other GUID is still false.
void testObjectTypeMatchesAPartsMaster() {
    constexpr std::uint32_t kSeatGuid = 0x0C0C0C0C, kTubGuid = 0x0B0B0B0B;
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({testObjectType(kTubGuid, owner::kStackObjectId, 0, T, F)}));
    code.add(kObjectGroup, 0x1001, bhav({testObjectType(kFridgeGuid, owner::kStackObjectId, 0, T, F)}));
    auto seatType = typed(kSeatGuid);
    seatType.fields[ts2::objd::field::kMultiTileMasterId] = 7;
    code.addObjectType(kObjectGroup, seatType);
    code.addObjectType(kObjectGroup, typed(kTubGuid));
    code.setMultiTileMaster(kSeatGuid, kTubGuid);
    ts2::sim::World world;
    auto& me = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& seat = world.create(kObjectGroup, seatType);
    Vm vm(code, {}, &world);
    me.thread.stackObjectId = seat.id;
    CHECK(vm.run(me, kObjectGroup, 0x1000).outcome == Outcome::True);
    me.thread.stackObjectId = seat.id;
    CHECK(vm.run(me, kObjectGroup, 0x1001).outcome == Outcome::False);
}

// GUID counts taken anywhere in a run never repeat: a batch of 100 holds them all, and a lot's
// next count comes after it.
void testGuidCountsAreSharedByTheRun() {
    const std::uint32_t batch = ts2::sim::takeGuidCounts(100);
    const std::uint32_t single = ts2::sim::takeGuidCounts(1);
    CHECK(((single - batch) & 0x1FFFFFFF) >= 100);
    SmallWorld w;
    CHECK(((w.world.nextGuidCount() - single) & 0x1FFFFFFF) >= 1);
}

void testObjectTypeOnMissingObjectIsFalse() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({testObjectType(kFridgeGuid, owner::kLiteral, 99, T, F)}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::False);
}

void testObjectTypeCanAskWhetherAGuidExists() {
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(kChairGuid));
    Instruction known = testObjectType(kChairGuid, owner::kLiteral, 0, T, F);
    known.operands[7] = 0x04;
    Instruction unknown = testObjectType(0xDEADBEEF, owner::kLiteral, 0, F, T);
    unknown.operands[7] = 0x04;
    code.add(kObjectGroup, 0x1000, bhav({known}));
    code.add(kObjectGroup, 0x1001, bhav({unknown}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
    CHECK(static_cast<std::uint16_t>(w.controller->thread.temps[0]) == (kChairGuid & 0xFFFF));
    CHECK(static_cast<std::uint16_t>(w.controller->thread.temps[1]) == (kChairGuid >> 16));
    CHECK(vm.run(*w.controller, 0x1001).outcome == Outcome::True);
}

// With a neighbor id (byte 7 bit 0x02) it tests the Sim's type, here the template it was made from.
void scriptsChangeTheEffectsALoadingLotOpensWith() {
    using ts2::sim::EffectCommand;
    using Do = EffectCommand::Do;
    ts2::sim::SimObject sim;
    sim.savedEffects = {{"sleeping", "glasses_grip", 0, 2, 0}, {"glow", "head", 0, 2, 1}, {"thought", "hat_grip", 4, 5, 0}, {"stink", "neck_grip", 0, 2, 0}};
    const auto names = [&] {
        std::string all;
        for (const auto& e : sim.savedEffects) {
            all += e.name + " ";
        }
        return all;
    };
    ts2::sim::changeSavedEffects(sim, {.what = Do::Stop, .name = "stink", .bone = "neck_grip"});
    ts2::sim::changeSavedEffects(sim, {.what = Do::Stop, .name = "sleeping", .bone = "neck_grip"});
    CHECK(names() == "sleeping glow thought ");
    ts2::sim::changeSavedEffects(sim, {.what = Do::StopAll, .kind = 2});
    CHECK(names() == "glow thought ");
    ts2::sim::changeSavedEffects(sim, {.what = Do::Start, .name = "sparkle", .bone = "head", .number = 3});
    ts2::sim::changeSavedEffects(sim, {.what = Do::Start, .name = "sparkle", .bone = "head", .number = 3, .keep = true});
    ts2::sim::changeSavedEffects(sim, {.what = Do::StartOnce, .name = "puff"});
    ts2::sim::changeSavedEffects(sim, {.what = Do::SetState, .state = 1});
    CHECK(names() == "glow thought sparkle " && sim.savedEffects.back().keep == 1 && sim.savedEffects.back().number == 3);
    ts2::sim::changeSavedEffects(sim, {.what = Do::StopAll, .kind = 0});
    CHECK(names() == "glow sparkle ");
}

void testObjectTypeFindsANeighborsTemplate() {
    constexpr std::uint32_t kTownie = 0x0D0000B0, kTemplate = 0x7FD96B54;
    MemoryCodeSource code;
    auto townie = typed(kTownie, ts2::sim::kPersonType);
    townie.fields[0x46] = static_cast<std::uint16_t>(kTemplate & 0xFFFF);
    townie.fields[0x47] = static_cast<std::uint16_t>(kTemplate >> 16);
    code.addObjectType(kObjectGroup, townie);
    code.addObjectType(kObjectGroup, typed(kTemplate, ts2::sim::kPersonType));
    const auto test = [&](std::uint16_t tree, std::uint32_t guid, std::uint16_t id, std::uint8_t flags) {
        Instruction in = testObjectType(guid, owner::kLiteral, id, T, F);
        in.operands[7] = flags;
        code.add(kObjectGroup, tree, bhav({in}));
    };
    test(0x1000, kTemplate, 20, 0x03);
    test(0x1001, kTemplate, 20, 0x02);
    test(0x1002, kTownie, 20, 0x02);
    test(0x1003, kTemplate, 21, 0x03);  // no such neighbor
    SmallWorld w;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighbors[20].guid = kTownie;
    w.world.setNeighborhood(hood);
    Vm vm(code, {}, &w.world);
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
    CHECK(vm.run(*w.controller, 0x1001).outcome == Outcome::False);
    CHECK(vm.run(*w.controller, 0x1002).outcome == Outcome::True);
    CHECK(vm.run(*w.controller, 0x1003).outcome == Outcome::False);
}

void createObjectCanTakeItsGuidFromTemps() {
    MemoryCodeSource code;
    code.addObjectType(kLampGroup, typed(kLampGuid), {}, {}, {ts2::slot::Entry{}, ts2::slot::Entry{}});
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, static_cast<std::uint16_t>(kLampGuid), 1, E),
        expr(owner::kTemp, 1, op::kAssign, owner::kLiteral, static_cast<std::uint16_t>(kLampGuid >> 16), 2, E),
        createObject(0, 0x06, 0x80, T, F),
    }));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    CHECK(world.size() == 2);
    // It counts its type's target slots in object data 0x37, as every object the game saves does.
    const ts2::sim::SimObject* lamp = world.find(static_cast<std::int16_t>(sim.id + 1));
    CHECK(lamp != nullptr && lamp->data[0x37] == 2);
}

// An object made during play keeps its number of semi-global attributes in object data 0x4F, the
// labels of its semi-global's string table 0x100, as the game's newborn and the townie it made at
// the birth have 36. An object without a semi-global has 0.
void aMadeObjectCountsItsSemiGlobalAttributes() {
    constexpr std::uint32_t kToyGuid = 0x0B000001;
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(kToyGuid));
    code.addObjectType(kLampGroup, typed(kLampGuid));
    code.addStrings(kSemiGroup, 0x100, {"first", "second", "third"});
    ts2::sim::World world;
    Vm vm(code, {}, &world);
    const ts2::sim::SimObject* toy = vm.create(kToyGuid);
    const ts2::sim::SimObject* lamp = vm.create(kLampGuid);
    CHECK(toy != nullptr && toy->data[0x4F] == 3);
    CHECK(lamp != nullptr && lamp->data[0x4F] == 0);
}

// A multi-tile master's GUID makes its parts, lead first: each is reset and runs its own Init,
// names the lead in data 0x13, and the lead's Main runs before the primitive returns. The lead's
// data 0x29 is the master's price, and the lead becomes the stack object.
void createObjectMakesAMultiTileObjectsParts() {
    constexpr std::uint32_t kMasterGuid = 0x0A000001, kLeadGuid = 0x0A000002, kPartGuid = 0x0A000003;
    constexpr std::uint32_t kLeadGroup = 0x7F000201, kPartGroup = 0x7F000202;
    auto tile = [](std::uint32_t guid, std::uint16_t subIndex, bool lead) {
        auto d = typed(guid);
        d.fields[ts2::objd::field::kMultiTileMasterId] = 7;
        d.fields[ts2::objd::field::kMultiTileSubIndex] = subIndex;
        d.fields[0x3F] = lead ? 1 : 0;
        return d;
    };
    MemoryCodeSource code;
    auto master = tile(kMasterGuid, 0xFFFF, false);
    master.fields[ts2::objd::field::kPrice] = 250;
    code.addObjectType(kLampGroup, master);
    code.addObjectType(kLeadGroup, tile(kLeadGuid, 0x0005, true));
    code.addObjectType(kPartGroup, tile(kPartGuid, 0x0000, false));
    code.setMultiTileParts(kMasterGuid, {kLeadGuid, kPartGuid});
    for (const std::uint32_t group : {kLeadGroup, kPartGroup}) {
        code.add(group, 0x1001, bhav({expr(owner::kMyData, 0x20, op::kAssign, owner::kLiteral, 1, T, E)}));
        std::vector<ts2::objf::Function> functions(2);
        functions[0].action = 0x1001;
        functions[1].action = group == kLeadGroup ? 0x1000 : 0;
        code.addFunctions(group, functions);
    }
    code.add(kLeadGroup, 0x1000, bhav({expr(owner::kMyData, 0x21, op::kAssign, owner::kLiteral, 5, T, E)}));
    code.add(kObjectGroup, 0x1000, bhav({createObject(kMasterGuid, 0x06, 0x00, T, F)}));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    CHECK(world.size() == 3);
    const auto* lead = world.find(sim.thread.stackObjectId);
    const auto* part = world.find(static_cast<std::int16_t>(sim.id + 2));
    CHECK(lead != nullptr && lead->id == sim.id + 1 && lead->definition.guid() == kLeadGuid);
    CHECK(part != nullptr && part->definition.guid() == kPartGuid);
    if (lead != nullptr && part != nullptr) {
        CHECK(lead->data[0x13] == lead->id && part->data[0x13] == lead->id);
        CHECK(lead->data[0x20] == 1 && part->data[0x20] == 1);
        CHECK(lead->data[0x21] == 5 && part->data[0x21] == 0);
        CHECK(lead->data[0x29] == 250);
    }
}

void aMadeLeadMayRemoveItselfBeforeItsMaterials() {
    constexpr std::uint32_t kMasterGuid = 0x0A000021, kLeadGuid = 0x0A000022, kLeadGroup = 0x7F000221;
    MemoryCodeSource code;
    auto master = typed(kMasterGuid);
    master.fields[ts2::objd::field::kMultiTileMasterId] = 9;
    master.fields[ts2::objd::field::kMultiTileSubIndex] = 0xFFFF;
    auto part = typed(kLeadGuid);
    part.fields[ts2::objd::field::kMultiTileMasterId] = 9;
    part.fields[0x3F] = 1;
    code.addObjectType(kLampGroup, master);
    code.addObjectType(kLeadGroup, part);
    code.setMultiTileParts(kMasterGuid, {kLeadGuid});
    std::vector<ts2::objf::Function> functions(2);
    functions[1].action = 0x1000;
    code.addFunctions(kLeadGroup, functions);
    code.add(kLeadGroup, 0x1000, bhav({removeObject(0, 0x00, T, F)}));
    Instruction copy = createObject(kMasterGuid, 0x06, 0x00, T, F);
    copy.operands[10] = 0x02;
    code.add(kObjectGroup, 0x1000, bhav({copy}));
    ts2::sim::World world;
    auto& maker = world.create(kObjectGroup, typed(0x0BADF00D));
    maker.thread.temps[5] = maker.id;
    Vm vm(code, {}, &world);
    CHECK(vm.run(maker, 0x1000).outcome == Outcome::True);
    CHECK(maker.thread.stackObjectId == maker.id + 1 && world.find(maker.thread.stackObjectId) == nullptr);
}

// A multi-tile object made on the lot is put there by its lead, its parts around it. A spot that
// fails the placement test deletes every part, and the primitive is false.
void createObjectPlacesAMultiTileObject() {
    constexpr std::uint32_t kMasterGuid = 0x0A000011, kLeadGuid = 0x0A000012, kPartGuid = 0x0A000013;
    auto tile = [](std::uint32_t guid, std::uint16_t subIndex, bool lead) {
        auto d = typed(guid);
        d.fields[ts2::objd::field::kMultiTileMasterId] = 8;
        d.fields[ts2::objd::field::kMultiTileSubIndex] = subIndex;
        d.fields[0x3F] = lead ? 1 : 0;
        return d;
    };
    MemoryCodeSource code;
    code.addObjectType(kLampGroup, tile(kMasterGuid, 0xFFFF, false));
    code.addObjectType(0x7F000211, tile(kLeadGuid, 0x0000, true));
    code.addObjectType(0x7F000212, tile(kPartGuid, 0x0001, false));
    code.setMultiTileParts(kMasterGuid, {kLeadGuid, kPartGuid});
    code.add(kObjectGroup, 0x1000, bhav({createObject(kMasterGuid, 0x05, 0x00, T, F)}));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    sim.x = sim.y = 10 << 16 | 0x8000;
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    const auto* lead = world.find(sim.thread.stackObjectId);
    const auto* part = world.find(static_cast<std::int16_t>(sim.id + 2));
    CHECK(lead != nullptr && lead->x == sim.x && lead->y == sim.y && lead->level == 1);
    CHECK(part != nullptr && part->x == sim.x && part->y == (11 << 16 | 0x8000) && part->level == 1);

    ts2::sim::World refused;
    auto& other = refused.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    other.x = other.y = 10 << 16 | 0x8000;
    refused.setObjectFits([](const ts2::sim::SimObject&, float, float, std::int32_t, std::int16_t) { return false; });
    Vm again(code, {}, &refused);
    CHECK(again.run(other, 0x1000).outcome == Outcome::False);
    CHECK(refused.size() == 1);
}

// A multi-tile object moves as one: when a part moves, the others go to their offsets from it,
// turned with its facing, as the game keeps them (a window "0,1" facing 2 sits a tile to the -x of
// its "0,0" lead). A part off the lot goes out of the world.
void movedPartsFollow() {
    auto tile = [](std::uint32_t guid, std::uint16_t subIndex, std::uint16_t storey) {
        auto d = typed(guid);
        d.fields[ts2::objd::field::kMultiTileMasterId] = 3;
        d.fields[ts2::objd::field::kMultiTileSubIndex] = subIndex;
        d.fields[0x38] = storey;
        return d;
    };
    ts2::sim::World world;
    auto& lead = world.create(kObjectGroup, tile(0x0B000001, 0x0000, 0));
    auto& side = world.create(kObjectGroup, tile(0x0B000002, 0x0001, 0));
    auto& corner = world.create(kObjectGroup, tile(0x0B000003, 0x0101, 1));
    for (auto* part : {&lead, &side, &corner}) {
        part->data[ts2::sim::kLeadTileField] = lead.id;
        part->x = part->y = ts2::sim::kOffLot;
    }
    const auto at = [](float tiles) { return static_cast<std::int32_t>(tiles * 65536.0f); };
    struct Case {
        std::int16_t facing;
        float sideX, sideY, cornerX, cornerY;
    };
    for (const Case c : {Case{0, 10.5f, 11.5f, 11.5f, 11.5f}, Case{2, 9.5f, 10.5f, 9.5f, 11.5f}, Case{4, 10.5f, 9.5f, 9.5f, 9.5f},
                         Case{6, 11.5f, 10.5f, 11.5f, 9.5f}}) {
        ts2::sim::snapTo(world, lead, {at(10.5f), at(10.5f), 1, c.facing});
        CHECK(side.x == at(c.sideX) && side.y == at(c.sideY) && side.level == 1 && side.data[1] == c.facing);
        CHECK(corner.x == at(c.cornerX) && corner.y == at(c.cornerY) && corner.level == 2);
    }
    ts2::sim::snapTo(world, side, {at(0.5f), at(0.5f), 1, std::int16_t{0}});
    CHECK(lead.x == ts2::sim::kOffLot && lead.y == ts2::sim::kOffLot && corner.x == at(1.5f) && corner.y == at(0.5f));
}

void leavingTheLotTakesEveryPart() {
    constexpr std::size_t kRoomField = 0x1D;
    ts2::sim::World world;
    auto part = [&](std::uint32_t guid, std::uint16_t subIndex) -> ts2::sim::SimObject& {
        auto d = typed(guid);
        d.fields[ts2::objd::field::kMultiTileMasterId] = 3;
        d.fields[ts2::objd::field::kMultiTileSubIndex] = subIndex;
        return world.create(kObjectGroup, d);
    };
    auto& lead = part(0x0B000001, 0);
    auto& side = part(0x0B000002, 1);
    auto& other = part(0x0B000003, 0);
    auto& single = world.create(kObjectGroup, typed(0x0B000004));
    lead.data[ts2::sim::kLeadTileField] = side.data[ts2::sim::kLeadTileField] = lead.id;
    other.data[ts2::sim::kLeadTileField] = other.id;
    constexpr std::int32_t kSpot = 5 * 65536 + 32768;
    for (auto* o : {&lead, &other, &single}) {
        ts2::sim::snapTo(world, *o, {kSpot, kSpot, 1, std::int16_t{2}});
    }
    for (auto* o : {&lead, &side, &other, &single}) {
        o->data[kRoomField] = 4;
    }
    const auto away = [&](const ts2::sim::SimObject& o) { return o.x == ts2::sim::kOffLot && !o.tile && o.data[kRoomField] == -1; };
    ts2::sim::leaveLot(world, lead);
    CHECK(away(lead) && away(side) && lead.data[1] == 2);
    CHECK(other.x == kSpot && other.data[kRoomField] == 4 && single.x == kSpot && single.data[kRoomField] == 4);
    ts2::sim::leaveLot(world, single);
    CHECK(away(single) && other.x == kSpot);
}

void snappedCarsTakeTheirPassengers() {
    ts2::sim::World world;
    auto& car = world.create(kObjectGroup, typed(0x0B000001), 2);
    auto& passenger = world.create(kObjectGroup, typed(0x0B000002));
    CHECK(car.slots.size() == 2 && car.data[ts2::sim::kSlotCountField] == 2);
    car.slots[1] = passenger.id;
    passenger.data[2] = car.id;
    passenger.data[3] = 1;
    const auto at = [](float tiles) { return static_cast<std::int32_t>(tiles * 65536.0f); };
    ts2::sim::snapTo(world, car, {at(20.5f), at(34.5f), 1, std::int16_t{6}});
    CHECK(passenger.x == car.x && passenger.y == car.y && passenger.level == 1);
}

void removingAPartRemovesTheWholeObject() {
    auto tile = [](std::uint32_t guid, std::uint16_t subIndex) {
        auto d = typed(guid);
        d.fields[ts2::objd::field::kMultiTileMasterId] = 3;
        d.fields[ts2::objd::field::kMultiTileSubIndex] = subIndex;
        return d;
    };
    ts2::sim::World world;
    auto& lead = world.create(kObjectGroup, tile(0x0B000001, 0x0000));
    auto& side = world.create(kObjectGroup, tile(0x0B000002, 0x0001));
    auto& otherLead = world.create(kObjectGroup, tile(0x0B000001, 0x0000));
    for (auto* part : {&lead, &side}) {
        part->data[ts2::sim::kLeadTileField] = lead.id;
    }
    otherLead.data[ts2::sim::kLeadTileField] = otherLead.id;
    world.remove(side);
    CHECK(lead.removed && side.removed && !otherLead.removed);
}

void snapTestsEveryPartAtItsSpot() {
    auto tile = [](std::uint32_t guid, std::uint16_t subIndex) {
        auto d = typed(guid);
        d.fields[ts2::objd::field::kMultiTileMasterId] = 3;
        d.fields[ts2::objd::field::kMultiTileSubIndex] = subIndex;
        return d;
    };
    ts2::sim::World world;
    auto& lead = world.create(kObjectGroup, tile(0x0B000001, 0x0000));
    auto& side = world.create(kObjectGroup, tile(0x0B000002, 0x0001));
    for (auto* part : {&lead, &side}) {
        part->data[ts2::sim::kLeadTileField] = lead.id;
    }
    const auto at = [](float tiles) { return static_cast<std::int32_t>(tiles * 65536.0f); };
    ts2::sim::snapTo(world, lead, {at(10.5f), at(10.5f), 1, std::int16_t{0}});
    // Something stands at 20.5, 21.5. With facing 2 the side part lands there.
    std::vector<std::int16_t> tested;
    world.setObjectInTheWay([&](const ts2::sim::SimObject& placed, float x, float y, std::int32_t, std::int16_t facing, float) {
        tested.push_back(placed.id);
        return placed.id == side.id && x == 20.5f && y == 21.5f && facing == 2;
    });
    CHECK(!ts2::sim::placementCode(world, lead, {at(20.5f), at(21.5f), 1, std::int16_t{0}}));
    CHECK(tested == std::vector<std::int16_t>({lead.id, side.id}));
    CHECK(ts2::sim::placementCode(world, lead, {at(21.5f), at(21.5f), 1, std::int16_t{2}}) == 0x0C);
    // A part landing off the lot: placement code 2.
    CHECK(ts2::sim::placementCode(world, lead, {at(0.5f), at(0.5f), 1, std::int16_t{2}}) == 2);
    CHECK(lead.x == at(10.5f) && side.x == at(10.5f) && side.y == at(11.5f));
}

// The placement test keeps the lot's far edge on the lot. The room check's tile test does not.
void placementTestKeepsTheFarEdgeOnTheLot() {
    ts2::sim::World world;
    world.setRooms(ts2::sim::RoomMap(squareRoom(false)));
    auto& me = world.create(kObjectGroup, definition("Me", 0));
    const auto at = [](float tiles) { return static_cast<std::int32_t>(tiles * 65536.0f); };
    CHECK(!ts2::sim::placementCode(world, me, {at(6.0f), at(6.0f), 1, std::int16_t{0}}));
    CHECK(ts2::sim::placementCode(world, me, {at(6.5f), at(1.5f), 1, std::int16_t{0}}) == 2);
    CHECK(ts2::sim::snapRefusal(world, me, {at(6.0f), at(1.5f), 1, std::int16_t{0}}) == ts2::sim::SnapRefusal::OffLot);
}

// Snap stops at a wall or fence with a covering, and only for a move that changes both x and y,
// as the game tests. A line that only divides rooms (a stage's edge) lets a Sim step off a stage's
// stairs onto it.
void snapStopsOnlyAtCoveredWallsCrossedSlantwise() {
    using namespace ts2::sim;
    World world;
    auto& me = world.create(kObjectGroup, definition("Me", 0));
    const auto at = [](float tiles) { return static_cast<std::int32_t>(tiles * 65536.0f); };
    me.x = at(2.5f);
    me.y = at(2.75f);
    me.level = 1;
    WallTiles edge;
    edge.add(0, 2, 3, 3, 3);
    auto target = [&](float x, float y) {
        SnapTarget t{at(x), at(y), 1, std::nullopt};
        t.checkRoom = false;
        return t;
    };
    world.setWalls(edge);  // every line of the room graph, the stage's edge among them
    CHECK(snapRefusal(world, me, target(2.666f, 3.188f)) == SnapRefusal::None);
    world.setSnapWalls(edge);  // now a covered wall
    CHECK(snapRefusal(world, me, target(2.666f, 3.188f)) == SnapRefusal::WallInTheWay);
    CHECK(snapRefusal(world, me, target(2.5f, 3.25f)) == SnapRefusal::None);  // straight across
    auto skip = target(2.666f, 3.188f);
    skip.checkWalls = false;
    CHECK(snapRefusal(world, me, skip) == SnapRefusal::None);
}

void snapCrossesAWallThroughItsDoor() {
    using namespace ts2::sim;
    World world;
    auto& me = world.create(kObjectGroup, definition("Me", 0));
    const auto at = [](float tiles) { return static_cast<std::int32_t>(tiles * 65536.0f); };
    me.x = at(2.4f);
    me.y = at(2.8f);
    me.level = 1;
    WallTiles walls;
    walls.add(0, 2, 3, 4, 3);
    world.setSnapWalls(walls);
    auto target = [&](float x, float y) {
        SnapTarget t{at(x), at(y), 1, std::nullopt};
        t.checkRoom = false;
        return t;
    };
    auto part = definition("Door", 0);
    part.fields[ts2::objd::field::kMultiTileMasterId] = 1;
    for (const std::uint16_t type : {std::uint16_t{8}, std::uint16_t{9}}) {
        part.fields[ts2::objd::field::kType] = type;
        auto& front = world.create(kObjectGroup, part);
        auto& back = world.create(kObjectGroup, part);
        front.tile = Tile{2, 3, 1};
        back.tile = Tile{2, 2, 1};
        back.data[0x13] = front.id;
        CHECK(snapRefusal(world, me, target(2.6f, 3.2f)) == (type == 8 ? SnapRefusal::None : SnapRefusal::WallInTheWay));
        CHECK(snapRefusal(world, me, target(3.8f, 3.2f)) == SnapRefusal::WallInTheWay);
        world.remove(front);
        world.remove(back);
    }
}

void onlyWallsAndFencesStopSims() {
    ts2::content::Lot lot;
    const auto point = [](std::int32_t id, float x, float y) {
        ts2::wallgraph::Point p;
        p.id = id;
        p.x = x;
        p.y = y;
        return p;
    };
    const auto wall = [](std::int32_t id, std::int32_t from, std::int32_t to) {
        ts2::wallgraph::Wall w;
        w.id = id;
        w.from = from;
        w.to = to;
        return w;
    };
    ts2::wallgraph::WallGraph graph;
    graph.points = {point(1, 0, 0), point(2, 1, 0), point(3, 2, 0), point(4, 3, 0)};
    graph.walls = {wall(1, 1, 2), wall(2, 2, 3), wall(3, 3, 4)};
    lot.roomGraph = graph;
    ts2::wallgraph::WallGraph stage;
    stage.points = {point(7, 1, 0), point(8, 2, 0), point(9, 0, 0)};
    stage.walls = {wall(5, 7, 8), wall(6, 7, 9)};
    lot.stageWalls = stage;
    ts2::walllayer::Entry open;
    open.wall = 1;
    open.type = 5;
    auto open3 = open;
    open3.wall = 3;
    lot.wallCoverings = {open, open3};
    const auto stopping = [&](bool stops) { return ts2::sim::WallTiles::stoppingWalls(lot, [=](std::uint32_t) { return stops; }); };
    const auto none = stopping(false), all = stopping(true);
    CHECK(none.at(0, 0, 0) != 0 && none.at(0, 0, 1) == 0 && none.at(0, 0, 2) == 0);
    CHECK(all.at(0, 0, 0) != 0 && all.at(0, 0, 1) == 0 && all.at(0, 0, 2) != 0);
}

// Snap keeps a Sim 0.3 tiles from the walls of its spot's tile, along a wall's whole line, or only
// near its two ends when a door stands in it (a door part on the tile and one across the wall).
// Person data 0x44 bit 0x04 lets a Sim stand anywhere, and other objects aren't tested.
void snapKeepsSimsOffTheWallsOfTheirTile() {
    using namespace ts2::sim;
    World world;
    auto sim = definition("Me", 0);
    sim.fields[ts2::objd::field::kType] = 2;
    auto& me = world.create(kObjectGroup, sim);
    const auto at = [](float tiles) { return static_cast<std::int32_t>(tiles * 65536.0f); };
    me.x = at(2.5f);
    me.y = at(3.5f);
    WallTiles walls;
    walls.add(0, 2, 3, 3, 3);  // along the tile's low y side
    walls.add(0, 2, 3, 3, 4);  // across it, low x and y to high x and y
    world.setNearWalls(walls);
    auto target = [&](float x, float y) {
        SnapTarget t{at(x), at(y), 1, std::nullopt};
        t.checkRoom = false;
        return t;
    };
    CHECK(snapRefusal(world, me, target(2.75f, 3.25f)) == SnapRefusal::NearWall);  // on the diagonal
    CHECK(snapRefusal(world, me, target(2.9f, 3.45f)) == SnapRefusal::None);      // 0.318 from it
    CHECK(snapRefusal(world, me, target(2.1f, 3.7f)) == SnapRefusal::None);
    CHECK(snapRefusal(world, me, target(2.2f, 3.5f)) == SnapRefusal::NearWall);   // 0.212 from the diagonal
    CHECK(snapRefusal(world, me, target(2.2f, 2.9f)) == SnapRefusal::NearWall);   // the same wall, from the tile below
    CHECK(snapRefusal(world, me, target(2.2f, 2.6f)) == SnapRefusal::None);
    me.personData[0x44] = 0x04;
    CHECK(snapRefusal(world, me, target(2.75f, 3.25f)) == SnapRefusal::None);
    me.personData[0x44] = 0;

    // A door in the low y wall: only near its two ends.
    WallTiles side;
    side.add(0, 2, 3, 3, 3);
    world.setNearWalls(side);
    CHECK(snapRefusal(world, me, target(2.5f, 3.1f)) == SnapRefusal::NearWall);
    auto door = definition("Door", 0);
    door.fields[ts2::objd::field::kType] = 8;
    door.fields[ts2::objd::field::kMultiTileMasterId] = 1;
    auto& front = world.create(kObjectGroup, door);
    auto& back = world.create(kObjectGroup, door);
    front.tile = Tile{2, 3, 1};
    back.tile = Tile{2, 2, 1};
    back.data[0x13] = front.id;
    CHECK(snapRefusal(world, me, target(2.5f, 3.1f)) == SnapRefusal::None);
    CHECK(snapRefusal(world, me, target(2.9f, 3.1f)) == SnapRefusal::NearWall);  // 0.141 from the end post
    back.data[0x13] = 0;  // another door's part across the wall
    CHECK(snapRefusal(world, me, target(2.5f, 3.1f)) == SnapRefusal::NearWall);
}

void aChildsReachPlaysTheChildClip() {
    using namespace ts2::sim;
    MemoryCodeSource code;
    for (const std::uint8_t flags : {std::uint8_t{0}, std::uint8_t{0x04}}) {
        Instruction grab = primitiveCall(0x0074, T, F);
        grab.operands[3] = owner::kStackObjectId;
        grab.operands[9] = flags;
        grab.operands[13] = 1;
        code.add(kObjectGroup, static_cast<std::uint16_t>(0x1000 + flags), bhav({grab}));
    }
    code.addStrings(0x7FD46CD0, 0x92, {"a2o-floor-get"});
    code.addStrings(kLampGroup, 0x86, {"", "o2a-cup"});
    code.addStrings(kLampGroup, 0x192, {"", "o2c-cup"});
    code.addObjectType(kLampGroup, typed(kLampGuid));
    code.addStrings(kSemiGroup, 0x86, {"", "o2a-book"});
    code.addStrings(kSemiGroup, 0x192, {"", "o2c-book"});
    code.addObjectType(kObjectGroup, typed(kChairGuid));
    World world;
    world.setAnimationLengths([](const std::string&) { return std::optional<float>(1000.0f); });
    world.setAnimationEventTime([](const std::string&, int) { return std::optional<float>(400.0f); });
    auto& cup = world.create(kLampGroup, typed(kLampGuid));
    auto& book = world.create(kObjectGroup, typed(kChairGuid));
    Vm vm(code, {}, &world);
    const auto plays = [&](std::int16_t age, const SimObject& thing, std::uint8_t flags) {
        auto& sim = world.create(kObjectGroup, typed(0x51515151, kPersonType), 2);
        sim.x = sim.y = cup.x = cup.y = book.x = book.y = 5 << 16;
        sim.personData[0x3A] = age;
        sim.thread.stackObjectId = thing.id;
        vm.run(sim, static_cast<std::uint16_t>(0x1000 + flags));
        return sim.reaching ? sim.reaching->objectClip : std::string();
    };
    CHECK(plays(5, cup, 0x04) == "o2c-cup" && plays(5, cup, 0) == "o2a-cup" && plays(30, cup, 0x04) == "o2a-cup");
    CHECK(plays(5, book, 0x04) == "o2c-book" && plays(5, book, 0) == "o2a-book");
}

void reachPutMovesTheObjectAtTheClipsEvent() {
    using namespace ts2::sim;
    const auto reach = [](std::uint8_t mode) {
        Instruction in = primitiveCall(0x0074, T, F);
        in.operands[3] = owner::kStackObjectId;
        in.operands[10] = mode;
        return in;
    };
    MemoryCodeSource code;
    // The grab names the reset pose by its flag, the put the cup's list entry 2, which the cup plays
    // as it changes hands.
    Instruction grab = reach(0), put = reach(2);
    grab.operands[9] = 0x10;
    put.operands[13] = 2;
    code.add(kObjectGroup, 0x1000, bhav({grab}));
    code.add(kObjectGroup, 0x1001, bhav({put}));
    code.addStrings(kLampGroup, 0x86, {"o2a-cup-carry", "", "o-generic-resetToZero-pose"});
    std::vector<std::string> clips(16);
    clips[0] = "a2o-floor-get";
    clips[8] = "a2o-floor-put";
    code.addStrings(0x7FD46CD0, 0x92, clips);
    code.addStrings(kLampGroup, 0x81, {"a2o-cup-grasp,a2o-cup-carry"});
    code.addObjectType(kLampGroup, typed(kLampGuid));
    // At the hand-off the cup's "CT - Grab" (after a grab) or "CT - Put" runs with the cup as stack
    // object: the grab shows the cup and keeps param 1, the put marks data 0x31.
    Behavior handGrab = bhav({expr(owner::kStackObjectData, 0x22, op::kAssign, owner::kLiteral, 0, 1, F),
                              expr(owner::kStackObjectData, 0x30, op::kAssign, owner::kParam, 1, T, F)}, 5);
    handGrab.name = "CT - Grab";
    Behavior handPut = bhav({expr(owner::kStackObjectData, 0x31, op::kAssign, owner::kLiteral, 7, T, F)}, 5);
    handPut.name = "CT - Put";
    code.add(kLampGroup, 0x1002, std::move(handGrab));
    code.add(kLampGroup, 0x1003, std::move(handPut));
    World world;
    world.setAnimationLengths([](const std::string& name) -> std::optional<float> {
        if (name == "a2o-cup-grasp" || name == "a2o-cup-carry" || name == "o-generic-resettozero-pose" || name == "o-generic-resetToZero-pose") {
            return 0.0f;
        }
        return name == "a2o-floor-get" || name == "a2o-floor-put" ? std::optional<float>(1000.0f) : std::nullopt;
    });
    world.setAnimationEventTime([](const std::string&, int id) -> std::optional<float> {
        return id == 0 ? std::optional<float>(400.0f) : std::nullopt;
    });
    auto& sim = world.create(kObjectGroup, typed(0x51515151, kPersonType), 2);
    sim.personData[0x3A] = 30;
    auto& cup = world.create(kLampGroup, typed(kLampGuid));
    sim.x = 5 << 16;
    sim.y = 5 << 16;
    sim.data[1] = 2;  // facing the world's +y, which is the position's +x
    cup.x = 5 << 16;
    cup.y = (5 << 16) + 0x8000;
    sim.thread.stackObjectId = cup.id;
    cup.data[0x22] = 1;  // hidden until grabbed
    Vm vm(code, {}, &world);

    // The cup comes into my hand at the clip's event 0. The primitive is true when the clip ends.
    // Starting the reach clip clears the times my last Animate Sim clip left.
    const double start = world.clockMs();
    sim.lastClip = SimObject::LastClip{start, start, {}};
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::Sleeping && sim.animation && sim.animation->name == "a2o-floor-get");
    CHECK(!sim.lastClip);
    // The reach clip plays as a medium Sim animation, fading in and out over 233.33 ms each.
    CHECK(sim.animation->layer == 2 && sim.animation->fades && sim.animation->fadeInMs == ts2::sim::kAnimateFadeMs && sim.animation->fadeOutMs == ts2::sim::kAnimateFadeMs);
    // The grasp fades in towards the event and hands over to the carry pose as the clip ends. The
    // carry stays until something stops it.
    CHECK(sim.overlays.size() == 2);
    const PlayingOverlay& grasp = sim.overlays[0];
    CHECK(grasp.name == "a2o-cup-grasp" && grasp.priority == 1 && grasp.plays == 1 && std::abs(grasp.startMs - (start + 240)) < 0.01);
    CHECK(std::abs(*grasp.blendInMs - 110) < 0.01f && std::abs(grasp.lengthMs - (1000 - 240 - 233.33f)) < 0.01f);
    const PlayingOverlay& carry = sim.overlays[1];
    CHECK(carry.name == "a2o-cup-carry" && carry.priority == 2 && carry.plays == -1 && !carry.blendsOut);
    CHECK(carry.category == ts2::content::animation_category::kCarry && std::abs(carry.startMs - (start + 1000 - 466.66)) < 0.01);
    world.advanceClock(450);
    CHECK(vm.resume(sim).outcome == Outcome::Sleeping && sim.slots[0] == cup.id && cup.data[2] == sim.id && cup.data[3] == 0);
    CHECK(cup.animation && cup.animation->name == "o-generic-resettozero-pose");
    CHECK(cup.data[0x22] == 0 && cup.data[0x30] == cup.id && cup.data[0x31] == 0);
    world.advanceClock(600);
    CHECK(vm.resume(sim).outcome == Outcome::True);
    // Grabbing it again is true at once.
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    // Put in the middle of the tile 0.7 tiles in front of me, facing back at me (direction 6), turned
    // one step on by facing rule 4.
    cup.data[0x17] = 4;
    CHECK(vm.run(sim, 0x1001).outcome == Outcome::Sleeping && sim.animation->name == "a2o-floor-put");
    // The hand aims at that spot, facing the way I face rather than the way the spot does.
    const auto& aim = sim.animation->ikObject;
    CHECK(aim && aim->x == 5.5f && aim->y == 5.5f && aim->heading == compassHeading(sim.data[1]) && aim->heading != compassHeading(7));
    // A put plays the grasp again and fades the carry out.
    const auto named = [&](const char* name, bool stopped) {
        return std::ranges::any_of(sim.overlays, [&](const PlayingOverlay& o) { return o.name == name && o.stopped == stopped; });
    };
    CHECK(named("a2o-cup-carry", true) && !named("a2o-cup-carry", false));
    // From its full weight down to none over 233.33 ms, as Animate Stop fades it.
    const auto stoppedCarry = std::ranges::find_if(sim.overlays, [](const PlayingOverlay& o) { return o.name == "a2o-cup-carry"; });
    CHECK(stoppedCarry->stoppedAt && *stoppedCarry->stoppedAt == 1.0f && stoppedCarry->blendOutMs && std::fabs(*stoppedCarry->blendOutMs - 233.33f) < 0.01f);
    CHECK(sim.overlays.back().name == "a2o-cup-grasp" && sim.overlays.back().startMs == world.clockMs());
    // The grasp holds the hand to where the cup goes.
    CHECK(sim.overlays.back().ikObject && sim.overlays.back().ikObject->x == 5.5f && sim.overlays.back().ikObject->y == 5.5f);
    cup.animation->name = "o2a-cup-carry";
    world.advanceClock(1000);
    CHECK(vm.resume(sim).outcome == Outcome::True && sim.slots[0] == 0 && cup.data[2] == 0);
    // The put's clip replaces the carry clip the cup played in hand.
    CHECK(cup.animation && cup.animation->name == "o-generic-resetToZero-pose" && cup.ending && cup.ending->name == "o2a-cup-carry");
    CHECK(cup.data[0x31] == 7);
    CHECK(cup.x == (5 << 16) + 0x8000 && cup.y == (5 << 16) + 0x8000 && cup.data[1] == 7);
    // With nothing in hand there is nothing to put.
    CHECK(vm.run(sim, 0x1001).outcome == Outcome::False);
    // When the spot fails the placement test, the cup stays in hand and the put is false.
    world.setObjectFits([](const SimObject&, float, float, std::int32_t, std::int16_t) { return false; });
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::Sleeping);
    world.advanceClock(450);
    CHECK(vm.resume(sim).outcome == Outcome::Sleeping);
    world.advanceClock(600);
    CHECK(vm.resume(sim).outcome == Outcome::True && sim.slots[0] == cup.id);
    CHECK(vm.run(sim, 0x1001).outcome == Outcome::Sleeping);
    world.advanceClock(450);
    CHECK(vm.resume(sim).outcome == Outcome::False && sim.slots[0] == cup.id && cup.data[2] == sim.id);
}

// Byte 9 flag 0x02 with temp 3 set reaches with the left hand: the reach clip plays mirrored, as its
// grasp and carry do, and the object goes into my second hand. A chess capture takes the piece this way.
void reachPutWithTheLeftHandPlaysMirrored() {
    using namespace ts2::sim;
    MemoryCodeSource code;
    Instruction grab = primitiveCall(0x0074, T, F);
    grab.operands[3] = owner::kStackObjectId;
    grab.operands[9] = 0x02;
    code.add(kObjectGroup, 0x1000, bhav({grab}));
    std::vector<std::string> clips(16);
    clips[0] = "a2o-floor-get";
    code.addStrings(0x7FD46CD0, 0x92, clips);
    code.addStrings(kLampGroup, 0x81, {"a2o-cup-grasp,a2o-cup-carry"});
    code.addObjectType(kLampGroup, typed(kLampGuid));
    World world;
    world.setAnimationLengths([](const std::string& name) -> std::optional<float> {
        return name == "a2o-floor-get" ? std::optional<float>(1000.0f) : std::optional<float>(0.0f);
    });
    world.setAnimationEventTime([](const std::string&, int id) -> std::optional<float> {
        return id == 0 ? std::optional<float>(400.0f) : std::nullopt;
    });
    auto& sim = world.create(kObjectGroup, typed(0x51515151, kPersonType), 2);
    sim.personData[0x3A] = 30;
    auto& cup = world.create(kLampGroup, typed(kLampGuid));
    sim.x = 5 << 16;
    sim.y = 5 << 16;
    cup.x = 5 << 16;
    cup.y = (5 << 16) + 0x8000;
    sim.thread.stackObjectId = cup.id;
    Vm vm(code, {}, &world);
    sim.thread.temps[3] = 1;
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::Sleeping && sim.animation && sim.animation->name == "a2o-floor-get");
    CHECK(sim.animation->flipped);
    CHECK(!sim.overlays.empty() && std::ranges::all_of(sim.overlays, [](const PlayingOverlay& o) { return o.flipped; }));
    world.advanceClock(450);
    CHECK(vm.resume(sim).outcome == Outcome::Sleeping && sim.slots[1] == cup.id && sim.slots[0] == 0);
    // The right hand (temp 3 clear) plays it as authored.
    world.advanceClock(600);
    CHECK(vm.resume(sim).outcome == Outcome::True);
    sim.slots[1] = 0;
    cup.data[2] = 0;
    sim.thread.temps[3] = 0;
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::Sleeping && sim.animation && !sim.animation->flipped);
}

void theHandGoesToAnObjectsGrip() {
    using namespace ts2::sim;
    const auto grip = [](float height, bool namedClip) {
        MemoryCodeSource code;
        Instruction grab = primitiveCall(0x0074, T, F);
        grab.operands[3] = owner::kStackObjectId;
        grab.operands[9] = namedClip ? 0x08 : 0;
        code.add(kObjectGroup, 0x1000, bhav({grab}));
        std::vector<std::string> clips(16);
        clips[0] = "a2o-floor-get";
        code.addStrings(0x7FD46CD0, 0x92, clips);
        code.addStrings(kLampGroup, 0x81, {"a2o-cup-grasp (carry),a2o-cup-carry"});
        code.addObjectType(kLampGroup, typed(kLampGuid));
        World world;
        world.setAnimationLengths([](const std::string& name) { return std::optional(name == "a2o-floor-get" ? 1000.0f : 0.0f); });
        world.setAnimationEventTime([](const std::string&, int) { return std::optional(400.0f); });
        world.setGripHeight([&](const std::string&) { return std::optional(height); });
        auto& sim = world.create(kObjectGroup, typed(0x51515151, kPersonType), 2);
        sim.personData[0x3A] = 30;
        auto& cup = world.create(kLampGroup, typed(kLampGuid));
        sim.x = sim.y = cup.x = 5 << 16;
        cup.y = (5 << 16) + 0x8000;
        sim.thread.stackObjectId = cup.id;
        Vm vm(code, {}, &world);
        CHECK(vm.run(sim, 0x1000).outcome == Outcome::Sleeping && sim.overlays.size() == 3);
        return std::pair(world.clockMs(), sim.overlays.front());
    };
    const auto [now, low] = grip(0.044f, false);
    CHECK(low.name == "a2o-cup-grasp-iktransjig" && low.ikObject && std::abs(low.startMs - (now + 332)) < 0.01);
    CHECK(std::abs(*low.blendInMs - 43) < 0.01f && std::abs(*low.blendOutMs - 77) < 0.01f && std::abs(low.lengthMs - 170) < 0.01f);
    const auto [then, high] = grip(0.6f, false);
    CHECK(std::abs(high.startMs - (then + 200)) < 0.01);
    const auto [again, named] = grip(0.6f, true);
    CHECK(std::abs(named.startMs - (again + 332)) < 0.01);
}

// A glass on a tray on a bar is reached for at the height the bar's bone slot holds the tray, so a
// standing Sim takes the counter reach. The clip comes from the list of what holds the glass, then
// the global list, never the glass's own (a book's own a2o-counter-book-get has no event 0). Byte 9
// flag 0x08 takes the entry from byte 15.
void reachPutMeasuresTheHeightThroughContainers() {
    using namespace ts2::sim;
    constexpr std::uint32_t kTrayGroup = 0x7F000088, kTrayGuid = 0x2B3C4D5E, kBarGroup = 0x7F000099, kBarGuid = 0x3C4D5E6F;
    Instruction grab = primitiveCall(0x0074, T, F);
    grab.operands[3] = owner::kStackObjectId;
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({grab}));
    std::vector<std::string> clips(16);
    clips[0] = "a2o-floor-get";
    clips[3] = "a2o-counter-get";
    code.addStrings(0x7FD46CD0, 0x92, clips);
    code.addStrings(kLampGroup, 0x92, {"a2o-barstool-seated-get", "a2o-barstool-seated-put", "", "a2o-counter-book-get"});
    Instruction picked = grab;
    picked.operands[9] = 0x08;
    picked.operands[15] = 0;
    code.add(kObjectGroup, 0x1001, bhav({picked}));
    code.addObjectType(kLampGroup, typed(kLampGuid));
    ts2::slot::Entry onTray;
    onTray.z = 0.02f;
    code.addObjectType(kTrayGroup, typed(kTrayGuid), {}, {onTray});
    ts2::slot::Entry counter;
    counter.objectFlags = 0x20000;  // placed by a bone of the model
    counter.bone = 0;
    counter.z = 4.05f;              // as the shipped bar's, which the bone overrides
    code.addObjectType(kBarGroup, typed(kBarGuid), {}, {counter});
    code.addStrings(kBarGroup, 0x90, {"slot_counter"});
    World world;
    world.setAnimationLengths([](const std::string&) -> std::optional<float> { return 1000.0f; });
    world.setAnimationEventTime([](const std::string& name, int id) -> std::optional<float> {
        return id == 0 && name != "a2o-barstool-seated-get" && name != "a2o-counter-book-get" ? std::optional<float>(400.0f) : std::nullopt;
    });
    auto& sim = world.create(kObjectGroup, typed(0x51515151, kPersonType), 2);
    sim.personData[0x3A] = 30;
    auto& glass = world.create(kLampGroup, typed(kLampGuid));
    auto& tray = world.create(kTrayGroup, typed(kTrayGuid), 1);
    auto& bar = world.create(kBarGroup, typed(kBarGuid), 1);
    const std::int16_t barId = bar.id;
    world.setModelBones([barId](std::int16_t id, const std::string& name) -> std::optional<ModelBone> {
        return id == barId && name == "slot_counter" ? std::optional<ModelBone>(ModelBone{0.3f, 0, 0, 0.95f}) : std::nullopt;
    });
    sim.x = 5 << 16;
    sim.y = 5 << 16;
    for (SimObject* o : {&bar, &tray, &glass}) {
        o->x = 5 << 16;
        o->y = (5 << 16) + 0x4000;
        o->data[1] = 2;
    }
    bar.slots[0] = tray.id;
    tray.data[2] = bar.id;
    tray.data[3] = 0;
    tray.slots[0] = glass.id;
    glass.data[2] = tray.id;
    glass.data[3] = 0;
    sim.thread.stackObjectId = glass.id;
    Vm vm(code, {}, &world);
    const auto reach = [&](std::uint16_t tree) {
        sim.thread = {};
        sim.reaching.reset();
        sim.animation.reset();
        sim.thread.stackObjectId = glass.id;
        return vm.run(sim, tree).outcome == Outcome::Sleeping && sim.animation ? sim.animation->name : std::string();
    };
    CHECK(reach(0x1000) == "a2o-counter-get");
    code.addStrings(kTrayGroup, 0x92, {"a2o-tray-pick-get", "", "", "a2o-counter-tray-get"});
    CHECK(reach(0x1000) == "a2o-counter-tray-get");
    CHECK(reach(0x1001) == "a2o-tray-pick-get");
    // The glass is deleted as the Sim reaches for it: Reach/Put is false at once.
    CHECK(sim.reaching && !forgetObject(sim, glass.id));
    CHECK(vm.resume(sim).outcome == Outcome::False && !sim.reaching);
}

void reachPutAimsAtTheSlotsBoneAsDrawn() {
    using namespace ts2::sim;
    constexpr std::uint32_t kBarGroup = 0x7F000099, kBarGuid = 0x3C4D5E6F;
    Instruction grab = primitiveCall(0x0074, T, F);
    grab.operands[3] = owner::kStackObjectId;
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({grab}));
    std::vector<std::string> clips(16);
    clips[0] = "a2o-floor-get";
    clips[3] = "a2o-counter-get";
    code.addStrings(0x7FD46CD0, 0x92, clips);
    code.addObjectType(kLampGroup, typed(kLampGuid));
    ts2::slot::Entry bone, fixed;
    bone.objectFlags = 0x20000;
    fixed.z = 0.95f;
    code.addObjectType(kBarGroup, typed(kBarGuid), {}, {bone, fixed});
    code.addStrings(kBarGroup, 0x90, {"slot_counter"});
    World world;
    world.setAnimationLengths([](const std::string&) -> std::optional<float> { return 1000.0f; });
    world.setAnimationEventTime([](const std::string&, int id) -> std::optional<float> {
        return id == 0 ? std::optional<float>(400.0f) : std::nullopt;
    });
    auto& sim = world.create(kObjectGroup, typed(0x51515151, kPersonType), 2);
    sim.personData[0x3A] = 30;
    auto& glass = world.create(kLampGroup, typed(kLampGuid));
    auto& bar = world.create(kBarGroup, typed(kBarGuid), 2);
    sim.x = bar.x = glass.x = 5 << 16;
    sim.y = 5 << 16;
    bar.y = glass.y = (5 << 16) + 0x4000;
    glass.data[2] = bar.id;
    int asked = 0;
    const std::array<float, 4> tilt{0.6f, 0, 0, 0.8f};
    world.setSlotBones([&](const SimObject& container, std::int16_t slot) -> std::optional<World::SlotBonePlace> {
        ++asked;
        CHECK(container.id == bar.id && slot == 0);
        return World::SlotBonePlace{5.125f, 5.375f, 0.95f, tilt};
    });
    Vm vm(code, {}, &world);
    const auto reach = [&](std::int16_t slot) {
        bar.slots.assign(2, 0);
        bar.slots[static_cast<std::size_t>(slot)] = glass.id;
        glass.data[3] = slot;
        sim.thread = {};
        sim.reaching.reset();
        sim.animation.reset();
        sim.thread.stackObjectId = glass.id;
        return vm.run(sim, 0x1000).outcome == Outcome::Sleeping && sim.animation && sim.animation->ikObject;
    };
    CHECK(reach(0) && asked == 1 && sim.animation->name == "a2o-counter-get");
    const auto& atBone = *sim.animation->ikObject;
    CHECK(atBone.x == 5.125f && atBone.y == 5.375f && std::abs(atBone.height - 0.95f) < 1e-6f && atBone.tilt == tilt);
    CHECK(reach(1) && asked == 1);
    const std::array<float, 4> level{0, 0, 0, 1};
    CHECK(sim.animation->ikObject->x == 5.0f && sim.animation->ikObject->tilt == level);

    code.addObjectType(kObjectGroup, typed(0x61616161, kPersonType), {}, {bone});
    auto& other = world.create(kObjectGroup, typed(0x61616161, kPersonType), 2);
    other.personData[0x3A] = 30;
    other.x = bar.x;
    other.y = bar.y;
    world.setSlotBones([&](const SimObject& container, std::int16_t slot) -> std::optional<World::SlotBonePlace> {
        CHECK(container.id == other.id && slot == 0);
        return World::SlotBonePlace{5.25f, 5.5f, 0.92f, level};
    });
    bar.slots.assign(2, 0);
    other.slots[0] = glass.id;
    const auto grabGlass = [&](std::int16_t holder) {
        glass.data[2] = holder;
        glass.data[3] = 0;
        sim.thread = {};
        sim.reaching.reset();
        sim.animation.reset();
        sim.thread.stackObjectId = glass.id;
        CHECK(vm.run(sim, 0x1000).outcome == Outcome::Sleeping && sim.animation && sim.animation->ikObject);
        return sim.animation->name;
    };
    CHECK(grabGlass(other.id) == "a2o-counter-get" && sim.animation->ikObject->x == 5.25f);

    other.slots[0] = 0;
    CHECK(grabGlass(0) == "a2o-floor-get");
    world.setFloorHeights([](float, float y, std::int32_t) { return y > 5.2f ? 0.95f : 0.0f; });
    CHECK(grabGlass(0) == "a2o-counter-get");
}

// Container slots that take things of any height.
std::vector<ts2::slot::Entry> anyHeightSlots(std::size_t count) {
    ts2::slot::Entry slot;
    slot.type = ts2::slot::kContainerSlot;
    slot.containerKind = 13;
    return std::vector<ts2::slot::Entry>(count, slot);
}

// Gives a type an Init tree that says which heights its objects may stand at (object data 4).
void addHeightInit(MemoryCodeSource& code, std::uint32_t group) {
    code.add(group, 0x1F00, bhav({expr(owner::kMyData, 4, op::kAssign, owner::kLiteral, 1, T, E)}));
    std::vector<ts2::objf::Function> functions(1);
    functions[0].action = 0x1F00;
    code.addFunctions(group, functions);
}

void snapIntoPutsTheObjectInTheSlot() {
    using namespace ts2::sim;
    const auto snapInto = [](std::uint8_t slot, std::uint8_t flags) {
        Instruction in = primitiveCall(0x0071, T, F);
        in.operands[0] = owner::kStackObjectId;
        in.operands[3] = owner::kMyData;
        in.operands[4] = 0x0B;  // my id
        in.operands[6] = slot;
        in.operands[11] = flags;
        return in;
    };
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({snapInto(18, 0)}));
    code.add(kObjectGroup, 0x1001, bhav({snapInto(18, 0x02)}));
    code.add(kObjectGroup, 0x1002, bhav({snapInto(30, 0)}));
    code.add(kObjectGroup, 0x1003, bhav({snapInto(19, 0x04)}));
    code.add(kObjectGroup, 0x1004, bhav({snapInto(17, 0x04)}));
    World world;
    world.setAnimationLengths([](const std::string& name) -> std::optional<float> {
        return name == "o-generic-resettozero-pose" ? std::optional<float>(0.0f) : std::nullopt;
    });
    auto& sim = world.create(kObjectGroup, typed(0x51515151, kPersonType), 20);
    auto& cup = world.create(kLampGroup, typed(kLampGuid));
    auto& other = world.create(kLampGroup, typed(kLampGuid));
    code.addObjectType(kObjectGroup, typed(0x51515151, kPersonType), {}, anyHeightSlots(20));
    cup.data[4] = other.data[4] = 1;
    sim.x = 4 << 16;
    sim.y = 6 << 16;
    sim.level = 2;
    sim.data[1] = 3;
    sim.data[0x0B] = sim.id;
    sim.data[0x1C] = 10;
    Vm vm(code, {}, &world);

    sim.thread.stackObjectId = cup.id;
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    CHECK(sim.slots[18] == cup.id && cup.data[2] == sim.id && cup.data[3] == 18);
    CHECK(cup.x == sim.x && cup.y == sim.y && cup.level == 2 && cup.data[1] == 3 && sim.data[0x34] == 0);
    // The slot is taken: another object can't go there, testing or not.
    sim.thread.stackObjectId = other.id;
    CHECK(vm.run(sim, 0x1001).outcome == Outcome::False && sim.data[0x34] == 0x0C + 2);
    CHECK(vm.run(sim, 0x1002).outcome == Outcome::False && sim.data[0x34] == 0x0E + 2);
    CHECK(other.data[2] == 0);
    // With bit 2 the placed object drops its clip for the reset pose at once, with no fade.
    other.animation = PlayingAnimation{};
    other.animation->name = "o2a-table-foodServe-servedPlate-animation";
    other.ending = other.animation;
    CHECK(vm.run(sim, 0x1003).outcome == Outcome::True && sim.slots[19] == other.id);
    CHECK(other.animation && other.animation->name == "o-generic-resettozero-pose" && !other.animation->fades && !other.ending);
    CHECK(other.goneClips.size() == 1 && other.goneClips[0].name == "o2a-table-foodServe-servedPlate-animation");
    // A clip played until stopped plays on through the reset pose, as the plumbob turns on in a head.
    auto& plumbob = world.create(kLampGroup, typed(kLampGuid));
    plumbob.data[4] = 1;
    plumbob.animation = PlayingAnimation{};
    plumbob.animation->name = "o-plumbob-spin";
    plumbob.animation->loops = true;
    plumbob.animation->lengthMs = std::numeric_limits<float>::infinity();
    sim.thread.stackObjectId = plumbob.id;
    CHECK(vm.run(sim, 0x1004).outcome == Outcome::True && sim.slots[17] == plumbob.id);
    CHECK(plumbob.animation && plumbob.animation->name == "o-plumbob-spin");

    // A slot for other heights refuses the object, and so does the container's own test (OBJf entry
    // 0x34), with the code it leaves in its temp 0.
    takeOutOfSlot(world, cup);
    sim.thread.stackObjectId = cup.id;
    cup.data[4] = 0;
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::False && sim.data[0x34] == 0x25 + 2 && cup.data[2] == 0);
    cup.data[4] = 1;
    code.add(kObjectGroup, 0x1005, bhav({expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 0x30, T, F)}));
    std::vector<ts2::objf::Function> functions(0x35);
    functions[0x34].action = 0x1005;
    code.addFunctions(kObjectGroup, functions);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::False && sim.data[0x34] == 0x30 + 2 && sim.slots[18] == 0);
}

// Placements 1 "on top of me" and 2 "in my hand" both put the new object in my slot 0, at my place.
// Off the lot it is false. A slot 0 that is missing, full or for other heights fails the slot test:
// false, and the object made for the test is gone again.
void createObjectGoesInMyHand() {
    MemoryCodeSource code;
    code.addObjectType(kLampGroup, typed(kLampGuid));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    sim.slots.assign(2, 0);
    sim.x = 4 << 16 | 0x8000;
    sim.y = 6 << 16 | 0x8000;
    sim.level = 1;
    code.add(kObjectGroup, 0x1000, bhav({createObject(kLampGuid, 0x02, 0, T, F)}));
    code.add(kObjectGroup, 0x1001, bhav({createObject(kLampGuid, 0x01, 0, T, F)}));
    code.addObjectType(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType), {}, anyHeightSlots(2));
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::False && sim.slots[0] == 0);  // it stands at no height yet
    addHeightInit(code, kLampGroup);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    const ts2::sim::SimObject* made = world.find(sim.thread.stackObjectId);
    CHECK(made != nullptr && sim.slots[0] == made->id && made->data[2] == sim.id && made->data[3] == 0 && made->x == sim.x &&
          made->y == sim.y && !made->tile);
    const std::int16_t held = made->id;
    const std::size_t count = world.idsIncludingRemoved([](const ts2::sim::SimObject& o) { return !o.removed; }).size();
    CHECK(vm.run(sim, 0x1001).outcome == Outcome::False && sim.slots[0] == held && sim.thread.stackObjectId == held);
    CHECK(world.idsIncludingRemoved([](const ts2::sim::SimObject& o) { return !o.removed; }).size() == count);
    sim.slots[0] = 0;
    CHECK(vm.run(sim, 0x1001).outcome == Outcome::True && sim.slots[0] == sim.thread.stackObjectId);
    sim.slots[0] = 0;
    sim.x = ts2::sim::kOffLot;
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::False && sim.slots[0] == 0);
    sim.x = 4 << 16 | 0x8000;
    sim.slots.clear();
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::False);
}

void createObjectCopiesMaterials() {
    MemoryCodeSource code;
    code.addObjectType(kLampGroup, typed(kLampGuid));
    ts2::sim::World world;
    auto& maker = world.create(kObjectGroup, typed(0x0BADF00D));
    auto& source = world.create(kLampGroup, typed(kLampGuid));
    source.recolours = {{"lamp", "shade", "red"}, {"lamp", "foot", "gone"}};
    world.setGiveRecolour([](ts2::sim::SimObject&, const ts2::sim::ChosenRecolour& r) { return r.material != "gone"; });
    Instruction copy = createObject(kLampGuid, 0x06, 0, T, F);
    copy.operands[10] = 0x02;
    code.add(kObjectGroup, 0x1000, bhav({copy}));
    Vm vm(code, {}, &world);
    maker.thread.temps[5] = source.id;
    CHECK(vm.run(maker, 0x1000).outcome == Outcome::True);
    const auto* made = world.find(maker.thread.stackObjectId);
    CHECK(made != nullptr && made->recolours.size() == 1 && made->recolours[0].material == "red");
    maker.thread.temps[5] = 99;
    CHECK(vm.run(maker, 0x1000).outcome == Outcome::Error);
}

// Placement 5 "underneath me" puts the new object at my exact place and level, in no slot.
void createObjectGoesUnderneathMe() {
    MemoryCodeSource code;
    code.addObjectType(kLampGroup, typed(kLampGuid));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    sim.x = 4 << 16 | 0x1234;
    sim.y = 6 << 16 | 0x8000;
    sim.level = 2;
    code.add(kObjectGroup, 0x1000, bhav({createObject(kLampGuid, 0x05, 0, T, F)}));
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    const ts2::sim::SimObject* made = world.find(sim.thread.stackObjectId);
    CHECK(made != nullptr && made->x == sim.x && made->y == sim.y && made->level == 2 && made->data[2] == 0);
    CHECK(made->tile && made->tile->x == 4 && made->tile->y == 6 && made->tile->level == 2);

    // Off the lot it is false and makes nothing, as a new urnstone's Pickup counts on.
    sim.x = sim.y = ts2::sim::kOffLot;
    const std::size_t before = world.size();
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::False && world.size() == before);
}

// A placement number the game doesn't have, such as the 0xFF of some shipped scripts, is the lot's first
// corner on my level.
void createObjectWithAnUnknownPlacementGoesInTheCorner() {
    MemoryCodeSource code;
    code.addObjectType(kLampGroup, typed(kLampGuid));
    code.add(kObjectGroup, 0x1000, bhav({createObject(kLampGuid, 0xFF, 0, T, F)}));
    ts2::sim::World world;
    auto& me = world.create(kObjectGroup, typed(0x51515151));
    me.level = 2;
    Vm vm(code, {}, &world);
    CHECK(vm.run(me, 0x1000).outcome == Outcome::True);
    const ts2::sim::SimObject* made = world.find(me.thread.stackObjectId);
    CHECK(made != nullptr && made->tile && made->tile->x == 0 && made->tile->y == 0 && made->tile->level == 2);
}

// Placement 0 "in front of me" puts the new object one whole tile from my exact place along my
// facing (2 is towards higher x), on my level. A tile off the lot fails.
void createObjectGoesInFrontOfMe() {
    MemoryCodeSource code;
    code.addObjectType(kLampGroup, typed(kLampGuid));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    sim.x = 4 << 16 | 0x1234;
    sim.y = 6 << 16 | 0x8000;
    sim.level = 2;
    sim.data[1] = 2;
    code.add(kObjectGroup, 0x1000, bhav({createObject(kLampGuid, 0x00, 0, T, F)}));
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    const ts2::sim::SimObject* made = world.find(sim.thread.stackObjectId);
    CHECK(made != nullptr && made->x == (5 << 16 | 0x1234) && made->y == sim.y && made->level == 2);
    CHECK(made->tile && made->tile->x == 5 && made->tile->y == 6);
    sim.thread.stackObjectId = 0;
    sim.y = 0x8000;
    sim.data[1] = 0;  // towards lower y, off the lot
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::False);
}

// A new object the placement test refuses at its spot is deleted, and Create Object is false, as a
// car's Pet Cars emitter is under the car. The test sees the spot in tiles.
void createObjectAtASpotThatDoesNotFitIsDeleted() {
    MemoryCodeSource code;
    code.addObjectType(kLampGroup, typed(kLampGuid));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    sim.x = 4 << 16 | 0x8000;
    sim.y = 6 << 16 | 0x8000;
    sim.level = 1;
    float testedX = 0, testedY = 0;
    world.setObjectFits([&](const ts2::sim::SimObject&, float x, float y, std::int32_t, std::int16_t) {
        testedX = x;
        testedY = y;
        return false;
    });
    code.add(kObjectGroup, 0x1000, bhav({createObject(kLampGuid, 0x05, 0, T, F)}));
    Vm vm(code, {}, &world);
    const std::size_t before = world.size();
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::False);
    world.purge();
    CHECK(world.size() == before && testedX == 4.5f && testedY == 6.5f);
}

// Placements 4 and 0xA put the new object in slot byte 9 of the stack object or of the object in
// temp 0, at its place. No such object is false, and so is a missing or full slot (the fit test).
void createObjectGoesInAnotherObjectsSlot() {
    MemoryCodeSource code;
    code.addObjectType(kLampGroup, typed(kLampGuid));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& meter = world.create(kObjectGroup, typed(0x52525252));
    meter.slots.assign(3, 0);
    meter.x = 4 << 16 | 0x8000;
    meter.y = 6 << 16 | 0x8000;
    meter.level = 1;
    Instruction intoStackObject = createObject(kLampGuid, 0x04, 0, T, F);
    intoStackObject.operands[9] = 2;
    Instruction intoTemp0Object = createObject(kLampGuid, 0x0A, 0, T, F);
    intoTemp0Object.operands[9] = 1;
    code.add(kObjectGroup, 0x1000, bhav({intoStackObject}));
    code.add(kObjectGroup, 0x1001, bhav({intoTemp0Object}));
    code.addObjectType(kObjectGroup, typed(0x52525252), {}, anyHeightSlots(3));
    Vm vm(code, {}, &world);
    addHeightInit(code, kLampGroup);
    sim.thread.stackObjectId = meter.id;
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    const ts2::sim::SimObject* made = world.find(sim.thread.stackObjectId);
    CHECK(made != nullptr && meter.slots[2] == made->id && made->data[2] == meter.id && made->data[3] == 2 &&
          made->x == meter.x && made->y == meter.y);
    sim.thread.stackObjectId = meter.id;
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::False && meter.slots[2] == made->id);

    sim.thread.temps[0] = meter.id;
    CHECK(vm.run(sim, 0x1001).outcome == Outcome::True && meter.slots[1] == sim.thread.stackObjectId);
    sim.thread.temps[0] = 999;
    CHECK(vm.run(sim, 0x1001).outcome == Outcome::False);
    sim.thread.stackObjectId = 999;
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::False);
}

// A removed object leaves its container's slot when removed objects are freed, as the game deletes
// it: the slot is empty again and the object's data 2 and 3 no longer name it.
void removedObjectsLeaveTheirSlot() {
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& dart = world.create(kLampGroup, typed(kLampGuid));
    sim.slots.assign(1, dart.id);
    dart.data[2] = sim.id;
    dart.data[3] = 0;
    world.remove(dart);
    CHECK(sim.slots[0] == dart.id);  // until the end of the tick
    world.purge();
    CHECK(sim.slots[0] == 0);
}

// An object's use count (data 0x3E) counts the interaction frames run on it: one more as one goes on
// a Sim's stack, one less as it comes off. Other frames don't count.
void useCountFollowsInteractionFrames() {
    ts2::sim::World world;
    auto& chat = world.create(kLampGroup, typed(kLampGuid));
    ts2::sim::Frame interaction;
    interaction.runsInteraction = true;
    interaction.inUseList = true;
    interaction.runningOnId = chat.id;
    ts2::sim::Frame other;
    other.runningOnId = chat.id;
    world.countUse(interaction);
    world.countUse(interaction);
    CHECK(chat.data[0x3E] == 2);
    world.releaseUse(other);
    CHECK(chat.data[0x3E] == 2);
    world.releaseUses({interaction, other});
    CHECK(chat.data[0x3E] == 1);
}

// When an object is deleted, a Sim drops its queued interactions on it or showing it as their icon,
// its running interaction loses it as its icon, and it stops naming it in object data 0x5A and 0x5F. Its own data 0x19 and 0x3E go to 0. A Sim
// running one of its interactions, or with it as person data 0x50 or 0x9D, must be reset instead.
void simsForgetADeletedObject() {
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    const std::int16_t gone = 77, other = 78;
    ts2::sim::QueuedInteraction onIt, showingIt, elsewhere;
    onIt.object = gone;
    showingIt.object = other;
    showingIt.partner = gone;
    elsewhere.object = other;
    sim.queue = {onIt, showingIt, elsewhere};
    sim.running = ts2::sim::Boxed<ts2::sim::QueuedInteraction>(showingIt);
    sim.actionIconObject = gone;
    sim.data[0x5A] = gone;
    sim.data[0x5F] = other;
    sim.data[0x19] = 3;
    sim.data[0x3E] = 2;
    CHECK(!ts2::sim::forgetObject(sim, gone));
    CHECK(sim.queue.size() == 1 && sim.queue[0].object == other && sim.queue[0].partner == 0);
    CHECK(sim.data[0x5A] == 0 && sim.data[0x5F] == other && sim.data[0x19] == 0 && sim.data[0x3E] == 0);
    // The running interaction showing it goes on without a picture.
    CHECK(sim.running && sim.running->icon() == 0 && sim.running->lostIcon && sim.actionIconObject == 0);
    // So does one whose picture Add/Change Action String set to the object.
    sim.running = ts2::sim::Boxed<ts2::sim::QueuedInteraction>(elsewhere);
    sim.actionIconObject = gone;
    CHECK(!ts2::sim::forgetObject(sim, gone));
    CHECK(sim.actionIconObject == 0 && sim.running->lostIcon);
    sim.running = ts2::sim::Boxed<ts2::sim::QueuedInteraction>(showingIt);
    sim.running->iconObject = 0;
    sim.running->noIconObject = true;
    sim.personData[0x9D] = gone;
    CHECK(ts2::sim::forgetObject(sim, gone));
    sim.personData[0x9D] = 0;
    ts2::sim::Frame running;
    running.runsInteraction = true;
    running.inUseList = true;
    running.runningOnId = gone;
    sim.thread.frames.push_back(running);
    CHECK(ts2::sim::forgetObject(sim, gone) && sim.queue.size() == 1);
}

// The Sim's animations and looks whose events had a deleted object as their stack object play on and
// tell nothing more. Others keep theirs.
void aDeletedObjectSilencesTheAnimationsItHeard() {
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    const std::int16_t gone = 77, other = 78;
    ts2::sim::PlayingAnimation clip;
    clip.eventTree = 0x2000;
    clip.eventStackObject = gone;
    clip.ikTarget = gone;
    clip.savedAnchor = ts2::sim::AnimationAnchor{gone, 0x3CFD4451};
    sim.animation = clip;
    clip.savedAnchor = ts2::sim::AnimationAnchor{other, 0x3CFD4451};
    clip.eventStackObject = other;
    clip.ikTarget = other;
    sim.ending = clip;
    ts2::sim::PlayingOverlay overlay;
    overlay.eventTree = 0x2001;
    overlay.stackObject = gone;
    sim.overlays = {overlay, overlay};
    sim.overlays[1].stackObject = other;
    ts2::sim::LookTarget look;
    look.object = other;
    look.eventTree = 0x204E;
    look.stackObject = gone;
    sim.lookTargets = {look};
    CHECK(!ts2::sim::forgetObject(sim, gone));
    CHECK(sim.animation && sim.animation->eventTree == 0 && sim.animation->eventStackObject == 0 && sim.animation->ikTarget == 0);
    CHECK(sim.ending && sim.ending->eventTree == 0x2000 && sim.ending->eventStackObject == other && sim.ending->ikTarget == other);
    CHECK(sim.animation->savedAnchor->object == -1 && sim.animation->savedAnchor->name == 0 && sim.ending->savedAnchor->object == other);
    CHECK(sim.overlays.size() == 2 && sim.overlays[0].eventTree == 0 && sim.overlays[1].eventTree == 0x2001);
    CHECK(sim.lookTargets.size() == 1 && sim.lookTargets[0].eventTree == 0 && sim.lookTargets[0].object == other);

    // A reach fails without what it moves, or before the hand-off without the container.
    const auto lost = [&](std::int16_t object, std::int16_t container, std::int16_t source, bool transferred) {
        ts2::sim::Reaching reach;
        reach.object = object;
        reach.container = container;
        reach.source = source;
        reach.transferred = transferred;
        reach.stackObject = gone;
        sim.reaching = reach;
        CHECK(!ts2::sim::forgetObject(sim, gone) && sim.reaching->stackObject == 0);
        return sim.reaching->lost;
    };
    CHECK(lost(gone, other, 0, false) && lost(gone, other, 0, true));
    CHECK(lost(other, gone, 0, false) && lost(other, 0, gone, false));
    CHECK(!lost(other, gone, 0, true) && !lost(other, 0, other, false));
}

void createObjectCanGoBelowTheObjectInALocal() {
    MemoryCodeSource code;
    code.addObjectType(kLampGroup, typed(kLampGuid));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& tv = world.create(kLampGroup, typed(kLampGuid));
    tv.x = 7 << 16 | 0x8000;
    tv.y = 3 << 16;
    tv.level = 2;
    auto below = createObject(kLampGuid, 0x08, 0, T, F);
    below.operands[6] = 1;
    code.add(kObjectGroup, 0x1000, bhav({expr(owner::kLocal, 1, op::kAssign, owner::kLiteral, static_cast<std::uint16_t>(tv.id), 1, E), below}, 0, 2));
    code.add(kObjectGroup, 0x1001, bhav({below}, 0, 2));  // the local holds no object
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    const ts2::sim::SimObject* made = world.find(sim.thread.stackObjectId);
    CHECK(made != nullptr && made->id != tv.id && made->x == tv.x && made->y == tv.y && made->level == 2);
    CHECK(vm.run(sim, 0x1001).outcome == Outcome::False);

    // Placement 7 takes the object from param 0. A tree without params is an error.
    auto byParam = createObject(kLampGuid, 0x07, 0, T, F);
    code.add(kObjectGroup, 0x1002, bhav({byParam}, 1));
    code.add(kObjectGroup, 0x1003, bhav({byParam}));
    const std::int16_t args[] = {tv.id};
    CHECK(vm.run(sim, kObjectGroup, 0x1002, args).outcome == Outcome::True);
    made = world.find(sim.thread.stackObjectId);
    CHECK(made != nullptr && made->id != tv.id && made->x == tv.x && made->y == tv.y);
    CHECK(vm.run(sim, 0x1003).outcome == Outcome::Error);

    // Placement 3: the centre of the tile in front of the stack object, on its level.
    tv.x = 5 << 16 | 0x8000;
    tv.y = 5 << 16 | 0x8000;
    tv.data[1] = 2;
    code.add(kObjectGroup, 0x1004, bhav({createObject(kLampGuid, 0x03, 0, T, F)}));
    sim.thread = {};
    sim.thread.stackObjectId = tv.id;
    CHECK(vm.run(sim, 0x1004).outcome == Outcome::True);
    made = world.find(sim.thread.stackObjectId);
    CHECK(made != nullptr && made->id != tv.id && made->x == (6 << 16 | 0x8000) && made->y == (5 << 16 | 0x8000) && made->level == 2);
    sim.thread = {};
    sim.thread.stackObjectId = 999;
    CHECK(vm.run(sim, 0x1004).outcome == Outcome::False);

    // Placement 9: the tile next to me, my direction turned by local 0. The lamp keeps its own facing.
    // Flag 0x08 refuses a tile with something on it, 0x01 only one with the same type.
    sim.x = 2 << 16 | 0x8000;
    sim.y = 2 << 16 | 0x8000;
    sim.level = 2;
    sim.data[1] = 0;
    auto beside = [](std::uint8_t flags) {
        Instruction in = createObject(kLampGuid, 0x09, flags, T, F);
        in.operands[10] = 0;
        return in;
    };
    code.add(kObjectGroup, 0x1005, bhav({expr(owner::kLocal, 0, op::kAssign, owner::kLiteral, 2, 1, E), beside(0)}, 0, 1));
    code.add(kObjectGroup, 0x1006, bhav({expr(owner::kLocal, 0, op::kAssign, owner::kLiteral, 2, 1, E), beside(0x08)}, 0, 1));
    code.add(kObjectGroup, 0x1007, bhav({expr(owner::kLocal, 0, op::kAssign, owner::kLiteral, 2, 1, E), beside(0x01)}, 0, 1));
    sim.thread = {};
    CHECK(vm.run(sim, 0x1005).outcome == Outcome::True);
    made = world.find(sim.thread.stackObjectId);
    CHECK(made != nullptr && made->x == (3 << 16 | 0x8000) && made->y == (2 << 16 | 0x8000) && made->data[1] == 0);
    sim.thread = {};
    CHECK(vm.run(sim, 0x1006).outcome == Outcome::False);  // the lamp just made is there
    sim.thread = {};
    CHECK(vm.run(sim, 0x1007).outcome == Outcome::False);  // so is one of its type
    world.find(made->id)->definition = typed(kChairGuid);
    sim.thread = {};
    CHECK(vm.run(sim, 0x1007).outcome == Outcome::True && vm.run(sim, 0x1006).outcome == Outcome::False);
}

// Placement 9 puts nothing behind a wall, whichever way it is from me.
void createObjectBesideMeStopsAtWalls() {
    using ts2::sim::WallTiles;
    MemoryCodeSource code;
    code.addObjectType(kLampGroup, typed(kLampGuid));
    code.add(kObjectGroup, 0x1000, bhav({createObject(kLampGuid, 0x09, 0, T, F)}, 0, 1));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    sim.x = sim.y = 4 << 16 | 0x8000;
    sim.level = 1;
    Vm vm(code, {}, &world);
    // Wall lines on the four sides of my tile, by the direction (0 low y, 2 high x, 4 high y, 6 low x).
    const std::array<std::array<float, 4>, 4> sides{{{4, 4, 5, 4}, {5, 4, 5, 5}, {4, 5, 5, 5}, {4, 4, 4, 5}}};
    for (std::size_t walled = 0; walled < sides.size(); ++walled) {
        WallTiles walls;
        walls.add(0, sides[walled][0], sides[walled][1], sides[walled][2], sides[walled][3]);
        world.setSnapWalls(walls);
        for (std::size_t way = 0; way < sides.size(); ++way) {
            sim.data[1] = static_cast<std::int16_t>(way * 2);
            CHECK(vm.run(sim, 0x1000).outcome == (way == walled ? Outcome::False : Outcome::True));
        }
    }
}

// Flag 0x20 turns the new object to face as my stack object does. Without one it keeps its facing.
void createObjectFacesLikeTheStackObject() {
    MemoryCodeSource code;
    code.addObjectType(kLampGroup, typed(kLampGuid));
    code.add(kObjectGroup, 0x1000, bhav({createObject(kLampGuid, 0x05, 0x20, T, F)}));
    code.add(kObjectGroup, 0x1001, bhav({createObject(kLampGuid, 0x05, 0, T, F)}));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& other = world.create(kObjectGroup, typed(kChairGuid));
    sim.x = sim.y = 4 << 16 | 0x8000;
    sim.level = 1;
    other.data[1] = 6;
    Vm vm(code, {}, &world);
    const auto facing = [&](std::uint16_t tree, std::int16_t stackObject) {
        sim.thread.stackObjectId = stackObject;
        CHECK(vm.run(sim, tree).outcome == Outcome::True);
        return world.find(sim.thread.stackObjectId)->data[1];
    };
    CHECK(facing(0x1000, other.id) == 6 && facing(0x1001, other.id) == 0 && facing(0x1000, 0) == 0);
}

// A lamp whose Init marks data 0x41 and whose Main (two params) waits first, then copies param 0 to
// data 0x40, as the game's bar tumbler does.
void addStartingLamp(MemoryCodeSource& code, std::uint8_t mainArgs) {
    code.addObjectType(kLampGroup, typed(kLampGuid));
    code.addFunctions(kLampGroup, {{0, 0x1000}, {0, 0x1001}});
    code.add(kLampGroup, 0x1000, bhav({expr(owner::kMyData, 0x41, op::kAssign, owner::kLiteral, 7, T, E)}));
    code.add(kLampGroup, 0x1001, bhav({
        expr(owner::kParam, 1, op::kAssign, owner::kLiteral, 5, 1, E),
        sleepFor(1, 2),
        expr(owner::kMyData, 0x40, op::kAssign, owner::kParam, 0, T, E),
    }, mainArgs));
}

void createObjectStartsItsMainAndPassesTemp0() {
    MemoryCodeSource code;
    addStartingLamp(code, 2);
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 1019, 1, E),
        createObject(kLampGuid, 0x06, 0x10, T, F),
    }));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    const ts2::sim::SimObject* lamp = world.find(sim.thread.stackObjectId);
    CHECK(lamp != nullptr && lamp->id != sim.id);
    if (lamp == nullptr) {
        return;
    }
    CHECK(lamp->data[0x41] == 7);
    CHECK(lamp->thread.frames.size() == 1);
    CHECK(lamp->thread.frames.front().pc == 1);  // waiting in its Sleep
    CHECK(lamp->thread.frames.front().params[0] == 1019);
    CHECK(lamp->data[0x40] == 0);
}

// A new object's Init runs to its end at once. An Init that waits is the object's own error (the
// game's 0x451), which the object shows or is reset for on its next turn, as a car's Pet Cars
// emitter's endless Init is. Its Main still starts.
void createObjectWithAWaitingInitFails() {
    MemoryCodeSource code;
    code.addObjectType(kLampGroup, typed(kLampGuid));
    code.addFunctions(kLampGroup, {{0, 0x1000}, {0, 0x1001}});
    code.add(kLampGroup, 0x1000, bhav({expr(owner::kParam, 0, op::kAssign, owner::kLiteral, 5, 1, E), sleepFor(0, T)}, 1));
    code.add(kLampGroup, 0x1001, bhav({expr(owner::kParam, 0, op::kAssign, owner::kLiteral, 5, 1, E), sleepFor(0, T)}, 1));
    code.add(kObjectGroup, 0x1000, bhav({createObject(kLampGuid, 0x06, 0, T, F)}));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    const ts2::sim::SimObject* lamp = world.find(sim.thread.stackObjectId);
    CHECK(lamp != nullptr && lamp->failedRun && !lamp->thread.frames.empty());
}

// A new object's Init and Main count their own steps, so making objects with long ones doesn't stop
// the tree that makes them. The step limit here is 1000, and each creation runs 1200 steps.
void createdObjectsCountTheirOwnSteps() {
    MemoryCodeSource code;
    code.addObjectType(kLampGroup, typed(kLampGuid));
    code.addFunctions(kLampGroup, {{0, 0x1000}, {0, 0x1001}});
    code.add(kLampGroup, 0x1000, bhav({expr(owner::kTemp, 0, op::kIncrementAndLess, owner::kLiteral, 600, 0, T)}));
    code.add(kLampGroup, 0x1001, bhav({
        expr(owner::kTemp, 1, op::kIncrementAndLess, owner::kLiteral, 600, 0, 1),
        expr(owner::kParam, 1, op::kAssign, owner::kLiteral, 5, 2, E),
        sleepFor(1, 2),
    }, 2));
    code.add(kObjectGroup, 0x1000, bhav({
        createObject(kLampGuid, 0x06, 0, 1, F),
        createObject(kLampGuid, 0x06, 0, 2, F),
        expr(owner::kTemp, 0, op::kIncrementAndLess, owner::kLiteral, 900, 2, T),
    }));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    Vm vm(code, {1000, 64}, &world);
    const RunResult r = vm.run(sim, 0x1000);
    CHECK(r.outcome == Outcome::True);
    const ts2::sim::SimObject* lamp = world.find(sim.thread.stackObjectId);
    CHECK(lamp != nullptr);
    if (lamp == nullptr) {
        return;
    }
    CHECK(!lamp->failedRun);
    CHECK(lamp->thread.frames.size() == 1);
    CHECK(!lamp->thread.frames.empty() && lamp->thread.frames.front().pc == 2);  // waiting in its Sleep
}

// An object made out of the world is in no room: its room (object data 0x1D) is -1 already while its
// Init and Main first run.
void createObjectOutOfWorldIsInNoRoom() {
    MemoryCodeSource code;
    code.addObjectType(kLampGroup, typed(kLampGuid));
    code.addFunctions(kLampGroup, {{0, 0x1000}});
    code.add(kLampGroup, 0x1000, bhav({expr(owner::kMyData, 0x40, op::kAssign, owner::kMyData, 0x1D, T, E)}));
    code.add(kObjectGroup, 0x1000, bhav({createObject(kLampGuid, 0x06, 0, T, F)}));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    const ts2::sim::SimObject* lamp = world.find(sim.thread.stackObjectId);
    CHECK(lamp != nullptr && lamp->data[0x1D] == -1 && lamp->data[0x40] == -1);
}

void createObjectPassesMyIdAndStackObject() {
    MemoryCodeSource code;
    addStartingLamp(code, 2);
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kStackObjectId, 0, op::kAssign, owner::kLiteral, 77, 1, E),
        createObject(kLampGuid, 0x06, 0x02, T, F),
    }));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    const ts2::sim::SimObject* lamp = world.find(sim.thread.stackObjectId);
    CHECK(lamp != nullptr && lamp->id != sim.id && !lamp->thread.frames.empty());
    if (lamp == nullptr || lamp->thread.frames.empty()) {
        return;
    }
    CHECK(lamp->thread.frames.front().params[0] == sim.id);
    CHECK(lamp->thread.frames.front().stackObjectId == 77);
}

void createObjectPassesNothingToMainWithoutParams() {
    MemoryCodeSource code;
    addStartingLamp(code, 0);
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 1019, 1, E),
        createObject(kLampGuid, 0x06, 0x10, T, F),
    }));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    const ts2::sim::SimObject* lamp = world.find(sim.thread.stackObjectId);
    CHECK(lamp != nullptr && !lamp->thread.frames.empty());
    if (lamp == nullptr || lamp->thread.frames.empty()) {
        return;
    }
    CHECK(lamp->thread.frames.front().params[0] == 0);
}

void createObjectWithUnknownGuidReturnsFalse() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({createObject(0xDEADBEEF, 0x06, 0x00, T, F)}));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::False);
    CHECK(world.size() == 1);
}

// Flag 0x04 creates the Sim of the neighbor whose id is the stack object, whatever the operand GUID
// and flag 0x80 say. An unknown neighbor is false.
void createObjectCanMakeANeighborsSim() {
    constexpr std::uint32_t kNeighborSimGuid = 0x5A5A5A5A;
    MemoryCodeSource code;
    code.addObjectType(kLampGroup, typed(kLampGuid));
    code.addObjectType(kLampGroup, typed(kNeighborSimGuid, ts2::sim::kPersonType));
    code.add(kObjectGroup, 0x1000, bhav({createObject(kLampGuid, 0x06, 0x04 | 0x80, T, F)}));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {41};
    hood->neighbors[41].guid = kNeighborSimGuid;
    world.setNeighborhood(hood);
    Vm vm(code, {}, &world);
    sim.thread.stackObjectId = 41;
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    const ts2::sim::SimObject* made = world.find(sim.thread.stackObjectId);
    CHECK(made != nullptr && made->definition.guid() == kNeighborSimGuid && made->personData[0x1F] == 41);
    sim.thread.stackObjectId = 42;
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::False);
}

void createObjectRefusesTemplates() {
    MemoryCodeSource code;
    code.addObjectType(kLampGroup, typed(kLampGuid, 0x10));
    code.add(kObjectGroup, 0x1000, bhav({createObject(kLampGuid, 0x06, 0x00, T, F)}));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::Error);
    CHECK(world.size() == 1);
}

void createObjectRejectsTwoPassingValues() {
    MemoryCodeSource code;
    code.addObjectType(kLampGroup, typed(kLampGuid));
    code.add(kObjectGroup, 0x1000, bhav({createObject(kLampGuid, 0x06, 0x12, T, F)}));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::Error);
}

Instruction relationship(std::uint8_t variable, std::uint8_t flags, std::uint8_t aOwner,
                         std::uint16_t aData, std::uint8_t bOwner, std::uint16_t bData,
                         std::uint8_t valueOwner, std::uint16_t valueData, std::uint16_t t,
                         std::uint16_t f) {
    Instruction in = primitiveCall(0x001A, t, f);
    in.operands[0] = variable;
    in.operands[1] = flags;
    in.operands[2] = aOwner;
    in.operands[3] = static_cast<std::uint8_t>(aData);
    in.operands[4] = static_cast<std::uint8_t>(aData >> 8);
    in.operands[5] = bOwner;
    in.operands[6] = static_cast<std::uint8_t>(bData);
    in.operands[7] = static_cast<std::uint8_t>(bData >> 8);
    in.operands[8] = valueOwner;
    in.operands[9] = static_cast<std::uint8_t>(valueData);
    in.operands[10] = static_cast<std::uint8_t>(valueData >> 8);
    return in;
}

void relationshipWritesAndReadsBack() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({
        relationship(2, 0x04, owner::kLiteral, 1, owner::kLiteral, 2, owner::kLiteral, 75, 1, E),
        relationship(2, 0x01, owner::kLiteral, 1, owner::kLiteral, 2, owner::kTemp, 0, 2, E),
        relationship(2, 0x01, owner::kLiteral, 2, owner::kLiteral, 1, owner::kTemp, 1, E, T),
    }));
    ts2::sim::World world;
    auto& a = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    world.create(kObjectGroup, typed(kFridgeGuid));
    Vm vm(code, {}, &world);
    CHECK(vm.run(a, 0x1000).outcome == Outcome::True);
    CHECK(a.thread.temps[0] == 75);
    CHECK(world.relationship(1, 2).size() == 3);
    CHECK(world.relationship(2, 1).empty());
}

void relationshipReadCreatesTheVariableUnlessAsked() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 9, 1, E),
        relationship(4, 0x00, owner::kLiteral, 1, owner::kLiteral, 2, owner::kTemp, 0, T, E),
    }));
    ts2::sim::World world;
    auto& a = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    world.create(kObjectGroup, typed(kFridgeGuid));
    Vm vm(code, {}, &world);
    CHECK(vm.run(a, 0x1000).outcome == Outcome::True);
    CHECK(a.thread.temps[0] == 0);
    CHECK(world.relationship(1, 2).size() == 5);
}

void relationshipWithMissingObjectIsAnError() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({
        relationship(0, 0x00, owner::kLiteral, 1, owner::kLiteral, 9, owner::kTemp, 0, T, F),
    }));
    ts2::sim::World world;
    auto& a = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    CHECK(vm.run(a, 0x1000).outcome == Outcome::Error);

    // An object removed this tick is still there by id until the world is purged.
    auto& gone = world.create(kObjectGroup, typed(kFridgeGuid));
    code.add(kObjectGroup, 0x1001, bhav({
        relationship(0, 0x00, owner::kMyData, 0x0B, owner::kStackObjectId, 0, owner::kTemp, 0, T, F),
    }));
    world.remove(gone);
    a.thread.stackObjectId = gone.id;
    CHECK(vm.run(a, 0x1001).outcome == Outcome::True);
}

// With flag 0x08 only A must be an object: B (here a neighbor id, 9) just picks A's list.
void relationshipWithFlag8NeedsOnlyA() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({
        relationship(1, 0x0C, owner::kLiteral, 1, owner::kLiteral, 9, owner::kLiteral, 7, T, F),
    }));
    code.add(kObjectGroup, 0x1001, bhav({
        relationship(1, 0x0C, owner::kLiteral, 5, owner::kLiteral, 9, owner::kLiteral, 7, T, F),
    }));
    ts2::sim::World world;
    auto& a = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    CHECK(vm.run(a, 0x1000).outcome == Outcome::True);
    CHECK(world.relationship(1, 9).size() == 2 && world.relationship(1, 9)[1] == 7);
    CHECK(vm.run(a, 0x1001).outcome == Outcome::Error);
}

// With the working copy of the Sim's age data, Change Outfit is told the source and flags 0x10 and
// 0x08, and checks the copy's lists. A source's outfit keeps its GUID in person data 0x77-0x78
// unless it is the Sim's own.
void changeOutfitDressesFromTheWorkingCopy() {
    auto changeOutfit = [](std::uint8_t flags, std::uint8_t category) {
        Instruction in;
        in.opcode = 0x0079;
        in.trueTarget = T;
        in.falseTarget = E;
        in.operands = {flags, 0, 0, 0, 0x67, 0xDF, 0x4E, 0xB4, category, owner::kStackObjectId, 0, 0, 0, 0, 0, 0};
        return in;
    };
    constexpr std::uint32_t kSimGuid = 0x51515151, kSimFile = 0x7F000010, kUniform = 0xB44EDF67;
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({changeOutfit(0x02 | 0x08 | 0x10, 0)}));
    code.add(kObjectGroup, 0x1001, bhav({changeOutfit(0, 8)}));
    code.addObjectType(kSimFile, typed(kSimGuid, ts2::sim::kPersonType));
    code.addAgeData(kSimFile, {{"listcnt", "0"}});
    ts2::sim::World world;
    auto& sim = world.create(kSimFile, typed(kSimGuid, ts2::sim::kPersonType));
    auto& dresser = world.create(kObjectGroup, typed(kChairGuid));
    dresser.thread.stackObjectId = sim.id;
    std::vector<ts2::sim::World::OutfitBuildRequest> asked;
    ts2::sim::World::BuiltOutfit copy{{0x00010008}, true};
    world.setOutfitBuild([&](const ts2::sim::SimObject&, const ts2::sim::World::OutfitBuildRequest& request) {
        asked.push_back(request);
        return std::optional(copy);
    });
    Vm vm(code, {}, &world);
    CHECK(vm.run(dresser, 0x1000).outcome == Outcome::True);
    CHECK(asked.size() == 1 && asked[0].sourceGuid == kUniform && asked[0].renew && asked[0].commit);
    CHECK(sim.personData[0x77] == static_cast<std::int16_t>(0xDF67) && sim.personData[0x78] == static_cast<std::int16_t>(0xB44E));
    CHECK(sim.outfitChange && sim.outfitChange->category == 0 && sim.outfitChange->sourceGuid == kUniform);
    // No formal body in the copy: the Sim stays dressed as it is.
    sim.outfitChange.reset();
    CHECK(vm.run(dresser, 0x1001).outcome == Outcome::True);
    CHECK(asked.size() == 2 && asked[1].sourceGuid == 0 && !asked[1].renew && !asked[1].commit);
    CHECK(!sim.outfitChange && sim.personData[0x08] == 0 && sim.personData[0x77] == static_cast<std::int16_t>(0xDF67));
}

// Change Outfit dresses the Sim in owner byte 9 / data 10-11 in byte 8's outfit (flag 0x04: a
// value), numbered as person data 0x08 (8 pajamas, 2 formal). It is worn, setting 0x08, only when
// the age data lists a top and bottom or a full body for it, a Sim aged on the lot checked in its new
// age's lists. Flags 0x20 and 0x10 clear the source GUID (0x77-0x78). A source's outfit (flags 0x01,
// 0x02, 0x40) isn't worn yet. Without age data only the 0x20 clear happens. A missing object or a
// non-Sim is an error.
void changeOutfitAsksTheSim() {
    auto changeOutfit = [](std::uint8_t flags, std::uint8_t category, std::uint8_t simOwner, std::uint16_t simData) {
        Instruction in;
        in.opcode = 0x0079;
        in.trueTarget = T;
        in.falseTarget = E;
        in.operands = {flags, owner::kTemp, 2, 0, 0x1B, 0xB4, 0x22, 0x6C, category, simOwner,
                       static_cast<std::uint8_t>(simData), static_cast<std::uint8_t>(simData >> 8), 0, 0, 0, 0};
        return in;
    };
    constexpr std::uint32_t kSimGuid = 0x51515151, kBareGuid = 0x52525252, kSimFile = 0x7F000010, kBareFile = 0x7F000011;
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({changeOutfit(0x10, 8, owner::kStackObjectId, 0)}));
    code.add(kObjectGroup, 0x1001, bhav({changeOutfit(0x02 | 0x04 | 0x20, 0, owner::kStackObjectId, 0)}));
    code.add(kObjectGroup, 0x1002, bhav({changeOutfit(0x40, 1, owner::kStackObjectId, 0)}));
    code.add(kObjectGroup, 0x1003, bhav({changeOutfit(0, 1, owner::kLiteral, 99)}));
    code.add(kObjectGroup, 0x1004, bhav({changeOutfit(0, 1, owner::kMyData, 0x0B)}));
    code.add(kObjectGroup, 0x1005, bhav({changeOutfit(0, 2, owner::kStackObjectId, 0)}));
    code.add(kObjectGroup, 0x1006, bhav({changeOutfit(0x20, 8, owner::kStackObjectId, 0)}));
    code.addObjectType(kSimFile, typed(kSimGuid, ts2::sim::kPersonType));
    code.addObjectType(kBareFile, typed(kBareGuid, ts2::sim::kPersonType));
    // Pajamas (0x100) have a full body, formal (0x08) only a top, and an empty bottom list.
    code.addAgeData(kSimFile, {{"listcnt", "3"}, {"lk0", "0x01000008"}, {"ls0", "1"},  // leakcheck: ok
                               {"lk1", "0x00080004"}, {"ls1", "1"}, {"lk2", "0x00080010"}, {"ls2", "0"}});
    ts2::sim::World world;
    auto& sim = world.create(kSimFile, typed(kSimGuid, ts2::sim::kPersonType));
    auto& bare = world.create(kBareFile, typed(kBareGuid, ts2::sim::kPersonType));
    auto& dresser = world.create(kObjectGroup, typed(kChairGuid));
    sim.personData[0x77] = 5;
    sim.personData[0x78] = 6;
    dresser.thread.stackObjectId = sim.id;
    Vm vm(code, {}, &world);
    CHECK(vm.run(dresser, 0x1000).outcome == Outcome::True);
    CHECK(sim.outfitChange && sim.outfitChange->category == 8 && !sim.outfitChange->sourceGuid);
    CHECK(sim.personData[0x08] == 8 && sim.personData[0x77] == 0 && sim.personData[0x78] == 0 && sim.wornOutfit == 8);
    sim.personData[0x77] = 5;
    CHECK(vm.run(dresser, 0x1005).outcome == Outcome::True);  // formal has no bottom
    CHECK(sim.personData[0x08] == 8 && sim.outfitChange->category == 8 && sim.personData[0x77] == 5);
    // Aged on the lot: its new age's lists are checked, which have a formal top and bottom.
    world.agedOutfitLists[kSimGuid] = {0x00080004, 0x00080010};
    CHECK(vm.run(dresser, 0x1005).outcome == Outcome::True && sim.personData[0x08] == 2 && sim.outfitChange->category == 2);
    CHECK(vm.run(dresser, 0x1000).outcome == Outcome::True && sim.personData[0x08] == 2);  // no pajamas any more
    world.agedOutfitLists.clear();
    sim.personData[0x08] = 8;
    sim.outfitChange->category = 8;
    sim.personData[0x77] = 5;
    dresser.thread.temps[2] = 4;
    CHECK(vm.run(dresser, 0x1001).outcome == Outcome::True);
    CHECK(sim.personData[0x77] == 0 && sim.personData[0x08] == 8 && sim.outfitChange->category == 8);
    dresser.thread.temps[0] = static_cast<std::int16_t>(0xB41B);
    dresser.thread.temps[1] = 0x6C22;
    CHECK(vm.run(dresser, 0x1002).outcome == Outcome::True && sim.outfitChange->category == 8);
    CHECK(vm.run(dresser, 0x1003).outcome == Outcome::Error);
    CHECK(vm.run(dresser, 0x1004).outcome == Outcome::Error);  // the dresser itself is no Sim
    bare.personData[0x77] = 5;
    dresser.thread.stackObjectId = bare.id;
    CHECK(vm.run(dresser, 0x1000).outcome == Outcome::True);
    CHECK(!bare.outfitChange && bare.personData[0x08] == 0 && bare.personData[0x77] == 5);
    CHECK(vm.run(dresser, 0x1006).outcome == Outcome::True && bare.personData[0x77] == 0 && !bare.outfitChange);
}

// Age makes me the stage in operand 0 at once, as the game's table gives it: person data 0x3A in
// years (young adults 19 with 0xAF set), the outfit source GUID cleared, what my slots hold put back
// into the same slots. Stages outside the table change nothing. Always true.
void ageSetsTheLifeStage() {
    auto age = [](std::uint8_t stage) {
        Instruction in;
        in.opcode = 0x0075;
        in.trueTarget = T;
        in.falseTarget = E;
        in.operands = {stage, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        return in;
    };
    MemoryCodeSource code;
    code.add(kSimGroup, 0x1000, bhav({age(0x0E)}));
    code.add(kSimGroup, 0x1001, bhav({age(0x03)}));
    code.add(kSimGroup, 0x1002, bhav({age(0x09)}));
    code.add(kSimGroup, 0x1003, bhav({age(0x04)}));
    code.add(kObjectGroup, 0x1003, bhav({age(0x04)}));
    ts2::sim::World world;
    auto& sim = world.create(kSimGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& cup = world.create(kObjectGroup, typed(kChairGuid));
    sim.slots.assign(2, 0);
    sim.slots[1] = cup.id;
    cup.data[2] = sim.id;
    cup.data[3] = 1;
    sim.personData[0x3A] = 16;
    sim.personData[0x77] = 5;
    sim.personData[0x78] = 6;
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    CHECK(sim.personData[0x3A] == 19 && sim.personData[0xAF] == 1 && sim.newAge == 0x40u);
    CHECK(sim.personData[0x77] == 0 && sim.personData[0x78] == 0);
    CHECK(sim.slots[1] == cup.id && cup.data[2] == sim.id && cup.data[3] == 1);
    CHECK(vm.run(sim, 0x1001).outcome == Outcome::True);
    CHECK(sim.personData[0x3A] == 16 && sim.personData[0xAF] == 0 && sim.newAge == 0x04u);
    sim.personData[0x77] = 5;
    CHECK(vm.run(sim, 0x1002).outcome == Outcome::True);
    CHECK(sim.personData[0x3A] == 16 && sim.personData[0x77] == 5);
    CHECK(vm.run(sim, 0x1003).outcome == Outcome::True && sim.personData[0x3A] == 51 && sim.newAge == 0x10u);
    CHECK(vm.run(cup, 0x1003).outcome == Outcome::Error);
    // The new age's data is built as Age runs, and the Sim gets a new body only when it was.
    std::vector<std::uint32_t> asked;
    bool builds = true;
    world.setAgeDataBuild([&](const ts2::sim::SimObject&, std::uint32_t age) -> std::optional<std::set<std::uint32_t>> {
        asked.push_back(age);
        return builds ? std::optional<std::set<std::uint32_t>>({0x00080004}) : std::nullopt;
    });
    sim.newAge.reset();
    CHECK(vm.run(sim, 0x1001).outcome == Outcome::True && sim.newAge == 0x04u);
    CHECK(asked == std::vector<std::uint32_t>{0x04} && world.agedOutfitLists[0x51515151] == std::set<std::uint32_t>{0x00080004});
    builds = false;
    sim.newAge.reset();
    CHECK(vm.run(sim, 0x1003).outcome == Outcome::True && !sim.newAge && sim.personData[0x3A] == 51);
}

// A Sim created during play is the neighbor of its GUID: it gets that neighbor's person data and
// its id in person data 0x1F before Init runs (Init reads them).
void createdSimsAreTheirNeighbor() {
    constexpr std::uint32_t kNpcGuid = 0x745B11D1;
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(kNpcGuid, ts2::sim::kPersonType));
    code.add(kObjectGroup, 0x1001, bhav({expr(ts2::sim::owner::kMyPersonData, 0x20, op::kAssign, ts2::sim::owner::kMyPersonData, 0x1F, T, E)}));
    code.addFunctions(kObjectGroup, {{0, 0x1001}});
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {644};
    hood->neighbors[644] = {kNpcGuid, std::vector<std::int16_t>(ts2::sim::kNeighborPersonDataCount, 0)};
    hood->neighbors[644].personData[0x3A] = 19;
    ts2::sim::World world;
    world.setNeighborhood(hood);
    Vm vm(code, {}, &world);
    ts2::sim::SimObject* npc = vm.create(kNpcGuid);
    CHECK(npc != nullptr && npc->personData[0x1F] == 644 && npc->personData[0x3A] == 19);
    CHECK(npc->personData[0x20] == 644);  // Init saw the id
}

// A neighbor saved as selectable (Selection Flags, person data 0x9E) starts with no Selection Flags
// when it is made on a lot, a guest and one of the lot's household alike.
void madeSimsStartWithoutSelectionFlags() {
    constexpr std::uint32_t kGuest = 0x0E0E0E0E, kResident = 0x0F0F0F0F, kFamily = 7;
    constexpr std::size_t kSelectionFlags = 0x9E;
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(kGuest, ts2::sim::kPersonType));
    code.addObjectType(kObjectGroup, typed(kResident, ts2::sim::kPersonType));
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->familyLots[kFamily] = 12;
    hood->familyMembers[kFamily] = {kResident};
    hood->neighborIds = {20, 21};
    hood->neighbors[20] = {kGuest, std::vector<std::int16_t>(ts2::sim::kNeighborPersonDataCount, 0)};
    hood->neighbors[21] = {kResident, std::vector<std::int16_t>(ts2::sim::kNeighborPersonDataCount, 0)};
    hood->neighbors[20].personData[kSelectionFlags] = 1;
    hood->neighbors[21].personData[kSelectionFlags] = 1;
    ts2::sim::World world;
    world.setNeighborhood(hood);
    world.setLotNumber(12);
    Vm vm(code, {}, &world);
    const ts2::sim::SimObject* guest = vm.create(kGuest);
    const ts2::sim::SimObject* resident = vm.create(kResident);
    CHECK(guest != nullptr && guest->personData[0x1F] == 20 && guest->personData[kSelectionFlags] == 0);
    CHECK(!ts2::sim::isSelectable(*guest));
    CHECK(resident != nullptr && resident->personData[0x1F] == 21 && resident->personData[kSelectionFlags] == 0);
}

// Generic Sims Call 0x4F on a Sim: person data comes from its neighbor again, but what only counts on
// a lot goes back to 0 and Person Type and Greet Status stay. The running interaction ends and the
// queue and the clothes stay. A Sim that walks stops as unsupported.
void aSimStartsOver() {
    constexpr std::uint32_t kGuid = 0x745B11D1;
    constexpr std::size_t kPersonType = 0x20, kGreetStatus = 0x22, kLifeStage = 0x3A, kFamily = 0x3D, kSelectionFlags = 0x9E,
                          kLinkedDeleted = 0x6E;
    MemoryCodeSource code;
    addGenericCallTree(code, 0x1000, 0x4F, {2, 0, 0, 0, 0});
    code.addObjectType(kObjectGroup, typed(0x51515152));
    code.addObjectType(kObjectGroup, typed(kGuid, ts2::sim::kPersonType));
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {20};
    hood->neighbors[20] = {kGuid, std::vector<std::int16_t>(ts2::sim::kNeighborPersonDataCount, 0)};
    hood->neighbors[20].personData[kLifeStage] = 19;
    hood->neighbors[20].personData[kSelectionFlags] = 1;
    ts2::sim::World world;
    world.setNeighborhood(hood);
    Vm vm(code, {}, &world);
    ts2::sim::SimObject& runner = world.create(kObjectGroup, typed(0x51515152));
    ts2::sim::SimObject* sim = vm.create(kGuid);
    CHECK(sim != nullptr && sim->id == 2);
    ts2::sim::SimObject& other = world.create(kObjectGroup, typed(0x51515153, ts2::sim::kPersonType));
    sim->attributes.assign(8, 5);
    sim->personData[kPersonType] = 2;
    sim->personData[kGreetStatus] = 1;
    sim->personData[kLifeStage] = 3;
    sim->personData[kFamily] = 7;
    sim->personData[kSelectionFlags] = 1;
    sim->wornOutfit = std::int16_t{4};
    ts2::sim::QueuedInteraction running;
    running.id = 1;
    running.linkId = 11;
    running.linkedId = 12;
    sim->running = running;
    ts2::sim::QueuedInteraction partner;
    partner.id = 1;
    partner.linkId = 12;
    partner.linkedId = 11;
    other.running = partner;
    ts2::sim::QueuedInteraction waiting;
    waiting.id = 2;
    sim->queue = {waiting};
    CHECK(vm.run(runner, 0x1000).outcome == Outcome::True);
    CHECK(sim->attributes == std::vector<std::int16_t>(8, 0));
    CHECK(sim->personData[0x1F] == 20 && sim->personData[kLifeStage] == 19 && sim->personData[kFamily] == 0);
    CHECK(sim->personData[kSelectionFlags] == 0 && sim->personData[kPersonType] == 2 && sim->personData[kGreetStatus] == 1);
    CHECK(sim->personData[0x2B] == 9900);
    CHECK(!sim->running && sim->queue.size() == 1 && sim->wornOutfit == 4);
    CHECK(other.personData[kLinkedDeleted] == 1);
    // A walk, a turn and the wait for a post-route tree end where the Sim is.
    sim->x = 5 << 16;
    sim->data[1] = 3;
    sim->turning = ts2::sim::Turning{};
    sim->walking = ts2::sim::Walking{};
    sim->postRoute = ts2::sim::PostRouteWait{};
    CHECK(vm.run(runner, 0x1000).outcome == Outcome::True);
    CHECK(!sim->turning && !sim->walking && !sim->postRoute && sim->x == 5 << 16 && sim->data[1] == 3);
}

// A Sim whose own code starts it over ends its walk too, once that code has let go of it.
void aWalkingSimStartsItselfOver() {
    constexpr std::uint32_t kGuid = 0x745B11D1;
    MemoryCodeSource code;
    addGenericCallTree(code, 0x1000, 0x4F, {1, 0, 0, 0, 0});
    code.addObjectType(kObjectGroup, typed(kGuid, ts2::sim::kPersonType));
    ts2::sim::World world;
    ts2::sim::SimObject& sim = world.create(kObjectGroup, typed(kGuid, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    for (const char* playing : {"walk", "wave"}) {
        sim.walking = ts2::sim::Walking{};
        ts2::sim::WalkSegment loop;
        loop.kind = ts2::sim::WalkSegment::Kind::Loop;
        loop.clips.clip.name = "walk";
        sim.walking->plan.segments = {loop};
        sim.animation = ts2::sim::PlayingAnimation{};
        sim.animation->name = playing;
        sim.animation->loops = true;
        CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
        CHECK(!sim.walking && sim.thread.routeEnd == ts2::sim::ThreadState::RouteEnd::None && sim.thread.frames.empty());
        CHECK(sim.animation.has_value() == (std::string_view(playing) == "wave"));
    }
}

// A Sim without a neighbor becomes a new one, an adult with the usual motive decay.
void aSimWithoutANeighborStartsOver() {
    constexpr std::uint32_t kGuid = 0x745B11D1;
    MemoryCodeSource code;
    addGenericCallTree(code, 0x1000, 0x4F, {1, 0, 0, 0, 0});
    code.addObjectType(kObjectGroup, typed(kGuid, ts2::sim::kPersonType));
    ts2::sim::World world;
    world.setNeighborhood(std::make_shared<ts2::sim::SavedNeighborhood>());
    ts2::sim::SimObject& sim = world.create(kObjectGroup, typed(kGuid, ts2::sim::kPersonType));
    ts2::sim::SimObject& runner = world.create(kObjectGroup, typed(kGuid, ts2::sim::kPersonType));
    sim.personData[0x58] = 6;
    Vm vm(code, {}, &world);
    CHECK(vm.run(runner, 0x1000).outcome == Outcome::True);
    const std::int16_t id = world.neighborIdWithGuid(kGuid);
    CHECK(id != 0 && sim.personData[0x1F] == id && sim.personData[0x3A] == 19);
    CHECK(sim.personData[0x5D] == -400 && sim.personData[0x6A] == -30 && sim.personData[0x58] == 6);
}

// A Sim whose own code makes it forget the object it uses is reset under that code (Generic Sims Call
// 0x0D). It goes straight on in its new Main and its walk is gone.
void aSimIsResetByItsOwnCode() {
    using namespace ts2::sim;
    constexpr std::uint32_t kGuid = 0x745B11D1;
    MemoryCodeSource code;
    Instruction forget = primitiveCall(0x0001, 1, F);
    forget.operands[0] = 0x0D;
    code.add(kObjectGroup, 0x1000, bhav({forget, expr(owner::kGlobal, 0x21, op::kAdd, owner::kLiteral, 1, T, F)}));
    code.add(kObjectGroup, 0x1002, bhav({expr(owner::kGlobal, 0x20, op::kAdd, owner::kLiteral, 1, 1, F),
                                         expr(owner::kParam, 0, op::kAssign, owner::kLiteral, 5, 2, F), primitiveCall(0x0000, T, F)}));
    std::vector<ts2::objf::Function> functions(0x30);
    functions[1].action = 0x1002;
    code.addFunctions(kObjectGroup, functions);
    code.addObjectType(kObjectGroup, typed(kGuid, kPersonType));
    World world;
    SimObject& sim = world.create(kObjectGroup, typed(kGuid, kPersonType));
    SimObject& lamp = world.create(kLampGroup, typed(kLampGuid));
    Vm vm(code, {}, &world);
    const ObjectType* type = code.objectType(kGuid);
    vm.resetSim = [&](SimObject& who) {
        vm.dropFrames(who);
        if (vm.isRunning(who)) {
            who.thread.routeEnd = ThreadState::RouteEnd::AtOnce;
        }
        resetSim(world, who, *type, code, vm.rng);
    };
    sim.personData[0x50] = lamp.id;
    sim.walking = Walking{};
    sim.queue.resize(2);
    sim.thread.stackObjectId = lamp.id;
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::Sleeping);
    CHECK(vm.globals[0x20] == 1 && vm.globals[0x21] == 0 && !sim.failedRun);
    CHECK(sim.thread.frames.size() == 1 && sim.thread.frames[0].instance == 0x1002);
    CHECK(!sim.walking && !sim.walkTail && sim.queue.empty() && sim.personData[0x50] == 0);

    // From a tree run at once, the new Main may not wait there, so the Sim is left with an error.
    sim.personData[0x50] = lamp.id;
    CHECK(vm.runOnObjectNow(sim, kObjectGroup, 0x1000, lamp.id, {}).outcome == Outcome::False);
    CHECK(vm.globals[0x20] == 2 && vm.globals[0x21] == 0 && sim.failedRun);
}

void aSimStartedOverAsItsInteractionEndsRunsItsNewMainOnce() {
    using namespace ts2::sim;
    constexpr std::uint32_t kGuid = 0x745B11D1, kOtherGuid = 0x745B11D2;
    MemoryCodeSource code;
    World world;
    world.setNeighborhood(std::make_shared<SavedNeighborhood>());
    SimObject& sim = world.create(kObjectGroup, typed(kGuid, kPersonType));
    SimObject& other = world.create(kObjectGroup, typed(kOtherGuid, kPersonType));
    SimObject& lamp = world.create(kLampGroup, typed(kLampGuid));
    Instruction startOver = primitiveCall(0x0001, T, F);
    startOver.operands[0] = 0x4F;
    code.add(kLampGroup, 0x1003, bhav({expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, static_cast<std::uint16_t>(sim.id), 1, E), startOver}));
    std::vector<ts2::objf::Function> skips(0x30);
    skips[4].action = 0x1003;
    code.addFunctions(kLampGroup, skips);
    code.addObjectType(kLampGroup, typed(kLampGuid));
    code.add(kObjectGroup, 0x1000, bhav({sleepFor(0, T)}, 1));
    code.add(kObjectGroup, 0x1002, bhav({expr(owner::kGlobal, 0x20, op::kAdd, owner::kLiteral, 1, 1, F),
                                         expr(owner::kParam, 0, op::kAssign, owner::kLiteral, 5, 2, F), sleepFor(0, T)}));
    std::vector<ts2::objf::Function> functions(0x30);
    functions[1].action = 0x1002;
    code.addFunctions(kObjectGroup, functions);
    code.addObjectType(kObjectGroup, typed(kGuid, kPersonType));

    Vm vm(code, {}, &world);
    const std::array<std::int16_t, 1> ticks{5};
    CHECK(vm.run(sim, kObjectGroup, 0x1000, ticks).outcome == Outcome::Sleeping);
    QueuedInteraction running, waiting;
    running.id = 1;
    waiting.id = 2;
    running.object = waiting.object = lamp.id;
    running.linkId = waiting.linkedId = 5;
    running.linkedId = waiting.linkId = 6;
    sim.running = running;
    sim.thread.frames[0].runsInteraction = true;
    sim.thread.frames[0].interactionId = 1;
    other.queue.push_back(waiting);
    CHECK(vm.resume(sim).outcome == Outcome::Sleeping);
    CHECK(vm.globals[0x20] == 1 && other.queue.empty() && !sim.running && !sim.failedRun);
    CHECK(sim.thread.frames.size() == 1 && sim.thread.frames[0].instance == 0x1002 && sim.thread.frames[0].pc == 2);
}

// An object a Sim was using is reset only once the tree run at once for the object has returned.
void aResetWaitsForATreeRunAtOnce() {
    using namespace ts2::sim;
    MemoryCodeSource code;
    Instruction forget = primitiveCall(0x0001, 1, F);
    forget.operands[0] = 0x0D;
    code.add(kLampGroup, 0x1000, bhav({forget, expr(owner::kGlobal, 0x21, op::kAdd, owner::kLiteral, 1, T, F)}));
    World world;
    SimObject& lamp = world.create(kLampGroup, typed(kLampGuid));
    SimObject& sim = world.create(kObjectGroup, typed(0x51515151, kPersonType));
    Vm vm(code, {}, &world);
    std::vector<std::pair<std::int16_t, std::int16_t>> resets;  // who, and the global as it was reset
    vm.resetSim = [&](SimObject& who) {
        resets.emplace_back(who.id, vm.globals[0x21]);
        if (who.id == sim.id) {
            CHECK(vm.inNestedRun(lamp));
            lamp.thread.resetWaits = true;
        }
    };
    sim.personData[0x50] = lamp.id;
    CHECK(vm.runOnObjectNow(lamp, kLampGroup, 0x1000, lamp.id, {}).outcome == Outcome::True);
    CHECK((resets == std::vector<std::pair<std::int16_t, std::int16_t>>{{sim.id, std::int16_t{0}}, {lamp.id, std::int16_t{1}}}));
    CHECK(!lamp.thread.resetWaits);
}

// An object a Sim reaches for as it starts over changes hands when the reach clip gets there, unless
// Animate Stop ends the clip or the object is gone first.
void aReachOutlastsAStartOver() {
    using namespace ts2::sim;
    MemoryCodeSource code;
    addGenericCallTree(code, 0x1000, 0x4F, {1, 0, 0, 0, 0});
    Instruction stop = primitiveCall(0x006C, T, F);
    stop.operands[2] = 0x40;
    stop.operands[3] = owner::kStackObjectId;
    stop.operands[7] = 3;
    code.add(kObjectGroup, 0x1001, bhav({stop}));
    code.addObjectType(kObjectGroup, typed(0x51515151, kPersonType));
    code.addObjectType(kLampGroup, typed(kLampGuid));
    World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, kPersonType), 2);
    auto& runner = world.create(kObjectGroup, typed(0x51515152), 2);
    auto& cup = world.create(kLampGroup, typed(kLampGuid));
    Vm vm(code, {}, &world);
    const auto startOverMidReach = [&] {
        Reaching reach;
        reach.object = cup.id;
        reach.clip = "a2o-floor-get";
        reach.transferMs = world.clockMs() + 400;
        reach.endMs = world.clockMs() + 1000;
        sim.reaching = reach;
        CHECK(vm.run(runner, 0x1000).outcome == Outcome::True && !sim.reaching && sim.leftReaches.size() == 1);
    };
    startOverMidReach();
    CHECK(vm.finishLeftReaches(sim).outcome == Outcome::True && sim.slots[0] == 0);
    runner.thread.stackObjectId = sim.id;
    CHECK(vm.run(runner, 0x1001).outcome == Outcome::True && sim.leftReaches.empty());

    startOverMidReach();
    static_cast<void>(forgetObject(sim, cup.id));
    world.advanceClock(450);
    CHECK(vm.finishLeftReaches(sim).outcome == Outcome::True && sim.leftReaches.empty() && sim.slots[0] == 0);

    startOverMidReach();
    world.advanceClock(450);
    CHECK(vm.finishLeftReaches(sim).outcome == Outcome::True && sim.slots[0] == cup.id && cup.data[2] == sim.id);
    world.advanceClock(600);
    CHECK(vm.finishLeftReaches(sim).outcome == Outcome::True && sim.leftReaches.empty());
}

void aReachTellsItsContainerEveryEvent() {
    using namespace ts2::sim;
    MemoryCodeSource code;
    Behavior told = bhav({expr(owner::kStackObjectData, 0x31, op::kAssign, owner::kParam, 0, 1, F),
                          expr(owner::kStackObjectData, 0x32, op::kAssign, owner::kParam, 2, T, F)}, 5);
    told.name = "CT - Reach - Events";
    code.add(kObjectGroup, 0x1002, std::move(told));
    code.addObjectType(kLampGroup, typed(kLampGuid));
    World world;
    world.setAnimationEvents([](const std::string&) -> const std::vector<AnimationEvent>& {
        static const std::vector<AnimationEvent> events{{100, 101, {}}, {200, 0, "step"}, {400, 0, {}}, {700, 102, {}}};
        return events;
    });
    auto& sim = world.create(kObjectGroup, typed(0x51515151, kPersonType), 2);
    auto& counter = world.create(kObjectGroup, typed(kFridgeGuid));
    auto& cup = world.create(kLampGroup, typed(kLampGuid));
    Vm vm(code, {}, &world);
    Reaching reach;
    reach.object = cup.id;
    reach.source = counter.id;
    reach.clip = "c2o-counter-get";
    reach.startMs = world.clockMs();
    reach.transferMs = reach.startMs + 400;
    reach.endMs = reach.startMs + 1000;
    sim.leftReaches.push_back(reach);
    const auto at = [&](double ms) {
        world.advanceClock(ms);
        return vm.finishLeftReaches(sim).outcome == Outcome::True;
    };
    counter.data[0x31] = -1;
    CHECK(at(50) && counter.data[0x31] == -1);
    CHECK(at(100) && counter.data[0x31] == 101 && counter.data[0x32] == 10 && sim.slots[0] == 0);
    counter.data[0x31] = -1;
    CHECK(at(100) && counter.data[0x31] == -1);
    CHECK(at(200) && counter.data[0x31] == 0 && counter.data[0x32] == 40 && sim.slots[0] == cup.id);
    CHECK(at(300) && counter.data[0x31] == 102 && sim.leftReaches.size() == 1);
    CHECK(at(300) && sim.leftReaches.empty());
}

void aReachTreeThatWaitsResetsTheSim() {
    using namespace ts2::sim;
    MemoryCodeSource code;
    Behavior waits = bhav({expr(owner::kMyData, 0x31, op::kAssign, owner::kLiteral, 1, 1, F), call(0x0000, T, F)});
    waits.name = "CT - Reach - Events";
    code.add(kObjectGroup, 0x1002, std::move(waits));
    World world;
    world.setAnimationEvents([](const std::string&) -> const std::vector<AnimationEvent>& {
        static const std::vector<AnimationEvent> events{{100, 101, {}}, {200, 103, {}}};
        return events;
    });
    auto& sim = world.create(kObjectGroup, typed(0x51515151, kPersonType), 2);
    auto& counter = world.create(kObjectGroup, typed(kFridgeGuid));
    Vm vm(code, {}, &world);
    Reaching reach;
    reach.source = counter.id;
    reach.clip = "c2o-counter-get";
    reach.startMs = world.clockMs();
    reach.transferMs = reach.startMs + 400;
    reach.endMs = reach.startMs + 1000;
    sim.leftReaches.push_back(reach);
    world.advanceClock(50);
    CHECK(vm.finishLeftReaches(sim).outcome == Outcome::True && !sim.failedRun);
    world.advanceClock(100);
    static_cast<void>(vm.finishLeftReaches(sim));
    CHECK(sim.data[0x31] == 1 && sim.failedRun && sim.failedRun->why == kCheckTreeBlocked && sim.failedRun->instance == 0x1002);
}

// With flag 0x02, A and B are neighbor ids and the variables are A's saved list towards B.
void relationshipWithNeighborIdsUsesTheNeighborhood() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({
        relationship(2, 0x02, owner::kLiteral, 1, owner::kLiteral, 9, owner::kTemp, 0, T, F),
    }));
    code.add(kObjectGroup, 0x1001, bhav({
        relationship(0, 0x06, owner::kLiteral, 9, owner::kLiteral, 1, owner::kLiteral, 55, 1, F),
        relationship(0, 0x02, owner::kLiteral, 9, owner::kLiteral, 1, owner::kTemp, 1, T, F),
    }));
    code.add(kObjectGroup, 0x1002, bhav({
        relationship(0, 0x02, owner::kLiteral, 1, owner::kLiteral, 4, owner::kTemp, 0, T, F),
    }));
    ts2::sim::World world;
    auto& a = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    CHECK(vm.run(a, 0x1000).outcome == Outcome::Unsupported);

    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {1, 9};
    hood->relationships[{std::int16_t{1}, std::int16_t{9}}] = {10, 0, 42, 49152};
    world.setNeighborhood(hood);
    CHECK(vm.run(a, 0x1000).outcome == Outcome::True);
    CHECK(a.thread.temps[0] == 42);
    // The saved values are 32-bit. The primitive moves their low 16 bits and writes sign-extended.
    code.add(kObjectGroup, 0x1003, bhav({
        relationship(3, 0x02, owner::kLiteral, 1, owner::kLiteral, 9, owner::kTemp, 2, 1, F),
        relationship(2, 0x06, owner::kLiteral, 1, owner::kLiteral, 9, owner::kLiteral, 0xFFFB, T, F),  // -5
    }));
    CHECK(vm.run(a, 0x1003).outcome == Outcome::True && a.thread.temps[2] == -16384);
    CHECK((*world.neighborRelationshipValues(1, 9))[2] == -5 && (*world.neighborRelationshipValues(1, 9))[3] == 49152);
    CHECK(vm.run(a, 0x1001).outcome == Outcome::True);  // 9 -> 1 had no list: it grows
    CHECK(a.thread.temps[1] == 55);
    CHECK(hood->relationships.size() == 1);              // the saved neighborhood is not changed
    const RunResult missing = vm.run(a, 0x1002);
    CHECK(missing.outcome == Outcome::Error && missing.reason == "neighbor not found");
}

// Between two Sims given by object ids, the variables are their neighbors' lists (found by GUID),
// as with neighbor ids. A Sim that is no neighbor is an error, and without a neighborhood it is
// unsupported.
void relationshipBetweenSimsUsesTheirNeighbors() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({
        relationship(0, 0x01, owner::kLiteral, 1, owner::kLiteral, 2, owner::kTemp, 0, 1, F),
        relationship(0, 0x04, owner::kLiteral, 2, owner::kLiteral, 1, owner::kLiteral, 33, T, F),
    }));
    code.add(kObjectGroup, 0x1001, bhav({
        relationship(0, 0x01, owner::kLiteral, 1, owner::kLiteral, 3, owner::kTemp, 0, T, F),
    }));
    ts2::sim::World world;
    auto& a = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    world.create(kObjectGroup, typed(0x52525252, ts2::sim::kPersonType));
    world.create(kObjectGroup, typed(0x53535353, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    CHECK(vm.run(a, 0x1000).outcome == Outcome::Unsupported);

    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {104, 102};
    hood->neighbors[104] = ts2::sim::SavedNeighbor{0x51515151, {}};
    hood->neighbors[102] = ts2::sim::SavedNeighbor{0x52525252, {}};
    hood->relationships[{std::int16_t{104}, std::int16_t{102}}] = {48, 0, 20};
    world.setNeighborhood(hood);
    CHECK(vm.run(a, 0x1000).outcome == Outcome::True);
    CHECK(a.thread.temps[0] == 48);
    CHECK(world.neighborRelationshipValue(102, 104, 0) == 33);
    CHECK(world.relationship(1, 2).empty() && world.relationship(2, 1).empty());
    const RunResult noNeighbor = vm.run(a, 0x1001);
    CHECK(noNeighbor.outcome == Outcome::Error && noNeighbor.reason == "Sim has no neighbor");
}

// Owner 0x26 "neighbor's object definition": a field of the object type of the neighbor in the
// stack object.
void neighborObjectDefinitionReads() {
    constexpr std::uint32_t kNeighborGuid = 0x0A000101;
    MemoryCodeSource code;
    auto definition = typed(kNeighborGuid, ts2::sim::kPersonType);
    definition.fields[0x2F] = 42;
    code.addObjectType(kObjectGroup, definition);
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kStackObjectId, 0, op::kAssign, owner::kLiteral, 14, 1, E),
        expr(owner::kTemp, 0, op::kAssign, ts2::sim::owner::kNeighborObjectDefinition, 0x2F, T, E),
    }));
    code.add(kObjectGroup, 0x1001, bhav({
        expr(owner::kStackObjectId, 0, op::kAssign, owner::kLiteral, 14, 1, E),
        expr(owner::kTemp, 0, op::kAssign, ts2::sim::owner::kNeighborObjectDefinition, 500, T, E),
    }));
    ts2::sim::World world;
    auto& a = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {14};
    hood->neighbors[14].guid = kNeighborGuid;
    world.setNeighborhood(hood);
    Vm vm(code, {}, &world);
    CHECK(vm.run(a, 0x1000).outcome == Outcome::True && a.thread.temps[0] == 42);
    const RunResult bad = vm.run(a, 0x1001);
    CHECK(bad.outcome == Outcome::Error && bad.reason == "index into object definition out of range");
}

// Get Distance To: from the object in temp 1 to the stack object, in tiles or hundredths. A level
// counts as 10 tiles.
void getDistanceToMeasuresInTiles() {
    auto distance = [](bool hundredths) {
        Instruction in;
        in.opcode = 0x000B;
        in.trueTarget = T;
        in.falseTarget = E;
        in.operands[0] = 0;  // into temp 0
        in.operands[2] = 0x01;
        in.operands[3] = owner::kTemp;
        in.operands[4] = 1;
        in.operands[6] = hundredths ? 0x02 : 0x00;
        return in;
    };
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({distance(false)}));
    code.add(kObjectGroup, 0x1001, bhav({distance(true)}));
    SmallWorld w;
    auto place = [&](std::int16_t id, float x, float y, std::int32_t level) {
        auto* o = w.world.find(id);
        o->x = static_cast<std::int32_t>(x * 65536);
        o->y = static_cast<std::int32_t>(y * 65536);
        o->level = level;
    };
    place(2, 10.5f, 10.5f, 1);
    place(3, 13.5f, 14.5f, 1);
    place(4, 10.5f, 10.5f, 2);
    Vm vm(code, {}, &w.world);
    auto measure = [&](std::uint16_t tree, std::int16_t to) {
        w.controller->thread.stackObjectId = to;
        w.controller->thread.temps[1] = 2;
        CHECK(vm.run(*w.controller, tree).outcome == Outcome::True);
        return w.controller->thread.temps[0];
    };
    CHECK(measure(0x1000, 3) == 5);
    CHECK(measure(0x1001, 3) == 500);
    CHECK(measure(0x1000, 4) == 10);
}

Instruction changeLight(std::uint8_t flags, std::int16_t object, std::uint8_t percent, std::uint8_t light) {
    Instruction in = primitiveCall(0x006F, T, F);
    in.operands[1] = flags;
    in.operands[2] = owner::kLiteral;
    in.operands[3] = static_cast<std::uint8_t>(object);
    in.operands[4] = static_cast<std::uint8_t>(object >> 8);
    in.operands[7] = percent;
    in.operands[8] = light;
    return in;
}

void primitivesStillFindAnObjectDeletedThisTick() {
    const auto outcomeOf = [](std::uint16_t opcode, std::initializer_list<std::pair<int, int>> operands) {
        Instruction in = primitiveCall(opcode, T, F);
        for (const auto& [at, value] : operands) {
            in.operands[static_cast<std::size_t>(at)] = static_cast<std::uint8_t>(value);
        }
        MemoryCodeSource code;
        code.add(kObjectGroup, 0x1000, bhav({in}));
        SmallWorld w;
        w.controller->thread.stackObjectId = 3;
        Vm vm(code, {}, &w.world);
        w.world.remove(*w.world.find(3));
        return vm.run(*w.controller, 0x1000).outcome;
    };
    constexpr std::uint16_t kGetDistanceTo = 0x000B, kGetDirectionTo = 0x000C, kTestObjectType = 0x0020, kNotifyOutOfIdle = 0x0031,
                            kSnapInto = 0x0071;
    constexpr auto kGuidByte = [](int at) { return static_cast<int>(kChairGuid >> (8 * at) & 0xFF); };
    CHECK(outcomeOf(kGetDistanceTo, {{2, 1}, {3, owner::kLiteral}, {4, 2}}) == Outcome::True);
    CHECK(outcomeOf(kGetDirectionTo, {{2, owner::kTemp}, {4, 1}, {5, owner::kLiteral}, {6, 2}}) == Outcome::True);
    CHECK(outcomeOf(kTestObjectType, {{0, kGuidByte(0)}, {1, kGuidByte(1)}, {2, kGuidByte(2)}, {3, kGuidByte(3)}, {4, 3}, {6, owner::kLiteral}}) ==
          Outcome::True);
    CHECK(outcomeOf(kNotifyOutOfIdle, {}) == Outcome::True);
    CHECK(outcomeOf(kSnapInto, {{0, owner::kLiteral}, {1, 3}, {3, owner::kLiteral}, {4, 2}}) == Outcome::Error);
}

void changeLightSetsLightStrength() {
    auto run = [](const Instruction& in, std::int16_t temp0, Outcome& outcome) {
        MemoryCodeSource code;
        code.add(kObjectGroup, 0x1000, bhav({in}));
        SmallWorld w;
        w.controller->thread.temps[0] = temp0;
        Vm vm(code, {}, &w.world);
        outcome = vm.run(*w.controller, 0x1000).outcome;
        return w.world.find(3) ? w.world.find(3)->lightStrength : -1.0f;
    };
    Outcome outcome{};
    CHECK(run(changeLight(0, 3, 40, 0xFF), 0, outcome) == static_cast<float>(40 * 0.01) && outcome == Outcome::True);
    CHECK(run(changeLight(0, 3, 150, 0xFF), 0, outcome) == 0.5f);        // out of range: half
    CHECK(run(changeLight(0x02, 3, 0, 0xFF), 75, outcome) == 0.75f);     // from Temp 0
    CHECK(run(changeLight(0x02, 3, 0, 0xFF), -3, outcome) == 0.5f);
    run(changeLight(0, 3, 40, 0), 0, outcome);                            // a named light with no name table
    CHECK(outcome == Outcome::Error);
    run(changeLight(0, 99, 40, 0xFF), 0, outcome);                        // no such object
    CHECK(outcome == Outcome::Error);
    // A named light is looked up in the stack object's table, as a Sim lighting a cake's candles
    // reads the cake's.
    MemoryCodeSource code;
    constexpr std::uint32_t kCakeGroup = 0x7F0000AA;
    code.add(kObjectGroup, 0x1000, bhav({changeLight(0, 3, 40, 0)}));
    code.addStrings(kCakeGroup, 0x8E, {"candle"});
    SmallWorld w;
    auto& cake = w.world.create(kCakeGroup, typed(kChairGuid));
    w.controller->thread.stackObjectId = cake.id;
    Vm vm(code, {}, &w.world);
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True && w.world.find(3)->lightStrength == static_cast<float>(40 * 0.01));
    // An object removed this tick still takes it.
    ts2::sim::SimObject& taken = *w.world.find(3);
    taken.lightStrength = 1;
    w.world.remove(taken);
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True && taken.lightStrength == static_cast<float>(40 * 0.01));
}

Instruction changeMaterial(std::uint16_t material, std::uint8_t flags, std::uint16_t meshGroup, std::int16_t object,
                           std::int16_t source = 0) {
    Instruction in = primitiveCall(0x006D, T, F);
    in.operands[0] = static_cast<std::uint8_t>(material);
    in.operands[1] = static_cast<std::uint8_t>(material >> 8);
    in.operands[2] = flags;
    in.operands[3] = static_cast<std::uint8_t>(meshGroup);
    in.operands[4] = static_cast<std::uint8_t>(meshGroup >> 8);
    in.operands[5] = owner::kLiteral;
    in.operands[6] = static_cast<std::uint8_t>(object);
    in.operands[7] = static_cast<std::uint8_t>(object >> 8);
    in.operands[8] = owner::kLiteral;
    in.operands[9] = static_cast<std::uint8_t>(source);
    in.operands[10] = static_cast<std::uint8_t>(source >> 8);
    return in;
}

void changeMaterialNamesAMaterialForAMeshGroup() {
    MemoryCodeSource code;
    code.addStrings(kObjectGroup, 0x88, {"wood", "metal"});
    code.addStrings(kObjectGroup, 0x87, {"frame", ""});
    code.addStrings(kSemiGroup, 0x88, {"semi"});
    code.addStrings(ts2::sim::kGlobalGroup, 0x87, {"globalgroup"});
    const std::uint32_t otherGroup = 0x7F000099;
    code.addStrings(otherGroup, 0x88, {"other"});
    SmallWorld w;
    auto& source = w.world.create(otherGroup, typed(kChairGuid));
    auto run = [&](const Instruction& in, std::int16_t temp0 = 0, std::int16_t temp1 = 0) {
        code.add(kObjectGroup, 0x1000, bhav({in}));
        w.controller->thread.temps[0] = temp0;
        w.controller->thread.temps[1] = temp1;
        Vm vm(code, {}, &w.world);
        return vm.run(*w.controller, 0x1000).outcome;
    };
    using Change = ts2::sim::MaterialChange;
    const auto& changes = w.world.find(3)->materialChanges;
    CHECK(run(changeMaterial(1, 0, 0, 3)) == Outcome::True);
    CHECK((changes == std::vector<Change>{{"frame", "metal"}}));
    const auto version = w.world.find(3)->materialVersion;
    CHECK(run(changeMaterial(1, 0, 0, 3)) == Outcome::True);                // the same again: no change
    CHECK(w.world.find(3)->materialVersion == version);
    CHECK(run(changeMaterial(0, 0x10, 0, 3), 0) == Outcome::True);          // material from temp 0
    CHECK((changes == std::vector<Change>{{"frame", "wood"}}));
    CHECK(run(changeMaterial(0, 0x04 | 0x40, 0, 3)) == Outcome::True);      // semi-global material, global group
    CHECK((changes == std::vector<Change>{{"frame", "wood"}, {"globalgroup", "semi"}}));
    CHECK(run(changeMaterial(0, 0x20, 0, 3), 0, -1) == Outcome::True);      // group -1 from temp 1: whole model
    CHECK((changes == std::vector<Change>{{"", "wood"}}));
    CHECK(run(changeMaterial(1, 0, 1, 3)) == Outcome::True);                // an empty group name: whole model
    CHECK((changes == std::vector<Change>{{"", "metal"}}));
    CHECK(run(changeMaterial(0, 0x08, 0xFFFF, 3, source.id)) == Outcome::True);  // the source's table
    CHECK((changes == std::vector<Change>{{"", "other"}}));

    CHECK(run(changeMaterial(5, 0, 0, 3)) == Outcome::Error);               // no such material
    CHECK(run(changeMaterial(0, 0x04, 0, 3, source.id)) == Outcome::True);
    CHECK((changes == std::vector<Change>{{"", "other"}, {"frame", "semi"}}));
    CHECK(run(changeMaterial(0, 0x08 | 0x04, 0, 3, source.id)) == Outcome::Error);  // no semi-global table
    CHECK(run(changeMaterial(0, 0, 0, 99)) == Outcome::Error);              // no such target
    CHECK(run(changeMaterial(0, 0x08, 0, 3, 99)) == Outcome::Error);        // no such source
    Instruction snapshot = changeMaterial(0, 0, 0, 3);
    snapshot.operands[13] = 0x40;
    CHECK(run(snapshot) == Outcome::Unsupported);
    w.world.find(3)->materialNames = {"", "", "metal_recolor"};             // the target's recolor first
    CHECK(run(changeMaterial(1, 0, 0, 3)) == Outcome::True);
    CHECK((changes == std::vector<Change>{{"", "other"}, {"frame", "metal_recolor"}}));
    CHECK(run(changeMaterial(1, 0x02, 0, 3)) == Outcome::Error);               // not for the global table
    source.materialNames = {"", "source_recolor"};
    CHECK(run(changeMaterial(0, 0x08, 0, 3, source.id)) == Outcome::True);  // the source's with flag 0x08
    CHECK((changes == std::vector<Change>{{"", "other"}, {"frame", "source_recolor"}}));
    w.world.find(3)->materialNames.clear();
    Instruction channel = changeMaterial(1, 0, 0, 3);
    channel.operands[13] = 0x01;                                            // a TV channel: still its material
    CHECK(run(channel) == Outcome::True);
    CHECK((changes == std::vector<Change>{{"", "other"}, {"frame", "metal"}}));
}

// The Chinese Riddle Lantern's material names (string table 0x88) and its turquoise recolour, as the
// game ships them. The lit and unlit outer shades land on their own rows.
const std::vector<std::string> kLanternRows{
    "lightingceilingcentralasian_bulb_lit",
    "lightingceilingcentralasian_bulb_unlit",
    "",
    "lightingceilingcentralasian_insideshade_blue_lit",
    "lightingceilingcentralasian_insideshade_blue_unlit",
    "",
    "lightingceilingcentralasian_outsideshade_blue_lit",
    "lightingceilingcentralasian_outsideshade_blue_unlit",
};

void aRecolourMaterialFindsItsRow() {
    using ts2::sim::recolourRow;
    const std::string model = "lightingceilingcentralasian_cres";
    CHECK(recolourRow(kLanternRows, model, "outsideshade", "lightingceilingcentralasian_outsideshade_turq_lit") == 6u);
    CHECK(recolourRow(kLanternRows, model, "outsideshade", "lightingceilingcentralasian_outsideshade_turq_unlit") == 7u);
    CHECK(recolourRow(kLanternRows, model, "insideshade", "lightingceilingcentralasian_insideshade_turq_unlit") == 4u);
    // Without a state ending the last row of the subset wins.
    CHECK(recolourRow(kLanternRows, model, "insideshade", "lightingceilingcentralasian_insideshade_turq") == 4u);
    CHECK(!recolourRow(kLanternRows, model, "frame", "lightingceilingcentralasian_frame_turq_lit"));
    CHECK(!recolourRow(kLanternRows, "lampother_cres", "outsideshade", "lampother_outsideshade_turq_lit"));
}

void aMaterialSetsItsLinkedGroups() {
    SmallWorld w;
    ts2::sim::SimObject& lamp = *w.world.find(3);
    w.world.setLinkedGroups([](const ts2::sim::SimObject&, const std::string& group) {
        std::vector<ts2::sim::World::LinkedGroup> out;
        if (group == "shade") {
            out = {{"frame", "lamp_frame_white_lit"}, {"frameinside", "lamp_NULL"}};
        }
        return out;
    });
    const auto shown = [&](const std::string& group) {
        for (const auto& c : lamp.materialChanges) {
            if (c.group == group) {
                return c.material;
            }
        }
        return std::string();
    };
    ts2::sim::putMaterial(w.world, lamp, {"shade", "lamp_shade_red_unlit"}, true);
    CHECK(shown("shade") == "lamp_shade_red_unlit");
    CHECK(shown("frame") == "lamp_frame_red_unlit");
    CHECK(shown("frameinside") == "lamp_frameinside_red_unlit");
    ts2::sim::putMaterial(w.world, lamp, {"shade", "lamp_shade_red_unlit_extra"}, true);
    CHECK(shown("frame") == "lamp_frame_red_unlit");
    ts2::sim::putMaterial(w.world, lamp, {"shade", "lamp_red"}, true);
    CHECK(shown("frame") == "lamp_frame_red");
    lamp.materialChanges.clear();
    ts2::sim::putMaterial(w.world, lamp, {"shade", "lamp_shade_white_lit"}, false);
    CHECK(shown("frame") == "lamp_frame_white_lit");
    CHECK(shown("frameinside").empty());
    const auto version = lamp.materialVersion;
    ts2::sim::putMaterial(w.world, lamp, {"shade", "lamp_shade_white_lit"}, false);
    CHECK(lamp.materialVersion == version);
    lamp.materialChanges.clear();
    ts2::sim::putMaterial(w.world, lamp, {"shade", "lamp"}, true);
    CHECK(lamp.materialChanges.size() == 1);
}

// A lot's chosen recolour fills the object's material names for every state of its family, so the
// lamp's unlit shade keeps the colour, as the game does. Other families are left out.
void chosenRecoloursFillTheMaterialNames() {
    MemoryCodeSource code;
    code.addStrings(kObjectGroup, 0x88, kLanternRows);
    SmallWorld w;
    ts2::sim::SimObject& lamp = *w.world.find(3);
    lamp.group = kObjectGroup;
    lamp.materialNames = {"", "", "", "", "", "", "", "lightingceilingcentralasian_outsideshade_turq_lit"};
    ts2::content::RecolourCatalog catalog;
    const std::string model = "lightingceilingcentralasian_cres";
    catalog.add({model, "outsideshade", "lightingceilingcentralasian_outsideshade_turq_lit", "9ffd"});
    catalog.add({model, "outsideshade", "lightingceilingcentralasian_outsideshade_turq_unlit", "9ffd"});
    catalog.add({model, "insideshade", "lightingceilingcentralasian_insideshade_turq_unlit", "2bb6"});
    ts2::content::Lot lot;
    ts2::content::LotObject saved;
    saved.id = 3;
    saved.state.tail.emplace();
    saved.state.tail->materials.push_back({model, "outsideshade", "lightingceilingcentralasian_outsideshade_turq_unlit"});
    lot.objects.push_back(saved);
    ts2::sim::applyChosenRecolours(lot, code, w.world, catalog);
    CHECK(lamp.materialNames.size() == 9);
    CHECK(lamp.materialNames.size() == 9 && lamp.materialNames[7] == "lightingceilingcentralasian_outsideshade_turq_lit" &&
          lamp.materialNames[8] == "lightingceilingcentralasian_outsideshade_turq_unlit" && lamp.materialNames[5].empty());
    // The save keeps the names as loaded, as the game's saves of this lot do.
    CHECK(lamp.savedMaterialNames && lamp.savedMaterialNames->size() == 8 &&
          (*lamp.savedMaterialNames)[7] == "lightingceilingcentralasian_outsideshade_turq_lit");
}

// The Design tool's strips come from each design subset's materials mesh when its geometry node
// names one, as an archway takes its door's recolours, else from the object's own model.
void designStripsComeFromTheMaterialsMesh() {
    ts2::content::RecolourCatalog catalog;
    catalog.add({"doorwalnut_cres", "wood", "doorwalnut_wood_walnut", "a", 2, 0, true});
    catalog.add({"doorwalnut_cres", "wood", "doorwalnut_wood_blue", "b", 1, 0, false});
    catalog.add({"doorwalnut_cres", "glass", "doorwalnut_glass_clear", "c", 3, 0, false});
    catalog.add({"lamp_cres", "shade", "lamp_shade_red", "d", 4, 0, true, 0x1234});
    catalog.add({"lampshade_cres", "shade", "lampshade_shade_blue", "e", 5, 0, false, 0x1234});
    catalog.add({"lamp_cres", "shade", "lamp_shade_green", "f", 6, 0, false, 0x5678});
    const std::vector<ts2::content::DesignSubset> arch{{"wood", "doorWalnut_cres", "doorWalnutArch", 0x9999}};
    const auto strips = ts2::content::recolourStrips(catalog, arch);
    CHECK(strips.size() == 1 && strips[0].subset == "wood" && strips[0].choices.size() == 2);
    CHECK(strips.size() == 1 && strips[0].choices.size() == 2 && strips[0].choices[0].material == "doorwalnut_wood_blue" && strips[0].chosen == 1);
    // A node that names no model takes the materials made for the catalog item, of any model.
    const std::vector<ts2::content::DesignSubset> lamp{{"shade", "", "lamp", 0x1234}, {"base", "", "lamp", 0x1234}};
    const auto made = ts2::content::recolourStrips(catalog, lamp);
    CHECK(made.size() == 1 && made[0].subset == "shade" && made[0].choices.size() == 2);
    CHECK(made.size() == 1 && made[0].choices.size() == 2 && made[0].choices[1].material == "lampshade_shade_blue");
}

void downloadedRecoloursOpenAPlainSubset() {
    ts2::content::RecolourCatalog catalog;
    catalog.add({"easel_cres", "easel_wood", "easel_wood_red", "a", 7, 0, false, 0x1234, "red.package"});
    catalog.add({"easel_cres", "easel_wood", "easel_wood_blue", "b", 5, 0, true, 0x1234, "blue.package"});
    catalog.add({"desk_cres", "Easel_Wood", "desk_wood", "c", 1, 0, true, 0x5678});
    CHECK(catalog.customModels("EASEL_wood") == std::set<std::string>{"easel"});
    CHECK(catalog.customModels("other").empty());
    const std::vector<ts2::content::DesignSubset> easel{{"easel_wood", "", "easel", 0x1234, "easel_wood"}};
    const auto strips = ts2::content::recolourStrips(catalog, easel);
    CHECK(strips.size() == 1 && strips[0].choices.size() == 3 && strips[0].chosen == 0);
    CHECK(strips.size() == 1 && strips[0].choices.size() == 3 && strips[0].choices[0].own && strips[0].choices[0].material == "easel_wood" &&
          !strips[0].choices[1].own && strips[0].choices[1].material == "easel_wood_blue");
    catalog.add({"easelwide_cres", "easel_wood", "easel_wood_green", "d", 9, 0, false, 0x4321, "blue.package"});
    const std::vector<ts2::content::DesignSubset> shared{{"easel_wood", "", "easel", 0x1234, "easel_wood", {"easel", "easelwide"}}};
    CHECK(ts2::content::subsetMaterials(catalog, shared[0]).size() == 3);
    const auto all = ts2::content::recolourStrips(catalog, shared);
    CHECK(all.size() == 1 && all[0].choices.size() == 4 && all[0].choices[3].model == "easelwide_cres");
    catalog.removeCustom("red.package");
    CHECK(!catalog.customModels("easel_wood").empty());
    catalog.removeCustom("blue.package");
    CHECK(catalog.customModels("easel_wood").empty());
    CHECK(ts2::content::recolourStrips(catalog, easel).empty());
}

void clearedRecoloursLeaveOtherSubsetsAlone() {
    MemoryCodeSource code;
    code.addStrings(kObjectGroup, 0x88, {"lamp_shade_white_lit", "lamp_shade_white_unlit", "lamp_base_wood"});
    SmallWorld w;
    ts2::sim::SimObject& lamp = *w.world.find(3);
    lamp.group = kObjectGroup;
    lamp.materialNames = {"", "lamp_shade_red_lit", "lamp_shade_red_unlit", "lamp_base_metal"};
    lamp.savedMaterialNames = lamp.materialNames;
    ts2::sim::clearRecolour(code, lamp, "lamp_cres", "shade");
    const std::vector<std::string> left{"", "", "", "lamp_base_metal"};
    CHECK(lamp.materialNames == left && lamp.savedMaterialNames == left);

    ts2::xobj::SavedObject loaded;
    loaded.tail.emplace().materials.push_back({"lamp_cres", "shade", "lamp_shade_red_unlit"});
    CHECK(ts2::sim::objectRecord(loaded, lamp, {}, nullptr).tail->materials.empty());
    lamp.recolours.push_back({"lamp_cres", "base", "lamp_base_metal"});
    CHECK(ts2::sim::objectRecord(loaded, lamp, {}, nullptr).tail->materials.size() == 1);
}

Instruction effectStopStart(std::uint8_t mode, std::int16_t name, std::uint8_t slot = 0xFF, std::uint8_t slotKind = 3, std::uint16_t flags = 0) {
    Instruction in = primitiveCall(0x0070, T, F);
    in.operands[0] = mode;
    in.operands[1] = owner::kMyData;
    in.operands[2] = 0x0B;  // my id
    in.operands[4] = static_cast<std::uint8_t>(name);
    in.operands[5] = static_cast<std::uint8_t>(static_cast<std::uint16_t>(name) >> 8);
    in.operands[6] = slot;
    in.operands[9] = slotKind;
    in.operands[10] = static_cast<std::uint8_t>(flags);
    in.operands[11] = static_cast<std::uint8_t>(flags >> 8);
    return in;
}

void heldObjectsComeAlongWithTheirHolder() {
    ts2::sim::World world;
    ts2::objd::ObjectDefinition definition;
    auto& sim = world.create(1, definition, 1);
    auto& holder = world.create(1, definition, 1);
    auto& held = world.create(1, definition);
    sim.slots[0] = holder.id;
    holder.slots[0] = held.id;
    sim.x = 5 << 16;
    sim.y = 6 << 16;
    sim.level = 2;
    sim.data[0x1D] = 14;
    world.updateRoom(sim);
    CHECK(held.x == sim.x && held.y == sim.y && held.level == 2 && held.data[0x1D] == 14);
    CHECK(holder.x == sim.x && holder.level == 2 && holder.data[0x1D] == 14);
    // A ring of slots in a broken save ends the walk.
    held.slots.push_back(sim.id);
    sim.level = 3;
    world.updateRoom(sim);
    CHECK(held.level == 3);
}

void objectsInAnotherRoomAreToldOnce() {
    ts2::sim::World world;
    ts2::objd::ObjectDefinition definition;
    auto& holder = world.create(1, definition, 1);
    auto& held = world.create(1, definition);
    holder.slots[0] = held.id;
    CHECK(world.takeRoomsToCheck().empty());
    holder.data[0x1D] = 3;
    world.updateRoom(holder);
    world.updateRoom(holder);
    const auto moved = world.takeRoomsToCheck();
    CHECK(std::ranges::count(moved, holder.id) >= 1 && std::ranges::count(moved, held.id) >= 1);
    CHECK(world.takeRoomsToCheck().empty());
    holder.checkedRoom = held.checkedRoom = 3;
    world.updateRoom(holder);
    CHECK(world.takeRoomsToCheck().empty());
}

// A Sim's effect at a slot gets the slot's bone from the template person's bone names, as Sims'
// character files carry none.
void effectStopStartNamesASimsBoneFromTheTemplatePerson() {
    constexpr std::uint32_t kCharacterGroup = 0x7E000001, kTemplateGroup = 0x7E000002;
    constexpr std::uint32_t kSimGuid = 0x51515151, kTemplatePersonGuid = 0x7FD96B54;
    MemoryCodeSource code;
    ts2::slot::Entry head;
    head.type = ts2::slot::kTargetSlot;
    head.objectFlags = 0x20000;
    head.bone = 1;
    code.addObjectType(kCharacterGroup, typed(kSimGuid, ts2::sim::kPersonType), {}, {}, {head});
    code.addObjectType(kTemplateGroup, typed(kTemplatePersonGuid, ts2::sim::kPersonType));
    code.addStrings(kTemplateGroup, 0x90, {"r_hand_grip", "glasses_grip"});
    code.addStrings(kCharacterGroup, 0x8F, {"balloon_fx"});
    code.add(kCharacterGroup, 0x1000, bhav({effectStopStart(0, 0, 0, 0)}));
    ts2::sim::World world;
    std::vector<ts2::sim::EffectCommand> asked;
    world.setEffectCommands([&](const ts2::sim::EffectCommand& c) { asked.push_back(c); });
    auto& sim = world.create(kCharacterGroup, typed(kSimGuid, ts2::sim::kPersonType));
    sim.x = sim.y = 1 << 16;
    sim.data[0x0B] = sim.id;
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    CHECK(asked.size() == 1 && asked[0].bone == "glasses_grip");
    // A Sim's own bone names come first.
    code.addStrings(kCharacterGroup, 0x90, {"own_grip", "own_head"});
    asked.clear();
    Vm again(code, {}, &world);
    CHECK(again.run(sim, 0x1000).outcome == Outcome::True);
    CHECK(asked.size() == 1 && asked[0].bone == "own_head");
    // Its fourth container slot is where its balloons come out.
    head.objectFlags = 0;
    code.addObjectType(kCharacterGroup, typed(kSimGuid, ts2::sim::kPersonType), {}, std::vector(6, head), {head});
    code.add(kCharacterGroup, 0x1000, bhav({effectStopStart(0, 0, 4, 2)}));
    code.add(kCharacterGroup, 0x1001, bhav({effectStopStart(0, 0, 5, 2)}));
    asked.clear();
    Vm quiet(code, {}, &world);
    world.setShowsHeadlines(false);
    CHECK(quiet.run(sim, 0x1000).outcome == Outcome::True && asked.empty());
    CHECK(quiet.run(sim, 0x1001).outcome == Outcome::True && asked.size() == 1);
    world.setShowsHeadlines(true);
    CHECK(quiet.run(sim, 0x1000).outcome == Outcome::True && asked.size() == 2);
}

void effectStopStartAsksForEffects() {
    using Do = ts2::sim::EffectCommand::Do;
    MemoryCodeSource code;
    code.addStrings(kObjectGroup, 0x8F, {"own_fx", "other_fx"});
    code.addStrings(ts2::sim::kGlobalGroup, 0x8F, {"global_fx"});
    SmallWorld w;
    std::vector<ts2::sim::EffectCommand> asked;
    w.world.setEffectCommands([&](const ts2::sim::EffectCommand& c) { asked.push_back(c); });
    auto run = [&](const Instruction& in) {
        code.add(kObjectGroup, 0x1000, bhav({in}));
        Vm vm(code, {}, &w.world);
        return vm.run(*w.controller, 0x1000).outcome;
    };
    const auto me = w.controller->id;
    w.controller->data[0x0B] = me;
    w.controller->x = w.controller->y = 1 << 16;
    CHECK(run(effectStopStart(0, 1)) == Outcome::True);
    CHECK(run(effectStopStart(1, 0, 0xFF, 3, 0x1)) == Outcome::True);  // global names
    CHECK(run(effectStopStart(15, 0)) == Outcome::True);
    w.controller->thread.temps[0] = 1;
    w.controller->thread.temps[1] = 7;
    CHECK(run(effectStopStart(0, 0, 0xFF, 3, 0x8 | 0x40)) == Outcome::True);  // the name in temp 0, the number in temp 1
    CHECK(run(effectStopStart(2, 0)) == Outcome::True);
    CHECK(run(effectStopStart(3, 1)) == Outcome::True);
    CHECK(asked.size() == 6);
    CHECK(asked[0].what == Do::Start && asked[0].name == "other_fx" && asked[0].object == me && !asked[0].hard && !asked[0].keep);
    CHECK(asked[1].what == Do::Start && asked[1].name == "global_fx" && asked[1].hard);
    CHECK(asked[2].keep);
    CHECK(asked[3].name == "other_fx" && asked[3].number == 7);
    CHECK(asked[4].what == Do::Stop && !asked[4].hard);
    CHECK(asked[5].what == Do::Stop && asked[5].hard);

    // Mode 4 asks for both of the primitive's kinds, softly. Mode 9 forgets all of them, with no name needed.
    asked.clear();
    CHECK(run(effectStopStart(4, -1)) == Outcome::True);
    CHECK(run(effectStopStart(9, -1)) == Outcome::True);
    CHECK(asked.size() == 3);
    CHECK(asked[0].what == Do::StopAll && asked[0].kind == 2 && !asked[0].hard && asked[1].kind == 5);
    CHECK(asked[2].what == Do::StopAll && asked[2].kind == 0 && asked[2].hard);

    asked.clear();
    CHECK(run(effectStopStart(10, -1)) == Outcome::True);
    CHECK(run(effectStopStart(13, -1)) == Outcome::True);
    CHECK(asked.size() == 2 && asked[0].what == Do::SetState && asked[0].state == 0 && asked[1].state == 3 && asked[1].object == me);

    // These are errors: no name where one is needed, a name that isn't there and a slot that isn't there.
    asked.clear();
    CHECK(run(effectStopStart(0, -1)) == Outcome::Error);
    CHECK(run(effectStopStart(0, 9)) == Outcome::Error);
    CHECK(run(effectStopStart(0, 0, 3, 0)) == Outcome::Error);
    CHECK(asked.empty());

    const std::int32_t stood = w.controller->x;
    w.controller->x = ts2::sim::kOffLot;
    CHECK(run(effectStopStart(0, 0)) == Outcome::True && run(effectStopStart(1, 0)) == Outcome::True && run(effectStopStart(6, 0)) == Outcome::True);
    CHECK(asked.empty());
    CHECK(run(effectStopStart(15, 0)) == Outcome::True && run(effectStopStart(2, 0)) == Outcome::True && asked.size() == 2);
    w.controller->x = stood;
    asked.clear();

    // Pictures after a start: an object's thumbnail by its model number or temp 6, a Sim's portrait by object or
    // neighbor. Without the object it is an error, and an unknown GUID or neighbor gives no picture.
    auto withValue = [&](std::uint16_t flags, std::uint8_t ownerOfValue, std::uint8_t data, int mode = 0) {
        Instruction in = effectStopStart(static_cast<std::uint8_t>(mode), 0, 0xFF, 3, flags);
        in.operands[12] = ownerOfValue;
        in.operands[13] = data;
        return in;
    };
    constexpr std::uint8_t kTemps = owner::kTemp;
    constexpr std::uint16_t kSim = 0x51515151 & 0xFFFF;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighbors[9].guid = 0x51515151;
    w.world.setNeighborhood(hood);
    const std::int16_t simObject = [&] {
        for (std::int16_t id = 1; id < 20; ++id) {
            if (const auto* o = w.world.find(id); o != nullptr && o->isPerson()) {
                return id;
            }
        }
        return std::int16_t{0};
    }();
    w.controller->definition.fields[0x48] = 0x34;
    w.controller->definition.fields[0x49] = 0x12;
    auto& temps = w.controller->thread.temps;
    temps[2] = me;
    temps[3] = simObject;
    temps[6] = 5;
    temps[4] = kSim;
    temps[5] = 0x5151;
    temps[7] = 9;
    CHECK(run(withValue(0x4, kTemps, 2)) == Outcome::True);
    CHECK(asked.back().pictureGuid == 0x0BADF00D && asked.back().picture == "BalloonEffectThumbnail_0x0badf00d" && asked.back().pictureIndex == 0x120034 && asked.back().pictureNeighbor == 0);
    CHECK(run(withValue(0x4 | 0x800, kTemps, 2, 1)) == Outcome::True);
    CHECK(asked.back().pictureIndex == 5);
    CHECK(run(withValue(0x4, kTemps, 3)) == Outcome::True);
    CHECK(asked.back().pictureGuid == 0x51515151 && asked.back().pictureNeighbor == 9);
    CHECK(run(withValue(0x10, kTemps, 7)) == Outcome::True);
    CHECK(asked.back().pictureGuid == 0x51515151 && asked.back().pictureNeighbor == 9);
    temps[7] = 99;
    CHECK(run(withValue(0x10, kTemps, 7)) == Outcome::True);
    CHECK(asked.back().picture.empty());
    CHECK(run(withValue(0x4 | 0x400, kTemps, 2)) == Outcome::True);  // a type this code source doesn't have
    CHECK(asked.back().picture.empty());
    CHECK(run(withValue(0x4, kTemps, 2, 6)) == Outcome::True);  // only starts take pictures
    CHECK(asked.back().picture.empty());
    // Queued starts carry temp 2 and temp 3, and mode 8 also forgets the queue.
    temps[2] = 7;
    temps[3] = 100;
    CHECK(run(effectStopStart(1, 0, 0xFF, 3, 0x80)) == Outcome::True);
    CHECK(asked.back().queued && asked.back().hard && asked.back().queuePriority == 7 && asked.back().queueWait == 100);
    CHECK(run(effectStopStart(8, -1)) == Outcome::True);
    CHECK(asked.back().clearsQueue);
    temps[2] = me;
    temps[3] = simObject;
    // A want or fear of a Sim by temp 4 and temp 5. An empty place shows nothing, and past the list it is an error.
    w.world.neighborWants(9)[1].guid = kFridgeGuid;
    temps[4] = 0;
    temps[5] = 1;
    CHECK(run(withValue(0x2000, kTemps, 3)) == Outcome::True);
    CHECK(asked.back().pictureWant && asked.back().pictureWant->guid == kFridgeGuid);
    temps[5] = 0;
    CHECK(run(withValue(0x2000, kTemps, 3)) == Outcome::True);
    CHECK(!asked.back().pictureWant);
    temps[4] = 1;
    temps[5] = 20;
    CHECK(run(withValue(0x2000, kTemps, 3)) == Outcome::Error);
    CHECK(run(withValue(0x2000, kTemps, 2)) == Outcome::Error);  // not a Sim
    temps[4] = kSim;
    temps[5] = 0x5151;
    // A score from temp 6, which wins over the other pictures.
    temps[6] = -1500;
    CHECK(run(withValue(0x1000 | 0x4, kTemps, 2)) == Outcome::True);
    CHECK(asked.back().pictureNumber == -1500 && asked.back().pictureGuid == 0);
    CHECK(run(withValue(0x1000, kTemps, 2, 6)) == Outcome::True);
    CHECK(!asked.back().pictureNumber);
    // A memory's own picture, with its GUID in my token or the temps.
    code.addObjectType(kObjectGroup, typed(kFridgeGuid));
    w.controller->token.guid = kFridgeGuid;
    CHECK(run(withValue(0x4 | 0x100 | 0x200, kTemps, 2)) == Outcome::True);
    CHECK(asked.back().pictureGuid == kFridgeGuid && asked.back().pictureIsMemory);
    temps[4] = static_cast<std::int16_t>(kFridgeGuid & 0xFFFF);
    temps[5] = static_cast<std::int16_t>(kFridgeGuid >> 16);
    CHECK(run(withValue(0x4 | 0x400 | 0x200, kTemps, 2)) == Outcome::True);
    CHECK(asked.back().pictureGuid == kFridgeGuid && asked.back().pictureIsMemory);
    CHECK(run(withValue(0x4 | 0x400, kTemps, 2)) == Outcome::True);
    CHECK(asked.back().pictureGuid == kFridgeGuid && !asked.back().pictureIsMemory);
    temps[2] = 999;
    CHECK(run(withValue(0x4, kTemps, 2)) == Outcome::Error);
}

Instruction soundEvent(std::int16_t id, std::uint8_t flags, std::uint8_t indexOwner = 0, std::uint16_t indexData = 0) {
    Instruction in = primitiveCall(0x0017, T, F);
    in.operands[0] = static_cast<std::uint8_t>(id);
    in.operands[1] = static_cast<std::uint8_t>(static_cast<std::uint16_t>(id) >> 8);
    in.operands[4] = flags;
    in.operands[6] = indexOwner;
    in.operands[7] = static_cast<std::uint8_t>(indexData);
    in.operands[8] = static_cast<std::uint8_t>(indexData >> 8);
    return in;
}

void soundEventNamesTheSoundAndItsSource() {
    MemoryCodeSource code;
    code.addStrings(kObjectGroup, 0x4132, {"own_a", "own_b"});
    code.addStrings(ts2::sim::kGlobalGroup, 0x4132, {"", "global_b"});
    code.addStrings(kSemiGroup, 0x4132, {"semi_a", "vox_semi"});
    const auto addSoundFile = [&](std::uint32_t group, std::uint16_t instance, const char* name) { code.soundFiles[{group, instance}] = name; };
    addSoundFile(kObjectGroup, 0, "file_a");
    addSoundFile(kObjectGroup, 4, "file_e");
    addSoundFile(ts2::sim::kGlobalGroup, 0, "file_blank");
    SmallWorld w;
    std::vector<ts2::sim::SoundEvent> heard;
    w.world.setSoundEvents([&](const ts2::sim::SoundEvent& e) { heard.push_back(e); });
    auto run = [&](const Instruction& in) {
        code.add(kObjectGroup, 0x1000, bhav({in}));
        Vm vm(code, {}, &w.world);
        return vm.run(*w.controller, 0x1000).outcome;
    };
    const auto me = w.controller->id;
    w.controller->thread.stackObjectId = 3;
    w.controller->thread.temps[2] = 1;
    CHECK(run(soundEvent(1, 0)) == Outcome::True);
    CHECK(run(soundEvent(10001, 0x02)) == Outcome::True);                  // global, the stack object plays it
    CHECK(run(soundEvent(20000, 0x42)) == Outcome::True);                  // semi-global, stopped
    CHECK(run(soundEvent(-1, 0xFF, owner::kTemp, 2)) == Outcome::True);    // own table, entry in temp 2
    CHECK(run(soundEvent(10000, 0)) == Outcome::True);                     // an empty name: nothing
    CHECK(run(soundEvent(7, 0)) == Outcome::True);                         // no such entry: nothing
    CHECK(heard.size() == 4);
    CHECK(heard[0].name == "own_b" && heard[0].source == me && !heard[0].stop);
    CHECK(heard[1].name == "global_b" && heard[1].source == 3);
    CHECK(heard[2].name == "semi_a" && heard[2].source == 3 && heard[2].stop);
    CHECK(heard[3].name == "own_b" && heard[3].source == me);
    heard.clear();
    w.world.find(3)->data[0x22] = 0x02;                                    // hidden: silent
    CHECK(run(soundEvent(1, 0x02)) == Outcome::True && heard.empty());
    w.world.find(3)->data[0x22] = 0x10;
    CHECK(run(soundEvent(20001, 0x02)) == Outcome::True && heard.empty());
    CHECK(run(soundEvent(20000, 0x02)) == Outcome::True && heard.size() == 1);
    heard.clear();
    w.world.find(3)->data[0x22] = 0;
    CHECK(run(soundEvent(20001, 0x02)) == Outcome::True && heard.size() == 1);
    CHECK(run(soundEvent(4, 0x02)) == Outcome::True && heard.size() == 2 && heard.back().name == "file_e");
    CHECK(run(soundEvent(0, 0x02)) == Outcome::True && heard.size() == 3 && heard.back().name == "own_a");
    heard.clear();
    w.controller->thread.stackObjectId = 5;                                // a Sim off the lot: silent
    CHECK(run(soundEvent(1, 0x02)) == Outcome::True && heard.empty());
}

// Cinematic needs an object with object arrays (its actors) and is false: no cinematic starts.
void cinematicChecksItsActorsAndStartsNone() {
    MemoryCodeSource code;
    SmallWorld w;
    auto run = [&](std::uint8_t actorsOwner, std::uint16_t actorsData, std::uint8_t flags = 0) {
        Instruction in = primitiveCall(0x007B, T, F);
        in.operands[0] = 1;
        in.operands[5] = flags;
        in.operands[6] = owner::kTemp;
        in.operands[7] = 9;  // temp 9 is past the temps: an error when the entry is read from it
        in.operands[9] = actorsOwner;
        in.operands[10] = static_cast<std::uint8_t>(actorsData);
        code.add(kObjectGroup, 0x1000, bhav({in}));
        Vm vm(code, {}, &w.world);
        return vm.run(*w.controller, 0x1000);
    };
    w.controller->thread.temps[0] = 3;
    w.world.find(3)->arrays.assign(1, {});
    CHECK(run(owner::kTemp, 0).outcome == Outcome::False);
    CHECK(run(owner::kTemp, 0, 0x10).outcome == Outcome::Error);
    w.world.find(3)->arrays.clear();
    CHECK(run(owner::kTemp, 0).reason == "bad object array");
    w.controller->thread.temps[0] = 99;
    CHECK(run(owner::kTemp, 0).reason == "could not find object reference");
}

void anObjectsSceneClipIsOverOnceItHasPlayed() {
    using namespace ts2::sim;
    World world;
    SimObject& bed = world.create(kObjectGroup, typed(kChairGuid));
    SimObject& door = world.create(kObjectGroup, typed(kChairGuid));
    const auto clip = [&](const char* name, float length, int layer) {
        PlayingAnimation a;
        a.name = name;
        a.startMs = world.clockMs();
        a.lengthMs = length;
        a.layer = layer;
        return a;
    };
    const auto playScene = [&] {
        Cutscene scene;
        scene.actors.resize(2);
        scene.actors[0].object = bed.id;
        scene.actors[1].object = door.id;
        world.cutscene() = std::move(scene);
        world.advanceClock(100);
        endCutscene(world);
    };
    bed.ending = clip("made", 20, 0);
    bed.animation = clip("playInBed", 50, 5);
    door.animation = clip("open", 50, 2);
    playScene();
    CHECK(!world.cutscene() && !bed.animation && !bed.ending && door.animation);
    CHECK(bed.goneClips.size() == 2 && bed.goneClips.back().name == "playInBed");

    bed.ending = clip("spin", 5000, 0);
    bed.animation = clip("playInBed", 500, 5);
    playScene();
    CHECK(bed.animation && bed.animation->name == "playInBed");
    world.advanceClock(500);
    stepCutscene(world, world.clockMs());
    CHECK(bed.animation && bed.animation->name == "spin" && !bed.ending && world.cutsceneClips().empty());
}

// A cutscene loads with its actors, waits for the first of them to animate, makes and animates its
// props, and takes them away when the camera's animation is over. Dialogs wait meanwhile.
void cutscenePlaysFromItsFirstAnimationToItsCamerasEnd() {
    using namespace ts2::sim;
    auto scene = std::make_shared<ts2::cinematic::Scene>();
    scene->name = "firstKiss_cine";
    scene->camera = "o-cinecam-firstKiss";
    scene->cameraClips = 1;
    ts2::cinematic::Actor kisser, kissee, extra, lights;
    kisser.name = "kisser";
    kissee.name = "kissee";
    kisser.required = kissee.required = true;
    extra.name = "extra";
    extra.required = false;
    lights.name = "lights";
    lights.created = lights.atOrigin = true;
    lights.model = "cineLightRig";
    lights.animations = {"o-lights-1_anim", "o-lights-2_anim"};
    extra.atOrigin = true;
    extra.animations = {"b-baby_anim"};
    scene->actors = {kisser, kissee, extra, lights};

    MemoryCodeSource code;
    code.addStrings(kObjectGroup, 0x97, {"firstKiss"});
    code.addObjectType(kLampGroup, typed(kCutsceneProp));
    SmallWorld w;
    World& world = w.world;
    world.setCutsceneScenes([&](const std::string& name) { return name == "firstKiss_cine" ? scene : nullptr; });
    world.setAnimationLengths([](const std::string& name) -> std::optional<float> {
        return name == "o-cinecam-firstKiss" ? std::optional<float>(5000.0f) : name.starts_with("o-lights") || name == "b-baby" || name.ends_with("soc-admire") ? std::optional<float>(1000.0f) : std::nullopt;
    });
    Instruction in = primitiveCall(0x007B, T, F);
    in.operands[5] = 0x02;  // flipped by temp 0
    in.operands[9] = owner::kTemp;
    in.operands[10] = 1;
    code.add(kObjectGroup, 0x1000, bhav({in}));
    in.operands[5] = 0x04;  // at once
    code.add(kObjectGroup, 0x1001, bhav({in}));
    Instruction ask = primitiveCall(0x0024, T, F);
    code.add(kObjectGroup, 0x1002, bhav({ask}));
    Vm vm(code, {}, &world);
    vm.globals[global::kEventCameras] = 1;
    SimObject& sim = *world.find(5);
    SimObject& other = *world.find(7);
    sim.x = 3 << 16;
    sim.y = 4 << 16;
    sim.level = 1;
    sim.data[1] = 2;
    w.controller->thread.temps[0] = 1;
    w.controller->thread.temps[1] = 3;
    auto& actors = world.find(3)->arrays;
    actors.assign(1, {sim.id});
    // A required actor is missing, then there is one where the scene makes its own.
    CHECK(vm.run(*w.controller, 0x1000).reason == "cinematic is missing a required actor");
    actors[0] = {sim.id, other.id, 0, 2};
    CHECK(vm.run(*w.controller, 0x1000).reason == "cinematic makes this actor itself");
    actors[0] = {sim.id, 99};
    CHECK(vm.run(*w.controller, 0x1000).reason == "cinematic actor is not valid");
    CHECK(!world.cutscene());
    // Special Event Cameras off.
    actors[0] = {sim.id, other.id};
    vm.globals[global::kEventCameras] = 0;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::False && !world.cutscene());
    vm.globals[global::kEventCameras] = 1;

    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
    CHECK(world.cutscene() && !world.cutscene()->playing && world.cutscene()->flipped && !world.cutscene()->wholeHouse && !world.cutscene()->solidObjects);
    CHECK(world.cutscene()->has(sim.id) && world.cutscene()->has(other.id) && !world.cutscene()->has(0));
    CHECK(world.cutscene()->actors[2].object == 0 && world.cutscene()->originObject() == sim.id);
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::False);  // one is loaded
    CHECK(vm.run(*world.find(2), 0x1002).outcome == Outcome::Sleeping);
    stepCutscene(world, world.clockMs());
    CHECK(world.cutscene() && !world.cutscene()->playing);
    // The first actor to animate starts it.
    Instruction animate = primitiveCall(0x006A, T, E);
    animate.operands[3] = 32;
    animate.operands[6] = 0x83;
    code.addStrings(kObjectGroup, 0x83, {"soc-admire"});
    code.add(kObjectGroup, 0x1003, bhav({animate}));
    sim.interactionPartner = other.id;
    sim.personData[0x3A] = other.personData[0x3A] = 30;
    CHECK(vm.run(sim, kObjectGroup, 0x1003).outcome == Outcome::Sleeping && world.cutscene()->playing);
    CHECK(world.cutscene()->camera[0].startMs == sim.animation->startMs);
    endCutscene(world);
    CHECK(!world.cutscene());

    // A newborn still off the lot, a ring on the first Sim's hand and the plumbob over its head, in
    // the object that holds it there.
    constexpr std::uint32_t kPlumbBob = 0xF37E5AE0;
    SimObject& baby = world.create(kObjectGroup, typed(0x51515152));
    SimObject& ring = world.create(kObjectGroup, typed(0x51515153));
    SimObject& holder = world.create(kObjectGroup, typed(0x51515154));
    SimObject& plumbBob = world.create(kObjectGroup, typed(kPlumbBob));
    ring.data[2] = holder.data[2] = sim.id;
    plumbBob.data[2] = holder.id;
    actors[0] = {sim.id, other.id, baby.id};
    CHECK(vm.run(*w.controller, 0x1001).outcome == Outcome::True);
    CHECK(world.cutscene() && world.cutscene()->playing && !world.cutscene()->flipped);
    if (!world.cutscene()) {
        return;
    }
    CHECK(baby.x == sim.x && baby.y == sim.y && baby.level == 1 && baby.data[1] == 2);
    CHECK(world.cutscene()->shows(sim.id) && world.cutscene()->shows(ring.id) && !world.cutscene()->shows(plumbBob.id));
    CHECK(world.cutscene()->hides(plumbBob) && !world.cutscene()->hides(ring) && !world.cutscene()->hides(sim));
    const std::int16_t prop = world.cutscene()->actors[3].object;
    const SimObject* made = world.find(prop);
    CHECK(made != nullptr && made->model == "cineLightRig" && made->x == sim.x && made->y == sim.y && made->data[1] == 2);
    CHECK(made->animation && made->animation->name == "o-lights-1" && made->animation->startMs == world.clockMs());
    const double start = world.clockMs();
    stepCutscene(world, start + 1500);
    CHECK(made->animation->name == "o-lights-2" && made->animation->startMs == start + 1000);
    stepCutscene(world, start + 4999);
    CHECK(world.cutscene() && world.find(prop) != nullptr);
    stepCutscene(world, start + 5000);
    CHECK(!world.cutscene() && world.find(prop) == nullptr && world.find(sim.id) != nullptr);
}

// RayTrace's rules over the hits nearest first, as the game decides them: the watching Sim's own body
// (from its slot) is passed, the TV ends it clear with its id, another Sim in the way blocks with its id.
// One wall face may be passed but leaves the ray blocked, and two block at once. Floors block.
void rayTraceRulesJudgeTheHits() {
    using ts2::sim::RayHit;
    using Kind = RayHit::Kind;
    ts2::sim::RayRules rules;
    rules.source = 454;
    rules.target = 224;
    rules.sourceIsSlot = true;
    auto judge = [&](std::vector<RayHit> hits) { return ts2::sim::judgeRay(hits, rules); };
    auto object = [](std::int16_t id, float t) { return RayHit{Kind::Object, id, t}; };
    CHECK(judge({}).clear && judge({}).hit == 0);
    CHECK(judge({object(454, 0.0f), object(224, 0.6f)}).clear && judge({object(454, 0.0f), object(224, 0.6f)}).hit == 224);
    CHECK(!judge({object(454, 0.0f), object(389, 0.3f), object(224, 0.6f)}).clear);
    CHECK(judge({object(389, 0.3f), object(224, 0.6f)}).hit == 389);
    CHECK(judge({{Kind::Wall, 0, 0.2f}, object(224, 0.6f)}).clear);
    CHECK(!judge({{Kind::Wall, 0, 0.2f}}).clear && judge({{Kind::Wall, 0, 0.2f}}).hit == -1);
    CHECK(judge({{Kind::Wall, 0, 0.2f}, {Kind::Wall, 0, 0.25f}, object(224, 0.6f)}).hit == -1);
    CHECK(judge({{Kind::Floor, 0, 0.2f}}).hit == -1);
    CHECK(judge({{Kind::Floor, 0, 0.2f, true}, object(224, 0.6f)}).clear);
    CHECK(judge({object(389, 0.3f), object(389, 0.3002f), object(224, 0.6f)}).hit == 389);
    // A target point that is a slot is reached only at the very end.
    rules.targetIsSlot = true;
    CHECK(judge({object(224, 0.6f)}).hit == 224 && !judge({object(224, 0.6f)}).clear);
    CHECK(judge({object(224, 1.0f)}).clear);
    rules.targetIsSlot = false;
    // Ignored windows let the ray through the wall around them. The same window again blocks.
    rules.windowsIgnored = true;
    rules.isWindow = [](std::int16_t id) { return id == 77; };
    CHECK(judge({{Kind::Wall, 0, 0.2f}, object(77, 0.21f), {Kind::Wall, 0, 0.22f}, {Kind::Wall, 0, 0.23f}, object(224, 0.6f)}).clear);
    CHECK(judge({object(77, 0.21f), object(77, 0.4f)}).hit == 77);
    // From a slot, what holds the source or is held by the target is passed.
    rules.containerOf = [](std::int16_t id) { return id == 500 ? std::int16_t{224} : std::int16_t{0}; };
    CHECK(judge({object(500, 0.5f), object(224, 0.6f)}).clear);
}

void rayTraceAsksTheSceneAndWritesTemp0() {
    MemoryCodeSource code;
    Instruction in = primitiveCall(0x0078, T, F);
    in.operands[0] = 0;
    in.operands[1] = owner::kLiteral;
    in.operands[4] = 3;
    in.operands[5] = 3;
    in.operands[8] = owner::kLiteral;
    in.operands[9] = 3;
    SmallWorld w;
    in.operands[2] = static_cast<std::uint8_t>(w.controller->id);  // me
    code.add(kObjectGroup, 0x1000, bhav({in}));
    Vm vm(code, {}, &w.world);
    auto run = [&] { return vm.run(*w.controller, 0x1000).outcome; };
    w.controller->thread.temps[0] = 9;
    CHECK(run() == Outcome::Unsupported && w.controller->thread.temps[0] == 9);  // no scene to trace in
    ts2::sim::RayRequest asked;
    ts2::sim::RayAnswer answer;
    w.world.setRayQuery([&](const ts2::sim::RayRequest& r) -> std::optional<ts2::sim::RayAnswer> { asked = r; return answer; });
    answer.hits = {{ts2::sim::RayHit::Kind::Object, w.controller->id, 0.0f}, {ts2::sim::RayHit::Kind::Object, 3, 0.7f}};
    CHECK(run() == Outcome::True && w.controller->thread.temps[0] == 3);
    CHECK(asked.from.object == w.controller->id && asked.from.kind == 3 && asked.from.slot == 3 && asked.to && asked.to->object == 3);
    answer.hits = {{ts2::sim::RayHit::Kind::Object, 5, 0.3f}};
    CHECK(run() == Outcome::False && w.controller->thread.temps[0] == 5);
    answer.slotMissing = true;
    CHECK(run() == Outcome::Error);
    answer.slotMissing = false;
    in.operands[4] = 1;
    in.operands[11] = 2;
    in.operands[12] = 7;
    code.add(kObjectGroup, 0x1000, bhav({in}));
    CHECK(run() == Outcome::False && asked.from.kind == 1 && asked.to && asked.to->kind == 2 && asked.to->slot == 7);
    in.operands[9] = 99;  // no such target
    code.add(kObjectGroup, 0x1000, bhav({in}));
    CHECK(run() == Outcome::Error);
    in.operands[9] = 3;
    in.operands[0] = 2;  // no such mode
    code.add(kObjectGroup, 0x1000, bhav({in}));
    CHECK(run() == Outcome::False);
}

Instruction dialog(std::uint8_t type, std::uint8_t flags) {
    Instruction in = primitiveCall(0x0024, T, F);
    in.operands[5] = type;
    in.operands[7] = flags;
    return in;
}

// Alter Budget charges the funds (income with flag 0x02), times bytes 7-8, and fails when they don't
// reach. Test only changes nothing.
void alterBudgetChargesTheFunds() {
    MemoryCodeSource code;
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    auto budget = [](std::uint16_t amount, std::uint8_t flags, std::uint16_t times) {
        Instruction in;
        in.opcode = 0x0019;
        in.trueTarget = T;
        in.falseTarget = F;
        in.operands = {0, 0, static_cast<std::uint8_t>(amount), static_cast<std::uint8_t>(amount >> 8), flags, 0, 0,
                       static_cast<std::uint8_t>(times), static_cast<std::uint8_t>(times >> 8)};
        return in;
    };
    auto run = [&](const Instruction& in) {
        code.add(kObjectGroup, 0x1000, bhav({in}));
        w.controller->thread = {};
        return vm.run(*w.controller, 0x1000).outcome;
    };
    ts2::sim::setFunds(vm.globals, 20000);
    CHECK(run(budget(500, 0, 0)) == Outcome::True && ts2::sim::funds(vm.globals) == 19500);
    CHECK(run(budget(500, 0x02, 3)) == Outcome::True && ts2::sim::funds(vm.globals) == 21000);
    CHECK(run(budget(30000, 0, 0)) == Outcome::False && ts2::sim::funds(vm.globals) == 21000);
    CHECK(run(budget(1000, 0x01, 0)) == Outcome::True && ts2::sim::funds(vm.globals) == 21000);
    Instruction bad = budget(1, 0, 0);
    bad.operands[6] = 11;
    CHECK(run(bad) == Outcome::Error);
}

// Camera Control marks the camera busy and takes two more ticks. While it is busy it is true at once.
void cameraControlWaitsWhileTheCameraMoves() {
    MemoryCodeSource code;
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    Instruction camera;
    camera.opcode = 0x0023;
    camera.trueTarget = T;
    camera.falseTarget = E;
    camera.operands = {0x0A, 0x00, 0x01, 0x02, 0x43, 0x00};
    code.add(kObjectGroup, 0x1000, bhav({camera}));
    w.world.find(3)->x = w.world.find(3)->y = 2 << 16;
    w.controller->thread.stackObjectId = 3;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::Sleeping);
    CHECK(vm.globals[0x34] == 0x0A && vm.globals[0x0B] == 1);
    vm.globals[0x10] = 4;
    CHECK(vm.resume(*w.controller).outcome == Outcome::Sleeping);
    CHECK(vm.globals[0x10] == 4);
    using What = ts2::sim::CameraCommand::What;
    using Zoom = ts2::sim::CameraCommand::Zoom;
    auto asked = w.world.takeCameraCommands();
    CHECK(asked.size() == 1 && asked[0].what == What::Show && asked[0].object == 3 && !asked[0].zoom);
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);
    w.controller->thread = {};
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);  // still busy
    vm.globals[0x34] = 0;
    w.controller->thread = {};
    w.controller->thread.stackObjectId = 999;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::Sleeping);
    CHECK(vm.resume(*w.controller).outcome == Outcome::Error);
    const auto ask = [&](std::uint8_t zoom, std::uint8_t flags) {
        camera.operands = {0, 0, 0, zoom, flags, 0};
        code.add(kObjectGroup, 0x1000, bhav({camera}));
        vm.globals[0x34] = 0;
        w.controller->thread = {};
        w.controller->thread.stackObjectId = 3;
        vm.run(*w.controller, 0x1000);
        vm.resume(*w.controller);
        return w.world.takeCameraCommands();
    };
    asked = ask(1, 0x09);
    CHECK(asked.size() == 1 && asked[0].what == What::Go && asked[0].zoom == Zoom::Far);
    CHECK(vm.globals[0x10] == 2);
    asked = ask(2, 0x40);
    CHECK(asked.size() == 1 && asked[0].what == What::Hide && asked[0].zoom == Zoom::Middle);
    asked = ask(0, 0x48);
    CHECK(asked.size() == 1 && asked[0].zoom == Zoom::Near);
    w.world.find(3)->x = ts2::sim::kOffLot;
    asked = ask(1, 0x09);
    CHECK(asked.size() == 1 && asked[0].what == What::Hide && !asked[0].zoom);
}

// Dialog: notifications get ids and can be stopped once. Tutorial popups go on. Other dialogs wait a
// tick and answer with their first button. Pickers need the stack object's arrays.
void dialogsAnswerAsTheGameDoesHeadless() {
    MemoryCodeSource code;
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    auto run = [&](const Instruction& in) {
        code.add(kObjectGroup, 0x1000, bhav({in}));
        w.controller->thread = {};
        return vm.run(*w.controller, 0x1000).outcome;
    };
    auto& temps = w.controller->thread.temps;
    CHECK(run(dialog(0x08, 0x30)) == Outcome::True);   // notification id into temp 3
    const std::int16_t shown = w.controller->thread.temps[3];
    CHECK(shown > 0);
    Instruction stop = dialog(0x09, 0x30);
    code.add(kObjectGroup, 0x1000, bhav({stop}));
    w.controller->thread = {};
    temps[3] = shown;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
    w.controller->thread = {};
    temps[3] = shown;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::False);  // already gone
    CHECK(run(dialog(0x16, 0x02)) == Outcome::True);
    CHECK(run(dialog(0x01, 0x01)) == Outcome::True);   // shown without waiting
    CHECK(run(dialog(0x01, 0x00)) == Outcome::Sleeping);
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);
    // The Game Tips question is answered No when the world declines the tips.
    code.add(ts2::sim::kGameTipsGroup, 0x1000, bhav({dialog(0x01, 0x00)}));
    w.world.setDeclinesGameTips(true);
    w.controller->thread = {};
    CHECK(vm.run(*w.controller, ts2::sim::kGameTipsGroup, 0x1000).outcome == Outcome::Sleeping);
    CHECK(vm.resume(*w.controller).outcome == Outcome::False);
    CHECK(run(dialog(0x01, 0x00)) == Outcome::Sleeping);
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);
    w.world.setDeclinesGameTips(false);
    code.add(kObjectGroup, 0x1000, bhav({dialog(0x06, 0x00)}));
    w.world.find(3)->arrays.clear();
    w.controller->thread = {};
    w.controller->thread.stackObjectId = 3;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::Error);  // a picker without arrays
    w.world.find(3)->arrays.resize(1);
    w.controller->thread = {};
    w.controller->thread.stackObjectId = 3;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::Sleeping);
}

// A Sim named while playing (a newborn) goes by that first name in $Object and $Me, as interaction
// labels such as "Feed Bottle To $Object" show it.
void objectTokensNameSimsByTheirGivenName() {
    MemoryCodeSource code;
    code.addStrings(kObjectGroup, 0x12D, {"Feed Bottle To $Object"});
    SmallWorld w;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {9};
    hood->neighbors[9].personData.assign(0xE7, 0);
    hood->neighbors[9].guid = 0x51515151;
    w.world.setNeighborhood(hood);
    auto& baby = w.world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    w.world.setNeighborFirstName(9, "Anna");
    Vm vm(code, {}, &w.world);
    Instruction in = dialog(0x08, 0x30);
    in.operands[9] = 3;
    in.operands[10] = 0x14;
    in.operands[13] = 1;
    code.add(kObjectGroup, 0x1000, bhav({in}));
    w.controller->thread = {};
    w.controller->thread.stackObjectId = baby.id;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
    CHECK(w.world.notifications().size() == 1 && w.world.notifications()[0].text == "Feed Bottle To Anna");
}

void tokensTakeTheirNumbersAndColons() {
    MemoryCodeSource code;
    code.addStrings(kObjectGroup, 0x12D, {"$Local:0: left", "Hi $Me:2", "$PrivateString:0:0", "$FullNameLocal:99", "$Local::"});
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    const auto shown = [&](std::uint8_t line) {
        Instruction in = dialog(0x08, 0x30);
        in.operands[9] = 3;
        in.operands[13] = line;
        code.add(kObjectGroup, 0x1000, bhav({in}, 0, 2));
        w.controller->thread = {};
        CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
        return w.world.notifications().back().text;
    };
    CHECK(shown(1) == "0 left");
    CHECK(shown(2).ends_with(":2"));
    CHECK(shown(3) == "$PrivateString:0:0");
    CHECK(shown(4) == "$FullNameLocal:99");
    CHECK(shown(5) == "$Local::");
}

void aTileGoesByTheWholeObjectsName() {
    constexpr std::uint32_t kTile = 0x7100, kBag = 0x7101;
    MemoryCodeSource code;
    const auto named = [](std::uint32_t guid, std::uint16_t set) {
        auto d = typed(guid);
        d.fields[ts2::objd::field::kCatalogStringsId] = set;
        return d;
    };
    code.addObjectType(kObjectGroup, named(kTile, 1));
    code.addObjectType(kObjectGroup, named(kBag, 2));
    code.addCatalogStrings(kObjectGroup, 2, {"Punching Bag"});
    code.setMultiTileMaster(kTile, kBag);
    code.addStrings(kObjectGroup, 0x12D, {"From the $NameLocal:0"});
    SmallWorld w;
    const auto& tile = w.world.create(kObjectGroup, named(kTile, 1));
    Vm vm(code, {}, &w.world);
    Instruction in = dialog(0x08, 0x30);
    in.operands[9] = 3;
    in.operands[13] = 1;
    code.add(kObjectGroup, 0x1000, bhav({expr(owner::kLocal, 0, op::kAssign, owner::kLiteral, static_cast<std::uint16_t>(tile.id), 1, E), in}, 0, 2));
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
    CHECK(!w.world.notifications().empty() && w.world.notifications().back().text == "From the Punching Bag");
}

void textsNameWantsAndFears() {
    MemoryCodeSource code;
    code.addStrings(kObjectGroup, 0x12D, {"I want $WantDescriptionLocal:0:1", "$FearHelpTextLocal:0:1!", "$WantDescriptionLocal:1:0"});
    SmallWorld w;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {9};
    hood->neighbors[9].personData.assign(0xE7, 0);
    hood->neighbors[9].guid = 0x51515151;
    w.world.setNeighborhood(hood);
    w.world.neighborWants(9).resize(2);
    w.world.neighborWants(9)[1].guid = 7;
    w.world.neighborFears(9).resize(2);
    w.world.neighborFears(9)[1].guid = 8;
    Vm vm(code, {}, &w.world);
    const auto shown = [&](std::uint16_t line, std::uint16_t place) {
        Instruction in = dialog(0x08, 0x30);
        in.operands[13] = static_cast<std::uint8_t>(line);
        code.add(kObjectGroup, 0x1000, bhav({expr(owner::kLocal, 0, op::kAssign, owner::kLiteral, 5, 1, E),
                                             expr(owner::kLocal, 1, op::kAssign, owner::kLiteral, place, 2, E), in}, 0, 2));
        w.controller->thread = {};
        CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
        return w.world.notifications().back().text;
    };
    CHECK(shown(1, 1) == "I want $WantDescriptionLocal:0:1");
    w.world.setWantTexts([](const ts2::swaf::Want& want) {
        return want.guid == 0 ? ts2::sim::WantText{} : ts2::sim::WantText{"want " + std::to_string(want.guid), "help " + std::to_string(want.guid)};
    });
    CHECK(shown(1, 1) == "I want want 7");
    CHECK(shown(1, 0) == "I want ");
    CHECK(shown(1, 2) == "I want $WantDescriptionLocal:0:1");
    CHECK(shown(2, 1) == "help 8!");
    CHECK(shown(3, 1) == "$WantDescriptionLocal:1:0");
}

// A text notification's text is string table 0x12D's line bytes 13-14 with its tokens filled in,
// found without regard to case. $Neighbor and $FullName also make the neighbor its picture. Tokens
// the engine can't fill stay as written. Append adds to the shown text, and a style the game has
// no bubble for is false.
void textNotificationsFillTheirTokens() {
    MemoryCodeSource code;
    code.addStrings(kObjectGroup, 0x12D, {"Hi $neighbor of $Family!", " Bye $FullName, $LastName."});
    SmallWorld w;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {9};
    hood->neighbors[9].personData.assign(0xE7, 0);
    w.world.setNeighborhood(hood);
    w.world.setNeighborFirstName(9, "Mary");
    w.world.setNeighborSurname(9, "Sue");
    Vm vm(code, {}, &w.world);
    auto run = [&](std::uint8_t type, std::uint16_t line, std::uint8_t style) {
        Instruction in = dialog(type, 0x30);
        in.operands[9] = 3;
        in.operands[10] = 0x14;
        in.operands[12] = style;
        in.operands[13] = static_cast<std::uint8_t>(line);
        code.add(kObjectGroup, 0x1000, bhav({in}));
        const std::int16_t id = w.controller->thread.temps[3];
        w.controller->thread = {};
        w.controller->thread.temps[3] = id;
        w.controller->thread.stackObjectId = 9;
        return vm.run(*w.controller, 0x1000).outcome;
    };
    CHECK(run(0x08, 1, 0) == Outcome::True);
    const auto& shown = w.world.notifications();
    CHECK(shown.size() == 1 && shown[0].id == w.controller->thread.temps[3]);
    CHECK(shown[0].text == "Hi Mary of $Family!" && shown[0].neighbor == 9 && shown[0].extra == 0);
    CHECK(shown[0].priority == 3 && shown[0].timeout == 0x14 && shown[0].style == 0);
    CHECK(run(0x1C, 2, 0) == Outcome::True);
    CHECK(w.world.notifications()[0].text == "Hi Mary of $Family! Bye Mary Sue, Sue.");
    CHECK(run(0x08, 1, 3) == Outcome::False);
    CHECK(w.world.notifications().size() == 1);
    // A text naming no picture shows the stack object's own type, with the object as the extra.
    code.addStrings(kObjectGroup, 0x12D, {"Hi $neighbor of $Family!", " Bye $FullName, $LastName.", "Plain."});
    Instruction plain = dialog(0x08, 0x30);
    plain.operands[13] = 3;
    code.add(kObjectGroup, 0x1000, bhav({plain}));
    w.controller->thread = {};
    w.controller->thread.stackObjectId = 3;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
    const auto& last = w.world.notifications().back();
    CHECK(last.text == "Plain." && last.neighbor == 0 && last.objectType == kChairGuid && last.extra == 3);
}

// "Set Baby Name" asks to name the neighbors in temps 0-3 and waits for the answer once someone shows
// it. Each keeps its place, a temp naming no neighbor counts as 0. OK names them, trimmed of
// spaces and tabs. Namings wait in one list in the order asked, one per object, and show one at a
// time, as in the game. Without anyone showing it the dialog waits a tick and is true.
void setBabyNameWaitsForTheNames() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({dialog(0x17, 0x04)}));
    SmallWorld w;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {9, 10};
    for (const std::int16_t id : hood->neighborIds) {
        hood->neighbors[id].guid = 0x0D000000u | static_cast<std::uint32_t>(id);
        hood->neighbors[id].personData.assign(0xE7, 0);
    }
    w.world.setNeighborhood(hood);
    Vm vm(code, {}, &w.world);
    auto& temps = w.controller->thread.temps;
    auto start = [&](std::int16_t first, std::int16_t second) {
        w.controller->thread = {};
        temps[0] = first;
        temps[1] = second;
        temps[2] = 77;  // not a neighbor
        return vm.run(*w.controller, 0x1000).outcome;
    };
    CHECK(start(9, 10) == Outcome::Sleeping);
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);  // nobody shows it
    w.world.setAsksNames(true);
    CHECK(start(9, 10) == Outcome::Sleeping);
    CHECK((w.world.namesAsked() == std::vector<std::int16_t>{9, 10, 0, 0}));
    CHECK(vm.resume(*w.controller).outcome == Outcome::Sleeping);
    w.world.answerNames(true, {"  Ada\t", "Bo"});
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);
    CHECK(w.world.neighborFirstName(9) == "Ada" && w.world.neighborFirstName(10) == "Bo");
    CHECK(w.world.renamedFirstNames().contains(9) && w.world.renamedFirstNames().contains(10));
    CHECK(w.world.namesAsked().empty());
    CHECK(start(10, 0) == Outcome::Sleeping);
    w.world.answerNames(false, {"Cy"});
    CHECK(vm.resume(*w.controller).outcome == Outcome::False);  // Cancel
    CHECK(w.world.neighborFirstName(10) == "Bo");
    // Requests wait in the order asked and show one at a time. Object 3's shows first.
    w.world.askNames(3, {9});
    CHECK(start(10, 0) == Outcome::Sleeping && w.world.namesAsked() == std::vector<std::int16_t>{9});  // waits its turn
    w.world.answerNames(true, {"Di"});
    CHECK((w.world.namesAsked() == std::vector<std::int16_t>{10, 0, 0, 0}));  // the next one shows
    CHECK(vm.resume(*w.controller).outcome == Outcome::Sleeping);
    w.world.answerNames(true, {"Ed"});
    CHECK(vm.resume(*w.controller).outcome == Outcome::True && w.world.neighborFirstName(10) == "Ed");
    // Object 3 was reset before it took its answer: its next naming takes that answer.
    w.world.askNames(3, {10});
    CHECK(w.world.takeNamesAnswer(3) == std::optional<bool>(true) && w.world.neighborFirstName(9) == "Di");
    // A naming started while its own earlier one shows closes it and asks anew.
    w.world.askNames(3, {9});
    w.world.askNames(3, {10});
    CHECK(w.world.namesAsked() == std::vector<std::int16_t>{10});
    // A removed asker's naming is cancelled.
    w.world.remove(*w.world.find(3));
    CHECK(w.world.namesAsked().empty());
    CHECK(start(0, 0) == Outcome::True);  // none to name
}

void namingPanelsFollowTheFirstSim() {
    using ts2::sim::NamedSim;
    using ts2::sim::namingPanel;
    namespace panel = ts2::sim::naming_panel;
    constexpr std::int16_t kBaby = 1, kAdult = 19, kDog = 1, kSmallDog = 2, kCat = 3, kPlayed = 5, kUnplayed = 0x7D00;
    const auto sim = [](std::int16_t lifeStage, std::int16_t species) {
        NamedSim s;
        s.lifeStage = lifeStage;
        s.species = species;
        s.family = kPlayed;
        s.onLot = true;
        return s;
    };
    const NamedSim baby = sim(kBaby, 0), adult = sim(kAdult, 0);
    CHECK(namingPanel(baby, {}).id == panel::kBaby && !namingPanel(baby, {}).renames);
    CHECK(namingPanel(baby, {true, false, false}).id == panel::kTwins);
    CHECK(namingPanel(baby, {false, true, true}).id == panel::kBaby);
    CHECK(namingPanel(adult, {}).id == panel::kRenamedPerson && namingPanel(adult, {}).renames);
    CHECK(!namingPanel(adult, {true, false, false}).renames);

    CHECK(namingPanel(sim(kBaby, kDog), {}).id == panel::kPuppy);
    CHECK(namingPanel(sim(kBaby, kSmallDog), {true, false, false}).id == panel::kPuppy + 1);
    CHECK(namingPanel(sim(kBaby, kCat), {true, true, false}).id == panel::kKitten + 2);
    CHECK(namingPanel(sim(kBaby, kCat), {false, false, true}).id == panel::kKitten + 3);
    CHECK(namingPanel(sim(kAdult, kDog), {}).id == panel::kRenamedPet);

    NamedSim servo = adult;
    servo.servo = true;
    CHECK(namingPanel(servo, {}).id == panel::kServo && namingPanel(servo, {true, false, false}).id == panel::kServo);

    NamedSim cat = sim(kAdult, kCat);
    cat.spectralCat = true;
    CHECK(namingPanel(cat, {}).id == panel::kRenamedPet);
    cat.family = kUnplayed;
    CHECK(namingPanel(cat, {}).id == panel::kSpectralCat && namingPanel(cat, {}).keepsText);
    cat.family = kPlayed;
    cat.onLot = false;
    CHECK(namingPanel(cat, {}).id == panel::kSpectralCat && !namingPanel(cat, {}).keepsText);
}

void namesNeedLettersAndNoFileMarks() {
    using ts2::sim::takesName;
    CHECK(takesName("Ada") && takesName(" Mary Sue ") && takesName("\"Bo\""));
    CHECK(!takesName("") && !takesName(" \t "));
    CHECK(!takesName("A/B") && !takesName("A\\B") && !takesName("Who?") && !takesName("A;B"));
}

// "Phone Invite" (the Personal Phonebook) asks for a pick among the stack object's array 0 once
// someone shows it, with the title and caption numbers from bytes 13-14 and 6 and the code owner's
// texts. OK is true and leaves only the pick in the array, Cancel is false and leaves the array. Without
// anyone showing it the dialog waits a tick and is true.
void phoneInviteWaitsForThePick() {
    MemoryCodeSource code;
    Instruction in = dialog(0x06, 0x00);
    in.operands[6] = 0x12;
    in.operands[13] = 0x15;
    code.add(kObjectGroup, 0x1000, bhav({in}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    w.world.find(3)->arrays = {{195, 194, 55, 54, 48}};
    auto start = [&] {
        w.controller->thread = {};
        w.controller->thread.stackObjectId = 3;
        return vm.run(*w.controller, 0x1000).outcome;
    };
    CHECK(start() == Outcome::Sleeping);
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);  // nobody shows it
    w.world.setAsksPhoneBook(true);
    CHECK(start() == Outcome::Sleeping);
    const auto* asked = w.world.phoneBookAsked();
    CHECK(asked != nullptr && asked->asker == w.controller->id);
    CHECK((asked->neighbors == std::vector<std::int16_t>{195, 194, 55, 54, 48}));
    CHECK(asked->title == 0x15 && asked->caption == 0x12 && asked->textGroup == kObjectGroup);
    CHECK(vm.resume(*w.controller).outcome == Outcome::Sleeping);
    w.world.answerPhoneBook(std::int16_t{55});
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);
    CHECK((w.world.find(3)->arrays[0] == std::vector<std::int16_t>{55}));
    CHECK(w.world.phoneBookAsked() == nullptr);
    CHECK(start() == Outcome::Sleeping);
    w.world.answerPhoneBook(std::nullopt);
    CHECK(vm.resume(*w.controller).outcome == Outcome::False);  // Cancel
    CHECK((w.world.find(3)->arrays[0] == std::vector<std::int16_t>{55}));
    // Requests show one at a time, and a removed asker's request goes.
    w.world.askPhoneBook({3, {1}, 0, 0, 0});
    CHECK(start() == Outcome::Sleeping && w.world.phoneBookAsked()->asker == 3);  // waits its turn
    w.world.remove(*w.world.find(3));
    CHECK(w.world.phoneBookAsked() != nullptr && w.world.phoneBookAsked()->asker == w.controller->id);
    ts2::sim::World::SnapshotRequest picture;
    picture.asker = w.controller->id;
    w.world.askSnapshot(picture);
    w.world.askNovel({w.controller->id});
    CHECK(w.world.snapshotAsked() != nullptr && w.world.novelAsked() != nullptr);
    w.world.remove(*w.controller);
    CHECK(w.world.phoneBookAsked() == nullptr && w.world.snapshotAsked() == nullptr && w.world.novelAsked() == nullptr);
}

// "Where would you like to go?" (type 0x1E) asks once someone shows it, for the current
// neighborhood (global 0x28). OK puts the neighborhood in temp 0 and the lot in temp 1 and is
// true, Cancel is false and leaves the temps. Without anyone showing it the dialog is true.
void destinationWaitsForThePick() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({dialog(0x1E, 0x00)}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    vm.globals[0x28] = 2;
    auto start = [&] {
        w.controller->thread = {};
        w.controller->thread.temps[0] = 7;
        w.controller->thread.temps[1] = 8;
        return vm.run(*w.controller, 0x1000).outcome;
    };
    CHECK(start() == Outcome::Sleeping);
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);  // nobody shows it
    CHECK(w.controller->thread.temps[0] == 7 && w.controller->thread.temps[1] == 8);
    w.world.setAsksDestination(true);
    CHECK(start() == Outcome::Sleeping);
    const auto* asked = w.world.destinationAsked();
    CHECK(asked != nullptr && asked->asker == w.controller->id && asked->places.empty());
    CHECK(vm.resume(*w.controller).outcome == Outcome::Sleeping);
    w.world.answerDestination(ts2::sim::World::Destination{2, 31});
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);
    CHECK(w.controller->thread.temps[0] == 2 && w.controller->thread.temps[1] == 31);
    CHECK(start() == Outcome::Sleeping);
    w.world.answerDestination(std::nullopt);
    CHECK(vm.resume(*w.controller).outcome == Outcome::False);  // Cancel
    CHECK(w.controller->thread.temps[0] == 7 && w.controller->thread.temps[1] == 8);
}

std::shared_ptr<ts2::sim::SavedNeighborhood> hoodWithPlaces() {
    using ts2::nhoodid::NeighborhoodId;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    std::map<std::int32_t, NeighborhoodId> all;
    std::map<std::string, std::vector<std::int32_t>> lists;
    const auto add = [&](std::int32_t id, std::int32_t type, std::int32_t pack, std::int32_t flags) {
        NeighborhoodId record;
        record.prefix = "N001";
        record.id = id;
        record.type = type;
        record.pack = pack;
        record.flags = flags;
        all[id] = record;
        lists["N001"].push_back(id);
    };
    add(1, 1, 0, 0);
    add(2, 2, 1, 0);
    add(3, 3, 2, 0);
    add(4, 5, 10, 0);
    add(5, 4, 13, 4);
    add(6, 4, 6, 4);
    add(7, 4, 3, 8);
    add(8, 4, 16, 4);
    hood->allNeighborhoods = std::make_shared<const std::map<std::int32_t, NeighborhoodId>>(std::move(all));
    hood->neighborhoodLists = std::make_shared<const std::map<std::string, std::vector<std::int32_t>>>(std::move(lists));
    const auto lot = [&](std::int32_t id, std::int32_t in, std::uint8_t type) {
        hood->lotTypes[id] = type;
        hood->lotNeighborhoods[id] = in;
    };
    lot(10, 1, 0);
    lot(11, 1, 1);
    lot(12, 1, 1);
    lot(20, 2, 1);
    lot(30, 3, 1);
    lot(40, 4, 5);
    lot(41, 4, 1);
    lot(42, 4, 6);
    lot(43, 4, 0);
    lot(50, 5, 7);
    lot(51, 5, 7);
    lot(80, 8, 10);
    lot(81, 8, 1);
    lot(82, 8, 0);
    lot(13, 1, 10);
    hood->lotHobbies = {{50, 1u}, {51, 2u}};
    hood->lotOwners[43] = 9;
    hood->neighbors[9].personData.assign(0x40, 0);
    hood->neighbors[9].personData[0x3D] = 6;
    hood->familyLots = {{6, 10}};
    hood->familyCurrentLots = {{6, 10}};
    hood->familyVacationLots = {{6, 0}};
    hood->familyNames = {{6, "Travers"}};
    return hood;
}

using Places = std::vector<std::pair<std::int32_t, std::vector<std::int32_t>>>;

Places placesFrom(std::int32_t lot, const ts2::sim::World::DestinationQuery& query, bool lodging = false) {
    auto hood = hoodWithPlaces();
    if (lodging) {
        hood->familyVacationLots[6] = 40;
    }
    ts2::sim::World world;
    world.setNeighborhood(hood);
    world.setLotNumber(lot);
    Places out;
    for (const auto& place : world.placesToVisit(query)) {
        out.emplace_back(place.neighborhood, place.lots);
    }
    return out;
}

void tripsLeadToOtherNeighborhoods() {
    ts2::sim::World::DestinationQuery query;
    query.family = 6;
    CHECK((placesFrom(11, query) == Places{{1, {12}}, {3, {30}}}));
    CHECK((placesFrom(20, query) == Places{{1, {11, 12}}, {2, {}}, {3, {30}}}));
    query.type = 3;
    CHECK((placesFrom(11, query) == Places{{3, {30}}}));
    query.type = 0;
    query.hobbyMember = true;
    query.hobbies = 2;
    CHECK((placesFrom(11, query) == Places{{1, {12}}, {3, {30}}, {5, {51}}}));
    query.hobbyMember = false;
    query.witch = true;
    CHECK((placesFrom(11, query) == Places{{1, {12}}, {3, {30}}, {8, {80, 81}}}));
    CHECK((placesFrom(41, query) == Places{{4, {40, 43}}}));
    query.grave = true;
    for (const auto& place : placesFrom(11, query)) {
        CHECK(place.first != 8);
    }
}

void tripsOnVacationStayThere() {
    ts2::sim::World::DestinationQuery query;
    query.family = 6;
    CHECK((placesFrom(41, query) == Places{{4, {40, 43}}}));
    CHECK((placesFrom(41, query, true) == Places{{4, {40}}}));
    query.secretLotMap = true;
    CHECK((placesFrom(40, query, true) == Places{{4, {41, 42}}}));
}

void householdsEndTheirVisitAsTheyLeave() {
    const auto leaves = [](std::int32_t vacation, std::int32_t lot, std::int32_t to, bool marked, std::int32_t current) {
        auto hood = hoodWithPlaces();
        hood->familyVacationLots[6] = vacation;
        hood->familyCurrentLots[6] = lot;
        ts2::sim::World world;
        world.setNeighborhood(hood);
        world.setLotNumber(lot);
        world.setLotFlags(lot, 0x40, true);
        world.setLotTrip({true, true, 1, 10});
        world.requestTravel(to, 1, 1, 0);
        return ((world.lotChanges().at(lot).flagsSet & 0x40) != 0) == marked && world.familyLotIds(6)->current == current;
    };
    CHECK(leaves(0, 12, 10, false, 10));
    CHECK(leaves(0, 12, 11, false, 10));
    CHECK(leaves(40, 40, 41, true, 40));
    CHECK(leaves(40, 40, 10, false, 10));
    CHECK(leaves(43, 43, 41, true, 43));
    CHECK(leaves(43, 43, 10, false, 10));
}

void aTripThatCannotBeMadeChangesNothing() {
    auto hood = hoodWithPlaces();
    hood->familyVacationLots[6] = 40;
    hood->familyCurrentLots[6] = 40;
    ts2::sim::World world;
    world.setNeighborhood(hood);
    world.setLotNumber(40);
    world.setLotFlags(40, 0x40, true);
    world.setLotTrip({true, true, 1, 10});
    world.requestTravel(10, 1, 1, 0);
    world.requestTravel(10, 1, 1, 0);
    CHECK(world.tripEnded() && world.familyLotIds(6)->current == 10 && !world.lotVisited(40));
    world.cancelTravel();
    CHECK(!world.tripEnded() && world.lotTrip().onTrip && world.familyLotIds(6)->current == 40 && world.lotVisited(40));
}

void householdsAreAtTheLotTheyVisit() {
    auto hood = hoodWithPlaces();
    hood->lotTypes[10] = 0;
    hood->lotOwners[12] = 9;
    const auto arrives = [&](std::int32_t lot, std::int32_t vacation, bool vacationPlace) {
        ts2::sim::World world;
        hood->familyVacationLots[6] = vacation;
        world.setNeighborhood(hood);
        world.setLotNumber(lot);
        world.setLotType(hood->lotTypes.at(lot));
        ts2::sim::World::LotTrip trip{true, false, 1, 10};
        trip.ownsLot = world.tripOwnsLot(trip);
        world.setLotTrip(trip);
        CHECK(!world.resumedTrip(true, vacationPlace));
        world.arriveOnLot(vacationPlace);
        const auto lots = *world.familyLotIds(6);
        const auto changes = world.lotChanges().find(lot);
        const bool marked = changes != world.lotChanges().end() && (changes->second.flagsSet & 0x40) != 0;
        CHECK(world.resumedTrip(true, vacationPlace).has_value() == marked);
        return std::array<std::int32_t, 3>{lots.current, lots.vacation, marked ? 1 : 0};
    };
    CHECK((arrives(12, 0, false) == std::array<std::int32_t, 3>{12, 0, 1}));
    CHECK((arrives(11, 0, false) == std::array<std::int32_t, 3>{10, 0, 0}));
    CHECK((arrives(41, 40, true) == std::array<std::int32_t, 3>{40, 40, 0}));
    CHECK((arrives(43, 0, true) == std::array<std::int32_t, 3>{43, 43, 1}));

    hood->visitedLots = {12};
    ts2::sim::World world;
    world.setNeighborhood(hood);
    world.setLotNumber(12);
    world.setLotType(1);
    const auto trip = world.resumedTrip(false, false);
    CHECK(trip && trip->onTrip && trip->ownsLot && trip->homeLot == 10 && trip->homeNeighborhood == 1);
    world.setLotTrip(*trip);
    world.endLotVisit(true);
    CHECK(!world.resumedTrip(false, false));

    hood->familyVacationLots[6] = 40;
    ts2::sim::World home;
    home.setNeighborhood(hood);
    home.setLotNumber(10);
    home.setLotType(0);
    home.arriveOnLot(false);
    CHECK(home.familyLotIds(6)->vacation == 0);
}

void visitsGoOnWhenTheirLotOpens() {
    struct Opened {
        std::int32_t lot = 0;
        bool visited = false, travelling = false, vacationPlace = true;
    };
    auto hood = hoodWithPlaces();
    const auto goesOn = [&hood](const Opened& opened, std::int32_t neighborhood = 1) {
        hood->visitedLots.clear();
        if (opened.visited) {
            hood->visitedLots.insert(opened.lot);
        }
        ts2::sim::World world;
        world.setNeighborhood(hood);
        world.setLotNumber(opened.lot);
        world.setLotType(hood->lotTypes.at(opened.lot));
        const auto trip = world.resumedTrip(opened.travelling, opened.vacationPlace);
        CHECK(!trip || (trip->onTrip && trip->ownsLot && trip->homeNeighborhood == neighborhood));
        return trip ? trip->homeLot : 0;
    };
    CHECK(goesOn({40}) == 0);
    hood->familyCurrentLots[6] = 40;
    CHECK(goesOn({40}) == 10 && goesOn({40, true}) == 10 && goesOn({40, false, true}) == 0);
    CHECK(goesOn({43}) == 0);
    hood->familyCurrentLots[6] = 43;
    CHECK(goesOn({43}) == 10 && goesOn({43, false, false, false}) == 0 && goesOn({43, false, true}) == 0);
    CHECK(goesOn({43, true, false, false}) == 10 && goesOn({43, true, true}) == 10);
    hood->lotOwners.erase(43);
    CHECK(goesOn({43}) == 0 && goesOn({43, true}) == 0);
    hood->familyCurrentLots[6] = 12;
    CHECK(goesOn({12, true}) == 0);
    hood->lotOwners[12] = 9;
    CHECK(goesOn({12}) == 0 && goesOn({12, true}) == 10);
    hood->familyCurrentLots[6] = 42;
    CHECK(goesOn({42, true}) == 0);
    hood->familyCurrentLots[6] = 40;
    hood->familyLots[6] = 30;
    CHECK(goesOn({40}, 3) == 30);
    for (const std::int32_t home : {99, 0, 40}) {
        hood->familyLots[6] = home;
        CHECK(goesOn({40}) == 0);
    }
    hood->familyLots[6] = 10;
    hood->neighbors[9].personData[0x3D] = 7;
    CHECK(goesOn({12, true}) == 0);
}

void householdsOwnTheirVacationHome() {
    const auto owns = [](std::int32_t lot, std::int32_t home) {
        const auto hood = hoodWithPlaces();
        hood->lotOwners[40] = 9;
        ts2::sim::World world;
        world.setNeighborhood(hood);
        world.setLotNumber(lot);
        world.setLotType(hood->lotTypes.at(lot));
        return world.tripOwnsLot({true, false, 1, home});
    };
    CHECK(owns(43, 10) && !owns(43, 20) && !owns(43, 0) && !owns(41, 10) && !owns(40, 10));
}

void gravesMoveToAnyNeighborhood() {
    ts2::sim::World::DestinationQuery query;
    query.family = 6;
    query.grave = true;
    CHECK((placesFrom(11, query) == Places{{1, {12}}, {2, {20}}, {3, {30}}, {4, {40, 43}}}));
}

Places lodgingFrom(std::int32_t lot, bool ownsHome) {
    auto hood = hoodWithPlaces();
    if (!ownsHome) {
        hood->lotOwners.clear();
    }
    ts2::sim::World world;
    world.setNeighborhood(hood);
    world.setLotNumber(lot);
    Places out;
    for (const auto& place : world.lodgingToBook(6)) {
        out.emplace_back(place.neighborhood, place.lots);
    }
    return out;
}

void vacationsOfferHotelsAndOwnedHomes() {
    CHECK((lodgingFrom(11, true) == Places{{4, {40, 43}}}));
    CHECK((lodgingFrom(11, false) == Places{{4, {40}}}));
    CHECK((lodgingFrom(41, true) == Places{{4, {40, 43}}}));
    CHECK((lodgingFrom(40, true) == Places{{4, {43}}}));
}

void lotsOnSaleAndOwned() {
    using Kind = ts2::sim::World::DestinationRequest::Kind;
    auto hood = hoodWithPlaces();
    hood->lotTypes[44] = 0;
    hood->lotNeighborhoods[44] = 4;
    hood->lotOwners[12] = 8;
    hood->lotOwners[30] = 9;
    ts2::sim::World world;
    world.setNeighborhood(hood);
    world.setLotNumber(11);
    const auto from = [&](Kind kind, std::int16_t neighbor) {
        Places out;
        for (const auto& place : world.lotsToDeal(kind, neighbor)) {
            out.emplace_back(place.neighborhood, place.lots);
        }
        return out;
    };
    CHECK((from(Kind::BuyCommunityLot, 9) == Places{{1, {11, 12}}, {3, {}}}));
    CHECK((from(Kind::BuyCommunityLot, 7) == Places{{1, {11, 12}}, {3, {30}}}));
    CHECK((from(Kind::BuyVacationHome, 9) == Places{{4, {44}}}));
    CHECK((from(Kind::OwnLot, 9) == Places{{1, {}}, {3, {30}}, {4, {43}}}));
    CHECK((from(Kind::TransferLot, 8) == Places{{1, {12}}, {3, {}}, {4, {}}}));
    world.setLotNumber(30);
    CHECK((from(Kind::OwnLot, 9) == Places{{1, {}}, {3, {}}, {4, {43}}}));
    CHECK(from(Kind::Anywhere, 9).size() == 8);
}

void lotDealsWaitForThePick() {
    using Kind = ts2::sim::World::DestinationRequest::Kind;
    MemoryCodeSource code;
    const std::pair<std::uint8_t, Kind> windows[] = {{std::uint8_t{0x25}, Kind::BuyCommunityLot}, {std::uint8_t{0x43}, Kind::BuyVacationHome},
                                                     {std::uint8_t{0x27}, Kind::OwnLot}, {std::uint8_t{0x26}, Kind::TransferLot}};
    std::uint16_t tree = 0x1000;
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    for (const auto& [type, kind] : windows) {
        code.add(kObjectGroup, tree, bhav({dialog(type, 0x00)}));
        const auto start = [&] {
            w.controller->thread = {};
            w.controller->thread.temps[0] = 7;
            return vm.run(*w.controller, tree).outcome;
        };
        w.world.setAsksDestination(false);
        CHECK(start() == Outcome::Sleeping);
        CHECK(vm.resume(*w.controller).outcome == Outcome::False);
        w.world.setAsksDestination(true);
        CHECK(start() == Outcome::Sleeping);
        CHECK(w.world.destinationAsked() != nullptr && w.world.destinationAsked()->kind == kind);
        w.world.answerDestination(ts2::sim::World::Destination{3, 30});
        CHECK(vm.resume(*w.controller).outcome == Outcome::True);
        CHECK(w.controller->thread.temps[0] == 3 && w.controller->thread.temps[1] == 30);
        ++tree;
    }
}

void arrivalsPickALotThatFits() {
    auto hood = hoodWithPlaces();
    ts2::sim::World world;
    world.setNeighborhood(hood);
    world.setLotNumber(10);
    const auto town = world.arrivalLots(1, 6);
    CHECK(!town.lodging && (town.lots == std::vector<std::int32_t>{11, 12}));
    const auto away = world.arrivalLots(4, 6);
    CHECK(away.lodging && (away.lots == std::vector<std::int32_t>{40, 43}));
    hood->familyVacationLots[6] = 40;
    const auto lodged = world.arrivalLots(4, 6);
    CHECK(!lodged.lodging && (lodged.lots == std::vector<std::int32_t>{41}));
}

void vacationPlannerWaitsForThePlan() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({dialog(0x45, 0x00)}));
    code.add(kObjectGroup, 0x1001, bhav({dialog(0x4C, 0x00)}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    vm.globals[0x22] = 5;
    w.world.find(3)->arrays = {{195, 48, 55}};
    auto start = [&](std::uint16_t tree) {
        w.controller->thread = {};
        w.controller->thread.stackObjectId = 3;
        w.controller->thread.temps[0] = 77;
        return vm.run(*w.controller, tree).outcome;
    };
    CHECK(start(0x1000) == Outcome::Sleeping);
    CHECK(vm.resume(*w.controller).outcome == Outcome::False);
    w.world.setAsksTripPlan(true);
    CHECK(start(0x1000) == Outcome::Sleeping);
    const auto* asked = w.world.tripPlanAsked();
    CHECK(asked != nullptr && !asked->honeymoon && asked->today == 5);
    CHECK((asked->friends == std::vector<std::int16_t>{195, 48, 55}));
    CHECK(vm.resume(*w.controller).outcome == Outcome::Sleeping);
    w.world.answerTripPlan(ts2::sim::World::TripPlan{{55, 48}, 6, 4, 12345});
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);
    const auto& temps = w.controller->thread.temps;
    CHECK(temps[0] == 6 && temps[1] == 4 && temps[2] == 2345 && temps[3] == 1);
    CHECK((w.world.find(3)->arrays[0] == std::vector<std::int16_t>{55, 48}));
    CHECK(start(0x1000) == Outcome::Sleeping);
    w.world.answerTripPlan(std::nullopt);
    CHECK(vm.resume(*w.controller).outcome == Outcome::False);
    CHECK(start(0x1001) == Outcome::Sleeping);
    CHECK(w.world.tripPlanAsked() != nullptr && w.world.tripPlanAsked()->honeymoon);
    w.world.answerTripPlan(ts2::sim::World::TripPlan{{}, 0, 7, 0});
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);
    CHECK(w.controller->thread.temps[0] == 7);
}

void mementosFillTheSuitcase() {
    using ts2::content::suitcaseFor;
    using ts2::content::travelerRank;
    CHECK(suitcaseFor(0) == 0 && suitcaseFor(11) == 0 && suitcaseFor(12) == 1 && suitcaseFor(22) == 1 && suitcaseFor(23) == 2);
    CHECK(suitcaseFor(33) == 2 && suitcaseFor(34) == 3 && suitcaseFor(44) == 3 && suitcaseFor(45) == 4);
    const std::vector<int> steps{0, 2, 5, 8, 10, 12, 15, 20, 30, 40, 42};
    CHECK(travelerRank(steps, 0) == 0 && travelerRank(steps, 1) == 0 && travelerRank(steps, 2) == 1 && travelerRank(steps, 41) == 9);
    CHECK(travelerRank(steps, 45) == 10 && travelerRank({}, 5) == 0);
}

void aspirationsArePickedOnGrowingUp() {
    namespace lb = ts2::sim::lifetime_benefits;
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({dialog(0x18, 0x00)}));
    code.add(kObjectGroup, 0x1001, bhav({dialog(0x22, 0x00)}));
    SmallWorld w;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighbors[48].guid = 0x51515151;
    w.world.setNeighborhood(hood);
    Vm vm(code, {}, &w.world);
    auto& person = *w.world.find(5);
    CHECK(person.isPerson() && w.world.neighborIdOf(person) == 48);
    person.personData[0x2E] = 0x40;
    const auto start = [&](std::uint16_t tree, std::int16_t neighbor) {
        w.controller->thread = {};
        w.controller->thread.stackObjectId = neighbor;
        return vm.run(*w.controller, tree).outcome;
    };
    CHECK(start(0x1000, 48) == Outcome::Sleeping && w.world.aspirationAsked() == nullptr);
    CHECK(vm.resume(*w.controller).outcome == Outcome::True && person.personData[0x2E] == 0x40);
    w.world.setAsksAspiration(true);
    CHECK(start(0x1000, 77) == Outcome::True);
    CHECK(start(0x1000, 48) == Outcome::Sleeping);
    const auto* asked = w.world.aspirationAsked();
    CHECK(asked != nullptr && asked->neighbor == 48 && !asked->turnOnsOnly);
    CHECK(vm.resume(*w.controller).outcome == Outcome::Sleeping);
    w.world.answerAspiration(ts2::sim::World::AspirationPick{4, {1, 15, 34}});
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);
    CHECK(person.personData[0x2E] == 4 && (*w.world.neighborPersonData(48))[0x2E] == 4);
    CHECK(person.personData[0xB6] == 1 && person.personData[0xB7] == 1 && person.personData[0xC9] == 0);
    CHECK(person.personData[0xB8] == 0 && person.personData[0xB9] == 0 && person.personData[0xCA] == 8);
    auto token = std::make_shared<ts2::sim::InventoryToken>(ts2::sim::InventoryToken{0x53D08989, 0, 0, 0, 0, {0x10}});
    w.world.inventory(ts2::sim::InventoryKind::Neighbor, 48)->singular = {token};
    CHECK(lb::secondaryFlag(w.world, 48) == 0x10);
    lb::setPrimary(w.world, person, 48, 2);
    CHECK(person.personData[0x2E] == 0x12 && token->properties[0] == 0x10);
    CHECK(start(0x1001, 48) == Outcome::Sleeping && w.world.aspirationAsked()->turnOnsOnly);
    w.world.answerAspiration(ts2::sim::World::AspirationPick{0x10, {2, 3, 4}});
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);
    CHECK(person.personData[0x2E] == 0x10 && token->properties[0] == -1 && person.personData[0xB6] == 6);
}

void benefitsAreGivenByTheGlobalSimObject() {
    namespace lb = ts2::sim::lifetime_benefits;
    MemoryCodeSource code;
    auto give = bhav({expr(owner::kMyData, 0x20, op::kAdd, owner::kParam, 0, 1, E),
                      expr(owner::kMyData, 0x20, op::kAdd, owner::kParam, 1, T, E)}, 4);
    give.name = "CT - GiveBenefits";
    code.add(lb::kControllerGroup, 0x1012, std::move(give));
    SmallWorld w;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighbors[48].guid = 0x51515151;
    w.world.setNeighborhood(hood);
    Vm vm(code, {}, &w.world);
    auto& person = *w.world.find(5);
    auto& runs = *w.world.find(3);
    person.personData[0xD9] = 9;
    const int before = runs.data[0x20], own = person.data[0x20];
    lb::Tables tables;
    tables.translation = {0, 1, 2};
    lb::State state;
    state.sim = 5;
    state.neighbor = 48;
    state.points = 6;
    state.pending = {0, 2, 1, 0, 0};
    lb::accept(w.world, vm, code, tables, state);
    CHECK(runs.data[0x20] == before && person.personData[0xDA] == 3);
    const auto& tokens = w.world.inventory(ts2::sim::InventoryKind::Neighbor, 48)->singular;
    CHECK(tokens.size() == 1 && tokens[0]->properties[3] == 2 && tokens[0]->properties[4] == 1);

    runs.definition.fields[0x2A] = 1;
    lb::accept(w.world, vm, code, tables, state);
    CHECK(runs.data[0x20] == before + 3 * 48 + 5 && person.data[0x20] == own);
}

void pricesAndWagesAreSet() {
    using ts2::sim::DataValue;
    using Request = ts2::sim::World::PriceRequest;
    CHECK(ts2::content::priceAt(250, 1.15f) == 288 && ts2::content::priceAt(200, 0.5f) == 100);
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({dialog(0x28, 0x00)}));
    code.add(kObjectGroup, 0x1001, bhav({dialog(0x30, 0x00)}));
    code.addConstants(ts2::sim::kGlobalGroup, 0x0158, {-50, -20, 5, 15, 25, 50, 100});
    code.addConstants(ts2::sim::kGlobalGroup, 0x015F, {25, 50, 75, 100, 125, 150, 175});
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    auto& thing = *w.world.find(5);
    auto& table = thing.dataTables[1].values;
    table[DataValue::ofInt(1)] = DataValue::ofInt(230);
    table[DataValue::ofInt(2)] = DataValue::ofInt(200);
    const auto start = [&](std::uint16_t tree, std::int16_t temp0, std::int16_t temp1) {
        w.controller->thread = {};
        w.controller->thread.stackObjectId = 5;
        w.controller->thread.temps[0] = temp0;
        w.controller->thread.temps[1] = temp1;
        return vm.run(*w.controller, tree).outcome;
    };
    const auto& temps = w.controller->thread.temps;
    CHECK(start(0x1000, 1, 1) == Outcome::Sleeping && vm.resume(*w.controller).outcome == Outcome::False);
    w.world.setAsksPrice(true);
    CHECK(start(0x1000, 1, 1) == Outcome::Sleeping);
    const auto* asked = w.world.priceAsked();
    CHECK(asked != nullptr && asked->kind == Request::Kind::Price && asked->object == 5 && asked->level == 4);
    CHECK(asked->price == 230 && asked->base == 200);
    CHECK(vm.resume(*w.controller).outcome == Outcome::Sleeping);
    w.world.answerPrice(ts2::sim::World::PriceAnswer{ts2::content::kCustomPrice, 12345});
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);
    CHECK(temps[0] == 1 && temps[1] == 2345 && thing.dataTablesChanged);
    CHECK(table[DataValue::ofInt(1)] == DataValue::ofInt(12345));
    CHECK(start(0x1000, 1, 1) == Outcome::Sleeping && w.world.priceAsked()->level == ts2::content::kCustomPrice);
    w.world.answerPrice(std::nullopt);
    CHECK(vm.resume(*w.controller).outcome == Outcome::False && table[DataValue::ofInt(1)] == DataValue::ofInt(12345));
    CHECK(start(0x1000, 0, 0) == Outcome::Sleeping);
    asked = w.world.priceAsked();
    CHECK(asked->kind == Request::Kind::Markup && asked->level == 4 && asked->price == 230);
    w.world.answerPrice(ts2::sim::World::PriceAnswer{6, 300});
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);
    CHECK(temps[0] == 50 && table[DataValue::ofInt(1)] == DataValue::ofInt(12345));
    CHECK(start(0x1001, 4, 20) == Outcome::Sleeping);
    asked = w.world.priceAsked();
    CHECK(asked->kind == Request::Kind::Wage && asked->level == 5 && asked->price == 25 && asked->base == 20);
    w.world.answerPrice(ts2::sim::World::PriceAnswer{7, 35});
    CHECK(vm.resume(*w.controller).outcome == Outcome::True && temps[0] == 6);
}

void majorsArePicked() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({dialog(0x1A, 0x00)}));
    SmallWorld w;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighbors[48].guid = 0x51515151;
    w.world.setNeighborhood(hood);
    Vm vm(code, {}, &w.world);
    auto& person = *w.world.find(5);
    w.world.neighborPersonData(48)->resize(0x100, 0);
    const auto start = [&](std::int16_t neighbor) {
        w.controller->thread = {};
        w.controller->thread.stackObjectId = neighbor;
        return vm.run(*w.controller, 0x1000).outcome;
    };
    CHECK(start(48) == Outcome::Sleeping && vm.resume(*w.controller).outcome == Outcome::False);
    w.world.setAsksMajor(true);
    CHECK(start(0) == Outcome::False);
    CHECK(start(48) == Outcome::Sleeping && w.world.majorAsked() != nullptr && w.world.majorAsked()->neighbor == 48);
    CHECK(vm.resume(*w.controller).outcome == Outcome::Sleeping);
    w.world.answerMajor(0x8E97BF31u);
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);
    CHECK(static_cast<std::uint16_t>(person.personData[0xAA]) == 0xBF31 && static_cast<std::uint16_t>(person.personData[0xAB]) == 0x8E97);
    CHECK(static_cast<std::uint16_t>((*w.world.neighborPersonData(48))[0xAB]) == 0x8E97);
    CHECK(start(48) == Outcome::Sleeping);
    w.world.answerMajor(std::nullopt);
    CHECK(vm.resume(*w.controller).outcome == Outcome::False && static_cast<std::uint16_t>(person.personData[0xAA]) == 0xBF31);
}

void restaurantMenusArePicked() {
    MemoryCodeSource code;
    auto in = dialog(0x33, 0x00);
    in.operands[6] = 1;
    in.operands[13] = 2;
    in.operands[3] = 3;
    in.operands[4] = 4;
    code.add(kObjectGroup, 0x1000, bhav({in}));
    code.addStrings(kObjectGroup, 0x12D, {"Menu", "Off", "On", "Skill"});
    SmallWorld w;
    auto& holder = *w.controller;
    holder.arrays = {{2, 3, 4}, {0, 1, 1}, {7, 3, 7}};
    Vm vm(code, {}, &w.world);
    const auto start = [&](std::int16_t menu, std::int16_t skills) {
        holder.thread = {};
        holder.thread.temps[0] = holder.id;
        holder.thread.temps[2] = menu;
        holder.thread.temps[3] = skills;
        return vm.run(holder, 0x1000).outcome;
    };
    CHECK(start(1, 1) == Outcome::Sleeping && vm.resume(holder).outcome == Outcome::False && holder.arrays[0].size() == 3);
    w.world.setAsksSimPicker(true);
    CHECK(start(1, 1) == Outcome::Sleeping && w.world.simPickerAsked() != nullptr && w.world.simPickerAsked()->menu);
    const auto menu = *w.world.simPickerAsked()->menu;
    CHECK(menu.title == "Menu" && menu.off == "Off" && menu.on == "On" && menu.skill == "Skill" && menu.dishes.size() == 2);
    CHECK(!menu.dishes[0].onMenu && menu.dishes[0].skill == 7 && menu.dishes[1].onMenu && menu.dishes[1].skill == 3);
    w.world.answerSimPicker(std::vector<std::int16_t>{3});
    CHECK(vm.resume(holder).outcome == Outcome::True && holder.arrays[0] == std::vector<std::int16_t>{3});
    holder.arrays[1].clear();
    CHECK(start(1, 0) == Outcome::Sleeping && w.world.simPickerAsked()->menu->dishes.empty() && w.world.simPickerAsked()->menu->skill.empty());
    w.world.answerSimPicker(std::nullopt);
    CHECK(vm.resume(holder).outcome == Outcome::False && holder.arrays[0].size() == 1);
}

void madeObjectsAreNamed() {
    MemoryCodeSource code;
    Instruction in = dialog(0x54, 0x00);
    in.operands[6] = 1;
    in.operands[13] = 2;
    code.add(kObjectGroup, 0x1000, bhav({in}));
    code.addStrings(kObjectGroup, 0x12D, {"Customize Novel", " by $Object"});
    in.operands[5] = 0x23;
    code.add(kObjectGroup, 0x1001, bhav({in}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    const auto start = [&] {
        w.controller->thread = {};
        w.controller->thread.stackObjectId = 3;
        return vm.run(*w.controller, 0x1000).outcome;
    };
    const auto novel = [&]() -> ts2::sim::SimObject& { return *w.world.find(3); };
    CHECK(start() == Outcome::Sleeping && vm.resume(*w.controller).outcome == Outcome::True);
    CHECK(novel().dataTables.empty());
    w.world.setAsksNaming(true);
    CHECK(start() == Outcome::Sleeping && w.world.namingAsked() != nullptr);
    CHECK(w.world.namingAsked()->title == "Customize Novel");
    w.world.answerNaming(std::nullopt);
    CHECK(vm.resume(*w.controller).outcome == Outcome::False && novel().dataTables.empty());
    ts2::sim::setOwnTexts(novel(), "Draft", "");
    CHECK(start() == Outcome::Sleeping && w.world.namingAsked()->name == "Draft");
    w.world.answerNaming(ts2::sim::World::NamingAnswer{"Dune", "Sand."});
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);
    CHECK(ts2::sim::ownName(novel()) == "Dune by Draft" && ts2::sim::ownDescription(novel()) == "Sand.");
    w.controller->thread = {};
    w.controller->thread.stackObjectId = 3;
    CHECK(vm.run(*w.controller, 0x1001).outcome == Outcome::Sleeping && w.world.namingAsked()->product);
    CHECK(w.world.namingAsked()->title.empty() && w.world.namingAsked()->object == 3);
    w.world.answerNaming(ts2::sim::World::NamingAnswer{"Kite", ""});
    CHECK(vm.resume(*w.controller).outcome == Outcome::True && ts2::sim::ownName(novel()) == "Kite");
    CHECK(novel().dataTablesChanged && novel().dataTables.find(1)->second.name == "Sales Info");
}

void novelsGetAPlotAndACover() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({dialog(0x53, 0x00)}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    const auto start = [&] {
        w.controller->thread = {};
        return vm.run(*w.controller, 0x1000).outcome;
    };
    CHECK(start() == Outcome::Sleeping && w.world.novelAsked() == nullptr);
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);
    w.world.setAsksNovel(true);
    CHECK(start() == Outcome::Sleeping && w.world.novelAsked() != nullptr);
    w.world.answerNovel(std::nullopt);
    CHECK(vm.resume(*w.controller).outcome == Outcome::False && w.world.novelAsked() == nullptr);
    CHECK(start() == Outcome::Sleeping);
    w.world.answerNovel(ts2::sim::World::NovelPlot{{3, 44, 3, 1, 17}, 6});
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);
    const auto& temps = w.controller->thread.temps;
    CHECK(temps[0] == 3 && temps[1] == 44 && temps[2] == 3 && temps[3] == 1 && temps[4] == 17 && temps[5] == 6);
}

void bugBoxesShowACollection() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({dialog(0x51, 0x00)}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    w.world.setAsksBugBox(true);
    w.controller->thread = {};
    w.controller->thread.temps[0] = 12;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::Sleeping);
    CHECK(w.world.bugBoxAsked() != nullptr && w.world.bugBoxAsked()->neighbor == 12);
    CHECK(vm.resume(*w.controller).outcome == Outcome::Sleeping);
    w.world.answerBugBox(true);
    CHECK(vm.resume(*w.controller).outcome == Outcome::True && w.world.bugBoxAsked() == nullptr);
}

void synthesizerSongsAreKept() {
    SmallWorld w;
    CHECK(ts2::sim::synth_songs::save(w.world, 5, {"Kite", {3, 4, 5}, 2}));
    auto& table = w.world.neighborDataTables(5)[6];
    const auto at = [&](int key) { return table.values[ts2::sim::DataValue::ofInt(key)]; };
    CHECK(table.name == "ModularSynthSong" && at(0).i == 1 && at(1).s == "Kite" && at(2).i == 3 && at(4).i == 5 && at(5).i == 2);
    for (int i = 1; i < 22; ++i) {
        CHECK(ts2::sim::synth_songs::save(w.world, 5, {"More", {}, 1}));
    }
    CHECK(!ts2::sim::synth_songs::save(w.world, 5, {"Too many", {}, 1}));
    CHECK(at(0).i == 22 && at(106).s == "More" && w.world.neighborDataTablesChanged(5));
}

void songNamesAreAsked() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({dialog(0x52, 0x00)}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    w.world.setAsksSong(true);
    w.controller->thread = {};
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::Sleeping && w.world.songAsked() != nullptr);
    w.world.answerSong(std::nullopt);
    CHECK(vm.resume(*w.controller).outcome == Outcome::False);
    w.controller->thread = {};
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::Sleeping);
    w.world.answerSong("Kite");
    CHECK(vm.resume(*w.controller).outcome == Outcome::True && w.world.songAsked() == nullptr);
}

void businessInfoIsShown() {
    MemoryCodeSource code;
    Instruction ask = dialog(0x2F, 0x00);
    ask.operands[11] = 1;
    code.add(kObjectGroup, 0x1000, bhav({expr(owner::kLocal, 1, op::kAssign, owner::kLiteral, 42, 1, 1), ask}, 0, 2));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    const auto start = [&] {
        w.controller->thread = {};
        return vm.run(*w.controller, 0x1000).outcome;
    };
    CHECK(start() == Outcome::Sleeping && w.world.businessInfoAsked() == nullptr && vm.resume(*w.controller).outcome == Outcome::True);
    w.world.setAsksBusinessInfo(true);
    CHECK(start() == Outcome::Sleeping && w.world.businessInfoAsked() != nullptr && w.world.businessInfoAsked()->lot == 42);
    w.world.answerBusinessInfo(true);
    CHECK(vm.resume(*w.controller).outcome == Outcome::True && w.world.businessInfoAsked() == nullptr);
}

std::vector<std::uint8_t> easelMaterial() {
    ts2::rcol::Material material;
    material.header = {"cMaterialDefinition", 0x49596978, 11};
    material.name.header = {"cSGResource", 0, 2};
    material.name.name = "##0x1c050000!easel_02_txmt";
    material.description = "easel_02";
    material.type = "StandardMaterial";
    material.properties = {{"stdMatDiffCoef", "0.8,0.8,0.8"}, {"stdMatBaseTextureName", "canvas"}};
    ts2::rcol::Resource r;
    r.blocks = {material};
    r.blockTypes = {0x49596978};
    return ts2::rcol::write(r);
}

void lotPicturesAreMadeAndSaved() {
    using namespace ts2::content;
    CHECK(lotPictureName("#0x6f00427b!painting_edf4e80b") == "painting_edf4e80b" && lotPictureName("##0x6F00427b!a") == "a");
    CHECK(lotPictureName("##0x1c050000!easel").empty() && lotPictureName("easel").empty() && lotPictureName("#0x6!x").empty() && lotPictureName("").empty());
    CHECK(paintingName(0xF7A1A1A) == "painting_0f7a1a1a" && lotPictureName(lotPictureMaterial("painting_1")) == "painting_1");
    ts2::tga::Pixels image{2, 1, {1, 2, 3, 255, 4, 5, 6, 255}};
    const auto throws = [](const auto& make) {
        try {
            make();
            return false;
        } catch (const std::exception&) {
            return true;
        }
    };
    const LotPicture made = makeLotPicture("painting_0f7a1a1a", easelMaterial(), image);
    const auto material = ts2::scenegraph::parseMaterial(made.material);
    CHECK(material.properties.at("stdMatBaseTextureName") == made.name && material.properties.at("stdMatDiffCoef") == "0.8,0.8,0.8" &&
          material.properties.at("kRemoveFromSegmentWhenUnused") == "true" && material.description == made.name);
    const auto texture = ts2::scenegraph::parseImage(made.texture);
    CHECK(texture.width == 2 && texture.height == 1 && texture.format == 1 && texture.version == 9 && texture.mips.size() == 1 &&
          texture.mips[0].data == std::vector<std::uint8_t>({3, 2, 1, 255, 6, 5, 4, 255}));
    CHECK(throws([&] { (void)makeLotPicture("p", easelMaterial(), {}); }) && throws([&] { (void)makeLotPicture("p", {}, image); }));

    ts2::dbpf::PackageImage package;
    ts2::sim::World world;
    world.addLotPicture(made);
    ts2::sim::TypeOwners owners;
    ts2::sim::lot_save_detail::SaveState save{package, world, owners};
    ts2::sim::lot_save_detail::writeLotPictures(save);
    ts2::sim::lot_save_detail::writeLotPictures(save);
    const auto key = ts2::hash::scenegraphKey("painting_0f7a1a1a_txtr");
    CHECK(package.resources.size() == 2 && package.resources[0].key.type == 0x1C4A276C && package.resources[0].key.group == 0xFFFFFFFF &&
          package.resources[0].key.instance == key.instance && package.resources[0].key.instanceHigh == key.instanceHigh);
    CHECK(!ts2::dbpf::writeImage(package).empty());
}

void snapshotsAskForAPicture() {
    MemoryCodeSource code;
    code.addStrings(kObjectGroup, 0x88, {"paint1", "paint2"});
    code.addStrings(kObjectGroup, 0x87, {"canvas"});
    SmallWorld w;
    auto in = changeMaterial(0, 0x01, 0, 3, 3);
    in.operands[13] = 0x02;
    code.add(kObjectGroup, 0x1000, bhav({in}));
    Vm vm(code, {}, &w.world);
    auto& temps = w.controller->thread.temps;
    const auto start = [&](std::int16_t frame) {
        w.controller->thread = {};
        temps[2] = frame;
        return vm.run(*w.controller, 0x1000).outcome;
    };
    const auto& changes = w.world.find(3)->materialChanges;
    CHECK(start(1) == Outcome::True && temps[2] == 0 && changes.empty());
    w.world.setAsksSnapshot(true);
    using Frame = ts2::sim::World::SnapshotRequest::Frame;
    CHECK(start(3) == Outcome::Sleeping && w.world.snapshotAsked() != nullptr && w.world.snapshotAsked()->frame == Frame::Wide &&
          w.world.snapshotAsked()->material == "paint1");
    w.world.answerSnapshot(std::nullopt);
    CHECK(vm.resume(*w.controller).outcome == Outcome::True && temps[2] == 0 && changes.empty());
    CHECK(start(0) == Outcome::Sleeping && w.world.snapshotAsked()->frame == Frame::Tall);
    w.world.answerSnapshot(ts2::sim::World::Snapshot{0x8DFA0FCB, {"painting_8dfa0fcb", {1}, {2}}});
    CHECK(vm.resume(*w.controller).outcome == Outcome::True && temps[2] == 1 && temps[4] == 0x0FCB &&
          temps[5] == static_cast<std::int16_t>(0x8DFA) && w.world.lotPictures().size() == 1);
    CHECK(changes.size() == 1 && changes[0].group == "canvas" && ts2::content::lotPictureName(changes[0].material) == "painting_8dfa0fcb");
    in.operands[13] = 0x08;
    code.add(kObjectGroup, 0x1001, bhav({in}));
    w.controller->thread = {};
    temps[4] = 0x1234;
    temps[5] = 0x0056;
    CHECK(vm.run(*w.controller, 0x1001).outcome == Outcome::True && ts2::content::lotPictureName(changes.back().material) == "painting_00561234");
    in.operands[13] = 0x04;
    code.add(kObjectGroup, 0x1002, bhav({in}));
    const auto portrait = [&](std::uint32_t guid) {
        w.controller->thread = {};
        temps[0] = static_cast<std::int16_t>(guid & 0xFFFF);
        temps[1] = static_cast<std::int16_t>(guid >> 16);
        return vm.run(*w.controller, 0x1002).outcome;
    };
    CHECK(portrait(0x7A7A0001) == Outcome::True && w.world.snapshotAsked() == nullptr && changes.size() == 1);
    CHECK(portrait(kChairGuid) == Outcome::Sleeping && w.world.snapshotAsked()->portraitOf == kChairGuid);
    w.world.answerSnapshot(std::nullopt);
    CHECK(vm.resume(*w.controller).outcome == Outcome::True && temps[2] == 0 &&
          ts2::content::lotPictureName(changes.back().material) == "painting_00561234");
    CHECK(portrait(kChairGuid) == Outcome::Sleeping);
    w.world.answerSnapshot(ts2::sim::World::Snapshot{0x00020001, {"painting_00020001", {1}, {2}}});
    CHECK(vm.resume(*w.controller).outcome == Outcome::True && temps[2] == 1 && temps[4] == 1 && temps[5] == 2 &&
          ts2::content::lotPictureName(changes.back().material) == "painting_00020001");
    in.operands[13] = 0x10;
    code.add(kObjectGroup, 0x1003, bhav({in}));
    const auto booth = [&](std::int16_t mood) {
        w.controller->thread = {};
        temps[0] = mood;
        temps[1] = 0;
        temps[2] = 12;
        temps[3] = 13;
        return vm.run(*w.controller, 0x1003).outcome;
    };
    CHECK(booth(3) == Outcome::True && w.world.snapshotAsked() == nullptr && temps[2] == 12);
    CHECK(booth(2) == Outcome::Sleeping && w.world.snapshotAsked()->booth && w.world.snapshotAsked()->booth->mood == 2 &&
          w.world.snapshotAsked()->booth->sims == (std::array<std::int16_t, 2>{12, 13}) && w.world.snapshotAsked()->portraitOf == 0);
    w.world.answerSnapshot(ts2::sim::World::Snapshot{0x00040003, {"painting_00040003", {1}, {2}}});
    CHECK(vm.resume(*w.controller).outcome == Outcome::True && temps[2] == 1 && temps[4] == 3 && temps[5] == 4 &&
          ts2::content::lotPictureName(changes.back().material) == "painting_00040003");
}

void customPicturesGoOnTheCanvas() {
    MemoryCodeSource code;
    code.addStrings(kObjectGroup, 0x88, {"paint1", "paint2"});
    code.addStrings(kObjectGroup, 0x87, {"canvas"});
    code.add(kObjectGroup, 0x1000, bhav({dialog(0x35, 0x00)}));
    code.add(kObjectGroup, 0x1001, bhav({dialog(0x50, 0x00)}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    const auto start = [&](std::uint16_t tree) {
        w.controller->thread = {};
        w.controller->thread.stackObjectId = 3;
        return vm.run(*w.controller, tree).outcome;
    };
    const auto& changes = w.world.find(3)->materialChanges;
    CHECK(start(0x1000) == Outcome::Sleeping && vm.resume(*w.controller).outcome == Outcome::True && changes.empty());
    w.world.setAsksCustomPicture(true);
    CHECK(start(0x1000) == Outcome::Sleeping && w.world.customPictureAsked() != nullptr);
    CHECK(w.world.customPictureAsked()->material == "paint1" && !w.world.customPictureAsked()->draft);
    w.world.answerCustomPicture(std::nullopt);
    CHECK(vm.resume(*w.controller).outcome == Outcome::False && changes.empty());
    CHECK(start(0x1001) == Outcome::Sleeping && w.world.customPictureAsked()->draft);
    w.world.answerCustomPicture(ts2::content::LotPicture{ts2::content::customPictureName(0xFEDCBA, true), {1}, {2}});
    CHECK(vm.resume(*w.controller).outcome == Outcome::True && w.world.lotPictures().size() == 1);
    CHECK(changes.size() == 1 && changes[0].group == "canvas" && ts2::content::lotPictureName(changes[0].material) == "custom_draft_00fedcba");
}

void cameraPhotosAreKeptAsFiles() {
    MemoryCodeSource code;
    SmallWorld w;
    auto in = changeMaterial(0, 0x01, 0, 3, 3);
    in.operands[13] = 0x20;
    code.add(kObjectGroup, 0x1000, bhav({in}));
    Vm vm(code, {}, &w.world);
    auto& temps = w.controller->thread.temps;
    const auto start = [&](std::int16_t frame) {
        w.controller->thread = {};
        temps[2] = frame;
        temps[4] = 7;
        return vm.run(*w.controller, 0x1000).outcome;
    };
    CHECK(start(2) == Outcome::True && temps[2] == 0);
    w.world.setAsksSnapshot(true);
    using Request = ts2::sim::World::SnapshotRequest;
    CHECK(start(2) == Outcome::Sleeping && w.world.snapshotAsked()->asFile && w.world.snapshotAsked()->frame == Request::Frame::Square);
    w.world.answerSnapshot(std::nullopt);
    CHECK(vm.resume(*w.controller).outcome == Outcome::True && temps[2] == 0);
    CHECK(start(1) == Outcome::Sleeping);
    w.world.answerSnapshot(ts2::sim::World::Snapshot{0x00050006, {}});
    CHECK(vm.resume(*w.controller).outcome == Outcome::True && temps[2] == 1 && temps[4] == 7);
    CHECK(w.world.lotPictures().empty() && w.world.find(3)->materialChanges.empty());
}

void photosAndAlbumsAreOrdered() {
    MemoryCodeSource code;
    code.addStrings(kObjectGroup, 0x88, {"photo"});
    code.add(kObjectGroup, 0x1000, bhav({dialog(0x48, 0x00)}));
    code.add(kObjectGroup, 0x1001, bhav({dialog(0x49, 0x00)}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    auto& temps = w.controller->thread.temps;
    const auto start = [&] {
        w.controller->thread = {};
        w.controller->thread.stackObjectId = 3;
        temps[0] = 11;
        return vm.run(*w.controller, 0x1000).outcome;
    };
    CHECK(start() == Outcome::Sleeping && vm.resume(*w.controller).outcome == Outcome::False);
    w.world.setAsksPhotoOrder(true);
    CHECK(start() == Outcome::Sleeping && w.world.photoOrderAsked() != nullptr && w.world.photoOrderAsked()->material == "photo");
    w.world.answerPhotoOrder(std::nullopt);
    CHECK(vm.resume(*w.controller).outcome == Outcome::False && temps[0] == 11);
    CHECK(start() == Outcome::Sleeping);
    w.world.answerPhotoOrder(ts2::sim::World::PhotoOrder{0x8DFA0FCB, std::nullopt});
    CHECK(vm.resume(*w.controller).outcome == Outcome::True && temps[0] == 0 && temps[1] == 0x0FCB && temps[2] == static_cast<std::int16_t>(0x8DFA));
    CHECK(start() == Outcome::Sleeping);
    w.world.answerPhotoOrder(ts2::sim::World::PhotoOrder{0x00040003, ts2::content::LotPicture{"painting_00040003", {1}, {2}}});
    CHECK(vm.resume(*w.controller).outcome == Outcome::True && temps[0] == 1 && temps[4] == 3 && temps[5] == 4 && w.world.lotPictures().size() == 1);

    w.world.setAsksPhotoAlbum(true);
    w.controller->thread = {};
    temps[0] = 0x0FCB;
    temps[1] = static_cast<std::int16_t>(0x8DFA);
    CHECK(vm.run(*w.controller, 0x1001).outcome == Outcome::Sleeping && w.world.photoAlbumAsked() != nullptr && w.world.photoAlbumAsked()->album == 0x8DFA0FCB);
    w.world.answerPhotoAlbum();
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);
}

void groupsAreChangedAndPicked() {
    constexpr std::uint32_t kText = 0x12D;
    MemoryCodeSource code;
    code.addStrings(kObjectGroup, kText, {"one", "%d Guests Maximum"});
    auto manage = dialog(0x20, 0x00);
    manage.operands[3] = 2;
    code.add(kObjectGroup, 0x1000, bhav({manage}));
    code.add(kObjectGroup, 0x1001, bhav({dialog(0x21, 0x00)}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    auto& temps = w.controller->thread.temps;
    const auto start = [&](std::uint16_t tree) {
        w.controller->thread = {};
        w.controller->thread.stackObjectId = 3;
        temps[0] = 11;
        temps[5] = 6;
        return vm.run(*w.controller, tree).outcome;
    };
    auto& arrays = w.world.find(3)->arrays;
    arrays = {{1, 2}};
    CHECK(start(0x1001) == Outcome::Sleeping && vm.resume(*w.controller).outcome == Outcome::False && arrays[0].size() == 2);
    w.world.setAsksGroups(true);
    CHECK(start(0x1000) == Outcome::Sleeping && w.world.groupsAsked() != nullptr);
    CHECK(!w.world.groupsAsked()->picks && w.world.groupsAsked()->limit == 6 && w.world.groupsAsked()->most == "%d Guests Maximum");
    w.world.answerGroups(std::nullopt);
    CHECK(vm.resume(*w.controller).outcome == Outcome::False);
    CHECK(start(0x1001) == Outcome::Sleeping && w.world.groupsAsked()->picks);
    w.world.answerGroups(std::nullopt);
    CHECK(vm.resume(*w.controller).outcome == Outcome::False && temps[0] == 11 && arrays[0].size() == 2);
    CHECK(start(0x1001) == Outcome::Sleeping);
    w.world.answerGroups(ts2::sim::World::PickedGroup{4, {9, 8, 7}});
    CHECK((vm.resume(*w.controller).outcome == Outcome::True && temps[0] == 4 && arrays[0] == std::vector<std::int16_t>{9, 8, 7}));
}

void breedsAreAskedFor() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({dialog(0x3D, 0x00)}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    const auto start = [&] {
        w.controller->thread = {};
        w.controller->thread.temps[0] = 41;
        w.controller->thread.temps[1] = 50;
        return vm.run(*w.controller, 0x1000).outcome;
    };
    CHECK(start() == Outcome::Sleeping && vm.resume(*w.controller).outcome == Outcome::False);
    w.world.setAsksBreed(true);
    for (const bool registered : {false, true}) {
        CHECK(start() == Outcome::Sleeping && w.world.breedAsked() != nullptr && w.world.breedAsked()->pet == 41 && w.world.breedAsked()->price == 50);
        w.world.answerBreed(registered);
        CHECK(vm.resume(*w.controller).outcome == (registered ? Outcome::True : Outcome::False) && w.world.breedAsked() == nullptr);
    }
}

void petLooksAreAskedFor() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({dialog(0x3B, 0x00)}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    const auto start = [&] {
        w.controller->thread = {};
        w.controller->thread.temps[0] = 41;
        return vm.run(*w.controller, 0x1000).outcome;
    };
    CHECK(start() == Outcome::Sleeping && vm.resume(*w.controller).outcome == Outcome::False);
    w.world.setAsksPetLook(true);
    for (const bool changed : {false, true}) {
        CHECK(start() == Outcome::Sleeping && w.world.petLookAsked() != nullptr && w.world.petLookAsked()->pet == 41);
        CHECK(vm.resume(*w.controller).outcome == Outcome::Sleeping);
        w.world.answerPetLook(changed);
        CHECK(vm.resume(*w.controller).outcome == (changed ? Outcome::True : Outcome::False) && w.world.petLookAsked() == nullptr);
    }
}

void cagePetsAreChosen() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({dialog(0x3E, 0x00)}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    const auto pet = w.controller->id;
    const auto start = [&] {
        w.controller->thread = {};
        w.controller->thread.stackObjectId = pet;
        return vm.run(*w.controller, 0x1000).outcome;
    };
    CHECK(start() == Outcome::Sleeping && vm.resume(*w.controller).outcome == Outcome::True);
    w.world.setAsksCagePet(true);
    CHECK(start() == Outcome::Sleeping && w.world.cagePetAsked() != nullptr && w.world.cagePetAsked()->pet == pet);
    w.world.answerCagePet(std::nullopt);
    CHECK(vm.resume(*w.controller).outcome == Outcome::False && ts2::sim::ownName(*w.world.find(pet)).empty());
    CHECK(start() == Outcome::Sleeping);
    w.world.answerCagePet("Polly");
    CHECK(vm.resume(*w.controller).outcome == Outcome::True && ts2::sim::ownName(*w.world.find(pet)) == "Polly");
    CHECK(ts2::sim::ownDescription(*w.world.find(pet)).empty() && w.world.cagePetAsked() == nullptr);
}

void roommatesArePicked() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({dialog(0x56, 0x00)}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    auto& temps = w.controller->thread.temps;
    const auto start = [&] {
        w.controller->thread = {};
        w.controller->thread.stackObjectId = 3;
        temps[0] = 11;
        return vm.run(*w.controller, 0x1000).outcome;
    };
    auto& arrays = w.world.find(3)->arrays;
    arrays = {{41, 42}};
    CHECK(start() == Outcome::Sleeping && vm.resume(*w.controller).outcome == Outcome::False && temps[0] == 11);
    w.world.setAsksRoommate(true);
    CHECK(start() == Outcome::Sleeping && w.world.roommateAsked() != nullptr && w.world.roommateAsked()->candidates == arrays[0]);
    w.world.answerRoommate(std::nullopt);
    CHECK(vm.resume(*w.controller).outcome == Outcome::False && temps[0] == 11);
    CHECK(start() == Outcome::Sleeping);
    w.world.answerRoommate(std::int16_t{42});
    CHECK(vm.resume(*w.controller).outcome == Outcome::True && temps[0] == 42 && w.world.roommateAsked() == nullptr);
    arrays.clear();
    CHECK(start() == Outcome::Error);
}

void simsAreHired() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({dialog(0x24, 0x00)}));
    code.add(kObjectGroup, 0x1001, bhav({dialog(0x32, 0x00)}));
    constexpr std::uint32_t kSim = 0x51515151;
    ts2::sim::World world;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighbors[9].guid = kSim;
    world.setNeighborhood(hood);
    const auto askerId = world.create(kObjectGroup, typed(kChairGuid)).id;
    const auto listId = world.create(kObjectGroup, typed(kChairGuid)).id;
    const auto simId = world.create(kObjectGroup, typed(kSim, ts2::sim::kPersonType)).id;
    auto& asker = *world.find(askerId);
    auto& arrays = world.find(listId)->arrays;
    arrays = {{41, 42, 43}};
    Vm vm(code, {}, &world);
    const auto start = [&](std::uint16_t tree, std::int16_t stack) {
        asker.thread = {};
        asker.thread.stackObjectId = stack;
        asker.thread.temps[0] = 2;
        return vm.run(asker, tree).outcome;
    };
    for (const std::uint16_t tree : {std::uint16_t{0x1000}, std::uint16_t{0x1001}}) {
        CHECK(start(tree, listId) == Outcome::Sleeping && vm.resume(asker).outcome == Outcome::False);
    }
    world.setAsksHire(true);
    CHECK(start(0x1000, listId) == Outcome::Sleeping && world.hireAsked() != nullptr);
    CHECK(world.hireAsked()->neighbors == arrays[0] && world.hireAsked()->most == 2 && !world.hireAsked()->offer);
    CHECK(vm.resume(asker).outcome == Outcome::Sleeping);
    world.answerHire(std::nullopt);
    CHECK(vm.resume(asker).outcome == Outcome::False && arrays[0].size() == 3 && asker.thread.temps[0] == 2);
    CHECK(start(0x1000, listId) == Outcome::Sleeping);
    world.answerHire(std::vector<std::int16_t>{43, 41});
    CHECK(vm.resume(asker).outcome == Outcome::True && asker.thread.temps[0] == -1);
    CHECK((arrays[0] == std::vector<std::int16_t>{43, 41}));

    CHECK(start(0x1001, listId) == Outcome::False && world.hireAsked() == nullptr);
    for (const bool accepts : {false, true}) {
        CHECK(start(0x1001, simId) == Outcome::Sleeping && world.hireAsked() != nullptr && world.hireAsked()->offer);
        CHECK((world.hireAsked()->neighbors == std::vector<std::int16_t>{9}));
        world.answerHire(accepts ? std::optional(std::vector<std::int16_t>{}) : std::nullopt);
        CHECK(vm.resume(asker).outcome == (accepts ? Outcome::True : Outcome::False));
    }
}

void simCheatsChangeTheSelectedSim() {
    using ts2::sim::runCheat;
    constexpr std::uint32_t kReward = 0x51515160, kTile = 0x51515161, kChair = 0x51515162;
    class Code : public MemoryCodeSource {
    public:
        std::vector<std::uint32_t> guids{kReward, kTile, kChair};
        const std::vector<std::uint32_t>& objectTypeGuids() override { return guids; }
    } code;
    auto reward = typed(kReward), tile = typed(kTile);
    reward.fields[0x28] = tile.fields[0x28] = 0x800;
    tile.fields[ts2::objd::field::kMultiTileMasterId] = 5;
    tile.fields[ts2::objd::field::kMultiTileSubIndex] = 1;
    code.addObjectType(kObjectGroup, reward);
    code.addObjectType(kObjectGroup, tile);
    code.addObjectType(kObjectGroup, typed(kChair));

    ts2::sim::CheatProperties properties;
    ts2::sim::World world;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighbors[9].guid = 0x51515151;
    world.setNeighborhood(hood);
    auto wants = std::make_shared<ts2::content::WantDefinitions>();
    wants->aspirationLevels[ts2::sim::wantAgeCode(20)] = {-2000, -1000, 0, 500, 1000, 1500, 2000};
    world.setWantDefinitions(wants);
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    sim.personData[0x3A] = 20;
    std::array<std::int16_t, 256> globals{};
    ts2::sim::CheatLot lot{world, globals};
    lot.code = &code;
    std::string ran;
    lot.askTree = [&](std::int16_t object, std::uint32_t, const std::string& tree) {
        ran = object == sim.id ? tree : "";
        return std::optional(std::int16_t{0});
    };
    const auto run = [&](const char* line) { return runCheat(properties, &lot, line).ok; };
    CHECK(run("aspirationPoints 500") && run("forceTwins") && sim.personData[0xA1] == 0 && ran.empty());
    globals[0x03] = sim.id;
    CHECK(run("aspirationPoints 505") && sim.personData[0xA1] == 50);
    CHECK(run("aspirationpoints -0x64") && run("aspirationPoints") && sim.personData[0xA1] == 40);
    CHECK(run("aspirationPoints 2000000") && sim.personData[0xA1] == INT16_MAX);
    CHECK(run("aspirationPoints 99999999999999999999") && sim.personData[0xA1] == INT16_MAX);
    CHECK(run("aspirationLevel 5") && sim.personData[0xA2] == 175);
    CHECK(run("aspirationLevel GREEN") && sim.personData[0xA2] == 75);
    CHECK(run("aspirationLevel Platinum") && sim.personData[0xA2] == 175);
    CHECK(run("aspirationLevel 99") && sim.personData[0xA2] == 175);
    CHECK(run("aspirationLevel failure") && sim.personData[0xA2] == -150);
    CHECK(run("forceTwins") && ran == "DEBUG - Force Twins");
    CHECK(run("unlockCareerRewards") && run("unlockCareerRewards"));
    const auto& tokens = world.inventory(ts2::sim::InventoryKind::Neighbor, 9)->counted;
    CHECK(tokens.size() == 1 && tokens[0]->guid == kReward && tokens[0]->properties[0] == 1);

    CHECK(run("aging on") && globals[0x2A] == 1 && run("aging off") && globals[0x2A] == 0);
    CHECK(run("disablePuppyKittenAging on") && globals[0x38] == 1);
    CHECK(run("bugJarTimeDecay true") && globals[0x39] == 1);
    CHECK(!run("aging maybe") && run("aging") && globals[0x2A] == 0);
    CHECK(properties.showHeadlines() && run("showHeadlines off") && !properties.showHeadlines());
    CHECK(run("boolProp ShowHeadlines true") && properties.showHeadlines());
    CHECK(runCheat(properties, nullptr, "aging off").ok && runCheat(properties, nullptr, "unlockCareerRewards").ok);
}

void lotCheatsChangeTypeAndClass() {
    using ts2::sim::runCheat;
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(0x0CCA243B));
    std::vector<std::int16_t> tuning(31, 0);
    tuning[0] = tuning[1] = 1000;
    tuning[3] = 1;
    tuning[4] = 5;
    code.addConstants(kObjectGroup, 0x101B, tuning);
    ts2::sim::CheatProperties properties;
    ts2::sim::World world;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->lotTypes = {{10, std::uint8_t{0}}, {11, std::uint8_t{1}}};
    world.setNeighborhood(hood);
    std::array<std::int16_t, 256> globals{};
    ts2::sim::CheatLot lot{world, globals};
    lot.code = &code;
    const auto run = [&](const char* line) { return runCheat(properties, &lot, line).ok; };
    CHECK(!run("changeLotZoning community") && !run("changeLotClassification low"));
    world.setLotNumber(10);
    CHECK(run("changeLotClassification middle") && globals[59] == 0x2000 && world.lotStanding(10) == 3000);
    CHECK(run("changeLotClassification low") && globals[59] == 0x1000 && world.lotStanding(10) == 500);
    CHECK(run("changeLotClassification high") && globals[59] == 0x4000 && world.lotStanding(10) == 7000);
    CHECK(!run("changeLotClassification rich") && run("changeLotClassification") && globals[59] == 0x4000);
    ts2::nhood::LotInfoRecord info;
    ts2::sim::applyLotChanges(info, world.lotChanges().at(10));
    CHECK(info.type == 0 && (info.flags & 0x7000) == 0x4000);
    world.setLotStanding(10, 6000, true);
    CHECK(run("clearLotClassValue") && globals[59] == 0x1000 && world.lotStanding(10) == 0 && !world.lotStandingKept(10));

    CHECK(run("changeLotZoning community") && world.lotType() == 1 && globals[0x29] == 1);
    ts2::sim::applyLotChanges(info, world.lotChanges().at(10));
    CHECK(info.type == 1 && world.placedLotType(10) == 1 && world.placedLotType(11) == 1);
    CHECK(!run("changeLotZoning Dorm") && run("changeLotZoning") && !run("changeLotZoning apartmentbase") && world.lotType() == 1);
    auto& mailbox = world.create(kObjectGroup, typed(0x39CCF441));
    std::optional<std::int16_t> invalid = std::int16_t{1};
    std::int16_t changed = 0;
    lot.askTree = [&](std::int16_t object, std::uint32_t type, const std::string&) {
        changed = type == 0 ? object : changed;
        return invalid;
    };
    globals[0x3A] = 1;
    CHECK(!run("changeLotZoning apartmentbase") && world.lotType() == 1 && changed == 0);
    invalid = std::int16_t{0};
    CHECK(run("changeLotZoning apartmentbase") && world.lotType() == 8 && changed == mailbox.id);
}

void cheatsAddToASimsMenu() {
    constexpr std::uint32_t kSim = 0x51515151;
    MemoryCodeSource code;
    auto type = typed(kSim, ts2::sim::kPersonType);
    type.fields[ts2::objd::field::kInteractionTableId] = 0x81;
    code.addObjectType(kObjectGroup, type);
    code.addInteractionTable(kObjectGroup, 0x81, {});
    code.add(kSemiGroup, 0x237E, bhav({expr(owner::kLiteral, 1, op::kEquals, owner::kLiteral, 1, T, F)}));
    code.add(kSemiGroup, 0x237F, bhav({expr(owner::kStackObjectData, 5, op::kAssign, owner::kLiteral, 77, T, F)}));
    ts2::sim::World world;
    const auto simId = world.create(kObjectGroup, type).id;
    const auto otherId = world.create(kObjectGroup, type).id;
    auto& sim = *world.find(simId);
    auto& other = *world.find(otherId);
    Vm vm(code, {}, &world);
    CHECK(ts2::sim::pieMenu(vm, code, sim, other).choices.empty());
    world.menuCheats = {true, true};
    const auto menu = ts2::sim::pieMenu(vm, code, sim, other);
    CHECK(menu.choices.size() == 6 && menu.choices[0].name == "Set Age/Toddler" && menu.choices[5].name == "Add Sim to Family");
    if (menu.choices.size() == 6) {
        CHECK(!ts2::sim::runsAtOnce(code, other, menu.choices[4]) && ts2::sim::runsAtOnce(code, other, menu.choices[5]));
        const auto aged = ts2::sim::queuedChoice(code, world, other, menu.choices[4]);
        CHECK(aged && aged->action == 0x202C && aged->object == otherId);
        CHECK(ts2::sim::runAtOnce(vm, code, world, sim, other, menu.choices[5]).outcome == Outcome::True && other.data[5] == 77);
    }
}

void buildCheatsAskTheLotsView() {
    using ts2::sim::runCheat;
    using What = ts2::sim::LotRequest::What;
    ts2::sim::CheatProperties properties;
    ts2::sim::World world;
    std::array<std::int16_t, 64> globals{};
    ts2::sim::CheatLot lot{world, globals};
    const auto run = [&](const char* line) { return runCheat(properties, &lot, line); };
    CHECK(!run("deleteAllWalls").ok && run("deleteAllWalls").output.size() == 1 && !run("deleteAllWalls").request);
    lot.mode = ts2::sim::CheatLot::Mode::Buy;
    CHECK(!run("deleteAllAwnings").ok && run("deleteAllObjects windows").request->objectType == 9);
    lot.mode = ts2::sim::CheatLot::Mode::Build;
    CHECK(run("deleteallwalls").request->what == What::DeleteWalls && run("deleteAllFences").request->what == What::DeleteFences);
    CHECK(run("deleteAllHalfwalls").request->what == What::DeleteHalfWalls && run("deleteAllAwnings").request->what == What::DeleteAwnings);
    CHECK(run("deleteAllObjects doors").request->objectType == 8 && run("deleteAllObjects stairs").request->objectType == 10);
    CHECK(run("deleteAllObjects chairs").ok && !run("deleteAllObjects chairs").request && !run("deleteAllObjects").request);
    CHECK(run("roofSlopeAngle 80").request->number == 75.0f && run("roofSlopeAngle 1").request->number == 15.0f);
    CHECK(run("individualRoofSlopeAngle 30.5").request->number == 30.5f && !run("roofSlopeAngle").request);
    CHECK(run("stretchSkeleton 1.5").request->number == 1.5f && run("stretchSkeleton 0").request->number == 0.02f && !run("stretchSkeleton nan").ok);
    CHECK(run("roofSlopeAngle 15*3").request->number == 45.0f);
    CHECK(!runCheat(properties, nullptr, "stretchSkeleton 2").request);
    CHECK(run("setLotLightingFile Night.txt").request->file == "Night.txt" && run("setlotlightingfile CLEAR").request->file.empty());
    CHECK(run("setLotLightingFile").ok && !run("setLotLightingFile").request && !run("setLotLightingFile a b").request);
    CHECK(!runCheat(properties, nullptr, "setLotLightingFile Night.txt").request);
    CHECK(run("AgeSimsCheat on").ok && properties.ageSims() && run("addNeighborToFamilyCheat on").ok && properties.addNeighborToFamily());
    CHECK(run("vsync on").ok && properties.get("deviceVsynch") && run("vsync off").ok && !properties.get("deviceVsynch"));
}

void tripsKeepTheirHousehold() {
    SmallWorld w;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->familyLots = {{4, 18}, {5, 20}};
    w.world.setNeighborhood(hood);
    w.world.setLotNumber(20);
    CHECK(w.world.playedFamily() == 5u);
    w.world.setLotTrip({true, false, 1, 18});
    CHECK(w.world.playedFamily() == 4u);
}

void contestsTakeTheBestDishes() {
    constexpr std::uint32_t kPlatter = 0x0C1EA2D1, kBowl = 0x4C32DFE0, kInstantMeal = 0xAFD872A2;
    MemoryCodeSource code;
    ts2::sim::World world;
    std::map<std::uint32_t, std::vector<std::uint8_t>> files;
    ts2::sim::Inventory inventory;
    const auto dish = [&](std::uint32_t holder, std::uint32_t food, std::int16_t servings, std::int16_t quality, std::int16_t spoiled = 0,
                          std::uint16_t flags = 1) {
        ts2::archive::Record record;
        for (const bool isFood : {false, true}) {
            ts2::archive::Part part;
            part.state.version = ts2::xobj::kWrittenVersion;
            part.state.tail.emplace();
            part.state.tail->relationshipVersion = 3;
            part.state.data[0x0B] = isFood ? 21 : 20;
            part.state.data[0x02] = isFood ? 20 : 0;
            part.state.semiAttributes.assign(20, 0);
            part.state.semiAttributes[13] = servings;
            part.state.semiAttributes[2] = quality;
            part.state.semiAttributes[17] = spoiled;
            ts2::archive::Object object;
            object.guid = isFood ? food : holder;
            object.parts = {part};
            record.objects.push_back(object);
        }
        const auto id = static_cast<std::uint32_t>(1000 + files.size());
        files[id] = ts2::archive::writeRecord(record);
        inventory.singular.push_back(std::make_shared<ts2::sim::InventoryToken>(ts2::sim::InventoryToken{holder, flags, 0, id, 0, {}}));
    };
    dish(kPlatter, 0x100, 6, 40);
    dish(kPlatter, 0x100, 6, 70);
    dish(kPlatter, 0x100, 6, 90, 1);
    dish(kPlatter, 0x100, 4, 95);
    dish(kBowl, 0x200, 6, 10);
    dish(kPlatter, 0x300, 6, 50, 0, 5);
    dish(kPlatter, kInstantMeal, 6, 50);
    dish(0x12345678, 0x400, 6, 50);
    dish(kPlatter, 0x500, 5, 50, 2);
    inventory.singular.push_back(std::make_shared<ts2::sim::InventoryToken>(ts2::sim::InventoryToken{kPlatter, 1, 0, 5000, 0, {}}));
    world.setArchiveReader([&](std::uint32_t id, std::int16_t owner) {
        return owner == 8 && files.contains(id) ? std::optional(files[id]) : std::nullopt;
    });
    CHECK(ts2::sim::contestDishes(world, code, inventory, 8) == (std::vector<std::size_t>{1, 4, 8}));
    CHECK(ts2::sim::contestDishes(world, code, inventory, 9).empty());
}

void spellbooksListWhatAWitchKnows() {
    namespace book = ts2::sim::spellbook;
    constexpr std::uint32_t kController = 0xB4B33AB5;
    ts2::sim::InventoryToken witch;
    witch.guid = book::kWitchToken;
    witch.properties = {-250, 640, 0x0007, 0x0001, 0x0002, 0x0001, 0, 0x0001};
    CHECK(book::alignment(witch) == -250 && book::skill(witch) == 640);
    const auto frame = [](std::int16_t side, std::int16_t order) {
        std::vector<std::int16_t> v(17, 0);
        v[0] = side;
        v[15] = 2;
        v[16] = order;
        return v;
    };
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::vector<std::int16_t>> lists;
    lists[{kController, 0x1004}] = {0x10, 0x20, 0x11, 0x20};
    lists[{0x00020001, 0x1000}] = frame(0, 9);
    lists[{0x00020002, 0x1000}] = frame(0, 4);
    lists[{0x00020003, 0x1000}] = frame(1000, 1);
    lists[{0x00020011, 0x1000}] = frame(-1000, 1);
    lists[{0x00020001, 0x1001}] = {0, 3};
    book::Source source;
    source.constants = [&](std::uint32_t guid, std::uint16_t instance) {
        const auto it = lists.find({guid, instance});
        return it != lists.end() ? &it->second : nullptr;
    };
    source.ask = [](std::uint32_t guid, const std::string& tree, std::int16_t first) -> std::optional<std::array<std::int16_t, 3>> {
        if (tree.ends_with("Get No Spells")) {
            return std::array<std::int16_t, 3>{38, 0, 0};
        }
        if (guid != kController) {
            return std::array<std::int16_t, 3>{0x1000, 0x1001, 0};
        }
        return std::array<std::int16_t, 3>{first, static_cast<std::int16_t>(tree.ends_with("Reagent") ? 3 : 2), 0};
    };
    const auto known = book::read(witch, source);
    CHECK(known.neutral.size() == 2 && known.good.size() == 1 && known.evil.size() == 1 && known.craftables.size() == 2);
    if (known.neutral.size() == 2 && known.craftables.size() == 2) {
        CHECK(known.neutral[0].guid == 0x00020002 && known.neutral[0].fresh);
        CHECK(known.neutral[1].guid == 0x00020001 && !known.neutral[1].fresh);
        CHECK(known.neutral[1].reagents.size() == 1 && known.neutral[1].reagents[0].guid == 0x00200011 && known.neutral[1].reagents[0].count == 3);
        CHECK(known.craftables[0].guid == 0x00030001 && known.craftables[1].guid == 0x00030010);
    }
    book::markShown(witch);
    CHECK(witch.properties.size() == 12 && witch.properties[7] == 0x0007 && witch.properties[8] == 1 && witch.properties[10] == 2 && witch.properties[11] == 1);
    const auto again = book::read(witch, source);
    CHECK(!again.neutral.empty() && !again.neutral[0].fresh);
}

void storedObjectsKeepTheirTables() {
    using ts2::sim::DataValue;
    ts2::sim::DataTables tables;
    tables[1].name = "Sales Info";
    tables[1].values[DataValue::ofInt(1)] = DataValue::ofFloat(12.5f);
    tables[1].values[DataValue::ofInt(3)] = DataValue::ofString("Dune");
    DataValue::Table inner;
    inner[DataValue::ofString("sold")] = DataValue::ofBool(true);
    tables[7].values[DataValue::ofInt(2)] = DataValue::ofTable(inner);
    const auto stored = ts2::sim::storedTables(tables);
    CHECK(stored.size() == 2);
    const auto back = ts2::sim::tablesOf(stored);
    CHECK(back.size() == 2 && back.at(1).name == "Sales Info");
    CHECK(back.at(1).values.at(DataValue::ofInt(1)).f == 12.5f && back.at(1).values.at(DataValue::ofInt(3)).s == "Dune");
    const auto& nested = back.at(7).values.at(DataValue::ofInt(2));
    CHECK(nested.table && nested.table->at(DataValue::ofString("sold")).b);
    ts2::sim::DataTables odd = ts2::sim::tablesOf({{1, "x", {ts2::archive::Value{}}}});
    CHECK(odd.at(1).values.empty());
}

void racksSellWhatIsPicked() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({dialog(0x0D, 0x00)}));
    code.add(kObjectGroup, 0x1001, bhav({dialog(0x2D, 0x00)}));
    SmallWorld w;
    constexpr std::uint32_t kGame = 0x53D08989;
    auto type = typed(kGame);
    type.fields[0x12] = 35;
    code.addObjectType(kObjectGroup, type);
    std::vector<std::int16_t> ids;
    for (int i = 0; i < 3; ++i) {
        auto& game = w.world.create(kObjectGroup, type);
        game.data[0x29] = 0;
        ids.push_back(game.id);
    }
    constexpr std::int16_t rackId = 3;
    w.world.find(rackId)->arrays = {ids};
    auto& own = *w.world.find(ids[1]);
    own.data[0x29] = 20;
    auto& priced = *w.world.find(ids[2]);
    priced.data[0x6A] = 1;
    priced.dataTables[1].values[ts2::sim::DataValue::ofInt(1)] = ts2::sim::DataValue::ofInt(50);
    Vm vm(code, {}, &w.world);
    const auto start = [&](std::uint16_t tree) {
        w.controller->thread = {};
        w.controller->thread.stackObjectId = rackId;
        w.controller->thread.temps = {1, 0, 4, 9};
        return vm.run(*w.controller, tree).outcome;
    };
    CHECK(start(0x1000) == Outcome::Sleeping && vm.resume(*w.controller).outcome == Outcome::True);
    CHECK(w.world.find(rackId)->arrays[0] == ids);
    w.world.setAsksRack(true);
    CHECK(start(0x1000) == Outcome::Sleeping && w.world.rackAsked() != nullptr);
    CHECK(w.world.rackAsked()->items.size() == 3 && w.world.rackAsked()->items[1].price == 35 && !w.world.rackAsked()->shop);
    CHECK(w.world.rackAsked()->showsPrices && !w.world.rackAsked()->several);
    w.world.answerRack(std::nullopt);
    CHECK(vm.resume(*w.controller).outcome == Outcome::False && w.world.find(rackId)->arrays[0] == ids);
    CHECK(start(0x1001) == Outcome::Sleeping);
    const auto shop = *w.world.rackAsked();
    CHECK(shop.shop && shop.stock == 4 && shop.mostStock == 9);
    CHECK(shop.items[1].price == 20 && shop.items[2].price == 50);
    w.world.answerRack(std::vector<std::int16_t>{ids[1]});
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);
    CHECK(w.world.find(rackId)->arrays[0] == (std::vector<std::int16_t>{-1, ids[1], -1}));
}

void leftoversArePicked() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({dialog(0x42, 0x00)}));
    SmallWorld w;
    constexpr std::uint32_t kPlate = 0x53D08989;
    code.addObjectType(kObjectGroup, typed(kPlate));
    w.world.setLotNumber(0);
    auto* inventory = w.world.inventory(ts2::sim::InventoryKind::Lot, *w.world.lotNumber());
    const auto put = [&](std::uint32_t guid, std::uint16_t flags, std::uint16_t category) {
        inventory->singular.push_back(std::make_shared<ts2::sim::InventoryToken>(ts2::sim::InventoryToken{guid, flags, 0, 0, category, {}}));
    };
    put(kPlate, 1, 0);
    put(kPlate, 1, 1);
    put(kPlate, 0, 1);
    put(kPlate, 3, 1);
    put(kPlate, 5, 1);
    put(0x12345678, 1, 1);
    put(kPlate, 9, 1);
    Vm vm(code, {}, &w.world);
    const auto start = [&] {
        w.controller->thread = {};
        return vm.run(*w.controller, 0x1000).outcome;
    };
    CHECK(start() == Outcome::Sleeping && vm.resume(*w.controller).outcome == Outcome::False);
    w.world.setAsksLeftovers(true);
    CHECK(start() == Outcome::Sleeping && w.world.leftoversAsked() != nullptr);
    const auto dishes = w.world.leftoversAsked()->dishes;
    CHECK(dishes.size() == 2 && dishes[0].number == 2 && dishes[1].number == 7);
    w.world.answerLeftovers(std::int16_t{7});
    CHECK(vm.resume(*w.controller).outcome == Outcome::True && w.controller->thread.temps[0] == 7);
    CHECK(start() == Outcome::Sleeping);
    w.world.answerLeftovers(std::nullopt);
    CHECK(vm.resume(*w.controller).outcome == Outcome::False);
}

void puppiesMixTheirParentsCoats() {
    namespace s = ts2::sim;
    constexpr const char* kWholeDog = "f2007fbf-8615-455b-af0c-1ba00faed85b";
    const auto parent = [&](const std::string& who, const std::vector<std::string>& masks) {
        s::Genome g;
        const auto put = [&](std::uint32_t gene, const std::string& value) { g[gene] = {value, value}; };
        put(s::kTailGene, who + "tail");
        put(s::kCoatLayersGene, std::to_string(masks.size()));
        for (std::uint32_t i = 0; i < masks.size(); ++i) {
            put(s::kCoatColourGenes + i, who + std::to_string(i));
            put(s::kCoatMaskGenes + i, masks[i]);
            put(s::kCoatAmountGenes + i, i == 0 ? "300" : "40");
        }
        put(s::kShapeStepsGene, "2");
        put(s::kShapeStepGenes, who + "s0");
        put(s::kShapeStepGenes + 1, who + "s1");
        put(s::kMeshOverlaysGene, who == "a" ? "1" : "0");
        put(s::kMeshOverlayGenes, who + "m");
        return g;
    };
    const s::Genome a = parent("a", {"", kWholeDog, "spots", "spots", "socks"}), b = parent("b", {"", "spots", "ears"});
    const ts2::content::GeneticsCatalog catalog;
    s::SimRandom random(7);
    std::set<std::string> shownCoats, tails;
    for (int n = 0; n < 200; ++n) {
        const s::Genome child = s::petChildGenome(a, b, 2, catalog, random);
        const auto& layers = child.at(s::kCoatLayersGene);
        const auto shown = static_cast<std::uint32_t>(std::stoi(layers.dominant)), hidden = static_cast<std::uint32_t>(std::stoi(layers.recessive));
        CHECK(shown >= 1 && shown <= 8 && hidden >= 1 && hidden <= 8);
        std::map<std::string, std::string> givers;
        std::string coat;
        int last = -1;
        for (std::uint32_t i = 0; i < shown; ++i) {
            const std::string colour = child.at(s::kCoatColourGenes + i).dominant, mask = child.at(s::kCoatMaskGenes + i).dominant;
            const int place = colour[1] - '0';
            givers[mask == kWholeDog ? "" : mask] += colour[0];
            CHECK(place >= last - 1);
            last = std::max(last, place);
            CHECK(child.at(s::kCoatAmountGenes + i).dominant == (place == 0 ? "255" : "40"));
            coat += colour + " ";
        }
        for (const auto& [mask, who] : givers) {
            CHECK(who.find_first_not_of(who[0]) == std::string::npos);
        }
        CHECK(givers[""] == "aa" || givers[""] == "b");
        shownCoats.insert(coat);
        tails.insert(child.at(s::kTailGene).dominant);
        const std::string steps = child.at(s::kShapeStepGenes).dominant, second = child.at(s::kShapeStepGenes + 1).recessive;
        CHECK((steps == "as0" && second == "as1") || (steps == "bs0" && second == "bs1"));
        CHECK(child.contains(s::kMeshOverlayGenes) == (child.at(s::kMeshOverlaysGene).dominant == "1"));
        CHECK(!child.contains(s::kFaceGene));
    }
    CHECK(shownCoats.size() > 8 && tails.size() == 2);
    CHECK(s::petChildGenome({}, {}, 8, catalog, random).at(s::kCoatLayersGene).dominant == "0");
    s::Genome broken = a;
    broken[s::kCoatLayersGene] = {"99999999", "-5"};
    CHECK(s::petChildGenome(broken, broken, 2, catalog, random).size() < 6 * s::kMostListGenes);
    const auto read = s::genomeFromProperties({{"1024", "x"}, {"268436480", "y"}, {"6143", "z"}, {"6144", "q"}, {"1000", "q"}});
    CHECK(read.size() == 2 && read.at(1024).dominant == "x" && read.at(1024).recessive == "y" && read.contains(6143));
}

void goodsMoveToTheFridgeAndTheJuicer() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({dialog(0x3F, 0x00)}));
    code.add(kObjectGroup, 0x1001, bhav({dialog(0x41, 0x00)}));
    constexpr std::uint32_t kTomato = 0x72253ADD, kTrout = 0xB22ED0C9, kBoot = 0xB22ED3DA, kSimGuid = 0x51515151;
    const auto good = [&](std::uint32_t guid, std::uint16_t goods, std::uint16_t kind) {
        auto type = typed(guid);
        type.fields[0x4B] = goods;
        type.fields[0x4C] = kind;
        code.addObjectType(kLampGroup, type);
    };
    good(kTomato, 0x7C, 0);
    good(kTrout, 0x7C, 5);
    good(kBoot, 0xAA, 0);
    code.addObjectType(kLampGroup, typed(kChairGuid));
    auto points = bhav({expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 4, T, E)});
    points.name = "CT - Get Fresh Food Points";
    code.add(kLampGroup, 0x1005, points);
    code.add(kSemiGroup, 0x2010, bhav({expr(owner::kMyAttribute, 0, 3, owner::kLiteral, 1, T, E)}, 1));
    code.add(kSemiGroup, 0x2011, bhav({expr(owner::kMyAttribute, 0, 4, owner::kLiteral, 1, T, E)}, 1));
    ts2::sim::World world;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighbors[9].guid = kSimGuid;
    hood->lotNeighborhoods[5] = 1;
    world.setNeighborhood(hood);
    world.setLotNumber(5);
    auto& container = world.create(kObjectGroup, typed(kFridgeGuid));
    container.attributes.assign(8, 0);
    auto& sim = world.create(kObjectGroup, typed(kSimGuid, ts2::sim::kPersonType));
    sim.personData[0x1F] = 9;
    auto& mine = world.inventory(ts2::sim::InventoryKind::Neighbor, 9)->singular;
    const auto& lot = world.inventory(ts2::sim::InventoryKind::Lot, 5)->counted;
    const auto put = [&](std::uint32_t guid, std::uint16_t flags = 1) {
        mine.push_back(std::make_shared<ts2::sim::InventoryToken>(ts2::sim::InventoryToken{guid, flags, 0, 0, 0, {0, 2}}));
    };
    Vm vm(code, {}, &world);
    const auto start = [&](std::uint16_t tree, std::int16_t mode = 0) {
        sim.thread = {};
        sim.thread.stackObjectId = container.id;
        sim.thread.temps = {};
        sim.thread.temps[0] = mode;
        sim.thread.temps[1] = 48;
        sim.thread.temps[2] = 50;
        return vm.run(sim, tree).outcome;
    };
    put(kChairGuid);
    put(kTomato);
    put(kTomato, 3);
    put(kTrout);
    put(kBoot);
    put(kTomato);
    CHECK(start(0x1000) == Outcome::Sleeping && vm.resume(sim).outcome == Outcome::False && mine.size() == 6);
    world.setAsksStock(true);
    const std::size_t objects = world.size();

    CHECK(start(0x1000) == Outcome::Sleeping);
    if (world.stockAsked() == nullptr || world.stockAsked()->goods.size() != 3) {
        CHECK(!"the harvest is offered");
        return;
    }
    CHECK(world.stockAsked()->goods[1].number == 4);
    world.answerStock(std::nullopt);
    CHECK(vm.resume(sim).outcome == Outcome::False && mine.size() == 6);
    container.attributes[3] = 29998;
    CHECK(start(0x1000) == Outcome::Sleeping);
    world.answerStock(std::vector<std::int16_t>{4, 2, 2, 1, 99, 0, -3});
    CHECK(vm.resume(sim).outcome == Outcome::True && mine.size() == 4 && world.size() == objects);
    CHECK(container.attributes[3] == 30000 && container.attributes[0] == 0);
    CHECK(lot.size() == 1 && lot[0]->guid == kTrout && lot[0]->flags == 1 && lot[0]->properties == std::vector<std::int16_t>({1, 2}));

    CHECK(start(0x1001) == Outcome::Sleeping && world.stockAsked()->goods.size() == 2);
    CHECK(world.stockAsked()->held == 48 && world.stockAsked()->most == 50);
    world.answerStock(std::vector<std::int16_t>{3, 4});
    CHECK(vm.resume(sim).outcome == Outcome::True && mine.size() == 2 && world.size() == objects && container.attributes[0] == 2);

    const std::int16_t first = world.create(kLampGroup, typed(kTomato)).id, second = world.create(kLampGroup, typed(kTomato)).id;
    container.arrays = {{first, second}};
    CHECK(start(0x1001, 1) == Outcome::Sleeping && world.stockAsked()->goods.size() == 2);
    world.answerStock(std::nullopt);
    CHECK(vm.resume(sim).outcome == Outcome::False && mine.size() == 2 && container.attributes[0] == 2);
    CHECK(start(0x1001, 1) == Outcome::Sleeping);
    world.answerStock(std::vector<std::int16_t>{second, sim.id});
    CHECK(vm.resume(sim).outcome == Outcome::True && mine.size() == 3 && mine[2]->guid == kTomato && mine[2]->value2 != 0);
    CHECK(container.attributes[0] == 1 && world.find(second) == nullptr && world.find(first) != nullptr && world.find(sim.id) != nullptr);

    put(kTomato);
    mine.back()->value2 = 7777;
    container.attributes[3] = 0;
    CHECK(start(0x1000) == Outcome::Sleeping);
    world.answerStock(std::vector<std::int16_t>{4});
    CHECK(vm.resume(sim).outcome == Outcome::True && mine.size() == 4 && mine[3]->flags == 1 && mine[3]->value2 == 7777);
    CHECK(container.attributes[3] == 0);
}

void giftsChangeHandsWhenTheyAreLiked() {
    MemoryCodeSource code;
    constexpr std::uint32_t kGiver = 0x51515151, kReceiver = 0x51515152, kVase = 0x61616161, kStuck = 0x61616162, kPalace = 0x61616163, kCastle = 0x61616164, kChairGroup = 0x7F000021;
    code.add(kObjectGroup, 0x1000, bhav({dialog(0x40, 0x00)}));
    const auto priced = [&](std::uint32_t group, std::uint32_t guid, std::uint16_t price) {
        auto type = typed(guid);
        type.fields[0x12] = price;
        code.addObjectType(group, type);
    };
    priced(kLampGroup, kVase, 60);
    priced(kLampGroup, kPalace, 20000);
    priced(kLampGroup, kCastle, 40000);
    priced(kSemiGroup, kStuck, 5);
    auto prevent = bhav({expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 9, T, T)});
    prevent.name = "CT - Prevent Give As Gift";
    code.add(kSemiGroup, 0x1011, prevent);
    code.add(kChairGroup, 0x1004, bhav({
        expr(owner::kMyAttribute, 2, op::kAssign, owner::kParam, 0, 1, E),
        expr(owner::kParam, 0, op::kGreater, owner::kLiteral, 100, T, F),
    }, 1));
    ts2::sim::World world;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighbors[9].guid = kGiver;
    hood->neighbors[8].guid = kReceiver;
    world.setNeighborhood(hood);
    const std::int16_t giverId = world.create(kObjectGroup, typed(kGiver, ts2::sim::kPersonType)).id;
    const std::int16_t receiverId = world.create(kObjectGroup, typed(kReceiver, ts2::sim::kPersonType)).id;
    const std::int16_t socialId = world.create(kChairGroup, typed(kChairGuid)).id;
    auto& giver = *world.find(giverId);
    auto& social = *world.find(socialId);
    giver.personData[0x1F] = 9;
    giver.personData[0x50] = socialId;
    world.find(receiverId)->personData[0x1F] = 8;
    social.attributes = {giverId, receiverId, 0};
    auto& mine = world.inventory(ts2::sim::InventoryKind::Neighbor, 9)->singular;
    auto& theirs = world.inventory(ts2::sim::InventoryKind::Neighbor, 8)->singular;
    const auto put = [&](std::uint32_t guid, std::uint16_t flags = 1) {
        mine.push_back(std::make_shared<ts2::sim::InventoryToken>(ts2::sim::InventoryToken{guid, flags, 0, 0, 0, {7}}));
    };
    put(kVase);
    put(kStuck);
    put(kVase, 3);
    put(kVase, 0);
    put(kVase);
    put(kPalace);
    put(kPalace);
    put(0x12345678);
    Vm vm(code, {}, &world);
    const auto start = [&] {
        giver.thread = {};
        giver.thread.stackObjectId = socialId;
        giver.thread.temps[0] = 3;
        return vm.run(giver, 0x1000).outcome;
    };
    CHECK(start() == Outcome::Sleeping && vm.resume(giver).outcome == Outcome::False && mine.size() == 8);
    world.setAsksGift(true);
    CHECK(start() == Outcome::Sleeping && giver.thread.temps[0] == 3);
    const auto* asked = world.giftAsked();
    if (asked == nullptr || asked->gifts.size() != 4) {
        CHECK(!"the things to give are offered");
        return;
    }
    CHECK(asked->giver == 9 && asked->receiver == 8 && asked->gifts[0].number == 1 && asked->gifts[1].number == 5);
    world.answerGift(std::nullopt);
    CHECK(vm.resume(giver).outcome == Outcome::False && mine.size() == 8);
    CHECK(start() == Outcome::Sleeping);
    world.answerGift(std::vector<std::int16_t>{});
    CHECK(vm.resume(giver).outcome == Outcome::False);

    CHECK(start() == Outcome::Sleeping);
    world.answerGift(std::vector<std::int16_t>{1});
    CHECK(vm.resume(giver).outcome == Outcome::True && mine.size() == 8 && theirs.empty() && social.attributes[2] == 60);

    CHECK(start() == Outcome::Sleeping);
    world.answerGift(std::vector<std::int16_t>{5, 1, 3, 99, 0, -2});
    CHECK(vm.resume(giver).outcome == Outcome::True && mine.size() == 6 && theirs.size() == 2 && social.attributes[2] == 120);
    CHECK(theirs[0]->guid == kVase && theirs[0]->flags == 1 && theirs[0]->properties == std::vector<std::int16_t>({7}));

    CHECK(start() == Outcome::Sleeping && world.giftAsked()->gifts.size() == 2);
    world.answerGift(std::vector<std::int16_t>{4, 5});
    CHECK(vm.resume(giver).outcome == Outcome::True && theirs.size() == 4 && social.attributes[2] == 32767);

    put(kCastle);
    social.attributes[2] = 0;
    CHECK(start() == Outcome::Sleeping);
    world.answerGift(std::vector<std::int16_t>{static_cast<std::int16_t>(mine.size())});
    CHECK(vm.resume(giver).outcome == Outcome::True && theirs.size() == 5 && social.attributes[2] == 32767);
}

void purchasesAskForAnAmount() {
    using namespace ts2::content;
    const PurchaseAmount fridge{40, 200, 40, 50, 50, -1};
    CHECK(purchaseCost(fridge, 0) == 50 && purchaseCost(fridge, 1) == 51 && purchaseCost(fridge, 50) == 90);
    CHECK(purchasable(fridge, 500, 100000) == 160 && purchasable(fridge, -5, 100000) == 0);
    CHECK(purchasable(fridge, 160, 90) == 50 && purchasable(fridge, 160, 10) == 0);
    CHECK(purchasable({0, 300, 40, 50, 0, 20}, 100, 100000) == 20);
    CHECK(purchasable({0, 300, 0, 1, 50}, 100, 20) == 0 && purchasable({0, 300, 0, 1, 50}, 100, 50) == 100);
    CHECK(meterStep(0, 200, 79, 1) == 3 && meterStep(3, 200, 79, -1) == 0 && meterStep(200, 200, 79, 1) == 200);
    MemoryCodeSource code;
    const auto buy = [](std::uint8_t type) {
        auto in = dialog(type, 0x00);
        in.operands[11] = 1;
        return in;
    };
    code.add(kObjectGroup, 0x1000, bhav({buy(0x0E)}, 0, 8));
    code.add(kObjectGroup, 0x1001, bhav({buy(0x2A)}, 0, 8));
    code.add(kObjectGroup, 0x1002, bhav({buy(0x1B)}, 0, 3));
    code.add(kObjectGroup, 0x1003, bhav({expr(0x19, 2, 0x05, 0x07, 1, 1, E), expr(0x19, 4, 0x05, 0x07, 5000, 2, E), expr(0x19, 5, 0x05, 0x07, 48, 3, E), buy(0x1F)}, 0, 6));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    const auto start = [&](std::uint16_t tree) {
        w.controller->thread = {};
        return vm.run(*w.controller, tree).outcome;
    };
    CHECK(start(0x1000) == Outcome::Sleeping && vm.resume(*w.controller).outcome == Outcome::False);
    w.world.setAsksPurchase(true);
    CHECK(start(0x1000) == Outcome::Sleeping && w.world.purchaseAsked() != nullptr);
    CHECK(w.world.purchaseAsked()->amount.step == 50 && w.world.purchaseAsked()->amount.stock == -1);
    w.world.answerPurchase(75);
    CHECK(vm.resume(*w.controller).outcome == Outcome::True && w.controller->thread.temps[0] == 75);
    CHECK(start(0x1001) == Outcome::Sleeping && w.world.purchaseAsked()->amount.stock == 0);
    w.world.answerPurchase(std::nullopt);
    CHECK(vm.resume(*w.controller).outcome == Outcome::False);
    CHECK(start(0x1002) == Outcome::Error);
    CHECK(start(0x1003) == Outcome::Sleeping);
    const auto* paid = w.world.purchaseAsked();
    CHECK(paid != nullptr && paid->kind == ts2::sim::World::PurchaseRequest::Kind::Matchmaking && paid->neighbor == 48);
    CHECK(paid->amount.capacity == 5000 && paid->amount.price == 1 && paid->amount.step == 1 && paid->amount.fee == 0);
    w.world.answerPurchase(700);
    CHECK(vm.resume(*w.controller).outcome == Outcome::True && w.controller->thread.temps[0] == 700);
}

void vacationBenefitsGoToTheirSims() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({dialog(0x4A, 0x00)}));
    Behavior child = bhav({expr(0x09, 0, 0x02, 0x07, 48, T, F)}, 2);
    child.name = "CT - Am I Child?";
    code.add(kObjectGroup, 0x1001, child);
    Behavior give = bhav({expr(0x08, 2, 0x03, 0x09, 0, 1, E), expr(0x08, 3, 0x03, 0x09, 1, T, E)}, 2);
    give.name = "CT - Give";
    code.add(kObjectGroup, 0x1002, give);
    code.addConstants(kObjectGroup, 0x1011, {10, 3, 2, 1});
    SmallWorld w;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighbors[48].guid = 0x51515151;
    hood->neighbors[55];
    w.world.setNeighborhood(hood);
    Vm vm(code, {}, &w.world);
    const auto hold = [&](std::vector<std::int16_t> values) {
        w.world.inventory(ts2::sim::InventoryKind::Neighbor, 48)->singular = {
            std::make_shared<ts2::sim::InventoryToken>(ts2::sim::InventoryToken{0x334F2151, 0, 0, 0, 0, std::move(values)})};
    };
    auto start = [&] {
        w.controller->thread = {};
        w.controller->thread.stackObjectId = 5;
        return vm.run(*w.controller, 0x1000).outcome;
    };
    hold({9, 1, 3, 48, 55, 77});
    CHECK(start() == Outcome::Sleeping);
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);
    w.world.setAsksVacationBenefits(true);
    CHECK(start() == Outcome::Sleeping);
    const auto* asked = w.world.vacationBenefitsAsked();
    CHECK(asked != nullptr && asked->points == 2 && asked->travellers.size() == 2);
    CHECK(asked->travellers[0].child && !asked->travellers[1].child && !asked->travellers[0].bigfoot);
    CHECK(vm.resume(*w.controller).outcome == Outcome::Sleeping);
    w.world.answerVacationBenefits({{48, {true, false, true}}, {55, {false, false, false, false, false, true}}});
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);
    CHECK(w.controller->thread.temps[2] == 48 + 48 + 55 && w.controller->thread.temps[3] == 0 + 2 + 5);
    hold({9, 30, 100, 55});
    CHECK(start() == Outcome::Sleeping);
    CHECK(w.world.vacationBenefitsAsked()->points == 0 && w.world.vacationBenefitsAsked()->travellers.size() == 1);
    w.world.answerVacationBenefits({});
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);
    hold({8, 0, 1, 48});
    CHECK(start() == Outcome::True);
}

void charactersUseTheirTemplatesNames() {
    constexpr std::uint32_t kTemplateGroup = 0x7F57A034;
    struct Source : MemoryCodeSource {
        std::uint32_t ownCodeGroup(std::uint32_t group) override { return group == kObjectGroup ? kTemplateGroup : group; }
    } code;
    code.addStrings(kTemplateGroup, 0x12F, {"CT - Queue - Size", "CT - Host - Idle"});
    code.addStrings(kObjectGroup, 0x12F, {"CT - Old", "CT - Old"});
    Instruction run = primitiveCall(0x001C, T, F);
    run.operands[4] = 2;
    run.operands[5] = 2;
    code.add(kObjectGroup, 0x1000, bhav({run}));
    Behavior idle = bhav({expr(0x08, 0, 0x05, 0x07, 21, T, E)});
    idle.name = "CT - Host - Idle";
    code.add(kLampGroup, 0x100C, idle);
    SmallWorld w;
    auto& podium = w.world.create(kLampGroup, typed(kLampGuid));
    Vm vm(code, {}, &w.world);
    w.controller->thread.stackObjectId = podium.id;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True && w.controller->thread.temps[0] == 21);
}

void vacationAirfares() {
    using ts2::content::vacationAirfare;
    CHECK(vacationAirfare(500, 300, 7, 0, 1) == 500);
    CHECK(vacationAirfare(500, 300, 7, 1, 1) == 466);
    CHECK(vacationAirfare(500, 300, 7, 3, 2) == 800);
    CHECK(vacationAirfare(500, 300, 7, 6, 9) == 2700);
    CHECK((ts2::content::numberList("3,4,5,6,7") == std::vector<int>{3, 4, 5, 6, 7}));
    CHECK(ts2::content::numberList("").empty());
}

// "Where would you like to move the grave?" (type 0x1D) is the same box. With nobody to show it the
// grave stays: the dialog is false, as true would move it to the lot the temps happen to name.
void graveDestinationWaitsForThePick() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({dialog(0x1D, 0x00)}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    auto start = [&] {
        w.controller->thread = {};
        return vm.run(*w.controller, 0x1000).outcome;
    };
    CHECK(start() == Outcome::Sleeping);
    CHECK(vm.resume(*w.controller).outcome == Outcome::False);
    w.world.setAsksDestination(true);
    CHECK(start() == Outcome::Sleeping);
    CHECK(w.world.destinationAsked() != nullptr && w.world.destinationAsked()->kind == ts2::sim::World::DestinationRequest::Kind::Grave);
    w.world.answerDestination(ts2::sim::World::Destination{1, 31});
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);
    CHECK(w.controller->thread.temps[0] == 1 && w.controller->thread.temps[1] == 31);
}

// The windows that pick a pet answer false while nobody shows them, so no pet is adopted or given up.
void petPickersAreCancelledHeadless() {
    MemoryCodeSource code;
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    w.world.find(3)->arrays = {{1, 2}};
    for (const std::uint8_t type : std::array<std::uint8_t, 4>{0x37, 0x38, 0x3A, 0x3C}) {
        code.add(kObjectGroup, 0x1000, bhav({dialog(type, 0x00)}));
        w.controller->thread = {};
        CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::Sleeping);
        CHECK(vm.resume(*w.controller).outcome == Outcome::False);
    }
}

// "Who Do You Want to Give Up for Adoption?" leaves the pets picked in array 0, the lowest id first.
void givenUpPetsAreLeftInTheArray() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({dialog(0x37, 0x00)}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    w.world.setAsksSimPicker(true);
    auto& holder = *w.world.find(3);
    const auto start = [&] {
        holder.arrays = {{5, 9, 7}};
        w.controller->thread = {};
        w.controller->thread.stackObjectId = 3;
        CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::Sleeping);
        CHECK(w.world.simPickerAsked() != nullptr && w.world.simPickerAsked()->givesUpPets);
        CHECK((w.world.simPickerAsked()->neighbors == std::vector<std::int16_t>{5, 9, 7}));
    };
    start();
    w.world.answerSimPicker(std::vector<std::int16_t>{9, 5});
    CHECK(vm.resume(*w.controller).outcome == Outcome::True && (holder.arrays[0] == std::vector<std::int16_t>{5, 9}));
    start();
    w.world.answerSimPicker(std::nullopt);
    CHECK(vm.resume(*w.controller).outcome == Outcome::False && holder.arrays[0].size() == 3);
}

// "Adopt a Pet" shows only dogs and cats, each at the fee the global tree 0x0581 gives, and leaves the
// adopted pet's neighbor id in temp 0.
void petsAreAdopted() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({dialog(0x38, 0x00)}));
    code.add(0x7FD46CD0, 0x0581, bhav({expr(owner::kTemp, 0, op::kAssign, owner::kParam, 0, 1, E), expr(owner::kTemp, 0, op::kMultiply, owner::kLiteral, 100, T, E)}, 1));
    SmallWorld w;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    const auto neighbor = [&](std::int16_t id, std::int16_t species) {
        hood->neighborIds.insert(id);
        auto& data = hood->neighbors[id].personData;
        data.assign(0xD0, 0);
        data[0xBA] = species;
    };
    neighbor(5, 1);
    neighbor(6, 0);
    neighbor(7, 3);
    w.world.setNeighborhood(hood);
    Vm vm(code, {}, &w.world);
    w.world.setAsksAdoption(true);
    w.world.find(3)->arrays = {{5, 6, 7}};
    const auto start = [&] {
        w.controller->thread = {};
        w.controller->thread.temps[0] = 11;
        w.controller->thread.stackObjectId = 3;
        CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::Sleeping);
        CHECK(w.controller->thread.temps[0] == 11);
        const auto* asked = w.world.adoptionAsked();
        CHECK(asked != nullptr && asked->pets.size() == 2);
        CHECK(asked->pets[0].neighbor == 5 && asked->pets[0].fee == 500 && asked->pets[1].neighbor == 7 && asked->pets[1].fee == 700);
    };
    start();
    w.world.answerAdoption(ts2::sim::World::AdoptionAnswer{7, "Tom"});
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);
    CHECK(w.controller->thread.temps[0] == 7 && w.world.neighborFirstName(7) == "Tom" && w.world.renamedFirstNames().contains(7));
    start();
    w.world.answerAdoption(ts2::sim::World::AdoptionAnswer{5, ""});
    CHECK(vm.resume(*w.controller).outcome == Outcome::True && !w.world.neighborFirstName(5));
    start();
    w.world.answerAdoption(std::nullopt);
    CHECK(vm.resume(*w.controller).outcome == Outcome::False);
}

void partyGuestsArePicked() {
    MemoryCodeSource code;
    Instruction in = dialog(0x07, 0x00);
    in.operands[3] = 1;
    in.operands[4] = 2;
    in.operands[6] = 3;
    in.operands[10] = 0x14;
    in.operands[13] = 4;
    code.add(kObjectGroup, 0x1000, bhav({in}));
    code.addStrings(kObjectGroup, 0x12D, {"%d Guests Maximum", "Party by $Me", "Neighbors", "Guests"});
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    w.world.find(3)->arrays = {{5, 9, 7}};
    const auto start = [&] {
        w.controller->thread = {};
        w.controller->thread.stackObjectId = 3;
        w.controller->thread.temps[5] = 8;
        return vm.run(*w.controller, 0x1000).outcome;
    };
    CHECK(start() == Outcome::Sleeping && vm.resume(*w.controller).outcome == Outcome::True);
    CHECK(w.world.find(3)->arrays[0].size() == 3);
    w.world.setAsksSimPicker(true);
    CHECK(start() == Outcome::Sleeping && w.world.simPickerAsked() != nullptr);
    const auto asked = *w.world.simPickerAsked();
    CHECK(asked.title.starts_with("Party by ") && asked.title.find("$") == std::string::npos);
    CHECK(asked.most == "%d Guests Maximum" && asked.available == "Neighbors" && asked.picked == "Guests" && asked.limit == 8);
    CHECK((asked.neighbors == std::vector<std::int16_t>{5, 9, 7}));
    w.world.answerSimPicker(std::nullopt);
    CHECK(vm.resume(*w.controller).outcome == Outcome::False && w.world.find(3)->arrays[0].size() == 3);
    CHECK(start() == Outcome::Sleeping);
    w.world.answerSimPicker(std::vector<std::int16_t>{7, 5});
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);
    CHECK((w.world.find(3)->arrays[0] == std::vector<std::int16_t>{7, 5}));
}

void aSitterIsPicked() {
    MemoryCodeSource code;
    Instruction in = dialog(0x05, 0x00);
    in.operands[6] = 1;
    in.operands[13] = 2;
    code.add(kObjectGroup, 0x1000, bhav({in}));
    code.addStrings(kObjectGroup, 0x12D, {"Choose a Babysitter...", "Let %s babysit."});
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    w.world.setAsksTypePicker(true);
    w.world.find(3)->arrays = {{4, 2, 999}};
    const auto start = [&] {
        w.controller->thread = {};
        w.controller->thread.stackObjectId = 3;
        return vm.run(*w.controller, 0x1000).outcome;
    };
    CHECK(start() == Outcome::Sleeping && w.world.typePickerAsked() != nullptr && w.world.typePickerAsked()->sitters);
    const auto sitters = *w.world.typePickerAsked()->sitters;
    CHECK(sitters.title == "Choose a Babysitter..." && sitters.caption == "Let %s babysit.");
    CHECK(sitters.choices.size() == 2 && sitters.choices[0].object == 4 && sitters.choices[1].object == 2);
    w.world.answerTypePicker(std::nullopt);
    CHECK(vm.resume(*w.controller).outcome == Outcome::False && w.world.find(3)->arrays[0].size() == 3);
    CHECK(start() == Outcome::Sleeping);
    w.world.answerTypePicker(2u);
    CHECK(vm.resume(*w.controller).outcome == Outcome::True && w.world.find(3)->arrays[0] == std::vector<std::int16_t>{2});
}

// The object type picker (type 0x34, "Call Sim Options") lists the GUIDs array 0 holds in halves,
// title from byte 6 and caption from bytes 13-14. OK leaves only the picked GUID's halves in the
// array, Cancel is false and leaves the array. Without anyone showing it the dialog is true.
void typePickerWaitsForThePick() {
    MemoryCodeSource code;
    Instruction in = dialog(0x34, 0x00);
    in.operands[6] = 0x20;
    in.operands[13] = 0x21;
    code.add(kObjectGroup, 0x1000, bhav({in}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    // Just Talk 0xB1A6C732, Invite Household 0xB1A6C74E, Invite Over 0x71A6C717, as the game held them.
    const std::vector<std::int16_t> options{-14542, -20058, -14514, -20058, -14569, 29094};
    w.world.find(3)->arrays = {options};
    auto start = [&] {
        w.controller->thread = {};
        w.controller->thread.stackObjectId = 3;
        return vm.run(*w.controller, 0x1000).outcome;
    };
    CHECK(start() == Outcome::Sleeping);
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);  // nobody shows it
    w.world.setAsksTypePicker(true);
    CHECK(start() == Outcome::Sleeping);
    const auto* asked = w.world.typePickerAsked();
    CHECK(asked != nullptr && asked->asker == w.controller->id);
    CHECK((asked->types == std::vector<std::uint32_t>{0xB1A6C732, 0xB1A6C74E, 0x71A6C717}));
    CHECK(asked->title == 0x20 && asked->caption == 0x21 && asked->textGroup == kObjectGroup);
    w.world.answerTypePicker(std::nullopt);
    CHECK(vm.resume(*w.controller).outcome == Outcome::False);  // Cancel
    CHECK(w.world.find(3)->arrays[0] == options);
    CHECK(start() == Outcome::Sleeping);
    w.world.answerTypePicker(0xB1A6C732u);
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);
    CHECK((w.world.find(3)->arrays[0] == std::vector<std::int16_t>{-14542, -20058}));
    CHECK(w.world.typePickerAsked() == nullptr);
}

// Change Appearance (type 0x15) opens the appearance editor on the Sim running it and waits: true
// for OK, false for Cancel. Without anyone showing it the dialog is true.
void changeAppearanceWaitsForTheAnswer() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({dialog(0x15, 0x00)}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    auto start = [&] {
        w.controller->thread = {};
        return vm.run(*w.controller, 0x1000).outcome;
    };
    CHECK(start() == Outcome::Sleeping);
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);  // nobody shows it
    w.world.setAsksChangeAppearance(true);
    CHECK(start() == Outcome::Sleeping);
    const auto* asked = w.world.changeAppearanceAsked();
    CHECK(asked != nullptr && asked->asker == w.controller->id);
    CHECK(vm.resume(*w.controller).outcome == Outcome::Sleeping);  // still open
    w.world.answerChangeAppearance(false);
    CHECK(vm.resume(*w.controller).outcome == Outcome::False);
    CHECK(start() == Outcome::Sleeping);
    w.world.answerChangeAppearance(true);
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);
    CHECK(w.world.changeAppearanceAsked() == nullptr);
    CHECK(start() == Outcome::Sleeping && !w.world.changeAppearanceAsked()->surgery);
    w.world.answerChangeAppearance(true);
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);
    for (const std::int16_t flag : {std::int16_t{1}, std::int16_t{2}}) {
        w.controller->thread = {};
        w.controller->thread.temps[0] = flag;
        CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::Sleeping);
        CHECK(w.world.changeAppearanceAsked()->surgery == (flag == 1));
        w.world.answerChangeAppearance(true);
        CHECK(vm.resume(*w.controller).outcome == Outcome::True);
    }
}

void failedSurgeryGivesABotchedFace() {
    constexpr std::size_t kSpecies = 0xBA;
    MemoryCodeSource code;
    addGenericCallTree(code, 0x1000, 0x3B, {});
    ts2::sim::World world;
    ts2::sim::SimObject& sim = world.create(kObjectGroup, typed(0x0BADF00D, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    const auto call = [&] {
        sim.thread = {};
        return vm.run(sim, 0x1000).outcome;
    };
    CHECK(call() == Outcome::True);
    int asked = 0;
    bool given = true, hasFile = true;
    world.setFailedSurgery([&](const ts2::sim::SimObject& o) {
        ++asked;
        return o.id == sim.id && given;
    });
    CHECK(call() == Outcome::True && asked == 1);
    given = false;
    CHECK(call() == Outcome::False && asked == 2);
    world.setHasCharacterFile([&](std::int16_t) { return hasFile; });
    sim.personData[kSpecies] = 1;
    CHECK(call() == Outcome::False && asked == 2);
    hasFile = false;
    CHECK(call() == Outcome::True && asked == 2);
}

// Plan Outfit (type 0x11) opens the outfit planner on the Sim running it, for the category temp 0
// numbers (formal 2 is flag 8, and 6 counts as everyday), and waits like Change Appearance.
void planOutfitWaitsForTheAnswer() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 2, 1, E), dialog(0x11, 0x00)}));
    code.add(kObjectGroup, 0x1001, bhav({expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 6, 1, E), dialog(0x11, 0x00)}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    auto start = [&](std::uint16_t tree) {
        w.controller->thread = {};
        return vm.run(*w.controller, tree).outcome;
    };
    CHECK(start(0x1000) == Outcome::Sleeping);
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);  // nobody shows it
    w.world.setAsksPlanOutfit(true);
    CHECK(start(0x1000) == Outcome::Sleeping);
    const auto* asked = w.world.planOutfitAsked();
    CHECK(asked != nullptr && asked->asker == w.controller->id && asked->category == 0x08);
    CHECK(vm.resume(*w.controller).outcome == Outcome::Sleeping);  // still open
    w.world.answerPlanOutfit(false);
    CHECK(vm.resume(*w.controller).outcome == Outcome::False);
    CHECK(start(0x1001) == Outcome::Sleeping);
    asked = w.world.planOutfitAsked();
    CHECK(asked != nullptr && asked->category == 0x01);
    w.world.answerPlanOutfit(true);
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);
    CHECK(w.world.planOutfitAsked() == nullptr);
}

// Plan Business Outfit (type 0x29) opens on the Sim running it and waits like Plan Outfit.
void businessOutfitWaitsForTheAnswer() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({dialog(0x29, 0x00)}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    auto start = [&] {
        w.controller->thread = {};
        return vm.run(*w.controller, 0x1000).outcome;
    };
    CHECK(start() == Outcome::Sleeping);
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);  // nobody shows it
    w.world.setAsksBusinessOutfit(true);
    CHECK(start() == Outcome::Sleeping);
    const auto* asked = w.world.businessOutfitAsked();
    CHECK(asked != nullptr && asked->asker == w.controller->id);
    CHECK(vm.resume(*w.controller).outcome == Outcome::Sleeping);  // still open
    w.world.answerBusinessOutfit(false);
    CHECK(vm.resume(*w.controller).outcome == Outcome::False);
    CHECK(start() == Outcome::Sleeping);
    w.world.answerBusinessOutfit(true);
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);
    CHECK(w.world.businessOutfitAsked() == nullptr);
}

// Buy Clothing in a player's shop (type 0x2E): swimwear for 12345 each, worth 13005 to the shop, with 5 of
// 8 pieces left on the rack.
void shopClothesCartIsKept() {
    const ts2::scenegraph::Link top{0xEBCF3E27, 0x1C050000, 0x8001FFFE, 0}, bottom{0xEBCF3E27, 0x1C050000, 0x77, 1};
    MemoryCodeSource code;
    std::vector<Instruction> tree;
    const std::array<std::uint16_t, 8> locals{99, 2, 2345, 3005, 5, 8, 1, 1};
    for (std::uint16_t i = 0; i < locals.size(); ++i) {
        tree.push_back(expr(owner::kLocal, i, op::kAssign, owner::kLiteral, locals[i], static_cast<std::uint16_t>(i + 1), E));
    }
    Instruction buy = dialog(0x2E, 0x00);
    buy.operands[11] = 1;
    tree.push_back(buy);
    code.add(kObjectGroup, 0x1000, bhav(tree, 0, 8));

    ts2::sim::World world;
    const auto hood = twoFamilies();
    hood->lotNeighborhoods[10] = {};
    world.setNeighborhood(hood);
    world.setLotNumber(10);
    ts2::sim::SimObject& shopper = world.create(kObjectGroup, typed(0x0D000008, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    const auto& t = shopper.thread.temps;
    const auto start = [&] {
        shopper.thread = {};
        shopper.thread.temps[0] = 77;
        return vm.run(shopper, 0x1000).outcome;
    };
    CHECK(start() == Outcome::Sleeping);
    CHECK(vm.resume(shopper).outcome == Outcome::False);  // nobody shows it
    world.setAsksBuyClothes(true);
    auto* lot = world.inventory(ts2::sim::InventoryKind::Lot, 10);

    CHECK(start() == Outcome::Sleeping && t[0] == 0);
    const auto* asked = world.buyClothesAsked();
    CHECK(asked != nullptr && asked->asker == shopper.id && asked->shop && asked->stock == 5 && asked->mostStock == 8 && asked->cart.empty());
    CHECK(asked->choice.buyer == 8 && asked->choice.category == 0x08 && asked->choice.price == 12345 && asked->choice.value == 13005);
    const std::vector two{top, bottom}, one{bottom};
    world.answerBuyClothes(two);
    CHECK(vm.resume(shopper).outcome == Outcome::True && t[0] == 2 && lot->singular.size() == 1);
    CHECK(lot->singular.front()->properties[5] == 1);  // in a cart, not suggested

    // The rack opens on the same cart again, and Cancel leaves it.
    CHECK(start() == Outcome::Sleeping);
    CHECK(world.buyClothesAsked()->cart == two);
    world.answerBuyClothes(std::nullopt);
    CHECK(vm.resume(shopper).outcome == Outcome::False && t[0] == 0 && lot->singular.size() == 1);

    CHECK(start() == Outcome::Sleeping);
    world.answerBuyClothes(one);
    CHECK(vm.resume(shopper).outcome == Outcome::True && t[0] == -1);
    CHECK(ts2::sim::readClothingToken(*lot->singular.front())->pieces == one);

    // An empty cart takes its token along.
    CHECK(start() == Outcome::Sleeping);
    world.answerBuyClothes(std::vector<ts2::scenegraph::Link>{});
    CHECK(vm.resume(shopper).outcome == Outcome::True && t[0] == -1 && lot->singular.empty());
}

// Buy Clothing on a community lot (type 0x10), for the outfit and price in temps 0 and 1.
void boughtClothesArePaidAtOnce() {
    const ts2::scenegraph::Link top{0xEBCF3E27, 0x1C050000, 0x8001FFFE, 0}, bottom{0xEBCF3E27, 0x1C050000, 0x77, 1};
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({dialog(0x10, 0x00)}));
    ts2::sim::World world;
    world.setNeighborhood(twoFamilies());
    ts2::sim::SimObject& shopper = world.create(kObjectGroup, typed(0x0D000008, ts2::sim::kPersonType));
    constexpr std::size_t kFamily = 0x3D;
    shopper.personData[kFamily] = 6;
    Vm vm(code, {}, &world);
    ts2::sim::setFunds(vm.globals, 1000);
    world.setAsksBuyClothes(true);
    const auto start = [&] {
        shopper.thread = {};
        shopper.thread.temps[0] = 6;  // everyday, as 0 is
        shopper.thread.temps[1] = 120;
        return vm.run(shopper, 0x1000).outcome;
    };
    CHECK(start() == Outcome::Sleeping);
    const auto* asked = world.buyClothesAsked();
    CHECK(asked != nullptr && !asked->shop && asked->choice.outfit == 0 && asked->choice.category == 0x01 && asked->choice.price == 120);
    world.answerBuyClothes(std::nullopt);
    CHECK(vm.resume(shopper).outcome == Outcome::False && ts2::sim::funds(vm.globals) == 1000);

    CHECK(start() == Outcome::Sleeping);
    world.answerBuyClothes(std::vector{top, bottom});
    CHECK(vm.resume(shopper).outcome == Outcome::True && ts2::sim::funds(vm.globals) == 760);
    CHECK(world.familyWardrobeHas(6, top) && world.familyWardrobeHas(6, bottom));

    CHECK(start() == Outcome::Sleeping);
    world.answerBuyClothes(std::vector<ts2::scenegraph::Link>{});
    CHECK(vm.resume(shopper).outcome == Outcome::True && ts2::sim::funds(vm.globals) == 760);
}

// Buy Jewelry (types 0x0C and 0x2C) asks as Buy Clothing does, for jewelry. In a player's shop the cart
// goes on a shopping token, elsewhere the household pays at once.
void jewelryIsBoughtLikeClothes() {
    const ts2::scenegraph::Link ring{0x0C1FE246, 0x1C050000, 0x77, 0};
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({dialog(0x0C, 0x00)}));
    Instruction counter = dialog(0x2C, 0x00);
    counter.operands[11] = 1;
    code.add(kObjectGroup, 0x1001, bhav({expr(owner::kLocal, 2, op::kAssign, owner::kLiteral, 49, 1, E), counter}, 0, 8));
    ts2::sim::World world;
    const auto hood = twoFamilies();
    hood->lotNeighborhoods[10] = {};
    world.setNeighborhood(hood);
    world.setLotNumber(10);
    ts2::sim::SimObject& shopper = world.create(kObjectGroup, typed(0x0D000008, ts2::sim::kPersonType));
    constexpr std::size_t kFamily = 0x3D;
    shopper.personData[kFamily] = 6;
    Vm vm(code, {}, &world);
    ts2::sim::setFunds(vm.globals, 1000);
    const auto start = [&](std::uint16_t tree) {
        shopper.thread = {};
        shopper.thread.temps[1] = 49;
        return vm.run(shopper, tree).outcome;
    };
    CHECK(start(0x1000) == Outcome::Sleeping);
    CHECK(vm.resume(shopper).outcome == Outcome::False);  // nobody shows it
    world.setAsksBuyClothes(true);

    CHECK(start(0x1000) == Outcome::Sleeping);
    const auto* asked = world.buyClothesAsked();
    CHECK(asked != nullptr && asked->jewelry && !asked->shop && asked->choice.outfit == 0 && asked->choice.price == 49);
    world.answerBuyClothes(std::vector{ring});
    CHECK(vm.resume(shopper).outcome == Outcome::True && ts2::sim::funds(vm.globals) == 951 && world.familyWardrobeHas(6, ring));

    CHECK(start(0x1001) == Outcome::Sleeping);
    asked = world.buyClothesAsked();
    CHECK(asked != nullptr && asked->jewelry && asked->shop && asked->choice.price == 49);
    world.answerBuyClothes(std::vector{ring});
    const auto* lot = world.inventory(ts2::sim::InventoryKind::Lot, 10);
    CHECK(vm.resume(shopper).outcome == Outcome::True && shopper.thread.temps[0] == 1 && lot->singular.size() == 1);
    CHECK(ts2::sim::readClothingToken(*lot->singular.front())->pieces == std::vector{ring} && ts2::sim::funds(vm.globals) == 951);
}

// Buy Collar (type 0x36), with its price in the locals. The first local says whether a player owns the shop.
void collarsAreBoughtAtRack() {
    const ts2::scenegraph::Link collar{0x0C1FE246, 0x1C050000, 0x77, 0}, other{0x0C1FE246, 0x1C050000, 0x78, 0};
    MemoryCodeSource code;
    const Instruction rack = dialog(0x36, 0x00);
    for (const std::int16_t shop : std::array<std::int16_t, 2>{0, 1}) {
        code.add(kObjectGroup, static_cast<std::uint16_t>(0x1000 + shop),
                 bhav({expr(owner::kLocal, 0, op::kAssign, owner::kLiteral, shop, 1, E), expr(owner::kLocal, 1, op::kAssign, owner::kLiteral, 40, 2, E), rack}, 0, 8));
    }
    ts2::sim::World world;
    const auto hood = twoFamilies();
    hood->lotNeighborhoods[10] = {};
    world.setNeighborhood(hood);
    world.setLotNumber(10);
    ts2::sim::SimObject& shopper = world.create(kObjectGroup, typed(0x0D000008, ts2::sim::kPersonType));
    constexpr std::size_t kFamily = 0x3D;
    shopper.personData[kFamily] = 6;
    Vm vm(code, {}, &world);
    ts2::sim::setFunds(vm.globals, 1000);
    const auto& t = shopper.thread.temps;
    const auto start = [&](std::uint16_t tree) {
        shopper.thread = {};
        shopper.thread.temps[0] = 77;
        return vm.run(shopper, tree).outcome;
    };
    CHECK(start(0x1000) == Outcome::Sleeping);
    CHECK(vm.resume(shopper).outcome == Outcome::False);
    world.setAsksBuyClothes(true);

    CHECK(start(0x1000) == Outcome::Sleeping);
    const auto* asked = world.buyClothesAsked();
    CHECK(asked != nullptr && asked->collars && !asked->jewelry && !asked->shop && asked->choice.price == 40);
    world.answerBuyClothes(std::vector{collar, other});
    CHECK(vm.resume(shopper).outcome == Outcome::True && t[0] == 2 && ts2::sim::funds(vm.globals) == 920);
    CHECK(world.familyWardrobeHas(6, collar) && world.familyWardrobeHas(6, other));

    CHECK(start(0x1001) == Outcome::Sleeping);
    asked = world.buyClothesAsked();
    CHECK(asked != nullptr && asked->collars && asked->shop && asked->choice.price == 40);
    world.answerBuyClothes(std::vector{collar});
    const auto* lot = world.inventory(ts2::sim::InventoryKind::Lot, 10);
    CHECK(vm.resume(shopper).outcome == Outcome::True && t[0] == 1 && lot->singular.size() == 1 && ts2::sim::funds(vm.globals) == 920);
    CHECK(lot->singular.front()->properties[5] == 3);
    const auto token = ts2::sim::readClothingToken(*lot->singular.front());
    CHECK(token->pieces == std::vector{collar} && token->choice.collar);
}

// "Sew Clothing" (type 0x4D) for the category number in temp 0.
void sewnOutfitGoesInTemps() {
    const ts2::scenegraph::Link outfit{0xEBCF3E27, 0x2C17B74A, 0x946D3651, 7};
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({dialog(0x4D, 0x00)}));
    ts2::sim::World world;
    world.setNeighborhood(twoFamilies());
    ts2::sim::SimObject& sewer = world.create(kObjectGroup, typed(0x0D000008, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    const auto& t = sewer.thread.temps;
    const auto start = [&](std::int16_t category) {
        sewer.thread = {};
        sewer.thread.temps[0] = category;
        return vm.run(sewer, 0x1000).outcome;
    };
    CHECK(start(1) == Outcome::Sleeping);
    CHECK(vm.resume(sewer).outcome == Outcome::False);
    world.setAsksBuyClothes(true);
    for (const auto& [number, flag] : std::map<int, std::uint32_t>{{0, 1}, {1, 1}, {2, 8}, {3, 0x200}, {4, 0x20}, {5, 0x10}, {6, 0x40}, {7, 1}, {13, 0x200}, {16, 0x40}, {17, 1}}) {
        CHECK(start(static_cast<std::int16_t>(number)) == Outcome::Sleeping);
        CHECK(world.buyClothesAsked()->sewing && world.buyClothesAsked()->choice.category == flag);
        world.answerBuyClothes(std::nullopt);
        CHECK(vm.resume(sewer).outcome == Outcome::False && t[2] == 0);
    }
    CHECK(start(1) == Outcome::Sleeping);
    world.answerBuyClothes(std::vector{outfit});
    CHECK(vm.resume(sewer).outcome == Outcome::True);
    const std::array<std::uint16_t, 6> key{0x946D, 0x3651, 0x2C17, 0xB74A, 0xEBCF, 0x3E27};
    CHECK(std::equal(key.begin(), key.end(), t.begin() + 2, [](std::uint16_t a, std::int16_t b) { return a == static_cast<std::uint16_t>(b); }));
}

// "Custom Clothing" (type 0x4E) for the flags in temps 4 and 5.
void triedOnOutfitIsWorn() {
    const ts2::scenegraph::Link top{0xEBCF3E27, 0x2C17B74A, 0x946D3651, 0};
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({dialog(0x14, 0x00)}));
    ts2::sim::World world;
    ts2::sim::SimObject& shopper = world.create(kObjectGroup, typed(0x0D000008, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    const auto start = [&](std::int16_t category) {
        shopper.thread = {};
        shopper.thread.temps[0] = category;
        return vm.run(shopper, 0x1000).outcome;
    };
    CHECK(start(0) == Outcome::Sleeping);
    CHECK(vm.resume(shopper).outcome == Outcome::False);
    world.setAsksBuyClothes(true);
    for (const auto& [number, flag] : std::map<int, std::uint32_t>{{0, 1}, {2, 8}, {3, 0x200}, {6, 1}, {11, 0x40}}) {
        CHECK(start(static_cast<std::int16_t>(number)) == Outcome::Sleeping);
        CHECK(world.buyClothesAsked()->tryOn && world.buyClothesAsked()->choice.category == flag);
        world.answerBuyClothes(std::nullopt);
        CHECK(vm.resume(shopper).outcome == Outcome::False);
    }
    CHECK(start(0) == Outcome::Sleeping);
    world.answerBuyClothes(std::vector{top});
    CHECK(vm.resume(shopper).outcome == Outcome::True);
}

void customOutfitGoesInTemps() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({dialog(0x4E, 0x00)}));
    ts2::sim::World world;
    world.setNeighborhood(twoFamilies());
    ts2::sim::SimObject& sewer = world.create(kObjectGroup, typed(0x0D000008, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    auto& t = sewer.thread.temps;
    const auto start = [&] {
        sewer.thread = {};
        t[4] = 0x40;
        t[5] = 2;
        return vm.run(sewer, 0x1000).outcome;
    };
    CHECK(start() == Outcome::Sleeping);
    CHECK(vm.resume(sewer).outcome == Outcome::False);
    world.setAsksCustomClothing(true);
    CHECK(start() == Outcome::Sleeping);
    CHECK(world.customClothingAsked()->age == 0x40 && world.customClothingAsked()->gender == 2);
    world.answerCustomClothing(std::nullopt);
    CHECK(vm.resume(sewer).outcome == Outcome::False && t[4] == 0x40);
    CHECK(start() == Outcome::Sleeping);
    world.answerCustomClothing(ts2::scenegraph::Link{0xEBCF3E27, 0x2C17B74A, 0x946D3651, 0});
    CHECK(vm.resume(sewer).outcome == Outcome::True && t[2] == static_cast<std::int16_t>(0x946D) && t[3] == 0x3651 && t[7] == 0x3E27);
    Instruction outfitExists = primitiveCall(0x0001, T, F);
    outfitExists.operands[0] = 0x54;
    code.add(kObjectGroup, 0x1001, bhav({outfitExists}));
    CHECK(vm.run(sewer, 0x1001).outcome == Outcome::False);
    world.setOutfitExists([](const ts2::scenegraph::Link& outfit) { return outfit.instance == 0x946D3651; });
    CHECK(vm.run(sewer, 0x1001).outcome == Outcome::True);
}

ts2::sim::OutfitRecord sewingPattern() {
    using ts2::propset::Property;
    const auto number = [](const char* name, std::uint32_t value) { return Property{ts2::propset::kUintType, name, value, {}, {}}; };
    const auto text = [](const char* name, const char* value) { return Property{ts2::propset::kStringType, name, 0, value, {}}; };
    return {{number("age", 0x48), number("gender", 1), number("resourcekeyidx", 0), number("shapekeyidx", 1), number("numoverrides", 2), text("override0subset", "part1"),
             number("override0resourcekeyidx", 2), text("override1subset", "flesh"), number("override1resourcekeyidx", 3)},
            {{0xE519C933, 1, 1, 0}, {0xFC6EB1F7, 1, 2, 0}, {0x49596978, 1, 3, 0}, {0x49596978, 1, 4, 0}}};
}

void customOutfitKeepsPattern() {
    const auto outfit = ts2::sim::sewnOutfit(sewingPattern(), {0x40, 1, {1, 0, 5}});
    const auto props = ts2::propset::parse(ts2::propset::writeBinary(outfit.properties));
    CHECK(ts2::propset::number(props, "age") == 0x40 && ts2::propset::number(props, "gender") == 1);
    CHECK(ts2::propset::number(props, "numoverrides") == 4 && outfit.links.size() == 6);
    const auto material = [&](const std::string& subset) {
        for (int i = 0; i < 4; ++i) {
            const std::string name = "override" + std::to_string(i);
            if (props.at(name + "subset") == subset) {
                return outfit.links.at(ts2::propset::number(props, name + "resourcekeyidx"));
            }
        }
        return ts2::scenegraph::Link{};
    };
    CHECK((material("flesh") == ts2::scenegraph::Link{0x49596978, 1, 4, 0}));
    CHECK(material("part1").instance == 0xFFB3A0A4 && material("part2").instance == 0xFF9379BC && material("part3").instance == 0xFF3AB43A);
    auto broken = sewingPattern();
    broken.properties.resize(4);
    const auto throws = [&] {
        try {
            ts2::sim::sewnOutfit(broken, {});
        } catch (const std::runtime_error&) {
            return true;
        }
        return false;
    };
    CHECK(throws());
}

void customOutfitsHaveOwnKeys() {
    const ts2::scenegraph::Link girl{0xEBCF3E27, 0x2C17B74A, 0x946D364F, 0}, boy{0xEBCF3E27, 0x2C17B74A, 0x946D3650, 0};
    const auto none = [](const ts2::scenegraph::Link&) { return false; };
    ts2::dbpf::PackageImage package;
    const auto sew = [&](const ts2::scenegraph::Link& pattern, const ts2::sim::SewnClothes& clothes, const std::function<bool(const ts2::scenegraph::Link&)>& taken) {
        return ts2::sim::addSewnOutfit(package, pattern, clothes, ts2::sim::sewnOutfit(sewingPattern(), clothes), taken).instance;
    };
    CHECK(sew(girl, {1, 1, {1, 2, 3}}, none) == girl.instance + 321);
    CHECK(sew(girl, {1, 1, {1, 2, 3}}, none) == girl.instance + 321 && package.resources.size() == 2);
    CHECK(sew(boy, {1, 2, {0, 2, 3}}, none) == boy.instance + 1320);
    CHECK(sew(boy, {1, 2, {4, 0, 0}}, [&](const ts2::scenegraph::Link& k) { return k.instance == boy.instance + 4; }) == boy.instance + 1004);
    const auto again = ts2::dbpf::readImage(ts2::dbpf::writeImage(package));
    CHECK(again.resources.size() == 6);
    package = again;
    CHECK(sew(boy, {1, 2, {0, 2, 3}}, none) == boy.instance + 1320 && package.resources.size() == 6);
}

// Suggest an Outfit (type 0x31) for a shopper, then Generic Sims Call 0x46 at the register. The locals
// are swimwear (2) for 12 each, with the shop's value 13005 as 3005 and one ten thousand.
void suggestedOutfitIsKeptUntilPaid() {
    const ts2::scenegraph::Link top{0xEBCF3E27, 0x1C050000, 0x8001FFFE, 0}, bottom{0xEBCF3E27, 0x1C050000, 0x77, 1}, gone{0xEBCF3E27, 1, 2, 0};
    MemoryCodeSource code;
    code.resources = {top, bottom};
    std::vector<Instruction> tree;
    const std::array<std::uint16_t, 6> locals{99, 2, 12, 3005, 0, 1};
    for (std::uint16_t i = 0; i < locals.size(); ++i) {
        tree.push_back(expr(owner::kLocal, i, op::kAssign, owner::kLiteral, locals[i], static_cast<std::uint16_t>(i + 1), E));
    }
    Instruction suggest = dialog(0x31, 0x00);
    suggest.operands[11] = 1;
    tree.push_back(suggest);
    code.add(kObjectGroup, 0x1000, bhav(tree, 0, 6));
    addGenericCallTree(code, 0x1001, 0x46, {1, 1, 0, 0, 0});
    addGenericCallTree(code, 0x1002, 0x46, {1, 0, 0, 0, 0});
    addGenericCallTree(code, 0x1003, 0x46, {2, 0, 0, 0, 0});

    ts2::sim::World world;
    const auto hood = twoFamilies();
    hood->lotNeighborhoods[10] = {};
    world.setNeighborhood(hood);
    world.setLotNumber(10);
    ts2::sim::SimObject& shopper = world.create(kObjectGroup, typed(0x0D000008, ts2::sim::kPersonType));
    Vm vm(code, {}, &world);
    const auto& t = shopper.thread.temps;
    const auto start = [&] {
        shopper.thread = {};
        return vm.run(shopper, 0x1000).outcome;
    };
    CHECK(start() == Outcome::Sleeping);
    CHECK(vm.resume(shopper).outcome == Outcome::False);  // nobody shows it
    world.setAsksSuggestOutfit(true);
    auto* lot = world.inventory(ts2::sim::InventoryKind::Lot, 10);
    CHECK(lot != nullptr && lot->singular.empty());

    CHECK(start() == Outcome::Sleeping);
    const auto* asked = world.suggestOutfitAsked();
    CHECK(asked != nullptr && asked->asker == shopper.id && asked->choice.buyer == 8 && asked->choice.outfit == 2);
    CHECK(asked->choice.category == 0x08 && asked->choice.price == 12 && asked->choice.value == 13005);
    world.answerSuggestOutfit(std::nullopt);
    CHECK(vm.resume(shopper).outcome == Outcome::False && lot->singular.empty());

    CHECK(start() == Outcome::Sleeping);
    const std::vector three{top, bottom, gone}, two{top, gone}, one{top};
    world.answerSuggestOutfit(three);
    CHECK(vm.resume(shopper).outcome == Outcome::True && t[0] == 3 && lot->singular.size() == 1);
    const auto token = lot->singular.front();
    CHECK(token->guid == 0x1085F757 && token->flags == 9 && token->category == 0 && token->properties.size() == 13 + 3 * 8);
    const auto firstValues = std::vector<std::int16_t>(token->properties.begin(), token->properties.begin() + 13);
    const std::vector<std::int16_t> wanted{8, 0, 36, 3, 9015, 2, 0, 0, 0, 8, 2, 12, 13005};
    CHECK(firstValues == wanted);
    const auto kept = ts2::sim::readClothingToken(*token);
    CHECK(kept && kept->pieces == three && kept->choice.value == 13005);

    // The same suggestion again takes the token over, with only its own pieces.
    CHECK(start() == Outcome::Sleeping);
    world.answerSuggestOutfit(two);
    CHECK(vm.resume(shopper).outcome == Outcome::True && t[0] == -1 && lot->singular.size() == 1);
    CHECK(ts2::sim::readClothingToken(*token)->pieces == two);

    // A shopper who isn't played puts them on, and the owner is paid back for each piece.
    CHECK(vm.run(shopper, 0x1001).outcome == Outcome::True && t[1] == 2 && t[2] == 2 && t[3] == 6010);
    CHECK(shopper.boughtClothes.size() == 1 && shopper.boughtClothes.front().category == 0x08);
    CHECK(shopper.boughtClothes.front().pieces == one && !world.familyWardrobeHas(6, top));
    // One who is played gets them in the family's wardrobe, where a missing piece doesn't go.
    CHECK(vm.run(shopper, 0x1002).outcome == Outcome::True && t[1] == 1 && t[2] == 1 && t[3] == 3005);
    CHECK(world.familyWardrobeHas(6, top) && !world.familyWardrobeHas(6, gone));
    CHECK(vm.run(shopper, 0x1002).outcome == Outcome::True && t[1] == 2);  // already owned
    CHECK(vm.run(shopper, 0x1003).outcome == Outcome::False);
    token->properties.pop_back();
    CHECK(vm.run(shopper, 0x1002).outcome == Outcome::False);
}

// The message box as the newspaper's job offer asks it: type 2 with the title, text and three
// buttons from string table 0x12D, tokens filled. Take Job is true, Look Again false with 0 in the
// temp byte 7 names, End Search false with 1. A missing button text is left empty for the usual one.
void messageBoxWaitsForAButton() {
    MemoryCodeSource code;
    Instruction in = dialog(0x02, 0x48);  // temp 4
    in.operands[6] = 1;
    in.operands[13] = 2;
    in.operands[3] = 10;
    in.operands[4] = 11;
    in.operands[0] = 12;
    code.add(kObjectGroup, 0x1000, bhav({expr(owner::kLocal, 1, op::kAssign, owner::kLiteral, 2, 1, E), in}, 0, 2));
    std::vector<std::string> texts(12);
    texts[0] = "SimCity Times";
    texts[1] = "An opening for $Local:0 days as a $JobTitle:0:1.";
    texts[9] = "Take Job";
    texts[10] = "Look Again";
    code.addStrings(kObjectGroup, 0x12D, texts);
    code.addStrings(kObjectGroup, 0x93, {"Unemployed", "File Clerk"});
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    auto start = [&] {
        w.controller->thread = {};
        return vm.run(*w.controller, 0x1000).outcome;
    };
    CHECK(start() == Outcome::Sleeping);
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);  // nobody shows it
    w.world.setAsksMessages(true);
    CHECK(start() == Outcome::Sleeping);
    const auto* asked = w.world.messageAsked();
    CHECK(asked != nullptr && asked->asker == w.controller->id && asked->type == 2);
    CHECK(asked->title == "SimCity Times" && asked->message == "An opening for 0 days as a Unemployed.");
    CHECK((asked->buttons == std::vector<std::string>{"Take Job", "Look Again", ""}));
    w.world.answerMessage(1);
    CHECK(vm.resume(*w.controller).outcome == Outcome::False && w.controller->thread.temps[4] == 0);
    CHECK(start() == Outcome::Sleeping);
    w.world.answerMessage(2);
    CHECK(vm.resume(*w.controller).outcome == Outcome::False && w.controller->thread.temps[4] == 1);
    CHECK(start() == Outcome::Sleeping);
    w.world.answerMessage(0);
    CHECK(vm.resume(*w.controller).outcome == Outcome::True);
    CHECK(w.world.messageAsked() == nullptr);
    // An asker removed from the lot takes its box with it.
    CHECK(start() == Outcome::Sleeping);
    w.world.remove(*w.controller);
    CHECK(w.world.messageAsked() == nullptr);
}

// Texts that name households, lots, neighborhoods, outing groups and the scripts' values, such as the
// deeds' "Buy Property" and the cemetery question. A name the neighborhood lacks leaves its token in place.
void textsNameHouseholdsLotsAndGroups() {
    struct DescribedSource : MemoryCodeSource {
        std::optional<std::string> catalogString(std::uint32_t, std::uint16_t, std::size_t index) override {
            return index == 0 ? "Lamp" : "It glows.";
        }
    } code;
    const std::vector<std::pair<std::string, std::string>> cases{
        {"$LotNameLocalByLotId:0", "Gothier Green"}, {"$LotNameLocalByLotId:3", "$LotNameLocalByLotId:3"},
        {"$LotNameLocal:1", "165 Sim Lane"},         {"$NeighborhoodLocal:2", "Downtown"},
        {"$PrimaryNeighborhood", "Pleasantview"},    {"The $Family home", "The Goth home"},
        {"$FamilyAssets:4", "20,500"},               {"$GroupName:5", "Night City Teens"},
        {"$CatalogLocal:6", "It glows."},            {"$$PropertyGlobalString:7:8", "$12,345"},
    };
    std::vector<std::string> texts;
    for (const auto& c : cases) {
        texts.push_back(c.first);
    }
    code.addStrings(kObjectGroup, 0x12D, texts);
    code.addStrings(0x7FD46CD0, 0x133, {"luaLotValue"});
    SmallWorld w;
    code.addObjectType(kObjectGroup, w.controller->definition);
    const std::int16_t values[]{31, 7, 3, 99, 5, 2, w.controller->id, 0x133, 1};
    std::vector<Instruction> tree;
    for (std::uint16_t i = 0; i < std::size(values); ++i) {
        tree.push_back(expr(owner::kLocal, i, op::kAssign, owner::kLiteral, static_cast<std::uint16_t>(values[i]), static_cast<std::uint8_t>(i + 1), E));
    }
    Instruction in = dialog(0x00, 0x00);
    in.operands[13] = 1;
    in.operands[8] = 0x02;  // the text's line comes from temp 0
    tree.push_back(in);
    code.add(kObjectGroup, 0x1000, bhav(tree, 0, std::size(values)));
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->id = 1;
    hood->neighborhoodNames = {{1, "Pleasantview"}, {3, "Downtown"}};
    hood->lotNames = {{31, "Gothier Green"}, {12, "165 Sim Lane"}};
    hood->lotTypes[12] = 0;
    hood->familyLots[5] = 12;
    hood->familyFunds[5] = 500;
    hood->familyNames[5] = "Goth";
    hood->neighbors[7].personData.assign(0x3E, 0);
    hood->neighbors[7].personData[0x3D] = 5;
    hood->groupNames = {"Outing", "Night City Teens"};
    auto record = std::make_shared<ts2::ngbh::Neighborhood>();
    record->global.singular.push_back({0xAFE3C527, 0, 0, 0, 0, {14, 2, 2}});
    hood->record = record;
    w.world.setNeighborhood(hood);
    w.world.setSavedLotMoneyReader([](std::int32_t) { return ts2::sim::World::SavedLotMoney{0, 20000}; });
    auto scripts = std::make_shared<ts2::sim::LuaRuntime>();
    scripts->properties["luaLotValue"] = std::int32_t{12345};
    w.world.setScripts(scripts);
    w.world.setAsksMessages(true);
    Vm vm(code, {}, &w.world);
    for (std::size_t i = 0; i < cases.size(); ++i) {
        w.controller->thread = {};
        w.controller->thread.temps[0] = static_cast<std::int16_t>(i + 1);
        w.controller->thread.stackObjectId = 7;
        CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::Sleeping);
        const auto* asked = w.world.messageAsked();
        CHECK(asked != nullptr);
        if (asked != nullptr && asked->message != cases[i].second) {
            std::printf("%s -> %s\n", cases[i].first.c_str(), asked->message.c_str());
        }
        CHECK(asked != nullptr && asked->message == cases[i].second);
        w.world.answerMessage(0);
        CHECK(vm.resume(*w.controller).outcome == Outcome::True);
    }
}

// A semi-global tree's message box takes its texts from the code owner's own group, as the careers'
// "Sub - Chance Card - Dialog" does: type 2 with byte 8 0x0E, the text and two buttons from temps
// 0-2, the title #18 and the third button #19, which every career object holds as "$Me" and
// "Ignore". The careers' semi-global table has other texts at those lines.
void semiGlobalMessageBoxTakesTheOwnersTexts() {
    MemoryCodeSource code;
    Instruction in = dialog(0x02, 0x00);
    in.operands[0] = 19;
    in.operands[6] = 18;
    in.operands[8] = 0x0E;
    code.add(kSemiGroup, 0x2000, bhav({in}));
    std::vector<std::string> career(22), semiGlobal(22);
    career[17] = "Career";
    career[18] = "Ignore";
    career[19] = "A chance to shine.";
    career[20] = "Work late";
    career[21] = "Go home";
    semiGlobal[17] = "$NameLocal:2 has brought a friend home from work today.";
    semiGlobal[18] = "$Me has been promoted to $JobTitle:1:0!";
    code.addStrings(kObjectGroup, 0x12D, career);
    code.addStrings(kSemiGroup, 0x12D, semiGlobal);
    SmallWorld w;
    w.world.setAsksMessages(true);
    Vm vm(code, {}, &w.world);
    w.controller->thread = {};
    w.controller->thread.temps[0] = 20;
    w.controller->thread.temps[1] = 21;
    w.controller->thread.temps[2] = 22;
    CHECK(vm.run(*w.controller, 0x2000).outcome == Outcome::Sleeping);
    const auto* asked = w.world.messageAsked();
    CHECK(asked != nullptr && asked->title == "Career" && asked->message == "A chance to shine.");
    CHECK((asked->buttons == std::vector<std::string>{"Work late", "Go home", "Ignore"}));
}

// The phone's "Hey $NeighborLocal:1, is $NeighborLocal:0 available to talk?" box (byte 7 0x04)
// shows the portrait of the neighbor whose neighbor id the stack object id holds, the caller. With
// byte 7 0x02 it shows no picture, and an id no neighbor has shows none either.
void messageBoxShowsTheStackNeighborsPortrait() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({dialog(0x01, 0x04)}));
    code.add(kObjectGroup, 0x1001, bhav({dialog(0x01, 0x02)}));
    code.addStrings(kObjectGroup, 0x12D, {"Hello?"});
    SmallWorld w;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighbors[9].guid = 0x51515151;
    w.world.setNeighborhood(hood);
    w.world.setAsksMessages(true);
    Vm vm(code, {}, &w.world);
    // The picture asked for, -1 for no box. Each box is answered so the next can show.
    auto picture = [&](std::uint16_t tree, std::int16_t stack) {
        w.controller->thread = {};
        w.controller->thread.stackObjectId = stack;
        CHECK(vm.run(*w.controller, tree).outcome == Outcome::Sleeping);
        const auto* box = w.world.messageAsked();
        const int neighbor = box != nullptr && box->pictureType == 0 ? box->pictureNeighbor : -1;
        w.world.answerMessage(0);
        CHECK(vm.resume(*w.controller).outcome == Outcome::True);
        return neighbor;
    };
    CHECK(picture(0x1000, 9) == 9);
    CHECK(picture(0x1001, 9) == 0);
    CHECK(picture(0x1000, 99) == 0);
}

// New objects lead themselves (object data 0x13), as every saved single-tile object does, so code
// that takes "stack obj's lead tile object ID" as the stack object (CT - Intersect IDs) keeps it.
void newObjectsLeadThemselves() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kStackObjectId, 0, op::kAssign, owner::kStackObjectData, 0x13, 1, E),
        expr(owner::kTemp, 0, op::kAssign, owner::kStackObjectData, 0x0B, T, E),
    }));
    ts2::sim::World world;
    auto& me = world.create(kObjectGroup, typed(kChairGuid));
    auto& marker = world.create(kObjectGroup, typed(kFridgeGuid));
    CHECK(marker.data[0x13] == marker.id && me.data[0x13] == me.id);
    me.thread.stackObjectId = marker.id;
    Vm vm(code, {}, &world);
    CHECK(vm.run(me, 0x1000).outcome == Outcome::True && me.thread.temps[0] == marker.id);
}

void findLocationForPassesOverARemovedObject() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({removeObject(1, 0x00, 1, F), call(0x0010, T, F)}));
    Instruction away = call(0x0010, T, F);
    away.operands = {1, 0, 0x08, 0, owner::kStackObjectId, 0, 0, owner::kMyData, 0x0B, 0};
    code.add(kObjectGroup, 0x1001, bhav({away}));
    SmallWorld w;
    ts2::sim::SimObject& sim = *w.world.find(5);
    sim.tile = ts2::sim::Tile{3, 4, 1};
    auto& broom = w.world.create(kObjectGroup, typed(0x51515151));
    sim.thread.stackObjectId = broom.id;
    Vm vm(code, {}, &w.world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::False);
    CHECK(vm.run(sim, 0x1001).outcome == Outcome::False);
    sim.thread.stackObjectId = 0;
    CHECK(vm.run(sim, 0x1001).outcome == Outcome::Error);
}

void scriptsPressButtons() {
    MemoryCodeSource code;
    code.addStrings(kObjectGroup, 0x96, {"0x480e8304", "0x37d97b25", ""});
    Instruction press = call(0x0022, T, F);
    press.operands = {0, 0, 0, 1, 0, 0};
    code.add(kObjectGroup, 0x1000, bhav({press}));
    press.operands[3] = 2;
    code.add(kObjectGroup, 0x1001, bhav({press}));
    SmallWorld w;
    ts2::sim::SimObject& sim = *w.world.find(5);
    Vm vm(code, {}, &w.world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    const auto pressed = w.world.takeButtonPress();
    CHECK(pressed && pressed->top == 0x480E8304 && pressed->button == 0x37D97B25 && !w.world.takeButtonPress());
    CHECK(vm.run(sim, 0x1001).outcome == Outcome::Error && !w.world.takeButtonPress());
}

void beachFindsGoToTheHousehold() {
    MemoryCodeSource code;
    Instruction give = call(0x0001, T, F);
    give.operands[0] = 0x51;
    code.add(kObjectGroup, 0x1000, bhav({give}));
    SmallWorld w;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->familyLots[3] = 1;
    w.world.setNeighborhood(hood);
    ts2::sim::SimObject& sim = *w.world.find(5);
    sim.personData[0x3D] = 3;
    Vm vm(code, {}, &w.world);
    const auto dig = [&](std::int16_t first, std::int16_t second) {
        sim.thread.temps[0] = sim.id;
        sim.thread.temps[1] = first;
        sim.thread.temps[2] = second;
        CHECK(vm.run(sim, 0x1000).outcome == Outcome::False);
        return w.world.familyWardrobe(3).size();
    };
    CHECK(dig(0, 1) == 0);
    w.world.setBeachJewelry([](std::size_t index) {
        return index < 4 ? std::optional(ts2::scenegraph::Link{0x0C1FE246, 1, static_cast<std::uint32_t>(index), 0}) : std::nullopt;
    });
    CHECK(dig(0, 2) == 2 && dig(2, -1) == 2 && dig(1, 4) == 3);
    sim.personData[0x3D] = 4;
    CHECK(dig(3, 3) == 3 && w.world.familyWardrobe(4).empty());
}

void aSimBeingDeletedIsNoNeighborsSim() {
    ts2::sim::World world;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {7};
    hood->neighbors[7].guid = 0x51515151;
    world.setNeighborhood(hood);
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    CHECK(world.neighborData(7, 0) == sim.id);

    ts2::sim::World leaving;
    leaving.setNeighborhood(hood);
    leaving.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType)).deleting = true;
    CHECK(leaving.neighborData(7, 0) == 0);
}

void friendsWithoutACharacterFileDontCount() {
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {7, 8, 9};
    for (const std::int16_t id : hood->neighborIds) {
        hood->neighbors[id].guid = 0x500u + static_cast<std::uint32_t>(id);
        hood->neighbors[id].personData.assign(0x50, 0);
        hood->neighbors[id].personData[0x3D] = id;
    }
    hood->familyMembers[7] = {0x507};
    for (const std::int16_t other : {std::int16_t{8}, std::int16_t{9}}) {
        hood->relationships[{std::int16_t{7}, other}] = {50, 0x10};
        hood->relationships[{other, std::int16_t{7}}] = {50, 0x10};
    }
    ts2::sim::World world;
    world.setNeighborhood(hood);
    CHECK(world.mutualFriends(7) == 2);
    world.setHasCharacterFile([](std::int16_t neighbor) { return neighbor != 9; });
    CHECK(world.mutualFriends(7) == 1 && world.familyFriends(7) == 2);
    ts2::sim::SavedNeighbor born = hood->neighbors[9];
    born.guid = 0x600;
    const auto id = world.addNeighbor(std::move(born));
    CHECK(id && world.hasOwnCharacter(*id) && !world.hasOwnCharacter(9) && world.hasOwnCharacter(8));
    if (id) {
        world.neighborRelationship(7, *id) = {50, 0x10};
        world.neighborRelationship(*id, 7) = {50, 0x10};
    }
    CHECK(world.mutualFriends(7) == 2);
}

void fencePostObjectsStandOnNoTile() {
    MemoryCodeSource code;
    Instruction next = call(0x001F, T, F);
    next.operands = {0, 0, 0, 0, 0x88, owner::kStackObjectId, 0, 0};
    code.add(kObjectGroup, 0x1000, bhav({next}));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& chair = world.create(kObjectGroup, typed(0x51515152));
    auto& lamp = world.create(kObjectGroup, typed(0x51515153));
    auto& table = world.create(kObjectGroup, typed(0x51515154));
    chair.tile = lamp.tile = table.tile = ts2::sim::Tile{3, 4, 1};
    lamp.data[0x2A] = 0x2300;
    sim.thread.stackObjectId = chair.id;
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True && sim.thread.stackObjectId == table.id);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True && sim.thread.stackObjectId == chair.id);
    sim.thread.stackObjectId = lamp.id;
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::Error);
}

void removeObjectRefusesProtectedObjects() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({removeObject(1, 0x00, T, F)}));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& special = world.create(kObjectGroup, typed(0xCC7B08F8));
    sim.thread.stackObjectId = special.id;
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::False);
    CHECK(world.find(special.id) != nullptr);
}

void removingMeEndsTheRunUnlessReturnImmediately() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({removeObject(0, 0x00, T, F)}));
    code.add(kObjectGroup, 0x1001, bhav({
        removeObject(0, 0x01, 1, F),
        expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 4, T, E),
    }));
    ts2::sim::World world;
    auto& a = world.create(kObjectGroup, typed(kFridgeGuid));
    auto& b = world.create(kObjectGroup, typed(kFridgeGuid));
    Vm vm(code, {}, &world);
    CHECK(vm.run(a, 0x1000).outcome == Outcome::MeRemoved);
    CHECK(!a.thread.isRunning());
    CHECK(vm.run(b, 0x1001).outcome == Outcome::True);
    CHECK(b.thread.temps[0] == 4);
    CHECK(world.size() == 0);
}

// The game only queues the delete: until the end of the tick a removed object keeps its id, so the
// remover may still write its data and removing it again is true, while searches skip it.
void removedObjectsKeepTheirDataUntilPurge() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({
        removeObject(1, 0x00, 1, F),
        expr(owner::kStackObjectSemiAttribute, 2, op::kAssign, owner::kLiteral, 7, 2, E),
        removeObject(1, 0x00, T, F),
    }));
    ts2::sim::World world;
    auto& me = world.create(kObjectGroup, typed(kChairGuid));
    auto& gone = world.create(kObjectGroup, typed(kFridgeGuid));
    const std::int16_t goneId = gone.id;
    me.thread.stackObjectId = goneId;
    Vm vm(code, {}, &world);
    CHECK(vm.run(me, 0x1000).outcome == Outcome::True);
    CHECK(world.find(goneId) == nullptr && world.size() == 1);
    CHECK(world.findIncludingRemoved(goneId) != nullptr && world.findIncludingRemoved(goneId)->semiAttributes[2] == 7);
    world.purge();
    CHECK(world.findIncludingRemoved(goneId) == nullptr);
}

// A removed object leaves its container's slot and the lot at once, so the hand it was in can take
// the next object in the same tick (a stove swaps the food in a Sim's hand for a baking pan).
void removedObjectsLeaveTheirSlotAtOnce() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({removeObject(1, 0x00, T, F)}));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType), 1);
    auto& food = world.create(kObjectGroup, typed(kFridgeGuid));
    sim.slots[0] = food.id;
    food.data[2] = sim.id;
    food.data[3] = 0;
    food.x = sim.x = 3 << 16;
    food.y = sim.y = 4 << 16;
    sim.thread.stackObjectId = food.id;
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    CHECK(sim.slots[0] == 0 && food.data[2] == 0 && food.data[3] == -1);
    CHECK(food.x == ts2::sim::kOffLot && food.data[0x1D] == -1);
}

void removedSimsKeepWhatTheyGained() {
    constexpr std::size_t kCooking = 0x0A, kPosture = 0x01;
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({removeObject(1, 0x00, T, F)}));
    ts2::sim::World world;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {27};
    hood->neighbors[27].guid = 0x51515151;
    hood->neighbors[27].personData.assign(ts2::sim::kPersonDataCount, 0);
    world.setNeighborhood(hood);
    const std::int16_t remover = world.create(kObjectGroup, typed(0x0A000001)).id;
    auto& visitor = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    visitor.personData[kCooking] = 700;
    visitor.personData[kPosture] = 3;
    const std::int16_t visitorId = visitor.id;
    Vm vm(code, {}, &world);
    CHECK(!world.neighborPersonDataChanged(27));
    CHECK(vm.runOnObjectNow(*world.find(remover), kObjectGroup, 0x1000, visitorId, {}).outcome == Outcome::True);
    CHECK(world.neighborPersonDataChanged(27) && (*world.livePersonData(27))[kCooking] == 700);
    CHECK((*world.livePersonData(27))[kPosture] == (ts2::sim::sharedWithNeighbor(kPosture) ? 3 : 0));
}

// What Remove Object leaves alone: an object already going doesn't run Pickup again, and one held by
// something that is going goes with it.
void removeObjectLeavesWhatIsAlreadyGoing() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({removeObject(1, 0x00, T, F)}));
    code.add(kLampGroup, 0x1001, bhav({expr(owner::kMyData, 0x40, op::kAdd, owner::kLiteral, 1, T, E)}));
    std::vector<ts2::objf::Function> functions(11);
    functions[10].action = 0x1001;
    code.addFunctions(kLampGroup, functions);
    code.addObjectType(kLampGroup, typed(kLampGuid));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& lamp = world.create(kLampGroup, typed(kLampGuid));
    auto& table = world.create(kObjectGroup, typed(0x52525252), 1);
    auto& held = world.create(kLampGroup, typed(kLampGuid));
    ts2::sim::putInSlot(world, code, held, table, 0);
    Vm vm(code, {}, &world);
    sim.thread.stackObjectId = lamp.id;
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True && lamp.removed && lamp.data[0x40] == 1);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True && lamp.data[0x40] == 1);

    sim.thread.stackObjectId = table.id;
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True && table.removed);
    sim.thread.stackObjectId = held.id;
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    CHECK(held.data[0x40] == 0 && table.slots[0] == held.id);
}

// Removing one part of a multi-tile object takes all of them off the lot at once, after each ran
// Pickup. Byte 2 bit 1 marks the whole object, through its lead.
void removeObjectTakesEveryPartAway() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({removeObject(1, 0x02, T, F)}));
    code.add(kLampGroup, 0x1001, bhav({expr(owner::kMyData, 0x40, op::kAdd, owner::kLiteral, 1, T, E)}));
    std::vector<ts2::objf::Function> functions(11);
    functions[10].action = 0x1001;
    code.addFunctions(kLampGroup, functions);
    auto partType = typed(kLampGuid);
    partType.fields[ts2::objd::field::kMultiTileMasterId] = 7;
    code.addObjectType(kLampGroup, partType);
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& lead = world.create(kLampGroup, partType);
    auto& part = world.create(kLampGroup, partType);
    part.data[0x13] = lead.id;
    lead.x = lead.y = part.y = 3 << 16;
    part.x = 4 << 16;
    sim.thread.stackObjectId = part.id;
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    CHECK(lead.data[0x40] == 1 && part.data[0x40] == 1);
    CHECK(lead.x == ts2::sim::kOffLot && part.x == ts2::sim::kOffLot && lead.removed && part.removed);
    CHECK(lead.sparesOthersInUse);
}

// Removing a Sim first runs the Cleanup (OBJf 3) of what it holds and of what it sits in, but never
// of a vehicle.
void removingASimCleansUpAroundIt() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({removeObject(1, 0x00, T, F)}));
    code.add(kLampGroup, 0x1001, bhav({expr(owner::kMyData, 0x40, op::kAdd, owner::kLiteral, 1, T, E)}));
    std::vector<ts2::objf::Function> functions(4);
    functions[3].action = 0x1001;
    code.addFunctions(kLampGroup, functions);
    const auto carType = typed(kChairGuid, 0x0D);
    code.addObjectType(kLampGroup, typed(kLampGuid));
    code.addObjectType(kLampGroup, carType);
    ts2::sim::World world;
    auto& me = world.create(kObjectGroup, typed(0x52525252));
    Vm vm(code, {}, &world);
    const auto remove = [&](ts2::sim::SimObject& container) {
        auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType), 1);
        auto& cup = world.create(kLampGroup, typed(kLampGuid));
        ts2::sim::putInSlot(world, code, cup, sim, 0);
        ts2::sim::putInSlot(world, code, sim, container, 0);
        me.thread.stackObjectId = sim.id;
        CHECK(vm.run(me, 0x1000).outcome == Outcome::True && sim.removed && container.slots[0] == 0);
        return cup.data[0x40];
    };
    auto& sofa = world.create(kLampGroup, typed(kLampGuid), 1);
    auto& car = world.create(kLampGroup, carType, 1);
    CHECK(remove(sofa) == 1 && sofa.data[0x40] == 1);
    CHECK(remove(car) == 1 && car.data[0x40] == 0);
}

// A table top learns whether a seat faces its tile (object data 8 bit 0x100) as the chair is put
// there, turned and moved off, and runs Placement again when that changed.
void seatsFacingATableAreCounted() {
    constexpr std::uint32_t kChairGroup = 0x7F000021, kTableGroup = 0x7F000022, kSeatGuid = 0x0C4A1201, kTableGuid = 0x7AB1E002;
    MemoryCodeSource code;
    code.add(kTableGroup, 0x1001, bhav({expr(owner::kMyData, 0x40, op::kAdd, owner::kLiteral, 1, T, E)}));
    std::vector<ts2::objf::Function> chairFunctions(0x1B), tableFunctions(0x1A);
    chairFunctions[0x1A].action = 0x1001;
    tableFunctions[9].action = 0x1001;
    tableFunctions[0x19].action = 0x1001;
    code.addFunctions(kChairGroup, chairFunctions);
    code.addFunctions(kTableGroup, tableFunctions);
    code.addObjectType(kChairGroup, typed(kSeatGuid));
    code.addObjectType(kTableGroup, typed(kTableGuid));
    ts2::sim::World world;
    auto& chair = world.create(kChairGroup, typed(kSeatGuid));
    auto& table = world.create(kTableGroup, typed(kTableGuid));
    const auto at = [](int x, int y, std::int16_t facing) { return ts2::sim::SnapTarget{(x << 16) + 0x8000, (y << 16) + 0x8000, 1, facing}; };
    ts2::sim::snapTo(world, table, at(5, 5, 0));
    int placements = 0;
    const ts2::sim::FunctionRunner run{[](std::int16_t, std::uint16_t) {}, [&](std::int16_t id) { placements += id == table.id ? 1 : 0; }};
    const auto move = [&](const ts2::sim::SnapTarget& target) {
        const std::vector<std::int16_t> ids{chair.id};
        const auto left = ts2::sim::leaveSeatTiles(world, code, ids);
        ts2::sim::snapTo(world, chair, target);
        ts2::sim::settleSurroundings(world, code, ids, left, run);
    };
    // North of the table, a chair faces it at facing 4.
    move(at(5, 4, 4));
    CHECK((table.data[8] & 0x100) != 0 && placements == 1);
    move(at(5, 4, 0));
    CHECK((table.data[8] & 0x100) == 0 && placements == 2);
    move(at(6, 5, 6));
    CHECK((table.data[8] & 0x100) != 0 && placements == 3);
    move(at(9, 9, 6));
    CHECK((table.data[8] & 0x100) == 0 && placements == 4);

    auto& cloth = world.create(kTableGroup, typed(kTableGuid), 1);
    auto& plate = world.create(kObjectGroup, typed(0x91A7E001));
    table.slots.assign(1, 0);
    ts2::sim::putInSlot(world, code, cloth, table, 0);
    ts2::sim::putInSlot(world, code, plate, cloth, 0);
    int clothPlacements = 0;
    const ts2::sim::FunctionRunner counting{[](std::int16_t, std::uint16_t) {}, [&](std::int16_t id) { clothPlacements += id == cloth.id ? 1 : 0; }};
    ts2::sim::snapTo(world, chair, at(5, 4, 4));
    ts2::sim::settleSurroundings(world, code, {chair.id}, {}, counting);
    CHECK((cloth.data[8] & 0x100) != 0 && (plate.data[8] & 0x100) != 0 && clothPlacements == 1);
}

// Object data 5 holds the walls around an object as it faces, its high byte kept, and Wall Adjacency
// Changed (OBJf 6) runs only when they changed.
void wallsAroundAnObjectAreRead() {
    MemoryCodeSource code;
    std::vector<ts2::objf::Function> functions(7);
    functions[6].action = 0x1001;
    code.addFunctions(kLampGroup, functions);
    code.addObjectType(kLampGroup, typed(0x0C0C0C01));
    ts2::sim::World world;
    ts2::sim::WallTiles walls;
    walls.add(0, 5, 5, 6, 5);  // the low y side of tile (5, 5)
    walls.add(0, 5, 5, 6, 6);  // rising across it
    world.setSnapWalls(std::move(walls));
    auto& counter = world.create(kLampGroup, typed(0x0C0C0C01));
    ts2::sim::snapTo(world, counter, ts2::sim::SnapTarget{(5 << 16) + 0x8000, (5 << 16) + 0x8000, 1, std::int16_t{0}});
    counter.data[5] = 0x1200;
    int runs = 0;
    const ts2::sim::FunctionRunner run{[&](std::int16_t, std::uint16_t entry) { runs += entry == 6 ? 1 : 0; }, [](std::int16_t) {}};
    ts2::sim::updateWallAdjacency(world, code, counter.id, run);
    CHECK(counter.data[5] == 0x1284 && runs == 1);
    ts2::sim::updateWallAdjacency(world, code, counter.id, run);
    CHECK(runs == 1);
    // A quarter turn moves the side and swaps the diagonals.
    counter.data[1] = 2;
    CHECK(ts2::sim::wallAdjacency(world, counter) == 0x1241);
    counter.data[1] = 4;
    CHECK(ts2::sim::wallAdjacency(world, counter) == 0x1288);
    counter.data[1] = 6;
    CHECK(ts2::sim::wallAdjacency(world, counter) == 0x1242);
}

// Remove Object takes the object from its spot as the game does: it runs Placement (OBJf 9) and then
// Pickup (OBJf 10), and the container whose slot it leaves runs Placement after.
void removeObjectRunsPlacementAndPickup() {
    constexpr std::uint32_t kFoodGroup = 0x7F000011, kTableGroup = 0x7F000012;
    constexpr std::uint32_t kFoodGuid = 0x0F00D001, kTableGuid = 0x7AB1E001;
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({removeObject(1, 0x00, T, F)}));
    // Placement counts its runs in data 0x40, Pickup keeps how many Placements came before it.
    code.add(kFoodGroup, 0x1001, bhav({expr(owner::kMyData, 0x40, op::kAdd, owner::kLiteral, 1, T, E)}));
    code.add(kFoodGroup, 0x1002, bhav({expr(owner::kMyData, 0x41, op::kAssign, owner::kMyData, 0x40, T, E)}));
    code.add(kTableGroup, 0x1001, bhav({expr(owner::kMyData, 0x40, op::kAdd, owner::kLiteral, 1, T, E)}));
    std::vector<ts2::objf::Function> food(11), table(10);
    food[9].action = 0x1001;
    food[10].action = 0x1002;
    table[9].action = 0x1001;
    code.addFunctions(kFoodGroup, food);
    code.addFunctions(kTableGroup, table);
    code.addObjectType(kFoodGroup, typed(kFoodGuid));
    code.addObjectType(kTableGroup, typed(kTableGuid));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& onTable = world.create(kTableGroup, typed(kTableGuid), 1);
    auto& plate = world.create(kFoodGroup, typed(kFoodGuid));
    onTable.slots[0] = plate.id;
    plate.data[2] = onTable.id;
    plate.data[3] = 0;
    plate.x = onTable.x = 3 << 16;
    plate.y = onTable.y = 4 << 16;
    sim.thread.stackObjectId = plate.id;
    Vm vm(code, {}, &world);
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    CHECK(plate.data[0x40] == 1 && plate.data[0x41] == 1);
    CHECK(onTable.data[0x40] == 1 && onTable.slots[0] == 0);
}

// The game's locked-tile test: a marked tile (the street) refuses an object with code 2, and an object
// with data 0x28 bit 0x400 needs one, refused elsewhere with code 0. Data 0x2A bit 0x40 lets it anywhere.
void lockedTilesRefuseObjects() {
    ts2::sim::World world;
    world.setLockedTile([](int level, int x, int y) -> std::optional<bool> { return level == 0 && x == 5 && y == 2; });
    auto& vase = world.create(kObjectGroup, typed(kFridgeGuid));
    // The grid counts a position's y first: tile (5, 2) is position (2, 5).
    const ts2::sim::SnapTarget street{(2 << 16) + 0x8000, (5 << 16) + 0x8000, 1, std::nullopt};
    const ts2::sim::SnapTarget lawn{(3 << 16) + 0x8000, (5 << 16) + 0x8000, 1, std::nullopt};
    CHECK(ts2::sim::lockedTileRefusal(world, vase, street) == std::optional<std::int16_t>{std::int16_t{2}});
    CHECK(!ts2::sim::lockedTileRefusal(world, vase, lawn));
    vase.data[0x28] = 0x400;
    CHECK(!ts2::sim::lockedTileRefusal(world, vase, street));
    CHECK(ts2::sim::lockedTileRefusal(world, vase, lawn) == std::optional<std::int16_t>{std::int16_t{0}});
    vase.data[0x2A] = 0x40;
    CHECK(!ts2::sim::lockedTileRefusal(world, vase, lawn));
}

// Hidden Flags (object data 0x22) hide the model at bits 0x01 and 0x20 only. Bit 0x02 silences an
// object and bit 0x04 leaves it drawn. A value of -1, as the plumbob and cars set, has them all.
void hiddenFlagsHideTheModel() {
    ts2::sim::SimObject object;
    CHECK(!ts2::sim::modelHidden(object));
    for (const auto& [flags, hidden] : {std::pair{0x01, true}, {0x20, true}, {0x21, true}, {0x02, false}, {0x04, false}, {0x10, false}, {-1, true}}) {
        object.data[0x22] = static_cast<std::int16_t>(flags);
        CHECK(ts2::sim::modelHidden(object) == hidden);
    }
    // The object's effects hide by bits 0x04 and 0x20, so an emitter's 0x01 leaves them playing.
    for (const auto& [flags, hidden] : {std::pair{0, false}, {0x01, false}, {0x02, false}, {0x04, true}, {0x20, true}, {-1, true}}) {
        object.data[0x22] = static_cast<std::int16_t>(flags);
        CHECK(ts2::sim::effectsHidden(object) == hidden);
    }
    for (const auto& [other, alpha, faded] : {std::tuple{255, 255, false}, {0, 255, true}, {255, 0, true}, {-1, -1, false}}) {
        object.data[0x39] = static_cast<std::int16_t>(other);
        object.data[0x48] = static_cast<std::int16_t>(alpha);
        CHECK(ts2::sim::fadedOut(object) == faded);
    }
}

// Food changes its model as it is cooked by writing its graphic (object data 0): the object takes
// that row of its model names at once, and the drawn model follows. An empty row keeps the model. A
// script setting a temp or comparing the graphic changes nothing.
void graphicWritesChangeTheModel() {
    MemoryCodeSource code;
    code.addStrings(kObjectGroup, 0x85, {"", "nullModel", "foodPrepSpaghetti", "foodCookSpaghetti", ""});
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kStackObjectData, 0, op::kAssign, owner::kLiteral, 2, 1, E),
        expr(owner::kStackObjectData, 0, op::kEquals, owner::kLiteral, 2, 2, E),
        expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 3, T, E),
    }));
    code.add(kObjectGroup, 0x1001, bhav({expr(owner::kMyData, 0, op::kAssign, owner::kLiteral, 3, T, E)}));
    code.add(kObjectGroup, 0x1002, bhav({expr(owner::kMyData, 0, op::kAssign, owner::kLiteral, 4, T, E)}));
    code.add(kObjectGroup, 0x1003, bhav({expr(owner::kMyData, 0, op::kAssign, owner::kLiteral, 1, T, E)}));
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType), 1);
    auto& food = world.create(kObjectGroup, typed(kFridgeGuid));
    sim.thread.stackObjectId = food.id;
    Vm vm(code, {}, &world);
    const auto names = [&](std::size_t row) { return code.string(kObjectGroup, 0x85, row); };
    auto version = world.objectsVersion();
    CHECK(vm.run(sim, 0x1000).outcome == Outcome::True);
    CHECK(food.model == "foodPrepSpaghetti" && sim.model.empty() && world.objectsVersion() > version);
    CHECK(ts2::sim::createdModelName(food, names) == "foodPrepSpaghetti");
    CHECK(vm.run(food, 0x1001).outcome == Outcome::True && food.model == "foodCookSpaghetti");
    version = world.objectsVersion();
    CHECK(vm.run(food, 0x1002).outcome == Outcome::True && food.data[0] == 4 && food.model == "foodCookSpaghetti");
    CHECK(world.objectsVersion() == version);
    // nullModel is a model that draws nothing.
    CHECK(vm.run(food, 0x1003).outcome == Outcome::True && food.model == "nullModel");
    CHECK(ts2::sim::createdModelName(food, names).empty());
}

// A diary is made with its definition's model (OBJD 0x48, row 3 "Book"). The Init all books share
// sets its graphic to 1, an empty row of its model names, which keeps that model.
void emptyGraphicRowKeepsTheMadeModel() {
    MemoryCodeSource code;
    code.addStrings(kObjectGroup, 0x85, {"", "", "", "Book"});
    code.add(kObjectGroup, 0x1000, bhav({expr(owner::kMyData, 0, op::kAssign, owner::kLiteral, 1, T, E)}));
    auto definition = typed(kFridgeGuid);
    definition.fields[ts2::objd::field::kDefaultModel] = 3;
    ts2::sim::World world;
    auto& diary = world.create(kObjectGroup, definition);
    Vm vm(code, {}, &world);
    const auto names = [&](std::size_t row) { return code.string(kObjectGroup, 0x85, row); };
    CHECK(ts2::sim::createdModelName(diary, names) == "Book");
    CHECK(vm.run(diary, 0x1000).outcome == Outcome::True && diary.data[0] == 1 && diary.model.empty());
    CHECK(ts2::sim::createdModelName(diary, names) == "Book");
}

// A loaded object keeps the attributes its record saved, as many as it saved. One whose type changed
// since the save takes its type's count (OBJD 0x3A, at least 8), keeping the values that fit.
void loadedObjectsKeepTheirSavedAttributes() {
    constexpr std::uint32_t kKept = 0x0A000001, kChanged = 0x0A000002;
    MemoryCodeSource code;
    for (const std::uint32_t guid : {kKept, kChanged}) {
        auto type = typed(guid);
        type.fields[ts2::objd::field::kNumAttributes] = 12;
        code.addObjectType(kObjectGroup, type);
    }
    ts2::content::Lot lot;
    for (const auto& [id, guid, savedCount] : {std::tuple{1u, kKept, 12u}, {2u, kChanged, 9u}}) {
        ts2::content::LotObject saved;
        saved.id = id;
        saved.type = ts2::objt::Entry{};
        saved.type->guid = guid;
        saved.type->unknown[4] = static_cast<std::uint16_t>(savedCount);  // OBJD 0x3A when saved
        saved.state.attributes.assign(9, 0);
        saved.state.attributes[8] = 5;
        lot.objects.push_back(saved);
    }
    ts2::sim::World world;
    ts2::sim::buildWorld(lot, code, world);
    CHECK(world.find(1)->attributes.size() == 9);
    CHECK(world.find(2)->attributes.size() == 12 && world.find(2)->attributes[8] == 5 && world.find(2)->attributes[11] == 0);
}

void loadedTilesKeepTheirOrder() {
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(kFridgeGuid));
    ts2::content::Lot lot;
    lot.worldBounds = ts2::content::WorldBounds{0, 0, -1, 1, 2, 0};
    for (std::uint32_t id = 1; id <= 5; ++id) {
        ts2::content::LotObject saved;
        saved.id = id;
        saved.type = ts2::objt::Entry{};
        saved.type->guid = kFridgeGuid;
        saved.state.header.location[0] = 2.5f;
        saved.state.header.location[1] = 1.5f;
        saved.state.header.value1 = 1;
        lot.objects.push_back(saved);
    }
    ts2::array3d::ListGrid lists{2, 3, 2, std::vector<std::vector<std::uint32_t>>(12)};
    lists.cells[(1 * 2 + 1) * 3 + 2] = {4, 2, 4, 0xFFFFFFFD, 70000};
    lists.cells[0] = {5};
    const auto order = [&](const ts2::content::Lot& from) {
        ts2::sim::World world;
        ts2::sim::buildWorld(from, code, world);
        std::vector<std::int16_t> ids{1, 2, 3, 4, 5};
        std::ranges::sort(ids, {}, [&](std::int16_t id) { return world.find(id)->tileOrder; });
        return ids;
    };
    CHECK((order(lot) == std::vector<std::int16_t>{1, 2, 3, 4, 5}));
    lot.listGrids[ts2::content::kListGridInstance] = lists;
    CHECK((order(lot) == std::vector<std::int16_t>{4, 2, 5, 1, 3}));
    code.addObjectType(kObjectGroup, typed(ts2::sim::kStepOverGuid));
    for (const std::size_t portal : {1u, 2u}) {
        lot.objects[portal].type->guid = ts2::sim::kStepOverGuid;
    }
    ts2::sim::World world;
    ts2::sim::buildWorld(lot, code, world);
    CHECK(world.find(2)->tileOrder != 0 && world.find(3)->tileOrder == 0 && world.find(1)->tileOrder != 0);
    CHECK(!ts2::sim::listedOnTile(*world.find(3), *world.find(3)->tile) && !world.putSinceLoad(*world.find(1)));
}

// An object whose mod is gone loads as its fallback type and starts over, as in the game. The debug
// "Super Duper Hug" is never a fallback, and one saved on the lot doesn't load. A Sim keeps its type.
void missingTypesLoadAsTheirFallback() {
    constexpr std::uint32_t kGone = 0x0A000001, kChair = 0x0A000002, kHug = ts2::content::kDebugHugGuid;
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(kFridgeGuid));
    code.addObjectType(kObjectGroup, typed(kChair));
    code.addObjectType(kObjectGroup, typed(kHug));
    ts2::content::Lot lot;
    const auto add = [&](std::uint32_t id, std::uint32_t guid, std::uint32_t fallback, std::uint16_t kind = 4) {
        ts2::content::LotObject saved;
        saved.id = id;
        saved.type = ts2::objt::Entry{};
        saved.type->guid = guid;
        saved.type->secondGuid = fallback;
        saved.type->kind = kind;
        lot.objects.push_back(saved);
        lot.objectModels[id] = "saved";
    };
    add(1, kGone, kChair);
    add(2, kGone, kHug);
    add(3, kHug, kHug);
    add(4, kFridgeGuid, kChair);
    add(5, kGone, 0x0A000003);
    add(6, kGone, kChair, ts2::objt::kPersonKind);
    ts2::content::useFallbackTypes(lot, [&](std::uint32_t guid) { return code.objectType(guid) != nullptr; });
    ts2::sim::World world;
    const auto report = ts2::sim::buildWorld(lot, code, world);
    CHECK(world.find(1) != nullptr && world.find(1)->definition.guid() == kChair);
    CHECK(lot.objects[0].fallback && !lot.objectModels.contains(1));
    CHECK(std::ranges::count(report.changedType, 1) == 1);
    CHECK(world.find(2) == nullptr && world.find(3) == nullptr);
    CHECK(world.find(4) != nullptr && world.find(4)->definition.guid() == kFridgeGuid && lot.objectModels.contains(4));
    CHECK(world.find(5) == nullptr && world.find(6) == nullptr);
}

void chairsSavedWithoutTheirSlideAreOut() {
    constexpr std::uint32_t kChairGlobals = 0x7F0B61F3, kChair = 0x0A000002, kOther = 0x0A000003;
    MemoryCodeSource code;
    code.addObjectType(kChairGlobals, typed(kChair));
    code.addObjectType(kObjectGroup, typed(kOther));
    ts2::content::Lot lot;
    const auto add = [&](std::uint32_t id, std::uint32_t guid, std::int16_t state, std::optional<float> slide) {
        ts2::content::LotObject saved;
        saved.id = id;
        saved.type = ts2::objt::Entry{};
        saved.type->guid = guid;
        saved.state.semiAttributes.assign(17, 0);
        saved.state.semiAttributes[11] = state;
        lot.objects.push_back(saved);
        if (slide) {
            lot.savedJoints[id] = {{"chair_objt", {}, {0, 0, 0, 1}}, {"slot_chairdining_trans", {0, *slide, 0}, {0, 0, 0, 1}}};
        }
    };
    add(1, kChair, 2, 0.0f);
    add(2, kChair, 2, 0.373f);
    add(3, kChair, 1, 0.0f);
    add(4, kChair, 2, std::nullopt);
    add(5, kOther, 2, 0.0f);
    ts2::sim::World world;
    ts2::sim::buildWorld(lot, code, world);
    const auto state = [&](std::int16_t id) { return world.find(id)->semiAttributes[11]; };
    CHECK(state(1) == 0 && state(2) == 2 && state(3) == 1 && state(4) == 2 && state(5) == 2);
}

void forgottenSlotsAreRefilledAtLoad() {
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(kFridgeGuid));
    ts2::content::Lot lot;
    const auto add = [&](std::uint32_t id, std::int16_t container, std::int16_t slot, std::vector<std::int16_t> slots) {
        ts2::content::LotObject saved;
        saved.id = id;
        saved.type = ts2::objt::Entry{};
        saved.type->guid = kFridgeGuid;
        saved.state.data[2] = container;
        saved.state.data[3] = slot;
        saved.state.tail.emplace();
        saved.state.tail->slots.marker = -101;
        saved.state.tail->slots.values = std::move(slots);
        lot.objects.push_back(saved);
    };
    add(1, 0, -1, {0, 7});
    add(2, 1, 0, {});
    add(3, 1, 1, {});
    add(4, 1, 0, {});
    add(5, 1, 6, {});
    add(6, 1, -1, {});
    add(7, 1, 1, {});
    add(8, 9, 0, {});
    add(10, 0, -1, {0});
    add(11, 10, 0, {});
    lot.objects.back().state.header.location[0] = -1.0f;
    add(12, 0, -1, {99, 2, 13});
    add(13, 12, 2, {});
    lot.objects.back().type->guid = 0x7777;
    lot.objects[1].state.header.value6 = 0.3f;
    lot.objects[2].state.header.value6 = std::numeric_limits<float>::infinity();
    ts2::sim::World world;
    ts2::sim::buildWorld(lot, code, world);
    CHECK(world.find(2)->hangHeight == 0.3f && world.find(3)->hangHeight == 0);
    CHECK((world.find(1)->slots == std::vector<std::int16_t>{2, 7}));
    CHECK(world.find(10)->slots[0] == 0);
    CHECK((world.find(12)->slots == std::vector<std::int16_t>{0, 0, 0}));
    CHECK(ts2::sim::slotHolder(world, *world.find(2)) == 1 && ts2::sim::slotHolder(world, *world.find(4)) == 0);
    CHECK(ts2::sim::slotHolder(world, *world.find(8)) == 0 && ts2::sim::slotHolder(world, *world.find(11)) == 0);
}

void objectsLeftInUseAreFreedAtLoad() {
    constexpr std::uint32_t kSim = 0x7FD96B54;
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(kFridgeGuid));
    code.addObjectType(kObjectGroup, typed(kSim, 0x10));
    ts2::content::Lot lot;
    for (const auto& [id, uses] : {std::pair{1u, 1}, {2u, 2}, {3u, 1}, {4u, 0}}) {
        ts2::content::LotObject saved;
        saved.id = id;
        saved.type = ts2::objt::Entry{};
        saved.type->guid = kFridgeGuid;
        saved.state.data[0x3E] = static_cast<std::int16_t>(uses);
        lot.objects.push_back(saved);
    }
    ts2::content::LotObject sim;
    sim.id = 5;
    sim.type = ts2::objt::Entry{};
    sim.type->guid = kSim;
    sim.state.person.emplace();
    sim.state.person->state.runs = {{2, 0, false}, {3, 1, false}};
    lot.objects.push_back(sim);
    ts2::sim::World world;
    CHECK(ts2::sim::buildWorld(lot, code, world).leftInUse == std::vector<std::int16_t>{1});
    CHECK(world.find(1)->data[0x3E] == 0 && world.find(2)->data[0x3E] == 1 && world.find(3)->data[0x3E] == 1);
}

void loadedWalkTreesLetGoOfWhatTheyCounted() {
    constexpr std::uint32_t kSim = 0x7FD96B54;
    constexpr std::size_t kUses = 0x3E;
    for (const int counted : {0, 1, 2}) {
        MemoryCodeSource code;
        code.addObjectType(kObjectGroup, typed(kFridgeGuid));
        code.addObjectType(kObjectGroup, typed(kSim, 0x10));
        Instruction walk;
        walk.opcode = 0x002D;
        code.add(kObjectGroup, 0x1100, bhav({walk}));
        code.add(kObjectGroup, 0x1300, bhav({Instruction{}}));
        ts2::content::Lot lot;
        ts2::objt::Entry type;
        type.index = 40;
        type.guid = kFridgeGuid;
        lot.types.entries.push_back(type);
        ts2::content::LotObject fridge;
        fridge.id = 1;
        fridge.type = type;
        fridge.state.data[kUses] = static_cast<std::int16_t>(counted);
        lot.objects.push_back(fridge);
        for (const std::uint32_t id : {5u, 6u}) {
            ts2::content::LotObject sim;
            sim.id = id;
            sim.type = ts2::objt::Entry{};
            sim.type->guid = kSim;
            sim.state.person.emplace();
            sim.state.person->state.runs = {{1, 2, false}};
            sim.state.tail.emplace();
            for (const std::int16_t tree : {std::int16_t{0x1100}, std::int16_t{0x1300}}) {
                ts2::xobj::StackFrame frame;
                frame.treeId = tree;
                frame.codeOwner = 40;
                frame.value2 = tree == 0x1300 ? std::int16_t{1} : std::int16_t{0};
                sim.state.tail->stack.push_back(frame);
            }
            lot.objects.push_back(sim);
        }
        ts2::sim::World world;
        ts2::sim::buildWorld(lot, code, world);
        const ts2::sim::SimObject& object = *world.find(1);
        CHECK(object.data[kUses] == counted);
        for (const std::int16_t id : {std::int16_t{5}, std::int16_t{6}}) {
            CHECK(world.find(id)->thread.frames.size() == 2);
            world.releaseUses(world.find(id)->thread.frames);
        }
        CHECK(object.data[kUses] == 0);
    }
}

// A saved Placeholder or TemplatePerson among the ids the object map's wait table covers is marked
// for delete as the lot loads, as the game does. Purges keep it until a script removes it.
void loadedPlaceholdersAreKeptUntilUnload() {
    constexpr std::uint32_t kPlaceholder = 0x3C08965F, kTemplatePerson = 0x7FD96B54;
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(kFridgeGuid));
    code.addObjectType(kObjectGroup, typed(kPlaceholder));
    code.addObjectType(kObjectGroup, typed(kTemplatePerson, 0x10));
    ts2::content::Lot lot;
    for (const auto& [id, guid] : {std::pair{1u, kFridgeGuid}, {2u, kPlaceholder}, {3u, kTemplatePerson}, {4u, kPlaceholder}}) {
        ts2::content::LotObject saved;
        saved.id = id;
        saved.type = ts2::objt::Entry{};
        saved.type->guid = guid;
        lot.objects.push_back(saved);
    }
    lot.objectMap.waitTicks.assign(3, 0);  // ids 1 to 3
    ts2::sim::World world;
    CHECK(ts2::sim::buildWorld(lot, code, world).keptUntilUnload == 2);
    CHECK(world.find(1) != nullptr && world.find(2) == nullptr && world.find(3) == nullptr);
    CHECK(world.find(4) != nullptr);  // past the wait table
    CHECK(world.size() == 2 && world.removedIds().empty());
    world.purge();
    CHECK(world.findIncludingRemoved(2) != nullptr && world.findIncludingRemoved(3) != nullptr);
    world.remove(*world.findIncludingRemoved(2));
    CHECK(world.removedIds() == std::vector<std::int16_t>{2});
    world.purge();
    CHECK(world.findIncludingRemoved(2) == nullptr && world.findIncludingRemoved(3) != nullptr && world.size() == 2);
}

// A Sim saved inside an interaction its Idle for Input started (the Idle's frame saved with its
// waiting flag) runs that Idle again when the interaction ends, as the game does, whatever the
// interaction returned. Before, an interaction ending false took the Idle's false branch.
void savedIdleForInputRunsAgainAfterItsInteraction() {
    Instruction idle;
    idle.opcode = 0x0011;
    idle.trueTarget = T;
    idle.falseTarget = E;
    idle.operands[2] = 1;  // a waiting interaction may start
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({idle}));
    code.add(kObjectGroup, 0x1001, bhav({expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 1, F, E)}));
    code.addObjectType(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    ts2::content::Lot lot;
    ts2::objt::Entry entry;
    entry.guid = 0x51515151;
    entry.index = 1;
    lot.types.entries.push_back(entry);
    ts2::content::LotObject saved;
    saved.id = 1;
    saved.type = entry;
    saved.state.tail.emplace();
    ts2::xobj::StackFrame waiting;
    waiting.objectId = 1;
    waiting.treeId = 0x1000;
    waiting.params = {0, 0};
    waiting.value3 = 1;
    waiting.codeOwner = 1;
    ts2::xobj::StackFrame interaction = waiting;
    interaction.treeId = 0x1001;
    interaction.value3 = 0;
    saved.state.tail->stack = {waiting, interaction};
    // The effects it was playing come back to start again as the lot opens (the plumbob's glow).
    saved.state.tail->effects = {{"fxPlumbobGlow_75", "slot_plumbob_0_fx", 3, 2, 1}};
    lot.objects.push_back(saved);
    ts2::sim::World world;
    ts2::sim::buildWorld(lot, code, world);
    auto* sim = world.find(1);
    CHECK(sim != nullptr && sim->thread.frames.size() == 2);
    CHECK(sim != nullptr && sim->savedEffects.size() == 1 && sim->savedEffects[0].name == "fxPlumbobGlow_75" &&
          sim->savedEffects[0].bone == "slot_plumbob_0_fx" && sim->savedEffects[0].number == 3 && sim->savedEffects[0].kind == 2 &&
          sim->savedEffects[0].keep == 1);
    Vm vm(code, {}, &world);
    CHECK(sim != nullptr && vm.resume(*sim).outcome == Outcome::True);

    // The Sim's saved runs come back with its stack, and a running interaction that isn't blank
    // counts as one it started.
    ts2::xobj::PersonPart person;
    person.state.runs = {{1, 1, false}, {1, 2, false}, {1, -3, false}};
    // Its motive changes too (Fun by 0.05 a tick up to 75, as in a game save of a Sim at the computer).
    // One of a motive out of range is left out.
    person.state.entries = {{15, 0.05f, 75}, {99, 1, 1}};
    person.state.running.index = 4;
    lot.objects.back().state.person = person;
    ts2::sim::World again;
    ts2::sim::buildWorld(lot, code, again);
    const auto* loaded = again.find(1);
    CHECK((loaded != nullptr && loaded->runDepths == std::vector<std::size_t>{1, 2}));

    {
        constexpr std::size_t kUseCount = 0x3E;
        ts2::content::Lot nested = lot;
        ts2::content::LotObject car;
        car.id = 2;
        car.type = entry;
        car.state.data[kUseCount] = 1;
        nested.objects.push_back(car);
        ts2::xobj::StackFrame getOut = interaction;
        getOut.value2 = 2;
        ts2::content::LotObject& rider = nested.objects.front();
        rider.state.tail->stack = {waiting, getOut};
        rider.state.tail->stack.front().value3 = 0;
        rider.state.person->state.runs = {{2, 2, false}};
        ts2::sim::World lotWorld;
        ts2::sim::buildWorld(nested, code, lotWorld);
        auto* sitting = lotWorld.find(1);
        CHECK(lotWorld.find(2) != nullptr && lotWorld.find(2)->data[kUseCount] == 1);
        Vm runs(code, {}, &lotWorld);
        CHECK(sitting != nullptr && sitting->thread.frames.size() == 2);
        if (sitting != nullptr) {
            runs.resume(*sitting);
        }
        CHECK(lotWorld.find(2) != nullptr && lotWorld.find(2)->data[kUseCount] == 0);
    }
    CHECK(loaded != nullptr && loaded->motiveChanges.size() == 1 && loaded->motiveChanges[0].motive == 15 &&
          loaded->motiveChanges[0].perTick == 0.05f && loaded->motiveChanges[0].limit == 75);

    CHECK(loaded != nullptr && loaded->currentInteraction == ts2::sim::SimObject::CurrentInteraction::Started);
    person.state.running.index = -1;
    person.state.running.iconObject = -1;
    lot.objects.back().state.person = person;
    ts2::sim::World blank;
    ts2::sim::buildWorld(lot, code, blank);
    CHECK(blank.find(1) != nullptr && blank.find(1)->currentInteraction == ts2::sim::SimObject::CurrentInteraction::Blank);
    // A blank one leaves the Sim with no interaction to show.
    CHECK(!blank.find(1)->running);
    // The interaction it was running comes back with the name the queue shows, the object it is on
    // and both link numbers, so a social's two halves still drop together.
    person.state.running.index = 4;
    person.state.running.target = 1;
    person.state.running.tree = 0x1001;
    person.state.running.priority = 20;
    person.state.running.name = "Play";
    person.state.running.iconObject = 1;
    person.state.running.id = 77;
    person.state.running.linkId = 78;
    person.state.queue.push_back(person.state.running);
    person.state.queue.back().name = "Play Later";
    person.state.subQueue.push_back(person.state.running);  // a nested one waiting
    person.state.subQueue.back().name = "Nested Later";
    person.state.interrupted = person.state.running;
    person.state.interrupted.name = "Before";
    person.state.interrupted.id = 79;
    person.state.interrupted.flags = 0x4000;
    lot.objects.back().state.person = person;
    ts2::sim::World third;
    ts2::sim::buildWorld(lot, code, third);
    const auto* withQueue = third.find(1);
    CHECK(withQueue != nullptr && withQueue->running && withQueue->running->name == "Play");
    CHECK(withQueue->running->object == 1 && withQueue->running->action == 0x1001 && withQueue->running->index == 4);
    CHECK(withQueue->running->linkId == 77 && withQueue->running->linkedId == 78);
    CHECK(withQueue->interrupted && withQueue->interrupted->name == "Before" && withQueue->interrupted->object == 1 &&
          withQueue->interrupted->savedId == std::optional<std::uint16_t>(std::uint16_t{79}) && withQueue->interrupted->holdsContinuations);
    CHECK(withQueue->actionString == "Play" && withQueue->queue.size() == 2 && withQueue->queue[0].name == "Play Later");
    CHECK(!withQueue->queue[0].nested && withQueue->queue[1].nested && withQueue->queue[1].name == "Nested Later");
    // The restored interaction ends when its frame returns, and the Sim's Priority (person data
    // 0x21) drops with it, so a waiting one of the same priority can interrupt.
    auto* resumed = third.find(1);
    resumed->personData[0x21] = 20;
    Vm again3(code, {}, &third);
    CHECK(again3.resume(*resumed).outcome == Outcome::True);
    CHECK(!resumed->running && resumed->personData[0x21] == 0);
    CHECK(resumed->interrupted && resumed->interrupted->name == "Play");

    // An interaction on an object saved after its Sim gets that object's code group.
    code.addObjectType(kSimGroup, typed(0x52525252));
    ts2::objt::Entry later;
    later.guid = 0x52525252;
    later.index = 2;
    lot.types.entries.push_back(later);
    ts2::content::LotObject laterObject;
    laterObject.id = 2;
    laterObject.type = later;
    person.state.queue.front().target = 2;
    lot.objects.back().state.person = person;
    lot.objects.push_back(laterObject);
    ts2::sim::World fourth;
    ts2::sim::buildWorld(lot, code, fourth);
    CHECK(fourth.find(1) != nullptr && fourth.find(1)->queue[0].object == 2 && fourth.find(1)->queue[0].group == kSimGroup);
}

// An object saved playing Animate Object clips comes back playing the latest, with the one before it
// under it: the game keeps each in its list in the order started, and the plumbob's turn comes after
// its default pose. One played once before the latest is not kept, as its end isn't known.
void aLoadedObjectPlaysItsLatestClip() {
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(0x1000));
    ts2::content::Lot lot;
    ts2::objt::Entry entry;
    entry.guid = 0x1000;
    entry.index = 1;
    lot.types.entries.push_back(entry);
    ts2::content::LotObject saved;
    saved.id = 1;
    saved.type = entry;
    lot.objects.push_back(saved);
    const auto clip = [](const char* name) {
        ts2::cobject::SavedAnimation a;
        a.name = name;
        a.type = "obj";
        a.state = 1;
        a.plays = -1;
        return a;
    };
    lot.savedAnimations[1] = {clip("o-plumbob-poses-default-0"), clip("o-plumbob-spin")};
    ts2::sim::World world;
    ts2::sim::buildWorld(lot, code, world);
    const auto* plumbob = world.find(1);
    CHECK(plumbob != nullptr && plumbob->animation && plumbob->animation->name == "o-plumbob-spin" && plumbob->animation->loops);
    CHECK(plumbob != nullptr && plumbob->ending && plumbob->ending->name == "o-plumbob-poses-default-0" && plumbob->ending->fades);

    auto once = clip("o-plumbob-shrink");
    once.plays = 1;
    lot.savedAnimations[1] = {once, clip("o-plumbob-spin")};
    ts2::sim::World again;
    ts2::sim::buildWorld(lot, code, again);
    const auto* shrunk = again.find(1);
    CHECK(shrunk != nullptr && shrunk->animation && shrunk->animation->name == "o-plumbob-spin" && !shrunk->ending);
}

// A saved overlay runs its event tree in the code of the type its event GUID names. One whose GUID
// names no installed type, as older NeoTS2 saves wrote for a chair's seat idle, comes back without its
// tree instead of running one in no code, which stopped the Sim and ended its interaction.
void aLoadedOverlayRunsItsEventsInTheTypeItsGuidNames() {
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(0x1000));
    ts2::content::Lot lot;
    ts2::objt::Entry entry;
    entry.guid = 0x1000;
    entry.index = 1;
    lot.types.entries.push_back(entry);
    ts2::content::LotObject saved;
    saved.id = 1;
    saved.type = entry;
    lot.objects.push_back(saved);
    const auto overlay = [](const char* name, std::uint32_t guid) {
        ts2::cobject::SavedAnimation a;
        a.name = name;
        a.type = "ovl";
        a.layer = 1;
        a.state = 1;
        a.plays = 1;
        a.eventTree = 0x2000;
        a.eventObject = 1;
        a.eventObjectGuid = guid;
        return a;
    };
    lot.savedAnimations[1] = {overlay("c2o-chair-idle-a", 0x1000), overlay("c2o-chair-idle-b", 0), overlay("a2o-plate-grasp-ikTransJig", 0)};
    ts2::sim::World world;
    ts2::sim::buildWorld(lot, code, world);
    const auto* object = world.find(1);
    CHECK(object != nullptr && object->overlays.size() == 2);
    if (object != nullptr && object->overlays.size() == 2) {
        CHECK(object->overlays[0].eventTree == 0x2000 && object->overlays[0].codeOwner == kObjectGroup);
        CHECK(object->overlays[1].eventTree == 0 && object->overlays[1].codeOwner == 0);
    }
}

void aLoadedOverlayCountsItsPlaysOnce() {
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(0x1000));
    ts2::content::Lot lot;
    ts2::objt::Entry entry;
    entry.guid = 0x1000;
    entry.index = 1;
    lot.types.entries.push_back(entry);
    ts2::content::LotObject saved;
    saved.id = 1;
    saved.type = entry;
    lot.objects.push_back(saved);
    const auto overlay = [](const char* name, std::int32_t left, float length, std::int32_t ago, float at) {
        ts2::cobject::SavedAnimation a;
        a.name = name;
        a.type = "ovh";
        a.layer = 5;
        a.state = 1;
        a.plays = left;
        a.lengthMs = length;
        a.startedMsAgo = ago;
        a.atMs = at;
        return a;
    };
    lot.savedAnimations[1] = {overlay("smile", 3, 2040, 829, 13), overlay("talk", 2, 11580, 10053, 789), overlay("smile", 5, 2040, 829, 13),
                              overlay("smile", -1, 408, 5000, 100), overlay("smile", 1, 4080, 3681, 10), overlay("talk", 2, 2316, 1900, 742)};
    ts2::sim::World world;
    world.setAnimationLengths([](const std::string& name) { return std::optional<float>(name == "smile" ? 408.0f : 1158.0f); });
    ts2::sim::buildWorld(lot, code, world);
    const auto* object = world.find(1);
    CHECK(object != nullptr && object->overlays.size() == 6);
    if (object == nullptr || object->overlays.size() != 6) {
        return;
    }
    const auto& o = object->overlays;
    const double now = world.clockMs();
    CHECK(o[0].plays == 5 && ts2::sim::playsLeft(world, o[0], now) == 3 && ts2::sim::playsLeft(world, o[0], now + 408) == 2);
    CHECK(o[1].plays == 10 && ts2::sim::playsLeft(world, o[1], now) == 2);
    CHECK(o[2].plays == 5 && o[3].plays == -1 && o[4].plays == 10 && o[5].plays == 2);

    ts2::cobject::Record record;
    record = ts2::sim::lot_save_detail::sceneRecord(record, *object, world, now, nullptr);
    const auto& again = record.animatable.animations;
    CHECK(again.size() == 6 && again[0].instance.plays == 3 && again[1].instance.plays == 2 && again[3].instance.plays == -1);
    CHECK(again.size() == 6 && std::bit_cast<float>(again[0].instance.time) == 13.0f && std::bit_cast<float>(again[1].instance.time) == 789.0f);
}

void aLoadedClipStartedPartwayGoesOnWhereItWas() {
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(0x1000));
    ts2::content::Lot lot;
    ts2::objt::Entry entry;
    entry.guid = 0x1000;
    entry.index = 1;
    lot.types.entries.push_back(entry);
    ts2::content::LotObject saved;
    saved.id = 1;
    saved.type = entry;
    lot.objects.push_back(saved);
    ts2::cobject::SavedAnimation clip;
    clip.name = "tumbler-shake";
    clip.type = "obj";
    clip.layer = 2;
    clip.state = 1;
    clip.plays = 1;
    clip.rate = 1;
    clip.startedMsAgo = 100;
    clip.eventTree = 0x1003;
    clip.eventObjectGuid = entry.guid;
    clip.lengthMs = 900.0f;
    clip.fadeOutMs = 200;
    for (const float at : {2041.0f, 100.0f}) {
        clip.atMs = at;
        lot.savedAnimations[1] = {clip};
        ts2::sim::World world;
        ts2::sim::buildWorld(lot, code, world);
        const auto* object = world.find(1);
        CHECK(object != nullptr && object->animation && world.clockMs() - object->animation->clipStartMs() == at);
        CHECK(object != nullptr && object->animation && object->animation->pace.fromMs.has_value() == (at > 100));
        CHECK(object != nullptr && object->animation && object->animation->eventTree == 0x1003 && object->animation->eventCodeOwner == object->group &&
              object->animation->eventStackObject == 0 && object->animation->tellsEnd && object->animation->lengthMs == 900);
    }
}

void aSavedLookCarriesOn() {
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(0x1000, ts2::sim::kPersonType));
    code.addObjectType(kLampGroup, typed(0xAC3FB057));
    const auto lotWith = [](std::uint32_t targetGuid, std::int32_t state) {
        ts2::content::Lot lot;
        std::uint16_t index = 0;
        for (const std::uint32_t guid : {0x1000U, targetGuid}) {
            ts2::objt::Entry entry;
            entry.guid = guid;
            entry.index = ++index;
            lot.types.entries.push_back(entry);
            ts2::content::LotObject object;
            object.id = index;
            object.type = entry;
            lot.objects.push_back(object);
        }
        ts2::cobject::SavedAnimation a;
        a.kind = ts2::cobject::SavedAnimation::Kind::Attached;
        a.type = "lat";
        a.state = 2;
        a.startedMsAgo = 1000;
        a.ikObject = a.eventObject = 2;
        a.eventTree = 0x2000;
        a.eventObjectGuid = 0x1000;
        auto& look = a.look.emplace();
        look.point = 0x1003;
        look.towards = look.away = 2;
        look.state = state;
        look.holdLeftMs = 3000;
        look.angles = {0.1f, -0.2f, 0};
        look.leftMs = 3500;
        look.fade = ts2::cobject::SavedLook::Fade{0.001f, 1, 0, 100};
        lot.savedAnimations[1] = {ts2::cobject::SavedAnimation{}, a};
        return lot;
    };
    {
        ts2::sim::World world;
        ts2::sim::buildWorld(lotWith(0x1000, ts2::sim::kLookHolding), code, world);
        const auto* sim = world.find(1);
        CHECK(sim != nullptr && sim->isPerson() && sim->look.current() != nullptr && sim->lookTargets.size() == 1);
        if (sim != nullptr && sim->look.current() != nullptr && sim->lookTargets.size() == 1) {
            const auto& r = *sim->look.current();
            CHECK(r.state == ts2::sim::kLookHolding && r.startMs == world.clockMs() - 1000 && r.remainingMs == 3000 && !r.untilStopped);
            CHECK(r.towards == 2 && r.envelope && r.envelope->at(50) > 0.4f && r.weightAt(world.clockMs()) == 1);
            const auto& t = sim->lookTargets[0];
            CHECK(t.request == r.id && t.object == 2 && t.pointKind == 1 && t.slot == 3 && t.checksRoom);
            CHECK(t.eventTree == 0x2000 && t.codeOwner == kObjectGroup && t.stackObject == 2);
            CHECK(sim->look.leftMs() == 3500 && sim->look.angles()[1] == -0.2f && sim->restoredLook && sim->restoredLook->entry == 0);
        }
    }
    const auto leftOut = [&](std::uint32_t targetGuid, std::int32_t state) {
        ts2::sim::World world;
        ts2::sim::buildWorld(lotWith(targetGuid, state), code, world);
        const auto* sim = world.find(1);
        return sim != nullptr && sim->look.current() == nullptr && sim->lookTargets.empty();
    };
    CHECK(leftOut(0x1000, ts2::sim::kLookDone));
    CHECK(leftOut(0xAC3FB057, ts2::sim::kLookHolding));
}

// A Sim saved halfway through a social still knows the Sim it is with, so the social's animations
// play on after the load. A waiting half of a social starts with its partner too.
void aSocialSavedInProgressKeepsItsPartner() {
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(0x1000));
    ts2::content::Lot lot;
    ts2::objt::Entry entry;
    entry.guid = 0x1000;
    entry.index = 1;
    lot.types.entries.push_back(entry);
    const auto social = [](std::int16_t target, std::int16_t partner, std::uint16_t tree) {
        ts2::xobj::SavedInteraction i;
        i.actor = 1;
        i.target = target;
        i.iconObject = partner;
        i.index = 1;
        i.tree = tree;
        i.priority = 20;
        return i;
    };
    ts2::content::LotObject sim;
    sim.id = 1;
    sim.type = entry;
    sim.state.person.emplace();
    sim.state.person->state.running = social(2, 3, 0x1001);
    sim.state.person->state.queue.push_back(social(4, 5, 0x1001));
    lot.objects.push_back(sim);
    ts2::sim::World world;
    ts2::sim::buildWorld(lot, code, world);
    const auto* restored = world.find(1);
    CHECK(restored != nullptr && restored->running && restored->interactionPartner == 3);
    CHECK(restored != nullptr && restored->queue.size() == 1 && restored->queue[0].partner == 5);

    // A running sub-interaction names the partner instead.
    lot.objects[0].state.person->state.runningSub = social(2, 6, 0x1002);
    ts2::sim::World again;
    ts2::sim::buildWorld(lot, code, again);
    CHECK(again.find(1) != nullptr && again.find(1)->interactionPartner == 6);

    auto bed = typed(0x1000);
    bed.fields[ts2::objd::field::kInteractionTableId] = 0x80;
    ts2::ttab::InteractionTable table;
    table.interactions.resize(1);
    table.interactions[0].stringIndex = 1;
    table.interactions[0].flags = 0x80000;
    MemoryCodeSource withTable;
    withTable.addObjectType(kObjectGroup, bed);
    withTable.addInteractionTable(kObjectGroup, 0x80, table);
    ts2::content::LotObject target;
    target.id = 4;
    target.type = entry;
    lot.objects.push_back(target);
    ts2::sim::World flagged;
    ts2::sim::buildWorld(lot, withTable, flagged);
    CHECK(flagged.find(1) != nullptr && flagged.find(1)->queue.size() == 1 && flagged.find(1)->queue[0].lineFlags == 0x80000);
}

void roomFieldsAreReadThroughTempZero() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 5, 1, E),
        expr(owner::kTemp, 1, op::kAssign, owner::kRoomByTemp, 3, 2, E),
        expr(owner::kTemp, 2, op::kAssign, owner::kRoomByTemp, 2, T, E),
    }));
    code.add(kObjectGroup, 0x1001, bhav({
        expr(owner::kTemp, 3, op::kAssign, owner::kRoomByTemp, 4, T, E),
    }));
    code.add(kObjectGroup, 0x1002, bhav({
        expr(owner::kTemp, 3, op::kAssign, owner::kRoomByTemp, 0, T, E),
    }));
    code.add(kObjectGroup, 0x1004, bhav({
        expr(owner::kTemp, 3, op::kAssign, owner::kRoomByTemp, 5, T, E),
    }));
    code.add(kObjectGroup, 0x1003, bhav({
        expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 0xFFFF, 1, E),
        expr(owner::kTemp, 1, op::kAssign, owner::kRoomByTemp, 2, 2, E),
        expr(owner::kTemp, 2, op::kAssign, owner::kRoomByTemp, 3, 3, E),
        expr(owner::kTemp, 3, op::kAssign, owner::kRoomByTemp, 4, T, E),
    }));
    ts2::sim::World world;
    world.setRooms(ts2::sim::RoomMap(squareRoom(false)));
    auto& me = world.create(kObjectGroup, definition("Me", 0));
    Vm vm(code, {}, &world);
    CHECK(vm.run(me, 0x1000).outcome == Outcome::True);
    CHECK(me.thread.temps[1] == 4);
    CHECK(me.thread.temps[2] == 1);
    // A room with no pool water: field 4 is 0.
    CHECK(vm.run(me, 0x1001).outcome == Outcome::True && me.thread.temps[3] == 0);
    const RunResult unknown = vm.run(me, 0x1002);
    CHECK(unknown.outcome == Outcome::Unsupported && unknown.reason == "room field not implemented");
    code.add(kObjectGroup, 0x1005, bhav({expr(owner::kTemp, 3, op::kAssign, owner::kRoomByTemp, 8, T, E)}));
    CHECK(vm.run(me, 0x1005).outcome == Outcome::Error);
    // Room -1, an object in no room, has level 0, area 0 and no pool, as the game keeps no tiles for it.
    CHECK(vm.run(me, 0x1003).outcome == Outcome::True);
    CHECK(me.thread.temps[1] == 0 && me.thread.temps[2] == 0 && me.thread.temps[3] == 0);

    // Field 5 counts the objects of category 22 in the room, deleted ones left out. Room -1 and
    // rooms the lot doesn't have are counted too.
    constexpr std::size_t kCategory = 0x3B, kRoom = 0x1D;
    const auto window = [&](std::int16_t room, std::int16_t category) -> ts2::sim::SimObject& {
        auto& o = world.create(kObjectGroup, definition("Window", 0));
        o.data[kCategory] = category;
        o.data[kRoom] = room;
        return o;
    };
    window(5, 22);
    window(5, 22);
    window(5, 21);
    window(6, 22);
    window(-1, 22);
    world.remove(window(5, 22));
    window(40, 22);
    for (const auto [room, count] : {std::pair{5, 2}, std::pair{6, 1}, std::pair{-1, 1}, std::pair{40, 1}, std::pair{41, 0}}) {
        me.thread.temps[0] = static_cast<std::int16_t>(room);
        CHECK(vm.run(me, 0x1004).outcome == Outcome::True && me.thread.temps[3] == count);
    }
}

// "Outside" (field 1) is 1 when the room's region in layer 0 is 0 (not enclosed), else 0. Field 7
// asks the same of layer 1.
void outsideIsRegionZeroInLayerZero() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kTemp, 1, op::kAssign, owner::kRoomByTemp, 1, T, E),
    }));
    code.add(kObjectGroup, 0x1001, bhav({
        expr(owner::kTemp, 1, op::kAssign, owner::kRoomByTemp, 7, T, E),
    }));
    ts2::sim::RoomMap rooms(squareRoom(true));
    rooms.assignLayer(0, ts2::sim::RoomMap(squareRoom(false)));
    ts2::sim::World world;
    world.setRooms(std::move(rooms));
    auto& me = world.create(kObjectGroup, definition("Me", 0));
    Vm vm(code, {}, &world);
    for (const auto [room, outside] : {std::pair{5, 0}, std::pair{6, 0}, std::pair{0, 1}}) {
        me.thread.temps[0] = static_cast<std::int16_t>(room);
        CHECK(vm.run(me, 0x1000).outcome == Outcome::True);
        CHECK(me.thread.temps[1] == outside);
    }
    // Room -1, an object in no room, is not outside in either layer.
    me.thread.temps[0] = -1;
    CHECK(vm.run(me, 0x1000).outcome == Outcome::True && me.thread.temps[1] == 0);
    me.thread.temps[0] = -1;
    CHECK(vm.run(me, 0x1001).outcome == Outcome::True && me.thread.temps[1] == 0);
    me.thread.temps[0] = 5;
    const RunResult layer1 = vm.run(me, 0x1001);
    CHECK(layer1.outcome == Outcome::True && me.thread.temps[1] == 0);  // a layer the lot doesn't have
}

} // namespace

std::vector<Test> vmObjectTests() {
    return {
        {"a loaded object plays its latest clip", aLoadedObjectPlaysItsLatestClip},
        {"a loaded overlay runs its events in the type its GUID names", aLoadedOverlayRunsItsEventsInTheTypeItsGuidNames},
        {"a loaded overlay counts its plays once", aLoadedOverlayCountsItsPlaysOnce},
        {"a loaded clip started partway goes on where it was", aLoadedClipStartedPartwayGoesOnWhereItWas},
        {"A saved look carries on", aSavedLookCarriesOn},
        {"a social saved in progress keeps its partner", aSocialSavedInProgressKeepsItsPartner},
        {"room fields are read through temp 0", roomFieldsAreReadThroughTempZero},
        {"text notifications fill their tokens", textNotificationsFillTheirTokens},
        {"texts name wants and fears", textsNameWantsAndFears},
        {"object tokens name Sims by their given name", objectTokensNameSimsByTheirGivenName},
        {"outside is region 0 in layer 0", outsideIsRegionZeroInLayerZero},
        {"Find Location For needs its reference to take an object away", findLocationForNeedsItsReferenceToTakeAnObjectAway},
        {"Find Location For takes every part out of the world", findLocationForTakesEveryPartOutOfTheWorld},
        {"Find Location For centres a Sim on its tile", findLocationForCentresASimOnItsTile},
        {"Find Location For skips diagonal walls and locked tiles", findLocationForSkipsDiagonalWallsAndLockedTiles},
        {"the game speed waits for the cutscene", theGameSpeedWaitsForTheCutscene},
        {"notifications don't wait for the cutscene", notificationsDontWaitForTheCutscene},
        {"a Sim reset moves a seated Sim out of its slot", aSimResetMovesASeatedSimOutOfItsSlot},
        {"a Sim reset brings a Sim back to the lot's middle", aSimResetBringsASimBackToTheLotsMiddle},
        {"a Sim reset forgets its interaction object", aSimResetForgetsItsInteractionObject},
        {"a Sim reset takes its walk sets off", aSimResetTakesItsWalkSetsOff},
        {"saved routes come back", savedRoutesComeBack},
        {"a saved sub-interaction ends when it returns", aSavedSubInteractionEndsWhenItReturns},
        {"saved walk sets come back", savedWalkSetsComeBack},
        {"the last clip comes back and is saved", theLastClipComesBackAndIsSaved},
        {"removed objects take what their slots hold", removedObjectsTakeWhatTheirSlotsHold},
        {"Find Location For starts in front of the reference", findLocationForStartsInFrontOfTheReference},
        {"Find Location For walks the reference's line", findLocationForWalksTheReferencesLine},
        {"Find Location For skips the Sim's own tile", findLocationForSkipsTheSimsTile},
        {"Find Location For passes over a removed object", findLocationForPassesOverARemovedObject},
        {"objects on fence posts stand on no tile", fencePostObjectsStandOnNoTile},
        {"a Sim being deleted is no neighbor's Sim", aSimBeingDeletedIsNoNeighborsSim},
        {"friends without a character file don't count", friendsWithoutACharacterFileDontCount},
        {"scripts press the player's buttons", scriptsPressButtons},
        {"beach finds go to the household", beachFindsGoToTheHousehold},
        {"Find Location For on level ground clears a placement bit", findLocationForOnLevelGroundClearsAPlacementBit},
        {"Find Location For places by a global slot", findLocationForPlacesByAGlobalSlot},
        {"Find Location For takes the slot number from a param or local", findLocationForTakesTheSlotNumberFromAParamOrLocal},
        {"make new character adds a neighbor", makeNewCharacterAddsANeighbor},
        {"make new character titles and kept names", makeNewCharacterTitlesAndKeptNames},
        {"make new character makes babies of two parents", makeNewCharacterMakesBabiesOfTwoParents},
        {"add to family 0 joins the lot's household", addToFamilyZeroJoinsTheLotsHousehold},
        {"neighbors have their home lot's name", neighborsHaveTheirHomeLotsName},
        {"add to an unknown family makes a new one", addToAnUnknownFamilyMakesANewOne},
        {"add to family leaves the old family", addToFamilyLeavesTheOldFamily},
        {"add to family takes its own member again", addToFamilyTakesItsOwnMemberAgain},
        {"a moved out lot loses its furnishings", aMovedOutLotLosesItsFurnishings},
        {"remove from family passes control", removeFromFamilyPassesControl},
        {"set selected sim passes control", setSelectedSimPassesControl},
        {"Generic Sims Call 0x22 measures between lot centres", lotDistanceMeasuresBetweenLotCentres},
        {"Generic Sims Call 0x3E reads and sets family funds", familyFundsAreReadAndSet},
        {"Generic Sims Calls for moving in and marrying", familyCallsOfMovingInAndMarrying},
        {"Generic Sims Calls for wardrobes and work outfits", wardrobeAndWorkOutfitCalls},
        {"Generic Sims Calls for speed, zits and scaled person data", speedZitsAndScaledPersonData},
        {"Generic Sims Call 0x4F starts an object over", anObjectStartsOver},
        {"Building value sums walls, coverings and floors", buildingValueSumsWallsCoveringsAndFloors},
        {"Generic Sims Call 0x32 shares out a neighbor's family funds", neighborFamilyShareReadsTheSavedFunds},
        {"Lot value land leaves out the road rows", landValueLeavesOutTheRoadRows},
        {"Lot value objects split furnishings from build objects", objectsValueSplitsFurnishingsFromBuildObjects},
        {"Lot value objects find the telephone, baby and computer", objectsValueFindsTelephoneBabyAndComputer},
        {"Stair railings go on the pointer's side", stairRailingsGoOnThePointersSide},
        {"A neighbor's house number is its family's lot", neighborHouseNumberIsTheFamilysLot},
        {"neighbor data tells the household being played", neighborDataTellsTheHouseholdBeingPlayed},
        {"removed Sims keep what they gained", removedSimsKeepWhatTheyGained},
        {"Sims who moved away leave the lot", simsWhoMovedAwayLeaveTheLot},
        {"template people and absent Sims are not kept", templatePeopleAndAbsentSimsAreNotKept},
        {"neighbor object definition reads", neighborObjectDefinitionReads},
        {"Get Distance To measures in tiles", getDistanceToMeasuresInTiles},
        {"Test Object Type compares the original GUID", testObjectTypeComparesTheOriginalGuid},
        {"made Sims have their original person's slots", madeSimsHaveTheirOriginalPersonsSlots},
        {"lot load makes one of each global object", lotLoadMakesOneOfEachGlobalObject},
        {"Create a Sim lots leave out marked global objects", createSimLotsLeaveOutMarkedGlobalObjects},
        {"made Sims are visitors unless household", madeSimsAreVisitorsUnlessHousehold},
        {"Change Outfit dresses from the working copy", changeOutfitDressesFromTheWorkingCopy},
        {"slot owners read the held object", slotOwnersReadTheHeldObject},
        {"protected objects can't be deleted", protectedObjectsCantBeDeleted},
        {"an object's check tree decides whether it is deleted", anObjectsCheckTreeDecidesWhetherItIsDeleted},
        {"objects with contents can't be deleted", objectsWithContentsCantBeDeleted},
        {"Sims in slots are found through other slots", simsInSlotsAreFoundThroughOtherSlots},
        {"verify neighbor checks the neighborhood", verifyNeighborChecksTheNeighborhood},
        {"array operations work on object arrays", arrayOperationsWorkOnObjectArrays},
        {"neighbor fields come from the neighbor", neighborFieldsComeFromTheNeighbor},
        {"Create Object can take its GUID from temps", createObjectCanTakeItsGuidFromTemps},
        {"a made object counts its semi-global attributes", aMadeObjectCountsItsSemiGlobalAttributes},
        {"Create Object makes a multi-tile object's parts", createObjectMakesAMultiTileObjectsParts},
        {"a made lead may remove itself before its materials", aMadeLeadMayRemoveItselfBeforeItsMaterials},
        {"Create Object places a multi-tile object", createObjectPlacesAMultiTileObject},
        {"a moved multi-tile part takes the others with it", movedPartsFollow},
        {"leaving the lot takes every part of an object", leavingTheLotTakesEveryPart},
        {"Snap tests every part of a multi-tile object at its spot", snapTestsEveryPartAtItsSpot},
        {"the placement test keeps the lot's far edge on the lot", placementTestKeepsTheFarEdgeOnTheLot},
        {"Snap stops only at covered walls crossed slantwise", snapStopsOnlyAtCoveredWallsCrossedSlantwise},
        {"Snap crosses a wall through its door", snapCrossesAWallThroughItsDoor},
        {"only walls and fences stop Sims, not the bare edge of a stage", onlyWallsAndFencesStopSims},
        {"Snap keeps Sims off the walls of their tile", snapKeepsSimsOffTheWallsOfTheirTile},
        {"removing a part removes the whole multi-tile object", removingAPartRemovesTheWholeObject},
        {"snapped cars take their passengers", snappedCarsTakeTheirPassengers},
        {"Create Object can go below the object in a local", createObjectCanGoBelowTheObjectInALocal},
        {"Create Object goes in my hand", createObjectGoesInMyHand},
        {"Create Object copies materials", createObjectCopiesMaterials},
        {"Create Object goes in another object's slot", createObjectGoesInAnotherObjectsSlot},
        {"Create Object goes underneath me", createObjectGoesUnderneathMe},
        {"Create Object with an unknown placement goes in the corner", createObjectWithAnUnknownPlacementGoesInTheCorner},
        {"Test Object Type compares my token's GUID", testObjectTypeComparesMyTokensGuid},
        {"Create Object beside me stops at walls", createObjectBesideMeStopsAtWalls},
        {"Create Object can face like the stack object", createObjectFacesLikeTheStackObject},
        {"Create Object goes in front of me", createObjectGoesInFrontOfMe},
        {"Create Object at a spot that does not fit is deleted", createObjectAtASpotThatDoesNotFitIsDeleted},
        {"removed objects leave their slot", removedObjectsLeaveTheirSlot},
        {"use count follows interaction frames", useCountFollowsInteractionFrames},
        {"Sims forget a deleted object", simsForgetADeletedObject},
        {"a deleted object silences the animations it heard", aDeletedObjectSilencesTheAnimationsItHeard},
        {"Snap Into puts the object in the slot", snapIntoPutsTheObjectInTheSlot},
        {"Remove Object leaves what is already going", removeObjectLeavesWhatIsAlreadyGoing},
        {"Remove Object takes every part away", removeObjectTakesEveryPartAway},
        {"removing a Sim cleans up around it", removingASimCleansUpAroundIt},
        {"a child's reach plays the child clip", aChildsReachPlaysTheChildClip},
        {"Reach/Put moves the object at the clip's event", reachPutMovesTheObjectAtTheClipsEvent},
        {"Reach/Put measures the height through containers", reachPutMeasuresTheHeightThroughContainers},
        {"Reach/Put with the left hand plays mirrored", reachPutWithTheLeftHandPlaysMirrored},
        {"Reach/Put aims at the slot's bone as drawn", reachPutAimsAtTheSlotsBoneAsDrawn},
        {"Create Object starts its Main and passes temp 0", createObjectStartsItsMainAndPassesTemp0},
        {"Create Object with a waiting Init fails", createObjectWithAWaitingInitFails},
        {"created objects count their own steps", createdObjectsCountTheirOwnSteps},
        {"Create Object out of the world is in no room", createObjectOutOfWorldIsInNoRoom},
        {"Create Object passes my id and stack object", createObjectPassesMyIdAndStackObject},
        {"Create Object passes nothing to a Main without params", createObjectPassesNothingToMainWithoutParams},
        {"Create Object with unknown GUID returns false", createObjectWithUnknownGuidReturnsFalse},
        {"Create Object can make a neighbor's Sim", createObjectCanMakeANeighborsSim},
        {"Create Object refuses templates", createObjectRefusesTemplates},
        {"Create Object rejects two passing values", createObjectRejectsTwoPassingValues},
        {"Relationship writes and reads back", relationshipWritesAndReadsBack},
        {"Relationship read creates the variable unless asked", relationshipReadCreatesTheVariableUnlessAsked},
        {"Relationship with a missing object is an error", relationshipWithMissingObjectIsAnError},
        {"Relationship with flag 0x08 needs only A", relationshipWithFlag8NeedsOnlyA},
        {"Relationship with neighbor ids uses the neighborhood", relationshipWithNeighborIdsUsesTheNeighborhood},
        {"created Sims are their neighbor", createdSimsAreTheirNeighbor},
        {"made sims start without selection flags", madeSimsStartWithoutSelectionFlags},
        {"a Sim starts over", aSimStartsOver},
        {"an object starts itself over", anObjectStartsItselfOver},
        {"a walking Sim starts itself over", aWalkingSimStartsItselfOver},
        {"a Sim without a neighbor starts over", aSimWithoutANeighborStartsOver},
        {"a Sim is reset by its own code", aSimIsResetByItsOwnCode},
        {"a Sim started over as its interaction ends runs its new Main once", aSimStartedOverAsItsInteractionEndsRunsItsNewMainOnce},
        {"a reset waits for a tree run at once", aResetWaitsForATreeRunAtOnce},
        {"a reach outlasts a start over", aReachOutlastsAStartOver},
        {"A reach tells its container every event of its clip", aReachTellsItsContainerEveryEvent},
        {"A reach tree that waits resets the Sim", aReachTreeThatWaitsResetsTheSim},
        {"Change Outfit asks the Sim", changeOutfitAsksTheSim},
        {"Age sets the life stage", ageSetsTheLifeStage},
        {"Relationship between Sims uses their neighbors", relationshipBetweenSimsUsesTheirNeighbors},
        {"Change Light sets how strongly an object's lights shine", changeLightSetsLightStrength},
        {"Change Material names a material for a mesh group", changeMaterialNamesAMaterialForAMeshGroup},
        {"A recolour material finds its row", aRecolourMaterialFindsItsRow},
        {"A material sets its linked groups", aMaterialSetsItsLinkedGroups},
        {"Chosen recolours fill the material names", chosenRecoloursFillTheMaterialNames},
        {"Design strips come from the materials mesh", designStripsComeFromTheMaterialsMesh},
        {"Downloaded recolours open a plain subset", downloadedRecoloursOpenAPlainSubset},
        {"Cleared recolours leave other subsets alone", clearedRecoloursLeaveOtherSubsetsAlone},
        {"Play/Stop Sound Event names the sound and its source", soundEventNamesTheSoundAndItsSource},
        {"held objects come along with their holder", heldObjectsComeAlongWithTheirHolder},
        {"objects that got another room are checked once", objectsInAnotherRoomAreToldOnce},
        {"Effect Stop/Start asks for effects", effectStopStartAsksForEffects},
        {"Effect Stop/Start names a Sim's bone from the template person", effectStopStartNamesASimsBoneFromTheTemplatePerson},
        {"Cinematic checks its actors and starts none", cinematicChecksItsActorsAndStartsNone},
        {"a cutscene plays from its first animation to its camera's end", cutscenePlaysFromItsFirstAnimationToItsCamerasEnd},
        {"an object's scene clip is over once it has played", anObjectsSceneClipIsOverOnceItHasPlayed},
        {"RayTrace rules judge the hits", rayTraceRulesJudgeTheHits},
        {"RayTrace asks the scene and writes temp 0", rayTraceAsksTheSceneAndWritesTemp0},
        {"dialogs answer as the game does headless", dialogsAnswerAsTheGameDoesHeadless},
        {"set baby name waits for the names", setBabyNameWaitsForTheNames},
        {"naming panels follow the first Sim", namingPanelsFollowTheFirstSim},
        {"names need letters and no file marks", namesNeedLettersAndNoFileMarks},
        {"phone invite waits for the pick", phoneInviteWaitsForThePick},
        {"destination box waits for the pick", destinationWaitsForThePick},
        {"destination box waits for the pick", graveDestinationWaitsForThePick},
        {"pet pickers are cancelled headless", petPickersAreCancelledHeadless},
        {"vacations offer hotels and owned homes", vacationsOfferHotelsAndOwnedHomes},
        {"arrivals pick a lot that fits", arrivalsPickALotThatFits},
        {"vacation planner waits for the plan", vacationPlannerWaitsForThePlan},
        {"vacation airfares", vacationAirfares},
        {"characters use their template's names", charactersUseTheirTemplatesNames},
        {"aspirations are picked on growing up", aspirationsArePickedOnGrowingUp},
        {"benefits are given by the global Sim object", benefitsAreGivenByTheGlobalSimObject},
        {"prices and wages are set", pricesAndWagesAreSet},
        {"majors are picked", majorsArePicked},
        {"gifts change hands when they are liked", giftsChangeHandsWhenTheyAreLiked},
        {"purchases ask for an amount", purchasesAskForAnAmount},
        {"restaurant menus are picked", restaurantMenusArePicked},
        {"leftovers are picked", leftoversArePicked},
        {"racks sell what is picked", racksSellWhatIsPicked},
        {"made objects are named", madeObjectsAreNamed},
        {"given up pets are left in the array", givenUpPetsAreLeftInTheArray},
        {"pets are adopted", petsAreAdopted},
        {"stored objects keep their tables", storedObjectsKeepTheirTables},
        {"bug boxes show a collection", bugBoxesShowACollection},
        {"synthesizer songs are kept", synthesizerSongsAreKept},
        {"song names are asked", songNamesAreAsked},
        {"business info is shown", businessInfoIsShown},
        {"lot pictures are made and saved", lotPicturesAreMadeAndSaved},
        {"snapshots ask for a picture", snapshotsAskForAPicture},
        {"custom pictures go on the canvas", customPicturesGoOnTheCanvas},
        {"camera photos are kept as files", cameraPhotosAreKeptAsFiles},
        {"photos and albums are ordered", photosAndAlbumsAreOrdered},
        {"groups are changed and picked", groupsAreChangedAndPicked},
        {"roommates are picked", roommatesArePicked},
        {"Sims are hired", simsAreHired},
        {"cheats change the selected Sim", simCheatsChangeTheSelectedSim},
        {"cheats add choices to a Sim's menu", cheatsAddToASimsMenu},
        {"cheats ask the lot's view to build", buildCheatsAskTheLotsView},
        {"cheats change the lot's type and class", lotCheatsChangeTypeAndClass},
        {"a breed is asked for", breedsAreAskedFor},
        {"a pet's look is asked for", petLooksAreAskedFor},
        {"a cage pet gets a name", cagePetsAreChosen},
        {"trips keep their household", tripsKeepTheirHousehold},
        {"contests take the best dishes", contestsTakeTheBestDishes},
        {"spell books list what a witch knows", spellbooksListWhatAWitchKnows},
        {"novels get a plot and a cover", novelsGetAPlotAndACover},
        {"puppies mix their parents' coats", puppiesMixTheirParentsCoats},
        {"goods move to the fridge and the juicer", goodsMoveToTheFridgeAndTheJuicer},
        {"vacation benefits go to their Sims", vacationBenefitsGoToTheirSims},
        {"mementos fill the suitcase", mementosFillTheSuitcase},
        {"lots open with the household's funds", lotsOpenWithTheHouseholdsFunds},
        {"lots on sale and owned", lotsOnSaleAndOwned},
        {"lot deals wait for the pick", lotDealsWaitForThePick},
        {"trips lead to other neighborhoods", tripsLeadToOtherNeighborhoods},
        {"trips on vacation stay there", tripsOnVacationStayThere},
        {"tokens take their numbers and colons", tokensTakeTheirNumbersAndColons},
        {"a tile goes by the whole object's name", aTileGoesByTheWholeObjectsName},
        {"the hand goes to an object's grip", theHandGoesToAnObjectsGrip},
        {"households end their visit as they leave", householdsEndTheirVisitAsTheyLeave},
        {"a trip that cannot be made changes nothing", aTripThatCannotBeMadeChangesNothing},
        {"households are at the lot they visit", householdsAreAtTheLotTheyVisit},
        {"visits go on when their lot opens", visitsGoOnWhenTheirLotOpens},
        {"households own their vacation home", householdsOwnTheirVacationHome},
        {"graves move to any neighborhood", gravesMoveToAnyNeighborhood},
        {"object type picker waits for the pick", typePickerWaitsForThePick},
        {"party guests are picked", partyGuestsArePicked},
        {"a sitter is picked", aSitterIsPicked},
        {"change appearance waits for the answer", changeAppearanceWaitsForTheAnswer},
        {"failed surgery gives a botched face", failedSurgeryGivesABotchedFace},
        {"plan outfit waits for the answer", planOutfitWaitsForTheAnswer},
        {"suggested outfit is kept until paid", suggestedOutfitIsKeptUntilPaid},
        {"a shop's clothes cart is kept until paid", shopClothesCartIsKept},
        {"clothes bought on a community lot are paid at once", boughtClothesArePaidAtOnce},
        {"jewelry is bought as clothes are", jewelryIsBoughtLikeClothes},
        {"collars are bought at a rack", collarsAreBoughtAtRack},
        {"a sewn outfit goes in the temps", sewnOutfitGoesInTemps},
        {"a custom outfit goes in the temps", customOutfitGoesInTemps},
        {"an outfit tried on is worn", triedOnOutfitIsWorn},
        {"a custom outfit keeps its pattern", customOutfitKeepsPattern},
        {"custom outfits have keys of their own", customOutfitsHaveOwnKeys},
        {"business outfit waits for the answer", businessOutfitWaitsForTheAnswer},
        {"message box waits for a button", messageBoxWaitsForAButton},
        {"texts name households, lots and groups", textsNameHouseholdsLotsAndGroups},
        {"semi-global message box takes the owner's texts", semiGlobalMessageBoxTakesTheOwnersTexts},
        {"message box shows the stack neighbor's portrait", messageBoxShowsTheStackNeighborsPortrait},
        {"baby genes follow the game's rules", babyGenesFollowTheGameRules},
        {"baby personality follows the game's rules", babyPersonalityFollowsTheGameRules},
        {"made Sims take their sign's personality", madeSimsTakeTheirSignsPersonality},
        {"baby genes draw in the game's order", babyGenesDrawInTheGamesOrder},
        {"missing colours become the game's defaults", missingColoursBecomeTheGamesDefaults},
        {"Camera Control waits while the camera moves", cameraControlWaitsWhileTheCameraMoves},
        {"Alter Budget charges the funds", alterBudgetChargesTheFunds},
        {"new objects lead themselves", newObjectsLeadThemselves},
        {"Remove Object refuses protected objects", removeObjectRefusesProtectedObjects},
        {"removed objects leave their slot at once", removedObjectsLeaveTheirSlotAtOnce},
        {"seats facing a table are counted", seatsFacingATableAreCounted},
        {"loaded tiles keep their order", loadedTilesKeepTheirOrder},
        {"the walls around an object are read", wallsAroundAnObjectAreRead},
        {"Remove Object runs Placement and Pickup", removeObjectRunsPlacementAndPickup},
        {"locked tiles refuse objects", lockedTilesRefuseObjects},
        {"Removed objects keep their data until purge", removedObjectsKeepTheirDataUntilPurge},
        {"Hidden Flags hide the model", hiddenFlagsHideTheModel},
        {"graphic writes change the model", graphicWritesChangeTheModel},
        {"an empty graphic row keeps the made model", emptyGraphicRowKeepsTheMadeModel},
        {"missing types load as their fallback, never the debug hug", missingTypesLoadAsTheirFallback},
        {"objects left in use are freed at load", objectsLeftInUseAreFreedAtLoad},
        {"loaded walk trees let go of what they counted", loadedWalkTreesLetGoOfWhatTheyCounted},
        {"forgotten slots are refilled at load", forgottenSlotsAreRefilledAtLoad},
        {"chairs saved without their slide are out", chairsSavedWithoutTheirSlideAreOut},
        {"loaded Placeholders and TemplatePersons are kept until unload", loadedPlaceholdersAreKeptUntilUnload},
        {"loaded objects keep their saved attributes", loadedObjectsKeepTheirSavedAttributes},
        {"a made person keeps its points and sign", madePersonKeepsItsPointsAndSign},
        {"the dice start a person over", theDiceStartAPersonOver},
        {"each personality step has its sound", eachPersonalityStepHasItsSound},
        {"a made pet leaves the Sim's traits alone", madePetLeavesTheSimsTraitsAlone},
        {"a made Sim is checked in the game's order", madeSimIsCheckedInTheGamesOrder},
        {"a saved Idle for Input runs again after its interaction", savedIdleForInputRunsAgainAfterItsInteraction},
        {"primitives still find an object deleted this tick", primitivesStillFindAnObjectDeletedThisTick},
        {"removing me ends the run unless return immediately", removingMeEndsTheRunUnlessReturnImmediately},
        {"A SimObject keeps what only Sims use on the heap", aSimObjectKeepsWhatOnlySimsUseOnTheHeap},
        {"Test Object Type compares GUIDs", testObjectTypeComparesGuids},
        {"Test Object Type matches a part's master", testObjectTypeMatchesAPartsMaster},
        {"GUID counts are shared by the run", testGuidCountsAreSharedByTheRun},
        {"Test Object Type on missing object is false", testObjectTypeOnMissingObjectIsFalse},
        {"Test Object Type can ask whether a GUID exists", testObjectTypeCanAskWhetherAGuidExists},
        {"Test Object Type finds a neighbor's template", testObjectTypeFindsANeighborsTemplate},
        {"scripts change the effects a loading lot opens with", scriptsChangeTheEffectsALoadingLotOpensWith},
    };
}
