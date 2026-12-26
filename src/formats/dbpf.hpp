#pragma once

#include <cstdint>
#include <filesystem>
#include <istream>
#include <memory>
#include <optional>
#include <span>
#include <utility>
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

// While one lives, Package::keepBytes keeps the bytes its packages had before they changed.
class PackageReader {
public:
    PackageReader();  // for an index of packages opened later
    // `indexKnown` for a package whose index was read at some earlier time.
    PackageReader(const std::filesystem::path& path, bool indexKnown);
    PackageReader(PackageReader&& other) noexcept : path_(other.path_), since_(std::exchange(other.since_, std::nullopt)) {}
    PackageReader& operator=(PackageReader&& other) noexcept {
        std::swap(path_, other.path_);
        std::swap(since_, other.since_);
        return *this;
    }
    ~PackageReader();
    std::uint64_t since() const { return since_.value_or(0); }

private:
    std::optional<std::size_t> path_;     // its hash
    std::optional<std::uint64_t> since_;  // number of the last copy it doesn't need, none once moved from
};

class Package {
public:
    explicit Package(const std::filesystem::path& path);
    explicit Package(std::span<const std::uint8_t> bytes);
    // A package whose index is already known. It holds no entries, and touches the file only when
    // read with an entry from that index.
    Package(const std::filesystem::path& path, std::uintmax_t fileSize);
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
    std::optional<PackageReader> reader_;  // none for a package in memory
    std::unique_ptr<std::istream> stream_;
    std::uintmax_t fileSize_ = 0;
    std::optional<std::uint64_t> keptBefore_;
    Header header_;
    std::vector<IndexEntry> entries_;
    bool appleDouble_ = false;
};

} // namespace ts2::dbpf
