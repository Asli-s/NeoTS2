#pragma once

#include "sim/route_grid.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

// The game's path search over the lot's route grids: A* from the start points to the goals, then
// shortened, giving the waypoints a Sim walks before the path is smoothed. One search runs over every
// level at once, the levels joined where stairs lead from one to another. See
// docs/open-questions.md (Routing) for what is and isn't known of it.
namespace ts2::sim {

// The game's random numbers for routing: a multiplicative generator giving values in [0, 1). The
// game seeds its generators from the clock. Ours take a seed so runs can be repeated.
class RouteRandom {
public:
    explicit RouteRandom(std::uint32_t seed) : state_(seed != 0 ? seed : 1) {}
    double next();
    double uniform(double lo, double hi) { return next() * (hi - lo) + lo; }

private:
    std::uint32_t state_;
};

// The cells the search walks between and which of them touch along an edge, in the order the game
// links them (its search tries neighbours in that order). Four cells alike (one type, costs within
// 0.01, no door and nothing with a changing footprint) are walked as one larger cell, and so on up.
// Built once per grid state. Rebuild it after the grid changes.
struct RouteLinks {
    std::vector<std::vector<int>> of;  // by cell index, empty for cells the search doesn't use
    std::vector<std::uint8_t> whole;   // by cell index: 1 for a cell walked as one, leaves included
    bool stale = false;                // the grid changed since it was built
    static RouteLinks build(const RouteGrid& grid);
    // Builds the links again in place, keeping the lists' storage, as grids change often.
    void rebuild(const RouteGrid& grid);
    // The cell the search uses for a point, -1 outside the grid.
    int cellAt(const RouteGrid& grid, float x, float y) const;
};

// A waypoint's or start's facing when it has none.
constexpr float kNoFacing = -999.0f;

// Levels count from 0 (the ground) here, as the route grids do.
struct RouteStart {
    float x = 0, y = 0;
    int level = 0;
    // The way the path leaves, in radians, and how strongly it keeps to it, 0 to 1.
    float facing = kNoFacing;
    float facingHold = 0;
    std::uint32_t seat = 0;  // the seat it sets off from (see RoutePortal), 0 for the floor
};
struct RouteGoal {
    float x = 0, y = 0;
    float score = 0;  // the highest-scoring goal reached wins
    // A seat goal's seat (0 for a spot to stand on), the joint of its slot it is at, and the facing
    // the Sim takes there.
    std::int16_t object = 0;
    std::int16_t token = -1;
    std::optional<int> facing;
    int level = 0;
    std::uint32_t seat = 0;  // the seat it is in (see RoutePortal), 0 for the floor
};

// A door as one route finds it, by its lead's id: what crossing it costs on top of the floor, which
// sides count its swing areas (the door's object data 0x16 bits 0 and 1 in the game, and a side the
// search walks into is added), and which ways this Sim may not go through it (from side 0, from 1).
// The game asks about each way through a door on its own, so a way listed in `ways` has its own
// refusals and `refused` covers the rest.
struct RouteDoorState {
    struct Way {
        RouteDoor door;
        bool refused[2] = {false, false};
        // When set, whether the way is refused from side 0 or 1 is asked the first time the search
        // tries to cross it that way, as the game asks, and kept for the rest of the search.
        std::function<bool(int from)> ask;
        bool asked[2] = {false, false};
        // The extra cost of this way once it was asked about, read again as the script may change it.
        std::function<float(int from)> costAfterAsk;
        std::optional<float> extra;
    };
    std::uint32_t owner = 0;
    float extra = 1;
    bool active[2] = {false, false};
    bool refused[2] = {false, false};
    std::vector<Way> ways;
};

// LevelEnd is the last point before a change of level (a stair's entry) and LevelStart the first
// after it (its exit).
enum class WaypointKind : std::uint8_t { Plain = 0, LevelEnd = 1, LevelStart = 2, DoorEntry = 3, DoorExit = 4, Start = 5, Goal = 6 };

struct RouteWaypoint {
    float x = 0, y = 0;
    float cost = 0;  // cost of the path up to here
    WaypointKind kind = WaypointKind::Plain;
    // The way a Sim faces at a start, goal or level change that sets one, in radians.
    float facing = kNoFacing;
    // For a start with a facing: how strongly the path leaving it keeps to that facing, 0 to 1.
    float facingHold = 0;
    // How strongly the path here keeps to the way it leaves the start (or a level change) and the way
    // it reaches the goal, 0 to 1. The last rounding passes move a point less the more it is held.
    float startHold = 0, endHold = 0;
    int level = 0;
    int portal = -1;  // at a stair's entry or exit: which of the search's portals
    std::uint32_t door = 0;  // at a door's entry: the door's lead part
};

// What the Sim's own state lets it walk through (person data 0x44): objects (0x02), walls and fences
// (0x04), low objects and fences at no extra cost (0x20), and whether it pays no more on costly
// ground (0x10). Ghosts have these.
struct RoutePassing {
    bool objects = false, walls = false, lowObjects = false, ignoreCosts = false;
    // Set to find what is in the way when no path was found: the search goes through objects and
    // through doors and stairs that refuse the Sim, at a high cost, and gives `blocker` and no path.
    bool findBlocker = false;
};

// What a search for the thing in the way met first.
struct RouteBlocker {
    std::uint32_t owner = 0;         // the object its route items are filed under
    std::optional<RouteDoor> door;   // the way through a door that refuses the Sim
    int portal = -1;                 // or the portal that does
    int from = 0;                    // and the end of either that the game names
};

struct RoutePlan {
    int goal = -1;   // index into the goals
    int start = -1;  // index into the starts
    std::optional<RouteBlocker> blocker;
    std::vector<RouteWaypoint> waypoints;
    // The waypoints after the game's passes over the path (path_passes.hpp): the ones a Sim walks.
    std::vector<RouteWaypoint> walk;
};

// One level of the search: its route grid and how its leaves link.
struct RouteLevel {
    const RouteGrid* grid = nullptr;
    const RouteLinks* links = nullptr;
};

// A way between levels (a stair): its two ends, crossed from end 0 to end 1 (and back when two-way)
// at a flat cost, whatever the distance. Each end links with the leaves under its point and 0.0625
// tiles around it. A refused one can't be crossed. `ask` (if any) says whether the Sim is refused from
// that end. It runs a script, so the search asks it only when it first comes to that end.
struct RoutePortal {
    float x[2] = {0, 0}, y[2] = {0, 0};
    int level[2] = {0, 0};
    bool twoWay = false;
    float cost = 1;
    bool refused = false;
    std::function<bool(int from)> ask;
    std::optional<bool> answers[2];  // what `ask` said, by end
    std::function<float(int from)> costAfterAsk;  // as a door's (see RouteDoorState)
    // An end in a seat (a container slot, by any number but 0) isn't joined to the floor under it. It
    // meets the other ends, starts and goals in the same seat, and the footprint there doesn't count.
    std::uint32_t seat[2] = {0, 0};
};

// More starts or goals than this are a sign of broken data. Such a request finds no path.
constexpr std::size_t kMaxRouteStarts = 64;
constexpr std::size_t kMaxRouteGoals = 256;

// Searches `grid` (one level) from any start to the best goal it can reach: the highest score,
// then the cheapest. The search aims at `aim` (the game passes one point for all goals). `jitter`
// adds the game's small random cost to each first step into a cell. `heuristic` drives the game's
// random estimate. Doors not in `doors` cost 1 to cross and count no swing areas. Nothing when no
// goal can be reached. A pet gives its own facing (radians, as a start's) in `petFacing`: its path
// leaves and arrives along eighths of a turn where a start or goal sets no facing (see RouteHeading).
std::optional<RoutePlan> planRoute(const RouteGrid& grid, const RouteLinks& links, std::span<const RouteStart> starts,
                                   std::span<const RouteGoal> goals, float aimX, float aimY, std::span<const RouteDoorState> doors,
                                   RouteRandom& jitter, RouteRandom& heuristic, const RouteIntersects& intersects = {},
                                   const RoutePassing& passing = {}, std::optional<float> petFacing = std::nullopt);

// The same over several levels (`levels` by level, a missing grid for a level without one) joined by
// `portals`. Starts and goals name their level.
std::optional<RoutePlan> planRoute(std::span<const RouteLevel> levels, std::span<const RoutePortal> portals,
                                   std::span<const RouteStart> starts, std::span<const RouteGoal> goals, float aimX, float aimY,
                                   std::span<const RouteDoorState> doors, RouteRandom& jitter, RouteRandom& heuristic,
                                   const RouteIntersects& intersects = {}, const RoutePassing& passing = {},
                                   std::optional<float> petFacing = std::nullopt);

// The goals a route tries next, as indexes: those not tried yet within 1 of the best score, and after
// two failed searches all that are left. Empty when none is close enough to the best, which counts as
// a failed search too. The first goal's score counts for the best even when it was tried already.
std::vector<int> nextGoalBand(std::span<const RouteGoal> goals, const std::vector<bool>& tried, int failures);

} // namespace ts2::sim
