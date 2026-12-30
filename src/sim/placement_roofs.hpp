#pragma once

#include "content/lot.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace ts2::scene {
struct RoofGrid;
}

namespace ts2::sim {

// The placement test's roof check (code 0x2F): no room under a roof. When a roof saved on the
// spot's storey or the one below covers the spot, the highest roof over it among those on its
// storey, the one below and the two above must not lie more than 0.1 but less than a storey (3.0)
// above the floor. A roof seen from a storey below its own counts only within its walls (not its
// overhang), and one a storey up counts as high as its own storey's floor under the overhang. A roof
// of type 15 counts as 0.2 above the floor wherever it is. Pagodas (types 16 to 21) are not known here yet.
class PlacementRoofs {
public:
    explicit PlacementRoofs(const content::Lot& lot);
    ~PlacementRoofs();
    PlacementRoofs(PlacementRoofs&&) noexcept;
    PlacementRoofs& operator=(PlacementRoofs&&) noexcept;

    // Whether a roof leaves no room at (x, y) on `level`, in the game's axes and levels (0 = ground).
    [[nodiscard]] bool tooLow(float x, float y, std::int32_t level) const;

    // `cutouts` is object data 0x45, the pieces of wall a door or window cuts. One that cuts none always fits.
    // `direction` is the facing on the game's axes.
    [[nodiscard]] bool wallPieceTooLow(std::uint16_t cutouts, std::int16_t direction, float x, float y, std::int32_t level) const;

    // Whether a roof saved on a storey from the ground's up to `topLevel` covers (x, y), its overhang included.
    [[nodiscard]] bool covers(float x, float y, std::int32_t topLevel) const;

    // The middles of the quarter tiles on `level` where a roof leaves no room to walk, on a lot of `width`
    // by `height` tiles. A roof is asked for on its own storey, the one below, and the one above where
    // `floored` says the tile has floor in any quarter. A diagonal roof is asked only on the tiles
    // whose low corner is within its walls.
    [[nodiscard]] std::vector<std::array<float, 2>> lowQuarters(std::int32_t level, int width, int height,
                                                                const std::function<bool(int x, int y)>& floored) const;

private:
    struct Roof;
    float floorHeight(float x, float y, std::int32_t level) const;

    std::vector<Roof> roofs_;
    std::int32_t firstLevel_ = 0;
    std::shared_ptr<const array3d::Array3D> heights_;
};

} // namespace ts2::sim
