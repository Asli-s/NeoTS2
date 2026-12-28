#pragma once

#include "formats/dbpf_writer.hpp"
#include "formats/fami.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ts2::sim {

struct PackedSim {
    std::uint32_t guid = 0;
    std::filesystem::path file;
    dbpf::PackageImage character;
};

// Where a household is packed for. In the lots bin it keeps its story album, and the others of its
// records keep their object function records.
enum class PackFor { File, Bin };

// `owner` is a neighbor id.
struct OwnedLot {
    std::int32_t owner = 0;
    std::int64_t value = 0;
};

struct PackedHousehold {
    dbpf::PackageImage family;
    std::vector<PackedSim> sims;  // the household's, then the others, each in neighbor id order
};

// The household living on `lot`, by its id. Where two families have it as their home, the first in the
// game's list.
std::optional<std::pair<std::int16_t, fami::Family>> householdOn(const dbpf::PackageImage& hood, std::int32_t lot);

// The Sims' character files by GUID. Throws std::runtime_error when one is missing or `stop` is set.
std::map<std::uint32_t, std::filesystem::path> charactersByGuid(std::span<const std::filesystem::path> characterFiles, std::set<std::uint32_t> wanted,
                                                                const std::atomic<bool>& stop);
dbpf::PackageImage readCharacter(const std::filesystem::path& file);

// The household living on `lot` and the others its records need: everyone reached through family
// ties, the Sims its memories are about and those its inventory lists. The others keep only their
// object definitions, names and pictures. `picture` is a PNG, empty for none. Throws
// std::runtime_error for a lot no household lives on, a record that can't be read or a missing
// character file.
PackedHousehold packHousehold(const dbpf::PackageImage& hood, std::int32_t lot, std::uint8_t language,
                              std::span<const std::filesystem::path> characterFiles, std::span<const std::uint8_t> picture,
                              const std::atomic<bool>& stop, PackFor packFor = PackFor::File, std::span<const OwnedLot> ownedLots = {});

} // namespace ts2::sim
