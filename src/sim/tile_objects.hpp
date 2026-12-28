#pragma once

#include "sim/step_over.hpp"
#include "sim/world.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

namespace ts2::sim {

// Whether the object is one of those standing on `tile`, as searches by tile see them. An object on a
// fence post (object data 0x2A bit 0x2000), such as a post lamp, belongs to the post and to no tile.
inline bool standsOnTile(const SimObject& object, const Tile& tile) {
    constexpr std::size_t kPlacementFlagsField = 0x2A;
    constexpr std::int16_t kOnFencePost = 0x2000;
    return object.tile == tile && (object.data[kPlacementFlagsField] & kOnFencePost) == 0;
}

// OBJD 0x4E, or a door that keeps room to open (object data 0x0D bits 0x50).
inline bool spansTiles(const SimObject& object) {
    constexpr std::size_t kSpansTilesField = 0x4E, kWallFlagsField = 0x0D;
    constexpr std::uint16_t kDoorType = 8, kDoorKeepsRoom = 0x50;
    return object.definition.field(objd::field::kMultiTileMasterId) == 0 &&
           (object.definition.field(kSpansTilesField) != 0 ||
            (object.definition.field(objd::field::kType) == kDoorType && (object.data[kWallFlagsField] & kDoorKeepsRoom) != 0));
}

// A step-over portal saved in no tile's list stays out until it is put on a tile again.
inline bool keptOffLists(const SimObject& object) { return object.tileOrder == 0 && object.definition.guid() == kStepOverGuid; }

inline bool listedOnTile(const SimObject& object, const Tile& tile) {
    return standsOnTile(object, tile) && !spansTiles(object) && !keptOffLists(object);
}

// It keeps the tile it was loaded on, but isn't in that tile's list.
inline bool inSlot(const SimObject& object) {
    constexpr std::size_t kContainerField = 2;
    return object.data[kContainerField] > 0;
}

inline std::optional<Tile> scriptTile(const World& world, const SimObject& object) {
    constexpr std::size_t kContainerField = 2;
    constexpr int kDepthLimit = 16;  // a broken lot's objects can hold each other in a ring
    const SimObject* holder = &object;
    for (int depth = 0; inSlot(*holder); ++depth) {
        holder = depth < kDepthLimit ? world.find(holder->data[kContainerField]) : nullptr;
        if (holder == nullptr) {
            return object.tile;
        }
    }
    return holder->tile;
}

// Objects never put on a tile go by id.
inline bool earlierOnTile(const SimObject& a, const SimObject& b) {
    return a.tileOrder != b.tileOrder ? a.tileOrder < b.tileOrder : a.id < b.id;
}

inline std::vector<const SimObject*> tileList(const World& world, const Tile& tile) {
    std::vector<const SimObject*> list;
    world.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& o) {
        if (!inSlot(o) && listedOnTile(o, tile)) {
            list.push_back(&o);
        }
        return false;
    });
    std::ranges::sort(list, [](const SimObject* a, const SimObject* b) { return earlierOnTile(*a, *b); });
    return list;
}

// The tile's list from the first object that isn't being deleted, then what stands in the slots of each,
// from the last of the list back to the first, with what an object holds right after it.
inline std::vector<const SimObject*> tileWalk(const World& world, const Tile& tile) {
    std::vector<const SimObject*> walk = tileList(world, tile);
    walk.erase(walk.begin(), std::ranges::find(walk, false, &SimObject::deleting));
    std::vector<const SimObject*> open = walk;
    while (!open.empty()) {
        const SimObject* holder = open.back();
        open.pop_back();
        if (inSlot(*holder)) {
            // A broken lot's objects can hold each other in a ring.
            if (std::ranges::find(walk, holder) != walk.end()) {
                continue;
            }
            walk.push_back(holder);
        }
        for (auto slot = holder->slots.rbegin(); slot != holder->slots.rend(); ++slot) {
            const SimObject* held = *slot != 0 ? world.find(*slot) : nullptr;
            if (held != nullptr && inSlot(*held)) {
                open.push_back(held);
            }
        }
    }
    return walk;
}

// What stands in a slot, such as a sink in its counter, doesn't count.
template <typename Predicate>
const SimObject* lastOnTile(const World& world, const Tile& tile, Predicate matches) {
    const SimObject* last = nullptr;
    world.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& o) {
        if (!inSlot(o) && listedOnTile(o, tile) && (last == nullptr || earlierOnTile(*last, o)) && matches(o)) {
            last = &o;
        }
        return false;
    });
    return last;
}

} // namespace ts2::sim
