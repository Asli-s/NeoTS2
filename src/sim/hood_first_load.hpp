#pragma once

#include "content/groups_cache.hpp"
#include "sim/new_neighborhood.hpp"
#include "sim/template_records.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace ts2::sim {

// A neighborhood template of the install (<pack>/TSData/Res/NeighborhoodTemplate/<id>), as its
// info record describes it.
struct PackTemplate {
    std::filesystem::path folder;
    std::string id;             // "P001"
    int gameNumber = 0;         // the game number of the pack whose files hold it, for Groups.cache keys
    std::uint32_t type = 0;     // 4 for a suburb (see lotrecords::NeighborhoodInfo)
    std::uint32_t pack = 0;     // the pack it comes with
    std::uint32_t flags = 0;    // info value 5, where 4 lets every neighborhood get it

    [[nodiscard]] std::filesystem::path package() const;
};

// The template in `folder`. Nothing when it has no package or no info record that can be read.
std::optional<PackTemplate> readPackTemplate(const std::filesystem::path& folder, int gameNumber);

// The templates a neighborhood's opening makes sub-neighborhoods from, in the order the game makes
// them: each suburb (type 4) with flag 4, of a pack in `installedMask` other than the base game,
// that no sub-neighborhood of the neighborhood was made from (`madeFrom`, their template ids). The
// game lists its templates newest pack first and makes the last one first, so the oldest pack's
// comes first. The order of two such templates of one pack is not known (no pack has two).
std::vector<PackTemplate> templatesToMake(std::vector<PackTemplate> templates, std::uint32_t installedMask,
                                          const std::set<std::string>& madeFrom);

// The packages of a neighborhood folder that are neighborhoods: "<id>_Neighborhood.package" and its
// sub-neighborhoods ("<id>_Suburb001.package" and so on).
std::vector<std::filesystem::path> neighborhoodPackages(const std::filesystem::path& hoodFolder);

// The ids of the templates the sub-neighborhoods in `hoodFolder` were made from.
std::set<std::string> subNeighborhoodTemplates(const std::filesystem::path& hoodFolder);

// What a first load draws as it goes.
struct FirstLoadDraws {
    // The first of `counts` new GUID counts in a row (see World::nextGuidCount).
    std::function<std::uint32_t(std::uint32_t counts)> guidCounts;
    // A random number below `n`.
    std::function<std::uint32_t(std::uint32_t n)> below;
    // A random first name and surname in each of the game's languages (language - 1), as Make New
    // Character draws them for a Sim of that sex and species.
    std::function<std::vector<std::pair<std::string, std::string>>(bool female, bool human)> names;
};

// A sub-neighborhood made from a city instead of a template.
struct CustomSubNeighborhood {
    std::uint32_t type = 0;  // as SubNeighborhoodPlace::type
    std::string name, description;
    CityNeighborhood land;
    std::vector<std::uint8_t> picture;  // a PNG file's bytes
};

// The template whose households a custom sub-neighborhood of type `type` brings, or none: University's
// first (U001) for a college, Nightlife's (D001) for a downtown, and for a vacation place the one of its
// type. A shopping district brings none.
const PackTemplate* customHouseholdTemplate(const std::vector<PackTemplate>& templates, std::uint32_t type);

struct FirstLoadInput {
    std::filesystem::path hoodFolder;          // <user>/Neighborhoods/N001
    std::vector<PackTemplate> templates;       // what templatesToMake gives
    // Makes this one alone, and `templates` holds only its customHouseholdTemplate, if any.
    std::optional<CustomSubNeighborhood> custom;
    // The templates whose type attribute lists every new sub-neighborhood holds (see
    // SubNeighborhoodPlace::typeAttributes).
    std::vector<PackTemplate> typeAttributeTemplates;
    // Whether the neighborhood's own type attribute lists are added to those, as Create a College
    // does: the game gives the new sub-neighborhood every list the open neighborhood holds.
    bool neighborhoodTypeAttributes = false;
    std::uint32_t newestPack = 0;
    // The pack of the dialog that makes the sub-neighborhoods, which their info records name: 1 for a
    // college, 2 a downtown, 3 a shopping district, 10 a vacation place. 0 keeps each template's own,
    // as a first load does.
    std::uint32_t dialogPack = 0;
    std::vector<std::uint8_t> installedPacks;  // see installedPacksRecord
    // The user folder's Groups.cache, when it has one.
    const content::GroupsCache* groups = nullptr;
    ObjectExists objectExists;
    FirstLoadDraws draws;
};

struct FirstLoadOutput {
    std::filesystem::path neighborhoodPath;
    std::vector<std::uint8_t> neighborhood;    // the neighborhood package written again
    std::vector<std::pair<std::filesystem::path, std::vector<std::uint8_t>>> newFiles;
    // The new files that aren't packages: a University's story album (pictures and its entry file)
    // and its picture.
    std::vector<std::pair<std::filesystem::path, std::vector<std::uint8_t>>> otherFiles;
    // The new files that are template lots copied in place (dbpf::PackageLayout::KeptInPlace).
    // The others are written whole.
    std::vector<std::filesystem::path> copiedLots;
    // The pack whose Welcome dialog shows once the neighborhood is open, 0 for none.
    std::uint32_t welcomePack = 0;
};

// The files the game writes the first time it opens a neighborhood with packs whose
// sub-neighborhoods it lacks: each template's sub-neighborhood (makeSubNeighborhood), its Sims'
// character files (copyTemplateCharacter), its lots (copyTemplateLot) and the neighborhood package
// with the templates' households, Sims, records and wardrobes merged in, in template order.
// - Hood numbers, lot ids, Sim ids and character file numbers are the first free ones.
// - A template's Sims are those with a character file. They are copied in the order of their files'
//   Groups.cache groups, which the game hands out in file name order to files it has not seen.
// - Each new ordinary household gets a single new GUID as it is made, the template's Sims one batch
//   (eight to a count), and the wardrobe entries one run from a single GUID, the newest household
//   first in each template.
// - Households and their Sims are left out as bringsTemplateHousehold says.
// - The Welcome dialog that shows is the last one's that is the neighborhood's first of its type and
//   pack.
// Not known yet: the group the game gives a new file Groups.cache lacks, which only changes a lot
// copy's index order. The next number after the cache's highest is taken.
// Throws std::runtime_error for a template or neighborhood file that can't be read.
FirstLoadOutput makeFirstLoad(const FirstLoadInput& in);

// The installed packs record (0xEBFEE342) the game writes into every package it saves: the newest
// product's title (UIText "EP Titles", entry `newestPack`), the version of the game's program
// ("1.17.0.66") and a 1.
std::vector<std::uint8_t> installedPacksRecord(const std::string& title, const std::string& version);

} // namespace ts2::sim
