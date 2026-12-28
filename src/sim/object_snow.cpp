#include "sim/object_snow.hpp"

#include "scene/lot_parts.hpp"
#include "scene/lot_scene_builder.hpp"
#include "sim/lot_world.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace ts2::sim {

namespace {

constexpr std::size_t kContainerField = 0x02, kFacingField = 0x01, kWallPlacementField = 0x0D, kCategoryField = 0x3B, kSnowFlagsField = 0x62;

struct Place {
    std::int32_t storey = 0;
    float x = 0, y = 0;
};

// An object's x runs along the lot's y.
Place placeOf(const SimObject& o) {
    constexpr float kFixed = 65536.0f;
    return {o.level - 1, static_cast<float>(o.y) / kFixed, static_cast<float>(o.x) / kFixed};
}

// Kinds of objects that never show snow, and whatever stands in a bay window.
bool staysBare(const World& world, const SimObject& o) {
    constexpr std::int16_t kNoSnow = 0x08;
    static constexpr std::int16_t kBareCategories[] = {0x02, 0x03, 0x52, 0x53, 0x67, 0x68, 0x76};
    constexpr std::uint32_t kWeddingArchGroup = 0x7F6C4753;
    constexpr std::size_t kBuildTypeField = 0x4B;  // of the object definition
    constexpr std::uint32_t kBayWindow = 0x93;
    if ((o.data[kSnowFlagsField] & kNoSnow) != 0 || o.group == kWeddingArchGroup ||
        std::ranges::find(kBareCategories, o.data[kCategoryField]) != std::end(kBareCategories)) {
        return true;
    }
    const SimObject* holder = o.data[kContainerField] > 0 ? world.find(o.data[kContainerField]) : nullptr;
    return holder != nullptr && holder->definition.field(kBuildTypeField) == kBayWindow;
}

// Whether an object with this data keeps the weather off its tile.
bool keepsWeatherOff(std::int16_t category, std::int16_t snowFlags) {
    static constexpr std::int16_t kShelteringCategories[] = {0x68, 0xA0, 0xAE};
    constexpr std::int16_t kKeepsSnowOff = 0x20, kOnlyFlattens = 0x10;
    return std::ranges::find(kShelteringCategories, category) != std::end(kShelteringCategories) ||
           (snowFlags & (kKeepsSnowOff | kOnlyFlattens)) == kKeepsSnowOff;
}

} // namespace

void SnowReach::readGrids(const content::Lot& lot) {
    for (std::size_t layer = 0; layer < regions_.size(); ++layer) {
        if (const auto graph = lot.layerGraphs.find(content::kLayerGraphInstances[layer]); graph != lot.layerGraphs.end()) {
            regions_[layer] = RoomMap(graph->second);
        }
    }
    outside_ = OutsideGrid(lot, regions_[1]);
}

SnowReach::SnowReach(const content::Lot& lot) {
    readGrids(lot);
    const World::LockedTile locked = lockedTiles(lot);
    for (const auto& saved : lot.objects) {
        const auto& data = saved.state.data;
        const auto& at = saved.state.header.location;
        // A tile's number and a level are bytes, which also keeps broken places out.
        constexpr float kMostTiles = 256;
        const std::int32_t level = saved.state.header.value1;
        const bool onLot = level >= 0 && level <= 255 && at[0] >= 0 && at[0] < kMostTiles && at[1] >= 0 && at[1] < kMostTiles;
        if (saved.state.person || data.size() <= kSnowFlagsField || !onLot || !keepsWeatherOff(data[kCategoryField], data[kSnowFlagsField])) {
            continue;
        }
        const std::int32_t storey = level - 1, x = static_cast<std::int32_t>(at[1]), y = static_cast<std::int32_t>(at[0]);
        if (!locked || !locked(storey, x, y).value_or(false)) {
            sheltered_.insert({storey, x, y});
        }
    }
}

SnowReach::SnowReach(const content::Lot& lot, const World& world) {
    readGrids(lot);
    world.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& o) {
        if (keepsWeatherOff(o.data[kCategoryField], o.data[kSnowFlagsField]) && o.tile) {
            const std::int32_t storey = o.level - 1, x = o.tile->y, y = o.tile->x;
            if (!world.lockedTile() || !world.lockedTile()(storey, x, y).value_or(false)) {
                sheltered_.insert({storey, x, y});
            }
        }
        return false;
    });
}

bool SnowReach::open(std::int32_t storey, float x, float y) const { return outside_.open(storey, x, y).value_or(false); }

bool SnowReach::unsheltered(std::int32_t storey, float x, float y) const {
    return open(storey, x, y) && !sheltered_.contains({storey, static_cast<std::int32_t>(std::floor(x)), static_cast<std::int32_t>(std::floor(y))});
}

bool SnowReach::shelters(const SimObject& object) const {
    if (object.x == kOffLot || object.y == kOffLot) {
        return false;
    }
    const auto [storey, x, y] = placeOf(object);
    return !unsheltered(storey, x, y);
}

bool SnowReach::liesOn(const World& world, const SimObject& object) const {
    constexpr std::uint16_t kDoor = 8, kWindow = 9, kStairsPortal = 12;
    if (object.x == kOffLot || object.y == kOffLot || staysBare(world, object)) {
        return false;
    }
    const auto [storey, x, y] = placeOf(object);
    const auto kind = object.definition.field(objd::field::kType);
    if (kind == kDoor || kind == kWindow) {
        return liesOnPortal(object, storey, x, y);
    }
    const bool sky = open(storey, x, y);
    const auto tx = static_cast<std::int32_t>(std::floor(x)), ty = static_cast<std::int32_t>(std::floor(y));
    const bool sheltered = sheltered_.contains({storey, tx, ty});
    if (sky && !sheltered) {
        return true;
    }
    // Under cover there is still snow where no walls or roof enclose the place.
    constexpr std::uint8_t kCovered = 0x10;
    const bool covered = sheltered || (outside_.tile(storey, tx, ty) & kCovered) != 0;
    return covered && kind != kStairsPortal && regions_[0].roomAt(storey, x, y) <= 0 && regions_[1].roomAt(storey, x, y) <= 0;
}

// On a door or window when either side of its wall is in the open. Across a tile, any of its quarters.
bool SnowReach::liesOnPortal(const SimObject& object, std::int32_t storey, float x, float y) const {
    constexpr float kBeside = 0.1f;
    const std::int16_t facing = object.data[kFacingField];
    if (facing % 2 != 0) {
        return open(storey, x - kBeside, y) || open(storey, x + kBeside, y) || open(storey, x, y - kBeside) || open(storey, x, y + kBeside);
    }
    // Only the tile's edges, a diagonal one has no beside.
    constexpr std::int16_t kWallObject = 0x400, kSides = 0xF;
    const auto edges = scene::hidesWithWalls(kWallObject, static_cast<std::int16_t>(object.data[kWallPlacementField] & kSides));
    if (edges.empty()) {
        return false;
    }
    const scene::Transform at = scene::Transform::at(x, y, 0, scene::lotscene::facingAngle(facing));
    float middle[3] = {edges[0][0], edges[0][1], 0}, across[3] = {edges[0][0] * kBeside, edges[0][1] * kBeside, 0};
    at.apply(middle, true);
    at.apply(across, false);
    return open(storey, middle[0] - across[0], middle[1] - across[1]) || open(storey, middle[0] + across[0], middle[1] + across[1]);
}

} // namespace ts2::sim
