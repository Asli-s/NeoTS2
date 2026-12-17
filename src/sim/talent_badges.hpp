#pragma once

#include "sim/world.hpp"

#include <cstdint>
#include <vector>

namespace ts2::sim {

// One of Open for Business's talent badges a neighbor has.
struct TalentBadge {
    std::uint32_t token = 0;  // the badge's token, whose images 1 to 3 are its pictures by level
    int number = 0;           // its place in the game's list of badges, from 0
    int level = 0;            // 1 bronze, 2 silver, 3 gold
    bool operator==(const TalentBadge&) const = default;
};

// The badges an inventory's tokens give, in the order the game lists them.
std::vector<TalentBadge> talentBadges(const Inventory& inventory);

// The line of UI text table 0x12F that names a badge and its level, counted from 1.
std::uint32_t talentBadgeName(const TalentBadge& badge);

} // namespace ts2::sim
