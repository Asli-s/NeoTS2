#pragma once

#include "make_neighborhood.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace ts2::content {
struct Product;
}
namespace ts2::paths {
class SaveFolderLock;
}
namespace ts2::scene {
class Assets;
}

namespace app {

// The game's texts a first load takes, read where the interface data is.
struct FirstLoadTexts {
    std::vector<std::string> packTitles;  // UIText "EP Titles", by pack number
    // Live's name tables by instance (0x96 and on): their US English texts, and their texts by
    // language - 1.
    std::map<std::uint16_t, std::vector<std::string>> names;
    std::map<std::uint16_t, std::vector<std::vector<std::string>>> languageNames;
};

// Gives the neighborhood in `hoodFolder` the sub-neighborhoods of the installed packs it lacks, as
// the game does the first time it opens it (see sim::makeFirstLoad), and saves them with its other
// changed files in one save. Returns the pack whose Welcome dialog shows after the load, 0 for
// none. Without the save folder's lock, or when the setup fails, nothing is written and the reason
// is logged.
std::uint32_t setUpFirstLoad(const std::filesystem::path& install, const std::filesystem::path& user, const std::filesystem::path& hoodFolder,
                             const ts2::paths::SaveFolderLock* lock, ts2::scene::Assets& assets, const FirstLoadTexts& texts, std::uint32_t seed);

// Moves the story albums of the neighborhood package `hoodPackage` from the save folder's
// Storytelling folder into its neighborhood folder's, as the game does when it loads a neighborhood:
// the neighborhood's own album (its number) and each of its families' (FAMI's album number). A file
// the neighborhood folder already has stays where it is. Without the save folder's lock nothing moves.
void moveStoryAlbums(const std::filesystem::path& user, const std::filesystem::path& hoodPackage, const ts2::paths::SaveFolderLock* lock);

// Gives the neighborhood's Sims missing favorite hobbies, badges and best friends forever, and saves them.
// The original keeps these changes until its next neighborhood save.
void runHoodObjects(const std::filesystem::path& install, const std::filesystem::path& hoodPackage, const ts2::paths::SaveFolderLock* lock,
                    std::optional<std::uint32_t> seed);

// Frees the apartments nobody lives in and removes their files, as the game does each time a neighborhood
// opens. False when none went. Without the lock none goes.
bool clearEmptyApartments(const std::filesystem::path& hoodPackage, const ts2::paths::SaveFolderLock* lock);

// New GUID counts for FirstLoadDraws::guidCounts, taken from the run's one count (sim::takeGuidCounts).
std::function<std::uint32_t(std::uint32_t counts)> guidCountDraws();

// The installed packs record (sim::installedPacksRecord) the game writes into a package it saves:
// the install's newest pack's title from `packTitles` and its program's version. Empty when either
// can't be read.
std::vector<std::uint8_t> installedPacksRecordOf(const std::filesystem::path& install, const std::vector<std::string>& packTitles);

// The neighborhood package of every template of the installed products.
std::vector<std::filesystem::path> templatePackages(const std::vector<ts2::content::Product>& products);

// A template a create dialog lists: its name and description (language 1's) and its picture's file.
struct CollegeTemplate {
    std::string id, name, description;
    std::filesystem::path picture;
};

// The install's templates of neighborhood type `type` in its order, without those the neighborhood
// in `hoodFolder` already has. Type 5 takes all three vacation types.
std::vector<CollegeTemplate> neighborhoodTemplates(const std::filesystem::path& install, const std::filesystem::path& hoodFolder, std::uint32_t type);

// A sub-neighborhood as a chooser shows it: its name and description (language 1's) and its
// picture's file.
struct NamedNeighborhood {
    std::string name, description;
    std::filesystem::path picture;
};

// A neighborhood package's names and picture. Throws when it can't be read.
NamedNeighborhood namedNeighborhood(const std::filesystem::path& package);
bool isVacationType(std::int32_t type);
bool isVacationPlace(const std::filesystem::path& package);

// The sub-neighborhoods of type `type` of the neighborhood in `hoodFolder`, in the game's order, as a
// chooser lists them. Type 5 takes all three vacation types, and type 4 only Open for Business's.
std::vector<NamedNeighborhood> subNeighborhoods(const std::filesystem::path& hoodFolder, std::uint32_t type);
std::vector<NamedNeighborhood> neighborhoodColleges(const std::filesystem::path& hoodFolder);

struct SubNeighborhoodsMade {
    std::string problem;            // why it failed, empty when they were made
    std::uint32_t welcomePack = 0;  // the pack whose Welcome dialog shows, 0 for none
};

// Makes a sub-neighborhood of the neighborhood from each template in `ids`, as Play does in the
// create dialog of type `type` (2 a college, 3 a downtown, 4 a shopping district, 5 a vacation
// place), and saves it (see setUpFirstLoad).
SubNeighborhoodsMade addSubNeighborhoods(const std::filesystem::path& install, const std::filesystem::path& user, const std::filesystem::path& hoodFolder,
                                         const ts2::paths::SaveFolderLock* lock, ts2::scene::Assets& assets, const FirstLoadTexts& texts,
                                         std::uint32_t seed, std::uint32_t type, const std::vector<std::string>& ids);

// As addSubNeighborhoods, one of type `type` (2 to 7) made from the city Create Custom's windows picked.
// `pictureOtherwise` is a PNG file's bytes for a city without a picture.
SubNeighborhoodsMade addCustomSubNeighborhood(const std::filesystem::path& install, const std::filesystem::path& user, const std::filesystem::path& hoodFolder,
                                              const ts2::paths::SaveFolderLock* lock, ts2::scene::Assets& assets, const FirstLoadTexts& texts,
                                              std::uint32_t seed, std::uint32_t type, const NeighborhoodOrder& order,
                                              const std::vector<std::uint8_t>& pictureOtherwise);

// The names of the save folder's neighborhoods and their sub-neighborhoods, none of which a new one can
// take.
std::set<std::string> takenNeighborhoodNames(const std::filesystem::path& neighborhoods);

} // namespace app
