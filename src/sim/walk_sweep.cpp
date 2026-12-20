#include "sim/walk_sweep.hpp"

#include <algorithm>
#include <cmath>

namespace ts2::sim {

int sweepStepMs(float tilesPerSecond) {
    constexpr float kStillSpeed = 0.01f;
    constexpr int kStillStepMs = 200;
    constexpr float kStepTiles = 0.05f;  // a sweep step is the time to walk this far
    if (!(tilesPerSecond > kStillSpeed)) {
        return kStillStepMs;
    }
    // Above 0.01 tiles a second this is at most 5000 ms, so it fits an int.
    return std::max(1, static_cast<int>(kStepTiles * 1000.0f / tilesPerSecond));
}

float walkTopSpeed(const WalkPlan& plan) {
    float top = 0;
    for (const SpeedPart& part : plan.speed) {
        top = std::max({top, part.from, part.to});
    }
    return std::isfinite(top) ? top * 1000.0f : 0.0f;
}

std::optional<float> pointsMeet(float p0x, float p0y, float p1x, float p1y, float q0x, float q0y, float q1x, float q1y, float r) {
    const float sx = p0x - q0x, sy = p0y - q0y;
    const float vx = (p1x - q1x) - sx, vy = (p1y - q1y) - sy;
    const float c = sx * sx + sy * sy - r * r;
    if (!std::isfinite(c)) {
        return std::nullopt;
    }
    if (c <= 0) {
        return 0.0f;
    }
    const float a = vx * vx + vy * vy, b = 2 * (sx * vx + sy * vy);
    const float disc = b * b - 4 * a * c;
    if (!(a > 0) || disc < 0) {
        return std::nullopt;
    }
    const float f = (-b - std::sqrt(disc)) / (2 * a);
    return f >= 0 && f <= 1 ? std::optional<float>(f) : std::nullopt;
}

SweepBody sweepBody(std::int16_t species) {
    switch (species) {
        case 1:  return {false, 0.3125f, 0.5f};
        case 2:  return {false, 0.125f, 0.25f};
        case 3:  return {false, 0.1875f, 0.25f};
        default: return {};
    }
}

float sweepReach(const SweepBody& walker, const SweepBody& other) {
    return walker.front + other.back + kSweepHumans;
}

std::optional<float> sweepContact(const SweepPlace& from, const SweepPlace& to, const SweepPlace& otherFrom, const SweepPlace& otherTo,
                                  const SweepBody& walker, const SweepBody& other) {
    // When the walker's point `mine` ahead of its centre meets the other's point `theirs` ahead of its own.
    const auto meet = [&](float mine, float theirs, float distance) {
        return pointsMeet(from.x + from.dx * mine, from.y + from.dy * mine, to.x + to.dx * mine, to.y + to.dy * mine,
                          otherFrom.x + otherFrom.dx * theirs, otherFrom.y + otherFrom.dy * theirs, otherTo.x + otherTo.dx * theirs,
                          otherTo.y + otherTo.dy * theirs, distance);
    };
    if (!meet(0, 0, sweepReach(walker, other))) {
        return std::nullopt;
    }
    std::optional<float> first;
    const auto test = [&](float mine, float theirs, float distance) {
        const auto at = meet(mine, theirs, distance);
        if (at && (!first || *at < *first)) {
            first = at;
        }
    };
    if (walker.human && other.human) {
        test(0, 0, kSweepHumans);
        test(walker.front, 0, kSweepHumans);
        return first;
    }
    test(0, 0, (walker.front + kSweepHumans) / 2);
    test(walker.front, 0, kSweepPetPoints);
    if (!other.human) {
        test(0, -other.back, kSweepPetPoints);
        test(walker.front, -other.back, kSweepPetPoints);
    }
    if (!walker.human) {
        test(-walker.back, 0, kSweepPetPoints);
    }
    if (!walker.human && !other.human) {
        test(-walker.back, -other.back, kSweepPetPoints);
    }
    return first;
}

} // namespace ts2::sim
