#include "sim/ground_click.hpp"

#include "content/lot.hpp"
#include "sim/idle_spot.hpp"
#include "sim/snap.hpp"
#include "sim/vm.hpp"

#include <algorithm>
#include <cmath>

namespace ts2::sim {

GroundPoint clearOfWalls(const WallTiles& walls, GroundPoint p) {
    constexpr float kClearance = 0.45f, kPast = 0.001f, kRoot2 = 1.41421356f;
    if (!(p.x >= 0 && p.y >= 0 && p.x < 256 && p.y < 256)) {
        return p;
    }
    // The walls are those of the clicked tile, even once the point has moved.
    const std::uint8_t sides = walls.at(p.level - 1, static_cast<int>(p.x), static_cast<int>(p.y));
    const auto low = [](float v) { return v - std::floor(v); };
    const auto high = [](float v) { return std::ceil(v) - v; };
    if ((sides & WallTiles::kLowY) && low(p.y) < kClearance) {
        p.y += kClearance - low(p.y) + kPast;
    }
    if ((sides & WallTiles::kLowX) && low(p.x) < kClearance) {
        p.x += kClearance - low(p.x) + kPast;
    }
    if ((sides & WallTiles::kHighY) && high(p.y) < kClearance) {
        p.y -= kClearance - high(p.y) + kPast;
    }
    if ((sides & WallTiles::kHighX) && high(p.x) < kClearance) {
        p.x -= kClearance - high(p.x) + kPast;
    }
    // Across the tile the game moves the point along the wall's direction, not away from it.
    if (sides & WallTiles::kDiagonalFalling) {
        const float d = (low(p.y) - high(p.x)) / kRoot2;
        if (d >= 0 && d < kClearance) {
            const float s = (kClearance - d + kPast) / kRoot2;
            p.x += s;
            p.y -= s;
        } else if (d < 0 && d > -kClearance) {
            const float s = (d + kClearance + kPast) / kRoot2;
            p.x -= s;
            p.y += s;
        }
    }
    if (sides & WallTiles::kDiagonalRising) {
        const float d = (low(p.y) - low(p.x)) / kRoot2;
        if (d >= 0 && d < kClearance) {
            const float s = (kClearance - d + kPast) / kRoot2;
            p.x += s;
            p.y += s;
        } else if (d < 0 && d > -kClearance) {
            const float s = (d + kClearance + kPast) / kRoot2;
            p.x -= s;
            p.y -= s;
        }
    }
    return p;
}

std::array<float, 2> clearOfFootprints(std::span<const GameRect> footprints, std::array<float, 2> point, float radius) {
    constexpr float kPast = 0.0001f, kLongest = 0.0002f;
    const auto along = [radius](float low, float high, float at, float move) {
        if ((low + high) * 0.5f >= at) {
            return std::min(move, low - radius - kPast - at);
        }
        return at < high + radius ? std::max(move, high + radius + kPast - at) : move;
    };
    float dx = 0, dy = 0;
    for (const GameRect& r : footprints) {
        if (point[0] >= r.x0 - radius && point[0] <= r.x1 + radius && point[1] >= r.y0 - radius && point[1] <= r.y1 + radius) {
            dx = along(r.x0, r.x1, point[0], dx);
            dy = along(r.y0, r.y1, point[1], dy);
        }
    }
    const bool xShorter = std::fabs(dx) < std::fabs(dy);
    if (xShorter || std::fabs(dx) < radius + kLongest) {
        point[0] += dx;
    }
    if (!xShorter || std::fabs(dy) < radius + kLongest) {
        point[1] += dy;
    }
    return point;
}

bool isBeachPoint(const World& world, double x, double y, int mask) {
    if (!world.tileBounds()) {
        return false;
    }
    const auto& b = *world.tileBounds();
    const content::WorldBounds bounds{b.minX, b.minY, b.minLevel, b.maxX, b.maxY, b.maxLevel};
    // The lot's x runs along an object's y.
    return content::isBeachLocation(bounds, world.lotShape().beachSide, y, x, mask);
}

SimObject* groundDestination(Vm& vm, World& world, const SimObject* sim, GroundPoint point) {
    if (sim == nullptr || !(point.x >= 0 && point.y >= 0 && point.x < 256 && point.y < 256)) {
        return nullptr;
    }
    GroundPoint at = point;
    if (const auto& clear = world.clearSpot()) {
        const auto spot = clear(*sim, point.x, point.y, point.level);
        at.x = spot[0];
        at.y = spot[1];
    }
    at = clearOfWalls(world.walls(), at);
    // The slope between a beach's sand and its sea, which Sims only cross through the beach's portals,
    // gets the plain one.
    constexpr int kGround = 1, kSea = 1, kSand = 4;
    std::uint32_t kind = destination::kGoHere;
    if (world.inPoolWater(point.level - 1, point.y, point.x)) {  // the platform grid runs along an object's y and x
        kind = destination::kSwimHere;
    } else if (world.openWater(static_cast<int>(point.y), static_cast<int>(point.x))) {
        kind = destination::kFishHere;
    } else if (point.level == kGround && (isBeachPoint(world, point.x, point.y, kSand) || isBeachPoint(world, point.x, point.y, kSea))) {
        kind = destination::kBeachGoHere;
    }
    SimObject* made = vm.create(kind);
    if (made == nullptr && kind == destination::kFishHere) {
        made = vm.create(destination::kGoHere);  // fishing came with Seasons
    }
    if (made == nullptr) {
        return nullptr;
    }
    if (const auto& fits = world.objectFits(); fits && !fits(*made, at.x, at.y, at.level, made->data[1])) {
        vm.removeObject(*made);
        return nullptr;
    }
    SnapTarget target;
    target.x = static_cast<std::int32_t>(at.x * 65536.0f);
    target.y = static_cast<std::int32_t>(at.y * 65536.0f);
    target.level = at.level;
    snapTo(world, *made, target);
    return made;
}

} // namespace ts2::sim
