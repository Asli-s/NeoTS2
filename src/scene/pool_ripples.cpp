#include "scene/pool_ripples.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace ts2::scene {

namespace {

constexpr float kPointsPerTile = 4;
constexpr float kStepSeconds = 1.0f / 30;
constexpr float kSpeed = 30;
constexpr float kSpread = 0.0625f;  // how much a point follows its four neighbors
// Each step takes a hundredth off the height, and less where the water moves fast.
constexpr float kDamping = 0.01f, kDampingSpeedScale = 100;
// Below this sum of squared movements the water stops.
constexpr float kStill = 0.01f;
constexpr float kSplashScale = 0.25f;
// The game's largest splash has 2 rings. The limit guards against broken effects files.
constexpr float kMostRings = 64;
// The same for how strong a splash is. The game's are below 1.
constexpr float kMostStrength = 16;

} // namespace

PoolRipples::PoolRipples(std::span<const float> positions) {
    const std::size_t count = positions.size() / 3;
    if (count == 0) {
        return;
    }
    float highX = positions[0], highY = positions[1];
    lowX_ = highX;
    lowY_ = highY;
    for (std::size_t i = 0; i < count; ++i) {
        lowX_ = std::min(lowX_, positions[i * 3]);
        lowY_ = std::min(lowY_, positions[i * 3 + 1]);
        highX = std::max(highX, positions[i * 3]);
        highY = std::max(highY, positions[i * 3 + 1]);
    }
    const auto point = [](float from, float to) { return static_cast<int>(std::lround((to - from) * kPointsPerTile)); };
    width_ = point(lowX_, highX) + 1;
    depth_ = point(lowY_, highY) + 1;
    const std::size_t size = static_cast<std::size_t>(width_) * static_cast<std::size_t>(depth_);
    now_.assign(size, 0.0f);
    before_.assign(size, 0.0f);
    water_.assign(size, 0);
    points_.reserve(count);
    rest_.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const int x = point(lowX_, positions[i * 3]), y = point(lowY_, positions[i * 3 + 1]);
        points_.push_back(static_cast<std::uint32_t>(y * width_ + x));
        rest_.push_back(positions[i * 3 + 2]);
        water_[points_.back()] = 1;
    }
}

float PoolRipples::height(int column, int row) const {
    column = std::clamp(column, 0, width_ - 1);
    row = std::clamp(row, 0, depth_ - 1);
    return now_[static_cast<std::size_t>(row * width_ + column)];
}

void PoolRipples::splash(float x, float y, float strength, float size) {
    if (points_.empty()) {
        return;
    }
    const float column = std::round((x - lowX_) * kPointsPerTile), row = std::round((y - lowY_) * kPointsPerTile);
    // A splash out of the pools' reach moves nothing. The comparisons also turn away broken numbers.
    if (!(std::abs(column) <= static_cast<float>(width_) + kMostRings) || !(std::abs(row) <= static_cast<float>(depth_) + kMostRings) ||
        !(std::abs(strength) <= kMostStrength) || !(size > 0 && size <= kMostRings)) {
        return;
    }
    const int rings = static_cast<int>(std::ceil(size));
    const float push = strength * kSplashScale / static_cast<float>(rings);
    int x0 = static_cast<int>(column), x1 = x0, y0 = static_cast<int>(row), y1 = y0;
    for (int ring = 0; ring < rings; ++ring) {
        // The grid's outermost points always rest.
        x0 = std::max(x0, 1);
        y0 = std::max(y0, 1);
        x1 = std::min(x1, width_ - 2);
        y1 = std::min(y1, depth_ - 2);
        if (x0 > x1 || y0 > y1) {
            break;
        }
        for (int py = y0; py <= y1; ++py) {
            for (int px = x0; px <= x1; ++px) {
                const auto at = static_cast<std::size_t>(py * width_ + px);
                if (water_[at] != 0) {
                    now_[at] += push;
                }
            }
        }
        --x0;
        --y0;
        ++x1;
        ++y1;
    }
    moving_ = changed_ = true;
}

void PoolRipples::step() {
    constexpr float kMoved = kStepSeconds * kSpeed;
    constexpr float kSides = kSpread * kMoved * kMoved, kMiddle = 2 - 4 * kSides;
    std::swap(now_, before_);
    const auto width = static_cast<std::size_t>(width_);
    float movement = 0;
    for (int y = 1; y < depth_ - 1; ++y) {
        for (int x = 1; x < width_ - 1; ++x) {
            const std::size_t at = static_cast<std::size_t>(y) * width + static_cast<std::size_t>(x);
            if (water_[at] == 0) {
                continue;
            }
            // `now_` still holds the heights of two steps ago.
            const float old = now_[at];
            const float next = kMiddle * before_[at] + kSides * (before_[at - 1] + before_[at + 1] + before_[at - width] + before_[at + width]) - old;
            const float moved = (next - old) * (next - old);
            now_[at] = next * (1 - kDamping / (moved * kDampingSpeedScale + 1));
            movement += moved;
        }
    }
    changed_ = true;
    if (!(movement >= kStill)) {
        settle();
    }
}

void PoolRipples::settle() {
    changed_ = changed_ || moving_;
    moving_ = false;
    clock_ = 0;
    std::fill(now_.begin(), now_.end(), 0.0f);
    std::fill(before_.begin(), before_.end(), 0.0f);
}

bool PoolRipples::update(float seconds) {
    if (moving_) {
        clock_ += seconds;
    }
    while (moving_ && clock_ >= kStepSeconds) {
        clock_ -= kStepSeconds;
        step();
    }
    return std::exchange(changed_, false);
}

void PoolRipples::apply(std::span<float> positions, std::span<float> normals) const {
    if (positions.size() != points_.size() * 3 || normals.size() != positions.size()) {
        return;
    }
    for (std::size_t i = 0; i < points_.size(); ++i) {
        const int x = static_cast<int>(points_[i]) % width_, y = static_cast<int>(points_[i]) / width_;
        positions[i * 3 + 2] = rest_[i] + height(x, y);
        normals[i * 3] = 2 * (height(x - 1, y) - height(x + 1, y));
        normals[i * 3 + 1] = 2 * (height(x, y - 1) - height(x, y + 1));
        normals[i * 3 + 2] = 1;
    }
}

} // namespace ts2::scene
