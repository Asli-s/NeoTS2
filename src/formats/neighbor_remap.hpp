#pragma once

#include <cstdint>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ts2::neighbor_remap {

// A lot's neighbor id remap tables (resource 0x6E9C59CF, instance 2): a version, then seven tables of
// 32-bit numbers. Tables 1 and 2 are id pairs, 3 and 4 id lists, 5 to 7 id pairs. Version 1 has only
// table 1, version 0 none. Only table 6 is kept: the neighbor id each id maps to, which Generic Sims
// Call 0x30 looks up. A key saved twice keeps its last value.
struct NeighborRemap {
    std::uint32_t version = 0;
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
    Pairs simGuids;     // every template Sim's neighbor id and its GUID
    Pairs neighborIds;  // each template Sim the neighborhood gets: its neighbor id and its id there
    Pairs guids;        // each copied Sim's template GUID and its new GUID
};

std::vector<std::uint8_t> write(const Tables& tables);

} // namespace ts2::neighbor_remap
