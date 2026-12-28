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

// The plain picket fence of fences.txt stands in for fences that aren't installed.
constexpr std::uint32_t kFirstFenceGuid = 0x10000, kPicketFence = 2;
// Half walls count too.
[[nodiscard]] bool isFence(std::uint32_t type);
// Their ids share the small numbers with the wall styles.
void setScriptFences(std::span<const std::uint32_t> ids);

// cWallLayer (resource type 0x8A84D7B0).
std::vector<Entry> parse(std::span<const std::uint8_t> data);

constexpr std::uint32_t kType = 0x8A84D7B0;

// The layer as the game writes it (version 1). Throws std::runtime_error for a list too long to write.
std::vector<std::uint8_t> write(const std::vector<Entry>& entries);

} // namespace ts2::walllayer
