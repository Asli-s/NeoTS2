#pragma once

#include "scene/scene.hpp"

#include <array>

namespace ts2::scene {

// A tube of radius 1 that leaves and lands at 45 degrees, empty when the points lie over each other.
// The inner faces come first, so the far side shows through the near one.
Primitive friendArc(const std::array<float, 3>& from, const std::array<float, 3>& to, int material);

} // namespace ts2::scene
