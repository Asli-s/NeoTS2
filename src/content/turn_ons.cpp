#include "content/turn_ons.hpp"

#include <algorithm>
#include <optional>

namespace ts2::content {

namespace {

struct Place {
    std::size_t group;
    int bit;
};

std::optional<Place> placeOf(int number) {
    if (number < 1 || number > kTurnOnCount) {
        return std::nullopt;
    }
    Place place{0, number};
    while (place.bit > kTurnOnGroups[place.group].bits) {
        place.bit -= kTurnOnGroups[place.group++].bits;
    }
    return place;
}

} // namespace

std::uint32_t turnOnName(int number) {
    constexpr std::uint32_t kNames = 0xE1;
    return placeOf(number) ? kNames << 16 | static_cast<std::uint32_t>(number) : 0;
}

// The instance is the group's base with the bit number in decimal digits (bit 12 of the first group is
// 0x30010012).
std::uint32_t turnOnIcon(int number) {
    constexpr std::array<std::uint32_t, 3> kBases{0x30010000, 0x30020000, 0x30030000};
    const auto place = placeOf(number);
    return place ? kBases[place->group] | static_cast<std::uint32_t>((place->bit / 10) << 4 | place->bit % 10) : 0;
}

void listTurnOns(std::span<const std::int16_t> personData, bool turnOffs, std::span<int> out) {
    std::size_t filled = 0;
    for (int number = 1; number <= kTurnOnCount && filled < out.size(); ++number) {
        const Place place = *placeOf(number);
        const std::size_t index = turnOffs ? kTurnOnGroups[place.group].turnOffs : kTurnOnGroups[place.group].turnOns;
        const auto bits = static_cast<std::uint16_t>(index < personData.size() ? personData[index] : 0);
        if ((bits & (1u << (place.bit - 1))) != 0) {
            out[filled++] = number;
        }
    }
    std::fill(out.begin() + static_cast<std::ptrdiff_t>(filled), out.end(), 0);
}

std::array<std::int16_t, 3> turnOnBits(std::span<const int> numbers) {
    std::array<std::uint16_t, 3> bits{};
    for (const int number : numbers) {
        if (const auto place = placeOf(number)) {
            bits[place->group] = static_cast<std::uint16_t>(bits[place->group] | 1u << (place->bit - 1));
        }
    }
    return {static_cast<std::int16_t>(bits[0]), static_cast<std::int16_t>(bits[1]), static_cast<std::int16_t>(bits[2])};
}

} // namespace ts2::content
