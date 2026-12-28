#pragma once

#include "content/lot.hpp"
#include "sim/rooms.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace ts2::sim {

// Where rain and snow reach on a lot, as the game works it out when a lot opens: one byte per tile
// and storey (0 the ground storey), a bit per quarter open to the sky (1 low x, 2 high y, 4 high x,
// 8 low y), 0x10 for a tile covered by a roof or a floor above.
class OutsideGrid {
public:
    OutsideGrid() = default;
    struct Size {
        std::int32_t width = 0, height = 0, levels = 0;
    };
    // Built from the lot's floors, heights and roofs. A quarter inside a region of the second room
    // layer (`regions`) is open only when nothing lies over its floor, and stays 0 otherwise.
    OutsideGrid(const content::Lot& lot, const RoomMap& regions);

    // Whether the quarter of the tile holding (x, y) on `level` is open to the sky, nullopt off the grid.
    [[nodiscard]] std::optional<bool> open(std::int32_t level, float x, float y) const;
    // The tile's byte, 0 off the grid.
    std::uint8_t tile(std::int32_t level, std::int32_t x, std::int32_t y) const;
    std::int32_t width() const { return width_; }
    std::int32_t height() const { return height_; }
    std::int32_t levels() const { return levels_; }

private:
    std::int32_t width_ = 0, height_ = 0, levels_ = 0;
    std::vector<std::uint8_t> bytes_;
};

// Where rain, hail and steam land on a lot and on the land around it, as the game picks the places when a
// lot opens: 20,000 random ones on whatever lies on top there, and 1,000 on the water of the pools.
// Each splash takes the next one. x and y are the lot's.
struct LandingSpots {
    struct Top {
        std::array<float, 3> at{};
        int level = 0;      // the storey of the floor it lies on
        bool roof = false;  // or it lies on a roof
    };
    std::vector<Top> tops;
    std::vector<std::array<float, 3>> pools;  // none on a lot without a pool
    std::size_t nextTop = 0, nextPool = 0;

    // The next place, far below everything when it lies on a storey over `viewLevel` or on a roof that
    // isn't shown.
    std::array<float, 3> top(int viewLevel, bool roofsShown);
    std::array<float, 3> pool();
};
// `around` gives the height of the land around the lot.
LandingSpots landingSpots(const content::Lot& lot, const std::function<float(float x, float y)>& around, std::uint32_t seed);

// Whether the camera, at a point of the lot, counts as outside, which lets rain and snow fall in front of it.
// Off the lot it counts as over the lot's nearest edge.
bool cameraOutside(const content::Lot& lot, const OutsideGrid& outside, const std::array<float, 3>& eye);

} // namespace ts2::sim
