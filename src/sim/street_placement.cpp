#include "sim/street_placement.hpp"

#include "sim/placement_walls.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace ts2::sim {

namespace {

constexpr std::size_t kHandFlagsField = 0x28;
constexpr std::int32_t kFixedTile = 0x10000;

bool handFlag(const SimObject& object, std::uint16_t bit) {
    return (static_cast<std::uint16_t>(object.data[kHandFlagsField]) & bit) != 0;
}

} // namespace

bool facesRoad(const SimObject& object) { return handFlag(object, 0x40); }
bool levelsGround(const SimObject& object) { return handFlag(object, 0x800); }

std::int16_t roadFacing(const World& world, const std::function<bool(std::int32_t x, std::int32_t y)>& isStreet) {
    const auto bounds = world.tileBounds().value_or(World::TileBounds{});
    // The bounds' x runs along an object's y.
    const std::int32_t lastX = bounds.maxY, lastY = bounds.maxX;
    if (isStreet(0, 0) && isStreet(lastX, 0)) {
        return 4;
    }
    if (isStreet(0, lastY) && isStreet(lastX, lastY)) {
        return 0;
    }
    return isStreet(0, 0) && isStreet(0, lastY) ? 2 : 6;
}

SnapTarget pulledToRoad(const World& world, const SimObject& object, const SnapTarget& spot) {
    constexpr std::uint16_t kAtRoad = 0x100;
    constexpr float kFromFirst = 7.5f, kFromLast = 6.5f;
    const auto& bounds = world.tileBounds();
    const std::int16_t facing = spot.facing.value_or(object.data[1]);
    if (!bounds || object.definition.field(objd::field::kMultiTileMasterId) == 0) {
        return spot;
    }
    SnapTarget pulled = spot;
    const auto place = [](int offset, float edge) { return static_cast<std::int32_t>(std::lround((static_cast<float>(offset) + edge) * kFixedTile)); };
    world.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& part) {
        if (part.removed || part.data[kLeadTileField] != object.data[kLeadTileField] || !handFlag(part, kAtRoad) ||
            part.definition.field(objd::field::kMultiTileMasterId) == 0) {
            return false;
        }
        const auto [dx, dy] = partOffset(object, part, facing);
        switch (facing) {
        case 0: pulled.y = place(dy, static_cast<float>(bounds->maxX) - kFromLast); break;
        case 2: pulled.x = place(dx, kFromFirst); break;
        case 4: pulled.y = place(dy, kFromFirst); break;
        case 6: pulled.x = place(dx, static_cast<float>(bounds->maxY) - kFromLast); break;
        default: break;
        }
        return false;
    });
    return pulled;
}

std::vector<PartSpot> partsAt(const World& world, const SimObject& object, const SnapTarget& spot) {
    std::vector<PartSpot> spots = partSpots(world, object, spot);
    spots.insert(spots.begin(), PartSpot{object.id, spot.x, spot.y, spot.level, spot.facing.value_or(object.data[1])});
    std::erase_if(spots, [](const PartSpot& s) { return s.x < 0 || s.y < 0 || s.x == kOffLot || s.y == kOffLot; });
    return spots;
}

std::vector<Tile> tilesAt(const World& world, const SimObject& object, const SnapTarget& spot) {
    std::vector<Tile> tiles;
    for (const PartSpot& s : partsAt(world, object, spot)) {
        tiles.push_back({static_cast<std::uint8_t>(s.x / kFixedTile), static_cast<std::uint8_t>(s.y / kFixedTile), static_cast<std::uint8_t>(s.level)});
    }
    return tiles;
}

std::optional<Tile> raisedSunkenTub(const World& world, const SimObject& object, const SnapTarget& spot) {
    constexpr std::size_t kFlagField = 0x08, kCategoryField = 0x3B;
    constexpr std::int16_t kSunken = 0x4000, kHotTub = 0x3D;
    constexpr std::uint8_t kFirstUpperStorey = 2;
    if (object.data[kCategoryField] != kHotTub || (object.data[kFlagField] & kSunken) == 0) {
        return std::nullopt;
    }
    const std::vector<Tile> tiles = tilesAt(world, object, spot);
    if (tiles.empty() || tiles.back().level != kFirstUpperStorey) {
        return std::nullopt;
    }
    const auto [lowX, highX] = std::ranges::minmax(tiles, {}, &Tile::x);
    const auto [lowY, highY] = std::ranges::minmax(tiles, {}, &Tile::y);
    return Tile{static_cast<std::uint8_t>((lowX.x + highX.x) / 2), static_cast<std::uint8_t>((lowY.y + highY.y) / 2), kFirstUpperStorey};
}

std::optional<content::WallSegment> broughtWall(const World& world, const SimObject& object, const SnapTarget& spot) {
    constexpr std::size_t kCategoryField = 0x3B, kWallCutoutsField = 0x45;
    constexpr std::uint16_t kStraightSides = 0x0F;
    constexpr std::int16_t kGarageDoor = 0x6B;
    if (object.data[kCategoryField] != kGarageDoor) {
        return std::nullopt;
    }
    std::vector<PartSpot> spots = partSpots(world, object, spot);
    spots.push_back({object.id, spot.x, spot.y, spot.level, spot.facing.value_or(object.data[1])});
    std::optional<content::WallSegment> wall;
    for (const PartSpot& s : spots) {
        const SimObject* part = world.find(s.id);
        if (part == nullptr || s.x == kOffLot || s.y == kOffLot) {
            return std::nullopt;
        }
        const auto facing = static_cast<std::int16_t>((2 - s.facing) & 7);
        // The walls' x is an object's y.
        for (const auto& e : PlacementWalls::neededEdges(static_cast<std::uint16_t>(part->data[kWallCutoutsField]) & kStraightSides, s.y / kFixedTile,
                                                      s.x / kFixedTile, facing)) {
            const float lowX = static_cast<float>(std::min(e[0], e[2])), lowY = static_cast<float>(std::min(e[1], e[3]));
            const float highX = static_cast<float>(std::max(e[0], e[2])), highY = static_cast<float>(std::max(e[1], e[3]));
            wall = wall ? content::WallSegment{std::min(wall->ax, lowX), std::min(wall->ay, lowY), std::max(wall->bx, highX), std::max(wall->by, highY), wall->level}
                        : content::WallSegment{lowX, lowY, highX, highY, spot.level - 1};
        }
    }
    return wall;
}

} // namespace ts2::sim
