#pragma once

#include <cstddef>
#include <span>

namespace ts2::content {

// How many mementos vacations have, and the suitcases that show how many a Sim holds.
inline constexpr std::size_t kVacationMementos = 45, kSuitcases = 5;

// Which suitcase shows for `owned` mementos, from the emptiest. The last is for all of them.
inline std::size_t suitcaseFor(int owned) {
    return owned < 12 ? 0 : owned < 23 ? 1 : owned < 34 ? 2 : owned < static_cast<int>(kVacationMementos) ? 3 : 4;
}

// The traveler's title for `owned` mementos: the last of `steps` that isn't above it, 0 without one.
inline std::size_t travelerRank(std::span<const int> steps, int owned) {
    std::size_t rank = 0;
    for (std::size_t i = 0; i < steps.size() && steps[i] <= owned; ++i) {
        rank = i;
    }
    return rank;
}

} // namespace ts2::content
