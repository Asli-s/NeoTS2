#pragma once

#include "scene/roof_plan.hpp"
#include "scene/scene.hpp"

#include <cstdint>
#include <vector>

namespace ts2::scene {

// Deep snow lying on one roof, in the lot's coordinates.
struct RoofSnow {
    std::int32_t level = 0;  // the level the roof is saved on
    Primitive surface;
};

// Deep snow on a lot's roofs: up to a tile's depth over each, bulging a little over its edges. Where
// roofs meet, only what lies on top is kept. Greenhouse roofs get none, as in the original.
[[nodiscard]] std::vector<RoofSnow> deepRoofSnow(const RoofHeights& roofs, int lowestLevel);

} // namespace ts2::scene
