#include "sim/floor_check.hpp"

#include "content/round_pool_corner.hpp"

#include <algorithm>

namespace ts2::sim {

namespace {

constexpr int kQuarters = 4;
constexpr int kOverPool = 0x56, kInPond = 0x57, kOnBeach = 0xA5, kNotLevel = 0x53, kNotHeldUp = 0x52, kObjectInTheWay = 0x55, kObjectNeedsFloor = 0x54;
// Object data 0x2A: the object may stand on a floor, on the ground, or over nothing.
constexpr std::uint16_t kOnFloor = 0x1, kOnGround = 0x2, kOverNothing = 0x200;
constexpr std::array<std::array<std::int32_t, 2>, 4> kCorners{{{0, 0}, {1, 0}, {0, 1}, {1, 1}}};

const array3d::Array3D* gridOf(const content::Lot& lot, std::uint32_t instance, std::size_t elementSize) {
    const auto grid = lot.grids.find(instance);
    return grid != lot.grids.end() && grid->second.elementSize == elementSize ? &grid->second : nullptr;
}

std::int32_t groundLevel(const content::Lot& lot) {
    return static_cast<std::int32_t>(content::groundGridLevel(lot));
}

bool covers(const FloorTile& tile, int quarter) {
    return (tile.quarters >> quarter & 1) != 0;
}

// The lot's bounds in the floor grid's axes, which count from its first tile.
std::int64_t lastX(const content::WorldBounds& b) { return std::int64_t{b.maxX} - b.minX; }
std::int64_t lastY(const content::WorldBounds& b) { return std::int64_t{b.maxY} - b.minY; }

bool levelOnLot(const content::Lot& lot, std::int32_t level) {
    const std::int32_t storey = level - groundLevel(lot);
    return storey >= lot.worldBounds->minLevel && storey <= lot.worldBounds->maxLevel;
}

bool onLot(const content::Lot& lot, const FloorTile& t) {
    return lot.worldBounds && t.x >= 0 && t.y >= 0 && t.x <= lastX(*lot.worldBounds) && t.y <= lastY(*lot.worldBounds) && levelOnLot(lot, t.level);
}

bool insideRing(const content::Lot& lot, const FloorTile& t) {
    return onLot(lot, t) && t.x > 0 && t.y > 0 && t.x < lastX(*lot.worldBounds) && t.y < lastY(*lot.worldBounds);
}

bool locked(const content::Lot& lot, const FloorTile& t) {
    const auto grid = lot.grids.find(content::kLockedTileGridInstance);
    if (grid == lot.grids.end()) {
        return false;
    }
    const auto cell = grid->second.at(t.level, t.x, t.y);
    return !cell.empty() && cell[0] != 0;
}

bool closed(const FloorRules& rules, const FloorTile& t) {
    return rules.tileLocks && (locked(rules.lot, t) || !insideRing(rules.lot, t));
}

// The platform region all of the quarters share, -1 for none.
std::int32_t sharedRegion(const content::Lot& lot, const FloorTile& t) {
    const auto* grid = gridOf(lot, content::kPlatformRegionGridInstance, 16);
    if (grid == nullptr || !onLot(lot, t) || !grid->contains(t.level, t.x, t.y)) {
        return -1;
    }
    std::optional<std::int32_t> shared;
    for (int q = 0; q < kQuarters; ++q) {
        if (!covers(t, q)) {
            continue;
        }
        const auto region = static_cast<std::int32_t>(grid->u32(t.level, t.x, t.y, static_cast<std::size_t>(q)));
        if (region != shared.value_or(region)) {
            return -1;
        }
        shared = region;
    }
    return shared.value_or(-1);
}

// A tile over the corner of a rounded pool may have floor on its dry part.
bool overPool(const content::Lot& lot, const FloorTile& t) {
    constexpr std::int32_t kPool = 3, kOtherPool = 5;
    const std::int32_t below = sharedRegion(lot, {t.level - 1, t.x, t.y, t.quarters});
    return (below == kPool || below == kOtherPool) && !content::curvedPoolOnTile(lot, t.x, t.y);
}

// Only the ground storey has ponds.
bool inPond(const content::Lot& lot, const FloorTile& t) {
    const auto* heights = gridOf(lot, content::kFloorHeightGridInstance, 4);
    const auto water = lot.flatGrids.find(content::kWaterHeightGridInstance);
    if (t.level != groundLevel(lot) || heights == nullptr || water == lot.flatGrids.end() || !lot.worldBounds) {
        return false;
    }
    return std::ranges::any_of(kCorners, [&](const auto& c) {
        const std::int32_t x = t.x + c[0], y = t.y + c[1];
        const auto surface = water->second.f32(x + lot.worldBounds->minX, y + lot.worldBounds->minY);
        return surface && heights->contains(t.level, x, y) && heights->f32(t.level, x, y, 0) < *surface;
    });
}

// The point tested is a third of a tile from the middle toward each side covered.
bool onBeach(const FloorRules& rules, const FloorTile& t) {
    constexpr int kAllBands = 7;
    constexpr float kToQuarter = 1.0f / 3.0f;
    if (t.level != groundLevel(rules.lot) || !rules.lot.worldBounds) {
        return false;
    }
    const auto& b = *rules.lot.worldBounds;
    const auto toward = [&](int low, int high) { return (covers(t, high) ? kToQuarter : 0.0f) - (covers(t, low) ? kToQuarter : 0.0f); };
    const float x = static_cast<float>(t.x + b.minX) + 0.5f + toward(0, 2), y = static_cast<float>(t.y + b.minY) + 0.5f + toward(3, 1);
    return content::isBeachLocation(b, rules.beachSide, x, y, kAllBands);
}

// The game compares the four corner heights exactly.
bool isLevel(const content::Lot& lot, const FloorTile& t) {
    const auto* heights = gridOf(lot, content::kFloorHeightGridInstance, 4);
    if (heights == nullptr || !heights->contains(t.level, t.x, t.y) || !heights->contains(t.level, t.x + 1, t.y + 1)) {
        return false;
    }
    const float z = heights->f32(t.level, t.x, t.y, 0);
    return std::ranges::all_of(kCorners, [&](const auto& c) { return heights->f32(t.level, t.x + c[0], t.y + c[1], 0) == z; });
}

bool lowBelow(const content::Lot& lot, const FloorTile& t) {
    constexpr float kStorey = 3.0f;
    const auto* heights = gridOf(lot, content::kFloorHeightGridInstance, 4);
    return heights != nullptr && std::ranges::any_of(kCorners, [&](const auto& c) {
        const std::int32_t x = t.x + c[0], y = t.y + c[1];
        return heights->contains(t.level, x, y) && heights->contains(t.level - 1, x, y) &&
               heights->f32(t.level, x, y, 0) - heights->f32(t.level - 1, x, y, 0) < kStorey;
    });
}

const std::vector<FloorObject>& objectsOn(const FloorObjects& objects, const FloorTile& t) {
    static const std::vector<FloorObject> kNone;
    const auto found = objects.find({t.level, t.x, t.y});
    return found != objects.end() ? found->second : kNone;
}

// Above the ground an object may lose the floor over a foundation or deck, or on a stage.
bool onPlatform(const content::Lot& lot, const FloorTile& t) {
    constexpr std::int32_t kFirstUnderFloor = 0, kLastUnderFloor = 2;  // the foundation and both decks
    constexpr std::int32_t kStage = 4;
    const std::int32_t below = sharedRegion(lot, {t.level - 1, t.x, t.y, t.quarters});
    return (below >= kFirstUnderFloor && below <= kLastUnderFloor) || sharedRegion(lot, t) == kStage;
}

} // namespace

bool floorObjectsBlock(const FloorRules& rules, const FloorTile& tile) {
    if (std::ranges::any_of(objectsOn(rules.objects, tile), [](const FloorObject& o) { return (o.placement & kOnFloor) == 0; })) {
        return true;
    }
    const FloorTile below{tile.level - 1, tile.x, tile.y, tile.quarters};
    return onLot(rules.lot, below) && lowBelow(rules.lot, tile) &&
           std::ranges::any_of(objectsOn(rules.objects, below), [&](const FloorObject& o) { return !rules.belowExempt || !rules.belowExempt(o); });
}

bool floorTileOpen(const content::Lot& lot, const FloorTile& tile) {
    return onLot(lot, tile) && !locked(lot, tile);
}

bool wholeFloor(const content::Lot& lot, const FloorTile& tile) {
    const auto* floors = gridOf(lot, content::kFloorGridInstance, 2 * kQuarters);
    const auto* surfaces = gridOf(lot, content::kSurfaceGridInstance, kQuarters);
    if (floors == nullptr || surfaces == nullptr || !floors->contains(tile.level, tile.x, tile.y) || !surfaces->contains(tile.level, tile.x, tile.y)) {
        return false;
    }
    const auto surface = surfaces->at(tile.level, tile.x, tile.y);
    for (int q = 0; q < kQuarters; ++q) {
        const auto k = static_cast<std::size_t>(q);
        if (covers(tile, q) && (floors->i16(tile.level, tile.x, tile.y, k) == 0 || k >= surface.size() || surface[k] == 0)) {
            return false;
        }
    }
    return true;
}

std::optional<int> floorLayRefusal(const FloorRules& rules, const FloorTile& tile) {
    if (closed(rules, tile)) {
        return kFloorTileClosed;
    }
    if (overPool(rules.lot, tile)) {
        return kOverPool;
    }
    if (inPond(rules.lot, tile)) {
        return kInPond;
    }
    if (onBeach(rules, tile)) {
        return kOnBeach;
    }
    const bool upstairs = tile.level > groundLevel(rules.lot);
    if (upstairs && !isLevel(rules.lot, tile)) {
        return kNotLevel;
    }
    if (upstairs && rules.heldUp && !rules.heldUp(tile.level, tile.x, tile.y)) {
        return kNotHeldUp;
    }
    return floorObjectsBlock(rules, tile) ? std::optional(kObjectInTheWay) : std::nullopt;
}

std::optional<int> floorTakeUpRefusal(const FloorRules& rules, const FloorTile& tile) {
    if (closed(rules, tile)) {
        return kFloorTileClosed;
    }
    const std::int32_t ground = groundLevel(rules.lot);
    if (tile.level < ground) {
        return std::nullopt;
    }
    const bool upstairs = tile.level > ground;
    const std::uint16_t needed = upstairs ? kOverNothing : kOnGround;
    const bool needsFloor = std::ranges::any_of(objectsOn(rules.objects, tile), [&](const FloorObject& o) { return (o.placement & needed) == 0; });
    return needsFloor && !(upstairs && onPlatform(rules.lot, tile)) ? std::optional(kObjectNeedsFloor) : std::nullopt;
}

} // namespace ts2::sim
