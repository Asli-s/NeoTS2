#include "sim/object_snow.hpp"

#include "scene/lot_parts.hpp"
#include "scene/lot_scene_builder.hpp"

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
    constexpr std::int16_t kBareCategories[] = {0x02, 0x03, 0x52, 0x53, 0x67, 0x68, 0x76};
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

} // namespace

SnowReach::SnowReach(const content::Lot& lot, const World& world) {
    for (std::size_t layer = 0; layer < regions_.size(); ++layer) {
        if (const auto graph = lot.layerGraphs.find(content::kLayerGraphInstances[layer]); graph != lot.layerGraphs.end()) {
            regions_[layer] = RoomMap(graph->second);
        }
    }
    outside_ = OutsideGrid(lot, regions_[1]);
    world.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& o) {
        constexpr std::int16_t kShelteringCategories[] = {0x68, 0xA0, 0xAE};
        constexpr std::int16_t kKeepsSnowOff = 0x20, kOnlyFlattens = 0x10;
        const bool shelters = std::ranges::find(kShelteringCategories, o.data[kCategoryField]) != std::end(kShelteringCategories) ||
                              (o.data[kSnowFlagsField] & (kKeepsSnowOff | kOnlyFlattens)) == kKeepsSnowOff;
        if (shelters && o.tile) {
            const std::int32_t storey = o.level - 1, x = o.tile->y, y = o.tile->x;
            if (!world.lockedTile() || !world.lockedTile()(storey, x, y).value_or(false)) {
                sheltered_.insert({storey, x, y});
            }
        }
        return false;
    });
}

bool SnowReach::open(std::int32_t storey, float x, float y) const { return outside_.open(storey, x, y).value_or(false); }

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
    const auto edges = scene::doorwayEdges(object.definition.field(objd::field::kType), object.data[kWallPlacementField]);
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
