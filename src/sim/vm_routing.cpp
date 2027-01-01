#include "sim/vm_execution.hpp"
#include "sim/room_access.hpp"
#include "sim/route_destinations.hpp"
#include "sim/route_portals.hpp"
#include "sim/turn.hpp"

#include <limits>
#include <numbers>
#include <utility>

namespace ts2::sim::vm_detail {

namespace {

float tiles(std::int32_t fixed) { return static_cast<float>(fixed) / 65536.0f; }

// Whether the route starts at a portal, as from a seat. Its Portal tree then runs at once.
bool beginsAtPortal(const Walking& walk) { return walk.ahead && walk.route.points.size() == 1; }

// Such as from one seat of a sectional sofa to the next, or an elevator.
bool startsOverSeatLink(CodeSource& code, const World& world, const Walking& walk) {
    if (!beginsAtPortal(walk)) {
        return false;
    }
    const SimObject* part = world.find(walk.route.stairs.front().entryPart);
    const ObjectType* type = part != nullptr ? code.objectType(part->definition.guid()) : nullptr;
    static constexpr std::array<std::uint16_t, 4> kDoorWindowAndStairs{8, 9, 10, 12};
    return type != nullptr && std::ranges::find(kDoorWindowAndStairs, type->definition.field(objd::field::kType)) == kDoorWindowAndStairs.end();
}

// A stair's Portal tree sets my data 0x44 flag 0x40 to have the route planned again past it.
constexpr std::size_t kRouteFlagsField = 0x44;
constexpr std::size_t kRunsField = 0x11;
constexpr std::int16_t kPlanAgain = 0x40;
constexpr std::int16_t kInterruptedRoute = 3;  // route result
constexpr std::uint8_t kNoFeedback = 0x01;         // of Go To Routing Slot's byte 4
constexpr std::uint32_t kFailureTrees = 0x4000;   // of a slot's routing flags

bool hasMoved(const SimObject& sim, const Walking& walk) {
    constexpr float kRounding = 1.0f / 16384;
    return std::abs(tiles(sim.x) - walk.fromX) > kRounding || std::abs(tiles(sim.y) - walk.fromY) > kRounding;
}

// Straight on from a stair, a walk starts as the climb's last clip ends, with no limit on how long ago.
WalkStart startAfterLast(const SimObject& sim, const Walking& walk, double now) {
    if (!sim.lastClip) {
        return {now, false};
    }
    const auto& last = *sim.lastClip;
    if (walk.goesOn) {
        return {last.endMs, true};
    }
    return walkStart(now, last.fadeOutMs, last.endMs, walk.shortWalk, last.walkGoneMs && now < *last.walkGoneMs);
}

// Parameter 8 of a Portal tree.
std::int16_t portalFoot(const SimObject& sim) { return sim.lastFoot < 0.25f ? 1 : 2; }

// Tiles per millisecond. Object data 0x11 makes a Sim run there.
struct StairSpeeds {
    float into = 0, onward = 0;
};
StairSpeeds stairSpeeds(const SimObject& sim) {
    constexpr float kWalk = 1.4f * 0.001f, kRunInto = 6.5f / 1.4f, kRunOnward = 6.0f / 1.4f;
    constexpr float kChildShare = 0.85f, kToddlerShare = 0.6f;
    constexpr std::int16_t kToddler = 2, kLastChild = 15;
    StairSpeeds s{kWalk, kWalk};
    if (sim.data[kRunsField] != 0) {
        s.into *= kRunInto;
        s.onward *= kRunOnward;
    }
    const std::int16_t stage = sim.personData[kLifeStagePersonData];
    if (sim.personData[kSpeciesPersonData] == 0 && stage >= kToddler && stage <= kLastChild) {
        const float share = stage == kToddler ? kToddlerShare : kChildShare;
        s.into *= share;
        s.onward *= share;
    }
    return s;
}

// For a route that ends where I stand: whether I still have to turn, which I do when I face half a
// compass step or more off the goal's facing.
bool onlyTurns(const SimObject& sim, Walking& walk) {
    const float facing = sim.heading ? *sim.heading : compassHeading(sim.data[kDirectionField]);
    constexpr float kNearlyFacing = std::numbers::pi_v<float> / 8;
    if (!walk.route.facing || std::abs(wrapAngle(compassHeading(*walk.route.facing) - facing)) < kNearlyFacing) {
        return false;
    }
    walk.turn = Walking::Turn{facing, compassHeading(*walk.route.facing)};
    walk.turnOnly = walk.arrived = true;
    return true;
}

} // namespace

// RayTrace. Operands:
//   byte 0         0 to the target, 1 straight ahead from the source, others fail
//   byte 1, 2-3    the source object
//   byte 4, 5      where on it: 0 three quarters up its middle, 1 targeting, 2 routing, 3 containment
//                  slot (byte 5 the slot)
//   byte 8, 9-10   the target object (mode 0), bytes 11, 12 where on it
//   byte 15        bit 0: windows don't block
// True when nothing is in the way (temp 0 = 0) or the target is reached (temp 0 = its id). False
// when an object is (its id) or a wall or floor (-1). A multi-tile part traces from its lead.
bool Execution::rayTrace(const bhav::Instruction& in, Frame& f) {
    const auto& o = in.operands;
    const std::uint8_t mode = o[0];
    if (mode > 1) {
        return false;
    }
    auto object = [&](std::uint8_t scope, std::uint8_t low, std::uint8_t high) {
        SimObject* found = world().findIncludingRemoved(read(scope, static_cast<std::uint16_t>(low | high << 8), f));
        if (found != nullptr && found->data[kLeadTileField] != 0) {
            found = world().findIncludingRemoved(found->data[kLeadTileField]);
        }
        if (found == nullptr) {
            throw Stop{Outcome::Error, "could not find object reference", "RayTrace"};
        }
        return found;
    };
    auto point = [&](const SimObject& on, std::uint8_t kind, std::uint8_t slot) {
        return RayPoint{on.id, static_cast<std::uint8_t>(kind <= 3 ? kind : 0), slot};
    };
    const SimObject* source = object(o[1], o[2], o[3]);
    RayRequest request;
    request.from = point(*source, o[4], o[5]);
    const SimObject* target = nullptr;
    if (mode == 0) {
        target = object(o[8], o[9], o[10]);
        request.to = point(*target, o[11], o[12]);
    }
    // Without a scene (tools running the simulation alone) there is nothing to trace in. The game
    // always has one, so its scripts' "blocked" paths would be taken wrongly.
    const auto& query = world().rayQuery();
    if (!query) {
        throw Stop{Outcome::Unsupported, "RayTrace needs the lot's scene", ""};
    }
    const auto answer = query(request);
    if (!answer) {
        return false;
    }
    if (answer->objectMissing) {
        throw Stop{Outcome::Error, "could not find object reference", "RayTrace: not drawn"};
    }
    if (answer->slotMissing) {
        throw Stop{Outcome::Error, "Slot number out of range", "RayTrace"};
    }
    RayRules rules;
    rules.source = source->id;
    rules.target = target ? target->id : 0;
    rules.sourceIsSlot = request.from.kind != 0;
    rules.targetIsSlot = request.to && request.to->kind != 0;
    rules.windowsIgnored = (o[15] & 0x01) != 0;
    rules.containerOf = [this](std::int16_t id) {
        const SimObject* held = world().find(id);
        return held ? held->data[kContainerData] : std::int16_t{0};
    };
    rules.isWindow = [this](std::int16_t id) {
        const SimObject* hit = world().find(id);
        return hit && hit->definition.field(objd::field::kType) == kWindowObjectType;
    };
    const RayResult result = judgeRay(answer->hits, rules);
    thread_.temps[0] = result.hit;
    return result.clear;
}

// Go To Routing Slot (and Go To Relative Position, with `relative` as the slot). Operands:
//   bytes 0-1  the slot number, or the param or local holding it
//   bytes 2-3  where it comes from: 0 a param, 1 the number (temp 0 with byte 4 bit 1), 2 a global
//              slot, 3 a local. From a param, the number or a local, 1000 and up is global slot n - 1000
//   byte 4     bit 0: no failure feedback tree. Bit 3: flag 0x8000, which lets the walk end at another
//              height or on a slope. These replace the slot's own flags 0x4000 and 0x8000.
//              Bit 4: bytes 9-10 and 11-12 name a lead-in tree
//   bytes 9-10   how long before the walk's end the lead-in tree runs, in milliseconds
//   bytes 11-12  the lead-in tree, 0 for none (see runLeadIn)
// Walks me to the stack object's slot, waiting a tick at a time, and is true, or false with no route
// (person data 0x3E says why). My pre-route tree runs before and my post-route tree after (it seats
// me). A blocked step stops me and routeBlocked decides what next.
Execution::WalkStep Execution::goToRoutingSlot(const bhav::Instruction& in, Frame& f, const slot::Entry* relative) {
    SimObject& sim = me();
    if (!sim.isPerson()) {
        throw Stop{Outcome::Error, "Go To Routing Slot on an object that is not a person", ""};
    }
    SlotRouteCall call{in, f, relative, thread_.frames.size() - 1, std::nullopt};
    if (auto returned = postRouteReturned(sim, f, call.frame)) {
        return *returned;
    }
    refuseRouteInCallback(sim, thread_.frames, call.frame);
    // A route started inside my post-route or failure feedback tree is nested in that route.
    const bool nested = sim.postRoute && !sim.postRoute->result && call.frame > sim.postRoute->frame;
    const auto walksHere = [&](const Walking& w) {
        return w.frame == call.frame && w.group == f.group && w.tree == f.instance && w.pc == f.pc;
    };
    // A route begun inside a Portal tree leaves the route that runs the tree waiting. Any other walk
    // that isn't this instruction's was left some other way.
    const auto runsMe = [&](const Walking& w) {
        return w.climbing && !w.climbed && w.frame < call.frame && stillRuns(w, thread_.frames);
    };
    // A walk whose goal check starts this one waits too. Without that it would start over and check again
    // without end.
    const auto checks = [&](const Walking& w) { return w.checking && !w.goalCheck && w.frame < call.frame; };
    while (sim.walking && !walksHere(*sim.walking) && !runsMe(*sim.walking) && !checks(*sim.walking)) {
        dropWalk(sim);
    }
    if (sim.walking && !walksHere(*sim.walking) && checks(*sim.walking)) {
        // During another route's failure feedback a goal check can't start a walk.
        if (inRouteFeedback(sim)) {
            return WalkStep{WalkStep::Kind::Done, false};
        }
        Boxed<Walking> checked = std::exchange(sim.walking, Boxed<Walking>());
        std::optional<WalkStep> step;
        try {
            step = startSlotRoute(sim, call, nested, false);
        } catch (const Stop&) {
            while (sim.walking) {
                dropWalk(sim);
            }
            sim.walking = std::move(checked);
            noteRoute(sim);
            throw;
        }
        if (step && step->kind == WalkStep::Kind::Done && !sim.walking) {
            sim.walking = std::move(checked);
            noteRoute(sim);
            return *step;
        }
        releaseWalk(*checked);
        (sim.walking ? sim.walking->outer : sim.walking) = std::move(checked->outer);
        noteRoute(sim);
        if (step) {
            return *step;
        }
    }
    if (!sim.walking || !walksHere(*sim.walking)) {
        Boxed<Walking> outer = std::exchange(sim.walking, Boxed<Walking>());
        // The route that runs the tree can be one saved with the lot that has not picked up yet.
        const auto below = std::span(thread_.frames).first(call.frame);
        const bool inPortal = outer.has_value() || std::ranges::any_of(below, [](const Frame& b) { return b.resumedRoute.has_value(); });
        auto step = startSlotRoute(sim, call, nested || inPortal, inPortal);
        (sim.walking ? sim.walking->outer : sim.walking) = std::move(outer);
        noteRoute(sim);
        if (step) {
            return *step;
        }
    }
    if (!sim.walking->started) {
        return setOffOnRoute(sim, call);
    }
    Walking& walk = *sim.walking;
    const double now = world().clockMs();
    // An interruption ends the route while waiting on a Sim asked to move, or after the blocked
    // animation or a pause.
    if (walk.block.step != RouteBlock::Step::None) {
        const bool waits = walk.block.step == RouteBlock::Step::AskToMove || walk.block.step == RouteBlock::Step::Animation ||
                           walk.block.step == RouteBlock::Step::Pause;
        if (waits && interruptPending(sim)) {
            return routeInterrupted(sim);
        }
        // A pause at the end of the route has nothing left to plan, and the route ends as it would have.
        const bool pausedAtEnd = walk.block.step == RouteBlock::Step::Pause && walk.arrived && walk.aside == 0 && !walk.ahead &&
                                 !(distanceLeft(walk.route.points, 1, tiles(sim.x), tiles(sim.y)) > 0);
        if (!pausedAtEnd) {
            return nextAfterBlock(sim, walk, call, blockedTreeReturned(sim, walk), now);
        }
        walk.block.step = RouteBlock::Step::None;
    }
    if (walk.climbing) {
        if (auto step = afterStair(sim, walk, call, now)) {
            return *step;
        }
    }
    if (auto step = walkRouteStep(sim, walk, call, now)) {
        return *step;
    }
    return endRoute(sim, walk, true, 0);
}

void Execution::refuseRouteInCallback(const SimObject& sim, const std::vector<Frame>& frames, std::size_t frame) {
    if (!sim.walking || sim.walking->frame >= frame || !stillRuns(*sim.walking, frames)) {
        return;
    }
    const Walking& walk = *sim.walking;
    if (!walk.preRoute) {
        throw Stop{Outcome::Error, "Trying to route while in an pre route callback.", ""};
    }
    if (walk.alongRunning && !walk.alongResult) {
        throw Stop{Outcome::Error, "Trying to route while in an along route callback.", ""};
    }
}

// A post-route tree that returns false fails the route. A wait at this depth or deeper for another
// instruction is left over from a tree that ended some other way.
std::optional<Execution::WalkStep> Execution::postRouteReturned(SimObject& sim, const Frame& f, std::size_t frame) {
    if (sim.postRoute && sim.postRoute->frame >= frame) {
        const bool here = sim.postRoute->frame == frame && sim.postRoute->group == f.group && sim.postRoute->tree == f.instance &&
                          sim.postRoute->pc == f.pc;
        if (!here) {
            sim.postRoute.reset();
        }
    }
    if (!sim.postRoute || sim.postRoute->frame != frame) {
        return std::nullopt;
    }
    PostRouteWait over = std::move(*sim.postRoute);
    sim.postRoute.reset();
    if (over.runs == PostRouteWait::Runs::PostRoute && !over.result.value_or(true)) {
        over.reached = false;
        over.reason = kPostRouteFailed;
        if (auto step = failureFeedback(sim, over, 0)) {
            return step;
        }
    }
    if (over.runs == PostRouteWait::Runs::Feedback) {
        // A route the feedback tree walked has left its own result there.
        sim.personData[kRouteResultPersonData] = over.reason;
    }
    return finishRoute(sim, over);
}

// The route to the slot my operands name, planned from where I stand, none when there is none (my
// person data 0x3E then says why). With `again`, the slot is the one the walk's first plan chose.
std::optional<Execution::SlotPlan> Execution::planSlotRoute(SimObject& sim, SlotRouteCall& call, const Walking* again) {
    constexpr std::uint8_t kSlotFromTemp0 = 0x02, kAnyLevel = 0x08;
    constexpr std::uint32_t kOtherLevels = 0x8000;
    call.noRoute.reset();
    const auto& o = call.in.operands;
    const SimObject* owner = world().find(again ? again->slotOwner : stackObject());
    if (owner == nullptr || owner->x == kOffLot || owner->y == kOffLot) {
        return std::nullopt;
    }
    if (call.relative != nullptr) {
        if (!world().slotRouter()) {
            throw Stop{Outcome::Unsupported, "routing needs the lot's route grid", ""};
        }
        SlotPlan planned{world().slotRouter()(sim, *owner, *call.relative, {})};
        planned.feedback = (call.relative->routingFlags & kFailureTrees) != 0;
        sim.personData[kRouteStartSlotPersonData] = planned.route.startSlot;
        sim.personData[kRouteStartObjectPersonData] = planned.route.startObject;
        sim.personData[kRouteResultPersonData] = planned.route.points.empty() ? planned.route.failure : 0;
        if (planned.route.points.empty()) {
            call.noRoute = planned.feedback;
            call.blocker = planned.route.blocker;
            return std::nullopt;
        }
        planned.owner = owner->id;
        planned.named = -1;
        planned.value = -1;
        return planned;
    }
    std::int16_t value = 0;
    bool global = false;
    if (again) {
        value = again->slotNumber;
        global = again->slotGlobal;
    } else {
        const auto number = static_cast<std::int16_t>(o[0] | o[1] << 8);
        const auto source = static_cast<std::int16_t>(o[2] | o[3] << 8);
        global = source == 2;
        switch (source) {
        case 0: value = slotAt(call.f.params, number, "param"); break;
        case 1: value = (o[4] & kSlotFromTemp0) ? thread_.temps[0] : number; break;
        case 2: value = number; break;
        case 3: value = slotAt(call.f.locals, number, "local"); break;
        default: throw Stop{Outcome::Error, "invalid routing slot specified", std::to_string(source)};
        }
        if (!global && value >= kFirstGlobalSlot) {
            global = true;
            value = static_cast<std::int16_t>(value - kFirstGlobalSlot);
        }
    }
    const ObjectType* type = global ? nullptr : code_.objectType(owner->definition.guid());
    const auto& slots = global ? code_.globalSlots() : (type ? type->routingSlots : code_.globalSlots());
    // An object given a routing slot of its own uses it as its slot 0.
    const bool own = !global && value == 0 && owner->ownRoutingSlot;
    if ((!global && type == nullptr) || value < 0 || (!own && static_cast<std::size_t>(value) >= slots.size())) {
        throw Stop{Outcome::Error, "invalid routing slot specified", std::to_string(value)};
    }
    slot::Entry entry = own ? *owner->ownRoutingSlot : slots[static_cast<std::size_t>(value)];
    entry.routingFlags = (entry.routingFlags & ~(kFailureTrees | kOtherLevels)) | ((o[4] & kNoFeedback) ? 0 : kFailureTrees) |
                         ((o[4] & kAnyLevel) ? kOtherLevels : 0);
    if (!world().slotRouter()) {
        throw Stop{Outcome::Unsupported, "routing needs the lot's route grid", ""};
    }
    const auto joints = slotJoints(*owner, entry, global ? kGlobalGroup : type->group);
    SlotPlan planned{world().slotRouter()(sim, *owner, entry, joints)};
    planned.feedback = (entry.routingFlags & kFailureTrees) != 0;
    SlotRoute& route = planned.route;
    sim.personData[kRouteStartSlotPersonData] = route.startSlot;
    sim.personData[kRouteStartObjectPersonData] = route.startObject;
    sim.personData[kRouteResultPersonData] = route.points.empty() ? route.failure : 0;
    if (route.points.empty()) {
        call.noRoute = planned.feedback;
        call.blocker = route.blocker;
        return std::nullopt;
    }
    planned.named = static_cast<std::int16_t>(global ? value + kFirstGlobalSlot : value);
    planned.owner = owner->id;
    planned.global = global;
    planned.value = value;
    sim.personData[kRouteOwnerPersonData] = owner->id;
    sim.personData[kRouteSlotPersonData] = planned.named;
    sim.personData[kRouteJointPersonData] = route.goalToken;
    return planned;
}

// A slot owner missing before the walk began only makes the primitive false. One taken off the lot later
// fails the route with 6, no valid goals.
Execution::WalkStep Execution::slotRouteMissing(SimObject& sim, Walking& walk, const SlotRouteCall& call) {
    constexpr std::int16_t kUnknownReason = 1;
    if (!call.noRoute) {
        if (walk.preRoute.value_or(false)) {
            constexpr std::int16_t kNoValidGoals = 6;
            if (world().find(walk.slotOwner) != nullptr) {
                walk.route.goalObject = 0;
                return routeFailed(sim, walk, kNoValidGoals, 0).step;
            }
            return endRoute(sim, walk, false, 0);
        }
        dropWalk(sim);
        return WalkStep{WalkStep::Kind::Done, false};
    }
    walk.feedback = *call.noRoute;
    const std::int16_t reason = sim.personData[kRouteResultPersonData];
    return routeFailed(sim, walk, reason != 0 ? reason : kUnknownReason, call.blocker).step;
}

std::array<std::int16_t, 3> Execution::firstEnd(const Walking& walk) {
    const SlotRoute& route = walk.ahead ? *walk.ahead : walk.route;
    const std::int16_t joint = std::max<std::int16_t>(route.goalToken, 0);
    if (walk.ahead && !walk.route.stairs.empty()) {
        const StairCrossing& stair = walk.route.stairs.front();
        return {joint, stair.entryPart, static_cast<std::int16_t>(stair.entrySlot)};
    }
    return {joint, walk.slotOwner, static_cast<std::int16_t>(walk.slotGlobal ? -1 : walk.slotNumber)};
}

// Plans the route and starts it: my pre-route tree to run, a turn on the spot when I am already
// there, or none when the walk can set off at once (nothing to wait for).
std::optional<Execution::WalkStep> Execution::startSlotRoute(SimObject& sim, SlotRouteCall& call, bool nested, bool inPortal) {
    const Frame& f = call.f;
    // A route saved part way through its walk picks up again without the pre-route tree.
    const auto resumed = std::exchange(call.f.resumedRoute, std::nullopt);
    const bool resumes = resumed.has_value();
    if (resumes) {
        noteRoute(sim);
    }
    const auto resumedPause = std::exchange(call.f.resumedPause, std::nullopt);
    std::int16_t attractor = resumed ? savedEyeAttractor(world(), resumed->helper) : std::int16_t{0};
    // While I should be interrupted (see interruptPending) no route is planned: it ends interrupted.
    const bool interrupted = interruptPending(sim);
    if (interrupted && !resumes) {
        dropEyeAttractor(world(), attractor);
        return routeInterrupted(sim);
    }
    auto planned = interrupted ? std::nullopt : planSlotRoute(sim, call, nullptr);
    if (!planned) {
        dropEyeAttractor(world(), attractor);
        Walking walk{call.frame, f.group, f.instance, f.pc, {}};
        walk.nested = nested;
        walk.slotOwner = stackObject();
        // Its pre-route tree ran before the save, so its post-route tree still has to.
        if (resumes) {
            walk.preRoute = true;
            walk.feedback = call.relative != nullptr ? (call.relative->routingFlags & kFailureTrees) != 0 : (call.in.operands[4] & kNoFeedback) == 0;
        }
        return interrupted ? endRoute(sim, walk, false, kInterruptedRoute) : slotRouteMissing(sim, walk, call);
    }
    const SimObject* owner = world().find(planned->owner);
    const bool global = planned->global;
    const std::int16_t value = planned->value, named = planned->named;
    Walking walk{call.frame, f.group, f.instance, f.pc, std::move(planned->route)};
    walk.nested = nested;
    walk.feedback = planned->feedback;
    walk.slotOwner = planned->owner;
    walk.slotNumber = value;
    walk.slotGlobal = global;
    if (call.relative != nullptr) {
        walk.madeSlot = Walking::MadeSlot{call.relative->routingFlags, call.relative->maxDistance,
                                          static_cast<std::int8_t>(call.relative->facing)};
    }
    const bool fromSeat = walk.route.startSlot >= 0 && !walk.route.points.empty();
    walk.fromX = fromSeat ? walk.route.points.front().first : tiles(sim.x);
    walk.fromY = fromSeat ? walk.route.points.front().second : tiles(sim.y);
    cutAtStair(walk);
    const float length = distanceLeft(walk.route.points, 1, walk.fromX, walk.fromY);
    // Already there, the route has no trees and no walk. When it only turns me, it has both trees.
    if (!(length > 0) && !walk.ahead && !onlyTurns(sim, walk)) {
        dropEyeAttractor(world(), attractor);
        return WalkStep{WalkStep::Kind::Done, true};
    }
    if (resumedPause) {
        walk.pause = Walking::Pause{(*resumedPause)[0], {(*resumedPause)[1], (*resumedPause)[2], (*resumedPause)[3]}};
    }
    rememberSims(walk);
    walk.eyeAttractor = attractor;
    if (sim.walking) {
        dropEyeAttractor(world(), sim.walking->eyeAttractor);
    }
    sim.walking = std::move(walk);
    sim.personData[kOnRoutePersonData] = 1;
    // My pre-route tree runs first (it stops my idles and decides whether I run), given the
    // object, the slot as named, where the walk ends first (see firstEnd), the route's length rounded
    // to a tile, and 1 when I leave my seat over its link, where I must not stand up first.
    // A route begun inside a Portal tree runs no pre-route tree, as the route around it already did.
    if (auto pre = resumes || inPortal ? std::nullopt : routeTree(sim, kPreRouteEntry)) {
        WalkStep step{WalkStep::Kind::PreRoute};
        step.group = pre->group;
        step.instance = pre->instance;
        step.code = std::move(pre->code);
        const auto rounded = static_cast<std::int16_t>(std::clamp(std::lround(length), 0L, 32767L));
        const auto [joint, endObject, endSlot] = firstEnd(*sim.walking);
        step.args = {owner->id, named, joint, endObject, endSlot, rounded, static_cast<std::int16_t>(startsOverSeatLink(code_, world(), *sim.walking))};
        return step;
    }
    sim.walking->preRoute = true;
    return std::nullopt;
}

Execution::WalkStep Execution::setOffOnRoute(SimObject& sim, SlotRouteCall& call) {
    Walking& walk = *sim.walking;
    if (!walk.preRoute || !*walk.preRoute) {
        return routeFailed(sim, walk, kPreRouteFailed, 0).step;
    }
    // When my pre-route tree has moved me (a seated Sim stands up), the route is planned again
    // from where I stand, as the game's router does after a move of more than 0.01 tiles. It
    // doesn't run my pre-route tree again.
    const float x = tiles(sim.x), y = tiles(sim.y);
    constexpr float kMovedSquared = 1e-4f;
    if ((x - walk.fromX) * (x - walk.fromX) + (y - walk.fromY) * (y - walk.fromY) > kMovedSquared) {
        auto again = planSlotRoute(sim, call, &walk);
        if (!again) {
            return slotRouteMissing(sim, walk, call);
        }
        walk.route = std::move(again->route);
        walk.turnOnly = walk.arrived = false;
        walk.turn.reset();
        rememberSims(walk);
        cutAtStair(walk);
        walk.fromX = x;
        walk.fromY = y;
        if (!(distanceLeft(walk.route.points, 1, x, y) > 0) && !walk.ahead && !onlyTurns(sim, walk)) {
            dropWalk(sim);
            return WalkStep{WalkStep::Kind::Done, true};
        }
    }
    // The goal check runs before I set off. False fails the route, the goal not available.
    if (!walk.startChecked) {
        walk.startChecked = true;
        if (auto check = goalCheck(sim, call.f, distanceLeft(walk.route.points, 1, x, y))) {
            return *check;
        }
    }
    if (walk.checking) {
        walk.checking = false;
        if (goalRefused(sim, walk)) {
            return routeFailed(sim, walk, kGoalNotAvailable, 0).step;
        }
    }
    // The walk is planned as the game plans it (see walk_plan.hpp): start, walk loop and
    // stop clips laid along the route, and the speed that carries me along it.
    const double now = world().clockMs();
    walk.startMs = now;
    walk.started = true;
    if (walk.turnOnly) {
        return WalkStep{WalkStep::Kind::Wait};
    }
    if (beginsAtPortal(walk)) {
        walk.arrived = true;
        return climbStair(sim, walk);
    }
    sim.walkEntry = sim.newestWalkEntry();
    planWalkFor(sim, walk);
    startWalk(sim, walk, now);
    return WalkStep{WalkStep::Kind::Wait};
}

void Execution::startWalk(SimObject& sim, Walking& walk, double now) {
    const WalkStart start = startAfterLast(sim, walk, now);
    sim.lastClip.reset();
    if (walk.turn && turnOnTheSpot(sim, walk, now)) {
        walk.turn.reset();
    }
    if (!walk.turn) {
        walk.startMs = start.ms;
        followWalk(sim, walk, 0, now);
    }
}

// Sets off again on a route planned anew, turning on the spot first when the route asks.
Execution::WalkStep Execution::setOffAgain(SimObject& sim, Walking& walk, double now) {
    walk.startMs = now;
    walk.checkedAt.reset();
    if (beginsAtPortal(walk)) {
        walk.arrived = true;
        return climbStair(sim, walk);
    }
    sim.walkEntry = sim.newestWalkEntry();
    planWalkFor(sim, walk);
    startWalk(sim, walk, now);
    return WalkStep{WalkStep::Kind::Wait};
}

// After a block, the route is planned again from where I stand: during a step-aside to its spot,
// else to the slot the first plan chose. A step-aside with no way to its spot, or already there,
// is over, and the route it stepped aside from is planned again.
Execution::WalkStep Execution::planRouteAgain(SimObject& sim, Walking& walk, SlotRouteCall& call, double now) {
    if (interruptPending(sim)) {
        return routeInterrupted(sim);
    }
    std::optional<SlotRoute> route = walk.aside != 0 ? stepAsideRoute(sim, walk) : std::nullopt;
    if (walk.aside != 0 && (!route || !(distanceLeft(route->points, 1, tiles(sim.x), tiles(sim.y)) > 0))) {
        endAside(walk);
        route.reset();
    }
    if (walk.aside == 0) {
        auto again = planSlotRoute(sim, call, &walk);
        if (!again) {
            return slotRouteMissing(sim, walk, call);
        }
        route = std::move(again->route);
    }
    walk.route = std::move(*route);
    walk.goesOn = false;
    rememberSims(walk);
    walk.ahead.reset();
    cutAtStair(walk);
    walk.fromX = tiles(sim.x);
    walk.fromY = tiles(sim.y);
    walk.arrived = walk.turnOnly = walk.stopped = walk.stopsSoon = false;
    walk.turn.reset();
    walk.turnAfter.reset();
    if (!(distanceLeft(walk.route.points, 1, walk.fromX, walk.fromY) > 0) && !walk.ahead) {
        if (!onlyTurns(sim, walk)) {
            dropWalk(sim);
            return WalkStep{WalkStep::Kind::Done, true};
        }
        walk.startMs = now;
        walk.checkedAt.reset();
        return WalkStep{WalkStep::Kind::Wait};
    }
    return setOffAgain(sim, walk, now);
}

Execution::WalkStep Execution::nextAfterBlock(SimObject& sim, Walking& walk, SlotRouteCall& call, BlockedStep step, double now) {
    return step.planAgain ? planRouteAgain(sim, walk, call, now) : std::move(step.step);
}

// A Portal tree that returns false ends the route with 0x10 and no failure feedback. My data 0x44 flag 0x40
// set by the tree plans the route again. None when the stair's exit is the route's end.
std::optional<Execution::WalkStep> Execution::afterStair(SimObject& sim, Walking& walk, SlotRouteCall& call, double now) {
    walk.climbing = false;
    const bool climbed = walk.climbed.value_or(false);
    walk.climbed.reset();
    if (!climbed) {
        return endRoute(sim, walk, false, kInterruptedByTree);
    }
    if (sim.data[kRouteFlagsField] & kPlanAgain) {
        sim.data[kRouteFlagsField] = static_cast<std::int16_t>(sim.data[kRouteFlagsField] & ~kPlanAgain);
        auto again = planSlotRoute(sim, call, &walk);
        if (!again) {
            return slotRouteMissing(sim, walk, call);
        }
        walk.route = std::move(again->route);
        walk.goesOn = false;
        rememberSims(walk);
    } else if (walk.ahead) {
        const StairCrossing& stair = walk.route.stairs.front();
        walk.goesOn = portalPace(code_, world(), stair.entryPart, stair.entrySlot).onward;
        walk.route = std::move(*walk.ahead);
    }
    walk.ahead.reset();
    cutAtStair(walk);
    walk.fromX = tiles(sim.x);
    walk.fromY = tiles(sim.y);
    // A portal that ends in a seat leaves me where the seat's object stands, not at the portal's end.
    constexpr std::size_t kContainerField = 2;
    if (sim.data[kContainerField] != 0 && !walk.route.points.empty()) {
        walk.fromX = walk.route.points.front().first;
        walk.fromY = walk.route.points.front().second;
    }
    walk.arrived = false;
    walk.turn.reset();
    walk.turnAfter.reset();
    if (distanceLeft(walk.route.points, 1, walk.fromX, walk.fromY) > 0) {
        return setOffAgain(sim, walk, now);
    }
    walk.arrived = true;
    return std::nullopt;
}

// One step of the walk: interruptions, turns on the spot, the checks on the way, the look-ahead for
// other Sims and the step itself. None once the walk has got there and the post-route tree is next.
std::optional<Execution::WalkStep> Execution::walkRouteStep(SimObject& sim, Walking& walk, SlotRouteCall& call, double now) {
    // The walk fails once the stack object is gone, with no failure feedback, before anything else. A
    // goal check or Along Route tree that removed it still has its answer heard first.
    if (!walk.checking && !walk.alongRunning) {
        const SimObject* goal = world().find(call.f.stackObjectId);
        if (goal == nullptr || goal->x == kOffLot || goal->y == kOffLot) {
            stopWalk(sim, walk, now);
            return endRoute(sim, walk, false, 0);
        }
    }
    // Interrupted as I walk (see interruptPending), the walk stops soon (see interruptWalk) and the
    // route then ends interrupted, with no goal checks or look-ahead.
    if (!cutShort(walk) && interruptPending(sim)) {
        interruptWalk(sim, walk, now);
        if (walk.stopped) {
            return routeInterrupted(sim);
        }
    }
    // A turn on the spot before the walk (it starts once the turn is over) or after it.
    if (walk.turn) {
        if (!turnOnTheSpot(sim, walk, now)) {
            return WalkStep{WalkStep::Kind::Wait};
        }
        walk.turn.reset();
        if (walk.interrupted) {
            return routeInterrupted(sim);
        }
        walk.startMs = now;
        if (!walk.arrived) {
            followWalk(sim, walk, 0, now);
            return WalkStep{WalkStep::Kind::Wait};
        }
    }
    if (auto step = routeChecks(sim, walk, call, now)) {
        return step;
    }
    // A door's Portal tree runs as the walk nears the door (see doorsAlong), and the walk goes on.
    if (!walk.arrived && !cutShort(walk) && walk.doorsRun < walk.doorsAt.size() && walk.doorsRun < walk.route.doors.size()) {
        const float walked = walkedAt(walk.plan, static_cast<float>(std::max(0.0, now - walk.startMs)));
        if (walked >= walk.doorsAt[walk.doorsRun]) {
            const StairCrossing door = walk.route.doors[walk.doorsRun++];
            if (auto step = doorPortal(door)) {
                return *step;
            }
        }
    }
    if (leadInDue(walk, call, now)) {
        walk.leadInRun = true;
        runLeadIn(call);
        // The tree may have started another walk in place of this one.
        if (!sim.walking || &*sim.walking != &walk || !sim.walking->leadInRun) {
            return WalkStep{WalkStep::Kind::Done, false};
        }
    }
    // The look-ahead for other Sims runs before the step (see sweepBlocker).
    if (!walk.arrived && !cutShort(walk)) {
        if (const std::int16_t ahead = sweepBlocker(sim, walk, now)) {
            stopWalk(sim, walk, now);
            return nextAfterBlock(sim, walk, call, routeBlocked(sim, walk, ahead), now);
        }
    }
    // A pause stops the walk soon, once, as an interruption does. It runs when the walk is over, or
    // at once when the Sim can't move.
    if (walk.pause && !cutShort(walk) && !walk.pause->stopAsked && alongPlan(walk)) {
        walk.pause->stopAsked = true;
        stopWalkSoon(sim, walk, now);
    }
    if (walk.pause && !cutShort(walk) && walk.stopped) {
        return pauseOnRoute(sim, walk);
    }
    if (!walk.arrived) {
        std::int16_t blocker = 0;
        const bool there = walkTo(sim, walk, now, blocker);
        if (blocker != 0) {
            stopWalk(sim, walk, now);
            return cutShort(walk) ? endCutShort(sim, walk, call, now) : nextAfterBlock(sim, walk, call, routeBlocked(sim, walk, blocker), now);
        }
        if (!there) {
            return WalkStep{WalkStep::Kind::Wait};
        }
    }
    if (cutShort(walk)) {
        if (!settleAfterStop(sim, walk, now)) {
            return WalkStep{WalkStep::Kind::Wait};
        }
        return endCutShort(sim, walk, call, now);
    }
    if (walk.pause) {
        return pauseOnRoute(sim, walk);
    }
    if (walk.turnAfter) {
        walk.turn = Walking::Turn{walk.endHeading, *walk.turnAfter};
        walk.turnAfter.reset();
        if (!turnOnTheSpot(sim, walk, now)) {
            return WalkStep{WalkStep::Kind::Wait};
        }
        walk.turn.reset();
    }
    // A step-aside that got there is over: the route it stepped aside from goes on from here.
    if (walk.aside != 0) {
        endAside(walk);
        return planRouteAgain(sim, walk, call, now);
    }
    // At a stair's entry its Portal tree climbs it.
    if (walk.ahead) {
        return climbStair(sim, walk);
    }
    return std::nullopt;
}

PostRouteWait Execution::routeEnd(const Walking& walk, bool reached, std::int16_t reason) {
    PostRouteWait over{walk.frame, walk.group, walk.tree, walk.pc, std::nullopt};
    over.reached = reached;
    over.reason = reason;
    over.seat = walk.route.goalObject;
    over.slotOwner = walk.slotOwner;
    over.feedback = walk.feedback && !walk.nested;
    over.postRoute = walk.preRoute.value_or(false) && !walk.nested;
    return over;
}

Execution::WalkStep Execution::endRoute(SimObject& sim, const Walking& walk, bool reached, std::int16_t reason) {
    PostRouteWait over = routeEnd(walk, reached, reason);
    dropWalk(sim);
    return finishRoute(sim, over);
}

// The post-route tree gets the seat and the route's result, 0 when I got there. A failed route is false
// whatever the tree returns.
Execution::WalkStep Execution::finishRoute(SimObject& sim, PostRouteWait over) {
    constexpr std::int16_t kUnknownReason = 1;
    if (auto post = over.postRoute ? routeTree(sim, kPostRouteEntry) : std::nullopt) {
        over.postRoute = false;
        over.runs = PostRouteWait::Runs::PostRoute;
        over.result.reset();
        WalkStep step{WalkStep::Kind::PostRoute};
        step.group = post->group;
        step.instance = post->instance;
        step.code = std::move(post->code);
        step.args = {over.seat, over.reason, 0, 0, 0, 0, 0};
        sim.postRoute = over;
        return step;
    }
    const std::int16_t failure = over.reason != 0 ? over.reason : kUnknownReason;
    sim.personData[kRouteResultPersonData] = over.reached ? std::int16_t{0} : failure;
    return WalkStep{WalkStep::Kind::Done, over.reached};
}

// Runs "CT - Route Failure Feedback". None for a nested route, when the route's flags turn it off or its
// object is gone.
std::optional<Execution::WalkStep> Execution::failureFeedback(SimObject& sim, PostRouteWait over, std::int16_t object) {
    constexpr std::uint16_t kFailureFeedbackTree = 0x018E;
    sim.personData[kRouteResultPersonData] = over.reason;
    if (!over.feedback || world().find(over.slotOwner) == nullptr) {
        return std::nullopt;
    }
    const std::int16_t args[] = {over.reason, object, 1, 1};
    auto step = treeOnRoute(kGlobalGroup, kFailureFeedbackTree, over.slotOwner, args);
    if (step) {
        over.runs = PostRouteWait::Runs::Feedback;
        over.result.reset();
        sim.postRoute = over;
    }
    return step;
}

// A stair's Portal tree (OBJf entry 15 of its entry part, else its exit part) for me to run at its
// entry, with the entry part as stack object. It is given the rooms at the entry and the exit, their
// levels, parts and slots, and the foot I have forward (see portalFoot). My data 0x44 flag 0x40 is
// cleared first.
Execution::WalkStep Execution::climbStair(SimObject& sim, Walking& walk) {
    constexpr std::size_t kPortalFunction = 15;
    const StairCrossing& stair = walk.route.stairs.front();
    const SimObject* entry = world().find(stair.entryPart);
    const SimObject* exit = world().find(stair.exitPart);
    const auto portalTree = [&](const SimObject* part) -> std::uint16_t {
        const ObjectType* type = part != nullptr ? code_.objectType(part->definition.guid()) : nullptr;
        const auto* functions = type != nullptr ? code_.objectFunctions(*type) : nullptr;
        return functions != nullptr && kPortalFunction < functions->size() ? (*functions)[kPortalFunction].action : 0;
    };
    const SimObject* owner = portalTree(entry) != 0 ? entry : exit;
    const std::uint16_t tree = portalTree(owner);
    if (entry == nullptr || exit == nullptr || tree == 0 || !walk.ahead || walk.ahead->points.empty() || walk.route.points.empty()) {
        return endRoute(sim, walk, false, 0);
    }
    WalkStep step{WalkStep::Kind::Stair};
    step.instance = tree;
    step.group = groupFor(tree, owner->group);
    step.code = code_.behavior(step.group, tree);
    if (!step.code) {
        throw Stop{Outcome::MissingCode, "BHAV not found", hex(step.group, 8) + " " + hex(tree, 4)};
    }
    step.codeOwner = owner->group;
    step.stackObject = entry->id;
    const auto room = [&](int level, const std::pair<float, float>& at) {
        return static_cast<std::int16_t>(world().rooms().roomAtPosition(level - 1, at.first, at.second));
    };
    step.args = {room(stair.entryLevel, walk.route.points.back()),
                 room(stair.exitLevel, walk.ahead->points.front()),
                 static_cast<std::int16_t>(stair.entryLevel),
                 static_cast<std::int16_t>(stair.exitLevel),
                 entry->id,
                 exit->id,
                 static_cast<std::int16_t>(stair.entrySlot),
                 static_cast<std::int16_t>(stair.exitSlot),
                 portalFoot(sim)};
    sim.data[kRouteFlagsField] = static_cast<std::int16_t>(sim.data[kRouteFlagsField] & ~kPlanAgain);
    walk.climbing = true;
    walk.climbed.reset();
    return step;
}

// A door's Portal tree (OBJf entry 15 of its entry part, else its exit part) for me to run as I walk
// through, with the entry part as stack object. It is given the rooms at the entry and exit ends,
// their levels, parts and slots, and the foot I have forward (see portalFoot). It opens the door and
// tells the rooms I leave and enter. What it returns is not used. None when neither part has the tree.
std::optional<Execution::WalkStep> Execution::doorPortal(const StairCrossing& door) {
    constexpr std::size_t kPortalFunction = 15;
    const SimObject* entry = world().find(door.entryPart);
    const SimObject* exit = world().find(door.exitPart);
    const auto portalTree = [&](const SimObject* part) -> std::uint16_t {
        const ObjectType* type = part != nullptr ? code_.objectType(part->definition.guid()) : nullptr;
        const auto* functions = type != nullptr ? code_.objectFunctions(*type) : nullptr;
        return functions != nullptr && kPortalFunction < functions->size() ? (*functions)[kPortalFunction].action : 0;
    };
    const SimObject* owner = portalTree(entry) != 0 ? entry : exit;
    const std::uint16_t tree = portalTree(owner);
    if (entry == nullptr || exit == nullptr || tree == 0) {
        return std::nullopt;
    }
    WalkStep step{WalkStep::Kind::Door};
    step.instance = tree;
    step.group = groupFor(tree, owner->group);
    step.code = code_.behavior(step.group, tree);
    if (!step.code) {
        throw Stop{Outcome::MissingCode, "BHAV not found", hex(step.group, 8) + " " + hex(tree, 4)};
    }
    step.codeOwner = owner->group;
    step.stackObject = entry->id;
    const auto room = [&](int level, const std::pair<float, float>& at) {
        return static_cast<std::int16_t>(world().rooms().roomAtPosition(level - 1, at.first, at.second));
    };
    step.args = {room(door.entryLevel, door.entryAt),
                 room(door.exitLevel, door.exitAt),
                 static_cast<std::int16_t>(door.entryLevel),
                 static_cast<std::int16_t>(door.exitLevel),
                 entry->id,
                 exit->id,
                 static_cast<std::int16_t>(door.entrySlot),
                 static_cast<std::int16_t>(door.exitSlot),
                 portalFoot(me())};
    return step;
}

// Go To Relative Position 0x1B: Go To Routing Slot to a slot by the stack object made from operands:
//   byte 2  where: -2 on top of the object (its own spot), -1 anywhere near, 0-7 a side (0 in
//           front, 2 right, 4 behind, 6 left, odd ones both neighbouring sides)
//   byte 3  my facing at the end: -2 facing the object, -1 any, 0-7 relative to its facing
//   byte 6  bit 1 no failure trees, bit 2 flag 0x8000 (as Go To Routing Slot's byte 4 bit 3)
// False when the stack object is missing or off the lot, or byte 3 is out of range.
Execution::WalkStep Execution::goToRelativePosition(const bhav::Instruction& in, Frame& f) {
    const auto& o = in.operands;
    const auto where = static_cast<std::int8_t>(o[2]);
    const auto facing = static_cast<std::int8_t>(o[3]);
    if (facing < -2 || facing > 7) {
        return WalkStep{WalkStep::Kind::Done, false};
    }
    constexpr std::uint32_t kOtherLevels = 0x8000;
    slot::Entry entry;
    entry.type = slot::kRoutingSlot;
    entry.routingInts = {1, 0, 0};
    float distance = 1.0f;
    std::uint32_t sides = 0;
    switch (where) {
    case -2: sides = 0; break;
    case 0: case 2: case 4: case 6: sides = 1u << where; break;
    case 1: sides = 0x05; break;
    case 3: sides = 0x14; break;
    case 5: sides = 0x50; break;
    case 7: sides = 0x41; break;
    default: sides = 0x55; distance = 2.0f; break;
    }
    entry.routingFlags = sides | ((o[6] & 0x02) ? 0 : kFailureTrees) | ((o[6] & 0x04) ? kOtherLevels : 0);
    entry.minDistance = 1.0f;
    entry.maxDistance = distance;
    entry.optimalDistance = 1.0f;
    entry.facing = facing == -1 ? -3 : facing;
    return goToRoutingSlot(in, f, &entry);
}

// Only the route's last stretch has one, once each time I set off, and a step-aside has none.
bool Execution::leadInDue(const Walking& walk, const SlotRouteCall& call, double now) const {
    constexpr std::uint8_t kHasLeadIn = 0x10;
    const auto& o = call.in.operands;
    if (walk.leadInRun || call.relative != nullptr || (o[4] & kHasLeadIn) == 0 || (o[11] | o[12]) == 0 || walk.ahead || walk.aside != 0 ||
        cutShort(walk) || !alongPlan(walk)) {
        return false;
    }
    const auto leadMs = static_cast<std::int16_t>(o[9] | o[10] << 8);
    return now - walk.startMs >= walkMs(walk.plan) - static_cast<float>(leadMs);
}

// The tree is told as an animation's event 10000 would be.
void Execution::runLeadIn(const SlotRouteCall& call) {
    constexpr std::int16_t kLeadInEvent = 10000;
    const auto tree = static_cast<std::uint16_t>(call.in.operands[11] | call.in.operands[12] << 8);
    const std::int16_t stackObject = call.f.stackObjectId;
    const std::array<std::int16_t, 5> args{kLeadInEvent, stackObject, 0, 1, 0};
    const auto temps = thread_.temps;
    const RunResult r = runOnMe(call.f.codeOwner, tree, stackObject, args);
    thread_.temps = temps;
    // The walk goes on whatever the tree does. The shipped Walk to Work names one that isn't there.
    if (r.outcome == Outcome::Unsupported) {
        throw Stop{r.outcome, "lead-in tree: " + r.reason, r.detail};
    }
}

// Moves me as far along the route as the walk's speed has carried me, facing the route's way.
// True once there: from the walk's fade-out I stand exactly on its last point (its goal), facing its
// end and holding the stop's last pose (else the standing pose) while the clips play out. A walk cut
// short ends where its stop does. Each step must be free: when a Sim or object is in the way,
// `blocker` is its id and I stay put.
bool Execution::walkTo(SimObject& sim, Walking& walk, double now, std::int16_t& blocker) {
    const float ms = static_cast<float>(std::max(0.0, now - walk.startMs));
    const float walked = walkedAt(walk.plan, ms);
    const WalkedTo at = walkPoint(walk, walked);
    if (const auto& inTheWay = world().stepBlocker()) {
        blocker = inTheWay(sim, at.x, at.y, sim.level);
        if (blocker != 0) {
            return false;
        }
    }
    if (at.heading && !walk.plan.keepsFacing) {
        faceHeading(sim, *at.heading);
    }
    sim.x = static_cast<std::int32_t>(std::lround(at.x * 65536.0f));
    sim.y = static_cast<std::int32_t>(std::lround(at.y * 65536.0f));
    sim.takeDrawnOffset();
    if (at.x >= 0 && at.y >= 0 && at.x < 256 && at.y < 256) {
        world().putOnTile(sim, Tile{static_cast<std::uint8_t>(at.x), static_cast<std::uint8_t>(at.y), static_cast<std::uint8_t>(sim.level)});
        world().updateRoom(sim);
    }
    // The route hands back as the walk starts fading out. On a path of half a tile or less it hands
    // back once less than 40 ms of the walk is left.
    constexpr float kShortPath = 0.5f, kLastMs = 40;
    const bool over = walk.plan.length > kShortPath ? ms >= walkFadeOutMs(walk.plan) : walkMs(walk.plan) - ms < kLastMs;
    if (!over) {
        followWalk(sim, walk, walked, now);
        return false;
    }
    const double fadeOut = walk.startMs + walkFadeOutMs(walk.plan);
    sim.lastClip = SimObject::LastClip{walk.startMs + walkMs(walk.plan), fadeOut, fadeOut + walk.plan.fadeOutMs};
    sim.lastFoot = walk.plan.endFoot;
    // A walk cut short to stop soon ends where its stop does, facing along the path.
    if (!walk.stopsSoon) {
        if (!walk.route.points.empty()) {
            const auto& [endX, endY] = walk.route.points.back();
            sim.x = static_cast<std::int32_t>(std::lround(endX * 65536.0f));
            sim.y = static_cast<std::int32_t>(std::lround(endY * 65536.0f));
        }
        faceHeading(sim, walk.endHeading);
    }
    endWalk(sim, walk, now);
    walk.arrived = true;
    return true;
}

// A turn on the spot within a walk, as Turn Body Towards turns: the turn clip plays and my
// facing follows its root. It is true once I face the turn's end. Facings are compass directions, so a
// turn is 45 degrees or more and has a clip.
bool Execution::turnOnTheSpot(SimObject& sim, Walking& walk, double now) {
    Walking::Turn& turn = *walk.turn;
    if (!turn.started) {
        turn.started = true;
        const auto clip = turnClipFor(sim, turn.from, turn.to);
        const auto& lengths = world().animationLengths();
        const auto length = clip && lengths ? lengths(clip->name) : std::nullopt;
        if (!length) {
            faceHeading(sim, turn.to);
            return true;
        }
        PlayingAnimation play;
        play.name = clip->name;
        play.startMs = now;
        play.speed = kTurnInPlaceSpeed;
        play.lengthMs = *length / kTurnInPlaceSpeed;
        play.flipped = clip->mirrored;
        play.baseHeading = turn.from;
        // It fades in and out over the walk's fades, cut to fit a short turn.
        const AnimateFades fades = animateFades(play.lengthMs, true, true);
        play.fades = true;
        play.fadeInMs = fades.inMs;
        play.fadeOutMs = fades.outMs;
        sim.animation = std::move(play);
        faceHeading(sim, turn.from);
        return false;
    }
    // Over as its clip starts fading out, as Turn Body Towards is. The clip fades out under what follows.
    if (!sim.animation || sim.animation->fadingOut(now)) {
        faceHeading(sim, turn.to);
        return true;
    }
    if (const auto& turns = world().animationTurns()) {
        const PlayingAnimation& clip = *sim.animation;
        if (const auto root = turns(clip.name, static_cast<float>((now - clip.startMs) * clip.speed))) {
            faceHeading(sim, turn.from + (clip.flipped ? -*root : *root));
        }
    }
    return false;
}

// The walk set's clips for my age and sex, as the planner reads them.
std::optional<LocoClip> Execution::locoClip(const std::string& name) {
    const auto& clips = world().locoClips();
    if (!clips || name.empty()) {
        return std::nullopt;
    }
    if (auto clip = clips(name)) {
        return clip;
    }
    const auto adult = adultClipFor(name);
    return adult.empty() ? std::nullopt : clips(adult);
}

// Assign Locomotion Animations. Operand word 0 takes all my pushed walk sets off (0), takes the
// newest off (1), or pushes set n (2 and up): lines (n - 2) * 6 to (n - 2) * 6 + 5 of string table
// 0x84, a walk's three and a run's. Operand byte 2 picks whose table: the code owner's semi-global
// code (bit 1), the global code (bit 2), else the code owner's own. With bit 0 the set outlives a
// reset while I am in a container. A Sim holds 9 pushed sets at most.
bool Execution::assignLocomotion(const bhav::Instruction& in, const Frame& f) {
    constexpr std::uint8_t kStaysInContainer = 0x01, kSemiGlobal = 0x02, kGlobal = 0x04;
    constexpr std::size_t kLinesPerSet = 3;
    constexpr std::uint16_t kWalkSetStrings = 0x84;
    SimObject& sim = me();
    if (!sim.isPerson()) {
        throw Stop{Outcome::Error, "only a Sim has walk animations", hex(sim.definition.guid(), 8)};
    }
    const auto& o = in.operands;
    const unsigned mode = o[0] | o[1] << 8;
    if (mode == 0) {
        sim.walkSets.clear();
        sim.forgetRemovedWalkEntry();
        return true;
    }
    if (mode == 1) {
        if (sim.walkSets.empty()) {
            throw Stop{Outcome::Error, "no pushed walk animations to take off", ""};
        }
        sim.walkSets.pop_back();
        sim.forgetRemovedWalkEntry();
        return true;
    }
    if (sim.walkSets.size() >= kMostPushedWalkSets) {
        throw Stop{Outcome::Error, "too many walk animations pushed", ""};
    }
    const std::uint32_t group = (o[2] & kSemiGlobal) ? code_.semiGlobalGroup(f.codeOwner) : (o[2] & kGlobal) ? kGlobalGroup : ownTexts(f);
    const std::size_t first = (mode - 2) * 2 * kLinesPerSet;
    PushedWalkSet set;
    set.staysInContainer = (o[2] & kStaysInContainer) != 0;
    for (std::size_t i = 0; i < 2 * kLinesPerSet; ++i) {
        set.parts[i / kLinesPerSet].lines[i % kLinesPerSet] = code_.dataName(group, kWalkSetStrings, first + i).value_or("");
    }
    sim.walkSets.push_back(std::move(set));
    sim.walkEntry = sim.newestWalkEntry() + 1;
    return true;
}

// The walk set I walk by (see World::walkSetOf), reading the game's default pet set the first time a
// pet needs it.
const WalkSet* Execution::walkSetFor(const SimObject& sim) {
    constexpr std::uint16_t kWalkSetStrings = 0x84;
    constexpr std::size_t kFirstPetLine = 6;
    if (sim.walkSets.empty() && !world().petWalkLines()) {
        WalkSetLines lines;
        for (std::size_t i = 0; i < lines.size(); ++i) {
            lines[i] = code_.dataName(kGlobalGroup, kWalkSetStrings, kFirstPetLine + i).value_or("");
        }
        world().setPetWalkLines(std::move(lines));
    }
    return world().walkSetOf(sim);
}

// The clips of the walk set I walk by: my newest pushed one, or a pet's default one. None without.
std::vector<LocoClip> Execution::pushedWalkSet(const SimObject& sim) {
    const WalkSet* set = walkSetFor(sim);
    if (set == nullptr) {
        return {};
    }
    return walkSetClips(*set, sim.personData[kLifeStagePersonData], sim.personData[kGenderPersonData], world().locoClips(),
                        sim.personData[kSpeciesPersonData]);
}

std::vector<LocoClip> Execution::ownStyleOverlays(const SimObject& sim) {
    constexpr std::uint16_t kWalkSetStrings = 0x84;
    constexpr std::size_t kOverlayLine = 2;
    const WalkSetLines lines{code_.dataName(kGlobalGroup, kWalkSetStrings, kOverlayLine).value_or(""), "", ""};
    return walkSetClips(lines, sim.personData[kLifeStagePersonData], sim.personData[kGenderPersonData], world().locoClips());
}

// The turn-in-place clip for my turn, from my pushed walk set when I have one.
std::optional<TurnClip> Execution::turnClipFor(const SimObject& sim, float start, float end) {
    const auto set = pushedWalkSet(sim);
    return set.empty() ? turnClip(start, end, sim.personData[kLifeStagePersonData]) : walkSetTurn(set, start, end);
}

// The pose my walk settles into, from my pushed walk set when I have one.
std::string Execution::walkPoseFor(const SimObject& sim) {
    return settlePose(walkSetFor(sim), sim.personData[kLifeStagePersonData], sim.personData[kGenderPersonData], world().locoClips(),
                      sim.personData[kSpeciesPersonData]);
}

namespace {

// The walk set's fastest walk loop speed.
float topLoopSpeed(const std::optional<LocoClip>& loopShort, const std::optional<LocoClip>& loop) {
    const float top = std::max(loopShort ? loopShort->speed : 0.0f, loop ? loop->speed : 0.0f);
    return top > 0 ? top : kFallbackLoopSpeed;
}

// Each walk style's share of my walk loop, from person data in percent (each taken within 0-100):
// 0x70 and 0x71 are the two plain walks', 0x72 names a personality style (2-19) that takes 0x73,
// and 0x74 a mood style (2-19) that gets 0x75 on top, coming off all the others.
std::array<float, 20> walkStyleShares(const SimObject& sim) {
    constexpr std::size_t kPlain = 0x70, kPersonality = 0x72, kPersonalityShare = 0x73, kMood = 0x74, kMoodShare = 0x75;
    const auto percent = [&](std::size_t at) { return std::clamp(sim.personData[at] * 0.01f, 0.0f, 1.0f); };
    std::array<float, 20> shares{};
    const float mood = percent(kMoodShare), rest = 1 - mood;
    shares[0] = percent(kPlain) * rest;
    shares[1] = percent(kPlain + 1) * rest;
    const int personality = sim.personData[kPersonality], moodStyle = sim.personData[kMood];
    if (personality >= 2 && personality < static_cast<int>(shares.size())) {
        shares[static_cast<std::size_t>(personality)] = percent(kPersonalityShare) * rest;
    }
    if (moodStyle >= 2 && moodStyle < static_cast<int>(shares.size())) {
        shares[static_cast<std::size_t>(moodStyle)] += mood;
    }
    return shares;
}

} // namespace

// A start's or stop's clips: the short one, mixed with the long one.
std::optional<LocoPair> Execution::locoPair(const std::optional<WalkTurnClips>& names) {
    if (!names) {
        return std::nullopt;
    }
    const auto shortOne = locoClip(names->shortOne), full = locoClip(names->full);
    if (!shortOne && !full) {
        return std::nullopt;
    }
    LocoPair pair;
    pair.clip = shortOne ? *shortOne : *full;
    if (shortOne && full) {
        pair.alt = *full;
    }
    pair.mirrored = names->mirrored;
    return pair;
}

// How far along the walk each door's Portal tree runs: where the path comes closest to the door's
// entry point, less what the Sim covers in 0.42 seconds at `speed` (tiles per millisecond), and not
// before the walk starts. The speed is the walk loop's, or a single step's own.
static void doorsAlong(Walking& walk, float speed) {
    constexpr float kDoorLeadMs = 420;
    walk.doorsAt.clear();
    walk.doorsRun = 0;
    float along = 0;
    for (const StairCrossing& door : walk.route.doors) {
        if (door.at >= walk.route.points.size()) {
            walk.doorsAt.push_back(std::numeric_limits<float>::max());
            continue;
        }
        const auto& p = walk.route.points[door.at];
        along = walk.path.nearest(p.first, p.second, along);
        walk.doorsAt.push_back(std::max(0.0f, along - kDoorLeadMs * std::max(0.0f, speed)));
    }
}

// Plans my walk along its route: its path from my facing to the slot's facing (else the way the
// route's last stretch runs), started and stopped by the clips that turn from my facing onto the
// path and from the path's way at its end into the facing I end in.
void Execution::planWalkFor(const SimObject& sim, Walking& walk) {
    walk.stopped = false;
    walk.stopsSoon = false;
    walk.leadInRun = false;
    if (walk.pause) {
        walk.pause->stopAsked = false;
    }
    const auto& points = walk.route.points;
    const float facing = sim.heading ? *sim.heading : compassHeading(sim.data[kDirectionField]);
    float in = facing;
    for (std::size_t i = points.size(); i >= 2; --i) {
        const auto& a = points[i - 2];
        const auto& b = points[i - 1];
        if (std::hypot(b.first - a.first, b.second - a.second) > kWalkSliver) {
            in = std::atan2(-(b.second - a.second), b.first - a.first);
            break;
        }
    }
    const std::int16_t lifeStage = sim.personData[kLifeStagePersonData];
    // From where I stand along the route's points, each once (a point repeated adds no stretch).
    std::vector<std::pair<float, float>> way{{walk.fromX, walk.fromY}};
    for (std::size_t i = 1; i < points.size(); ++i) {
        if (std::hypot(points[i].first - way.back().first, points[i].second - way.back().second) > kSamePoint) {
            way.push_back(points[i]);
        }
    }
    if (way.size() == 1 && points.size() > 1) {
        way.push_back(points.back());
    }
    // My pushed walk set's clips, else my own set's.
    const auto set = pushedWalkSet(sim);
    const auto stepsAt = [&](float angle) { return set.empty() ? stepClips(angle, lifeStage) : walkSetTurnClips(set, kStepCategory, 0, angle); };
    const auto starts = [&](float from, float to) { return set.empty() ? walkStartClips(from, to, lifeStage) : walkSetTurnClips(set, kStartCategory, from, to); };
    const auto stops = [&](float from, float to) { return set.empty() ? walkStopClips(from, to, lifeStage) : walkSetTurnClips(set, kStopCategory, from, to); };
    // Short routes may turn on the spot before or after the walk (see routeShape).
    const auto stepNames = stepsAt(0);
    const bool hasSteps = stepNames && locoClip(stepNames->full);
    const RouteShape shape = routeShape(way, facing, walk.route.facing ? compassHeading(*walk.route.facing) : in, hasSteps);
    if (std::abs(wrapAngle(shape.turnTo - facing)) > kSameHeading) {
        walk.turn = Walking::Turn{facing, shape.turnTo};
    }
    walk.turnAfter = shape.turnAfter;
    walk.shortWalk = shape.straight;
    const float facingThen = shape.walkFrom;
    walk.endHeading = shape.walkTo;
    walk.startHeading = facingThen;
    walk.goesOn = walk.goesOn && !walk.turn;
    const bool goesInto = walk.ahead && !walk.route.stairs.empty() && !walk.turnAfter &&
                          portalPace(code_, world(), walk.route.stairs.front().entryPart, walk.route.stairs.front().entrySlot).into;
    walk.path = WalkPath(way, facingThen, walk.endHeading, shape.straight);
    float onto = facingThen;
    if (const WalkedTo first = walkPoint(walk, kWalkSliver); first.heading) {
        onto = *first.heading;
    }
    if (const WalkedTo end = walkPoint(walk, std::max(0.0f, walk.path.length() - kWalkSliver)); end.heading) {
        in = *end.heading;
    }
    const std::int16_t stage = sim.personData[kLifeStagePersonData], gender = sim.personData[kGenderPersonData];
    WalkPlanInput input;
    input.length = walk.path.length();
    // A short straight move that keeps my facing is a step.
    if (!points.empty() && !walk.goesOn && !goesInto) {
        const float dx = points.back().first - walk.fromX, dy = points.back().second - walk.fromY;
        if (takesStep(input.length, std::hypot(dx, dy), walk.endHeading - facingThen)) {
            const auto clipAt = [&](float angle) -> std::optional<StepClip> {
                const auto names = stepsAt(angle);
                auto clips = locoPair(names);
                return clips ? std::optional<StepClip>(StepClip{*clips, names->turn}) : std::nullopt;
            };
            const auto& scale = world().simScale();
            const float move = wrapAngle(std::atan2(-dy, dx) - facingThen);
            const auto inPlace = set.empty() ? locoClip(stepInPlaceClip(stage)) : walkSetClip(set, kStepInPlaceCategory);
            if (auto step = planStep(input.length, move, scale ? scale(sim.id) : 1.0f, clipAt, inPlace)) {
                walk.plan = std::move(*step);
                doorsAlong(walk, walk.plan.speed.front().from);
                return;
            }
        }
    }
    // A walk from standing begins on foot 0.5, or on the foot the last clip or walk left forward. At a stair
    // it is in its loop, a sixth of the cycle after either foot.
    constexpr float kAfterFirstFoot = 1.0f / 6, kAfterOtherFoot = 2.0f / 3;
    float foot = startAfterLast(sim, walk, world().clockMs()).carriesFoot ? sim.lastFoot : 0.5f;
    if (walk.goesOn) {
        const bool first = sim.lastFoot < 0.25f;
        input.goesOn = WalkThrough{first ? kAfterFirstFoot : kAfterOtherFoot, 0};
        foot = first ? 0.5f : 0.0f;
    } else {
        // A walk that ended inside its loop leaves a phase between the feet. The next foot down counts.
        foot = foot > 0 && foot <= 0.5f ? 0.5f : 0.0f;
    }
    if (goesInto) {
        input.goesInto = WalkThrough{kAfterFirstFoot, 0};
    }
    const auto turnClips = [&](const std::optional<WalkTurnClips>& names, float foot) -> std::optional<LocoPair> {
        if (!names) {
            return std::nullopt;
        }
        std::vector<LocoClip> clips;
        for (const auto& name : {names->shortOne, names->full, names->shortOtherFoot, names->fullOtherFoot}) {
            if (const auto c = locoClip(name)) {
                clips.push_back(*c);
            }
        }
        return turnClipsForFoot(clips, names->turn, foot);
    };
    if (!walk.goesOn) {
        input.start = turnClips(starts(facingThen, onto), foot);
    }
    if (!goesInto) {
        const auto stopNames = stops(in, walk.endHeading);
        input.stop = turnClips(stopNames, foot);
        input.stopOtherFoot = turnClips(stopNames, std::abs(foot - 0.5f));
    }
    const auto loopShort = set.empty() ? locoClip(walkShortClip(stage, gender)) : walkSetClip(set, kLoopCategory);
    const auto loop = set.empty() ? locoClip(walkClip(stage, gender)) : walkSetLongClip(set, kLoopCategory);
    // The walk loop's styles by their shares (see walkStyleShares). A style the set lacks for my age
    // counts for nothing. The walk's speed is their long loops' together. In a pushed set a style's
    // loops are its clips of that style's category, the first the short one.
    const auto shares = walkStyleShares(sim);
    const auto overlays = set.empty() ? ownStyleOverlays(sim) : set;
    float loopSpeed = 0, counted = 0;
    for (std::size_t style = 0; style < shares.size(); ++style) {
        if (style != 0 && !(shares[style] > 0)) {
            continue;
        }
        const int i = static_cast<int>(style);
        const auto category = static_cast<std::uint16_t>(kLoopCategory + kLoopStyleStep * style);
        const auto shortOne = set.empty() ? locoClip(walkStyleClip(stage, gender, i, true)) : walkSetClip(set, category);
        const auto longOne = set.empty() ? locoClip(walkStyleClip(stage, gender, i, false)) : walkSetLongClip(set, category);
        if (!shortOne && !longOne) {
            continue;
        }
        LoopStyle s{{shortOne ? *shortOne : *longOne, std::nullopt, false}, shares[style]};
        if (shortOne && longOne) {
            s.clips.alt = *longOne;
        }
        s.overlay = walkSetClip(overlays, static_cast<std::uint16_t>(kStyleOverlayCategory + style));
        // A style turns with clips of its own only when the set has both a short and a long one.
        const auto curve = static_cast<std::uint16_t>(kCurveCategory + style);
        if (const auto longCurve = walkSetLongClip(set, curve)) {
            s.curve = LocoPair{*walkSetClip(set, curve), *longCurve, false};
        }
        input.loops.push_back(s);
        loopSpeed += s.share * (longOne ? longOne->speed : shortOne->speed);
        counted += s.share;
    }
    // The set's speeds: its fastest walk loop, and its fastest start or stop that doesn't turn.
    const float topLoop = topLoopSpeed(loopShort, loop);
    float topStraight = 0;
    for (const auto& names : {starts(0, 0), stops(0, 0)}) {
        if (names) {
            for (const auto& name : {names->shortOne, names->full}) {
                if (const auto c = locoClip(name)) {
                    topStraight = std::max(topStraight, c->speed);
                }
            }
        }
    }
    if (!(topStraight > 0)) {
        topStraight = kFallbackStraightShare * topLoop;
    }
    const float loopSpeedNow = counted > 0 && loopSpeed > 0 ? loopSpeed / counted : loop && loop->speed > 0 ? loop->speed : topLoop;
    input.speed = walkSpeed(loopSpeedNow, input.length);
    if (walk.goesOn || goesInto) {
        const StairSpeeds stairs = stairSpeeds(sim);
        const auto speeds = walkThroughSpeeds(loopSpeedNow, input.length, walk.goesOn ? std::optional(stairs.onward) : std::nullopt,
                                              goesInto ? std::optional(stairs.into) : std::nullopt);
        input.speed = speeds.walk;
        if (input.goesOn) {
            input.goesOn->speed = speeds.start;
        }
        if (input.goesInto) {
            input.goesInto->speed = speeds.end;
        }
    }
    input.topLoopSpeed = topLoop;
    input.topStraightSpeed = topStraight;
    if (const auto& scale = world().simScale()) {
        input.scale = scale(sim.id);
    }
    walk.plan = planWalk(input);
    doorsAlong(walk, loopSpeedNow);
}

// The walk's part at `walked` tiles, and its clip as my animation (for scripts, as the walk is
// drawn from the plan itself): the start, the walk loop, or the stop.
void Execution::followWalk(SimObject& sim, Walking& walk, float walked, double now) {
    using Kind = WalkSegment::Kind;
    const WalkSegment* part = nullptr;
    for (const auto& s : walk.plan.segments) {
        if ((s.kind == Kind::Start && walked < s.end) || ((s.kind == Kind::Stop || s.kind == Kind::Step) && walked >= s.start)) {
            part = &s;
            break;
        }
    }
    if (part == nullptr) {
        for (const auto& s : walk.plan.segments) {
            if (s.kind == Kind::Loop) {
                part = &s;
            }
        }
    }
    const Walking::Phase phase = !part ? Walking::Phase::Walk
                               : part->kind == Kind::Start ? Walking::Phase::Start
                               : part->kind == Kind::Stop || part->kind == Kind::Step ? Walking::Phase::Stop
                                                           : Walking::Phase::Walk;
    if (sim.animation && phase == walk.phase && sim.animation->startMs >= walk.startMs) {
        return;
    }
    walk.phase = phase;
    if (part == nullptr) {
        return;
    }
    const LocoClip& clip = part->clips.alt ? *part->clips.alt : part->clips.clip;
    PlayingAnimation play;
    play.name = clip.name;
    play.startMs = now;
    play.lengthMs = clip.lengthMs;
    play.flipped = part->clips.mirrored;
    play.loops = part->kind == Kind::Loop;
    play.baseHeading = sim.heading ? *sim.heading : compassHeading(sim.data[kDirectionField]);
    if (part->kind == Kind::Step) {
        // Turned by the step's direction, as the walk draws it (see WalkPose::turn).
        *play.baseHeading += part->clips.mirrored ? -clip.rootTurn : clip.rootTurn;
    }
    sim.animation = play;
}

// At the walk's end my animation holds the stop's last pose, played from the way the route's
// last stretch runs (a step's from my facing turned as the step was). Without a stop, it holds the walk's
// standing pose. The walk's clips play out their fade (see SimObject::walkTail).
void Execution::endWalk(SimObject& sim, const Walking& walk, double now) {
    if (!walk.plan.segments.empty()) {
        sim.walkTail = SimObject::WalkTail{walk.plan, walk.startMs, walk.path, sim.level};
    }
    std::vector<WalkPose> poses;
    walkPoses(walk.plan, walk.plan.length, poses);
    const WalkPose* last = nullptr;
    for (const auto& p : poses) {
        if (!p.overlay && (!last || p.weight > last->weight)) {
            last = &p;
        }
    }
    if (last != nullptr && walk.phase == Walking::Phase::Stop) {
        PlayingAnimation hold;
        hold.name = last->clip->name;
        hold.startMs = now - last->clip->lengthMs;
        hold.lengthMs = last->clip->lengthMs;
        hold.flipped = last->mirrored;
        if (walk.plan.keepsFacing) {
            hold.baseHeading = walk.endHeading + last->turn;
        } else if (const WalkedTo end = walkPoint(walk, std::max(0.0f, walk.plan.length - kWalkSliver)); end.heading) {
            hold.baseHeading = *end.heading;
        }
        sim.animation = hold;
        return;
    }
    standAfterWalk(sim, now);
}

// A walk's standing pose as my animation, as a walk without a stop ends.
void Execution::standAfterWalk(SimObject& sim, double now) {
    const std::string pose = walkPoseFor(sim);
    const auto& lengths = world().animationLengths();
    if (const auto length = !pose.empty() && lengths ? lengths(pose) : std::nullopt) {
        PlayingAnimation stand;
        stand.name = pose;
        stand.startMs = now;
        stand.lengthMs = *length;
        sim.animation = stand;
    } else if (sim.animation && sim.animation->loops) {
        sim.animation.reset();
    }
}

// A blocked step ends the walk where I stand at once, with no stop clip. A walk whose clips have
// started settles there and then, as an interrupted one does once its stop has played (see
// settleAfterStop). One stopped before it moved me at all only drops its clip. Before the clips start,
// while I still turn on the spot, what I was doing plays on.
void Execution::stopWalk(SimObject& sim, Walking& walk, double now) {
    const bool walkClips = alongPlan(walk);
    walk.stopped = true;
    sim.lastClip.reset();
    if (walkClips) {
        if (hasMoved(sim, walk)) {
            sim.walkSettledMs = now;
        }
        sim.animation.reset();
    }
}

// My route is interrupted while I walk: the walk is told to stop soon (see stopSoon) and the
// route ends once it is over. A walk that isn't moving stops where I stand. A turn on the spot
// plays out first.
void Execution::interruptWalk(SimObject& sim, Walking& walk, double now) {
    walk.interrupted = true;
    if (alongPlan(walk)) {
        stopWalkSoon(sim, walk, now);
    }
}

// Tells a walk along its plan to stop soon (see stopSoon). One that isn't moving stops where I stand.
void Execution::stopWalkSoon(SimObject& sim, Walking& walk, double now) {
    const auto& scale = world().simScale();
    const std::int16_t stage = sim.personData[kLifeStagePersonData], gender = sim.personData[kGenderPersonData];
    const auto set = pushedWalkSet(sim);
    const auto stop = locoPair(set.empty() ? walkStopClips(0, 0, stage) : walkSetTurnClips(set, kStopCategory, 0, 0));
    const float topLoop = set.empty() ? topLoopSpeed(locoClip(walkShortClip(stage, gender)), locoClip(walkClip(stage, gender)))
                                      : topLoopSpeed(walkSetClip(set, kLoopCategory), walkSetLongClip(set, kLoopCategory));
    const auto ms = static_cast<float>(std::max(0.0, now - walk.startMs));
    switch (stopSoon(walk.plan, ms, stop, scale ? scale(sim.id) : 1.0f, topLoop)) {
    case StopSoon::Soon: walk.stopsSoon = true; break;
    case StopSoon::AsPlanned: break;
    case StopSoon::Now: stopWalk(sim, walk, now); break;
    }
}

// An interrupted walk that moved and has played out its stop settles as its route ends: once its
// clips have faded, the pose I am in fades out under the walk pose (see kSettlePoseMs). True once
// the route may end.
bool Execution::settleAfterStop(SimObject& sim, Walking& walk, double now) {
    if (!walk.arrived || walk.plan.segments.empty() || walk.plan.length <= 0) {
        return true;
    }
    if (now - walk.startMs < walkFadeOutMs(walk.plan) + walk.plan.fadeOutMs) {
        return false;
    }
    sim.walkSettledMs = now;
    sim.animation.reset();
    return true;
}

Execution::WalkStep Execution::endCutShort(SimObject& sim, Walking& walk, SlotRouteCall& call, double now) {
    if (walk.interrupted) {
        return routeInterrupted(sim);
    }
    walk.refused = false;
    return nextAfterBlock(sim, walk, call, routeFailed(sim, walk, kInterruptedByTree, 0), now);
}

// My route ends interrupted (route result 3), with no failure feedback.
Execution::WalkStep Execution::routeInterrupted(SimObject& sim) {
    if (sim.walking) {
        return endRoute(sim, *sim.walking, false, kInterruptedRoute);
    }
    sim.personData[kRouteResultPersonData] = kInterruptedRoute;
    return WalkStep{WalkStep::Kind::Done, false};
}

// Turn Body Towards (Sims only). Bytes 0-1 pick what to face:
//   0 nothing (true), 1 the camera, 2 the stack object, 3 away from it, 4-11 compass direction (mode - 4),
//   12-18 the current facing turned by 45, 90, 135, -45, -90, -135 or 180 degrees,
//   19, 20 and 21 a target, routing or container slot (byte 5) of the object in byte 2 (owner) and
//   bytes 3-4 (data), 22-24 the same slots faced away from,
//   25 the compass direction in temp 0, 26 temp 0 plus my direction (both read once, as the turn starts).
// Within 22.5 degrees it is true at once. Otherwise my pre-route tree runs (false fails the turn),
// the target is found again and the turn-in-place clip plays (see turnClip), my facing following its
// root each tick. It ends on the nearest 45 degrees as the clip's last 233 ms fade out starts, and my
// post-route tree runs, given 0 and 1. The object to face being gone by then fails the turn. A failed
// turn is false for modes 1-3, else true.
Execution::TurnStep Execution::turnBodyTowards(const bhav::Instruction& in, Frame& f) {
    SimObject& sim = me();
    if (!sim.isPerson()) {
        throw Stop{Outcome::Error, "Turn Body Towards on an object that is not a person", ""};
    }
    const std::size_t frame = thread_.frames.size() - 1;
    const auto startedHere = [&](const auto& s) {
        return s.frame == frame && s.group == f.group && s.tree == f.instance && s.pc == f.pc;
    };
    if (sim.turning && !startedHere(*sim.turning)) {
        sim.turning.reset();
    }
    const auto done = [&](bool turned) {
        const bool failsFalse = sim.turning && sim.turning->failsFalse;
        sim.turning.reset();
        return TurnStep{TurnStep::Kind::Done, turned || !failsFalse};
    };
    // A heading left from an earlier turn counts while my direction still agrees with it.
    const auto currentHeading = [&] {
        const bool headingKept = sim.heading && compassDirection(*sim.heading) == sim.data[kDirectionField];
        return headingKept ? *sim.heading : compassHeading(sim.data[kDirectionField]);
    };
    if (!sim.turning) {
        const auto mode = static_cast<std::uint16_t>(in.operands[0] | in.operands[1] << 8);
        if (mode == 0) {
            return TurnStep{TurnStep::Kind::Done, true};
        }
        std::int16_t direction = 0;
        if (mode == 25) {
            direction = static_cast<std::int16_t>(thread_.temps[0] & 7);
        } else if (mode == 26) {
            direction = static_cast<std::int16_t>((thread_.temps[0] + sim.data[kDirectionField]) & 7);
        }
        const float current = currentHeading();
        const bool failsFalse = mode >= 1 && mode <= 3;
        const auto target = turnTarget(in, f, sim, current, direction);
        if (!target) {
            return TurnStep{TurnStep::Kind::Done, !failsFalse};
        }
        if (std::abs(wrapAngle(*target - current)) <= kNoTurnAngle) {
            return TurnStep{TurnStep::Kind::Done, true};
        }
        sim.turning = Turning{frame, f.group, f.instance, f.pc, mode, direction, current, snapHeading(*target), failsFalse, std::nullopt};
        if (auto step = routeTree(sim, kPreRouteEntry)) {
            return std::move(*step);
        }
        // Without a pre-route tree I only turn while person data 0 is 0.
        if (sim.personData[0] != 0) {
            return done(false);
        }
        sim.turning->preRoute = true;
    }
    if (!sim.turning->preRoute || !*sim.turning->preRoute) {
        return done(false);
    }
    // The post-route tree has returned. A turn that went ahead still fails when the object to face
    // is gone. The tree's own result doesn't count.
    if (sim.turning->postRouteReturned) {
        const bool turned = *sim.turning->turned && turnTarget(in, f, sim, currentHeading(), sim.turning->direction).has_value();
        return done(turned);
    }
    const auto ended = [&](bool turned) {
        sim.turning->turned = turned;
        auto post = routeTree(sim, kPostRouteEntry);
        if (!post) {
            return done(turned);
        }
        post->kind = TurnStep::Kind::PostRoute;
        return std::move(*post);
    };
    const double now = world().clockMs();
    if (sim.animation && startedHere(*sim.animation)) {
        const PlayingAnimation& clip = *sim.animation;
        // The turn is over when its clip starts fading out, as for Animate Sim. The clip plays on to
        // its end as it fades, under whatever comes next.
        if (clip.fadingOut(now)) {
            const float end = sim.turning->end;
            sim.ending = std::move(sim.animation);
            sim.animation.reset();
            faceHeading(sim, end);
            return ended(true);
        }
        if (const auto& turns = world().animationTurns()) {
            if (const auto root = turns(clip.name, static_cast<float>((now - clip.startMs) * clip.speed))) {
                faceHeading(sim, sim.turning->start + (clip.flipped ? -*root : *root));
            }
        }
        return TurnStep{TurnStep::Kind::Wait};
    }
    // The pre-route tree may have moved or turned me, so the turn sets off from where I am now, and
    // without the 22.5-degree test again.
    const float current = currentHeading();
    const auto target = turnTarget(in, f, sim, current, sim.turning->direction);
    if (!target) {
        return ended(false);
    }
    Turning& turning = *sim.turning;
    turning.start = current;
    turning.end = snapHeading(*target);
    const auto clip = turnClipFor(sim, turning.start, turning.end);
    const auto& lengths = world().animationLengths();
    const auto length = clip && lengths ? lengths(clip->name) : std::nullopt;
    if (!length) {
        return done(false);
    }
    PlayingAnimation play;
    play.name = clip->name;
    play.startMs = now;
    play.speed = kTurnInPlaceSpeed;
    play.lengthMs = *length / kTurnInPlaceSpeed;
    play.flipped = clip->mirrored;
    play.fades = true;
    play.fadeOutMs = animateFades(play.lengthMs, false, true).outMs;
    play.baseHeading = turning.start;
    play.frame = frame;
    play.group = f.group;
    play.tree = f.instance;
    play.pc = f.pc;
    sim.animation = std::move(play);
    return TurnStep{TurnStep::Kind::Wait};
}

void Execution::faceHeading(SimObject& sim, float heading) {
    sim.heading = heading;
    sim.data[kDirectionField] = compassDirection(heading);
}

// The heading a turn faces, nullopt when the object to face is gone or off the lot. `direction` is
// what modes 25 and 26 picked.
std::optional<float> Execution::turnTarget(const bhav::Instruction& in, Frame& f, const SimObject& sim, float current,
                                           std::int16_t direction) {
    constexpr float kPi = 3.14159265358979f;
    const auto mode = static_cast<std::uint16_t>(in.operands[0] | in.operands[1] << 8);
    if (mode == 1) {
        const auto camera = world().cameraPoint() ? world().cameraPoint()() : std::nullopt;
        if (!camera) {
            throw Stop{Outcome::Unsupported, "Turn Body Towards needs the camera", ""};
        }
        const double worldDx = (*camera)[1] - sim.y / 65536.0, worldDy = (*camera)[0] - sim.x / 65536.0;
        return static_cast<float>(std::atan2(-worldDx, worldDy));
    }
    if (mode == 2 || mode == 3) {
        const SimObject* target = world().find(f.stackObjectId);
        if (target == nullptr || target->x == kOffLot || target->y == kOffLot) {
            return std::nullopt;
        }
        // An object in a container's slot is faced where that slot holds it.
        const SimObject base = slotGoalBase(world(), code_, *target);
        double tx = base.x, ty = base.y;
        if (mode == 3) {
            tx = 2.0 * sim.x - tx;
            ty = 2.0 * sim.y - ty;
        }
        // The world's x and y are the route's y and x.
        const double worldDx = ty - sim.y, worldDy = tx - sim.x;
        return static_cast<float>(std::atan2(-worldDx, worldDy));
    }
    if (mode >= 4 && mode <= 11) {
        return compassHeading(mode - 4);
    }
    if (mode >= 12 && mode <= 18) {
        constexpr float kTurns[] = {kPi / 4, kPi / 2, 3 * kPi / 4, -kPi / 4, -kPi / 2, -3 * kPi / 4, kPi};
        return current + kTurns[mode - 12];
    }
    if (mode >= 19 && mode <= 24) {
        return slotTurnTarget(in, f, sim);
    }
    if (mode == 25 || mode == 26) {
        return compassHeading(direction);
    }
    throw Stop{Outcome::Error, "Turn Body Towards mode out of range", std::to_string(mode)};
}

// Modes 19-24 of Turn Body Towards: the heading from me to a slot of the object in bytes 2-4.
// 19 and 22 take its target slots, 20 and 23 its routing slots, 21 and 24 its container slots,
// numbered from 0 in the SLOT resource's order. 22-24 face away. A slot number the object doesn't
// have is error 0x1B.
std::optional<float> Execution::slotTurnTarget(const bhav::Instruction& in, Frame& f, const SimObject& sim) {
    constexpr float kPi = 3.14159265358979f;
    const auto mode = static_cast<std::uint16_t>(in.operands[0] | in.operands[1] << 8);
    const std::int16_t id = read(in.operands[2], static_cast<std::uint16_t>(in.operands[3] | in.operands[4] << 8), f);
    const SimObject* owner = world().find(id);
    if (owner == nullptr || owner->x == kOffLot || owner->y == kOffLot) {
        return std::nullopt;
    }
    const ObjectType* type = code_.objectType(owner->definition.guid());
    const std::vector<slot::Entry>* slots = nullptr;
    if (type != nullptr) {
        slots = mode == 19 || mode == 22 ? &type->targetSlots : mode == 20 || mode == 23 ? &type->routingSlots : &type->containerSlotEntries;
    }
    const std::size_t index = in.operands[5];
    if (slots == nullptr || index >= slots->size()) {
        throw Stop{Outcome::Error, "Slot number out of range", std::to_string(index)};
    }
    const slot::Entry& entry = (*slots)[index];
    // The slot is measured from where the object is, in a container's slot if it is held in one.
    const SimObject base = slotGoalBase(world(), code_, *owner);
    const auto joints = slotJoints(*owner, entry, type->group);
    const auto spot = routingSlotTarget(base, entry, joints.empty() ? std::nullopt : joints.front());
    if (!spot) {
        return std::nullopt;
    }
    // The world's x and y are the route's y and x.
    const double worldDx = static_cast<double>(spot->y) - sim.y, worldDy = static_cast<double>(spot->x) - sim.x;
    const auto heading = static_cast<float>(std::atan2(-worldDx, worldDy));
    return mode >= 22 ? heading + kPi : heading;
}

std::optional<Execution::TurnStep> Execution::routeTree(const SimObject& sim, std::size_t entry) {
    const ObjectType* type = code_.objectType(sim.definition.guid());
    const auto* functions = type ? code_.objectFunctions(*type) : nullptr;
    if (functions == nullptr || entry >= functions->size() || (*functions)[entry].action == 0) {
        return std::nullopt;
    }
    TurnStep step{TurnStep::Kind::PreRoute};
    step.instance = (*functions)[entry].action;
    step.group = groupFor(step.instance, sim.group);
    step.code = code_.behavior(step.group, step.instance);
    if (!step.code) {
        throw Stop{Outcome::MissingCode, "BHAV not found", hex(step.group, 8) + " " + hex(step.instance, 4)};
    }
    return step;
}

// The goal check (OBJf entry 0x27) of the object my walking tree runs on, if it has one, to run on my
// stack with that tree's stack object, or me when that is gone. It is given my route's slot and its
// goal's joint (person data 0x25 and 0x26), the seat it goes to (0 for a standing spot), and the path
// still to walk in hundredths of a tile, measured flat to the route's goal over every stair ahead.
// `remaining` is what is left of this stretch.
std::optional<Execution::WalkStep> Execution::goalCheck(SimObject& sim, const Frame& f, float remaining) {
    const SimObject* on = world().find(f.runningOnId);
    if (on == nullptr || !sim.walking) {
        return std::nullopt;
    }
    auto tree = routeTree(*on, kGoalCheckEntry);
    if (!tree) {
        return std::nullopt;
    }
    WalkStep step{WalkStep::Kind::GoalCheck};
    step.group = tree->group;
    step.instance = tree->instance;
    step.code = std::move(tree->code);
    step.codeOwner = on->group;
    step.stackObject = world().find(f.stackObjectId) != nullptr ? f.stackObjectId : sim.id;
    const Walking& walk = *sim.walking;
    if (walk.ahead && !walk.route.points.empty()) {
        remaining += distanceLeft(walk.ahead->points, 0, walk.route.points.back().first, walk.route.points.back().second);
    }
    const auto hundredths = static_cast<std::int16_t>(std::clamp(remaining * 100.0f, 0.0f, 32767.0f));
    step.args = {sim.personData[kRouteSlotPersonData], sim.personData[kRouteJointPersonData], walk.route.goalObject, hundredths};
    sim.walking->checking = true;
    sim.walking->goalCheck.reset();
    return step;
}

// Get Distance To: the distance from an object to the stack object, in tiles (a level counts as
// 10), into a temp. Operands:
//   bytes 0-1  temp index (0-7)
//   byte 2     bit 0: the object is (owner byte 3, data bytes 4-5), else my object data 0x0B
//   byte 6     bit 1: in hundredths of a tile
bool Execution::getDistanceTo(const bhav::Instruction& in, Frame& f) {
    const auto& o = in.operands;
    const auto temp = static_cast<std::int16_t>(o[0] | o[1] << 8);
    if (temp < 0 || temp >= static_cast<std::int16_t>(kTempCount)) {
        throw Stop{Outcome::Error, "temporary reference out of range", std::to_string(temp)};
    }
    const std::int16_t fromId = (o[2] & 0x01) ? read(o[3], static_cast<std::uint16_t>(o[4] | o[5] << 8), f)
                                              : read(owner::kMyData, 0x0B, f);
    const SimObject* from = world().findIncludingRemoved(fromId);
    const SimObject* to = world().findIncludingRemoved(stackObject());
    if (from == nullptr || to == nullptr) {
        throw Stop{Outcome::Error, "could not find object reference",
                   std::to_string(from == nullptr ? fromId : stackObject())};
    }
    float distance = objectDistance(*from, *to);
    if (o[6] & 0x02) {
        distance *= 100.0f;
    }
    thread_.temps[static_cast<std::size_t>(temp)] = static_cast<std::int16_t>(static_cast<int>(distance));
    return true;
}

// Get Direction To: the direction from an object to the stack object. Operands:
//   bytes 0-1, byte 2  result (data, owner)
//   byte 4             bit 0: the object is (owner byte 5, data bytes 6-7), else my object data 0x0B
//   byte 8             bit 1: in degrees (0-359), else one of 8 directions (0-7)
bool Execution::getDirectionTo(const bhav::Instruction& in, Frame& f) {
    const auto& o = in.operands;
    const bool explicitObject = (o[4] & 0x01) != 0;
    const std::int16_t fromId = explicitObject ? read(o[5], static_cast<std::uint16_t>(o[6] | o[7] << 8), f)
                                               : read(owner::kMyData, 0x0B, f);
    const SimObject* from = world().findIncludingRemoved(fromId);
    if (from == nullptr) {
        throw Stop{Outcome::Error, "could not find object reference", std::to_string(fromId)};
    }
    const SimObject& to = stackData();
    const float dx = static_cast<float>(to.x) / 65536.0f - static_cast<float>(from->x) / 65536.0f;
    const float dy = static_cast<float>(to.y) / 65536.0f - static_cast<float>(from->y) / 65536.0f;
    std::int16_t result = 0;
    if (o[8] & 0x02) {
        constexpr float kDegreesPerRadian = 360.0f / 6.2831853f;
        const auto degrees = static_cast<int>(std::atan2(dy, dx) * kDegreesPerRadian + 90.0f);
        result = static_cast<std::int16_t>((degrees + 360) % 360);
    } else {
        result = octant(dx, dy);
    }
    write(o[2], static_cast<std::uint16_t>(o[0] | o[1] << 8), f, result);
    return true;
}

// A portal's check is the Portal function's (OBJf entry 15) check tree of the part at the way's
// start, run at once on the Sim with that part as stack object. It is given the way's two rooms, the
// levels and the parts of its two ends, their routing slots and 1, and leaves the Sim's temps as they
// were. A part without that check tree closes the way.
std::set<std::int16_t> Execution::accessibleRooms(SimObject& sim) {
    constexpr std::size_t kPortalFunction = 15, kRoomField = 0x1D;
    const RoomGraph graph = roomGraph(world(), code_, world().roomJoiningWalls());
    return reachableRooms(graph, world(), sim.data[kRoomField], [&](const RoomLink& link) {
        SimObject* part = world().find(link.from.part);
        const ObjectType* type = part != nullptr ? code_.objectType(part->definition.guid()) : nullptr;
        const auto* functions = type != nullptr ? code_.objectFunctions(*type) : nullptr;
        if (functions == nullptr || kPortalFunction >= functions->size() || (*functions)[kPortalFunction].check == 0 ||
            !runOnObject) {
            return false;
        }
        const std::array<std::int16_t, 9> params{
            static_cast<std::int16_t>(link.fromRoom), static_cast<std::int16_t>(link.toRoom),
            static_cast<std::int16_t>(link.from.level), static_cast<std::int16_t>(link.to.level),
            link.from.part, link.to.part,
            static_cast<std::int16_t>(link.from.slot), static_cast<std::int16_t>(link.to.slot), 1};
        const auto temps = sim.thread.temps;
        const bool open = runOnObject(sim, type->group, (*functions)[kPortalFunction].check, part->id, params).outcome == Outcome::True;
        sim.thread.temps = temps;
        return open;
    });
}

} // namespace ts2::sim::vm_detail
