#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace ts2::content {

// The game's turn-ons, numbered from 1, which are also its turn-offs. They come in three groups, each
// a bit (from 1) of one person data value for turn-ons and of another for turn-offs.
struct TurnOnGroup {
    std::size_t turnOns, turnOffs;  // person data
    int bits;
};
constexpr std::array<TurnOnGroup, 3> kTurnOnGroups{{{0xB6, 0xB8, 14}, {0xB7, 0xB9, 16}, {0xC9, 0xCA, 4}}};
constexpr int kTurnOnCount = 34;

// The string id of a turn-on's name in the UI texts (group 0x7FA7DC7C), 0 for a number out of range.
std::uint32_t turnOnName(int number);
// Its picture in the UI images (group 0x499DB772), 0 for a number out of range.
std::uint32_t turnOnIcon(int number);

void listTurnOns(std::span<const std::int16_t> personData, bool turnOffs, std::span<int> out);
std::array<std::int16_t, 3> turnOnBits(std::span<const int> numbers);

} // namespace ts2::content
