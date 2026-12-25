#pragma once

#include <cstdint>
#include <filesystem>
#include <istream>
#include <memory>
#include <span>
#include <vector>

namespace ts2::dbpf {

// A package (DBPF), the game's container file: a header, an index giving each resource's key
// (type, group and instance), place and size, and the resources themselves.
struct Header {
    std::uint32_t majorVersion = 0;
    std::uint32_t minorVersion = 0;
    std::uint32_t indexMajorVersion = 0;
    std::uint32_t indexEntryCount = 0;
    std::uint32_t indexOffset = 0;
    std::uint32_t indexSize = 0;
    std::uint32_t holeCount = 0;
    std::uint32_t holeOffset = 0;
    std::uint32_t holeSize = 0;
    std::uint32_t indexMinorVersion = 0;
};

struct ResourceKey {
    std::uint32_t type = 0;
    std::uint32_t group = 0;
    std::uint32_t instance = 0;
    std::uint32_t instanceHigh = 0;

    bool operator==(const ResourceKey&) const = default;
};

struct ResourceKeyHash {
    std::size_t operator()(const ResourceKey& k) const noexcept {
        std::uint64_t h = 0xCBF29CE484222325ull;
        for (std::uint32_t part : {k.type, k.group, k.instance, k.instanceHigh}) {
            h = (h ^ part) * 0x100000001B3ull;
        }
        return static_cast<std::size_t>(h);
    }
};

struct IndexEntry {
    ResourceKey key;
    std::uint32_t offset = 0;
    std::uint32_t size = 0;
    bool compressed = false;
    std::uint32_t uncompressedSize = 0;
};

class Package {
public:
    explicit Package(const std::filesystem::path& path);
    explicit Package(std::span<const std::uint8_t> bytes);
    // A package whose index is already known. It holds no entries, and touches the file only when
    // read with an entry from that index.
    Package(const std::filesystem::path& path, std::uintmax_t fileSize);
    // Keeps the file's bytes in memory, for a file about to be deleted. Every Package of this path,
    // made before or later, reads them once the file is gone. Throws when it can't be read.
    static void keepBytes(const std::filesystem::path& path);
    // Only the header of the package at `path`, far quicker than reading its index. It throws as
    // opening the package would for a header that is broken.
    static Header readHeaderOnly(const std::filesystem::path& path);

    const Header& header() const { return header_; }
    const std::vector<IndexEntry>& entries() const { return entries_; }
    // Lets go of the entries once something else holds them. Reading takes the entry it is given.
    void forgetEntries() { std::vector<IndexEntry>{}.swap(entries_); }
    bool appleDouble() const { return appleDouble_; }

    std::vector<std::uint8_t> readRaw(const IndexEntry& entry);
    std::vector<std::uint8_t> read(const IndexEntry& entry);

    // A package read from a file holds it open from the first read until close(). The next read
    // reopens it.
    void close();

private:
    void load();
    void readHeader();
    void readIndex();
    void applyCompressionDirectory();
    std::vector<std::uint8_t> readBytes(std::uint64_t offset, std::size_t size);
    std::unique_ptr<std::istream> openFile() const;

    std::filesystem::path path_;
    std::unique_ptr<std::istream> stream_;
    std::uintmax_t fileSize_ = 0;
    Header header_;
    std::vector<IndexEntry> entries_;
    bool appleDouble_ = false;
};

} // namespace ts2::dbpf
