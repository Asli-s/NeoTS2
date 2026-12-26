#pragma once

#include "formats/dbpf.hpp"
#include "formats/dbpf_writer.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

// Sims2Pack files: an XML list of the packages inside, then those packages one after the other.
namespace ts2::sims2pack {

// The 128-bit CRC, highest bit first, the game knows a package by.
class Checksum {
public:
    Checksum() { state_.fill(0xFF); }
    void add(std::span<const std::uint8_t> bytes);
    std::string text() const;  // 32 hex digits

private:
    std::array<std::uint8_t, 16> state_;
};

struct Identity {
    std::string checksum;
    std::string version = "0";
};

// The identity in the package's info (0xCDB467B8, group 3, instance 1), else the checksum of its
// resources unpacked, by type, group and instance, without the compression directory. The resources
// of group 0xFFFFFFFF sort as `localGroup`, the group the package's file name gives.
Identity identify(dbpf::Package& package, std::uint32_t localGroup);
Identity identify(const dbpf::PackageImage& package);

struct PackedFile {
    std::string name;  // the file name it is installed under
    std::string type;  // "Lot", "Object", "DesignModeResource" (a recolour), "WallPattern" and so on
    Identity identity;
    std::vector<std::uint8_t> bytes;  // empty when it is read from `source`
    std::filesystem::path source;
    std::uint64_t size = 0;
    std::string description{};
};

enum class PackKind { Lot, Sim };

// The file up to its first package. Throws when the packages don't fit in the 4 GB its offsets name.
std::vector<std::uint8_t> header(std::span<const PackedFile> files, PackKind kind = PackKind::Lot);

void write(const std::filesystem::path& target, std::span<const PackedFile> files, PackKind kind = PackKind::Lot);

// The file in `folder` for a pack of this name: the name, then name_1, name_2 and so on when a file there
// has it. Characters Windows takes in no file name become "_", and a device name gets one in front. An
// empty name or one that isn't UTF-8 becomes `unnamed`.
std::filesystem::path newFile(const std::filesystem::path& folder, std::string name, const char* unnamed);

} // namespace ts2::sims2pack
