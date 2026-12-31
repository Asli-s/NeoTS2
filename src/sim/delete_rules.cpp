#include "sim/delete_rules.hpp"

#include "sim/world.hpp"

#include <algorithm>
#include <cstddef>

namespace ts2::sim {

namespace {

constexpr std::size_t kContainerField = 2, kMoveFlagsField = 0x2B, kCategoryField = 0x3B, kValueFlagsField = 0x6A;
constexpr std::int16_t kWorthless = 0x02;

bool anythingInSlots(const World& world, std::span<const std::int16_t> parts) {
    return std::ranges::any_of(parts, [&](std::int16_t id) {
        const SimObject* part = world.find(id);
        return part != nullptr && !directContents(world, *part).empty();
    });
}

bool contentsInUse(const World& world, std::span<const std::int16_t> parts) {
    return std::ranges::any_of(parts, [&](std::int16_t id) {
        const SimObject* part = world.find(id);
        return part != nullptr && std::ranges::any_of(directContents(world, *part), [&](std::int16_t inside) { return isInUse(*world.find(inside)); });
    });
}

} // namespace

bool isInUse(const SimObject& object) {
    constexpr std::size_t kFlagsField = 8, kUseCountField = 0x3E;
    constexpr std::int16_t kInUseFlag = 0x20;
    return object.data[kUseCountField] > 0 || (object.data[kFlagsField] & kInUseFlag) != 0;
}

std::vector<std::int16_t> directContents(const World& world, const SimObject& container) {
    std::vector<std::int16_t> out;
    for (const std::int16_t id : container.slots) {
        const SimObject* inside = id > 0 ? world.find(id) : nullptr;
        // A broken save can name one object in several slots.
        if (inside != nullptr && inside->data[kContainerField] == container.id && std::ranges::find(out, id) == out.end()) {
            out.push_back(id);
        }
    }
    return out;
}

void slotContents(const World& world, const SimObject& container, std::vector<std::int16_t>& out, int depth) {
    constexpr int kDepthLimit = 8;  // slots inside slots, and a broken save can make a loop
    if (depth >= kDepthLimit) {
        return;
    }
    for (const std::int16_t id : directContents(world, container)) {
        out.push_back(id);
        slotContents(world, *world.find(id), out, depth + 1);
    }
}

bool simInSlots(const World& world, std::span<const std::int16_t> parts) {
    return std::ranges::any_of(parts, [&](std::int16_t id) {
        std::vector<std::int16_t> contents;
        if (const SimObject* part = world.find(id)) {
            slotContents(world, *part, contents);
        }
        return std::ranges::any_of(contents, [&](std::int16_t inside) { return world.find(inside)->isPerson(); });
    });
}

int moveRefusal(const World& world, const SimObject& lead, std::span<const std::int16_t> parts, bool lotKeeps) {
    constexpr std::int16_t kMovable = 0x02, kSimsInSlotsAllowed = 0x80;
    constexpr int kCantMove = 0x26, kPartInUse = 0x27, kSimInSlots = 0x39, kSlotsInUse = 0x3A;
    const std::int16_t flags = lead.data[kMoveFlagsField];
    if ((flags & kMovable) == 0 || lotKeeps) {
        return kCantMove;
    }
    const auto partInUse = [&](std::int16_t id) {
        const SimObject* part = world.find(id);
        return part != nullptr && isInUse(*part);
    };
    if (std::ranges::any_of(parts, partInUse)) {
        return kPartInUse;
    }
    if ((flags & kSimsInSlotsAllowed) == 0 && simInSlots(world, parts)) {
        return kSimInSlots;
    }
    return contentsInUse(world, parts) ? kSlotsInUse : 0;
}

int deleteRefusal(const World& world, const SimObject& lead, std::span<const std::int16_t> parts, bool lotKeeps,
                  const std::function<std::optional<bool>()>& askObject) {
    constexpr std::int16_t kNotMoveTested = 0xA7, kDeletedWithContents = 0x25;  // of data 0x3B
    constexpr std::int16_t kDeletable = 0x08;                                  // of data 0x2B
    constexpr int kSomethingInside = 0x38;
    const int move = lead.data[kCategoryField] == kNotMoveTested ? 0 : moveRefusal(world, lead, parts, lotKeeps);
    // The game asks the object's tree even when the move test failed.
    if (const auto allowed = askObject()) {
        return *allowed ? move : kCantDelete;
    }
    const bool worthless = (lead.data[kValueFlagsField] & kWorthless) != 0;
    if (!worthless && (lead.data[kMoveFlagsField] & kDeletable) == 0) {
        return kCantDelete;
    }
    const bool holds = anythingInSlots(world, parts) && !(worthless && lead.data[kCategoryField] == kDeletedWithContents);
    if (!holds) {
        return move;
    }
    return move == 0 ? kSomethingInside : std::min(move, kSomethingInside);
}

} // namespace ts2::sim
