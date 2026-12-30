#pragma once

#include "sim/inventory.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>

namespace ts2::sim {

constexpr bool isVacationType(std::int32_t neighborhoodType) {
    return neighborhoodType >= 5 && neighborhoodType <= 7;
}

inline bool inVacationPlace(std::span<const std::int16_t> globals) {
    constexpr std::size_t kNeighborhoodType = 0x36;
    return globals.size() > kNeighborhoodType && isVacationType(globals[kNeighborhoodType]);
}

// From the record the booking leaves in the lot's inventory, 0 without one.
inline std::int16_t bookedVacationDays(const Inventory& lot) {
    constexpr std::uint16_t kVacationCategory = 2;
    constexpr std::size_t kKind = 1, kDays = 2;
    for (const auto& token : lot.singular) {
        if (token && token->category == kVacationCategory && propertyOf(*token, kKind) == 1) {
            return propertyOf(*token, kDays);
        }
    }
    return 0;
}

struct VacationDays {
    int gone = 0, length = 1;
    int left = 0;
    std::uint32_t tip = 0;  // a line of Live text 0xC8
    bool bar = true;
    bool operator==(const VacationDays&) const = default;
};

// `left` is person data 0xC8. A guest of the travelling household shows no bar.
inline VacationDays vacationDays(std::int16_t left, std::int16_t booked, bool guest) {
    constexpr std::uint32_t kDaysLeft = 0x26, kTimeToGo = 0x27, kSeeHousehold = 0x28;
    if (guest) {
        return {0, 1, 0, kSeeHousehold, false};
    }
    VacationDays days;
    days.left = std::max<int>(left, 0);
    days.length = std::max({1, static_cast<int>(booked), days.left});
    days.gone = days.length - days.left;
    days.tip = days.left > 0 ? kDaysLeft : kTimeToGo;
    return days;
}

} // namespace ts2::sim
