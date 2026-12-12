#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace ts2::sim {

// What the chemistry of the selected Sim A toward N reads: A's relationship values 1, 3 and 8 toward N,
// N's value 8 toward A (the attraction scores), and person data 0xBA, 0x3A, 0x41 (0 male), 0x16 and
// 0x17 (likes men, likes women) of A and N.
struct ChemistryPair {
    std::int16_t flags = 0;
    bool family = false;
    std::int16_t mine = 0;
    std::int16_t theirs = 0;
    std::int16_t species[2]{};
    std::int16_t age[2]{};
    std::int16_t gender[2]{};
    std::int16_t likesMale[2]{};
    std::int16_t likesFemale[2]{};
};

// The level (1 to 7, 0 for none) and sort key from the global "Attraction Tuning" constants (0x115).
// The key is the mean of the two scores, lowered by entry 45 when either is below entry 3. Family
// that isn't married always shows 4.
struct Chemistry {
    int level = 0;
    int key = 0;
};

inline Chemistry chemistryOf(const ChemistryPair& p, std::span<const std::int16_t> tuning) {
    constexpr std::int16_t kListed = static_cast<std::int16_t>(0x8000), kMarried = 0x08;
    constexpr std::size_t kPenaltyEntry = 45;
    if ((p.flags & kListed) == 0) {
        return {};
    }
    const auto t = [&](std::size_t i) { return i < tuning.size() ? static_cast<int>(tuning[i]) : 0; };
    int s = (p.mine + p.theirs) / 2;
    if (p.mine < t(3) || p.theirs < t(3)) {
        s -= t(kPenaltyEntry);
    }
    const int level = s <= t(5) ? 1 : s <= t(4) ? 2 : s <= t(3) ? 3 : s < t(0) ? 4 : s < t(1) ? 5 : 6 + (s >= t(2) ? 1 : 0);
    if (p.family && (p.flags & kMarried) == 0) {
        return {4, s};
    }
    if (p.species[0] != p.species[1]) {
        return {};
    }
    constexpr std::int16_t kTeen = 16, kOldestTeen = 18;
    const auto teen = [](std::int16_t age) { return age >= kTeen && age <= kOldestTeen; };
    if (p.age[0] < kTeen || teen(p.age[0]) != teen(p.age[1]) || p.age[1] < kTeen) {
        return {};
    }
    const auto likes = [&](std::size_t who, std::size_t other) {
        return (p.gender[other] == 0 ? p.likesMale[who] : p.likesFemale[who]) > 0;
    };
    return likes(1, 0) && likes(0, 1) ? Chemistry{level, s} : Chemistry{};
}

} // namespace ts2::sim
