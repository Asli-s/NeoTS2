// The sun's shadow of the neighbors' real houses on the ground around the played lot (not in the
// original game, which draws no real neighbors and stops a lot's shadow at its edge). Each house's
// band goes into one picture over the streets, which the ground around the lot reads.
#pragma once

#include "scene/scene.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace app {

// How much of the sun reaches the ground on a lot and `margin` tiles around it, 0 to 255, kTexels a
// tile, rows from the lot's low y. Empty when the lot gave none.
struct LotShadowBand {
    static constexpr int kTexels = 4;
    int margin = 0;
    int width = 0, height = 0;  // texels
    std::vector<std::uint8_t> sun;
};

// Where the streets' shadow picture lies in the neighborhood: its low corner, its size in texels and
// how many texels a tile it holds.
struct StreetShadowArea {
    float x0 = 0, y0 = 0;
    int width = 0, height = 0;
    float texels = 0;
    bool valid() const { return width > 0 && height > 0 && texels > 0; }
};

// The area for a lot covering (x0, y0)-(x1, y1) of the neighborhood: the lot and kReach tiles around
// it, at 4 texels a tile, fewer where that would pass kLargestSide texels a side.
StreetShadowArea streetShadowArea(float x0, float y0, float x1, float y1);

// The picture with no shadow in it: its alpha is how much of the sun gets through.
ts2::scene::Image emptyStreetShadow(const StreetShadowArea& area);

// Darkens the picture by a lot's band, the lot standing at `place` in the neighborhood. The picture's
// outermost texels stay unshaded, as the ground beyond it reads them.
void stampStreetShadow(ts2::scene::Image& picture, const StreetShadowArea& area, const LotShadowBand& band, const ts2::scene::Transform& place);

// The rows that take a point of the neighborhood to the picture's coordinates, 0 to 1 across it.
std::array<std::array<float, 4>, 2> streetShadowRows(const StreetShadowArea& area);

} // namespace app
