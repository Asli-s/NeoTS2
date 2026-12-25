#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace ts2::str {

// A string table (STR#): numbered texts, each in one language, each with an optional description.
struct Entry {
    std::uint8_t language = 1;
    std::string value;
    std::string description;
};

struct StringTable {
    std::string name;
    std::uint16_t format = 0;
    bool supported = true;
    std::vector<Entry> entries;

    // The texts point into the table, so neither of these can be asked of a table about to go away.
    std::vector<const Entry*> forLanguage(std::uint8_t language) const&;
    std::vector<const Entry*> forLanguage(std::uint8_t language) const&& = delete;
    // The texts the game shows in `language`, by place: the language's own text, or US English's at
    // that place when the language has none there or an empty one. As long as the longer of the two.
    std::vector<const Entry*> inLanguage(std::uint8_t language) const&;
    std::vector<const Entry*> inLanguage(std::uint8_t language) const&& = delete;
};

// The language the game's text is shown in, as a string table numbers it (1 is US English, 5 is
// Italian). The game picks it once at start. A change later reaches only text read after it.
std::uint8_t textLanguage();

// Where the game sorts a language among the others in a string table, lowest first.
int languageOrder(std::uint8_t language);
// Language 0 or 255 means US English, as in the game.
void setTextLanguage(std::uint8_t language);

StringTable parse(std::span<const std::uint8_t> data);

// A text as UTF-8. Most of the game's texts are UTF-8 already, but some keep Windows-1252 bytes
// (0x99 for the trademark sign), and a text that isn't valid UTF-8 is read as Windows-1252.
std::string asUtf8(const std::string& s);

// Every byte of a string table (STR#, CTSS catalog strings, TTAs) as the game writes it, to be
// written back. The game always writes format 0xFFFD: the name padded with zero bytes to 64, then
// the entries grouped by language. Languages come in the order of (language - 1) as a signed byte,
// so 129 to 255 come first, then 0, then 1 to 128. Each language keeps its texts in order. When the
// game writes a language that has no description list of its own, it writes language 1's.
constexpr std::uint16_t kWrittenFormat = 0xFFFD;

struct Record {
    std::string name;
    std::vector<Entry> entries;
};

// Empty for another format, a name not followed by only zero bytes, entries out of the game's
// order, or bytes cut short or left over.
std::optional<Record> readRecord(std::span<const std::uint8_t> data);

// Throws std::runtime_error for a name over 64 bytes, a name or text holding a zero byte, entries
// out of the game's order, or more entries than 65,535.
std::vector<std::uint8_t> writeRecord(const Record& record);

// A record of the table's entries in the game's language order, with `language`'s texts made anew:
// one for each of US English's places, the text given for that place where there is one, else US
// English's own, each with US English's description. A language missing a place shows US English
// there in the game, so untranslated places keep it either way. The name is cut to the 64 bytes the
// game writes. Throws std::runtime_error for a table without US English text, or for US English.
Record withLanguage(const StringTable& table, std::uint8_t language, std::span<const std::optional<std::string>> texts);

// The table with text `place` (from 0) of `language` set, as the game sets one. A language without
// texts starts as a copy of US English, and places skipped are empty. Throws std::runtime_error for a
// place past the entries a table can have.
Record withText(const StringTable& table, std::uint8_t language, std::size_t place, const std::string& value);

} // namespace ts2::str
