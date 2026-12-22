#pragma once

#include "content/lot.hpp"

#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

namespace ts2::content {

// How the ground under and beside pond water is painted, from the [WaterRenderParameters] of the
// install's Terrain.ini. Depths are how far the water stands above the ground, negative on dry ground.
struct SeabedRules {
    // The shallow paint grows from `shallowMin` to `deepMin` and is gone at `shallowMax`. The deep paint
    // grows from `deepMin` to `deepMax` and stays.
    float shallowMin = 0, deepMin = 0.5f, shallowMax = 5, deepMax = 2;
    // The beach paint grows from `beachStart` to `beachPeak` and is gone at `beachEnd`. On dry ground it
    // also fades with the distance to the water, up to `beachWidth` tiles.
    float beachStart = -0.35f, beachPeak = -0.1f, beachEnd = 0.3f, beachWidth = 1.5f, beachIntensity = 3.2f;
};

// The rules from the text of Terrain.ini. A missing or broken number keeps its default, and the shallow
// and deep or the beach numbers all do when they are not in rising order.
SeabedRules readSeabedRules(std::string_view ini);

// Keeps the terrain paints under a lot's ponds up to date as its ground and water change.
class SeabedPaint {
public:
    // Takes the lot's water depths as they are, which its saved paints already fit.
    void remember(const Lot& lot);
    // Paints every tile again where the water depth changed since the last call and returns those tiles,
    // as x and y in the lot's grids.
    std::vector<std::array<std::int32_t, 2>> follow(Lot& lot, const SeabedRules& rules);

private:
    std::vector<float> depths_;  // per ground corner, row by row
};

} // namespace ts2::content
