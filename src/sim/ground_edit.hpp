#pragma once

#include "sim/lot_move.hpp"

#include <array>
#include <cstdint>

namespace ts2::sim {

struct GroundEdit {
    enum class How : std::uint8_t { Raise, Level, Smooth };
    How how = How::Raise;
    TileRect corners;
    float height = 0;  // how far Raise goes, or the height Level gives
};

// As in the original, a tile's far part picks its next corner more and more toward the map's end.
std::array<std::int32_t, 2> pickedCorner(const MoveHood& hood, float x, float y);

bool canEditGround(MoveHood& hood, const TileRect& corners);

// Plants, decorations and roads follow the ground. False when it may not change.
bool editGround(MoveHood& hood, const GroundEdit& edit);

} // namespace ts2::sim
