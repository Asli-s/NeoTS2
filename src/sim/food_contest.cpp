#include "sim/food_contest.hpp"

#include "sim/stored_objects.hpp"

#include <algorithm>
#include <map>

namespace ts2::sim {

std::vector<std::size_t> contestDishes(const World& world, CodeSource& code, const Inventory& inventory, std::int16_t neighbor) {
    constexpr std::uint32_t kServingPlatter = 0x0C1EA2D1, kServingBowl = 0x4C32DFE0, kInstantMeal = 0xAFD872A2;
    constexpr std::uint16_t kShows = 0x01, kDeleted = 0x04;
    // Semi-attributes of a food.
    constexpr std::size_t kQuality = 2, kServings = 13, kSpoiled = 17;
    constexpr std::int16_t kTooFewServings = 4;
    constexpr int kSpoiledBits = 0x3;
    struct Best {
        std::size_t token = 0;
        std::int16_t quality = 0;
    };
    std::map<std::uint32_t, Best> best;  // by the food's GUID
    for (std::size_t i = 0; i < inventory.singular.size(); ++i) {
        const auto& token = inventory.singular[i];
        if (!token || (token->guid != kServingPlatter && token->guid != kServingBowl) || (token->flags & (kShows | kDeleted)) != kShows) {
            continue;
        }
        const auto objects = storedObjects(world, code, token->value2, neighbor);
        const auto food = std::ranges::find_if(objects, [](const StoredObject& o) { return o.holder == 0u && o.slot == 0; });
        if (food == objects.end() || food->guid == kInstantMeal) {
            continue;
        }
        const auto field = [&](std::size_t index) { return index < food->semiAttributes.size() ? food->semiAttributes[index] : std::int16_t{0}; };
        if (field(kServings) <= kTooFewServings) {
            continue;
        }
        const std::int16_t quality = (field(kSpoiled) & kSpoiledBits) != 0 ? std::int16_t{-1} : field(kQuality);
        const auto [found, first] = best.try_emplace(food->guid, Best{i, quality});
        if (!first && quality > found->second.quality) {
            found->second = {i, quality};
        }
    }
    std::vector<std::size_t> out;
    for (const auto& [guid, dish] : best) {
        out.push_back(dish.token);
    }
    std::ranges::sort(out);
    return out;
}

} // namespace ts2::sim
