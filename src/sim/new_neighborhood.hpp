#pragma once

#include "sim/city_import.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace ts2::sim {

// The four grounds the player picks from, in the order of the dialog's buttons.
constexpr std::array<const char*, 4> kNewNeighborhoodGrounds{"Temperate", "Desert", "Dirt", "Concrete"};

struct NewNeighborhood {
    std::string id;  // "N004", see firstFreeNeighborhoodId
    std::int32_t number = 0;
    std::string name, description;
    std::uint32_t newestPack = 0;
    // Every object type with type attributes and how many it has (see SubNeighborhoodPlace).
    std::map<std::uint32_t, std::uint16_t> typeAttributes;
    std::vector<std::uint8_t> installedPacks;  // see installedPacksRecord
};

// The first of N001, N002 and on that no folder of `neighborhoods` has. Letter case does not
// matter. Empty when all 999 are taken.
std::string firstFreeNeighborhoodId(const std::filesystem::path& neighborhoods);

// The first number from 1 on that no neighborhood of the save folder has. A pack's neighborhood
// shipped with a number the base game's already use counts with the one the game gives it.
std::int32_t firstFreeNeighborhoodNumber(const std::filesystem::path& neighborhoods);

// The object types with type attributes in the given neighborhood packages, and how many each has.
std::map<std::uint32_t, std::uint16_t> typeAttributeCounts(const std::vector<std::filesystem::path>& packages);

// The whole file <id>_Neighborhood.package of a neighborhood without lots or Sims, as the game first
// saves a custom one. Throws std::runtime_error when it can't be made.
std::vector<std::uint8_t> newNeighborhoodPackage(const NewNeighborhood& made, const CityNeighborhood& land);

} // namespace ts2::sim
