// Set To Next: the searches over objects, multi-tile parts, neighbors, family ties and relationships.
#include "test_support.hpp"

#include "sim/animation.hpp"
#include "sim/come_and_see.hpp"
#include "sim/ground_click.hpp"
#include "sim/idle_spot.hpp"
#include "sim/route_portals.hpp"
#include "sim/walking.hpp"
#include "sim/path_passes.hpp"
#include "sim/route_world.hpp"
#include "sim/snap.hpp"
#include "sim/turn.hpp"
#include "sim/walk_path.hpp"
#include "sim/walk_plan.hpp"
#include <map>
#include <random>

namespace {

int countWithLoop(Instruction search, const std::function<void(SmallWorld&)>& setup = {}) {
    MemoryCodeSource code;
    addSmallWorldTypes(code);
    search.trueTarget = 2;
    search.falseTarget = T;
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kStackObjectId, 0, op::kAssign, owner::kLiteral, 0, 1, E),
        search,
        expr(owner::kTemp, 0, op::kAdd, owner::kLiteral, 1, 1, E),
    }));
    SmallWorld w;
    if (setup) {
        setup(w);
    }
    Vm vm(code, {}, &w.world);
    const RunResult r = vm.run(*w.controller, 0x1000);
    return r.outcome == Outcome::True ? w.controller->thread.temps[0] : -1;
}

void setToNextVisitsEveryObjectOfAType() {
    CHECK(countWithLoop(setToNext(0x04, owner::kStackObjectId, 0, kFridgeGuid, 0, 0)) == 3);
    CHECK(countWithLoop(setToNext(0x04, owner::kStackObjectId, 0, kChairGuid, 0, 0)) == 1);
    CHECK(countWithLoop(setToNext(0x04, owner::kStackObjectId, 0, 0xDEADBEEF, 0, 0)) == 0);
}

void setToNextSeparatesPeopleFromObjects() {
    CHECK(countWithLoop(setToNext(0x01, owner::kStackObjectId, 0, 0, 0, 0)) == 2);
    CHECK(countWithLoop(setToNext(0x02, owner::kStackObjectId, 0, 0, 0, 0)) == 5);
    CHECK(countWithLoop(setToNext(0x00, owner::kStackObjectId, 0, 0, 0, 0)) == 7);
}

Instruction withFlags(Instruction in, std::uint8_t flags, std::uint16_t field = 0,
                      std::int16_t value = 0) {
    in.operands[8] = flags;
    in.operands[9] = static_cast<std::uint8_t>(field);
    in.operands[10] = static_cast<std::uint8_t>(field >> 8);
    in.operands[11] = static_cast<std::uint8_t>(value);
    in.operands[12] = static_cast<std::uint8_t>(static_cast<std::uint16_t>(value) >> 8);
    return in;
}

void setToNextSkipsFlaggedObjectsUnlessAsked() {
    const Instruction fridges = setToNext(0x04, owner::kStackObjectId, 0, kFridgeGuid, 0, 0);
    auto flagSecondFridge = [](SmallWorld& w) { w.world.find(4)->data[0x38] = 0x04; };
    auto markThirdFridge = [](SmallWorld& w) { w.world.find(6)->data[0x6B] = 1; };
    CHECK(countWithLoop(fridges, flagSecondFridge) == 2);
    CHECK(countWithLoop(withFlags(fridges, 0x01), flagSecondFridge) == 3);
    CHECK(countWithLoop(fridges, markThirdFridge) == 2);
    CHECK(countWithLoop(withFlags(fridges, 0x04), markThirdFridge) == 3);
}

void setToNextCanRequireADataFieldValue() {
    const Instruction fridges = setToNext(0x04, owner::kStackObjectId, 0, kFridgeGuid, 0, 0);
    auto setField = [](SmallWorld& w) { w.world.find(6)->data[0x0E] = -3; };
    CHECK(countWithLoop(withFlags(fridges, 0x02, 0x0E, -3), setField) == 1);
    CHECK(countWithLoop(withFlags(fridges, 0x02, 0x0E, 0), setField) == 2);
}

void personSearchesFilterBySpecies() {
    auto oneIsAPet = [](SmallWorld& w) { w.world.find(7)->personData[0xBA] = 1; };
    CHECK(countWithLoop(setToNext(0x01, owner::kStackObjectId, 0, 0, 0, 0), oneIsAPet) == 1);
    CHECK(countWithLoop(setToNext(0x28, owner::kStackObjectId, 0, 0, 0, 0), oneIsAPet) == 2);
    CHECK(countWithLoop(setToNext(0x29, owner::kStackObjectId, 0, 0, 0, 0), oneIsAPet) == 1);
    CHECK(countWithLoop(setToNext(0x2B, owner::kStackObjectId, 0, 0, 0, 0), oneIsAPet) == 1);
    CHECK(countWithLoop(setToNext(0x2C, owner::kStackObjectId, 0, 0, 0, 0), oneIsAPet) == 0);
}

void setToNextFindsHauntableObjects() {
    const Instruction hauntable = setToNext(0x21, owner::kStackObjectId, 0, 0, 0, 0);
    auto hauntFridges = [](SmallWorld& w) {
        for (std::int16_t id : {std::int16_t{2}, std::int16_t{4}}) {
            auto& fields = w.world.find(id)->definition.fields;
            fields.resize(std::max<std::size_t>(fields.size(), 0x1D));
            fields[0x1C] = 1;
        }
    };
    CHECK(countWithLoop(hauntable) == 0);
    CHECK(countWithLoop(hauntable, hauntFridges) == 2);
    CHECK(countWithLoop(withFlags(hauntable, 0x02, 0x0E, -3), hauntFridges) == 0);
}

// Search 0x25: the objects whose OBJD field 0x2F, their category in wants, is temp 0, past the usual
// filters. With none left the target is 0 and it is false.
void setToNextFindsObjectsByWantCategory() {
    MemoryCodeSource code;
    addSmallWorldTypes(code);
    Instruction search = setToNext(0x25, owner::kStackObjectId, 0, 0, 0, 0);
    search.trueTarget = T;
    search.falseTarget = F;
    code.add(kObjectGroup, 0x1000, bhav({search}));
    SmallWorld w;
    for (const std::int16_t id : {std::int16_t{2}, std::int16_t{4}, std::int16_t{6}}) {
        auto& fields = w.world.find(id)->definition.fields;
        fields.resize(std::max<std::size_t>(fields.size(), 0x30));
        fields[0x2F] = id == 6 ? 8 : 7;
    }
    Vm vm(code, {}, &w.world);
    auto& thread = w.controller->thread;
    const auto found = [&](std::int16_t category) {
        std::vector<std::int16_t> ids;
        thread.stackObjectId = 0;
        thread.temps[0] = category;
        while (ids.size() < 10 && vm.run(*w.controller, 0x1000).outcome == Outcome::True) {
            ids.push_back(thread.stackObjectId);
        }
        CHECK(thread.stackObjectId == 0);
        std::ranges::sort(ids);
        return ids;
    };
    CHECK(found(7) == (std::vector<std::int16_t>{2, 4}));
    CHECK(found(8) == (std::vector<std::int16_t>{6}));
    CHECK(found(9).empty());
    w.world.find(4)->data[0x38] = 0x04;
    CHECK(found(7) == (std::vector<std::int16_t>{2}));
}

// Something bought leaves a Come And See on its spot, whose tree "CT - Owner Object" is told which
// object it is about. An object that is gone leaves none.
void boughtObjectsLeaveAComeAndSee() {
    constexpr std::uint32_t kGroup = 0x7FF297B6;
    MemoryCodeSource code;
    addSmallWorldTypes(code);
    Behavior tell = bhav({expr(owner::kStackObjectData, 0x0E, op::kAssign, owner::kParam, 0, T, E)}, 1);
    tell.name = "CT - Owner Object";
    code.add(kGroup, 0x1002, std::move(tell));
    code.addObjectType(kGroup, typed(ts2::sim::kComeAndSeeGuid));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    const ts2::sim::SnapTarget spot{(7 << 16) + 0x8000, (9 << 16) + 0x8000, 2, std::nullopt};
    const std::int16_t id = ts2::sim::placeComeAndSee(w.world, vm, code, ts2::sim::kComeAndSeeGuid, 4, spot);
    const auto* made = w.world.find(id);
    CHECK(id > 0 && made != nullptr);
    if (made != nullptr) {
        CHECK(made->x == spot.x && made->y == spot.y && made->level == 2 && made->data[0x0E] == 4);
    }
    CHECK(ts2::sim::placeComeAndSee(w.world, vm, code, ts2::sim::kComeAndSeeGuid, 99, spot) == 0);
    CHECK(ts2::sim::placeComeAndSee(w.world, vm, code, ts2::sim::kComeAndSeeDeletedGuid, 4, spot) == 0);
}

// Search 0x20: ids toward whom the object in temp 0 holds relationship variable 1 of at least temp 1,
void setToNextFindsOwnersOfAnObject() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({
        setToNext(0x20, owner::kTemp, 4, 0, 1, T),
        expr(owner::kTemp, 2, op::kAdd, owner::kLiteral, 1, 2, E),
        expr(owner::kTemp, 3, op::kAdd, owner::kTemp, 4, 0, E),
    }));
    SmallWorld w;
    auto& world = w.world;
    world.relationship(2, 40) = {0, 7};
    world.relationship(2, 30) = {0, 3};
    world.relationship(2, 50) = {9};      // no variable 1
    world.relationship(2, 60) = {0, -1};  // negative: above any threshold without sign
    auto& temps = w.controller->thread.temps;
    Vm vm(code, {}, &world);
    temps = {2, 5, 0, 0, 0};
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
    CHECK(temps[2] == 2 && temps[3] == 100 && temps[4] == -1);
    code.add(kObjectGroup, 0x1001, bhav({setToNext(0x20, owner::kTemp, 4, 0, T, F)}));
    temps = {2, 5, 0, 0, 0};
    CHECK(vm.run(*w.controller, 0x1001).outcome == Outcome::True && temps[4] == 60);
    CHECK(vm.run(*w.controller, 0x1001).outcome == Outcome::True && temps[4] == 40);
    // A target the object has no record towards ends it. A missing object leaves the target alone.
    temps = {2, 5, 0, 0, 35};
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True && temps[2] == 0 && temps[4] == -1);
    temps = {999, 5, 0, 0, 35};
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True && temps[2] == 0 && temps[4] == 35);
}

void setToNextWalksATypeInItsOwnOrder() {
    MemoryCodeSource code;
    addSmallWorldTypes(code);
    code.add(kObjectGroup, 0x1000, bhav({setToNext(0x04, owner::kTemp, 0, kFridgeGuid, T, F)}));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    const auto next = [&](std::int16_t from) {
        w.controller->thread.temps[0] = from;
        return vm.run(*w.controller, 0x1000).outcome == Outcome::True ? w.controller->thread.temps[0] : std::int16_t{-1};
    };
    CHECK(next(0) == 2 && next(2) == 4 && next(4) == 6 && next(6) == -1);
    w.world.orderList({6, 2, 4});
    CHECK(next(0) == 6 && next(6) == 2 && next(2) == 4 && next(4) == -1);
    CHECK(next(3) == -1 && w.controller->thread.temps[0] == 0);  // a chair
    w.world.remove(*w.world.find(2));
    CHECK(next(6) == 4);
    w.world.purge();
    CHECK(next(6) == 4 && next(2) == -1);
}

// Search 0x10: objects of OBJD type 0x0D or 0x12, in id order, skipping removed ones. A target
// that isn't one ends it with 0.
void setToNextFindsVehicles() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({
        setToNext(0x10, owner::kTemp, 4, 0, 1, T),
        expr(owner::kTemp, 2, op::kAdd, owner::kLiteral, 1, 2, E),
        expr(owner::kTemp, 3, op::kAdd, owner::kTemp, 4, 0, E),
    }));
    SmallWorld w;
    auto vehicle = [&](std::uint16_t type) -> ts2::sim::SimObject& {
        auto definition = typed(kChairGuid);
        definition.fields[ts2::objd::field::kType] = type;
        return w.world.create(kObjectGroup, definition);
    };
    auto& car = vehicle(0x0D);
    auto& bus = vehicle(0x12);
    auto& gone = vehicle(0x0D);
    w.world.remove(gone);
    auto& temps = w.controller->thread.temps;
    Vm vm(code, {}, &w.world);
    temps = {0, 0, 0, 0, 0};
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
    CHECK(temps[2] == 2 && temps[3] == car.id + bus.id && temps[4] == 0);
    temps = {0, 0, 0, 0, bus.id};
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True && temps[2] == 0);
    w.world.orderList({static_cast<std::uint32_t>(bus.id), static_cast<std::uint32_t>(car.id)});
    temps = {0, 0, 0, 0, bus.id};
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True && temps[2] == 1 && temps[3] == car.id);
    temps = {0, 0, 0, 0, 3};  // the chair
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True && temps[2] == 0 && temps[4] == 0);
}

// Search type 0x0C: objects whose object data field 0x3B ("category") equals temp 0.
void setToNextFindsObjectsByCategory() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kStackObjectId, 0, op::kAssign, owner::kLiteral, 0, 1, E),
        expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 5, 2, E),
        setToNext(0x0C, owner::kStackObjectId, 0, 0, 3, T),
        expr(owner::kTemp, 1, op::kAdd, owner::kLiteral, 1, 2, E),
    }));
    SmallWorld w;
    w.world.find(2)->data[0x3B] = 5;
    w.world.find(3)->data[0x3B] = 7;
    w.world.find(5)->data[0x3B] = 5;
    Vm vm(code, {}, &w.world);
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
    CHECK(w.controller->thread.temps[1] == 2);
}

// Search 0x19: like 0x0C with the room (object data 0x1D) in place of the category.
void setToNextFindsObjectsInARoom() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kStackObjectId, 0, op::kAssign, owner::kLiteral, 0, 1, E),
        expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 4, 2, E),
        setToNext(0x19, owner::kStackObjectId, 0, 0, 3, T),
        expr(owner::kTemp, 1, op::kAdd, owner::kLiteral, 1, 2, E),
    }));
    SmallWorld w;
    w.world.find(1)->data[0x1D] = 4;
    w.world.find(3)->data[0x1D] = 2;
    w.world.find(5)->data[0x1D] = 4;
    Vm vm(code, {}, &w.world);
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
    CHECK(w.controller->thread.temps[1] == 2);
}

// Search type 0x06: like 0x0C with the running tree's param 0.
void setToNextFindsObjectsByCategoryInParam0() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1001, bhav({
        expr(owner::kStackObjectId, 0, op::kAssign, owner::kLiteral, 0, 1, E),
        setToNext(0x06, owner::kStackObjectId, 0, 0, 2, T),
        expr(owner::kTemp, 1, op::kAdd, owner::kLiteral, 1, 1, E),
    }, 1));
    code.add(kObjectGroup, 0x1000, bhav({call(0x1001, T, E, {5})}));
    SmallWorld w;
    w.world.find(2)->data[0x3B] = 5;
    w.world.find(3)->data[0x3B] = 7;
    w.world.find(5)->data[0x3B] = 5;
    Vm vm(code, {}, &w.world);
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
    CHECK(w.controller->thread.temps[1] == 2);
}

// Search type 0x08 "obj on same tile": the next object on the target's tile, wrapping around and
// ending with the target itself. A target that is not on the lot is false.
void setToNextFindsObjectsOnTheSameTile() {
    using ts2::sim::Tile;
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({
        setToNext(0x08, owner::kTemp, 0, 0, T, F),
    }));
    SmallWorld w;
    w.world.find(2)->tile = Tile{3, 4, 1};
    w.world.find(5)->tile = Tile{3, 4, 1};
    w.world.find(1)->tile = Tile{3, 4, 1};
    w.world.find(3)->tile = Tile{3, 4, 2};
    w.world.find(6)->tile = Tile{3, 5, 1};
    Vm vm(code, {}, &w.world);
    auto next = [&](std::int16_t from) {
        w.controller->thread.temps[0] = from;
        const RunResult r = vm.run(*w.controller, 0x1000);
        return r.outcome == Outcome::True ? w.controller->thread.temps[0] : std::int16_t{-1};
    };
    CHECK(next(2) == 5);
    CHECK(next(5) == 1);
    CHECK(next(1) == 2);
    CHECK(next(3) == 3);
    CHECK(next(4) == -1 && w.controller->thread.temps[0] == 4);
    CHECK(next(0) == -1);
    w.world.find(5)->data[0x38] = 0x04;
    CHECK(next(2) == 1);
    w.world.find(2)->data[0x2A] = 0x2000;
    w.controller->thread.temps[0] = 2;
    const RunResult refused = vm.run(*w.controller, 0x1000);
    CHECK(refused.outcome == Outcome::Error && refused.reason == "could not find object reference");
}

// Search type 0x03 "part of a multi-tile object": parts share object data 0x13 (the lead's id).
// It gives the next part in falling id order, wrapping around. A single-tile target is false and becomes 0.
void setToNextWalksMultiTileParts() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({
        setToNext(0x03, owner::kTemp, 0, 0, T, F),
    }));
    SmallWorld w;
    for (std::int16_t id = 1; id <= 7; ++id) {
        w.world.find(id)->data[0x13] = id;
    }
    for (const std::int16_t id : {std::int16_t{2}, std::int16_t{4}, std::int16_t{6}}) {
        w.world.find(id)->definition.fields[ts2::objd::field::kMultiTileMasterId] = 0x55;
        w.world.find(id)->data[0x13] = 4;
    }
    w.world.find(3)->definition.fields[ts2::objd::field::kMultiTileMasterId] = 0x66;
    Vm vm(code, {}, &w.world);
    auto next = [&](std::int16_t from) {
        w.controller->thread.temps[0] = from;
        const RunResult r = vm.run(*w.controller, 0x1000);
        return r.outcome == Outcome::True ? w.controller->thread.temps[0] : std::int16_t{-1};
    };
    CHECK(next(6) == 4);
    CHECK(next(4) == 2);
    CHECK(next(2) == 6);
    CHECK(next(3) == 3);
    CHECK(next(5) == -1 && w.controller->thread.temps[0] == 0);
    CHECK(next(0) == -1);
}

// Search 0x12 takes the type's GUID from temps 0 and 1. An unknown type is false and leaves the
// target alone.
void setToNextObjectOfTypeInTemps() {
    MemoryCodeSource code;
    addSmallWorldTypes(code);
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, static_cast<std::uint16_t>(kChairGuid & 0xFFFF), 1, E),
        expr(owner::kTemp, 1, op::kAssign, owner::kLiteral, static_cast<std::uint16_t>(kChairGuid >> 16), 2, E),
        setToNext(0x12, owner::kLocal, 0, 0, T, F),
    }, 0, 1));
    code.add(kObjectGroup, 0x1001, bhav({
        expr(owner::kLocal, 0, op::kAssign, owner::kLiteral, 5, 1, E),
        expr(owner::kTemp, 1, op::kAssign, owner::kLiteral, 0x0BAD, 2, E),
        setToNext(0x12, owner::kLocal, 0, 0, T, 3),
        expr(owner::kTemp, 2, op::kAssign, owner::kLocal, 0, F, E),
    }, 0, 1));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
    CHECK(vm.run(*w.controller, 0x1001).outcome == Outcome::False && w.controller->thread.temps[2] == 5);
}

// Searches 0x05 and 0x2E-0x33 walk neighbor ids by species (person data 0xBA). A neighbor whose
// Sim is on the lot must pass the filters.
void setToNextWalksNeighborsBySpecies() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({setToNext(0x05, owner::kTemp, 0, 0, T, F)}));
    code.add(kObjectGroup, 0x1001, bhav({setToNext(0x2F, owner::kTemp, 0, 0, T, F)}));
    SmallWorld w;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {3, 8, 12, 20};
    auto neighbor = [&](std::int16_t id, std::uint32_t guid, std::int16_t species) {
        hood->neighbors[id].guid = guid;
        hood->neighbors[id].personData.assign(231, 0);
        hood->neighbors[id].personData[0xBA] = species;
    };
    neighbor(3, 0x0D000003, 0);
    neighbor(8, 0x51515151, 0);  // the person on the lot (object 5)
    neighbor(12, 0x0D00000C, 2);
    neighbor(20, 0x0D000014, 0);
    w.world.setNeighborhood(hood);
    Vm vm(code, {}, &w.world);
    auto next = [&](std::uint16_t tree, std::int16_t from) {
        w.controller->thread.temps[0] = from;
        const RunResult r = vm.run(*w.controller, tree);
        return r.outcome == Outcome::True ? w.controller->thread.temps[0] : std::int16_t{-1};
    };
    CHECK(next(0x1000, 0) == 3);
    CHECK(next(0x1000, 3) == 8);
    w.world.find(5)->data[0x38] = 0x01;  // now its Sim is skipped
    CHECK(next(0x1000, 3) == 20);
    CHECK(next(0x1000, 20) == -1 && w.controller->thread.temps[0] == 0);
    CHECK(next(0x1001, 0) == 12);
}

// Search 0x11: neighbors whose family (person data 0x3D) is temp 0, in id order.
void setToNextWalksNeighborsOfAFamily() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({setToNext(0x11, owner::kTemp, 1, 0, T, F)}));
    SmallWorld w;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {3, 8, 12};
    auto neighbor = [&](std::int16_t id, std::uint32_t guid, std::int16_t family) {
        hood->neighbors[id].guid = guid;
        hood->neighbors[id].personData.assign(231, 0);
        hood->neighbors[id].personData[0x3D] = family;
    };
    neighbor(3, 0x0D000003, 4);
    neighbor(8, 0x0D000008, 2);
    neighbor(12, 0x0D00000C, 4);
    w.world.setNeighborhood(hood);
    Vm vm(code, {}, &w.world);
    auto next = [&](std::int16_t from) {
        w.controller->thread.temps[0] = 4;
        w.controller->thread.temps[1] = from;
        const RunResult r = vm.run(*w.controller, 0x1000);
        return r.outcome == Outcome::True ? w.controller->thread.temps[1] : std::int16_t{-1};
    };
    CHECK(next(0) == 3);
    CHECK(next(3) == 12);
    CHECK(next(12) == -1 && w.controller->thread.temps[1] == 0);
}

// Search 0x07 walks neighbor ids for a Sim of the GUID's type, or for a template type (OBJD type
// 0x10) one cloned from it, passing over family-tree-only neighbors. An unknown GUID is false after
// one step, and running out leaves 0.
void setToNextFindsNeighborsOfAType() {
    constexpr std::uint32_t kTemplate = 0x2E17B9FC, kAlien = 0x0D000008, kPlain = 0x0D000003, kTreeOnly = 0x0D000005;
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(kTemplate, 0x10));
    code.addObjectType(kObjectGroup, typed(kPlain, ts2::sim::kPersonType));
    code.addObjectType(kObjectGroup, typed(kTreeOnly, 0x11));
    auto alien = typed(kAlien, ts2::sim::kPersonType);
    alien.fields[0x46] = static_cast<std::uint16_t>(kTemplate);
    alien.fields[0x47] = static_cast<std::uint16_t>(kTemplate >> 16);
    code.addObjectType(kObjectGroup, alien);
    code.add(kObjectGroup, 0x1000, bhav({setToNext(0x07, owner::kTemp, 1, kTemplate, T, F)}));
    code.add(kObjectGroup, 0x1001, bhav({setToNext(0x07, owner::kTemp, 1, kPlain, T, F)}));
    code.add(kObjectGroup, 0x1002, bhav({setToNext(0x07, owner::kTemp, 1, 0x12345678, T, F)}));
    SmallWorld w;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {3, 5, 8};
    hood->neighbors[3].guid = kPlain;
    hood->neighbors[5].guid = kTreeOnly;
    hood->neighbors[8].guid = kAlien;
    w.world.setNeighborhood(hood);
    Vm vm(code, {}, &w.world);
    auto run = [&](std::uint16_t tree, std::int16_t from) {
        w.controller->thread.temps[1] = from;
        return vm.run(*w.controller, tree).outcome;
    };
    CHECK(run(0x1000, 0) == Outcome::True && w.controller->thread.temps[1] == 8);
    CHECK(run(0x1001, 0) == Outcome::True && w.controller->thread.temps[1] == 3);
    CHECK(run(0x1001, 3) == Outcome::False && w.controller->thread.temps[1] == 0);
    CHECK(run(0x1002, 0) == Outcome::False && w.controller->thread.temps[1] == 3);
}

// Searches 0x15-0x17 and 0x1F walk the family ties of the neighbor in temp 0: siblings in the
// record's order, then false with 0. Parents: father, mother, then 0. Neighbors gone are skipped.
void setToNextWalksFamilyTies() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({setToNext(0x16, owner::kTemp, 1, 0, T, F)}));
    code.add(kObjectGroup, 0x1001, bhav({setToNext(0x15, owner::kTemp, 1, 0, T, F)}));
    code.add(kObjectGroup, 0x1002, bhav({setToNext(0x1F, owner::kTemp, 1, 0, T, F)}));
    SmallWorld w;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {3, 8, 12, 20};
    using ts2::famt::TieType;
    auto tie = [](TieType type, std::int16_t other) { return ts2::famt::Tie{static_cast<std::uint32_t>(type), other}; };
    hood->familyTies[3] = {tie(TieType::Sibling, 20), tie(TieType::Sibling, 99), tie(TieType::Sibling, 12), tie(TieType::Mother, 8)};
    w.world.setNeighborhood(hood);
    Vm vm(code, {}, &w.world);
    auto next = [&](std::uint16_t tree, std::int16_t from) {
        w.controller->thread.temps[0] = 3;
        w.controller->thread.temps[1] = from;
        const RunResult r = vm.run(*w.controller, tree);
        return r.outcome == Outcome::True ? w.controller->thread.temps[1] : std::int16_t{-1};
    };
    CHECK(next(0x1000, 0) == 20);
    CHECK(next(0x1000, 20) == 12);
    CHECK(next(0x1000, 12) == -1 && w.controller->thread.temps[1] == 0);
    // No father: from 0 straight to the mother, then 0.
    CHECK(next(0x1001, 0) == 8);
    CHECK(next(0x1001, 8) == -1 && w.controller->thread.temps[1] == 0);
    CHECK(next(0x1002, 0) == -1 && w.controller->thread.temps[1] == 0);
    w.controller->thread.temps[0] = 77;
    CHECK(vm.run(*w.controller, 0x1000).reason == "neighbor not found");
}

// Search 0x24: neighbors toward whom temp 0's relationship variable 1 has any bit of temp 1, by id.
void setToNextWalksRelationshipFlags() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({setToNext(0x24, owner::kTemp, 2, 0, T, F)}));
    SmallWorld w;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {1, 5, 9, 12};
    hood->relationships[{std::int16_t{1}, std::int16_t{5}}] = {0, 0x02};
    hood->relationships[{std::int16_t{1}, std::int16_t{9}}] = {0, 0x10};
    hood->relationships[{std::int16_t{12}, std::int16_t{1}}] = {0, 0x08};
    hood->relationships[{std::int16_t{1}, std::int16_t{12}}] = {0, 0x09};
    w.world.setNeighborhood(hood);
    Vm vm(code, {}, &w.world);
    auto next = [&](std::int16_t from) {
        w.controller->thread.temps[0] = 1;
        w.controller->thread.temps[1] = 0x18;
        w.controller->thread.temps[2] = from;
        const RunResult r = vm.run(*w.controller, 0x1000);
        return r.outcome == Outcome::True ? w.controller->thread.temps[2] : std::int16_t{-1};
    };
    CHECK(next(0) == 9);
    CHECK(next(9) == 12);
    CHECK(next(12) == -1 && w.controller->thread.temps[2] == 0);

    // A record toward someone not in the neighborhood is skipped, and a grown record hides the
    // saved one, whether it clears the bits or sets them.
    hood->relationships[{std::int16_t{1}, std::int16_t{7}}] = {0, 0x10};
    hood->neighborIds.erase(7);
    w.world.neighborRelationship(1, 9)[1] = 0;
    CHECK(next(0) == 12);
    w.world.neighborRelationship(1, 5)[1] = 0x08;
    CHECK(next(0) == 5);
    CHECK(next(5) == 12);
}

// The first object of a type, as scripts look it up by GUID, follows objects that go and
// definition fields that scripts write.
void firstObjectWithAGuidFollowsChanges() {
    SmallWorld w;
    const std::int16_t fridge = w.world.firstWithGuid(kFridgeGuid, false);
    CHECK(fridge != 0 && w.world.find(fridge)->definition.guid() == kFridgeGuid);
    CHECK(w.world.firstWithGuid(kFridgeGuid, true) == 0);
    CHECK(w.world.firstWithGuid(0x51515151, true) != 0);
    CHECK(w.world.firstWithGuid(0xDEADBEEF, false) == 0);

    w.world.remove(*w.world.find(fridge));
    const std::int16_t nextFridge = w.world.firstWithGuid(kFridgeGuid, false);
    CHECK(nextFridge > fridge);

    const std::int16_t chair = w.world.firstWithGuid(kChairGuid, false);
    CHECK(chair > fridge && chair < nextFridge);
    auto& fields = w.world.find(chair)->definition.fields;
    fields[ts2::objd::field::kGuid1] = static_cast<std::uint16_t>(kFridgeGuid);
    fields[ts2::objd::field::kGuid2] = static_cast<std::uint16_t>(kFridgeGuid >> 16);
    w.world.definitionWritten();
    CHECK(w.world.firstWithGuid(kFridgeGuid, false) == chair);
    CHECK(w.world.firstWithGuid(kChairGuid, false) == 0);
}

// Search 0x23: neighbors toward whom temp 0's relationship variable 0 is above temp 1, by id. A
// neighbor with no variables toward them doesn't count.
void setToNextWalksRelationshipsAbove() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({setToNext(0x23, owner::kTemp, 2, 0, T, F)}));
    SmallWorld w;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {1, 5, 9, 12};
    hood->relationships[{std::int16_t{1}, std::int16_t{5}}] = {-20};
    hood->relationships[{std::int16_t{1}, std::int16_t{9}}] = {};
    hood->relationships[{std::int16_t{1}, std::int16_t{12}}] = {30};
    w.world.setNeighborhood(hood);
    Vm vm(code, {}, &w.world);
    auto next = [&](std::int16_t from, std::int16_t above) {
        w.controller->thread.temps[0] = 1;
        w.controller->thread.temps[1] = above;
        w.controller->thread.temps[2] = from;
        const RunResult r = vm.run(*w.controller, 0x1000);
        return r.outcome == Outcome::True ? w.controller->thread.temps[2] : std::int16_t{-1};
    };
    CHECK(next(0, -999) == 5);
    CHECK(next(5, -999) == 12);
    CHECK(next(0, 0) == 12);
    CHECK(next(12, -999) == -1);
}

// Search 0x27: neighbors other than temp 0 toward whom its relationship variable 1 lacks bit 15,
// those with no variables included, by id. One whose Sim is on the lot must pass the filters.
void setToNextWalksUnlistedNeighbors() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({setToNext(0x27, owner::kTemp, 2, 0, T, F)}));
    SmallWorld w;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {1, 5, 8, 9, 12};
    hood->neighbors[8].guid = 0x51515151;  // the person on the lot (object 5)
    hood->relationships[{std::int16_t{1}, std::int16_t{5}}] = {0, static_cast<std::int16_t>(0x8010)};
    hood->relationships[{std::int16_t{1}, std::int16_t{8}}] = {0, 0x10};
    hood->relationships[{std::int16_t{12}, std::int16_t{1}}] = {0, static_cast<std::int16_t>(0x8000)};
    w.world.setNeighborhood(hood);
    Vm vm(code, {}, &w.world);
    auto next = [&](std::int16_t from) {
        w.controller->thread.temps[0] = 1;
        w.controller->thread.temps[2] = from;
        const RunResult r = vm.run(*w.controller, 0x1000);
        return r.outcome == Outcome::True ? w.controller->thread.temps[2] : std::int16_t{-1};
    };
    CHECK(next(0) == 8);
    CHECK(next(8) == 9);
    CHECK(next(9) == 12);
    CHECK(next(12) == -1 && w.controller->thread.temps[2] == 0);
    w.world.find(5)->data[0x38] = 0x01;  // now its Sim is skipped
    CHECK(next(0) == 9);
    w.controller->thread.temps[0] = 77;
    CHECK(vm.run(*w.controller, 0x1000).reason == "neighbor not found");
}

// Search 0x09: objects beside the object in a local, in the same room, at +x, +y, -x, -y.
void setToNextFindsAdjacentObjects() {
    using ts2::sim::Tile;
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kLocal, 0, op::kAssign, owner::kLiteral, 2, 1, E),
        [] {
            Instruction in = setToNext(0x09, owner::kTemp, 0, 0, T, F);
            in.operands[6] = 0;
            return in;
        }(),
    }, 0, 1));
    SmallWorld w;
    w.world.find(2)->tile = Tile{10, 10, 1};
    w.world.find(4)->tile = Tile{10, 11, 1};  // +y
    w.world.find(6)->tile = Tile{9, 10, 1};   // -x
    w.world.find(7)->tile = Tile{11, 10, 1};  // +x, but another room
    w.world.find(3)->tile = Tile{10, 9, 2};   // -y on another level
    w.world.find(7)->data[0x1D] = 5;
    Vm vm(code, {}, &w.world);
    auto next = [&](std::int16_t from) {
        w.controller->thread.temps[0] = from;
        const RunResult r = vm.run(*w.controller, 0x1000);
        return r.outcome == Outcome::True ? w.controller->thread.temps[0] : std::int16_t{-1};
    };
    CHECK(next(0) == 4);
    CHECK(next(4) == 6);
    CHECK(next(6) == -1 && w.controller->thread.temps[0] == 6);
}

// Search 0x22: the tiles all round the object in a local, then its own. Only the first object of a
// tile is looked at for the room, but once on a tile its other objects follow.
void setToNextGoesAllRoundAnObject() {
    using ts2::sim::Tile;
    MemoryCodeSource code;
    Instruction search = setToNext(0x22, owner::kTemp, 0, 0, T, F);
    search.operands[6] = 0;
    code.add(kObjectGroup, 0x1000, bhav({expr(owner::kLocal, 0, op::kAssign, owner::kTemp, 1, 1, E), search}, 0, 1));
    SmallWorld w;
    w.world.find(2)->tile = Tile{10, 10, 1};
    w.world.find(3)->tile = Tile{11, 11, 1};
    w.world.find(4)->tile = Tile{9, 9, 1};
    w.world.find(5)->tile = Tile{9, 9, 1};
    w.world.find(6)->tile = Tile{10, 9, 1};  // in another room
    w.world.find(7)->tile = Tile{10, 10, 1};
    w.world.find(6)->data[0x1D] = 5;
    w.controller->thread.temps[1] = 2;
    Vm vm(code, {}, &w.world);
    const auto next = [&](std::int16_t from) {
        w.controller->thread.temps[0] = from;
        return vm.run(*w.controller, 0x1000).outcome == Outcome::True ? w.controller->thread.temps[0] : std::int16_t{-1};
    };
    CHECK(next(0) == 3 && next(3) == 4 && next(4) == 5 && next(5) == 7);
    CHECK(next(7) == -1 && w.controller->thread.temps[0] == 7);
    w.controller->thread.temps[1] = 99;
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::Error);
}

void tileSearchesFollowTheTilesOrder() {
    using ts2::sim::Tile;
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({setToNext(0x08, owner::kTemp, 0, 0, T, F)}));
    int tree = 0x1001;
    for (const int type : {0x09, 0x22}) {
        Instruction search = setToNext(static_cast<std::uint8_t>(type), owner::kTemp, 0, 0, T, F);
        search.operands[6] = 0;
        code.add(kObjectGroup, static_cast<std::uint16_t>(tree++), bhav({expr(owner::kLocal, 0, op::kAssign, owner::kTemp, 1, 1, E), search}, 0, 1));
    }
    SmallWorld w;
    for (const std::int16_t id : {std::int16_t{4}, std::int16_t{6}, std::int16_t{3}}) {
        w.world.putOnTile(*w.world.find(id), Tile{11, 10, 1});
    }
    w.world.putOnTile(*w.world.find(2), Tile{10, 10, 1});
    w.controller->thread.temps[1] = 2;
    Vm vm(code, {}, &w.world);
    const auto next = [&](std::uint16_t search, std::int16_t from) {
        w.controller->thread.temps[0] = from;
        return vm.run(*w.controller, search).outcome == Outcome::True ? w.controller->thread.temps[0] : std::int16_t{-1};
    };
    CHECK(next(0x1000, 4) == 6 && next(0x1000, 6) == 3 && next(0x1000, 3) == 4);
    CHECK(next(0x1001, 0) == 3);
    CHECK(next(0x1002, 0) == 4 && next(0x1002, 4) == 6 && next(0x1002, 6) == 3 && next(0x1002, 3) == -1);
    w.world.putOnTile(*w.world.find(4), Tile{11, 10, 1});
    CHECK(next(0x1001, 0) == 4 && next(0x1002, 0) == 6);
    w.world.find(4)->definition.fields[0x4E] = 1;
    CHECK(next(0x1000, 4) == -1 && next(0x1000, 3) == 6 && next(0x1001, 0) == 3);
    w.world.find(3)->data[2] = 6;
    w.world.find(6)->slots = {3};
    CHECK(next(0x1001, 0) == 6 && next(0x1000, 6) == 3);
    w.world.putOnTile(*w.world.find(6), Tile{11, 10, 1});
    CHECK(next(0x1002, 0) == 6 && next(0x1002, 6) == 3 && next(0x1001, 0) == 6);
}

void tileSearchesGoThroughTheSlots() {
    using ts2::sim::Tile;
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({setToNext(0x08, owner::kTemp, 0, 0, T, F)}));
    Instruction round = setToNext(0x22, owner::kTemp, 0, 0, T, F);
    round.operands[6] = 0;
    code.add(kObjectGroup, 0x1001, bhav({expr(owner::kLocal, 0, op::kAssign, owner::kTemp, 1, 1, E), round}, 0, 1));
    ts2::sim::World world;
    auto& me = world.create(kObjectGroup, typed(kFridgeGuid));
    std::vector<std::int16_t> ids;
    for (int i = 0; i < 6; ++i) {
        auto& o = world.create(kObjectGroup, typed(kFridgeGuid));
        world.putOnTile(o, Tile{4, 4, 1});
        ids.push_back(o.id);
    }
    const auto hold = [&](std::int16_t holder, const std::vector<std::int16_t>& held) {
        world.find(holder)->slots = held;
        for (const std::int16_t id : held) {
            if (id != 0) {
                world.find(id)->data[2] = holder;
                world.find(id)->tile.reset();
            }
        }
    };
    const std::int16_t a = ids[0], a1 = ids[1], a2 = ids[2], b = ids[3], b1 = ids[4], c = ids[5];
    hold(a, {0, a2, a1});
    hold(b, {b1});
    hold(b1, {c});
    Vm vm(code, {}, &world);
    const auto next = [&](std::uint16_t search, std::int16_t from) {
        me.thread.temps[0] = from;
        return vm.run(me, search).outcome == Outcome::True ? me.thread.temps[0] : std::int16_t{-1};
    };
    const auto round8 = [&](const std::vector<std::int16_t>& order) {
        for (std::size_t i = 0; i < order.size(); ++i) {
            CHECK(next(0x1000, order[i]) == order[(i + 1) % order.size()]);
        }
    };
    round8({a, b, b1, c, a2, a1});
    me.thread.temps[1] = a;
    world.putOnTile(me, Tile{9, 9, 1});
    CHECK(next(0x1001, b) == b1 && next(0x1001, c) == a2 && next(0x1001, a1) == -1);
    CHECK(next(0x1001, 0) == b);

    world.find(a)->data[0x2A] = 0x2000;
    round8({b, b1, c});
    CHECK(next(0x1000, a1) == -1);
    world.find(b1)->definition.fields[0x4E] = 1;
    round8({b, b1, c});
    world.find(b)->definition.fields[0x4E] = 1;
    CHECK(next(0x1000, b) == -1 && next(0x1000, c) == -1);

    world.find(b)->definition.fields[0x4E] = 0;
    hold(c, {b1});
    world.find(b1)->tile = world.find(c)->tile = Tile{4, 4, 1};
    round8({b, b1, c});
}

// Search 0x1B: objects that use or make water or power.
void setToNextFindsWaterAndPowerUsers() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({setToNext(0x1B, owner::kTemp, 0, 0, T, F)}));
    SmallWorld w;
    w.world.find(3)->data[0x4C] = 1;
    w.world.find(6)->data[0x4D] = -5;
    Vm vm(code, {}, &w.world);
    const auto next = [&](std::int16_t from) {
        w.controller->thread.temps[0] = from;
        return vm.run(*w.controller, 0x1000).outcome == Outcome::True ? w.controller->thread.temps[0] : std::int16_t{-1};
    };
    CHECK(next(0) == 6 && next(6) == 3 && next(3) == -1);  // the newest object comes first
}

void setToNextFindsObjectsInView() {
    using ts2::sim::Tile;
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({setToNext(0x18, owner::kTemp, 1, 0, T, F)}));
    ts2::sim::World world;
    auto place = [&](ts2::sim::SimObject& o, int x, int y) {
        o.tile = Tile{static_cast<std::uint8_t>(x), static_cast<std::uint8_t>(y), 1};
        o.x = x * 65536 + 32768;
        o.y = y * 65536 + 32768;
        return o.id;
    };
    auto& me = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    place(me, 10, 10);
    me.data[1] = 2;  // facing +x
    const auto ahead = place(world.create(kObjectGroup, typed(kFridgeGuid)), 12, 10);
    place(world.create(kObjectGroup, typed(kFridgeGuid)), 8, 10);  // behind
    auto& otherRoom = world.create(kObjectGroup, typed(kFridgeGuid));
    place(otherRoom, 12, 10);
    otherRoom.data[0x1D] = 5;
    place(world.create(kObjectGroup, typed(kFridgeGuid)), 13, 10);  // past the wall
    const auto held = place(world.create(kObjectGroup, typed(kFridgeGuid)), 11, 10);
    me.slots = {held};
    place(world.create(kObjectGroup, typed(kChairGuid, 5)), 11, 10);  // object type 5
    const auto beside = place(world.create(kObjectGroup, typed(kFridgeGuid)), 10, 11);
    place(world.create(kObjectGroup, typed(kFridgeGuid)), 15, 10);  // too far
    auto& postLamp = world.create(kObjectGroup, typed(kFridgeGuid));
    place(postLamp, 12, 10);
    postLamp.data[0x2A] = 0x2000;  // on a fence post
    place(world.create(kObjectGroup, typed(kFridgeGuid)), 12, 12);  // the line touches a wall's end
    ts2::sim::WallTiles walls;
    walls.add(0, 13, 9, 13, 12);
    walls.add(0, 12, 12, 12, 13);
    world.setSightWalls(walls);
    Vm vm(code, {}, &world);
    auto next = [&](std::int16_t from) {
        me.thread.temps[0] = 4;
        me.thread.temps[1] = from;
        const RunResult r = vm.run(me, 0x1000);
        return r.outcome == Outcome::True ? me.thread.temps[1] : std::int16_t{-1};
    };
    CHECK(next(0) == ahead);
    CHECK(next(ahead) == beside);
    CHECK(next(beside) == -1 && me.thread.temps[1] == 0);

    // The list stays as it was made until the Sim's next tick, even for a new search.
    place(me, 10, 20);
    CHECK(next(0) == ahead);
    me.inViewStale = true;
    CHECK(next(0) == -1);
}

void setToNextCanTargetALocal() {
    MemoryCodeSource code;
    addSmallWorldTypes(code);
    code.add(kObjectGroup, 0x1000, bhav({
        setToNext(0x04, owner::kLocal, 1, kChairGuid, 1, F),
        expr(owner::kTemp, 0, op::kAssign, owner::kLocal, 1, T, E),
    }, 0, 2));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
    CHECK(w.controller->thread.temps[0] == 3);
    CHECK(w.controller->thread.stackObjectId == 0);
}

void verifySearchesCheckTheTargetWithoutMovingIt() {
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kStackObjectId, 0, op::kAssign, owner::kParam, 0, 1, E),
        setToNext(0x1A, owner::kStackObjectId, 0, 0, 2, F),
        setToNext(0x1E, owner::kStackObjectId, 0, 0, T, F),
    }, 1));
    SmallWorld w;
    Vm vm(code, {}, &w.world);
    const std::int16_t sim[] = {5};
    const std::int16_t fridge[] = {2};
    const std::int16_t missing[] = {42};
    CHECK(vm.run(*w.controller, 0x1000, sim).outcome == Outcome::True);
    CHECK(w.controller->thread.stackObjectId == 5);
    CHECK(vm.run(*w.controller, 0x1000, fridge).outcome == Outcome::False);
    CHECK(w.controller->thread.stackObjectId == 2);
    CHECK(vm.run(*w.controller, 0x1000, missing).outcome == Outcome::False);
    CHECK(w.controller->thread.stackObjectId == 42);
}

void setToNextWrapsAroundLikeHideAll() {
    MemoryCodeSource code;
    addSmallWorldTypes(code);
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kLocal, 0, op::kAssign, owner::kStackObjectId, 0, 1, E),
        expr(owner::kStackObjectAttribute, 0, op::kAdd, owner::kLiteral, 1, 2, E),
        setToNext(0x04, owner::kStackObjectId, 0, kFridgeGuid, 3, 2),
        expr(owner::kStackObjectId, 0, op::kEquals, owner::kLocal, 0, T, 1),
    }, 0, 1));
    SmallWorld w;
    w.controller->thread.stackObjectId = 4;
    Vm vm(code, {1000, 64}, &w.world);
    CHECK(vm.run(*w.controller, 0x1000).outcome == Outcome::True);
    CHECK(w.world.find(2)->attributes[0] == 1);
    CHECK(w.world.find(4)->attributes[0] == 1);
    CHECK(w.world.find(6)->attributes[0] == 1);
    CHECK(w.controller->thread.stackObjectId == 4);
}

// The general searches walk the game's object list, which the Smiths lot (N002_Lot10) saves with
// each door part before its lead: part 291 then lead 288, part 286 then lead 284. The tree loops
// like "College - Dorm Room - Is Sim X's?": find a door (category 26) in room 17, count it, go on
// from its lead. From lead 284 the walk is past part 286, so it ends instead of finding it again.
void setToNextWalksTheObjectListInItsSavedOrder() {
    constexpr std::int16_t kDoorCategory = 26, kRoom = 17;
    constexpr std::size_t kLeadField = 0x13, kRoomField = 0x1D, kCategoryField = 0x3B;
    MemoryCodeSource code;
    code.add(kObjectGroup, 0x1000, bhav({
        expr(owner::kStackObjectId, 0, op::kAssign, owner::kLiteral, 0, 1, E),
        expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, kDoorCategory, 2, E),
        setToNext(0x0C, owner::kStackObjectId, 0, 0, 3, T),
        expr(owner::kStackObjectData, kRoomField, op::kEquals, owner::kLiteral, kRoom, 4, 2),
        expr(owner::kTemp, 1, op::kAdd, owner::kLiteral, 1, 5, E),
        expr(owner::kStackObjectId, 0, op::kAssign, owner::kStackObjectData, kLeadField, 1, E),
    }));
    ts2::sim::World world;
    ts2::sim::SimObject& controller = world.restore(1, kObjectGroup, typed(0x0BADF00D));
    const auto door = [&](std::int16_t id, std::int16_t lead, std::int16_t room) {
        ts2::sim::SimObject& o = world.restore(id, kObjectGroup, typed(0x6C77520E));
        o.data[kLeadField] = lead;
        o.data[kRoomField] = room;
        o.data[kCategoryField] = kDoorCategory;
    };
    door(284, 284, 22);
    door(286, 284, kRoom);
    door(288, 288, 22);
    door(291, 288, 13);
    world.orderList({1, 291, 288, 286, 284, 999});
    CHECK((world.listOrder() == std::vector<std::int16_t>{1, 291, 288, 286, 284}));
    Vm vm(code, {}, &world);
    CHECK(vm.run(controller, 0x1000).outcome == Outcome::True);
    CHECK(controller.thread.temps[1] == 1);

    // A new object joins the front of the list and a purged one leaves it.
    ts2::sim::SimObject& made = world.create(kObjectGroup, typed(0x0BADF00D));
    CHECK(world.listOrder().front() == made.id);
    world.remove(*world.find(288));
    world.purge();
    CHECK((world.listOrder() == std::vector<std::int16_t>{made.id, 1, 291, 286, 284}));
}

// The person searches walk the game's list of Sims, in the order the lot saved them, and not by id.
// A target that isn't a Sim finds nothing, so "CT - Idle Greet", which goes on from the idle
// object after each Sim it greets, ends instead of finding the first Sim again.
void personSearchesWalkTheSimListInItsSavedOrder() {
    MemoryCodeSource code;
    addSmallWorldTypes(code);
    code.add(kObjectGroup, 0x1000, bhav({
        setToNext(0x01, owner::kStackObjectId, 0, 0, 1, F),
        expr(owner::kStackObjectId, 0, op::kEquals, owner::kParam, 0, T, F),
    }, 1));
    SmallWorld w;
    w.world.orderList({7, 5});
    Vm vm(code, {}, &w.world);
    const std::int16_t want7[] = {7};
    const std::int16_t want5[] = {5};
    w.controller->thread.stackObjectId = 0;
    CHECK(vm.run(*w.controller, 0x1000, want7).outcome == Outcome::True);
    CHECK(vm.run(*w.controller, 0x1000, want5).outcome == Outcome::True);
    CHECK(vm.run(*w.controller, 0x1000, want5).outcome == Outcome::False);
    CHECK(w.controller->thread.stackObjectId == 0);

    w.controller->thread.stackObjectId = 2;
    CHECK(vm.run(*w.controller, 0x1000, want5).outcome == Outcome::False);
    CHECK(w.controller->thread.stackObjectId == 0);
}

} // namespace

std::vector<Test> vmSetToNextTests() {
    return {
        {"Set to Next visits every object of a type", setToNextVisitsEveryObjectOfAType},
        {"Set to Next separates people from objects", setToNextSeparatesPeopleFromObjects},
        {"Set to Next skips flagged objects unless asked", setToNextSkipsFlaggedObjectsUnlessAsked},
        {"Set to Next can require a data field value", setToNextCanRequireADataFieldValue},
        {"person searches filter by species", personSearchesFilterBySpecies},
        {"Set to Next finds objects by category in param 0", setToNextFindsObjectsByCategoryInParam0},
        {"Set to Next walks neighbors of a family", setToNextWalksNeighborsOfAFamily},
        {"Set to Next finds neighbors of a type", setToNextFindsNeighborsOfAType},
        {"Set to Next finds objects by category", setToNextFindsObjectsByCategory},
        {"tile searches go through the slots", tileSearchesGoThroughTheSlots},
        {"Set to Next walks the object list in its saved order", setToNextWalksTheObjectListInItsSavedOrder},
        {"Person searches walk the Sim list in its saved order", personSearchesWalkTheSimListInItsSavedOrder},
        {"Set to Next finds objects in a room", setToNextFindsObjectsInARoom},
        {"Set to Next finds hauntable objects", setToNextFindsHauntableObjects},
        {"Set to Next finds objects by want category", setToNextFindsObjectsByWantCategory},
        {"bought objects leave a Come And See", boughtObjectsLeaveAComeAndSee},
        {"Set to Next finds the owners of an object", setToNextFindsOwnersOfAnObject},
        {"Set to Next walks a type in its own order", setToNextWalksATypeInItsOwnOrder},
        {"Set to Next finds vehicles", setToNextFindsVehicles},
        {"Set to Next finds objects on the same tile", setToNextFindsObjectsOnTheSameTile},
        {"Set to Next walks multi-tile parts", setToNextWalksMultiTileParts},
        {"Set to Next finds an object type from temps", setToNextObjectOfTypeInTemps},
        {"Set to Next walks neighbors by species", setToNextWalksNeighborsBySpecies},
        {"Set to Next walks family ties", setToNextWalksFamilyTies},
        {"Set to Next walks relationship flags", setToNextWalksRelationshipFlags},
        {"the first object with a GUID follows changes", firstObjectWithAGuidFollowsChanges},
        {"Set to Next walks relationships above a value", setToNextWalksRelationshipsAbove},
        {"Set to Next walks neighbors the panel wouldn't list", setToNextWalksUnlistedNeighbors},
        {"Set to Next finds adjacent objects", setToNextFindsAdjacentObjects},
        {"Set to Next goes all round an object", setToNextGoesAllRoundAnObject},
        {"tile searches follow the tile's order", tileSearchesFollowTheTilesOrder},
        {"Set to Next finds water and power users", setToNextFindsWaterAndPowerUsers},
        {"Set to Next finds objects in a Sim's view", setToNextFindsObjectsInView},
        {"Set to Next can target a local", setToNextCanTargetALocal},
        {"verify searches check the target without moving it", verifySearchesCheckTheTargetWithoutMovingIt},
        {"Set to Next wraps around like 'Hide all'", setToNextWrapsAroundLikeHideAll},
    };
}
