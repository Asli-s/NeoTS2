#include "sim/route_search.hpp"

#include "sim/path_passes.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <set>
#include <tuple>

namespace ts2::sim {

double RouteRandom::next() {
    state_ *= 0x278DDE6Du;
    return static_cast<std::int32_t>(state_) * (1.0 / 4294967296.0) + 0.5;
}

namespace {

using Cell = RouteGrid::Cell;

// Children touching each side of a cell, low coordinate first: +x, +y, -x, -y.
constexpr int kSideChildren[4][2] = {{0, 2}, {0, 1}, {1, 3}, {2, 3}};

void link(RouteLinks& links, int a, int b) {
    auto& la = links.of[static_cast<std::size_t>(a)];
    if (std::find(la.begin(), la.end(), b) == la.end()) {
        la.push_back(b);
    }
    auto& lb = links.of[static_cast<std::size_t>(b)];
    if (std::find(lb.begin(), lb.end(), a) == lb.end()) {
        lb.push_back(a);
    }
}

// Links `leaf` with every leaf of `side` along the edge they share.
void linkAlong(const RouteGrid& grid, RouteLinks& links, int leaf, int side, int which) {
    if (side < 0) {
        return;
    }
    const Cell& s = grid.cells()[static_cast<std::size_t>(side)];
    if (links.whole[static_cast<std::size_t>(side)]) {
        link(links, leaf, side);
        return;
    }
    for (const int child : kSideChildren[which]) {
        linkAlong(grid, links, leaf, s.children[static_cast<std::size_t>(child)], which);
    }
}

// The neighbour's child touching a cell from one side, or the neighbour itself when it is a leaf.
int touching(const RouteGrid& grid, const RouteLinks& links, int neighbour, int child) {
    if (neighbour < 0) {
        return -1;
    }
    const auto at = static_cast<std::size_t>(neighbour);
    return links.whole[at] ? neighbour : grid.cells()[at].children[static_cast<std::size_t>(child)];
}

// Depth first, children in order. `sides` are the cells next to `cell` (+x, +y, -x, -y), each of its
// size or a larger one walked as one.
void linkCell(const RouteGrid& grid, RouteLinks& links, int cell, const std::array<int, 4>& sides) {
    const Cell& c = grid.cells()[static_cast<std::size_t>(cell)];
    if (links.whole[static_cast<std::size_t>(cell)]) {
        for (int which = 0; which < 4; ++which) {
            linkAlong(grid, links, cell, sides[static_cast<std::size_t>(which)], which);
        }
        return;
    }
    const auto& k = c.children;
    const auto [px, py, mx, my] = sides;
    linkCell(grid, links, k[0], {k[1], k[2], touching(grid, links, mx, 1), touching(grid, links, my, 2)});
    linkCell(grid, links, k[1], {touching(grid, links, px, 0), k[3], k[0], touching(grid, links, my, 3)});
    linkCell(grid, links, k[2], {k[3], touching(grid, links, py, 0), touching(grid, links, mx, 3), k[0]});
    linkCell(grid, links, k[3], {touching(grid, links, px, 2), touching(grid, links, py, 1), k[2], k[1]});
}

// Whether a leaf holds something that keeps it apart from the cells beside it: a doorway's square, a
// door's area or an object with a changing footprint.
bool staysApart(const RouteGrid& grid, const Cell& c) {
    return std::ranges::any_of(c.items, [&](int i) {
        const RouteItem& item = grid.items()[static_cast<std::size_t>(i)];
        return item.dynamic || item.kind == RouteItemKind::Solid || item.kind == RouteItemKind::Area;
    });
}

// Marks the cells under `cell` walked as one (see RouteLinks) and gives the passage of `cell`, the
// passage of its first leaf. `apart` tells whether something keeps it from joining the cells beside it.
RouteGrid::Passage markWhole(const RouteGrid& grid, RouteLinks& links, int cell, bool& apart) {
    constexpr float kSameCost = 0.01f;
    const Cell& c = grid.cells()[static_cast<std::size_t>(cell)];
    if (c.isLeaf()) {
        links.whole[static_cast<std::size_t>(cell)] = 1;
        apart = staysApart(grid, c);
        return grid.passage(c);
    }
    RouteGrid::Passage first;
    bool one = true;
    for (std::size_t i = 0; i < c.children.size(); ++i) {
        bool childApart = false;
        const RouteGrid::Passage p = markWhole(grid, links, c.children[i], childApart);
        first = i == 0 ? p : first;
        one &= !childApart && p.type == first.type && std::abs(p.cost - first.cost) <= kSameCost;
    }
    links.whole[static_cast<std::size_t>(cell)] = one ? 1 : 0;
    apart = !one;
    return first;
}

constexpr float kImpassable = 1.7014117e38f;  // a step at least this costly can't be taken
constexpr float kInset = 0.01f;               // crossing points lie this far inside the cell entered
constexpr float kGoalBand = 0.02f;            // a goal this close to a blocked cell's edge moves across it
constexpr float kGoalNudge = 0.001f;
constexpr double kShorterBy = -9.9999997e-6;  // a shortcut must save more than this
// What a search for the thing in the way pays per tile through an obstacle, and for a door that
// refuses the Sim.
constexpr double kBlockerCost = 1000.0, kRefusedDoorCost = 5000.0;
constexpr int kShorteningPasses = 10;
constexpr int kShorteningSteps = 4000;

float distance(float ax, float ay, float bx, float by) {
    return static_cast<float>(std::hypot(static_cast<double>(ax) - bx, static_cast<double>(ay) - by));
}

class Search {
public:
    Search(std::span<const RouteLevel> levels, std::span<const RoutePortal> portals, float aimX, float aimY,
           std::span<const RouteDoorState> doors, RouteRandom& jitter, RouteRandom& heuristic, const RouteIntersects& intersects,
           const RoutePassing& passing, std::optional<float> petFacing)
        : levels_(levels.begin(), levels.end()), portals_(portals.begin(), portals.end()), aimX_(aimX), aimY_(aimY), jitter_(jitter),
          heuristic_(heuristic), buffers_(buffers()), nodes_(buffers_.nodes), extra_(buffers_.extra), intersects_(intersects),
          passing_(passing), heading_{petFacing.has_value(), petFacing.has_value(), petFacing.value_or(0.0f)},
          base_(buffers_.base), cellLevel_(buffers_.cellLevel) {
        // A search reaches only a few of a lot's tens of thousands of cells, so each cell's node is
        // set up when the search first comes to it (see node), in tables kept between searches.
        cellLevel_.clear();
        for (std::size_t l = 0; l < levels_.size(); ++l) {
            offsets_.push_back(cells_);
            if (levels_[l].grid == nullptr) {
                continue;
            }
            const std::size_t count = levels_[l].grid->cells().size();
            cellLevel_.insert(cellLevel_.end(), count, static_cast<int>(l));
            cells_ += static_cast<int>(count);
        }
        const auto cells = static_cast<std::size_t>(cells_);
        nodes_.resize(cells);
        extra_.resize(std::max(extra_.size(), cells));
        base_.resize(std::max(base_.size(), cells));
        buffers_.stamp.resize(std::max(buffers_.stamp.size(), cells), 0);
        if (++buffers_.generation == 0) {
            std::fill(buffers_.stamp.begin(), buffers_.stamp.end(), 0);
            buffers_.generation = 1;
        }
        generation_ = buffers_.generation;
        for (const RouteDoorState& d : doors) {
            RouteDoorState& state = doors_[d.owner];
            state = d;
            // A broken extra cost (not a finite cost of zero or more) closes the door.
            if (!(std::isfinite(d.extra) && d.extra >= 0)) {
                state.refused[0] = state.refused[1] = true;
                state.ways.clear();
            }
        }
    }

    std::optional<RoutePlan> run(std::span<const RouteStart> starts, std::span<const RouteGoal> goals);

private:
    enum class Kind : std::uint8_t { Cell, Start, Goal, Portal, Seat };
    struct Node {
        Kind kind = Kind::Cell;
        float x = 0, y = 0;  // entry point
        float g = 0, f = 0;  // single precision like the game, whose ties between cells depend on it
        int parent = -1;
        int cell = -1;       // a start's or goal's cell
        int goal = -1;       // a goal's index, or a start's
        float score = 0;
        std::uint8_t state = 0;  // 0 new, 1 open, 2 closed
        bool keep = false;       // the entry point never changes (starts, portal ends)
        double order = 0;        // place among nodes of equal f in the open list
        int level = 0;
        int portal = -1;  // a portal end's portal, its side (0 or 1) and the other end's node
        int side = 0;
        int partner = -1;
    };
    struct Step {
        double cost = 0;
        float x = 0, y = 0;
        std::uint32_t door = 0;  // the door whose line the step crosses
        int enters = -1;         // and the side it enters (-1: none)
    };
    struct Passage {
        int type = 0;
        bool special = false;
        double cost = 0;
        bool passable() const { return special || type < 2; }
    };

    bool isCell(int n) const { return n < cells_; }
    const RouteGrid& gridOf(int cell) const { return *levels_[static_cast<std::size_t>(cellLevel_[static_cast<std::size_t>(cell)])].grid; }
    std::size_t localOf(int cell) const {
        return static_cast<std::size_t>(cell - offsets_[static_cast<std::size_t>(cellLevel_[static_cast<std::size_t>(cell)])]);
    }
    const Cell& cellOf(int cell) const { return gridOf(cell).cells()[localOf(cell)]; }
    // The first leaf of a cell, which has the items the cell is judged by.
    const Cell& leafOf(int cell) const {
        const RouteGrid& grid = gridOf(cell);
        const Cell* c = &grid.cells()[localOf(cell)];
        while (!c->isLeaf()) {
            c = &grid.cells()[static_cast<std::size_t>(c->children[0])];
        }
        return *c;
    }
    // The cell the search uses under a point of a level, -1 for none.
    int leafAt(int level, float x, float y) const {
        if (level < 0 || static_cast<std::size_t>(level) >= levels_.size() || levels_[static_cast<std::size_t>(level)].grid == nullptr ||
            !std::isfinite(x) || !std::isfinite(y)) {
            return -1;
        }
        const RouteLevel& l = levels_[static_cast<std::size_t>(level)];
        const int leaf = l.links->cellAt(*l.grid, x, y);
        return leaf < 0 ? -1 : leaf + offsets_[static_cast<std::size_t>(level)];
    }
    void addPortals();
    int seatNode(std::uint32_t seat, float x, float y, int level);
    bool startLike(int n) const { return !isCell(n); }
    bool reached(int cell) const { return buffers_.stamp[static_cast<std::size_t>(cell)] == generation_; }
    // A cell's node is set up afresh the first time each search asks for it.
    Node& node(int n) {
        const auto at = static_cast<std::size_t>(n);
        if (isCell(n) && !reached(n)) {
            const RouteRect r = cellOf(n).rect();
            Node fresh;
            fresh.x = (r.x0 + r.x1) / 2;
            fresh.y = (r.y0 + r.y1) / 2;
            fresh.level = cellLevel_[at];
            nodes_[at] = fresh;
            extra_[at].clear();
            base_[at].reset();
            buffers_.stamp[at] = generation_;
        }
        return nodes_[at];
    }

    Passage passage(int cell);
    double nodeCost(int n);
    void forEachLink(int n, auto&& f) const;
    bool linked(int a, int b) const;
    void attach(int n, int cell);
    Passage judged(const RouteGrid::Passage& p);
    RouteGrid::Passage basePassage(int cell);
    const RouteItem* doorway(int cell, bool& any) const;
    bool crossing(int cell, float fx, float fy, float tx, float ty, double& extra, Step* out);
    double legCost(int n, int parent, float px, float py, float ex, float ey, Step* out = nullptr);
    Step step(int n, int parent, float px, float py);
    Step cellStep(int c, int parent, float px, float py);
    double heuristicFor(float x, float y, double g);
    void relax(int n, int parent);
    void enqueue(int n, bool improved);
    void shorten(int goal);
    double ontoSpot(int to, int from, float fromX, float fromY);
    void carryGain(int last, int until, double gain);
    void enterAt(int n, int parent, const Step& s);
    bool tryBetween(int goal, int c, int n, int m, int before);
    bool tryStraight(int goal, int c, int n, int from);
    std::optional<RouteBlocker> firstBlocker(std::span<const int> path);
    bool mayPass(int type) const;

    std::vector<RouteLevel> levels_;
    mutable std::vector<RoutePortal> portals_;  // a portal's answers are filled in as it is reached
    std::vector<int> offsets_;    // each level's first cell
    // Per node and cell tables, kept between searches on a thread. A cell's entries count only once
    // its stamp is the search's generation.
    struct Buffers {
        std::vector<Node> nodes;
        std::vector<std::vector<int>> extra;
        std::vector<std::optional<RouteGrid::Passage>> base;
        std::vector<int> cellLevel;
        std::vector<std::uint32_t> stamp;
        std::uint32_t generation = 0;
    };
    static Buffers& buffers() {
        thread_local Buffers kept;
        return kept;
    }
    std::map<int, std::vector<int>> portalCells_;  // the cells each portal end links with
    std::map<std::uint32_t, int> seats_;           // the node of each seat, in seatLinks_ what it links with
    std::map<int, std::vector<int>> seatLinks_;
    float aimX_, aimY_;
    RouteRandom& jitter_;
    RouteRandom& heuristic_;
    int cells_ = 0;
    Buffers& buffers_;
    std::uint32_t generation_ = 0;
    std::vector<Node>& nodes_;
    std::vector<std::vector<int>>& extra_;  // starts and goals linked to each cell, after its leaf links
    // The open nodes as a heap of (f, order, node), lowest first. A node moved or taken out leaves its
    // old entry behind, skipped when it comes up (its order no longer matches).
    std::vector<std::tuple<double, double, int>> open_;
    double front_ = 0, back_ = 0;
    std::map<std::uint32_t, RouteDoorState> doors_;
    const RouteIntersects& intersects_;
    const RoutePassing passing_;
    const RouteHeading heading_;
    std::vector<std::optional<RouteGrid::Passage>>& base_;  // each cell's type and cost, taken once per search
    std::vector<int>& cellLevel_;
    int escape_ = 0;  // while 2 or more: the Sim stands in a blocked cell and may cross cells of up to this type
    bool plainHeuristic_ = false;
};

// The type and cost a cell has for this Sim. A Sim standing inside an obstacle may walk out of it
// through cells of no higher type, at a fixed cost by type. Doing so lowers what it may cross next.
Search::Passage Search::passage(int cell) {
    return judged(basePassage(cell));
}

Search::Passage Search::judged(const RouteGrid::Passage& p) {
    Passage out{p.type, false, p.cost};
    if (escape_ >= 2 && escape_ >= p.type) {
        escape_ = p.type;
        out.special = p.type > 1;
    } else {
        out.special = mayPass(p.type);
    }
    if (out.special) {
        out.cost = passing_.findBlocker ? kBlockerCost : passing_.lowObjects || p.type <= 5 ? 1.0 : p.type <= 7 ? 2.0 : p.type <= 11 ? 3.0 : 4.0;
    } else if (passing_.ignoreCosts && p.type == 0) {
        out.cost = 1.0;
    }
    return out;
}

// Whether what makes a cell this type is something the Sim passes through. Holes in a floor never are.
bool Search::mayPass(int type) const {
    const bool objects = passing_.objects || passing_.findBlocker;
    switch (type / 2) {
    case 1: return objects || passing_.lowObjects;
    case 2: return objects;
    case 4: return objects || passing_.lowObjects;
    case 5: return objects;
    case 6: return passing_.walls || passing_.lowObjects;
    case 7: return passing_.walls;
    default: return false;
    }
}

// A cell's type and cost from its items, with door swing areas on the sides counted active. The game
// takes it once per search, when the cell is first costed: a side made active later only counts in
// cells costed after that.
RouteGrid::Passage Search::basePassage(int cell) {
    node(cell);
    auto& known = base_[static_cast<std::size_t>(cell)];
    if (known) {
        return *known;
    }
    const Cell& c = leafOf(cell);
    RouteGrid::Passage p = gridOf(cell).passage(c, &intersects_);
    if (p.walkable()) {
        const RouteRect r = c.rect();
        for (const int i : c.items) {
            const RouteItem& item = gridOf(cell).items()[static_cast<std::size_t>(i)];
            if (item.kind != RouteItemKind::Area || !item.door) {
                continue;
            }
            const auto d = doors_.find(item.owner);
            if (d != doors_.end() && d->second.active[item.door->side((r.x0 + r.x1) / 2, (r.y0 + r.y1) / 2)]) {
                p.type = std::max(p.type, item.type);
                p.cost = std::max(p.cost, item.cost);
            }
        }
    }
    // A larger cell walked as one that the Sim passes through counts as plain floor at the cost of
    // passing, which a Sim who ignores floor costs then ignores as well.
    if (!cellOf(cell).isLeaf()) {
        if (const Passage whole = judged(p); whole.special) {
            p = {0, static_cast<float>(whole.cost)};
        }
    }
    known = p;
    return p;
}

// The doorway of a cell: its first solid square, when that belongs to a door. `any` tells whether
// the cell has a solid square at all.
const RouteItem* Search::doorway(int cell, bool& any) const {
    any = false;
    for (const int i : cellOf(cell).items) {
        const RouteItem& item = gridOf(cell).items()[static_cast<std::size_t>(i)];
        if (item.kind == RouteItemKind::Solid) {
            any = true;
            return item.door ? &item : nullptr;
        }
    }
    return nullptr;
}

// Whether a leg from (fx, fy) to (tx, ty) crosses the line of the door in `cell`, and if so what that
// adds: the door's extra cost, or a wall's when this Sim may not go that way.
bool Search::crossing(int cell, float fx, float fy, float tx, float ty, double& extra, Step* out) {
    bool any = false;
    const RouteItem* d = doorway(cell, any);
    if (d == nullptr) {
        return false;
    }
    const int from = d->door->side(fx, fy);
    if (from == d->door->side(tx, ty)) {
        return false;
    }
    RouteDoorState& state = doors_[d->owner];
    bool refused = state.refused[from];
    float doorExtra = state.extra;
    for (RouteDoorState::Way& way : state.ways) {
        if (way.door == *d->door) {
            if (way.ask && !way.asked[from]) {
                way.refused[from] = way.ask(from);
                way.asked[from] = true;
                if (way.costAfterAsk) {
                    const float cost = way.costAfterAsk(from);
                    way.refused[from] |= !(std::isfinite(cost) && cost >= 0);
                    way.extra = cost;
                }
            }
            refused = way.refused[from];
            doorExtra = way.extra.value_or(state.extra);
            break;
        }
    }
    extra = !refused ? doorExtra : passing_.findBlocker ? kRefusedDoorCost : std::numeric_limits<double>::max();
    if (out != nullptr) {
        out->door = d->owner;
        out->enters = 1 - from;
    }
    return true;
}

double Search::nodeCost(int n) { return isCell(n) ? passage(n).cost : 1.0; }

void Search::forEachLink(int n, auto&& f) const {
    if (isCell(n)) {
        const auto level = static_cast<std::size_t>(cellLevel_[static_cast<std::size_t>(n)]);
        for (const int m : levels_[level].links->of[localOf(n)]) {
            f(m + offsets_[level]);
        }
        if (reached(n)) {
            for (const int m : extra_[static_cast<std::size_t>(n)]) {
                f(m);
            }
        }
        return;
    }
    const Node& v = nodes_[static_cast<std::size_t>(n)];
    if (v.kind == Kind::Portal) {
        // A portal end: the cells around it, then the other end when the portal may be crossed this way.
        if (const auto cells = portalCells_.find(n); cells != portalCells_.end()) {
            for (const int c : cells->second) {
                f(c);
            }
        }
        RoutePortal& p = portals_[static_cast<std::size_t>(v.portal)];
        if (const auto seat = seats_.find(p.seat[v.side]); seat != seats_.end() && (v.side == 1 || p.twoWay)) {
            f(seat->second);
        }
        if ((v.side == 0 || p.twoWay) && !p.refused) {
            std::optional<bool>& refused = p.answers[v.side];
            if (!refused) {
                refused = p.ask && p.ask(v.side);
                if (p.ask && p.costAfterAsk) {
                    p.cost = p.costAfterAsk(v.side);
                }
            }
            if (!*refused || passing_.findBlocker) {
                f(v.partner);
            }
        }
    } else if (const auto links = seatLinks_.find(n); links != seatLinks_.end()) {
        for (const int m : links->second) {
            f(m);
        }
    } else if (v.cell >= 0) {
        f(v.cell);
    }
}

bool Search::linked(int a, int b) const {
    bool found = false;
    forEachLink(a, [&](int m) { found |= m == b; });
    return found;
}

void Search::attach(int n, int cell) {
    node(n).cell = cell;
    node(cell);
    extra_[static_cast<std::size_t>(cell)].push_back(n);
}

// The cost of the leg from `parent`'s entry point (px, py) to (ex, ey) where `n` is entered. On a
// leg from one cell into the next, the part inside the cell entered costs that cell's cost and the
// rest the parent's.
double Search::legCost(int n, int parent, float px, float py, float ex, float ey, Step* out) {
    if (parent < 0) {
        return 0;
    }
    const Node& to = node(n);
    if (to.kind == Kind::Start) {
        return distance(ex, ey, px, py);
    }
    // Within a seat nothing costs.
    if (to.kind == Kind::Seat || node(parent).kind == Kind::Seat || (to.kind == Kind::Goal && to.cell < 0)) {
        return 0;
    }
    if (to.kind == Kind::Portal) {
        // Across the portal: its flat cost. Onto it from a cell: the distance at that cell's cost.
        if (node(parent).kind == Kind::Portal) {
            const RoutePortal& p = portals_[static_cast<std::size_t>(to.portal)];
            return p.refused || !(std::isfinite(p.cost) && p.cost >= 0) ? std::numeric_limits<double>::max() : p.cost;
        }
        double extra = 0;
        const double cost = nodeCost(parent);
        crossing(parent, px, py, ex, ey, extra, out);
        if (cost > kImpassable || extra > kImpassable) {
            return std::numeric_limits<double>::max();
        }
        return distance(ex, ey, px, py) * cost + extra;
    }
    double extra = 0;
    const auto withDoor = [&](double cost) {
        return cost > kImpassable || extra > kImpassable ? std::numeric_limits<double>::max() : cost + extra;
    };
    if (to.kind == Kind::Goal || startLike(parent)) {
        const int cell = to.kind == Kind::Goal ? to.cell : n;
        const double cost = nodeCost(cell);
        crossing(cell, px, py, ex, ey, extra, out);
        return withDoor(cost > kImpassable ? cost : distance(ex, ey, px, py) * cost);
    }
    // The parent first: stepping out of an obstacle lowers what may be crossed (see passage). When the
    // parent can't be crossed any more, this cell isn't looked at, or the Sim would count as out.
    const double parentCost = nodeCost(parent);
    if (parentCost > kImpassable) {
        return std::numeric_limits<double>::max();
    }
    const double cost = nodeCost(n);
    if (cost > kImpassable) {
        return std::numeric_limits<double>::max();
    }
    const RouteRect p = cellOf(parent).rect();
    double t = 0;
    if (ex > p.x1 && ex != px) {
        t = (ex - p.x1) / (static_cast<double>(ex) - px);
    } else if (ex < p.x0 && ex != px) {
        t = (ex - p.x0) / (static_cast<double>(ex) - px);
    } else if (ey > p.y1 && ey != py) {
        t = (ey - p.y1) / (static_cast<double>(ey) - py);
    } else if (ey < p.y0 && ey != py) {
        t = (ey - p.y0) / (static_cast<double>(ey) - py);
    }
    t = std::clamp(t, 0.0, 1.0);
    // The door of the cell entered first, then the parent's.
    if (!crossing(n, px, py, ex, ey, extra, out)) {
        crossing(parent, px, py, ex, ey, extra, out);
    }
    return withDoor(distance(ex, ey, px, py) * ((1 - t) * parentCost + t * cost));
}

// Where cell `c` is entered from `parent` and at what cost. The cost counts from (px, py), but the
// crossing lies on the line from the parent's own entry point, which differs while the path is
// shortened (see tryBetween).
Search::Step Search::cellStep(int c, int parent, float px, float py) {
    const Node& n = node(c);
    if (parent < 0) {
        return {0, n.x, n.y};
    }
    float x = n.x, y = n.y;
    const RouteRect r = cellOf(c).rect();
    if (n.keep) {
    } else if (startLike(parent)) {
        x = std::clamp(px, r.x0, r.x1);
        y = std::clamp(py, r.y0, r.y1);
    } else {
        const RouteRect p = cellOf(parent).rect();
        const float pcx = (p.x0 + p.x1) / 2, pcy = (p.y0 + p.y1) / 2;
        const float ySep = std::max(p.y0 - r.y1, r.y0 - p.y1), xSep = std::max(p.x0 - r.x1, r.x0 - p.x1);
        // The crossing along the shared edge: where the line from the parent's entry point to the aim
        // crosses it, kept off the corners. It is the aim's own coordinate when the line misses the edge.
        const auto cross = [&](float edge, float pc, float aimA, float aimB, float entryA, float entryB, float lo, float hi) {
            float b = aimB;
            const bool between = (edge <= aimA && pc <= edge) || (aimA <= edge && edge <= pc);
            if (between && std::abs(aimA - entryA) > 1e-4f) {
                b = entryB + (edge - entryA) * (aimB - entryB) / (aimA - entryA);
            }
            return b <= lo ? lo : b >= hi ? hi : b;
        };
        if (ySep < xSep) {
            x = r.x0 <= pcx ? r.x1 - kInset : r.x0 + kInset;
            y = cross(x, pcx, aimX_, aimY_, node(parent).x, node(parent).y, std::max(p.y0, r.y0) + kInset, std::min(p.y1, r.y1) - kInset);
        } else {
            y = r.y0 <= pcy ? r.y1 - kInset : r.y0 + kInset;
            x = cross(y, pcy, aimY_, aimX_, node(parent).y, node(parent).x, std::max(p.x0, r.x0) + kInset, std::min(p.x1, r.x1) - kInset);
        }
    }
    Step s{0, x, y};
    s.cost = legCost(c, parent, px, py, x, y, &s);
    return s;
}

Search::Step Search::step(int n, int parent, float px, float py) {
    const Node& to = node(n);
    if (to.kind == Kind::Cell) {
        return cellStep(n, parent, px, py);
    }
    Step s{0, to.x, to.y};
    s.cost = legCost(n, parent, px, py, to.x, to.y, &s);
    return s;
}

// The game's estimate of the cost left: the distance to the aim, plus a random amount that grows
// with the cost so far once the aim is 3 tiles away or more.
double Search::heuristicFor(float x, float y, double g) {
    const double d = distance(x, y, aimX_, aimY_);
    if (plainHeuristic_ || d < 3) {
        return d;
    }
    const double most = std::min(0.1 * g, 3.0);
    if (d < 6) {
        return d + (d - 3) * heuristic_.uniform(0, most) * 0.33333334;
    }
    return d + heuristic_.uniform(0, most);
}

void Search::enqueue(int n, bool improved) {
    Node& v = node(n);
    // A node reached for the first time goes before others of equal f, an improved one after them.
    v.order = improved ? ++back_ : --front_;
    v.state = 1;
    open_.emplace_back(v.f, v.order, n);
    std::push_heap(open_.begin(), open_.end(), std::greater<>());
}

void Search::relax(int n, int parent) {
    Node& v = node(n);
    if (v.state == 2) {
        return;
    }
    const float px = parent >= 0 ? node(parent).x : 0, py = parent >= 0 ? node(parent).y : 0;
    Step s = step(n, parent, px, py);
    if (s.cost >= kImpassable) {
        return;
    }
    const double parentG = parent >= 0 ? node(parent).g : 0;
    // A step through a door makes the side it enters count that door's swing areas.
    const auto enterDoor = [&] {
        if (s.enters >= 0) {
            doors_[s.door].active[s.enters] = true;
        }
    };
    if (v.state == 0) {
        if (parent >= 0) {
            s.cost += jitter_.uniform(0.0, 0.01);
        }
        enterDoor();
        v.parent = parent;
        if (!v.keep) {
            v.x = s.x;
            v.y = s.y;
        }
        v.g = static_cast<float>(parentG + s.cost);
        v.f = static_cast<float>(v.g + heuristicFor(v.x, v.y, v.g) * nodeCost(n));
        enqueue(n, false);
        return;
    }
    const float g = static_cast<float>(parentG + s.cost);
    // The estimate counts from where the cell is entered now, not from where it would be.
    const float f = static_cast<float>(g + heuristicFor(v.x, v.y, g) * nodeCost(n));
    if (f < v.f) {
        enterDoor();
        v.parent = parent;
        if (!v.keep) {
            v.x = s.x;
            v.y = s.y;
        }
        v.g = g;
        v.state = 0;
        v.f = f;
        enqueue(n, true);
    }
}

// What going from `from`'s entry point to `to`'s as it stands costs.
double Search::ontoSpot(int to, int from, float fromX, float fromY) {
    const Node& v = node(to);
    return legCost(to, from, fromX, fromY, v.x, v.y);
}

// Adds `gain` to the cost of every node from `last` back to (not including) `until`.
void Search::carryGain(int last, int until, double gain) {
    std::size_t steps = 0;
    for (int n = last; n >= 0 && n != until && ++steps <= nodes_.size(); n = node(n).parent) {
        node(n).g += static_cast<float>(gain);
    }
}

void Search::enterAt(int n, int parent, const Step& s) {
    Node& v = node(n);
    v.parent = parent;
    v.g = static_cast<float>(node(parent).g + s.cost);
    if (!v.keep) {
        v.x = s.x;
        v.y = s.y;
    }
}

// Tries `m` between `n` and `before`, the stretch ending at `c`, which is entered where it is now.
bool Search::tryBetween(int goal, int c, int n, int m, int before) {
    const Step toM = step(m, before, node(before).x, node(before).y);
    if (toM.cost >= kImpassable) {
        return false;
    }
    const Step toN = step(n, m, toM.x, toM.y);
    if (toN.cost >= kImpassable) {
        return false;
    }
    const double toC = ontoSpot(c, n, toN.x, toN.y);
    const double gain = toM.cost + toN.cost + toC - (node(c).g - node(before).g);
    if (!(gain < kShorterBy)) {
        return false;
    }
    enterAt(m, before, toM);
    enterAt(n, m, toN);
    node(c).g = static_cast<float>(node(n).g + toC);
    carryGain(goal, c, gain);
    return true;
}

// Tries entering `n` straight from `from`, the stretch ending at `c`, which is entered where it is now.
bool Search::tryStraight(int goal, int c, int n, int from) {
    const Step toN = step(n, from, node(from).x, node(from).y);
    if (toN.cost >= kImpassable) {
        return false;
    }
    const double toC = ontoSpot(c, n, toN.x, toN.y);
    const double gain = toN.cost + toC - (node(c).g - node(from).g);
    if (!(gain < kShorterBy)) {
        return false;
    }
    enterAt(n, from, toN);
    node(c).g = static_cast<float>(node(n).g + toC);
    carryGain(goal, c, gain);
    return true;
}

// The game's shortening: from the goal back to the start, tries a neighbour in place of (or beside)
// the node before, skipping one or two nodes, and a fresh crossing point. Crossings aim at the entry
// point of the node that ends the stretch. A stretch's old cost is what the search gave it, its small
// random costs included, so a path is often moved even where no neighbour is shorter.
void Search::shorten(int goal) {
    struct Aim {
        Search& s;
        float x, y;
        ~Aim() { s.aimX_ = x; s.aimY_ = y; }
    } restore{*this, aimX_, aimY_};
    std::set<int> onPath;
    for (int n = goal; n >= 0 && onPath.insert(n).second; n = node(n).parent) {
    }
    for (int pass = 0; pass < kShorteningPasses; ++pass) {
        bool changed = false;
        int c = goal, n = node(goal).parent;
        for (int steps = 0; n >= 0 && node(n).parent >= 0 && steps < kShorteningSteps; ++steps) {
            int p = node(n).parent;
            int g = node(p).parent;
            aimX_ = node(c).x;
            aimY_ = node(c).y;
            std::vector<int> candidates;
            forEachLink(n, [&](int m) { candidates.push_back(m); });
            for (auto it = candidates.rbegin(); it != candidates.rend(); ++it) {
                const int m = *it;
                if (m == c || startLike(m) || onPath.contains(m)) {
                    continue;
                }
                if (g >= 0 && !startLike(p) && linked(m, g) && tryBetween(goal, c, n, m, g)) {
                    onPath.erase(p);
                } else if (!linked(m, p) || !tryBetween(goal, c, n, m, p)) {
                    continue;
                }
                onPath.insert(m);
                p = m;
                changed = true;
                break;
            }
            if (g >= 0 && !startLike(p) && linked(n, g)) {
                // Judged by the cost of entering `n` alone: the step on to `c` isn't costed again.
                const Step s = step(n, g, node(g).x, node(g).y);
                const double gain = s.cost - (node(n).g - node(g).g);
                if (s.cost < kImpassable && gain < kShorterBy) {
                    enterAt(n, g, s);
                    carryGain(goal, n, gain);
                    onPath.erase(p);
                    p = g;
                    g = node(p).parent;
                    changed = true;
                }
            }
            if (g >= 0 && node(g).parent >= 0 && !startLike(g) && linked(n, node(g).parent)) {
                const int from = node(g).parent;
                if (tryStraight(goal, c, n, from)) {
                    onPath.erase(p);
                    onPath.erase(g);
                    p = from;
                    changed = true;
                }
            }
            if (!startLike(n) && !node(n).keep) {
                changed |= tryStraight(goal, c, n, p);
            }
            c = n;
            n = p;
        }
        if (!changed) {
            break;
        }
    }
}

// What keeps a Sim from the path to `goal`, found by a search that went through it: the first
// footprint on the way that blocks this Sim, or the first door or stair it may not go through.
std::optional<RouteBlocker> Search::firstBlocker(std::span<const int> path) {
    int lastCell = -1;
    for (std::size_t i = 0; i < path.size(); ++i) {
        const Node& v = node(path[i]);
        const Node* before = i > 0 ? &node(path[i - 1]) : nullptr;
        if (v.kind == Kind::Portal) {
            if (before != nullptr && before->kind == Kind::Portal && before->portal == v.portal &&
                portals_[static_cast<std::size_t>(v.portal)].answers[before->side].value_or(false)) {
                RouteBlocker b;
                b.portal = v.portal;
                b.from = before->side;
                return b;
            }
            continue;
        }
        const int cell = v.kind == Kind::Cell ? path[i] : v.cell;
        if (cell < 0) {
            continue;
        }
        const int cellBefore = before == nullptr ? -1 : before->kind == Kind::Cell ? path[i - 1] : before->cell;
        bool solid = false;
        const RouteItem* d = doorway(cell, solid);
        bool fromBefore = false;
        if (!solid && cellBefore >= 0) {
            bool any = false;
            d = doorway(cellBefore, any);
            fromBefore = true;
        }
        if (d != nullptr && cellBefore >= 0 && before != nullptr) {
            double extra = 0;
            if (crossing(fromBefore ? cellBefore : cell, before->x, before->y, v.x, v.y, extra, nullptr) && extra >= kRefusedDoorCost) {
                RouteBlocker b;
                b.owner = d->owner;
                b.door = d->door;
                // The game names the part behind the door's line when the Sim comes out of the doorway
                // into an open cell, and the part on the Sim's own side otherwise.
                const int side = d->door->side(before->x, before->y);
                b.from = fromBefore ? 1 - side : side;
                return b;
            }
        }
        if (!solid && cell != lastCell) {
            lastCell = cell;
            for (const int at : leafOf(cell).items) {
                const RouteItem& item = gridOf(cell).items()[static_cast<std::size_t>(at)];
                const bool through = item.dynamic && intersects_ && intersects_(item.owner).has_value();
                if (item.kind == RouteItemKind::Object && item.type > 1 && !through) {
                    RouteBlocker b;
                    b.owner = item.owner;
                    return b;
                }
            }
        }
    }
    return std::nullopt;
}

std::optional<RoutePlan> Search::run(std::span<const RouteStart> starts, std::span<const RouteGoal> goals) {
    const auto finite = [](float a, float b) { return std::isfinite(a) && std::isfinite(b); };
    // Starts: each linked with the cell it stands in, which is entered at the start point.
    std::vector<int> startNodes;
    std::vector<std::pair<std::size_t, int>> seatGoals;  // the goals in seats and their nodes
    int blockedStarts = 0;
    for (const RouteStart& s : starts) {
        if (s.seat != 0 && finite(s.x, s.y)) {
            const int n = static_cast<int>(nodes_.size());
            nodes_.push_back({Kind::Start, s.x, s.y});
            node(n).level = s.level;
            node(n).keep = true;
            node(n).goal = static_cast<int>(&s - starts.data());
            startNodes.push_back(n);
            continue;
        }
        const int cell = finite(s.x, s.y) ? leafAt(s.level, s.x, s.y) : -1;
        if (cell < 0) {
            continue;
        }
        node(cell).x = s.x;
        node(cell).y = s.y;
        const Passage p = passage(cell);
        if (!p.passable()) {
            ++blockedStarts;
        }
        const int n = static_cast<int>(nodes_.size());
        nodes_.push_back({Kind::Start, s.x, s.y});
        node(n).level = s.level;
        node(n).keep = true;
        node(n).goal = static_cast<int>(&s - starts.data());
        attach(n, cell);
        startNodes.push_back(n);
    }
    // Goals: each linked with the cell under it, or, when that cell blocks and the goal lies within
    // 0.02 of its edge, the first open cell just across the nearer side.
    for (std::size_t gi = 0; gi < goals.size(); ++gi) {
        const RouteGoal& goal = goals[gi];
        const int n = static_cast<int>(nodes_.size());
        nodes_.push_back({Kind::Goal, goal.x, goal.y});
        node(n).level = goal.level;
        node(n).goal = static_cast<int>(gi);
        node(n).score = goal.score;
        if (goal.seat != 0 && finite(goal.x, goal.y)) {
            seatGoals.emplace_back(gi, n);
            continue;
        }
        const int cell = finite(goal.x, goal.y) ? leafAt(goal.level, goal.x, goal.y) : -1;
        if (cell < 0) {
            continue;
        }
        int chosen = cell;
        if (!passage(cell).passable()) {
            const RouteRect r = cellOf(cell).rect();
            const auto band = [](float v, float lo, float hi) {
                return v >= lo - kGoalBand && v <= hi + kGoalBand && !(v > lo + kGoalBand && v < hi - kGoalBand);
            };
            const bool nearX = band(goal.x, r.x0, r.x1), nearY = band(goal.y, r.y0, r.y1);
            const float sx = goal.x < (r.x0 + r.x1) * 0.5f ? std::min(goal.x, r.x0 - kGoalNudge) : std::max(goal.x, r.x1 + kGoalNudge);
            const float sy = goal.y < (r.y0 + r.y1) * 0.5f ? std::min(goal.y, r.y0 - kGoalNudge) : std::max(goal.y, r.y1 + kGoalNudge);
            std::vector<std::pair<float, float>> tries;
            if (nearX && nearY) {
                tries = {{sx, sy}, {sx, goal.y}};  // the game never tries (x, snapped y) here
            } else if (nearX) {
                tries = {{sx, goal.y}};
            } else if (nearY) {
                tries = {{goal.x, sy}};
            }
            for (const auto& [x, y] : tries) {
                const int other = leafAt(goal.level, x, y);
                if (other >= 0 && passage(other).passable()) {
                    chosen = other;
                    node(n).x = x;
                    node(n).y = y;
                    break;
                }
            }
        }
        attach(n, chosen);
    }
    if (startNodes.empty()) {
        return std::nullopt;
    }
    addPortals();
    const auto seatOf = [&](std::uint32_t seat) {
        const auto found = seat != 0 ? seats_.find(seat) : seats_.end();
        return found != seats_.end() ? found->second : -1;
    };
    for (const int n : startNodes) {
        if (const int seat = seatOf(starts[static_cast<std::size_t>(node(n).goal)].seat); seat >= 0) {
            seatLinks_[n].push_back(seat);
        }
    }
    for (const auto& [gi, n] : seatGoals) {
        if (const int seat = seatOf(goals[gi].seat); seat >= 0) {
            seatLinks_[seat].push_back(n);
        }
    }
    // A Sim standing inside an obstacle: it may leave through cells of up to the obstacle's type.
    if (blockedStarts >= static_cast<int>(startNodes.size())) {
        const int cell = node(startNodes[0]).cell;
        const Passage p = passage(cell);
        escape_ = p.special ? 0 : p.type;
        plainHeuristic_ = true;
    }
    plainHeuristic_ |= passing_.findBlocker;

    for (const int s : startNodes) {
        relax(s, -1);
    }
    std::vector<bool> reached(goals.size());
    std::size_t found = 0;
    int best = -1;
    while (!open_.empty() && found < goals.size()) {
        std::pop_heap(open_.begin(), open_.end(), std::greater<>());
        const auto [f, order, n] = open_.back();
        open_.pop_back();
        Node& v = node(n);
        if (v.state != 1 || v.order != order) {
            continue;
        }
        v.state = 2;
        if (v.kind == Kind::Goal && !reached[static_cast<std::size_t>(v.goal)]) {
            reached[static_cast<std::size_t>(v.goal)] = true;
            ++found;
            if (best < 0 || v.score > node(best).score || (v.score == node(best).score && v.g < node(best).g)) {
                best = n;
            }
            if (found == goals.size()) {
                break;
            }
        }
        forEachLink(n, [&](int m) {
            if (m != v.parent) {
                relax(m, n);
            }
        });
    }
    if (best < 0) {
        return std::nullopt;
    }
    shorten(best);
    std::vector<int> path;
    for (int n = best; n >= 0 && path.size() <= nodes_.size(); n = node(n).parent) {
        path.push_back(n);
        if (node(n).kind == Kind::Start) {
            break;
        }
    }
    std::reverse(path.begin(), path.end());
    if (node(path.front()).kind != Kind::Start) {
        return std::nullopt;
    }

    RoutePlan plan;
    plan.goal = node(best).goal;
    plan.start = node(path.front()).goal;
    if (passing_.findBlocker) {
        plan.blocker = firstBlocker(path);
        return plan;
    }
    // Where the path passes a door's line the game marks the first point past it (door entry) and the
    // point halfway to the next (door exit) in place of a plain point. It follows the doorway cells'
    // sides along the path. A cell whose first solid square isn't a door's forgets the door.
    std::uint32_t lastOwner = 0;
    const RouteItem* lastDoor = nullptr;
    int lastSide = -1;
    for (std::size_t i = 0; i < path.size(); ++i) {
        const Node& v = node(path[i]);
        const auto g = static_cast<float>(v.g);
        const auto add = [&](float x, float y, WaypointKind kind) {
            RouteWaypoint w{x, y, g, kind};
            w.level = v.level;
            w.portal = v.kind == Kind::Portal ? v.portal : -1;
            plan.waypoints.push_back(w);
        };
        if (v.kind == Kind::Portal) {
            // The end the path crosses from is the stair's entry, the other its exit.
            const bool entry = i + 1 < path.size() && path[i + 1] == v.partner;
            add(v.x, v.y, entry ? WaypointKind::LevelEnd : WaypointKind::LevelStart);
            continue;
        }
        // A seat gives no point, nor does a start or goal in one: a way from a seat begins at the portal.
        const bool seated = (v.kind == Kind::Start && starts[static_cast<std::size_t>(v.goal)].seat != 0) ||
                            (v.kind == Kind::Goal && goals[static_cast<std::size_t>(v.goal)].seat != 0);
        if (v.kind == Kind::Seat || seated) {
            continue;
        }
        if (v.kind != Kind::Cell) {
            add(v.x, v.y, v.kind == Kind::Start ? WaypointKind::Start : WaypointKind::Goal);
            if (v.kind == Kind::Start) {
                const RouteStart& s = starts[static_cast<std::size_t>(plan.start)];
                plan.waypoints.back().facing = s.facing;
                plan.waypoints.back().facingHold = s.facingHold;
            }
            continue;
        }
        bool any = false;
        const RouteItem* d = doorway(path[i], any);
        if (any && d == nullptr) {
            lastOwner = 0;
        } else if (d != nullptr) {
            const int side = d->door->side(v.x, v.y);
            if (d->owner != lastOwner || side != lastSide) {
                const bool through = lastDoor != nullptr && lastDoor->owner == d->owner && side != lastSide && i + 1 < path.size();
                lastOwner = d->owner;
                lastDoor = d;
                lastSide = side;
                if (through) {
                    const Node& next = node(path[i + 1]);
                    add(v.x, v.y, WaypointKind::DoorEntry);
                    plan.waypoints.back().door = d->owner;
                    add((next.x + v.x) * 0.5f, (next.y + v.y) * 0.5f, WaypointKind::DoorExit);
                    continue;
                }
            }
        }
        add(v.x, v.y, WaypointKind::Plain);
    }
    // The passes see the grid as the search did, each stretch between changes of level on its own
    // level's grid.
    std::size_t begin = 0;
    for (std::size_t i = 1; i <= plan.waypoints.size(); ++i) {
        if (i < plan.waypoints.size() && plan.waypoints[i].kind != WaypointKind::LevelStart) {
            continue;
        }
        std::vector<RouteWaypoint> stretch(plan.waypoints.begin() + static_cast<std::ptrdiff_t>(begin),
                                           plan.waypoints.begin() + static_cast<std::ptrdiff_t>(i));
        const int level = stretch.front().level;
        const int first = stretch.front().portal, last = stretch.back().portal;
        const int offset = offsets_[static_cast<std::size_t>(level)];
        const RouteLines lines(
            *levels_[static_cast<std::size_t>(level)].grid,
            [this, offset](int cell) {
                const Passage p = passage(cell + offset);
                return LeafPassage{p.passable(), p.cost};
            },
            levels_[static_cast<std::size_t>(level)].links->whole);
        smoothPath(stretch, lines, heading_);
        for (RouteWaypoint& w : stretch) {
            w.level = level;
            w.portal = w.kind == WaypointKind::LevelStart ? first : w.kind == WaypointKind::LevelEnd ? last : -1;
        }
        plan.walk.insert(plan.walk.end(), stretch.begin(), stretch.end());
        begin = i;
    }
    return plan;
}

// The node all of a seat's portal ends, starts and goals meet in. It stands where its last end does.
int Search::seatNode(std::uint32_t seat, float x, float y, int level) {
    const auto [at, added] = seats_.emplace(seat, static_cast<int>(nodes_.size()));
    if (added) {
        nodes_.push_back({Kind::Seat});
        node(at->second).keep = true;
    }
    Node& v = node(at->second);
    v.x = x;
    v.y = y;
    v.level = level;
    return at->second;
}

// Each portal's two ends, linked both ways with the leaves under their points and 0.0625 tiles
// around them (up to five). An end in a seat is linked with the seat instead, the way the portal leads.
void Search::addPortals() {
    constexpr float kAround = 0.0625f;
    constexpr float kOffsets[5][2] = {{0, 0}, {kAround, kAround}, {kAround, -kAround}, {-kAround, kAround}, {-kAround, -kAround}};
    for (std::size_t pi = 0; pi < portals_.size(); ++pi) {
        const RoutePortal& p = portals_[pi];
        const int first = static_cast<int>(nodes_.size());
        for (int side = 0; side < 2; ++side) {
            Node end;
            end.kind = Kind::Portal;
            end.x = p.x[side];
            end.y = p.y[side];
            end.level = p.level[side];
            end.keep = true;
            end.portal = static_cast<int>(pi);
            end.side = side;
            end.partner = first + 1 - side;
            nodes_.push_back(end);
        }
        for (int side = 0; side < 2; ++side) {
            const int n = first + side;
            if (p.seat[side] != 0) {
                const int seat = seatNode(p.seat[side], p.x[side], p.y[side], p.level[side]);
                if (side == 0 || p.twoWay) {
                    seatLinks_[seat].push_back(n);
                }
                continue;
            }
            std::vector<int>& cells = portalCells_[n];
            for (const auto& [dx, dy] : kOffsets) {
                const int cell = leafAt(p.level[side], p.x[side] + dx, p.y[side] + dy);
                if (cell >= 0 && std::find(cells.begin(), cells.end(), cell) == cells.end()) {
                    cells.push_back(cell);
                    node(cell);
                    extra_[static_cast<std::size_t>(cell)].push_back(n);
                }
            }
        }
    }
}

} // namespace

RouteLinks RouteLinks::build(const RouteGrid& grid) {
    RouteLinks links;
    links.rebuild(grid);
    return links;
}

void RouteLinks::rebuild(const RouteGrid& grid) {
    of.resize(grid.cells().size());
    for (auto& cell : of) {
        cell.clear();
    }
    whole.assign(grid.cells().size(), 0);
    stale = false;
    if (!grid.cells().empty()) {
        bool apart = false;
        markWhole(grid, *this, 0, apart);
        linkCell(grid, *this, 0, {-1, -1, -1, -1});
    }
}

int RouteLinks::cellAt(const RouteGrid& grid, float x, float y) const {
    const auto& cells = grid.cells();
    if (cells.empty() || whole.size() != cells.size() || !(x >= 0 && y >= 0 && x < cells[0].size && y < cells[0].size)) {
        return -1;
    }
    std::size_t cell = 0;
    while (!whole[cell] && !cells[cell].isLeaf()) {
        const RouteRect r = cells[cell].rect();
        const std::size_t i = (x >= (r.x0 + r.x1) / 2 ? 1u : 0u) + (y >= (r.y0 + r.y1) / 2 ? 2u : 0u);
        cell = static_cast<std::size_t>(cells[cell].children[i]);
    }
    return static_cast<int>(cell);
}

std::optional<RoutePlan> planRoute(const RouteGrid& grid, const RouteLinks& links, std::span<const RouteStart> starts,
                                   std::span<const RouteGoal> goals, float aimX, float aimY, std::span<const RouteDoorState> doors,
                                   RouteRandom& jitter, RouteRandom& heuristic, const RouteIntersects& intersects,
                                   const RoutePassing& passing, std::optional<float> petFacing) {
    const RouteLevel level[] = {{&grid, &links}};
    std::vector<RouteStart> onGrid(starts.begin(), starts.end());
    std::vector<RouteGoal> goalsOnGrid(goals.begin(), goals.end());
    for (RouteStart& s : onGrid) {
        s.level = 0;
    }
    for (RouteGoal& g : goalsOnGrid) {
        g.level = 0;
    }
    return planRoute(level, {}, onGrid, goalsOnGrid, aimX, aimY, doors, jitter, heuristic, intersects, passing, petFacing);
}

std::optional<RoutePlan> planRoute(std::span<const RouteLevel> levels, std::span<const RoutePortal> portals,
                                   std::span<const RouteStart> starts, std::span<const RouteGoal> goals, float aimX, float aimY,
                                   std::span<const RouteDoorState> doors, RouteRandom& jitter, RouteRandom& heuristic,
                                   const RouteIntersects& intersects,
                                   const RoutePassing& passing, std::optional<float> petFacing) {
    // More than this is a sign of broken data.
    constexpr std::size_t kMaxLevels = 64, kMaxPortals = 4096;
    if (starts.empty() || goals.empty() || starts.size() > kMaxRouteStarts || goals.size() > kMaxRouteGoals || levels.size() > kMaxLevels ||
        portals.size() > kMaxPortals || !std::isfinite(aimX) || !std::isfinite(aimY)) {
        return std::nullopt;
    }
    for (const RouteLevel& l : levels) {
        if (l.grid != nullptr && (l.links == nullptr || l.links->of.size() != l.grid->cells().size() || l.links->whole.size() != l.grid->cells().size())) {
            return std::nullopt;
        }
    }
    // A portal with an end off the levels given, or on a level without a grid, can't be used. It
    // keeps its place, so waypoints name portals as the caller does.
    const auto onLevel = [&](int l) { return l >= 0 && static_cast<std::size_t>(l) < levels.size() && levels[static_cast<std::size_t>(l)].grid; };
    std::vector<RoutePortal> usable(portals.begin(), portals.end());
    for (RoutePortal& p : usable) {
        if (!onLevel(p.level[0]) || !onLevel(p.level[1]) || !std::isfinite(p.x[0]) || !std::isfinite(p.y[0]) || !std::isfinite(p.x[1]) ||
            !std::isfinite(p.y[1])) {
            p.refused = true;
            p.level[0] = p.level[1] = -1;
        }
    }
    Search search(levels, usable, aimX, aimY, doors, jitter, heuristic, intersects, passing, petFacing);
    return search.run(starts, goals);
}

std::vector<int> nextGoalBand(std::span<const RouteGoal> goals, const std::vector<bool>& tried, int failures) {
    constexpr float kBand = 1.0f;
    constexpr int kBandsBeforeAll = 2;
    std::vector<int> band;
    if (goals.empty() || tried.size() != goals.size()) {
        return band;
    }
    float best = goals[0].score;
    for (std::size_t i = 0; i < goals.size(); ++i) {
        if (!tried[i]) {
            best = std::max(best, goals[i].score);
        }
    }
    for (std::size_t i = 0; i < goals.size(); ++i) {
        if (!tried[i] && (failures >= kBandsBeforeAll || goals[i].score >= best - kBand)) {
            band.push_back(static_cast<int>(i));
        }
    }
    return band;
}

} // namespace ts2::sim
