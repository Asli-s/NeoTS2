#include "sim/career_rewards.hpp"

#include "sim/code_source.hpp"
#include "sim/world.hpp"

#include <algorithm>
#include <memory>

namespace ts2::sim {

namespace {

InventoryToken* earned(World& world, std::int16_t neighbor, std::uint32_t guid) {
    auto* inventory = neighbor != 0 ? world.inventory(InventoryKind::Neighbor, neighbor) : nullptr;
    if (inventory == nullptr) {
        return nullptr;
    }
    const auto token = std::ranges::find_if(inventory->counted, [&](const auto& t) { return t && t->guid == guid; });
    return token != inventory->counted.end() ? token->get() : nullptr;
}

} // namespace

bool isCareerReward(const ObjectType& type) {
    constexpr std::size_t kRewardKind = 0x28;
    constexpr std::uint16_t kCareer = 0x800, kNoSubIndex = 0xFFFF;
    const auto& definition = type.definition;
    const bool part = definition.field(objd::field::kMultiTileMasterId) != 0 && definition.field(objd::field::kMultiTileSubIndex) != kNoSubIndex;
    return !part && (definition.field(kRewardKind) & kCareer) != 0;
}

bool hasCareerReward(World& world, std::int16_t neighbor, std::uint32_t guid) {
    return earned(world, neighbor, guid) != nullptr;
}

void giveCareerReward(World& world, std::int16_t neighbor, std::uint32_t guid) {
    if (InventoryToken* token = earned(world, neighbor, guid)) {
        // Its count is the first property.
        auto& properties = token->properties;
        if (properties.empty()) {
            properties.push_back(0);
        }
        properties[0] = static_cast<std::int16_t>(std::min(properties[0] + 1, 0x7FFF));
    } else if (auto* inventory = neighbor != 0 ? world.inventory(InventoryKind::Neighbor, neighbor) : nullptr) {
        inventory->counted.push_back(std::make_shared<InventoryToken>(InventoryToken{guid, 0, 0, 0, 0, {1, 0}}));
    }
}

} // namespace ts2::sim
