#include "sim/placement_errors.hpp"

#include <algorithm>
#include <limits>
#include <tuple>

namespace ts2::sim {

namespace {

constexpr std::int16_t kInTheWay = 0xC;

int order(std::int16_t code) {
    constexpr int kList = 9;
    // A failure without a message shows only when nothing else is wrong.
    return code == 0 ? std::numeric_limits<int>::max() : listsPlaces(code) ? kList : code;
}

} // namespace

bool listsPlaces(std::int16_t code) {
    return code == 0x19 || (code >= 0x8D && code <= 0x91) || (code >= 0x9F && code <= 0xA1);
}

std::optional<PlacementError> PlacementErrors::find(std::int16_t code) const {
    const auto found = std::find_if(errors_.begin(), errors_.end(), [code](const PlacementError& e) { return e.code == code; });
    return found != errors_.end() ? std::optional(*found) : std::nullopt;
}

std::optional<PlacementError> PlacementErrors::shown() const {
    const auto before = [](const PlacementError& a, const PlacementError& b) {
        const int first = order(a.code), second = order(b.code);
        if (first != second) {
            return first < second;
        }
        const bool namesObject = listsPlaces(a.code) || a.code == kInTheWay;
        return !namesObject && std::tie(a.y, a.x, a.level) < std::tie(b.y, b.x, b.level);
    };
    const auto found = std::min_element(errors_.begin(), errors_.end(), before);
    return found != errors_.end() ? std::optional(*found) : std::nullopt;
}

} // namespace ts2::sim
