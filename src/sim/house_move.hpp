#pragma once

// The lots bin's Move House: a lot leaves its neighborhood for the lot catalog, which the bin lists,
// with the household living on it.

#include "formats/dbpf_writer.hpp"
#include "sim/lot_move.hpp"
#include "sim/lot_pack_household.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ts2::sim {

// The lowest number no file in the LotCatalog folder has. A Sim's file without its house counts too, so
// that a new house doesn't take that Sim along.
std::uint32_t newCatalogNumber(std::span<const std::string> names);
std::string catalogHouseName(std::uint32_t number);
std::string catalogSimName(std::uint32_t number, std::uint32_t guid);

struct HouseholdFiles {
    const dbpf::PackageImage* mainHood = nullptr;  // as saved, with every household
    std::span<const std::filesystem::path> characters;
    std::span<const std::uint8_t> picture;  // a PNG, empty for none
};

struct CatalogHouse {
    dbpf::PackageImage lot;
    std::vector<PackedSim> sims;  // each one's character file goes beside the lot's, see catalogSimName
};

// The house as the catalog keeps it: the lot's package with its lot info, texts and inventory (see
// prepareLotForPack) and, with `household`, the records and Sims packHousehold gives. Throws
// std::runtime_error when it can't be packed.
CatalogHouse packHouse(dbpf::PackageImage lot, const MoveHood& hood, const dbpf::PackageImage& hoodPackage, std::int32_t id, std::uint8_t language,
                       std::span<const std::uint8_t> installedPacks, const HouseholdFiles* household, const std::atomic<bool>& stop);

// The character file of a Sim who from now on exists only in family trees, as the game leaves it: its
// names, bio, pictures, object definition and functions, and `installedPacks`, the record of the packs
// it was saved with. Throws std::runtime_error for a definition that is too short.
dbpf::PackageImage familyTreeCharacter(dbpf::PackageImage character, std::span<const std::uint8_t> installedPacks);

// What stays of a household whose house moved to the catalog.
struct MovedHousehold {
    std::uint32_t family = 0;
    std::set<std::int32_t> members;  // neighbor ids
    // The members' character files, changed.
    std::vector<std::pair<std::filesystem::path, dbpf::PackageImage>> characters;
};

// Takes the household living on `lot` out of the main neighborhood's package. Its family record,
// texts, wardrobe and inventory go. Its Sims stay behind for the family trees only, as the original
// leaves them: unlinked, in no household and without relationships, with character files that keep only
// their names and pictures. A relationship neither Sim's list names stays, as in the original. Empty
// when no household lives there. Throws std::runtime_error for a record that can't be read, and the
// package is then not to be written.
std::optional<MovedHousehold> removeMovedHousehold(dbpf::PackageImage& main, std::int32_t lot, std::span<const std::filesystem::path> characterFiles,
                                                   std::span<const std::uint8_t> installedPacks);

// The lots a neighborhood's package places that one of `owners` owns lose their owner, their household
// is no longer there and their business goes, as nothing is paid for them. False when there is none.
bool giveUpOwnedLots(dbpf::PackageImage& hood, const std::set<std::int32_t>& owners);

// Only a community lot is paid for, and a house in a vacation place. False when nothing is paid.
bool payLotOwner(dbpf::PackageImage& main, const nhood::LotDescriptionRecord& lot, bool inVacationPlace, std::int64_t worth);

} // namespace ts2::sim
