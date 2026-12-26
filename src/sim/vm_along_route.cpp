#include "sim/route_destinations.hpp"
#include "sim/vm_execution.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

// What runs on a Sim as it walks a route: the goal check of the object its walking tree runs on, then
// its own Along Route tree.

namespace ts2::sim::vm_detail {

namespace {

constexpr float kFixedPoint = 65536.0f;
constexpr float kCheckEvery = 1.0f;     // tiles walked since the last checks
constexpr float kAttractorNear = 0.25f;  // tiles: an eye attractor this near its new spot stays

} // namespace

// The checks run as I set off on a planned path, past every tile walked, and when I come into another
// room or level. A false goal check ends the walk where I stand and fails the route with the goal not
// available. A false Along Route tree tells the walk to stop soon, and the route fails as interrupted by
// the tree once it has (see endCutShort).
std::optional<Execution::WalkStep> Execution::routeChecks(SimObject& sim, Walking& walk, SlotRouteCall& call, double now) {
    const bool goalChecked = std::exchange(walk.checking, false);
    const bool alongDone = std::exchange(walk.alongRunning, false);
    if (cutShort(walk)) {
        return std::nullopt;
    }
    if (alongDone && !walk.alongResult.value_or(true)) {
        walk.refused = true;
        if (walk.plan.segments.empty()) {
            stopWalk(sim, walk, now);
        } else {
            stopWalkSoon(sim, walk, now);
        }
        return walk.stopped ? std::optional(endCutShort(sim, walk, call, now)) : std::nullopt;
    }
    if (goalChecked && !walk.goalCheck.value_or(true)) {
        stopWalk(sim, walk, now);
        return nextAfterBlock(sim, walk, call, routeFailed(sim, walk, kGoalNotAvailable, 0), now);
    }
    if (walk.arrived) {
        return std::nullopt;
    }
    const float walked = walkedAt(walk.plan, static_cast<float>(std::max(0.0, now - walk.startMs)));
    if (goalChecked) {
        return alongRoute(sim, walk, walked);
    }
    const std::int16_t room = sim.data[kRoomDataField];
    if (walk.checkedAt && std::abs(walked - walk.checkedAt->walked) <= kCheckEvery && walk.checkedAt->room == room &&
        walk.checkedAt->level == sim.level) {
        return std::nullopt;
    }
    walk.checkedAt = Walking::CheckedAt{walked, room, sim.level};
    placeEyeAttractor(sim, walk, walked);
    if (auto check = goalCheck(sim, call.f, std::max(0.0f, walk.plan.length - walked))) {
        return check;
    }
    return alongRoute(sim, walk, walked);
}

// My Along Route tree (OBJf entry 0x29), if I have one, with me as its stack object. It is given the
// route's object, the slot's number (1000 up for a global slot), a value not known yet (0 or 4 in the
// game, passed as 0), the object again with the slot's number (-1 for a global slot), my eye attractor,
// and the path still to walk in hundredths of a tile. On a path that ends at a stair, the game may give
// that stair in the object's second place, which isn't settled yet.
std::optional<Execution::WalkStep> Execution::alongRoute(SimObject& sim, Walking& walk, float walked) {
    auto tree = routeTree(sim, kAlongRouteEntry);
    if (!tree) {
        return std::nullopt;
    }
    WalkStep step{WalkStep::Kind::AlongRoute};
    step.group = tree->group;
    step.instance = tree->instance;
    step.code = std::move(tree->code);
    step.codeOwner = sim.group;
    step.stackObject = sim.id;
    float remaining = std::max(0.0f, walk.plan.length - walked);
    if (walk.ahead && !walk.route.points.empty()) {
        remaining += distanceLeft(walk.ahead->points, 0, walk.route.points.back().first, walk.route.points.back().second);
    }
    const auto hundredths = static_cast<std::int16_t>(std::clamp(remaining * 100.0f, 0.0f, 32767.0f));
    step.args = {walk.slotOwner, static_cast<std::int16_t>(walk.slotGlobal ? kFirstGlobalSlot + walk.slotNumber : walk.slotNumber), 0, walk.slotOwner,
                 static_cast<std::int16_t>(walk.slotGlobal ? -1 : walk.slotNumber), walk.eyeAttractor, hundredths};
    walk.alongRunning = true;
    walk.alongResult.reset();
    return step;
}

// Keeps my eye attractor ahead of me on the path (see eyeAttractorSpot), made at the first checks of the
// route. One already within a quarter tile of its new spot stays.
void Execution::placeEyeAttractor(SimObject& sim, Walking& walk, float walked) {
    const auto [x, y] = eyeAttractorSpot(world().snapWalls(), sim.level - 1, walk, walked);
    walk.eyeAttractor = savedEyeAttractor(world(), walk.eyeAttractor);
    SimObject* attractor = walk.eyeAttractor != 0 ? world().find(walk.eyeAttractor) : nullptr;
    const SnapTarget spot{static_cast<std::int32_t>(std::lround(x * kFixedPoint)), static_cast<std::int32_t>(std::lround(y * kFixedPoint)),
                          sim.level, std::nullopt};
    if (attractor == nullptr) {
        walk.eyeAttractor = 0;
        const ObjectType* type = code_.objectType(kEyeAttractorGuid);
        if (type == nullptr) {
            return;
        }
        attractor = &world().create(type->group, type->definition, containerSlotsOf(code_, *type));
        attractor->data[kTargetSlotCountField] = targetSlotCount(*type);
        attractor->data[kSemiAttributeCountField] = semiAttributeCount(code_, *type);
        if (startCreated) {
            startCreated(*attractor, *type);
        }
        if (attractor->removed) {
            return;
        }
        walk.eyeAttractor = attractor->id;
    } else if (attractor->level == sim.level &&
               std::hypot(static_cast<float>(attractor->x) / kFixedPoint - x, static_cast<float>(attractor->y) / kFixedPoint - y) < kAttractorNear) {
        return;
    }
    putAtSpot(*attractor, spot);
}

} // namespace ts2::sim::vm_detail
