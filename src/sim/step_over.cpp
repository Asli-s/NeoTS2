#include "sim/step_over.hpp"

#include "formats/objd.hpp"
#include "sim/snap.hpp"

namespace ts2::sim {

namespace {

constexpr std::size_t kDirectionField = 1, kContainerField = 2, kFlagsField = 8, kPlacementFlagsField = 0x2A;
constexpr std::uint16_t kSteppedOver = 0x1, kOnWall = 0x1000;
constexpr std::uint16_t kFirstModularStairType = 11, kLastModularStairType = 12;

bool onLot(const SimObject& object) { return object.x != kOffLot && object.y != kOffLot; }

} // namespace

void updateStepOver(World& world, CodeSource& code, Vm& vm, SimObject& object) {
    // A portal never gets one of its own, whatever its scripts set.
    if (object.isPerson() || object.removed || object.definition.guid() == kStepOverGuid ||
        (object.data[kPlacementFlagsField] & kOnWall) != 0) {
        return;
    }
    if ((object.data[kFlagsField] & kSteppedOver) == 0 || object.data[kContainerField] != 0) {
        world.removeStepOver(object);
        return;
    }
    SimObject* portal = world.stepOverPortal(object);
    if (!onLot(object)) {
        if (portal != nullptr && onLot(*portal)) {
            snapTo(world, *portal, SnapTarget{kOffLot, kOffLot, portal->level});
        }
        return;
    }
    if (portal == nullptr) {
        const ObjectType* type = code.objectType(object.definition.guid());
        const std::uint16_t kind = type != nullptr ? type->definition.field(objd::field::kType) : 0;
        if (kind >= kFirstModularStairType && kind <= kLastModularStairType) {
            return;
        }
        portal = vm.create(kStepOverGuid, true);
        if (portal == nullptr) {
            return;
        }
        object.stepOver = portal->id;
        portal->data[SimObject::kStepOverField] = 0;
        portal->data[SimObject::kStepOverOwnerField] = object.id;
    }
    object.data[SimObject::kStepOverField] = portal->id;
    object.data[SimObject::kStepOverOwnerField] = 0;
    const std::int16_t facing = object.data[kDirectionField];
    if (portal->x != object.x || portal->y != object.y || portal->level != object.level || portal->data[kDirectionField] != facing) {
        snapTo(world, *portal, SnapTarget{object.x, object.y, object.level, facing});
    }
}

} // namespace ts2::sim
