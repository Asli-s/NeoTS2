#include "sim/snow_depth.hpp"

#include "sim/world.hpp"

#include <cmath>
#include <cstdint>
#include <limits>

namespace ts2::sim {

int snowDepth(const World& world, double x, double y) {
    constexpr std::size_t kFlags = 0x62;
    constexpr std::int16_t kFlattensSnow = 0x30;
    constexpr int kSnow = 1, kDeep = 2, kTrodden = 1;
    constexpr double kFarthest = 32767.0;  // no lot reaches this far, and NaN fails the test too
    if (!(std::abs(x) < kFarthest) || !(std::abs(y) < kFarthest)) {
        return 0;
    }
    const auto px = static_cast<float>(x), py = static_cast<float>(y);
    const auto tx = static_cast<std::int32_t>(std::floor(x)), ty = static_cast<std::int32_t>(std::floor(y));
    const auto& now = world.weather().values;
    if (!world.outside().open(0, px, py).value_or(false) || now[weather::Weather::kAccumulationType] != kSnow) {
        return 0;
    }
    const int depth = now[weather::Weather::kAccumulationLevel];
    if (depth != kDeep) {
        return depth;
    }
    const auto flattens = [&](const SimObject& o) {
        return (o.data[kFlags] & kFlattensSnow) != 0 && o.tile && o.tile->x == ty && o.tile->y == tx && o.tile->level == 1;
    };
    const bool trodden = (world.lockedTile() && world.lockedTile()(0, tx, ty).value_or(false)) || world.weatherRegions().roomAt(0, px, py) != 0 ||
                         world.nextAfter(std::numeric_limits<std::int16_t>::min(), flattens) != nullptr;
    return trodden ? kTrodden : kDeep;
}

} // namespace ts2::sim
