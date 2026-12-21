#pragma once

#include "content/install.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace ts2::content {

// A Game Tip as the Game Tip Encyclopedia lists it. Each is a record (type 0xB1827A47, group
// 0x7FE066DD, instance = its id) in a pack's objects.package, with its texts in string table 0x12D
// of the same group.
struct GameTip {
    std::uint32_t id = 0;
    std::uint16_t product = 0;  // the pack's bit in the installed packs' mask, which picks its tab
    std::string name;           // the row's caption, the title when the record has no name
    std::string title, body;
    std::uint32_t image = 0;    // its picture in ui.package, group 0x499DB772
};

// A tip record's fields: version, name, title and body string numbers (counted from 1), product bit
// and picture. The name is only in version 2 and later. Nothing for a record under 14 bytes.
struct GameTipRecord {
    std::uint16_t version = 0;
    std::int16_t name = 0, title = 0, body = 0;
    std::uint16_t product = 0;
    std::uint32_t image = 0;
};
std::optional<GameTipRecord> parseGameTipRecord(std::span<const std::uint8_t> bytes);

// Every installed pack's tips, a later pack's record replacing an earlier one's of the same id, by id.
// Their texts are in `language`, US English's where it has none.
std::vector<GameTip> readGameTips(const std::vector<Product>& products, std::uint8_t language);

} // namespace ts2::content
