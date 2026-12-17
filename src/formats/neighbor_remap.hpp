#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ts2::neighbor_remap {

// A lot's neighbor id remap tables (resource 0x6E9C59CF, instance 2): a version, then seven tables of
// 32-bit numbers. Tables 1 and 2 are id pairs, 3 and 4 id lists, 5 to 7 id pairs. Version 1 has only
// table 1, version 0 none. Only tables 1 and 6 are kept: the lot id each lot id maps to, which Generic
// Sims Call 0x4A looks up, and the neighbor id each id maps to, for Generic Sims Call 0x30. A key saved twice keeps its last value. Bytes cut short read as 0, as in the
// game, which keeps what it read and doesn't fall back to the other tables.
struct NeighborRemap {
    std::uint32_t version = 0;
    std::unordered_map<std::uint32_t, std::uint32_t> lots;
    std::unordered_map<std::uint32_t, std::uint32_t> neighborIds;
};

NeighborRemap parse(std::span<const std::uint8_t> data);

using Pairs = std::vector<std::pair<std::uint32_t, std::uint32_t>>;

// The tables the game writes into each lot a neighborhood template brings in, at version 2. Each id
// pair table is a hash map in the game, saved in the map's order (see hashmap::Map), so each lists
// its pairs in the order the game adds them.
struct Tables {
    Pairs lots;         // template lot id, its id in the neighborhood
    Pairs households;   // template household id, its id in the neighborhood
    std::vector<std::uint32_t> sims;  // every template Sim's neighbor id
    std::vector<std::uint32_t> others;  // packed Sims outside the household
    Pairs simGuids;     // every template Sim's neighbor id and its GUID
    Pairs neighborIds;  // each template Sim the neighborhood gets: its neighbor id and its id there
    Pairs guids;        // each copied Sim's template GUID and its new GUID
};

std::vector<std::uint8_t> write(const Tables& tables);

// The tables of a lot exported with its household (resource 0x2DB5C0F4): a version, then tables 3 to
// 7 of the ones above, without the lot and household tables. The exported copy (instance 1) fills
// tables 3 to 5. Placing the lot writes them again at instance 2 with tables 6 and 7 filled, the ids
// and GUIDs the Sims got in the neighborhood.
constexpr std::uint32_t kExportType = 0x2DB5C0F4;

// Empty for a version other than 2, or bytes cut short or left over. The pairs keep the order they
// lie in.
std::optional<Tables> readExport(std::span<const std::uint8_t> data);

// Writes tables 3 to 7 of `tables` at version 2. Its lot and household tables are left out.
std::vector<std::uint8_t> writeExport(const Tables& tables);

// The neighbor ids table 6 of an exported lot's tables maps, as parse gives them. The game reads
// tables 3 to 5 from version 1 and the rest from version 2.
NeighborRemap parseExport(std::span<const std::uint8_t> data);

} // namespace ts2::neighbor_remap
