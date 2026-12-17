#include "sim/shop_prices.hpp"

#include "sim/inventory.hpp"
#include "sim/world.hpp"

#include <algorithm>
#include <cmath>
#include <optional>

namespace ts2::sim::shop {

namespace {

constexpr std::uint32_t kGlobalGroup = 0x7FD46CD0;
constexpr std::uint16_t kMarkups = 0x158, kWholesalePercents = 0x159;
constexpr std::uint32_t kShoppingTable = 1;
constexpr int kPriceKey = 1, kValueKey = 2;
// "Token - Secret Network - Cheap Catalog" and "Expensive Catalog".
constexpr std::uint32_t kCheapCatalog = 0x74D328A8, kDearCatalog = 0xF4D3289F;

// To the nearest whole number, halves to the even one. 0 for what is not a number.
std::int32_t rounded(double value) {
    constexpr double kMost = 2000000000;
    return std::isnan(value) ? 0 : static_cast<std::int32_t>(std::nearbyint(std::clamp(value, -kMost, kMost)));
}

// Value 1 of the first such token that has one.
std::optional<std::int16_t> percentOf(const Inventory& household, std::uint32_t guid) {
    for (const auto* list : {&household.singular, &household.counted}) {
        for (const auto& token : *list) {
            if (token->guid == guid && token->properties.size() > 1) {
                return token->properties[1];
            }
        }
    }
    return std::nullopt;
}

std::optional<std::int32_t> number(const DataTable& table, int key) {
    const auto it = table.values.find(DataValue::ofInt(key));
    if (it == table.values.end()) {
        return std::nullopt;
    }
    const DataValue& value = it->second;
    return value.kind == DataValue::Kind::Int     ? std::optional(value.i)
           : value.kind == DataValue::Kind::Float ? std::optional(rounded(value.f))
                                                  : std::nullopt;
}

} // namespace

Prices loadPrices(CodeSource& code) {
    Prices prices;
    if (const auto* percents = code.constants(kGlobalGroup, kWholesalePercents); percents != nullptr && !percents->empty()) {
        prices.share = 1.0f - static_cast<float>(percents->front()) * 0.01f;
    }
    if (const auto* markups = code.constants(kGlobalGroup, kMarkups)) {
        for (std::size_t i = 0; i < std::min(markups->size(), prices.markups.size()); ++i) {
            prices.markups[i] = 1 + (*markups)[i] * 0.01;
        }
    }
    return prices;
}

std::int32_t baseCost(const Prices& prices, std::int32_t price) { return wholesaleCost(price, prices.share); }

std::int32_t wholesaleCost(std::int32_t price, float multiplier) { return std::max(1, rounded(static_cast<float>(price) * multiplier)); }

std::int32_t percentOverCost(const Prices& prices, int level, float multiplier) {
    const double markup = level >= 1 && level <= kPriceLevels ? prices.markups[static_cast<std::size_t>(level) - 1] : 1;
    const double share = prices.share;
    return share != 0 ? rounded((markup * share - multiplier) / share * 100) : 0;
}

Asked askedPrice(const Prices& prices, const SimObject& object) {
    const auto table = object.dataTables.find(kShoppingTable);
    if (table == object.dataTables.end()) {
        return {};
    }
    Asked asked{number(table->second, kPriceKey).value_or(0)};
    const std::int32_t value = number(table->second, kValueKey).value_or(0);
    for (int level = 1; level <= kPriceLevels; ++level) {
        if (rounded(prices.markups[static_cast<std::size_t>(level) - 1] * value) == asked.price) {
            asked.level = level;
            break;
        }
    }
    return asked;
}

std::int32_t householdPrice(const Inventory& household, std::int32_t price) {
    const auto cheaper = percentOf(household, kCheapCatalog), dearer = percentOf(household, kDearCatalog);
    if (!cheaper && !dearer) {
        return price;
    }
    const int percent = std::max(0, 100 - cheaper.value_or(0) + dearer.value_or(0));
    return static_cast<std::int32_t>(std::clamp(std::int64_t{price} * percent / 100, std::int64_t{1}, std::int64_t{2000000000}));
}

} // namespace ts2::sim::shop
