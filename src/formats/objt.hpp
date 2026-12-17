#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace ts2::objt {

// A lot's object type table (OBJT): one entry per object type the lot's saved objects use, with its
// GUID and kind.
constexpr std::uint16_t kPersonKind = 2;

struct Entry {
    std::uint32_t guid = 0;
    std::array<std::uint16_t, 10> unknown{};
    std::uint16_t index = 0;
    std::uint16_t kind = 0;
    std::string name;
    std::uint32_t flag = 0;
    // The type its objects get when this one isn't installed, 0 for none. Custom content often names
    // the game's object it was cloned from.
    std::uint32_t secondGuid = 0;
};

struct ObjectTypeTable {
    std::uint32_t version = 0;
    std::uint32_t unknown = 0;
    std::vector<Entry> entries;

    const Entry* find(std::uint16_t index) const;
};

ObjectTypeTable parse(std::span<const std::uint8_t> data);

constexpr std::uint32_t kWrittenVersion = 0x55;

// The table as the game writes it, at version 0x55, ending with a zero GUID.
std::vector<std::uint8_t> write(const ObjectTypeTable& table);

} // namespace ts2::objt
