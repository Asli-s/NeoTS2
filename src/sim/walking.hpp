#pragma once

#include "sim/boxed.hpp"
#include "sim/walk_path.hpp"
#include "sim/walk_plan.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ts2::sim {

// A stair on the way: the Sim walks to points[at] (its entry), the stair's Portal tree climbs it, and
// the walk goes on from points[at + 1] (its exit). Levels count from 1 (the ground).
struct StairCrossing {
    std::size_t at = 0;
    std::int16_t entryPart = 0, exitPart = 0;
    std::int32_t entrySlot = 0, exitSlot = 0;
    int entryLevel = 1, exitLevel = 1;
    std::optional<std::int16_t> entryFacing;  // the entry slot's facing, which the walk there ends in
    // A door's two ends (route coordinates), where its Portal tree's rooms are read.
    std::pair<float, float> entryAt{0.0f, 0.0f}, exitAt{0.0f, 0.0f};
};

// A route for Go To Routing Slot: the points from the Sim's spot to the goal (route coordinates, in
// tiles) and the end facing when the slot gives one. With no points, `failure` is the route result
// (person data 0x3E): 2 path not found, 6 no valid goals, 7 destination occupied.
struct SlotRoute {
    std::vector<std::pair<float, float>> points;
    std::vector<StairCrossing> stairs;  // in the order they are crossed
    // The doors on the way, in the order they are crossed: `at` is the door's entry point, and the
    // entry is the end on the side the Sim comes from. The walk goes through without stopping.
    std::vector<StairCrossing> doors;
    std::optional<std::int16_t> facing;
    std::int16_t failure = 0;
    std::int16_t blocker = 0;  // with failure 15: the object, door or stair in the way
    std::int16_t goalObject = 0;  // the seat of a seat goal reached, else 0
    std::int16_t goalToken = -1;  // the joint of the slot whose spot was reached, else -1
    // For a Sim in a seat: the number of the spot the route starts at (see seatStarts) and its part.
    std::int16_t startSlot = -1;
    std::int16_t startObject = 0;
};

// Where a walk gets along its path.
struct WalkedTo {
    float x = 0, y = 0;
    std::optional<float> heading;  // the way it faces (see turn.hpp), where the path has length
};

// How far it is from (x, y) along the route's points from point `next` to the end.
inline float distanceLeft(const std::vector<std::pair<float, float>>& points, std::size_t next, float x, float y) {
    float left = 0;
    for (; next < points.size(); ++next) {
        left += std::hypot(points[next].first - x, points[next].second - y);
        x = points[next].first;
        y = points[next].second;
    }
    return left;
}

// Slot numbers from 1000 up name global slots, slot n - 1000.
inline constexpr std::int16_t kFirstGlobalSlot = 1000;

// What a route keeps about the Sims and objects in its way. It lasts the whole route: a plan again
// after a block keeps it.
struct RouteBlock {
    // The tree or wait a blocked walk is in.
    // Pause: "CT - Handle Pause Along Route" runs (see Generic Sims Call 0x43), or the tree was missing.
    enum class Step { None, Animation, AskToMove, RouteBlocked, Pause };
    Step step = Step::None;
    std::optional<bool> returned;  // what the tree pushed for `step` returned, unset while it runs
    std::uint16_t tries = 0;       // blocks in a row by the same blocker
    std::int16_t blocker = 0;      // the last one in the way
    std::optional<std::pair<float, float>> lastBlockAt;  // where the Sim stood at the last block
    // Where each Sim on the lot stood when the route was last planned, to tell whether a blocker
    // has moved since.
    struct SimAt {
        std::int16_t id = 0;
        std::int32_t x = 0, y = 0;
    };
    std::vector<SimAt> simsAtPlan;
    // The Sim asked to move and the interaction it was given, cleared once that Sim's route in
    // the interaction ends.
    std::int16_t waitingOn = 0;
    std::uint32_t waitInteraction = 0;
    std::int16_t stepAsides = 0;   // step-aside routes made from this route
    bool steppingAside = false;    // this route is itself a step-aside
    std::int16_t animations = 0;   // "CT - Route Blocked Animation" plays so far
    bool routeBlockedRun = false;  // "CT - Route Blocked" has run on this route
    // Asking the blocker to move: the tick the ask was made, the waiting animations pushed since and
    // the tick of the last one.
    std::optional<std::uint64_t> askedAt;
    std::int16_t waits = 0;
    std::optional<std::uint64_t> lastWaitAt;
};

// Go To Routing Slot in progress: which instruction runs it, the walk as planned (see walk_plan.hpp)
// and where and when it started. The Sim is as far along its route as the plan's speed carries it.
struct Walking {
    enum class Phase { Start, Walk, Stop };
    std::size_t frame = 0;
    std::uint32_t group = 0;
    std::uint16_t tree = 0;
    std::uint16_t pc = 0;
    SlotRoute route;
    float fromX = 0, fromY = 0;  // where it started, route coordinates
    WalkPath path;               // from there along the route's points
    double startMs = 0;          // on the world's clock
    WalkPlan plan;
    Phase phase = Phase::Walk;   // the part of the walk the Sim is in
    float endHeading = 0;        // the way the Sim faces once there
    float startHeading = 0;      // the way it faced as the walk started
    // A turn on the spot before or after the walk (see routeShape): from and to, and whether its
    // clip has started.
    struct Turn {
        float from = 0, to = 0;
        bool started = false;
    };
    std::optional<Turn> turn;
    std::optional<float> turnAfter;  // the facing to turn to once the walk is over
    bool shortWalk = false;          // see routeShape
    bool arrived = false;            // the walk is over (a turn after it may still run)
    // A block ended the walk where I stand, as an arrival ends it. It shows no walk until it is
    // planned again.
    bool stopped = false;
    // The route was interrupted, and it ends as interrupted once the walk is over. `stopsSoon`: the
    // walk was cut short to stop soon (see stopSoon) and ends where that stop does.
    bool interrupted = false;
    bool stopsSoon = false;
    bool refused = false;
    // What the Sim's pre-route tree returned (it runs before the walk starts), unset while it runs.
    std::optional<bool> preRoute;
    bool started = false;        // walking (after the pre-route tree)
    // Started inside a post-route or Portal tree: no post-route tree and no failure feedback of its own.
    bool nested = false;
    bool turnOnly = false;       // already at the goal, only turning to its facing
    bool feedback = true;        // a failure runs "CT - Route Failure Feedback" (route flag 0x4000)
    // The slot the first plan chose (owner id, number, global): a plan again after the pre-route
    // tree routes to the same slot, whatever that tree did to the temps.
    std::int16_t slotOwner = 0, slotNumber = 0;
    bool slotGlobal = false;
    // The slot Go To Relative Position made (slotNumber -1): its routing flags, its distance and the
    // end facing (-3 any, -2 facing the object, 0-7 a side), as a save writes it.
    struct MadeSlot {
        std::uint32_t flags = 0;
        float distance = 1.0f;
        std::int8_t facing = -3;
    };
    std::optional<MadeSlot> madeSlot;
    // A route over stairs is walked a stretch at a time: `route` holds the stretch to the next stair's
    // entry, `ahead` the route from that stair's exit on (its stairs counted from there), and the
    // route's facing at the goal waits in `goalFacing` until the last stretch.
    std::optional<SlotRoute> ahead;
    std::optional<std::int16_t> goalFacing;
    bool climbing = false;          // the stair's Portal tree runs on the Sim
    std::optional<bool> climbed;    // what it returned
    bool goesOn = false;
    // The route this one was started inside of: a Portal tree may walk the Sim itself, as an elevator's
    // does to its doors, and the route that runs the tree goes on once it has returned.
    Boxed<Walking> outer;
    // How far along this stretch each door's Portal tree runs (see doorsAlong), and how many have run.
    std::vector<float> doorsAt;
    std::size_t doorsRun = 0;
    bool leadInRun = false;
    // The goal check of the object the walking tree runs on: it runs before the Sim sets off and
    // again as it walks (see Execution::routeChecks), and false ends the walk.
    bool startChecked = false;
    bool checking = false;          // the goal check runs on the Sim
    std::optional<bool> goalCheck;  // what it returned
    // The Sim's Along Route tree runs after each goal check on the way, and false ends the walk.
    bool alongRunning = false;
    std::optional<bool> alongResult;
    // Where the last checks on the way ran: how far along this stretch, and the room and level the Sim
    // was in. None before the first on a newly planned route.
    struct CheckedAt {
        float walked = 0;
        std::int16_t room = 0;
        std::int32_t level = 0;
    };
    std::optional<CheckedAt> checkedAt;
    std::int16_t eyeAttractor = 0;  // the object kept ahead for the Sim to look at (see eyeAttractorSpot)
    RouteBlock block;
    std::optional<double> sweptTo;  // the clock time the look-ahead for other Sims last ran
    // A step-aside in progress: the destination it walks to, and the blocked-route state of the
    // route it stepped aside from, which goes on once the step-aside is over.
    std::int16_t aside = 0;
    std::optional<RouteBlock> outerBlock;
    // A pause asked for by Generic Sims Call 0x43: the object that asked, the three words its pause
    // tree gets, and whether this walk was told to stop soon for it.
    struct Pause {
        std::int16_t caller = 0;
        std::array<std::int16_t, 3> words{};
        bool stopAsked = false;
    };
    std::optional<Pause> pause;
};

// Ends a step-aside: the route it stepped aside from takes up its own blocked-route state again.
// Whether the Sim is moving along its walk plan, and is drawn from it: not turning on the spot,
// not arrived and not stopped by a block.
inline bool alongPlan(const Walking& walk) {
    return walk.started && !walk.turn && !walk.arrived && !walk.stopped;
}

inline bool cutShort(const Walking& walk) {
    return walk.interrupted || walk.refused;
}

inline void endStepAside(Walking& walk) {
    if (walk.outerBlock) {
        walk.block = std::move(*walk.outerBlock);
    }
    walk.outerBlock.reset();
    walk.aside = 0;
}

// Cuts a route at its first stair: `walk.route` becomes the stretch up to the stair's entry, ending
// in the entry slot's facing, and `walk.ahead` the rest from its exit. A route without stairs is
// left whole.
inline void cutAtStair(Walking& walk) {
    SlotRoute& route = walk.route;
    if (route.stairs.empty() || route.stairs.front().at + 1 >= route.points.size()) {
        walk.ahead.reset();
        return;
    }
    const std::size_t cut = route.stairs.front().at + 1;
    SlotRoute rest = route;
    rest.points.erase(rest.points.begin(), rest.points.begin() + static_cast<std::ptrdiff_t>(cut));
    rest.stairs.erase(rest.stairs.begin());
    for (StairCrossing& s : rest.stairs) {
        s.at -= cut;
    }
    std::erase_if(route.doors, [&](const StairCrossing& d) { return d.at >= cut; });
    std::erase_if(rest.doors, [&](const StairCrossing& d) { return d.at < cut; });
    for (StairCrossing& d : rest.doors) {
        d.at -= cut;
    }
    route.points.resize(cut);
    route.stairs.resize(1);
    walk.goalFacing = route.facing;
    route.facing = route.stairs.front().entryFacing;
    rest.facing = walk.goalFacing;
    walk.ahead = std::move(rest);
}

// A Go To Routing Slot whose walk is over, waiting for its post-route or feedback tree. `result` is unset
// while the tree runs.
struct PostRouteWait {
    std::size_t frame = 0;
    std::uint32_t group = 0;
    std::uint16_t tree = 0;
    std::uint16_t pc = 0;
    std::optional<bool> result;
    enum class Runs { PostRoute, Feedback } runs = Runs::PostRoute;
    bool reached = false;
    std::int16_t reason = 0;  // person data 0x3E
    std::int16_t seat = 0;       // the object the walk ends in, else 0
    std::int16_t slotOwner = 0;
    bool feedback = false;
    bool postRoute = false;
};

// Where a walk gets `walked` tiles along its path from where it started.
inline WalkedTo walkPoint(const Walking& walk, float walked) {
    const auto at = walk.path.at(walked);
    return WalkedTo{at.x, at.y, at.heading};
}

} // namespace ts2::sim
