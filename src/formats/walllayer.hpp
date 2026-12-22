#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace ts2::walllayer {

// One wall segment's coverings: ids into the lot's wall pattern map, 0 for none.
struct Entry {
    std::uint32_t wall = 0;  // the segment's id in the room wall graph
    std::uint32_t type = 0;  // the wall style, or for a fence its GUID in the build catalog
    std::uint16_t left = 0;
    std::uint16_t right = 0;
};

// Whether a type is a fence or half wall: a GUID, or the plain picket fence of fences.txt, which
// stands in for fences that aren't installed.
constexpr std::uint32_t kFirstFenceGuid = 0x10000, kPicketFence = 2;
constexpr bool isFence(std::uint32_t type) {
    return type >= kFirstFenceGuid || type == kPicketFence;
}

// cWallLayer (resource type 0x8A84D7B0).
std::vector<Entry> parse(std::span<const std::uint8_t> data);

constexpr std::uint32_t kType = 0x8A84D7B0;

// The layer as the game writes it (version 1). Throws std::runtime_error for a list too long to write.
std::vector<std::uint8_t> write(const std::vector<Entry>& entries);

} // namespace ts2::walllayer
