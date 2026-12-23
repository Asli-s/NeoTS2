#pragma once

#include <cstddef>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

namespace ts2::content {

// A booked vacation's airfare for every traveller together. Each lies between the first day's fare,
// for leaving at once, and the last day's, in equal steps over the `days` listed.
inline int vacationAirfare(int firstFare, int lastFare, std::size_t days, std::size_t day, std::size_t travellers) {
    const float step = days > 1 ? static_cast<float>(lastFare - firstFare) / static_cast<float>(days - 1) : 0.0f;
    return static_cast<int>((static_cast<double>(firstFare) + static_cast<double>(step) * static_cast<double>(day)) * static_cast<double>(travellers));
}

// The numbers of a list like "3,4,5,6,7", the vacation lengths offered.
inline std::vector<int> numberList(std::string_view text) {
    std::vector<int> out;
    while (!text.empty()) {
        const std::size_t comma = text.find(',');
        out.push_back(std::atoi(std::string(text.substr(0, comma)).c_str()));
        text = comma == std::string_view::npos ? std::string_view{} : text.substr(comma + 1);
    }
    return out;
}

} // namespace ts2::content
