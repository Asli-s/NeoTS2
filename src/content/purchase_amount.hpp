#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace ts2::content {

// A purchase by amount, as "Buy Food" makes it: food units on top of those in the fridge, or the
// money offered to the Grim Reaper or the Gypsy Matchmaker.
struct PurchaseAmount {
    std::int32_t current = 0, capacity = 0;  // the amount there already, and the most there can be
    std::int32_t price = 0, step = 1;        // the price of `step` units
    std::int32_t fee = 0;                    // paid on top of any amount, for delivery
    std::int32_t stock = -1;                 // the units the shop has left, -1 for any number
};

// What `amount` units cost with the fee, a part of a dollar counting as one.
inline std::int64_t purchaseCost(const PurchaseAmount& p, std::int32_t amount) {
    const std::int64_t step = std::max(p.step, 1);
    return (std::int64_t{p.price} * amount + step - 1) / step + p.fee;
}

// BUGFIX: the amount wanted, lowered to what fits, is in stock and `funds` pay for. The original takes
// off a single unit when the funds don't reach, so a dragged bar could ask for more than they pay.
inline std::int32_t purchasable(const PurchaseAmount& p, std::int32_t wanted, std::int64_t funds) {
    std::int32_t most = std::max(p.capacity - p.current, 0);
    if (p.stock >= 0) {
        most = std::min(most, p.stock);
    }
    wanted = std::clamp(wanted, 0, most);
    if (purchaseCost(p, wanted) > funds) {
        if (p.price <= 0) {
            return 0;
        }
        const std::int64_t affordable = (funds - p.fee) * std::max(p.step, 1) / p.price;
        wanted = static_cast<std::int32_t>(std::clamp<std::int64_t>(affordable, 0, wanted));
    }
    return wanted;
}

// The value a meter's arrow moves to: the next whole one at least a row of its `rows` pixels away.
inline std::int32_t meterStep(std::int32_t value, std::int32_t capacity, int rows, int direction) {
    if (capacity <= 0 || rows <= 0) {
        return value;
    }
    const double moved = value + direction * static_cast<double>(capacity) / rows;
    const double whole = direction > 0 ? std::ceil(moved) : std::floor(moved);
    return static_cast<std::int32_t>(std::clamp(whole, 0.0, static_cast<double>(capacity)));
}

} // namespace ts2::content
