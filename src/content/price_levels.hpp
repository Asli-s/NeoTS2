#pragma once

#include <array>
#include <cmath>
#include <cstdint>

namespace ts2::content {

// The seven levels, from ridiculously cheap up, a business sets a price or a wage at, and the custom
// price a level isn't picked for.
constexpr int kPriceLevels = 7, kCustomPrice = 8;
using PriceFactors = std::array<float, kPriceLevels>;

inline std::int32_t priceAt(std::int32_t base, float factor) {
    const float price = std::nearbyint(static_cast<float>(base) * factor);
    // Kept in the range of the six digits the price box takes, times the highest markup.
    constexpr float kMost = 1.0e9f;
    return static_cast<std::int32_t>(price > kMost ? kMost : price < -kMost ? -kMost : price);
}

// The level that gives `price`, or a custom price.
inline int priceLevel(std::int32_t base, std::int32_t price, const PriceFactors& factors) {
    for (int level = 1; level <= kPriceLevels; ++level) {
        if (priceAt(base, factors[static_cast<std::size_t>(level - 1)]) == price) {
            return level;
        }
    }
    return kCustomPrice;
}

} // namespace ts2::content
