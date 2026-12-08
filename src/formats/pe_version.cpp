#include "formats/pe_version.hpp"

#include <cstddef>

namespace ts2::pe {

namespace {

constexpr std::uint32_t kVersionResource = 16;  // RT_VERSION
constexpr std::uint32_t kFixedInfoSignature = 0xFEEF04BD;
constexpr std::size_t kDirectoryHeader = 16, kDirectoryEntry = 8, kSectionHeader = 40;
// A real program has a few dozen sections and resource entries. More come only from broken files.
constexpr std::uint32_t kMostSections = 96, kMostEntries = 4096;

class Reader {
public:
    explicit Reader(std::span<const std::uint8_t> file) : file_(file) {}
    bool has(std::size_t at, std::size_t n) const { return at <= file_.size() && n <= file_.size() - at; }
    std::uint16_t u16(std::size_t at) const { return has(at, 2) ? static_cast<std::uint16_t>(file_[at] | file_[at + 1] << 8) : 0; }
    std::uint32_t u32(std::size_t at) const {
        return has(at, 4) ? static_cast<std::uint32_t>(file_[at] | file_[at + 1] << 8 | file_[at + 2] << 16) | static_cast<std::uint32_t>(file_[at + 3]) << 24
                          : 0;
    }

private:
    std::span<const std::uint8_t> file_;
};

} // namespace

std::optional<std::array<std::uint16_t, 4>> fileVersion(std::span<const std::uint8_t> file) {
    const Reader r(file);
    if (!r.has(0, 0x40) || r.u16(0) != 0x5A4D) {  // "MZ"
        return std::nullopt;
    }
    const std::size_t pe = r.u32(0x3C);
    if (!r.has(pe, 24) || r.u32(pe) != 0x00004550) {  // "PE\0\0"
        return std::nullopt;
    }
    const std::uint32_t sections = r.u16(pe + 6);
    const std::size_t optional = pe + 24;
    const std::size_t optionalSize = r.u16(pe + 20);
    // The resource table's place in the data directories of a 32-bit or a 64-bit image.
    std::size_t dataDirectories = 0;
    switch (r.u16(optional)) {
    case 0x10B: dataDirectories = optional + 96; break;
    case 0x20B: dataDirectories = optional + 112; break;
    default: return std::nullopt;
    }
    if (sections > kMostSections || !r.has(dataDirectories + 2 * 8, 8) || dataDirectories + 3 * 8 > optional + optionalSize) {
        return std::nullopt;
    }
    const std::uint32_t resourceRva = r.u32(dataDirectories + 2 * 8);
    // The file offset of an address of the image, through the section that holds it.
    const auto offsetOf = [&](std::uint32_t rva, std::size_t n) -> std::optional<std::size_t> {
        const std::size_t table = optional + optionalSize;
        for (std::uint32_t i = 0; i < sections; ++i) {
            const std::size_t s = table + i * kSectionHeader;
            if (!r.has(s, kSectionHeader)) {
                return std::nullopt;
            }
            const std::uint32_t address = r.u32(s + 12), rawSize = r.u32(s + 16), rawOffset = r.u32(s + 20);
            if (rva >= address && rva - address < rawSize && n <= rawSize - (rva - address)) {
                const std::size_t at = std::size_t{rawOffset} + (rva - address);
                return r.has(at, n) ? std::optional<std::size_t>(at) : std::nullopt;
            }
        }
        return std::nullopt;
    };
    const auto root = offsetOf(resourceRva, kDirectoryHeader);
    if (!root) {
        return std::nullopt;
    }
    // The first entry of a directory with id `id` (any entry when `id` is empty), as an offset from the resource
    // table's start with its high bit telling a subdirectory.
    const auto entry = [&](std::size_t directory, std::optional<std::uint32_t> id) -> std::optional<std::uint32_t> {
        const std::uint32_t count = std::uint32_t{r.u16(directory + 12)} + r.u16(directory + 14);
        if (count > kMostEntries || !r.has(directory + kDirectoryHeader, std::size_t{count} * kDirectoryEntry)) {
            return std::nullopt;
        }
        for (std::uint32_t i = 0; i < count; ++i) {
            const std::size_t e = directory + kDirectoryHeader + i * kDirectoryEntry;
            if (!id || r.u32(e) == *id) {
                return r.u32(e + 4);
            }
        }
        return std::nullopt;
    };
    // Version resources lie at type, then name, then language, each a subdirectory but the last.
    std::size_t directory = *root;
    std::optional<std::uint32_t> id = kVersionResource;
    for (int level = 0; level < 3; ++level) {
        const auto next = entry(directory, id);
        if (!next || (*next & 0x80000000u) == 0) {
            return std::nullopt;
        }
        const auto at = offsetOf(resourceRva + (*next & 0x7FFFFFFFu), kDirectoryHeader);
        if (!at) {
            return std::nullopt;
        }
        directory = *at;
        id.reset();
        if (level == 1) {
            const auto data = entry(directory, std::nullopt);
            if (!data || (*data & 0x80000000u) != 0) {
                return std::nullopt;
            }
            const auto dataEntry = offsetOf(resourceRva + *data, 16);
            if (!dataEntry) {
                return std::nullopt;
            }
            const std::uint32_t size = r.u32(*dataEntry + 4);
            const auto info = offsetOf(r.u32(*dataEntry), size);
            // VS_VERSIONINFO: its lengths and type, "VS_VERSION_INFO" in UTF-16 with its zero, padding
            // to four bytes, then the fixed info: signature, structure version, then the version.
            constexpr std::size_t kFixedInfo = 40;
            if (!info || size < kFixedInfo + 52) {
                return std::nullopt;
            }
            if (r.u32(*info + kFixedInfo) != kFixedInfoSignature) {
                return std::nullopt;
            }
            const std::uint32_t high = r.u32(*info + kFixedInfo + 8), low = r.u32(*info + kFixedInfo + 12);
            return std::array<std::uint16_t, 4>{static_cast<std::uint16_t>(high >> 16), static_cast<std::uint16_t>(high),
                                                static_cast<std::uint16_t>(low >> 16), static_cast<std::uint16_t>(low)};
        }
    }
    return std::nullopt;
}

std::string versionText(const std::array<std::uint16_t, 4>& version) {
    return std::to_string(version[0]) + "." + std::to_string(version[1]) + "." + std::to_string(version[2]) + "." + std::to_string(version[3]);
}

} // namespace ts2::pe
