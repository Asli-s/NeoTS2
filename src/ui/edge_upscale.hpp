#pragma once

#include "formats/tga.hpp"

namespace ts2::ui {

// A UI picture enlarged twice over (each side doubled) by following its edges: a pixel's corner
// takes on the colour of the neighbour across a diagonal edge, so stair steps along slanted and
// round edges become smoother lines while flat areas stay as they were. A change from the original
// game, for UI Sizes above 100%. Empty for an empty or broken picture.
tga::Pixels edgeUpscale2x(const tga::Pixels& in);

} // namespace ts2::ui
