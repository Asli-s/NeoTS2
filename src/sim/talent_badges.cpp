#include "sim/talent_badges.hpp"

#include <algorithm>
#include <array>

namespace ts2::sim {

namespace {

// Cash register, cosmetology, flower arranging, robotics, sales, restocking, toy making, gardening,
// fishing, pottery and sewing.
constexpr std::array<std::uint32_t, 11> kBadges{0x505FDC28, 0x705FDC8F, 0x905FDBB5, 0x505FDBC6, 0xB05FDC1B, 0x105FDC52,
                                                0xD05FDB91, 0x1215A8C1, 0x12297157, 0xF3D9B8DA, 0xD3DB2A27};
// "Token - Boost Badge", which a motivational speech gives.
constexpr std::uint32_t kBoost = 0xF087AC5C;
constexpr int kGold = 3;

const InventoryToken* firstToken(const Inventory& inventory, std::uint32_t guid) {
    for (const auto* list : {&inventory.singular, &inventory.counted}) {
        const auto token = std::ranges::find_if(*list, [&](const auto& t) { return t->guid == guid; });
        if (token != list->end()) {
            return token->get();
        }
    }
    return nullptr;
}

// A badge token's value 0 is the progress. The game reads it unsigned, so a negative one is gold.
int levelOf(std::int16_t progress) {
    return progress < 0 || progress >= 999 ? kGold : progress >= 666 ? 2 : progress >= 333 ? 1 : 0;
}

} // namespace

std::vector<TalentBadge> talentBadges(const Inventory& inventory) {
    const int boost = firstToken(inventory, kBoost) != nullptr ? 1 : 0;
    std::vector<TalentBadge> badges;
    for (std::size_t i = 0; i < kBadges.size(); ++i) {
        const InventoryToken* token = firstToken(inventory, kBadges[i]);
        if (token == nullptr) {
            continue;
        }
        // The boost raises even a badge without a level yet, but never past gold.
        const int level = std::min(levelOf(token->properties.empty() ? std::int16_t{0} : token->properties.front()) + boost, kGold);
        if (level > 0) {
            badges.push_back({kBadges[i], static_cast<int>(i), level});
        }
    }
    return badges;
}

std::uint32_t talentBadgeName(const TalentBadge& badge) { return static_cast<std::uint32_t>(badge.number * kGold + badge.level); }

} // namespace ts2::sim
