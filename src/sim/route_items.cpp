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
constexpr float kGroundCost = 1.3f;  // bare ground, a little slower than floor
constexpr float kLeastFloorCost = 0.5f, kMostFloorCost = 10;
// How far apart in height a ground tile's corners are where it starts to cost more and where it blocks.
constexpr float kSlopeStart = 0.5f, kSlopeLimit = 1.0f, kSlopeCost = 20;
// The strip along a floor's edge.
constexpr float kEdgeWidth = 0.125f;
constexpr int kEdgeType = 2;
// The foundation under a raised floor: the tile itself and a margin around it.
constexpr int kLowRoofType = 7, kLowRoofPaddingType = 6;
constexpr int kFoundationType = 7, kFoundationPaddingType = 6;
constexpr float kFoundationMargin = 0.125f;
// Ground under water: the tile and a margin around it, as wide as a foundation's.
constexpr int kSteepType = 15, kSteepPaddingType = 14;  // water has them too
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

std::vector<RouteItem> floorRouteItems(const array3d::Array3D& floors, const array3d::Array3D* heights, const array3d::Array3D* surface,
                                       const std::map<std::uint16_t, stringmap::Entry>& patterns, const std::map<std::string, float>& costs,
                                       int level, int lowestLevel, int width, int height, const terrain::Array2D* water) {
    // Floor grid cells are indexed by the wall graph's x and y. Route tile (x, y) is grid (y, x).
    auto floored = [&](int floorLevel, int x, int y) {
        const int index = floorLevel - lowestLevel;
        if (!floors.contains(index, y, x)) {
            return false;
        }
        for (std::size_t q = 0; q < 4; ++q) {
            if (floors.i16(index, y, x, q) != 0) {
                return true;
            }
        }
        return false;
    };
    std::map<std::uint16_t, float> costById;
    for (const auto& [id, pattern] : patterns) {
        std::string name = pattern.name;
        std::transform(name.begin(), name.end(), name.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
        if (const auto cost = costs.find(name); cost != costs.end()) {
            costById.emplace(id, std::clamp(cost->second, kLeastFloorCost, kMostFloorCost));
        }
    }
    // A tile costs what its dearest quarter does.
    auto costOf = [&](int x, int y) {
        float most = 0;
        for (std::size_t q = 0; q < 4; ++q) {
            const auto id = static_cast<std::uint16_t>(floors.i16(level - lowestLevel, y, x, q));
            if (id != 0) {
                const auto cost = costById.find(id);
                most = std::max(most, cost != costById.end() ? cost->second : kFloorCost);
            }
        }
        return most;
    };

    // A ground tile is the foundation of the storey above when that storey has floor in all four
    // quarters there, its surface flag set in each, and stands less than a storey above the ground at
    // one of the tile's corners at least. A second storey over a ground floor room is a storey up.
    auto raisedAbove = [&](int x, int y) {
        const int ground = -lowestLevel, above = 1 - lowestLevel;
        const auto open = surface != nullptr ? surface->at(above, y, x) : std::span<const std::uint8_t>{};
        if (heights == nullptr || open.size() != 4 || !floors.contains(above, y, x)) {
            return false;
        }
        for (std::size_t q = 0; q < 4; ++q) {
            if (floors.i16(above, y, x, q) == 0 || open[q] == 0) {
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

    // A ground tile open over a pool: no surface in any quarter and floor on the level below.
    auto overPool = [&](int x, int y) {
        const int ground = -lowestLevel;
        const auto open = surface != nullptr && ground >= 1 ? surface->at(ground, y, x) : std::span<const std::uint8_t>{};
        return open.size() == 4 && std::all_of(open.begin(), open.end(), [](std::uint8_t q) { return q == 0; }) && floored(-1, x, y);
    };

    // The tiles that have floor: on the ground, every lot tile but those over a pool and those under
    // water or a raised floor, which block instead (water first).
    std::set<std::pair<int, int>> tiles;
    std::vector<RouteItem> items;
    for (int x = 0; x < width; ++x) {
        for (int y = 0; y < height; ++y) {
            if (level == 0 && overPool(x, y)) {
                continue;
            }
            const bool hasFloor = floored(level, x, y);
            const bool wet = level == 0 && underWater(x, y);
            const float rise = level == 0 && !wet ? slope(x, y) : 0.0f;
            const bool steep = rise >= kSlopeLimit;
            const bool raised = level == 0 && !wet && !steep && raisedAbove(x, y);
            const bool ground = level == 0 && !raised && !wet && !steep;
            const float fx = static_cast<float>(x), fy = static_cast<float>(y);
            if (raised || wet || steep) {
                const float m = kFoundationMargin;
                items.push_back({{fx, fy, fx + 1, fy + 1}, kBlockedCost, raised ? kFoundationType : kSteepType, RouteItemKind::Floor, true, 0});
                items.push_back({{fx - m, fy - m, fx + 1 + m, fy + 1 + m}, kFloorCost, raised ? kFoundationPaddingType : kSteepPaddingType,
                                 RouteItemKind::Floor, true, 0});
            }
            if (!hasFloor && !ground) {
                continue;
            }
            tiles.insert({x, y});
            const float slopeCost = (rise - kSlopeStart) * kSlopeCost;
            const float cost = std::max(hasFloor ? costOf(x, y) : kGroundCost, slopeCost);
            items.push_back({{fx, fy, fx + 1, fy + 1}, cost, 0, RouteItemKind::Floor, true, 0});
        }
    }
    // A strip inside each tile along every edge without floor beyond it, and a small square in each
    // inside corner. On the ground only the lot's border and pools count as edges.
    const float s = kEdgeWidth;
    auto strip = [&](RouteRect r) { items.push_back({r, kFloorCost, kEdgeType, RouteItemKind::Floor, true, 0}); };
    for (const auto& [x, y] : tiles) {
        const float fx = static_cast<float>(x), fy = static_cast<float>(y);
        auto has = [&](int dx, int dy) {
            const int nx = x + dx, ny = y + dy;
            return level == 0 ? nx >= 0 && ny >= 0 && nx < width && ny < height && !overPool(nx, ny) : tiles.contains({nx, ny});
        };
        if (!has(-1, 0)) strip({fx, fy, fx + s, fy + 1});
        if (!has(1, 0)) strip({fx + 1 - s, fy, fx + 1, fy + 1});
        if (!has(0, -1)) strip({fx, fy, fx + 1, fy + s});
        if (!has(0, 1)) strip({fx, fy + 1 - s, fx + 1, fy + 1});
        for (const auto [dx, dy] : {std::pair{-1, -1}, {1, -1}, {-1, 1}, {1, 1}}) {
            if (has(dx, 0) && has(0, dy) && !has(dx, dy)) {
                const float cx = dx < 0 ? fx : fx + 1 - s, cy = dy < 0 ? fy : fy + 1 - s;
                strip({cx, cy, cx + s, cy + s});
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
