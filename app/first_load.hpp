#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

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

} // namespace app
