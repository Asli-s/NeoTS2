#include "sim/route_items.hpp"

#include "scene/curved_pool.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <set>
#include <span>
#include <string>
#include <tuple>
#include <utility>

namespace ts2::sim {

namespace {

// Wall piece sizes, in tiles.
constexpr float kWallHalfWidth = 0.075f;    // the solid core is 0.15 wide
constexpr float kPaddingGrowth = 0.12499f;  // the padded copy is the core grown this much on every side
// A diagonal piece is this many small squares, each 1/16 tile, corner to corner across its tile.
constexpr int kDiagonalSquares = 16;
constexpr float kDiagonalSquare = 1.0f / kDiagonalSquares;
// Longer diagonals than any lot's come only from broken files and are left out.
constexpr float kMaxDiagonalTiles = 256;
constexpr float kJointHalfSize = 0.3f;      // joints are 0.6 squares
constexpr float kJointCost = 12;
// Walls round a point whose largest gap in angle order is wider than this get a joint.
constexpr double kJointGap = 1.05 * 3.14159265358979323846;

// Item types: the core and the padding around it, for walls and for fences.
constexpr int kWallType = 15, kWallPaddingType = 14;
constexpr int kFenceType = 13, kFencePaddingType = 12;

enum class Barrier { None, Wall, Fence };

// Post types: the post and the padding around it (as for walls).
constexpr int kPostType = 15, kPostPaddingType = 14;
constexpr float kPostPadding = 0.125f;

// Floor costs.
constexpr float kFloorCost = 1;
constexpr float kLeastFloorCost = 0.5f, kMostFloorCost = 10;
// How far apart in height a ground tile's corners are where it starts to cost more and where it blocks.
constexpr float kSlopeStart = 0.5f, kSlopeLimit = 1.0f, kSlopeCost = 20;
// The strip along a floor's edge.
constexpr float kEdgeWidth = 0.125f;
constexpr int kEdgeType = 2;
constexpr int kLowRoofType = 7, kLowRoofPaddingType = 6;
// The foundation under a raised floor: the tile itself and a margin around it.
constexpr int kFoundationType = 7;
constexpr float kFoundationMargin = 0.125f;
// Ground under water: the tile and a margin around it, as wide as a foundation's.
constexpr int kSteepType = 15;  // water has them too
// A floor above the ground is raised on a foundation where it stands less than a storey above it.
constexpr float kStoreyHeight = 3.0f;
constexpr float kHeightTolerance = 0.001f;

// Tells whether two of the directions, neighbours in angle order (the last and first included), are
// more than kJointGap apart. The order and the gaps are the wall graph's, whose x and y the route
// swaps. A wall of no length sorts as a half turn and is no gap from either neighbour, and walls in
// the same direction keep their file order.
bool hasWideGap(const std::vector<std::pair<float, float>>& dirs) {
    constexpr double kPi = 3.14159265358979323846;
    struct Direction {
        double x, y, angle;
    };
    std::vector<Direction> around;
    around.reserve(dirs.size());
    for (const auto& [routeX, routeY] : dirs) {
        const double x = routeY, y = routeX;
        around.push_back({x, y, y == 0 ? (x > 0 ? 0 : kPi) : std::atan2(y, x)});
    }
    std::ranges::stable_sort(around, {}, &Direction::angle);
    for (std::size_t i = 0; i < around.size(); ++i) {
        const Direction& u = around[i];
        const Direction& v = around[(i + 1) % around.size()];
        double gap = std::atan2(u.x * v.y - v.x * u.y, u.x * v.x + u.y * v.y);
        if (gap < 0) {
            gap += 2 * kPi;
        }
        if (gap > kJointGap) {
            return true;
        }
    }
    return false;
}

} // namespace

std::vector<RouteItem> wallRouteItems(const wallgraph::WallGraph& rooms, const std::vector<walllayer::Entry>& coverings, int level,
                                      const FenceBlocks& fenceBlocks, int width, int height, const wallgraph::WallGraph* stages) {
    std::map<std::int32_t, std::uint32_t> coveringOf;
    for (const auto& c : coverings) {
        coveringOf[static_cast<std::int32_t>(c.wall)] = c.type;
    }
    // A wall's place: its level and its two ends in route coordinates, the lower end first. A wall
    // with an end that is not a number (a broken file) is skipped.
    using Place = std::tuple<int, float, float, float, float>;
    auto finite = [](const wallgraph::Point& p) { return std::isfinite(p.x) && std::isfinite(p.y); };
    auto placeOf = [](const wallgraph::Point& a, const wallgraph::Point& b) {
        const std::pair<float, float> p{a.y, a.x}, q{b.y, b.x};
        const auto [lo, hi] = std::minmax(p, q);
        return Place{a.level, lo.first, lo.second, hi.first, hi.second};
    };
    std::set<Place> stagePlaces;
    static const wallgraph::WallGraph kNoStages{};
    const wallgraph::PointIndex stagePointById(stages != nullptr ? *stages : kNoStages);
    if (stages != nullptr) {
        for (const auto& w : stages->walls) {
            const auto* a = stagePointById(w.from);
            const auto* b = stagePointById(w.to);
            if (a != nullptr && b != nullptr && a->level == level && finite(*a) && finite(*b)) {
                stagePlaces.insert(placeOf(*a, *b));
            }
        }
    }
    // Wall styles route as walls, fences that stop Sims as fences. A wall with no covering takes the
    // stage wall style when a stage wall lies on it, and that style is a wall.
    auto barrier = [&](const wallgraph::Wall& w, const Place& place) {
        const auto it = coveringOf.find(w.id);
        if (it == coveringOf.end()) {
            return stagePlaces.contains(place) ? Barrier::Wall : Barrier::None;  // else it only divides rooms
        }
        const std::uint32_t covering = it->second;
        if (!walllayer::isFence(covering)) {
            return Barrier::Wall;
        }
        return fenceBlocks(covering) ? Barrier::Fence : Barrier::None;
    };

    std::vector<RouteItem> items;
    // The directions walls leave each point in, to find ends and corners. Route coordinates swap the
    // wall graph's x and y.
    std::map<std::pair<float, float>, std::vector<std::pair<float, float>>> directions;
    // The tiles holding a diagonal piece already, by direction.
    std::set<std::tuple<int, int, bool>> diagonalTiles;
    // The places routed already. A stage wall on one of them adds nothing.
    std::set<Place> routed;
    auto route = [&](const wallgraph::Wall& w, const wallgraph::PointIndex& points, bool stage) {
        const auto* a = points(w.from);
        const auto* b = points(w.to);
        if (a == nullptr || b == nullptr || a->level != level || !finite(*a) || !finite(*b)) {
            return;
        }
        const Place place = placeOf(*a, *b);
        const Barrier kind = stage ? Barrier::Wall : barrier(w, place);
        if (kind == Barrier::None || (stage && routed.contains(place))) {
            return;
        }
        routed.insert(place);
        const float ax = a->y, ay = a->x, bx = b->y, by = b->x;
        directions[{ax, ay}].push_back({bx - ax, by - ay});
        directions[{bx, by}].push_back({ax - bx, ay - by});
        const bool fence = kind == Barrier::Fence;
        auto add = [&](const RouteRect& core) {
            const float g = kPaddingGrowth;
            const auto owner = static_cast<std::uint32_t>(w.id);
            items.push_back({core, kBlockedCost, fence ? kFenceType : kWallType, RouteItemKind::Wall, false, owner});
            items.push_back({{core.x0 - g, core.y0 - g, core.x1 + g, core.y1 + g}, kBlockedCost,
                             fence ? kFencePaddingType : kWallPaddingType, RouteItemKind::Wall, false, owner});
        };
        if (ax == bx || ay == by) {
            const RouteRect span{std::min(ax, bx), std::min(ay, by), std::max(ax, bx), std::max(ay, by)};
            const float h = kWallHalfWidth;
            add(ay == by ? RouteRect{span.x0, span.y0 - h, span.x1, span.y1 + h} : RouteRect{span.x0 - h, span.y0, span.x1 + h, span.y1});
            return;
        }
        // A diagonal runs corner to corner through whole tiles. Other slants are not walls the game builds.
        const float run = std::abs(bx - ax);
        if (run != std::abs(by - ay) || run > kMaxDiagonalTiles || std::floor(run) != run || std::floor(ax) != ax || std::floor(ay) != ay) {
            return;
        }
        const float x0 = std::min(ax, bx), yAtX0 = ax < bx ? ay : by;
        const bool rising = (ax < bx) == (ay < by);
        for (int tile = 0; tile < static_cast<int>(run); ++tile) {
            const float tx = x0 + static_cast<float>(tile);
            const float ty = rising ? yAtX0 + static_cast<float>(tile) : yAtX0 - static_cast<float>(tile + 1);
            if (tx < 0 || ty < 0 || tx >= static_cast<float>(width) || ty >= static_cast<float>(height) ||
                !diagonalTiles.insert({static_cast<int>(tx), static_cast<int>(ty), rising}).second) {
                continue;
            }
            for (int i = 0; i < kDiagonalSquares; ++i) {
                const float t = static_cast<float>(i) * kDiagonalSquare;
                const float y = rising ? ty + t : ty + 1 - t - kDiagonalSquare;
                add({tx + t, y, tx + t + kDiagonalSquare, y + kDiagonalSquare});
            }
        }
    };
    // The room walls first, then the stage walls, as the game adds them.
    const wallgraph::PointIndex pointById(rooms);
    for (const auto& w : rooms.walls) {
        route(w, pointById, false);
    }
    if (stages != nullptr) {
        for (const auto& w : stages->walls) {
            route(w, stagePointById, true);
        }
    }
    // A joint where a wall ends, or where the walls round a point leave a gap wider than 1.05 pi between
    // two neighbours in angle order. Straight runs and T-junctions get none, and walls bunched within
    // less than 0.95 pi of each other get one.
    for (const auto& [point, dirs] : directions) {
        if (dirs.size() == 1 || hasWideGap(dirs)) {
            const auto [x, y] = point;
            items.push_back({{x - kJointHalfSize, y - kJointHalfSize, x + kJointHalfSize, y + kJointHalfSize}, kJointCost, 0,
                             RouteItemKind::WallJoint, false, 0});
        }
    }
    return items;
}

std::vector<RouteItem> postRouteItems(const std::vector<fencepostlayer::Post>& posts, int level, const PostFootprint& footprint) {
    std::vector<RouteItem> items;
    for (const auto& post : posts) {
        const auto shape = footprint(post.fence);
        if (post.level != level || !shape) {
            continue;
        }
        // Route coordinates swap the wall graph's x and y.
        const float x = post.y, y = post.x, p = kPostPadding;
        const RouteRect core{x + shape->x0, y + shape->y0, x + shape->x1, y + shape->y1};
        items.push_back({core, kBlockedCost, kPostType, RouteItemKind::Post, false, 0});
        items.push_back({{core.x0 - p, core.y0 - p, core.x1 + p, core.y1 + p}, kBlockedCost, kPostPaddingType, RouteItemKind::Post, false, 0});
    }
    return items;
}

std::vector<RouteItem> awningPostRouteItems(const std::vector<std::array<float, 2>>& posts) {
    std::vector<RouteItem> items;
    for (const auto& [graphX, graphY] : posts) {
        constexpr float kHalf = 0.04f, kPadded = kHalf + kPaddingGrowth;
        const float x = graphY, y = graphX;
        items.push_back({{x - kHalf, y - kHalf, x + kHalf, y + kHalf}, kBlockedCost, kPostType, RouteItemKind::Post, false, 0});
        items.push_back({{x - kPadded, y - kPadded, x + kPadded, y + kPadded}, kBlockedCost, kPostPaddingType, RouteItemKind::Post, false, 0});
    }
    return items;
}

std::vector<RouteItem> roundPoolRouteItems(const std::vector<content::CurvedPoolCorner>& corners, int level) {
    constexpr int kPieces = 32, kSideTiles = 2;
    constexpr float kRadius = 1.85f, kHalfWidth = 0.035f, kQuarterTurn = std::numbers::pi_v<float> / 2;
    std::vector<RouteItem> items;
    if (level != 0 && level != -1) {
        return items;
    }
    for (const auto& corner : corners) {
        const auto [centreX, centreY] = scene::curvedpool::centre(corner);
        // The curve starts a quarter turn further on for each corner direction (0, 2, 4 and 6).
        const float start = static_cast<float>(corner.direction / 2) * kQuarterTurn;
        const auto at = [&](int i) {
            const float angle = start + static_cast<float>(i) * kQuarterTurn / kPieces;
            return std::array<float, 2>{centreX + std::cos(angle) * kRadius, centreY + std::sin(angle) * kRadius};
        };
        for (int i = 0; i < kPieces; ++i) {
            const auto a = at(i), b = at(i + 1);
            const auto [x0, x1] = std::minmax(a[1], b[1]);
            const auto [y0, y1] = std::minmax(a[0], b[0]);
            items.push_back({{x0 - kHalfWidth, y0 - kHalfWidth, x1 + kHalfWidth, y1 + kHalfWidth}, kBlockedCost, kWallType, RouteItemKind::RoundPool, false, 0});
        }
        if (level != 0) {
            continue;
        }
        for (const auto& end : {at(0), at(kPieces)}) {
            const float x0 = std::nearbyint(std::min(centreY, end[1])), y0 = std::nearbyint(std::min(centreX, end[0]));
            const bool alongX = std::abs(end[1] - centreY) > std::abs(end[0] - centreX);
            for (int tile = 0; tile < kSideTiles; ++tile) {
                const float x = alongX ? x0 + static_cast<float>(tile) : x0, y = alongX ? y0 : y0 + static_cast<float>(tile);
                const RouteRect core = alongX ? RouteRect{x, y - kWallHalfWidth, x + 1, y + kWallHalfWidth}
                                              : RouteRect{x - kWallHalfWidth, y, x + kWallHalfWidth, y + 1};
                const float g = kPaddingGrowth;
                items.push_back({core, kBlockedCost, kWallType, RouteItemKind::Wall, false, 0});
                items.push_back({{core.x0 - g, core.y0 - g, core.x1 + g, core.y1 + g}, kBlockedCost, kWallPaddingType, RouteItemKind::Wall, false, 0});
            }
        }
    }
    return items;
}

std::vector<RouteItem> lowRoofRouteItems(const std::vector<std::array<float, 2>>& middles) {
    std::vector<RouteItem> items;
    items.reserve(middles.size() * 2);
    for (const auto& [graphX, graphY] : middles) {
        constexpr float kHalf = 0.25f, kPadded = kHalf + kPaddingGrowth;
        const float x = graphY, y = graphX;
        items.push_back({{x - kHalf, y - kHalf, x + kHalf, y + kHalf}, kBlockedCost, kLowRoofType, RouteItemKind::LowRoof, false, 0});
        items.push_back({{x - kPadded, y - kPadded, x + kPadded, y + kPadded}, kBlockedCost, kLowRoofPaddingType, RouteItemKind::LowRoof, false, 0});
    }
    return items;
}

namespace {

// Low x, low y, high x, high y, with the bits of OutsideGrid::tile.
constexpr std::array<std::uint8_t, 4> kSideQuarters{8, 1, 2, 4};
constexpr std::uint8_t kWholeTile = 0x0F;

// Corner i lies between side i and the next.
struct FloorEdges {
    std::array<bool, 4> sides{}, corners{};
};

struct QuarterGroups {
    std::array<std::uint8_t, 4> masks{};  // 0: joined to an earlier one, or no floor
    std::uint8_t joined = 0;
};

QuarterGroups groupQuarters(std::uint8_t present, const RouteRooms& rooms, int level, int x, int y) {
    QuarterGroups groups;
    if (present == kWholeTile && rooms.rooms == nullptr && rooms.regions == nullptr) {
        groups.masks[0] = groups.joined = kWholeTile;
        return groups;
    }
    // Room maps number the quarters the other way round.
    const auto roomOf = [&](const RoomMap* map, int q) { return map != nullptr ? std::max(map->quarterRoom(level, y, x, 3 - q), 0) : 0; };
    std::array<std::pair<std::int32_t, std::int32_t>, 4> room;
    for (int q = 0; q < 4; ++q) {
        const auto at = static_cast<std::size_t>(q);
        groups.masks[at] = present & static_cast<std::uint8_t>(1u << q);
        room[at] = {roomOf(rooms.rooms, q), roomOf(rooms.regions, q)};
    }
    for (std::size_t i = 0; i < 4; ++i) {
        for (std::size_t j = i + 1; j < 4; ++j) {
            if (groups.masks[i] != 0 && groups.masks[j] != 0 && room[i] == room[j]) {
                groups.masks[i] |= groups.masks[j];
                groups.masks[j] = 0;
                groups.joined |= groups.masks[i];
            }
        }
    }
    return groups;
}

void addFloorRect(std::vector<RouteItem>& items, const RouteRect& r, float cost, int type, std::uint8_t quarters, const FloorEdges& edges) {
    const auto add = [&](const RouteRect& rect, float itemCost, int itemType) {
        RouteItem item{rect, itemCost, itemType, RouteItemKind::Floor, true, 0};
        item.quarters = quarters;
        items.push_back(item);
    };
    add(r, cost, type);
    if (type > 1) {
        const float m = kFoundationMargin;
        add({r.x0 - m, r.y0 - m, r.x1 + m, r.y1 + m}, kFloorCost, type - 1);
        return;
    }
    constexpr float s = kEdgeWidth;
    const std::array<RouteRect, 4> sides{{{r.x0, r.y0, r.x0 + s, r.y1}, {r.x0, r.y0, r.x1, r.y0 + s}, {r.x1 - s, r.y0, r.x1, r.y1}, {r.x0, r.y1 - s, r.x1, r.y1}}};
    const std::array<RouteRect, 4> corners{{{r.x0, r.y0, r.x0 + s, r.y0 + s}, {r.x1 - s, r.y0, r.x1, r.y0 + s}, {r.x1 - s, r.y1 - s, r.x1, r.y1}, {r.x0, r.y1 - s, r.x0 + s, r.y1}}};
    for (std::size_t i = 0; i < 4; ++i) {
        if (edges.sides[i]) {
            add(sides[i], kFloorCost, kEdgeType);
        }
        if (edges.corners[i] && !edges.sides[i] && !edges.sides[(i + 1) % 4]) {
            add(corners[i], kFloorCost, kEdgeType);
        }
    }
}

// A quarter is a triangle, made of four rectangles.
void addQuarters(std::vector<RouteItem>& items, int x, int y, std::uint8_t quarters, std::uint8_t joined, float cost, int type, const FloorEdges& outer) {
    const float fx = static_cast<float>(x), fy = static_cast<float>(y);
    if (quarters == kWholeTile) {
        addFloorRect(items, {fx, fy, fx + 1, fy + 1}, cost, type, quarters, outer);
        return;
    }
    constexpr int kSteps = 4;
    constexpr float kStep = 0.125f;
    for (std::size_t side = 0; side < 4; ++side) {
        if ((quarters & kSideQuarters[side]) == 0) {
            continue;
        }
        const std::size_t next = (side + 1) % 4, opposite = (side + 2) % 4, before = (side + 3) % 4;
        const auto alone = [&](std::size_t other) { return (joined & kSideQuarters[other]) == 0; };
        for (int step = 0; step < kSteps; ++step) {
            const float in = static_cast<float>(step) * kStep, out = 1 - in;
            std::array<RouteRect, 4> rects{{{in, in, in + kStep, out}, {in, in, out, in + kStep}, {out - kStep, in, out, out}, {in, out - kStep, out, out}}};
            RouteRect r = rects[side];
            r = {fx + r.x0, fy + r.y0, fx + r.x1, fy + r.y1};
            const bool atSide = step == 0;
            FloorEdges edges;
            edges.sides[side] = atSide && outer.sides[side];
            edges.sides[next] = alone(next) || (atSide && outer.sides[next]);
            edges.sides[before] = alone(before) || (atSide && outer.sides[before]);
            edges.sides[opposite] = step == kSteps - 1 && alone(opposite);
            edges.corners[side] = atSide && outer.corners[side];
            edges.corners[before] = atSide && outer.corners[before];
            addFloorRect(items, r, cost, type, quarters, edges);
        }
    }
}

} // namespace

std::vector<RouteItem> floorRouteItems(const array3d::Array3D& floors, const array3d::Array3D* heights, const array3d::Array3D* surface,
                                       const std::map<std::uint16_t, stringmap::Entry>& patterns, const std::map<std::string, float>& costs,
                                       int level, int lowestLevel, int width, int height, const terrain::Array2D* water,
                                       const RouteRooms& rooms, float groundCost, const FloorSurroundings& around) {
    // Floor grid cells are indexed by the wall graph's x and y. Route tile (x, y) is grid (y, x).
    auto flooredQuarters = [&](int floorLevel, int x, int y) {
        const int index = floorLevel - lowestLevel;
        unsigned mask = 0;
        if (floors.contains(index, y, x)) {
            for (unsigned q = 0; q < 4; ++q) {
                mask |= floors.i16(index, y, x, q) != 0 ? 1u << q : 0u;
            }
        }
        return static_cast<std::uint8_t>(mask);
    };
    auto surfaceQuarters = [&](int x, int y) {
        const auto set = surface != nullptr && level >= lowestLevel ? surface->at(level - lowestLevel, y, x) : std::span<const std::uint8_t>{};
        unsigned mask = set.size() == 4 ? 0u : kWholeTile;
        for (unsigned q = 0; q < 4 && set.size() == 4; ++q) {
            mask |= set[q] != 0 ? 1u << q : 0u;
        }
        return static_cast<std::uint8_t>(mask);
    };
    std::map<std::uint16_t, float> costById;
    for (const auto& [id, pattern] : patterns) {
        std::string name = pattern.name;
        std::transform(name.begin(), name.end(), name.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
        if (const auto cost = costs.find(name); cost != costs.end()) {
            costById.emplace(id, std::clamp(cost->second, kLeastFloorCost, kMostFloorCost));
        }
    }
    // Quarters with different floors cost as much as bare ground.
    auto costOf = [&](int x, int y, std::uint8_t quarters) {
        std::optional<std::uint16_t> id;
        for (std::size_t q = 0; q < 4 && floors.contains(level - lowestLevel, y, x); ++q) {
            if ((quarters & (1u << q)) == 0) {
                continue;
            }
            const auto here = static_cast<std::uint16_t>(floors.i16(level - lowestLevel, y, x, q));
            if (id && *id != here) {
                return groundCost;
            }
            id = here;
        }
        if (!id || *id == 0 || !patterns.contains(*id)) {
            return groundCost;
        }
        const auto cost = costById.find(*id);
        return cost != costById.end() ? cost->second : kFloorCost;
    };

    // Quarters of a ground tile are the foundation of the storey above when that storey has floor in
    // each of them, its surface flag set too, and stands less than a storey above the ground at
    // one of the tile's corners at least. A second storey over a ground floor room is a storey up.
    auto raisedAbove = [&](int x, int y, std::uint8_t quarters) {
        const int ground = -lowestLevel, above = 1 - lowestLevel;
        const auto open = surface != nullptr ? surface->at(above, y, x) : std::span<const std::uint8_t>{};
        if (heights == nullptr || open.size() != 4 || !floors.contains(above, y, x)) {
            return false;
        }
        for (std::size_t q = 0; q < 4; ++q) {
            if ((quarters & (1u << q)) != 0 && (floors.i16(above, y, x, q) == 0 || open[q] == 0)) {
                return false;
            }
        }
        for (const auto [dx, dy] : {std::pair{0, 0}, {1, 0}, {0, 1}, {1, 1}}) {
            const int cx = y + dy, cy = x + dx;
            if (heights->contains(ground, cx, cy) && heights->contains(above, cx, cy) &&
                heights->f32(above, cx, cy, 0) - heights->f32(ground, cx, cy, 0) + kHeightTolerance < kStoreyHeight) {
                return true;
            }
        }
        return false;
    };

    // A ground tile is under water when the terrain at one of its corners lies below the water there.
    auto underWater = [&](int x, int y) {
        const int ground = -lowestLevel;
        if (water == nullptr || heights == nullptr) {
            return false;
        }
        for (const auto [dx, dy] : {std::pair{0, 0}, {1, 0}, {0, 1}, {1, 1}}) {
            const int cx = y + dy, cy = x + dx;
            const auto surfaceAt = water->f32(cx, cy);
            if (surfaceAt && heights->contains(ground, cx, cy) && heights->f32(ground, cx, cy, 0) < *surfaceAt) {
                return true;
            }
        }
        return false;
    };

    auto slope = [&](int x, int y) {
        const int ground = -lowestLevel;
        float low = std::numeric_limits<float>::max(), high = std::numeric_limits<float>::lowest();
        for (const auto [dx, dy] : {std::pair{0, 0}, {1, 0}, {0, 1}, {1, 1}}) {
            const int cx = y + dy, cy = x + dx;
            if (heights == nullptr || !heights->contains(ground, cx, cy)) {
                return 0.0f;
            }
            const float h = heights->f32(ground, cx, cy, 0);
            low = std::min(low, h);
            high = std::max(high, h);
        }
        return high > low ? high - low : 0.0f;
    };

    struct TileQuarters {
        std::uint8_t floor = 0, present = 0;
    };
    std::vector<TileQuarters> tiles(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    const auto tileAt = [&](int x, int y) -> TileQuarters& { return tiles[static_cast<std::size_t>(x) * static_cast<std::size_t>(height) + static_cast<std::size_t>(y)]; };
    for (int x = 0; x < width; ++x) {
        for (int y = 0; y < height; ++y) {
            TileQuarters& tile = tileAt(x, y);
            const std::uint8_t surfaced = surfaceQuarters(x, y);
            tile.floor = flooredQuarters(level, x, y);
            tile.present = level == 0 ? surfaced : tile.floor & surfaced;
        }
    }
    std::set<std::pair<int, int>> besideRound;
    if (around.roundCorners != nullptr) {
        for (const auto& corner : *around.roundCorners) {
            for (const auto [dx, dy] : {std::pair{0, 0}, {1, 0}, {0, 1}, {1, 1}}) {
                besideRound.emplace(corner.x - dx, corner.y - dy);
            }
        }
    }
    auto overPool = [&](int x, int y, std::uint8_t quarters) {
        if (!around.pool || besideRound.contains({y, x})) {
            return false;
        }
        for (int q = 0; q < 4; ++q) {
            if ((quarters & (1u << q)) != 0 && around.pool(level - 1, y, x, q)) {
                return true;
            }
        }
        return false;
    };
    // Above the ground one floored quarter is enough at a corner.
    auto standable = [&](int x, int y, std::uint8_t quarters, bool corner) {
        if (x < 0 || y < 0 || x >= width || y >= height) {
            return false;
        }
        const TileQuarters& tile = tileAt(x, y);
        const bool floored = level == 0 || (corner ? (tile.floor & quarters) != 0 : (tile.present & quarters) == quarters);
        return (floored || (around.standIn && around.standIn(level, y, x))) && !overPool(x, y, quarters);
    };
    // The game's quarters at the corners are not always the two that touch the corner.
    auto edgesOf = [&](int x, int y) {
        static constexpr std::array<std::array<int, 2>, 4> kSideSteps{{{-1, 0}, {0, -1}, {1, 0}, {0, 1}}}, kCornerSteps{{{-1, -1}, {1, -1}, {1, 1}, {-1, 1}}};
        static constexpr std::array<std::uint8_t, 4> kCornerQuarters{6, 12, 5, 1};
        FloorEdges edges;
        for (std::size_t i = 0; i < 4; ++i) {
            edges.sides[i] = !standable(x + kSideSteps[i][0], y + kSideSteps[i][1], kSideQuarters[(i + 2) % 4], false);
        }
        for (std::size_t i = 0; i < 4; ++i) {
            edges.corners[i] = !edges.sides[i] && !edges.sides[(i + 1) % 4] &&
                               !standable(x + kCornerSteps[i][0], y + kCornerSteps[i][1], kCornerQuarters[i], true);
        }
        return edges;
    };

    std::vector<RouteItem> items;
    for (int x = 0; x < width; ++x) {
        for (int y = 0; y < height; ++y) {
            const std::uint8_t present = tileAt(x, y).present;
            if (present == 0) {
                continue;
            }
            const bool wet = level == 0 && underWater(x, y);
            const float rise = level == 0 && !wet ? slope(x, y) : 0.0f;
            const FloorEdges outer = edgesOf(x, y);
            const QuarterGroups groups = groupQuarters(present, rooms, level, x, y);
            for (const std::uint8_t quarters : groups.masks) {
                if (quarters == 0) {
                    continue;
                }
                int type = 0;
                float cost = kBlockedCost;
                if (wet || rise >= kSlopeLimit) {
                    type = kSteepType;
                } else if (level == 0 && raisedAbove(x, y, quarters)) {
                    type = kFoundationType;
                } else {
                    cost = std::max(costOf(x, y, quarters), (rise - kSlopeStart) * kSlopeCost);
                }
                addQuarters(items, x, y, quarters, groups.joined, cost, type, outer);
            }
        }
    }
    return items;
}

std::vector<RouteItem> simRingItems(const RouteRect& square, bool target, std::uint32_t owner) {
    struct Ring {
        float growth;
        float cost;
    };
    constexpr Ring kOuter{0.375f, 5.0f}, kMiddle{0.1875f, 7.5f}, kInner{0.0625f, 10.0f};
    std::vector<RouteItem> items;
    for (const Ring& ring : {kOuter, kMiddle, kInner}) {
        if (target && ring.growth == kOuter.growth) {
            continue;
        }
        RouteItem item;
        item.rect = {square.x0 - ring.growth, square.y0 - ring.growth, square.x1 + ring.growth, square.y1 + ring.growth};
        item.cost = ring.cost;
        item.type = 1;
        item.kind = RouteItemKind::Soft;
        item.owner = owner;
        items.push_back(item);
    }
    return items;
}

} // namespace ts2::sim
