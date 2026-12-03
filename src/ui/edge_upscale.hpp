#pragma once

#include "formats/tga.hpp"

#include <cstdint>
#include <optional>

namespace ts2::ui {

// A UI picture enlarged twice over (each side doubled) by following its edges: a pixel's corner
// takes on the colour of the neighbour across a diagonal edge, so stair steps along slanted and
// round edges become smoother lines while flat areas stay as they were. A change from the original
// game, for UI Sizes above 100%. Empty for an empty or broken picture.
tga::Pixels edgeUpscale2x(const tga::Pixels& in);

// A picture scaled to a window of `width` x `height` UI pixels, up to `uiSize` times larger as far as
// its own detail goes, for a window that stretches it to its size. Nothing when it has no more
// detail than the window shows at 100%.
std::optional<tga::Pixels> sharperFit(const tga::Pixels& image, std::uint32_t width, std::uint32_t height, float uiSize);
// A picture scaled to a window, with as much of its detail as the UI Size shows.
tga::Pixels fitForWindow(const tga::Pixels& image, std::uint32_t width, std::uint32_t height, float uiSize);
// A picture scaled to a shape's size and cut to it, as portraits are. With the UI enlarged it keeps
// more of the picture's detail, the shape enlarged by following its edges so the cut stays smooth.
tga::Pixels cutToShape(const tga::Pixels& picture, const tga::Pixels& shape, float uiSize);

} // namespace ts2::ui
