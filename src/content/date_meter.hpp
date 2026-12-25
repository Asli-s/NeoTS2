#pragma once

#include "wants.hpp"

#include <cstdint>
#include <span>
#include <string>

namespace ts2::content {

// The score meter of a date or an outing: seven levels from Horrible (0) to Dream Date (6).
constexpr int kDateLevels = 7;

// How full the meter is (0 to 1) for a score. `levels` is the controller object's table of score
// levels (constants 0x100D): each of its first seven scores fills another seventh, and between two of
// them the meter rises evenly. Empty when the table is too short.
TuningCurve dateScoreCurve(std::span<const std::int16_t> levels);

// The level a meter filled to `value` (0 to 1) shows.
int dateLevel(float value);

// The minutes left as the meter's clock shows them, hours and minutes ("02:05").
std::string dateTimeLeft(int minutes);

} // namespace ts2::content
