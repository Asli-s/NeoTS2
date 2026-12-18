#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace ts2::roofs {

// A roof a player built: the rectangle between two corners on the wall graph's grid, at a level
// (as the wall graph counts them), its type and its pattern's GUID in the build catalog.
struct Roof {
    std::uint32_t id = 0;
    float x0 = 0, y0 = 0;
    std::int32_t level0 = 0;
    float x1 = 0, y1 = 0;
    std::int32_t level1 = 0;
    std::uint32_t type = 0;
    std::uint32_t pattern = 0;
    // From version 2: the roof's own slope, stored as half the tangent of its angle (0.5 at
    // 45 degrees), or 0 when the lot's global slope applies.
    float slope = 0;
    // The roofs.txt id it was drawn with. A greenhouse roof's gives its colour: 24 metal, 25 white, any
    // other green.
    std::uint32_t extra = 0;
    bool operator==(const Roof&) const = default;
};

// The lot's roofs (resource type 0xAB9406AA, versions 1 to 3).
std::vector<Roof> parse(std::span<const std::uint8_t> data);

constexpr std::uint32_t kType = 0xAB9406AA;
constexpr std::uint32_t kWrittenVersion = 3;

// The roofs as the game writes them, at version 3. Throws std::runtime_error for a list too long to
// write.
std::vector<std::uint8_t> write(const std::vector<Roof>& roofs);

} // namespace ts2::roofs
