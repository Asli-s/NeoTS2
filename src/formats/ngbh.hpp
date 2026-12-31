#pragma once

#include "formats/xobj.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <utility>
#include <map>
#include <span>
#include <string>
#include <vector>

namespace ts2::ngbh {

// An inventory: counted tokens (whose first property is the count) and singular tokens.
struct Inventory {
    std::uint32_t version = 0;
    std::vector<xobj::Token> counted;
    std::vector<xobj::Token> singular;
};

// The neighborhood record (NGBH): its name and settings, and every inventory the neighborhood
// keeps: one global inventory and one per lot, family and neighbor.
struct Neighborhood {
    std::uint32_t version = 0;
    std::string terrain;
    std::vector<std::int16_t> values;
    Inventory global;
    std::map<std::int32_t, Inventory> lots;
    std::map<std::int32_t, Inventory> families;
    std::map<std::int32_t, Inventory> neighbors;
    std::size_t extraBytes = 0;  // left after the last field the game reads
};

Neighborhood parse(std::span<const std::uint8_t> data);

constexpr std::uint32_t kType = 0x4E474248;
constexpr std::uint32_t kWrittenVersion = 0xCB;
constexpr std::uint32_t kSameLayoutVersion = 0xC2;  // an older version readRecord also reads
constexpr std::uint32_t kInventoryVersion = 0xBE;

// Every byte of a version 0xCB neighborhood record, as the game writes it, to be written back: the
// tokens exactly as stored (the reader above adds the properties the game gives counted tokens when
// it loads them), and each keyed inventory in the game's order.
struct Record {
    std::uint32_t value0 = 0;  // not known yet
    std::uint32_t value1 = 0, value2 = 0;  // not known yet
    std::string terrain;
    std::array<std::int16_t, 16> values{};
    Inventory global;
    std::vector<std::pair<std::int16_t, Inventory>> lots;
    std::vector<std::pair<std::int16_t, Inventory>> families;
    std::vector<std::pair<std::int16_t, Inventory>> neighbors;
    std::uint8_t flag = 0;     // not known yet
    std::uint32_t value3 = 0;  // not known yet
};

// Reads versions 0xCB and kSameLayoutVersion. Empty for another type or version, an inventory of
// another version, a key outside 16 bits, or bytes cut short or left over. writeRecord writes 0xCB.
std::optional<Record> readRecord(std::span<const std::uint8_t> data);

// Reads a record of a version from 0x6F (the shipped neighborhoods') up to, not including,
// kSameLayoutVersion into the layout writeRecord writes. The game writes such a record again at
// 0xCB when it loads it. Value 3, which 0x6F lacks, is 0. Empty as readRecord is.
std::optional<Record> readOlderRecord(std::span<const std::uint8_t> data);

std::optional<Record> readAnyRecord(std::span<const std::uint8_t> data);

// Throws std::runtime_error for a list or text too long to write.
std::vector<std::uint8_t> writeRecord(const Record& record);

// The game-wide inventory, which no neighborhood owns (the Game Tips flags are kept in it). The game
// keeps it in Neighborhoods/NeighborhoodManager.package as this resource: the object save version,
// then the inventory as the neighborhood record stores one. The game writes it when it quits.
constexpr std::uint32_t kGameWideType = 0x0ABA73AF;
constexpr std::uint32_t kGameWideGroup = 0xFFFFFFFF;
constexpr std::uint32_t kGameWideInstance = 1;
constexpr std::uint32_t kGameWideVersion = 0xD8;

// The oldest version readGameWideRecord reads. Seasons ships a record of this version, and every new
// save folder starts with it. Its layout is that of kGameWideVersion.
constexpr std::uint32_t kFirstGameWideVersion = 0xCB;

// Reads versions kFirstGameWideVersion to kGameWideVersion. Empty for another version, an inventory
// of another version, or bytes cut short or left over. The tokens are as stored, with no properties
// added.
std::optional<Inventory> readGameWideRecord(std::span<const std::uint8_t> data);

// Writes the record at kGameWideVersion, whatever version it was read at. Throws std::runtime_error
// for a list too long to write.
std::vector<std::uint8_t> writeGameWideRecord(const Inventory& inventory);

// A packaged lot's inventory (instance 1): the neighborhood record's version, then the inventory as
// that record stores one. Throws std::runtime_error for a list too long to write.
constexpr std::uint32_t kPackedLotInventoryType = 0x8DC0278D;
std::vector<std::uint8_t> writePackedLotInventory(const Inventory& inventory);

// A packed household's family inventory (instance 1), laid out alike.
constexpr std::uint32_t kPackedFamilyInventoryType = 0x8DB8AD90;

// A Sim's inventory as a lot exported with its household keeps it (resource 0xCDB8BDC4, at the Sim's
// neighbor id in the lot): the object save version, then the inventory as the neighborhood record
// stores one, its tokens laid out as that version saves them. Empty for an inventory of another
// version, or bytes cut short or left over. The tokens are as stored, with no properties added.
constexpr std::uint32_t kLotSimInventoryType = 0xCDB8BDC4;
std::optional<Inventory> readLotSimInventory(std::span<const std::uint8_t> data);

} // namespace ts2::ngbh
