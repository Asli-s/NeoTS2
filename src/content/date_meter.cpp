#include "date_meter.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace ts2::content {

TuningCurve dateScoreCurve(std::span<const std::int16_t> levels) {
    TuningCurve curve;
    if (levels.size() < static_cast<std::size_t>(kDateLevels)) {
        return curve;
    }
    constexpr float kSeventh = 1.0f / 7.0f;
    curve.points.emplace_back(0.0f, 0.0f);
    float filled = kSeventh;
    for (int i = 0; i < kDateLevels; ++i) {
        curve.points.emplace_back(static_cast<float>(levels[static_cast<std::size_t>(i)]), filled);
        filled += kSeventh;
    }
    return curve;
}

int dateLevel(float value) {
    // A score right on a level's mark still counts as the level below it.
    constexpr float kMargin = 0.0005f;
    if (!(value > 0)) {
        return 0;
    }
    return static_cast<int>(std::clamp(std::floor((value - kMargin) * static_cast<float>(kDateLevels)), 0.0f, static_cast<float>(kDateLevels - 1)));
}

std::string dateTimeLeft(int minutes) {
    const int left = std::max(minutes, 0);
    char text[32];
    std::snprintf(text, sizeof(text), "%02d:%02d", left / 60, left % 60);
    return text;
}

} // namespace ts2::content
