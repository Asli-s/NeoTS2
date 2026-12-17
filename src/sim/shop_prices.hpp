#pragma once

#include "sim/code_source.hpp"

#include <array>
#include <cstdint>

namespace ts2::sim {

struct Inventory;
struct SimObject;

// Open for Business's price rules: what stock costs a business, and what it is sold for at each of the
// seven price levels, from Ridiculously Cheap (1) to Ridiculously Expensive (7).
namespace shop {

constexpr int kPriceLevels = 7, kAverageLevel = 4;
// The level shown for a price that is none of the seven.
constexpr int kCustomPrice = 8;

// Bits of object data 0x6A.
constexpr std::int16_t kForSale = 1;
constexpr std::int16_t kOutOfStock = 2;  // all of it was sold, and it waits to be stocked again
constexpr std::size_t kFlagsField = 0x6A;
// What the business paid for an object marked for sale, which it also sells back for.
constexpr std::size_t kPaidField = 0x69;
// The OBJD field whose bit 0 keeps an object from being marked for sale.
constexpr std::size_t kNotForSaleField = 0x3C;

struct Prices {
    float share = 1;  // of the catalog price, what stock costs a business without perks
    std::array<double, kPriceLevels> markups{1, 1, 1, 1, 1, 1, 1};  // over that cost, by level
};
// From the scripts' markups and wholesale percents (global BCON 0x158 and 0x159).
Prices loadPrices(CodeSource& code);

// The cost the price levels go by, for an object of catalog price `price`. At least 1.
std::int32_t baseCost(const Prices& prices, std::int32_t price);
// What a business pays for an object of catalog price `price`. `multiplier` is the business's
// wholesale multiplier, which the wholesale perks lower. At least 1.
std::int32_t wholesaleCost(std::int32_t price, float multiplier);
// How much more than it paid, in percent, a business asks at `level`. Below 0 when it asks less.
std::int32_t percentOverCost(const Prices& prices, int level, float multiplier);

// The price an object on the lot is for sale at, from its shopping table (data table 1, keys 1 and
// 2), and its level. The price is 0 without one.
struct Asked {
    std::int32_t price = 0;
    int level = kCustomPrice;
};
Asked askedPrice(const Prices& prices, const SimObject& object);

// What a household pays for something of price `price`: a Secret Network token of its own can make the
// catalog cheaper or dearer by a percentage.
std::int32_t householdPrice(const Inventory& household, std::int32_t price);

} // namespace shop
} // namespace ts2::sim
