#include "sim/vm_execution.hpp"

#include "sim/room_access.hpp"

#include <array>
#include <limits>
#include <tuple>
#include <utility>

namespace ts2::sim::vm_detail {

// Find Location For. Operands:
//   byte 0     mode: 0 the reference's room, then any room, 1 out of its slot and the world and true
//              (a Sim boarding the school bus, more for multi-tile objects and Sims not known yet),
//              2 only the room, 3 the line the reference faces, in its room, 4 the same turned a
//              quarter, 7 by the reference's routing slot, 8 by a global slot (bytes 10-11), 5 and 6
//              by the reference's routing slot numbered in the param (5) or local (6) bytes 10-11
//              name. Other modes are not kept yet
//   byte 1     local holding the reference object (flag 0x01)
//   byte 2     flags: 0x01 reference from the local, 0x02 don't prefer empty tiles, 0x04 only
//              tiles the player can edit (modes 5 to 8 don't check it yet), 0x08 both objects from
//              bytes 4-9 (else the stack object is placed by me), 0x10 "on level ground" (see below),
//              0x20 with a tile clear of other objects all round, 0x40 start in front of the reference
//              object, 0x80 only tiles no wall hides from it
//   byte 3     facings not allowed, relative to the reference object's (bit 0 the same, ...)
//   bytes 4-6  the object to place (owner, data)
//   bytes 7-9  the reference object
bool Execution::findLocationFor(const bhav::Instruction& in, Frame& f) {
    constexpr std::uint8_t kReferenceInLocal = 0x01, kDontPreferEmpty = 0x02, kEditableOnly = 0x04, kObjectsInOperands = 0x08, kLevelGround = 0x10,
                           kEmptyBorder = 0x20, kInFrontOfReference = 0x40, kLineOfSight = 0x80;
    const auto& o = in.operands;
    const bool inOperands = (o[2] & kObjectsInOperands) != 0;
    const std::int16_t placedId = inOperands ? read(o[4], static_cast<std::uint16_t>(o[5] | o[6] << 8), f) : stackObject();
    SimObject* placed = world().findIncludingRemoved(placedId);
    if (placed == nullptr) {
        throw Stop{Outcome::Error, "no object to place", std::to_string(placedId)};
    }
    const bool bySlot = o[0] >= 5 && o[0] <= 8;
    const bool onLine = o[0] == 3 || o[0] == 4;
    const SimObject* ref = &me();
    if (inOperands || (o[2] & kReferenceInLocal)) {
        std::int16_t refId = 0;
        if (inOperands) {
            refId = read(o[7], static_cast<std::uint16_t>(o[8] | o[9] << 8), f);
        } else if (o[1] < f.locals.size()) {
            refId = f.locals[o[1]];
        } else {
            throw Stop{Outcome::Error, "local index out of range", std::to_string(o[1])};
        }
        ref = world().findIncludingRemoved(refId);
        if (ref == nullptr) {
            throw Stop{Outcome::Error, "no reference object to place by", std::to_string(refId)};
        }
    }
    // An object already going stays where it is.
    if (placed->removed || placed->removing || placed->deleting) {
        return false;
    }
    if (o[0] == 1) {
        leaveSpot(*placed, true);
        takeOutOfWorld(*placed);
        return true;
    }
    if (bySlot) {
        const auto number = static_cast<std::int16_t>(o[10] | o[11] << 8);
        const std::int16_t index = o[0] == 5 ? slotAt(f.params, number, "param")
                                   : o[0] == 6 ? slotAt(f.locals, number, "local")
                                               : number;
        return placeBySlot(o, index, *placed, *ref);
    }
    LocationSearch search;
    search.startX = ref->x;
    search.startY = ref->y;
    search.level = ref->level;
    search.referenceFacing = ref->data[kDirectionField];
    search.allowedFacings = static_cast<std::uint8_t>(~o[3]);
    search.preferEmpty = (o[2] & kDontPreferEmpty) == 0;
    search.emptyBorder = (o[2] & kEmptyBorder) != 0;
    search.lineOfSight = (o[2] & kLineOfSight) != 0;
    search.editableOnly = (o[2] & kEditableOnly) != 0;
    if (onLine) {
        // Along the line the reference faces (mode 4: turned a quarter), in its room only. Flag 0x40
        // plays no part here.
        search.lineDirection = (ref->data[kDirectionField] + (o[0] == 4 ? 2 : 0)) & 7;
    } else if (o[2] & kInFrontOfReference) {
        search.startDirection = ref->data[kDirectionField] & 7;
    }
    return placeFound(*placed, search, (o[2] & kLevelGround) != 0, o[0] != 2 && !onLine);
}

bool Execution::placeNear(SimObject& placed, const SimObject& near) {
    LocationSearch search;
    search.startX = near.x;
    search.startY = near.y;
    search.level = near.level;
    search.referenceFacing = near.data[kDirectionField];
    search.emptyBorder = true;
    search.lineOfSight = true;
    return placeFound(placed, search, true, false);
}

bool Execution::placeFound(SimObject& placed, const LocationSearch& wanted, bool levelGround, bool leaveRoom) {
    LocationSearch search = wanted;
    // "On level ground" clears bit 0x100 of the placed object's placement flags (data 0x2A) for the
    // search. The game puts it back when no place is found and leaves it cleared when one is.
    constexpr std::size_t kPlacementFlagsField = 0x2A;
    constexpr std::int16_t kLevelGroundBit = 0x100;
    const std::int16_t placementFlags = placed.data[kPlacementFlagsField];
    if (levelGround) {
        placed.data[kPlacementFlagsField] = static_cast<std::int16_t>(placementFlags & ~kLevelGroundBit);
    }
    std::optional<FoundLocation> found = findLocation(world(), placed, search, rng_);
    if (!found && leaveRoom) {
        search.sameRoom = false;
        found = findLocation(world(), placed, search, rng_);
    }
    if (!found) {
        placed.data[kPlacementFlagsField] = placementFlags;
        return false;
    }
    // The game puts the object at the spot, then turns it, each running its Placement.
    putAtSpot(placed, SnapTarget{found->x, found->y, search.level, std::nullopt});
    turnTo(placed, found->facing.value_or(placed.data[kDirectionField]));
    return true;
}

std::vector<std::optional<ModelBone>> Execution::slotJoints(const SimObject& owner, const slot::Entry& entry, std::uint32_t group) {
    return sim::slotJoints(world(), code_, owner, entry, group);
}

// It counts whether or not the slot has the face flag, which only Snap asks for.
std::optional<int> Execution::jointFacing(const SimObject& owner, const slot::Entry& entry,
                                      const std::vector<std::optional<ModelBone>>& joints, float x, float y, float radius) {
    for (const auto& joint : joints) {
        const auto target = joint ? routingSlotTarget(owner, entry, joint, radius) : std::nullopt;
        if (target && std::fabs(static_cast<float>(target->x) / 65536.0f - x) < 1e-3f &&
            std::fabs(static_cast<float>(target->y) / 65536.0f - y) < 1e-3f) {
            return boneSlotFacing(owner, *joint);
        }
    }
    return std::nullopt;
}

// The slot's spots by the reference, best first: the first with a facing the object may take and
// that passes the placement test wins, so a Sim standing on the spot refuses it.
bool Execution::placeBySlot(const std::array<std::uint8_t, 16>& o, std::int16_t index, SimObject& placed, const SimObject& ref) {
    constexpr std::uint32_t kSlotKindBits = (1u << 21) | (1u << 25);
    const std::vector<slot::Entry>* slots = &code_.globalSlots();
    std::uint32_t group = kGlobalGroup;
    if (o[0] != 8) {
        const ObjectType* type = code_.objectType(ref.definition.guid());
        slots = type != nullptr ? &type->routingSlots : nullptr;
        group = type != nullptr ? type->group : 0;
    }
    if (slots == nullptr || index < 0 || static_cast<std::size_t>(index) >= slots->size()) {
        throw Stop{Outcome::Error, "invalid routing slot specified", std::to_string(index)};
    }
    const slot::Entry& entry = (*slots)[static_cast<std::size_t>(index)];
    if ((entry.routingFlags & kSlotKindBits) == kSlotKindBits) {
        throw Stop{Outcome::Unsupported, "Find Location For slot kind not implemented", hex(entry.routingFlags, 8)};
    }
    if (!world().placementSpots()) {
        throw Stop{Outcome::Unsupported, "placing by a slot needs the lot's route grid", ""};
    }
    const bool diagonalsAllowed = placed.definition.field(kNoDiagonalFacingField) == 0 && placed.data[kFacingRuleField] < 2;
    const auto mayFace = [&](int facing) { return diagonalsAllowed || (facing & 1) == 0; };
    const auto allowedTurns = static_cast<std::uint8_t>(~o[3]);
    const auto joints = slotJoints(ref, entry, group);
    for (const auto& [x, y] : world().placementSpots()(placed, ref, entry, joints)) {
        std::optional<int> facing = isBoneSlot(entry) ? jointFacing(ref, entry, joints, x, y, routingRadius(placed)) : slotGoalFacing(ref, entry, x, y);
        if (facing && !mayFace(*facing)) {
            continue;
        }
        if (!facing) {
            const int first = static_cast<int>((static_cast<std::uint64_t>(static_cast<std::uint32_t>(rng_())) * 8) >> 32);
            for (int i = 0; i < 8 && !facing; ++i) {
                const int turn = (first + i) & 7, dir = (turn + ref.data[kDirectionField]) & 7;
                if (((allowedTurns >> turn) & 1) != 0 && mayFace(dir)) {
                    facing = dir;
                }
            }
            if (!facing) {
                continue;
            }
        }
        const auto gx = static_cast<std::int32_t>(std::lround(x * 65536.0f)), gy = static_cast<std::int32_t>(std::lround(y * 65536.0f));
        if (placementCode(world(), placed, SnapTarget{gx, gy, ref.level, static_cast<std::int16_t>(*facing)}, true)) {
            continue;
        }
        putAtSpot(placed, SnapTarget{gx, gy, ref.level, std::nullopt});
        turnTo(placed, static_cast<std::int16_t>(*facing));
        return true;
    }
    return false;
}

namespace {

// One whole tile from (x, y) in direction `direction` (0-7, taken modulo 8): 0 is towards lower y, 2
// towards higher x, and the odd ones step both ways.
std::pair<std::int32_t, std::int32_t> oneTileToward(std::int32_t x, std::int32_t y, std::int16_t direction) {
    constexpr std::int32_t kTile = 65536;
    static constexpr std::array<std::pair<int, int>, 8> kSteps{{{0, -1}, {1, -1}, {1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}}};
    const auto [dx, dy] = kSteps[static_cast<std::size_t>(direction & 7)];
    return {x + dx * kTile, y + dy * kTile};
}

} // namespace

// Snap: moves me to a spot the stack object gives and is true. Operands:
//   bytes 0-1    the slot number, or (mode 0) the param holding it
//   bytes 2-3    mode: 0 slot number in a param, 1 into the stack object's slot 0, 2 one tile in
//                front of the stack object, 3 slot number (from temp 0 with byte 4 bit 3), 4 a
//                global slot numbered the same way
//   byte 4       0x02 ask a Sim in the way to move, 0x08 slot number in temp 0, 0x10 test only
//   bytes 10-11  1: check as if I stood at the stack object's routing slot in temp 1
// Modes 1 and 2 keep my facing and make the room and wall checks. A routing slot whose container
// field (routingInt) is 0 or more puts me into that container slot of the stack object instead of at
// the slot's spot. Going into a container slot is tested by the container-slot test in place of the
// placement test. False when a check refuses, my object data 0x34 saying why (2 not the same room, 4
// off the lot as a car at the lot's edge, 10 a wall in the way or too close (see snapRefusal), 14 something in
// the way, 1 a Sim in the way was asked to move, a container-slot code plus 2). Moving takes me out
// of my container (data 2).
bool Execution::snap(const bhav::Instruction& in, Frame& f) {
    constexpr std::uint8_t kAskToMove = 0x02, kSlotInTemp0 = 0x08, kTestOnly = 0x10;
    constexpr std::int16_t kInto = 1, kInFront = 2;
    const auto& o = in.operands;
    const auto number = static_cast<std::int16_t>(o[0] | o[1] << 8);
    const auto mode = static_cast<std::int16_t>(o[2] | o[3] << 8);
    SimObject& self = me();
    self.data[kPrimitiveResultField] = 0;
    SimObject* owner = world().find(stackObject());
    if (owner == nullptr) {
        throw Stop{Outcome::Error, "stack object does not exist", std::to_string(stackObject())};
    }
    // Bytes 10-11 == 1: the checks are made as if I came from the stack object's routing slot in
    // temp 1, not from where I stand.
    const bool fromSlot = (o[10] | o[11] << 8) == 1;
    const ObjectType* type = code_.objectType(owner->definition.guid());
    // A slot at a bone needs the objects' models, which a run without a lot's scene doesn't load.
    const auto needModels = [&](const slot::Entry& e, std::int16_t index) {
        if (isBoneSlot(e) && !world().modelBones()) {
            throw Stop{Outcome::Unsupported, "Snap at a bone needs the objects' models", std::to_string(index)};
        }
    };
    std::optional<SnapTarget> target;
    SimObject* container = nullptr;  // with a container I go into its slot `containerSlot`
    std::int16_t containerSlot = 0;
    if (mode == kInto || mode == kInFront) {
        target = SnapTarget{owner->x, owner->y, owner->level, self.data[kDirectionField]};
        if (mode == kInFront) {
            std::tie(target->x, target->y) = oneTileToward(owner->x, owner->y, owner->data[kDirectionField]);
        } else {
            container = owner;
        }
    } else {
        std::int16_t slot = number;
        if (mode == 0) {
            slot = slotAt(f.params, number, "param");
        } else if (mode == 3 || mode == 4) {
            slot = (o[4] & kSlotInTemp0) ? thread_.temps[0] : number;
        } else {
            throw Stop{Outcome::Error, "invalid snapping mode", std::to_string(mode)};
        }
        const std::vector<slot::Entry>* slots = mode == 4 ? &code_.globalSlots() : type != nullptr ? &type->routingSlots : nullptr;
        if (slots == nullptr || slot < 0 || static_cast<std::size_t>(slot) >= slots->size()) {
            throw Stop{Outcome::Error, "slot number out of range", std::to_string(slot)};
        }
        const slot::Entry& entry = (*slots)[static_cast<std::size_t>(slot)];
        needModels(entry, slot);
        target = routingSlotTarget(*owner, entry, isBoneSlot(entry) ? slotBone(*owner, mode == 4 ? nullptr : type, entry) : std::nullopt,
                                   routingRadius(self));
        if (!target) {
            throw Stop{Outcome::Unsupported, "Snap slot's bone not found", std::to_string(slot)};
        }
        if (entry.routingInt >= 0) {
            if (static_cast<std::size_t>(entry.routingInt) >= owner->slots.size() || entry.routingInt > std::numeric_limits<std::int16_t>::max()) {
                throw Stop{Outcome::Error, "container slot out of range", std::to_string(entry.routingInt)};
            }
            container = owner;
            containerSlot = static_cast<std::int16_t>(entry.routingInt);
            target->x = owner->x;
            target->y = owner->y;
            target->level = owner->level;
        }
    }
    std::optional<SimObject> fromSpot;  // me as if at that slot (only its place is read)
    if (fromSlot) {
        const std::int16_t index = thread_.temps[1];
        if (type == nullptr || index < 0 || static_cast<std::size_t>(index) >= type->routingSlots.size()) {
            throw Stop{Outcome::Error, "slot number out of range", std::to_string(index)};
        }
        const slot::Entry& fromEntry = type->routingSlots[static_cast<std::size_t>(index)];
        needModels(fromEntry, index);
        const auto spot = routingSlotTarget(*owner, fromEntry, isBoneSlot(fromEntry) ? slotBone(*owner, type, fromEntry) : std::nullopt,
                                            routingRadius(self));
        if (!spot) {
            throw Stop{Outcome::Unsupported, "Snap slot's bone not found", std::to_string(index)};
        }
        fromSpot = self;
        fromSpot->x = spot->x;
        fromSpot->y = spot->y;
    }
    const SnapRefusal refusal = snapRefusal(world(), fromSpot ? *fromSpot : self, *target);
    // A placement code is told as the code plus 2, a different room as 2 itself.
    constexpr std::int16_t kOffLotResult = 2 + 2, kWallResult = 8 + 2;
    if (refusal == SnapRefusal::OffLot) {
        self.data[kPrimitiveResultField] = kOffLotResult;
    }
    if (refusal == SnapRefusal::NearWall || refusal == SnapRefusal::WallInTheWay) {
        self.data[kPrimitiveResultField] = kWallResult;
    }
    if (refusal == SnapRefusal::NotSameRoom) {
        self.data[kPrimitiveResultField] = 2;
    }
    if (refusal != SnapRefusal::None) {
        return false;
    }
    if (container != nullptr) {
        // The container's OBJf entry 0x34 may have set my data 0x34 already, which is then kept.
        if (const auto code = slotRefusal(self, *container, containerSlot, false)) {
            if (self.data[kPrimitiveResultField] == 0) {
                self.data[kPrimitiveResultField] = static_cast<std::int16_t>(*code + 2);
            }
            return false;
        }
    } else {
        if (const auto code = placementCode(world(), self, *target)) {
            self.data[kPrimitiveResultField] = static_cast<std::int16_t>(*code + 2);
            return false;
        }
        if (self.isPerson() && snapBlocked(self, *target, (o[4] & kAskToMove) != 0)) {
            return false;
        }
    }
    if ((o[4] & kTestOnly) != 0) {
        return true;
    }
    const std::int16_t facing = target->facing.value_or(self.data[kDirectionField]);
    // Into a container slot, then turned to the facing, as the game turns it after the slot's own.
    if (container != nullptr) {
        if (self.isPerson()) {
            leaveContainer(self);
            putInSlot(self, *container, containerSlot);
        } else {
            putIntoSlot(self, *container, containerSlot);
        }
        self.data[kDirectionField] = facing;
        self.heading.reset();
        world().markFootprintChanged(self.id);
        return true;
    }
    // An object is put at the spot and then turned, as Find Location For does (see putAtSpot). A Sim's
    // own moves are not known yet, and Sims have no Placement or Pickup to run.
    if (self.isPerson()) {
        leaveContainer(self);
        snapTo(world(), self, *target);
    } else {
        SnapTarget at = *target;
        at.facing.reset();
        putAtSpot(self, at);
        turnTo(self, facing);
    }
    return true;
}

std::optional<std::int16_t> Execution::slotRefusal(const SimObject& object, SimObject& container, std::int16_t slot, bool firstOnly) {
    const ObjectType* containerType = code_.objectType(container.definition.guid());
    const std::optional<std::int16_t> code = containerSlotRefusal(world(), containerType, object, container, slot);
    const bool missing = slot < 0 || static_cast<std::size_t>(slot) >= container.slots.size();
    if (missing || (code && firstOnly)) {
        return code;
    }
    const auto tested = containerSlotTestRefusal(container, containerType, object, slot);
    return code ? code : tested;
}

// Runs the container's OBJf entry 0x34 as the container, on its own temps, with `object` as its
// stack object and the slot as its first param. Returning true refuses the object, and the refusal's
// code is then the container's temp 0 as the tree left it. None when it takes the object.
std::optional<std::int16_t> Execution::containerSlotTestRefusal(SimObject& container, const ObjectType* containerType, const SimObject& object,
                                                                std::int16_t slot) {
    constexpr std::uint16_t kSlotTest = 0x34;  // OBJf entry
    const auto* functions = containerType != nullptr ? code_.objectFunctions(*containerType) : nullptr;
    if (functions == nullptr || kSlotTest >= functions->size() || (*functions)[kSlotTest].action == 0) {
        return std::nullopt;
    }
    const std::int16_t args[] = {slot, 0, 0, 0};
    const RunResult r = runOnObject(container, containerType->group, (*functions)[kSlotTest].action, object.id, args);
    if (r.outcome == Outcome::Unsupported) {
        throw Stop{r.outcome, r.reason, r.detail};
    }
    if (r.outcome != Outcome::True) {
        return std::nullopt;
    }
    return container.thread.temps[0];
}

// My data 0x34 is then the code plus 2, or 1 when a Sim in the way was asked to move.
bool Execution::snapBlocked(SimObject& self, const SnapTarget& target, bool ask) {
    constexpr std::int16_t kAskedResult = 1;
    const auto& blocker = world().snapBlocker();
    const std::int16_t facing = target.facing.value_or(self.data[kDirectionField]);
    const World::SnapRefused refused =
        blocker ? blocker(self, target.x / 65536.0f, target.y / 65536.0f, target.level, facing) : World::SnapRefused{};
    if (refused.code == 0) {
        return false;
    }
    self.data[kPrimitiveResultField] = static_cast<std::int16_t>(refused.code + 2);
    SimObject* other = refused.blocker != 0 ? world().find(refused.blocker) : nullptr;
    const std::int16_t priority = std::max<std::int16_t>(self.running ? self.running->priority : 0, 1);
    if (ask && other != nullptr && other->isPerson() && moveAwayFromHere(*other, self, priority)) {
        self.data[kPrimitiveResultField] = kAskedResult;
    }
    return true;
}

// Takes an object out of what it is in: out of the container's slot when it holds one there, else
// only its container (data 2) cleared, as a seat sets nothing more.
void Execution::leaveContainer(SimObject& object) {
    constexpr std::size_t kContainerField = 2, kSlotField = 3;
    if (object.data[kContainerField] <= 0) {
        return;
    }
    const SimObject* container = world().find(object.data[kContainerField]);
    const auto slot = static_cast<std::size_t>(object.data[kSlotField]);
    if (container != nullptr && slot < container->slots.size() && container->slots[slot] == object.id) {
        takeOutOfSlot(object);
    } else {
        object.data[kContainerField] = 0;
    }
}

// The bone a slot sits at, found in the object's model: the first of the slot's bone names (see
// slotBoneNames), from `type` or for none from the global group.
std::optional<ModelBone> Execution::slotBone(const SimObject& object, const ObjectType* type, const slot::Entry& entry) {
    constexpr std::uint16_t kBoneNamesTable = 0x90;
    const auto names = type != nullptr ? slotBoneNames(code_, *type, entry.bone)
                       : entry.bone >= 0 ? code_.dataName(kGlobalGroup, kBoneNamesTable, static_cast<std::size_t>(entry.bone))
                                         : std::nullopt;
    if (!names || !world().modelBones()) {
        return std::nullopt;
    }
    return modelJoint(object, slotJointNames(*names).front());
}

std::optional<ModelBone> Execution::modelJoint(const SimObject& object, const std::string& name) {
    return sim::modelJoint(world(), object, name);
}

// Snap Into: puts an object into a container's slot (a Sim's hand, a counter's top). Operands:
//   byte 0, 1-2  the object (owner, data)
//   byte 3, 4-5  the container (owner, data)
//   byte 6       the slot, or with flag bit 0 my temp 0
//   byte 11      flags: bit 0 see above, bit 1 only test, bit 2 reset the object's pose (see
//                resetObjectPose)
// The object leaves its old slot and tiles and takes the container's place, level and facing, data
// 2 and 3 naming container and slot. False when it can't, my data 0x34 saying why (code + 2): 0x11
// multi-tile, 0x0E no such slot, 0x0C slot taken or the object holds the container, 0x0F container
// data 0x1C below object data 0x1B, 0x25 not for things of the object's height, else what the
// container's own test (OBJf entry 0x34) left in its temp 0.
bool Execution::snapInto(const bhav::Instruction& in, Frame& f) {
    constexpr std::size_t kSnapResultField = 0x34, kSnapOtherField = 0x36;
    const auto& o = in.operands;
    const std::uint8_t flags = o[11];
    me().data[kSnapResultField] = 0;
    me().data[kSnapOtherField] = 0;
    const std::int16_t objectId = read(o[0], static_cast<std::uint16_t>(o[1] | o[2] << 8), f);
    const std::int16_t containerId = read(o[3], static_cast<std::uint16_t>(o[4] | o[5] << 8), f);
    SimObject* object = world().find(objectId);
    SimObject* container = world().find(containerId);
    if (object == nullptr || container == nullptr || object->removed || container->removed) {
        throw Stop{Outcome::Error, "could not find object reference", std::to_string(object == nullptr ? objectId : containerId)};
    }
    const std::int16_t slot = (flags & 0x01) ? thread_.temps[0] : static_cast<std::int16_t>(o[6]);
    if (const auto code = slotRefusal(*object, *container, slot, false)) {
        me().data[kSnapResultField] = static_cast<std::int16_t>(*code + 2);
        return false;
    }
    if (flags & 0x02) {
        return true;
    }
    putIntoSlot(*object, *container, slot);
    constexpr std::uint8_t kResetPose = 0x04;
    if (flags & kResetPose) {
        resetObjectPose(*object);
    }
    return true;
}

// As the game takes an object out of the world, it also clears object data 0x08 bit 0x100, a seat
// facing its tile (see updateSeatFacing). Off the lot the object is in no room (object data 0x1D -1),
// as saved out-of-world objects are. At Work waits for that room before it marks a Sim as at work. The
// use count (object data 0x3E) stays: a book put away waits for it to fall to 0, when the Sim reading
// it has finished, before it deletes itself.
void Execution::takeOutOfWorld(SimObject& object) {
    takeOutOfSlot(object);
    object.data[8] &= static_cast<std::int16_t>(~0x100);
    object.data[0x1D] = -1;
    object.x = kOffLot;
    object.y = kOffLot;
    object.tile.reset();
    world().markFootprintChanged(object.id);
    // What it holds leaves the world with it, out of every room, as the game saves what a Sim off the
    // lot wears. An apartment's clean-out would otherwise delete the ring of a Sim it moved away.
    world().updateRoom(object);
}

// Takes an object out of the slot it is in, if any.
void Execution::takeOutOfSlot(SimObject& object) {
    sim::takeOutOfSlot(world(), object);
}

// An object function runs at once as the object, on a thread of its own. A tree that waits or fails
// doesn't count, as for the hand's runs.
void Execution::runObjectFunction(SimObject& object, std::uint16_t entry, std::int16_t stackObject, std::span<const std::int16_t> args) {
    const ObjectType* type = code_.objectType(object.definition.guid());
    const auto* functions = type != nullptr ? code_.objectFunctions(*type) : nullptr;
    if (functions == nullptr || entry >= functions->size() || (*functions)[entry].action == 0) {
        return;
    }
    const RunResult r = runNow(object, type->group, (*functions)[entry].action, stackObject, args);
    if (r.outcome == Outcome::Unsupported) {
        throw Stop{r.outcome, r.reason, r.detail};
    }
}

// Placement (OBJf 9), then Room Changed (OBJf 7) with the object as its stack object and the two
// rooms as its params when the rooms its portals join changed (see portalRoomsChanged).
void Execution::runPlacement(SimObject& object) {
    constexpr std::uint16_t kPlacementEntry = 9, kRoomChanged = 7;  // OBJf entries
    runObjectFunction(object, kPlacementEntry);
    if (const auto rooms = portalRoomsChanged(world(), code_, object)) {
        const std::int16_t args[] = {(*rooms)[0], (*rooms)[1], 0, 0};
        runObjectFunction(object, kRoomChanged, object.id, args);
    }
}

namespace {
constexpr std::uint16_t kPickup = 10;  // OBJf entry

bool partOfMultiTile(const SimObject& object) {
    return object.definition.field(objd::field::kMultiTileMasterId) != 0;
}
} // namespace

void Execution::leaveSpot(SimObject& object, bool turned) {
    constexpr std::size_t kContainerField = 2;
    if (!partOfMultiTile(object)) {
        if (turned) {
            runPlacement(object);
        }
        runObjectFunction(object, kPickup);
    }
    if (object.data[kContainerField] > 0) {
        SimObject* container = world().find(object.data[kContainerField]);
        takeOutOfSlot(object);
        if (container != nullptr) {
            runPlacement(*container);
        }
    }
}

FunctionRunner Execution::functionRunner() {
    return {[this](std::int16_t id, std::uint16_t entry) {
                if (SimObject* o = world().find(id)) {
                    runObjectFunction(*o, entry);
                }
            },
            [this](std::int16_t id) {
                if (SimObject* o = world().find(id)) {
                    runPlacement(*o);
                }
            }};
}

void Execution::putAtSpot(SimObject& object, const SnapTarget& target) {
    leaveSpot(object, true);
    const std::vector<std::int16_t> ids = objectAndParts(world(), object);
    const std::vector<TileSpot> left = leaveSeatTiles(world(), code_, ids);
    snapTo(world(), object, target);
    const FunctionRunner run = functionRunner();
    settleSurroundings(world(), code_, ids, left, run);
    for (const std::int16_t id : ids) {
        run.placement(id);
    }
}

void Execution::putIntoSlot(SimObject& object, SimObject& container, std::int16_t slot) {
    leaveSpot(object, true);
    const std::vector<std::int16_t> ids = objectAndParts(world(), object);
    const std::vector<TileSpot> left = leaveSeatTiles(world(), code_, ids);
    putInSlot(object, container, slot);
    settleSurroundings(world(), code_, ids, left, functionRunner());
    if (!partOfMultiTile(object)) {
        runPlacement(object);
    }
    runPlacement(container);
}

void Execution::turnTo(SimObject& object, std::int16_t facing) {
    const std::vector<std::int16_t> ids = objectAndParts(world(), object);
    const std::vector<TileSpot> left = leaveSeatTiles(world(), code_, ids);
    snapTo(world(), object, SnapTarget{object.x, object.y, object.level, facing});
    const FunctionRunner run = functionRunner();
    settleSurroundings(world(), code_, ids, left, run);
    for (const std::int16_t id : ids) {
        run.placement(id);
    }
}

// Puts an object into a container's slot, checked by the caller (see sim::putInSlot).
void Execution::putInSlot(SimObject& object, SimObject& container, std::int16_t slot) {
    sim::putInSlot(world(), code_, object, container, slot);
}

} // namespace ts2::sim::vm_detail
