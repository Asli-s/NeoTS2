#include "sim/memories.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <vector>

namespace ts2::sim {

namespace {

constexpr std::uint16_t kShown = 0x01, kMemory = 0x02;
constexpr std::size_t kValues = 12, kStart = 7, kEnd = 8, kFading = 9, kStrength = 10, kAspirations = 11;

bool isMemory(const std::shared_ptr<InventoryToken>& token) {
    return token && (token->flags & kMemory) != 0 && token->properties.size() >= kValues;
}

} // namespace

void fadeMemories(Inventory& inventory) {
    for (const auto& token : inventory.singular) {
        if (!isMemory(token) || token->properties[kFading] == 0) {
            continue;
        }
        auto& v = token->properties;
        const int start = v[kStart], end = v[kEnd], fading = std::abs(static_cast<int>(v[kFading]));
        const int moved = end < start ? v[kStrength] - fading : v[kStrength] + fading;
        v[kStrength] = static_cast<std::int16_t>(std::clamp(moved, std::min(start, end), std::max(start, end)));
    }
}

void dropFadedMemories(Inventory& inventory) {
    constexpr std::size_t kTooMany = 1000, kLeftAlone = 100;
    auto& tokens = inventory.singular;
    if (tokens.size() <= kTooMany) {
        return;
    }
    const auto last = tokens.end() - static_cast<std::ptrdiff_t>(kLeftAlone);
    tokens.erase(std::remove_if(tokens.begin(), last,
                                [](const auto& t) {
                                    return isMemory(t) && (t->flags & kShown) == 0 && t->properties[kStrength] == t->properties[kEnd];
                                }),
                 last);
}

std::int16_t memoryScore(const Inventory& inventory, std::int16_t aspiration) {
    struct Memory {
        int strength = 0, start = 0;
        bool matters = false;
    };
    std::vector<Memory> memories;
    for (const auto& token : inventory.singular) {
        if (isMemory(token) && (token->flags & kShown) != 0) {
            const auto& v = token->properties;
            memories.push_back({v[kStrength], v[kStart], (v[kAspirations] & aspiration) != 0});
        }
    }
    if (memories.empty()) {
        return 0;
    }
    constexpr std::size_t kPicked = 3;
    constexpr double kMattersMore = 1.2F, kMost = 100, kHalfway = 500;
    // Adds the three strongest of one sign to the sum and returns the weight they were counted with.
    double sum = 0;
    const auto addStrongest = [&](int sign) {
        const auto picked = std::min(kPicked, memories.size());
        std::partial_sort(memories.begin(), memories.begin() + static_cast<std::ptrdiff_t>(picked), memories.end(),
                          [sign](const Memory& a, const Memory& b) { return a.strength * sign > b.strength * sign; });
        double weight = 0;
        for (std::size_t i = 0; i < picked; ++i) {
            if (memories[i].strength * sign > 0) {
                const double counts = memories[i].matters ? kMattersMore : 1.0;
                sum += memories[i].strength * counts;
                weight += counts;
            }
        }
        return weight;
    };
    const double good = addStrongest(1);
    const double bad = addStrongest(-1);
    const double weight = std::max(good, bad);
    const double now = weight > 0 ? sum / weight : 0;
    double total = 0;
    for (const Memory& m : memories) {
        total += m.matters ? 2.0 * m.start : m.start;
    }
    // The original adds the 500 for a negative total too, so its scores can go far past 100 there.
    const double share = total + kHalfway != 0 ? total / (total + kHalfway) : 0;
    const double score = total > 0 ? now + (kMost - now) * share : now - (now + kMost) * share;
    return static_cast<std::int16_t>(std::clamp(score, -32768.0, 32767.0));
}

} // namespace ts2::sim
