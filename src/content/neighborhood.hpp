#pragma once

#include "formats/business.hpp"
#include "formats/datatables.hpp"
#include "formats/fami.hpp"
#include "formats/famt.hpp"
#include "formats/ngbh.hpp"

#include "content/resource_index.hpp"
#include "formats/swaf.hpp"
#include "formats/neighborhood_id.hpp"
#include "formats/tga.hpp"
#include "formats/weather.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace ts2::content {

// The neighborhood folder a lot package belongs to (Neighborhoods/<hood>/Lots/<file> -> <hood>).
std::filesystem::path neighborhoodOfLot(const std::filesystem::path& lotPackage);

// A lot package's number n (Lots/<hood>_Lot<n>.package), if its name has one.
[[nodiscard]] std::optional<std::int32_t> lotNumber(const std::filesystem::path& lotPackage);

// Character files (one per Sim): Neighborhoods/<hood>/Characters/*.package.
std::vector<std::filesystem::path> characterFiles(const std::filesystem::path& neighborhood);

// A household's family picture, nullopt without one that can be read.
[[nodiscard]] std::optional<tga::Pixels> householdPicture(const std::filesystem::path& neighborhood, std::uint32_t family);

// The image (instance) in a Sim's character file that pictures the Sim at a life stage (person
// data 0x3A): a file keeps one per life stage the Sim has had. A young adult (adult, with person
// data 0xAF set) has a picture of its own. None for an unknown stage.
[[nodiscard]] std::optional<std::uint32_t> portraitImage(std::int16_t lifeStage, bool youngAdult);

// The group given to a package's own resources (group 0xFFFFFFFF), derived from its file name.
std::uint32_t localGroupFor(const std::filesystem::path& package);

// Adds every character file of the neighborhood to the index, each under its own local group.
std::size_t addCharacters(ResourceIndex& index, const std::filesystem::path& neighborhood);

// The weather and season a neighborhood's or sub-neighborhood's package holds. Nullopt without one.
std::optional<weather::Weather> neighborhoodWeather(const std::filesystem::path& package);

// The weather a lot starts with. Every lot keeps its own days, temperature and snow, but its season is
// always the one picked for its quadrant of the year. `seasons` are the neighborhood's four. A lot that
// isn't a `home` (nobody lives on it or owns it) starts in summer, and the scripts then give it the
// visiting Sim's weather. A lot without a record gets a new one.
weather::Weather lotWeather(const std::filesystem::path& lotPackage, const std::array<std::int32_t, 4>& seasons, bool home);

// The neighborhood's own package: Neighborhoods/<hood>/<hood>_Neighborhood.package.
std::filesystem::path neighborhoodPackage(const std::filesystem::path& neighborhood);

// A neighborhood as the main menu shows it: its folder, its name and description (the package's
// catalog string set) and its picture (<hood>_Neighborhood.png beside the package).
struct NeighborhoodEntry {
    std::filesystem::path folder;
    std::string name, description;
    std::filesystem::path thumbnail;
    bool textsChanged = false;
};

// The main neighborhood in `folder` as the main menu shows it.
NeighborhoodEntry neighborhoodEntry(const std::filesystem::path& folder);

// The neighborhoods in a Neighborhoods folder, by their folders' names with letters compared as
// capitals, as the game's main menu lists them, leaving out the tutorial.
std::vector<NeighborhoodEntry> listNeighborhoods(const std::filesystem::path& neighborhoods);

struct Neighbor {
    std::uint32_t guid = 0;                  // the Sim's object type
    std::vector<std::int16_t> personData;    // the neighbor's copy, indexed like a Sim's
    // The neighbors it has a relationship record towards, in the description's saved order. Empty
    // for a description of an older version.
    std::vector<std::uint32_t> relationshipList;
    bool relationshipListRead = false;
};

struct Neighborhood {
    // Ids of the neighbors: the neighborhood's Sims, wherever they live. One per Sim description
    // (SDSC). The id equals the record's instance.
    std::set<std::int16_t> neighborIds;
    std::map<std::int16_t, Neighbor> neighbors;
    // Lots of the neighborhood: n for every Lots/<hood>_Lot<n>.package.
    std::set<std::int32_t> lotIds;
    // Each placed lot's type from its description (LTXT, instance = lot id): 0 a house, 1 a
    // community lot, 8 an apartment building, 9 one of its apartments.
    std::map<std::int32_t, std::uint8_t> lotTypes;
    // The id of the neighborhood whose package places each lot: this one or one of its
    // sub-neighborhoods, whose lots are read with this one's.
    std::map<std::int32_t, std::int32_t> lotNeighborhoods;
    std::map<std::int32_t, std::filesystem::path> subPackages;
    // By lot id. Empty for one whose record can't be read.
    std::map<std::int32_t, std::optional<business::Business>> businesses;
    // Each placed lot's owner (a neighbor id, 0 for none).
    std::map<std::int32_t, std::int32_t> lotOwners;
    std::set<std::int32_t> visitedLots;
    // And its hobby flags (see nhood::LotDescription::hobbies).
    std::map<std::int32_t, std::uint32_t> lotHobbies;
    // And its standing, with whether a save keeps it (see nhood::LotDescription::standing).
    std::map<std::int32_t, std::pair<std::uint32_t, bool>> lotStandings;
    // Each apartment's building (an apartment's own lot, type 9), and each building's apartments lived
    // in: each one's lot, family, control room and roommate, in the description's order.
    std::map<std::int32_t, std::int32_t> lotBuildings;
    std::map<std::int32_t, std::vector<std::array<std::uint32_t, 4>>> apartments;
    // Each lot's saved room light percents, by room (see nhood::LotDescription::roomLightPercents).
    std::map<std::int32_t, std::map<std::int16_t, std::int16_t>> lotRoomLights;
    // Each placed lot's size in neighborhood tiles (ten of its own tiles each) and, on a beach lot
    // (description flag 0x80), its beach's side. Also its corner in neighborhood tiles, the quarter
    // turn it is placed at, the one it was built facing and its sides with a road (a bit each).
    struct LotShape {
        std::uint32_t width = 0, depth = 0;
        std::optional<std::uint8_t> beachSide;
        std::uint32_t x = 0, y = 0;
        std::uint8_t facing = 0, ownFacing = 0;
        std::uint8_t roadSides = 0;
        bool movedOutOf = false;  // its household moved out and the lot wasn't saved since (flag 8)
    };
    std::map<std::int32_t, LotShape> lotShapes;
    // Each placed lot's name, as its description keeps it.
    std::map<std::int32_t, std::string> lotNames;
    // The households (FAMI), by instance.
    std::map<std::uint32_t, fami::Family> families;
    std::set<std::uint32_t> emptyFamilies;  // those left out, whose records stay in the package
    // Their names in the game's language: line 0 of the string table with the household's instance.
    std::map<std::uint32_t, std::string> familyNames;
    // The names of the outing groups, in the order the groups' tokens count them (from 1).
    std::vector<std::string> groupNames;
    // Relationship variables neighbor A holds towards neighbor B (SREL, instance (A << 16) | B).
    // Records naming Sims that are no longer neighbors are kept, as the game leaves them.
    std::map<std::pair<std::int16_t, std::int16_t>, std::vector<std::int32_t>> relationships;
    std::size_t relationshipsWithExtraBytes = 0;
    // Each neighbor's family ties (FAMT), in the order the record lists them.
    std::map<std::int16_t, std::vector<famt::Tie>> familyTies;
    // Each neighbor's wants, fears and want history (instance = neighbor id).
    std::map<std::int16_t, swaf::WantsAndFears> wants;
    // Each neighbor's DNA (SDNA, instance = neighbor id): its property set as saved.
    std::map<std::int16_t, std::map<std::string, std::string>> dna;
    std::size_t wantsWithExtraBytes = 0;  // stale bytes after the history, which the game ignores
    // The neighborhood record (NGBH): the global, lot, family and neighbor inventories.
    std::optional<ngbh::Neighborhood> record;
    // The 16 values of each neighborhood's own record (NGBH), the sub-neighborhoods' too, by neighborhood id.
    std::map<std::int32_t, std::array<std::int16_t, 16>> recordValues;
    // Each neighbor's script data tables (instance = neighbor id).
    std::map<std::int16_t, datatables::DataTables> dataTables;
    // Its identity: id, type and the season of each quadrant.
    std::optional<nhoodid::NeighborhoodId> identity;
    std::optional<std::int32_t> nextGroupNumber;  // the number the next outing group gets
    // The id the next new neighbor starts from (0xCC2A6A34), as saved.
    std::optional<std::uint16_t> nextNeighborId;
    // Its weather and season (Seasons), nullopt when not saved.
    std::optional<weather::Weather> weather;
    std::vector<std::string> problems;
};

Neighborhood loadNeighborhood(const std::filesystem::path& neighborhoodPackage);

// Throws when a family can't be read.
std::map<std::uint32_t, fami::Family> loadFamilies(dbpf::Package& package);

// None when the package has none. Throws when the package or the record is broken. The id is the
// one the game's neighborhood list gives the package, as neighborhoodRecords says.
std::optional<nhoodid::NeighborhoodId> neighborhoodIdentity(const std::filesystem::path& neighborhoodPackage);

// The identity of every neighborhood and sub-neighborhood in a Neighborhoods folder (the
// packages directly in each neighborhood's folder) in the order the game adds them as it starts.
// It reads the folders in name order and takes each newly found package before the ones found
// earlier, so the records come out in reverse name order. A record whose id an earlier one already
// has gets a new one as in the game, so every id is unique.
// `names`, when given, gets each one's name in the game's language by its id, from its package's
// catalog strings.
std::vector<nhoodid::NeighborhoodId> neighborhoodRecords(const std::filesystem::path& neighborhoods, std::map<std::int32_t, std::string>* names = nullptr);
// The same by id.
std::map<std::int32_t, nhoodid::NeighborhoodId> neighborhoodIds(const std::filesystem::path& neighborhoods);

} // namespace ts2::content
