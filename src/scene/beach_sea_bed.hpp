#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace ts2::scene {

struct LotFootprint;

// In tile corners, edges included. dx and dy point out to sea: one is 1 or -1, the other 0.
struct BeachLot {
    std::uint32_t id = 0;
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    int dx = 0, dy = 0;
};

// Empty for a lot that isn't a beach lot.
std::optional<BeachLot> beachLot(const LotFootprint& lot, float tileSize);

// Not in the original game, which leaves the bed around a placed beach lot so the lot shows as a box.
// Here the bed goes on down from the lot's edge until it meets ground as deep. Heights are only
// lowered, never on a beach lot, and the saved terrain keeps the game's.
void deepenAroundBeachLots(std::vector<float>& heights, std::uint32_t columns, std::uint32_t rows, float waterLevel, std::span<const BeachLot> lots);

} // namespace ts2::scene
