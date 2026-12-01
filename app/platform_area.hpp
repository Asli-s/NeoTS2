#pragma once

#include "content/wall_manager.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace app {

// The tile quarters either side of a wall segment within one tile: the tile edge's two neighbours,
// or the two halves a diagonal cuts a tile into. Masks are bits in the floor grid's quarter order.
struct Side {
    std::int32_t x = 0, y = 0;
    std::uint8_t mask = 0;
};
std::array<Side, 2> sidesOf(const ts2::content::WallSegment& s);

// What a foundation, deck or stage covers, in the floor grid's axes: a rectangle of whole tiles, or a
// diamond whose sides run along the diagonals.
class PlatformArea {
public:
    // Tiles x0..x1 - 1 by y0..y1 - 1.
    static PlatformArea square(std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1);
    // The diamond with tips `a` and `b` on its longer axis, `a` the lower along it. The tips' x + y
    // must be both even or both odd, and they must not share a diagonal.
    static PlatformArea diamond(std::array<std::int32_t, 2> a, std::array<std::int32_t, 2> b);

    bool isDiamond() const { return diamond_; }
    // Every quarter it covers: tile x, tile y and the quarter (0 to 3), by columns of x.
    std::vector<std::array<std::int32_t, 3>> quarters() const;
    // The corners round it that its top is levelled at, and that go back down when it is taken out:
    // a rectangle's corners one tile out all round, a diamond's corners within it grown by two at
    // each tip, but those four tips.
    std::vector<std::array<std::int32_t, 2>> topCorners() const;
    // The corners the tool checks before building: a rectangle's own corners, a diamond's grown by one
    // at each tip, but those tips.
    std::vector<std::array<std::int32_t, 2>> checkedCorners() const;
    // Its outline as unit wall segments on `storey`.
    std::vector<ts2::content::WallSegment> outline(std::int32_t storey) const;
    // Whether a point lies in it or on its edge.
    bool contains(float x, float y) const;
    // The rectangle that holds it, as tiles x0..x1 - 1 by y0..y1 - 1.
    std::array<std::int32_t, 4> bounds() const;
    // Its base for the preview box in the lot's object axes (the grid's y and x): a corner and the two
    // sides from it, as x and y pairs, turning the same way as a rectangle's x and y sides.
    std::array<float, 6> base() const;

private:
    bool diamond_ = false;
    std::array<std::int32_t, 2> a_{}, b_{};  // a rectangle's low and high corners, or a diamond's tips
    // A diamond's corner furthest along -x, the x of its corner furthest along -y, and of the one
    // furthest along +y.
    std::int32_t leftX_ = 0, leftY_ = 0, bottomX_ = 0, topX_ = 0;
    // A diamond's four tips grown by `grow`: furthest along -x, -y, +y and +x.
    std::array<std::array<std::int32_t, 2>, 4> tips(std::int32_t grow) const;
    std::vector<std::array<std::int32_t, 2>> cornersWithin(std::int32_t grow) const;
};

} // namespace app
