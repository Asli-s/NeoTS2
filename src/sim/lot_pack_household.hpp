#pragma once

#include "formats/dbpf_writer.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace ts2::sim {

struct PackedSim {
    std::uint32_t guid = 0;
    std::filesystem::path file;
    dbpf::PackageImage character;
};

struct PackedHousehold {
    dbpf::PackageImage family;
    std::vector<PackedSim> sims;  // the household's, then the others, each in neighbor id order
};

// The household living on `lot` and the others its records need: everyone reached through family
// ties, the Sims its memories are about and those its inventory lists. The others keep only their
// object definitions, names and pictures. `picture` is a PNG, empty for none. Throws
// std::runtime_error for a lot no household lives on, a record that can't be read or a missing
// character file.
PackedHousehold packHousehold(const dbpf::PackageImage& hood, std::int32_t lot, std::uint8_t language,
                              std::span<const std::filesystem::path> characterFiles, std::span<const std::uint8_t> picture,
                              const std::atomic<bool>& stop);

} // namespace ts2::sim
