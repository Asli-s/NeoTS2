#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace ts2::paths {
class SaveFolderLock;
}
namespace ts2::scene {
class Assets;
}

namespace app {

// What the custom neighborhood windows ask for (see NewNeighborhoodDialogs::Answer).
struct NeighborhoodOrder {
    std::filesystem::path city, picture;
    std::string name, description;
    std::size_t ground = 0;  // an index into ts2::sim::kNewNeighborhoodGrounds
};

struct MadeNeighborhood {
    enum class Result { Made, NotSmall, Unreadable, Failed } result = Result::Failed;
    std::filesystem::path folder;  // Neighborhoods/N004, once made
};

// Whether the city can become a neighborhood, without making one.
MadeNeighborhood::Result checkCityFile(const std::filesystem::path& city);

// Makes a main neighborhood from the city file and saves it with its picture in the save folder's
// next free folder. `pictureOtherwise` is a PNG file's bytes for a city without a picture. Without
// the save folder's lock, or when something fails, nothing is written and the reason is logged.
MadeNeighborhood makeNeighborhood(const std::filesystem::path& install, const NeighborhoodOrder& order,
                                  const ts2::paths::SaveFolderLock* lock, ts2::scene::Assets& assets, const std::vector<std::string>& packTitles,
                                  const std::vector<std::uint8_t>& pictureOtherwise, std::uint32_t seed);

} // namespace app
