#pragma once

#include "sim/ground_edit.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace app {

// Picked with the cheat modifyNeighborhoodTerrain. P, [, ] and \ smooth, raise, lower and level it.
struct GroundEditTool {
    std::optional<std::array<std::int32_t, 2>> from;
    ts2::sim::TileRect corners;
    bool allowed = false;
    float startHeight = 0;
    bool dragging = false;
    std::vector<ts2::sim::GroundEdit> waiting;
};

} // namespace app
