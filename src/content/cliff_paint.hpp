#pragma once

#include "content/lot.hpp"

#include <cstdint>
#include <string_view>
#include <vector>

namespace ts2::content {

// How steep ground is painted as cliff, from the [CliffTunables] of the install's Terrain.ini.
struct CliffRules {
    // The cliff paint starts at `angleMin` and is full at `angleMax`, in degrees from level ground.
    float angleMin = 35, angleMax = 55;
};

// The rules from the text of Terrain.ini. Both angles keep their defaults when they are not in rising
// order between 0 and 90.
CliffRules readCliffRules(std::string_view ini);

// Keeps the cliff paint on a lot's steep ground up to date as its ground changes. Ground that was not
// changed keeps the paint it was saved with.
class CliffPaint {
public:
    // Takes the lot's ground as it is, which its saved cliff paint already fits.
    void remember(const Lot& lot, const CliffRules& rules);
    // Paints the tiles again whose ground changed since the last call. Returns whether any paint may
    // have changed.
    bool follow(Lot& lot, const CliffRules& rules);

private:
    std::vector<float> heights_;        // per ground corner, row by row
    std::vector<std::uint8_t> cliffs_;  // four quarters per tile, 1 where painted as cliff
};

} // namespace ts2::content
