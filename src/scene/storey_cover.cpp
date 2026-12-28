#include "scene/storey_cover.hpp"

#include "scene/lot_parts.hpp"

#include <algorithm>
#include <cmath>

namespace ts2::scene {

namespace {

// Shares of the line's length. Empty when low > high.
struct Span {
    float low = 0, high = 1;
};
Span overLot(const std::array<float, 2>& size, const std::array<float, 3>& from, const std::array<float, 3>& way) {
    Span out;
    for (std::size_t k = 0; k < 2; ++k) {
        if (std::abs(way[k]) < 1e-6f) {
            if (from[k] < 0 || from[k] > size[k]) {
                return {1, 0};
            }
            continue;
        }
        const float a = -from[k] / way[k], b = (size[k] - from[k]) / way[k];
        out.low = std::max(out.low, std::min(a, b));
        out.high = std::min(out.high, std::max(a, b));
    }
    return out;
}

} // namespace

bool floorBetween(const Scene& lot, const array3d::Array3D* surface, const std::array<float, 3>& from, const std::array<float, 3>& to, int storey,
                  int highest) {
    constexpr int kGround = 1, kMostStoreys = 32;
    constexpr float kStep = 0.5f;  // tiles
    constexpr int kMostSteps = 512;
    if (!lot.floorHeight || !lot.hasFloor) {
        return false;
    }
    const std::array<float, 3> way{to[0] - from[0], to[1] - from[1], to[2] - from[2]};
    const Span span = overLot(lot.lotSize, from, way);
    const float across = std::hypot(way[0], way[1]) * (span.high - span.low);
    if (!(span.low <= span.high) || !std::isfinite(across) || !std::isfinite(way[2])) {
        return false;
    }
    const int steps = std::clamp(static_cast<int>(std::min(across / kStep, static_cast<float>(kMostSteps))) + 1, 1, kMostSteps);
    const auto at = [&](float share) { return std::array<float, 3>{from[0] + way[0] * share, from[1] + way[1] * share, from[2] + way[2] * share}; };
    const auto crosses = [&](int floor) {
        const auto above = [&](const std::array<float, 3>& p) { return p[2] - lot.floorHeight(floor, p[0], p[1]); };
        const auto solid = [&](const std::array<float, 3>& p) {
            const int level = floor - kGround + lot.groundLevel;
            return lot.hasFloor(level, p[0], p[1]) && !(floor == kGround && surface != nullptr && surfaceOpen(*surface, level, p[0], p[1]));
        };
        float before = span.low, heightBefore = above(at(before));
        for (int step = 1; step <= steps; ++step) {
            const float share = span.low + (span.high - span.low) * static_cast<float>(step) / static_cast<float>(steps);
            const float height = above(at(share));
            if ((heightBefore > 0) != (height > 0) && solid(at(before + (share - before) * heightBefore / (heightBefore - height)))) {
                return true;
            }
            before = share;
            heightBefore = height;
        }
        return false;
    };
    highest = std::min(highest, storey + kMostStoreys);
    for (int floor = storey + 1; floor <= highest; ++floor) {
        if (crosses(floor)) {
            return true;
        }
    }
    return storey >= kGround && crosses(kGround);
}

bool wallOrRoofBetween(const Scene& scene, const Picker& picker, std::span<const std::uint8_t> shown, const std::array<float, 3>& from,
                       const std::array<float, 3>& to) {
    const auto hit = picker.pickAmong(scene, shown, from, {to[0] - from[0], to[1] - from[1], to[2] - from[2]}, [](const Instance& instance) {
        const bool built = instance.part == Part::Wall || instance.part == Part::WallHub || instance.part == Part::Roof;
        return built && !instance.neighborHouse && !instance.imposterLot;
    });
    return hit && hit->distance < 1;
}

} // namespace ts2::scene
