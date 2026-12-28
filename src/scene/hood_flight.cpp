#include "scene/hood_flight.hpp"

#include <algorithm>

namespace ts2::scene {

std::string flightEffect(std::string_view neighborhood) {
    if (neighborhood.empty()) {
        return {};
    }
    std::string name(neighborhood);
    std::ranges::replace(name, ' ', '_');
    return name + "_flythroughfx";
}

} // namespace ts2::scene
