#include "formats/dbpf.hpp"

#include "formats/binary_reader.hpp"
#include "formats/long_path.hpp"
#include "formats/qfs.hpp"
#include "formats/resource_types.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#endif

namespace ts2::dbpf {

namespace {

constexpr std::size_t kHeaderSize = 96;

[[noreturn]] void fail(const std::string& message) {
    throw std::runtime_error("DBPF: " + message);
}

#ifdef _WIN32
// A package file read while other code may rename or delete it, as a save does when it puts a
// new copy in place: Windows refuses that for a file opened without delete sharing. The open
// file goes on reading the bytes it was opened on, which the package's index describes.
class SharedFileStream : public std::istream {
public:
    explicit SharedFileStream(std::FILE* file) : std::istream(nullptr), buffer_(file), file_(file) { rdbuf(&buffer_); }
    ~SharedFileStream() override {
        rdbuf(nullptr);
        std::fclose(file_);
    }
    SharedFileStream(const SharedFileStream&) = delete;
    SharedFileStream& operator=(const SharedFileStream&) = delete;

private:
    std::filebuf buffer_;
    std::FILE* file_;
};

std::unique_ptr<std::istream> openShared(const std::filesystem::path& path) {
    HANDLE handle = CreateFileW(files::longPath(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return nullptr;
    }
    const int descriptor = _open_osfhandle(reinterpret_cast<intptr_t>(handle), _O_RDONLY | _O_BINARY);
    if (descriptor == -1) {
        CloseHandle(handle);
        return nullptr;
    }
    std::FILE* file = _fdopen(descriptor, "rb");
    if (file == nullptr) {
        _close(descriptor);
        return nullptr;
    }
    return std::make_unique<SharedFileStream>(file);
}
#endif

// Reads bytes several streams share, as those of a large package would fill the memory if each had its own.
class SharedBytesStream : public std::istream {
public:
    explicit SharedBytesStream(std::shared_ptr<const std::string> bytes) : std::istream(nullptr), buffer_(std::move(bytes)) { rdbuf(&buffer_); }

private:
    class Buffer : public std::streambuf {
    public:
        explicit Buffer(std::shared_ptr<const std::string> bytes) : bytes_(std::move(bytes)) {
            char* start = const_cast<char*>(bytes_->data());
            setg(start, start, start + bytes_->size());
        }

    protected:
        pos_type seekoff(off_type offset, std::ios_base::seekdir from, std::ios_base::openmode) override {
            const off_type size = egptr() - eback();
            const off_type to = offset + (from == std::ios_base::beg ? 0 : from == std::ios_base::cur ? gptr() - eback() : size);
            if (to < 0 || to > size) {
                return pos_type(off_type(-1));
            }
            setg(eback(), eback() + to, egptr());
            return pos_type(to);
        }
        pos_type seekpos(pos_type to, std::ios_base::openmode mode) override { return seekoff(off_type(to), std::ios_base::beg, mode); }

    private:
        std::shared_ptr<const std::string> bytes_;
    };
    Buffer buffer_;
};

struct KeptFiles {
    struct Bytes {
        std::uint64_t number;
        std::shared_ptr<const std::string> bytes;
        std::size_t readers;
    };
    struct File {
        std::vector<Bytes> copies;
        bool openedSince = false;
    };
    std::mutex lock;
    std::uint64_t count = 0;
    std::map<std::filesystem::path, File> files;
    std::unordered_map<std::size_t, std::size_t> packages;  // how many are open, by path hash
    std::size_t indexes = 0;
};
KeptFiles& keptFiles() {
    static KeptFiles& files = *new KeptFiles;  // never destroyed, since packages in statics may go later
    return files;
}

void noteOpened(const std::filesystem::path& path) {
    KeptFiles& kept = keptFiles();
    const std::lock_guard lock(kept.lock);
    if (const auto file = kept.files.find(path); file != kept.files.end()) {
        file->second.openedSince = true;
    }
}

} // namespace

PackageReader::PackageReader() {
    KeptFiles& kept = keptFiles();
    const std::lock_guard lock(kept.lock);
    since_ = kept.count;
    ++kept.indexes;
}

PackageReader::PackageReader(const std::filesystem::path& path, bool indexKnown) : path_(std::filesystem::hash_value(path)) {
    KeptFiles& kept = keptFiles();
    const std::lock_guard lock(kept.lock);
    since_ = indexKnown ? 0 : kept.count;
    ++kept.packages[*path_];
    for (auto& [file, keptFile] : kept.files) {
        if (std::filesystem::hash_value(file) == *path_) {
            for (auto& copy : keptFile.copies) {
                copy.readers += copy.number > *since_ ? 1 : 0;
            }
        }
    }
}

PackageReader::~PackageReader() {
    if (!since_) {
        return;
    }
    KeptFiles& kept = keptFiles();
    const std::lock_guard lock(kept.lock);
    if (!path_) {
        --kept.indexes;
    } else if (const auto open = kept.packages.find(*path_); --open->second == 0) {
        kept.packages.erase(open);
    }
    std::erase_if(kept.files, [&](auto& file) {
        if (!path_ || std::filesystem::hash_value(file.first) == *path_) {
            std::erase_if(file.second.copies, [&](KeptFiles::Bytes& copy) { return copy.number > *since_ && --copy.readers == 0; });
        }
        return file.second.copies.empty();
    });
}

Package::Package(const std::filesystem::path& path) : path_(path), reader_(std::in_place, path, false) {
    noteOpened(path);
    keptBefore_ = reader_->since();
    stream_ = openFile();
    fileSize_ = std::filesystem::file_size(files::longPath(path));
    load();
    stream_.reset();
}

Package::Package(std::span<const std::uint8_t> bytes)
    : stream_(std::make_unique<std::istringstream>(
          std::string(bytes.begin(), bytes.end()), std::ios::binary)),
      fileSize_(bytes.size()) {
    load();
}

Package::Package(const std::filesystem::path& path, std::uintmax_t fileSize) : path_(path), reader_(std::in_place, path, true), fileSize_(fileSize) {
    noteOpened(path);
}

Header Package::readHeaderOnly(const std::filesystem::path& path) {
    Package package(path, std::filesystem::file_size(files::longPath(path)));
    package.readHeader();
    return package.header_;
}

void Package::close() {
    if (!path_.empty()) {
        stream_.reset();
    }
}

void Package::keepBytes(const std::filesystem::path& path) {
    KeptFiles& kept = keptFiles();
    {
        const std::lock_guard lock(kept.lock);
        if (const auto file = kept.files.find(path); file != kept.files.end() && !file->second.openedSince) {
            return;
        }
    }
    const std::ifstream file(files::longPath(path), std::ios::binary);
    std::ostringstream bytes;
    if (!file || !(bytes << file.rdbuf())) {
        fail("cannot read " + path.string());
    }
    const std::lock_guard lock(kept.lock);
    const auto open = kept.packages.find(std::filesystem::hash_value(path));
    const std::size_t readers = kept.indexes + (open != kept.packages.end() ? open->second : 0);
    if (readers == 0) {
        return;
    }
    KeptFiles::File& keptFile = kept.files[path];
    keptFile.copies.push_back({++kept.count, std::make_shared<const std::string>(std::move(bytes).str()), readers});
    keptFile.openedSince = false;
}

std::unique_ptr<std::istream> Package::openFile() const {
    {
        // A given index names no time, so its file is known by its size.
        KeptFiles& kept = keptFiles();
        const std::lock_guard lock(kept.lock);
        if (const auto file = kept.files.find(path_); file != kept.files.end()) {
            const auto was = std::ranges::find_if(file->second.copies, [&](const KeptFiles::Bytes& b) {
                return keptBefore_ ? b.number > *keptBefore_ : b.bytes->size() == fileSize_;
            });
            if (was != file->second.copies.end()) {
                return std::make_unique<SharedBytesStream>(was->bytes);
            }
        }
    }
#ifdef _WIN32
    if (auto file = openShared(path_)) {
        return file;
    }
#else
    if (auto file = std::make_unique<std::ifstream>(path_, std::ios::binary); *file) {
        return file;
    }
#endif
    KeptFiles& kept = keptFiles();
    const std::lock_guard lock(kept.lock);
    if (const auto file = kept.files.find(path_); file != kept.files.end()) {
        return std::make_unique<SharedBytesStream>(file->second.copies.back().bytes);
    }
    fail("cannot open " + path_.string());
}

void Package::load() {
    readHeader();
    if (appleDouble_) {
        return;
    }
    readIndex();
    applyCompressionDirectory();
}

std::vector<std::uint8_t> Package::readBytes(std::uint64_t offset, std::size_t size) {
    if (offset > fileSize_ || size > fileSize_ - offset) {
        fail("read lies outside the file");
    }
    if (!stream_) {
        stream_ = openFile();
    }
    std::vector<std::uint8_t> bytes(size);
    stream_->clear();
    stream_->seekg(static_cast<std::streamoff>(offset));
    if (!stream_->read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size))) {
        fail("read failed at offset " + std::to_string(offset));
    }
    return bytes;
}

void Package::readHeader() {
    const std::vector<std::uint8_t> bytes =
        readBytes(0, static_cast<std::size_t>(std::min<std::uintmax_t>(fileSize_, kHeaderSize)));
    // A Mac's AppleDouble sidecar, a "._" file of metadata, reads as an empty package.
    if (bytes.size() >= 4 && bytes[0] == 0x00 && bytes[1] == 0x05 && bytes[2] == 0x16 && bytes[3] == 0x07) {
        appleDouble_ = true;
        return;
    }
    if (bytes.size() < kHeaderSize) {
        fail("file is smaller than the 96-byte header");
    }

    if (bytes[0] != 'D' || bytes[1] != 'B' || bytes[2] != 'P' || bytes[3] != 'F') {
        fail("missing 'DBPF' magic - not a package file");
    }

    BinaryReader r(bytes);
    r.skip(4);
    header_.majorVersion = r.u32();
    header_.minorVersion = r.u32();
    r.skip(20);
    header_.indexMajorVersion = r.u32();
    header_.indexEntryCount = r.u32();
    header_.indexOffset = r.u32();
    header_.indexSize = r.u32();
    header_.holeCount = r.u32();
    header_.holeOffset = r.u32();
    header_.holeSize = r.u32();
    header_.indexMinorVersion = r.u32();

    if (header_.majorVersion != 1) {
        fail("unsupported DBPF version " + std::to_string(header_.majorVersion) +
             " (this reader handles The Sims 2 packages, version 1)");
    }
    if (header_.indexMajorVersion != 7) {
        fail("unsupported index version " + std::to_string(header_.indexMajorVersion));
    }
    // The game treats a version 1.0 file's index as minor 1, and refuses a later file with minor 0.
    if (header_.minorVersion == 0) {
        header_.indexMinorVersion = 1;
    } else if (header_.indexMinorVersion == 0) {
        fail("index minor version 0: the game refuses this package");
    }
}

void Package::readIndex() {
    if (header_.indexEntryCount == 0) {
        return;
    }

    const std::vector<std::uint8_t> bytes = readBytes(header_.indexOffset, header_.indexSize);

    const bool hasInstanceHigh = header_.indexMinorVersion == 2;
    const std::size_t entrySize = hasInstanceHigh ? 24 : 20;
    if (static_cast<std::size_t>(header_.indexEntryCount) * entrySize > bytes.size()) {
        fail("index is smaller than its entry count says");
    }

    BinaryReader r(bytes);
    entries_.reserve(header_.indexEntryCount);
    for (std::uint32_t i = 0; i < header_.indexEntryCount; ++i) {
        IndexEntry e;
        e.key.type = r.u32();
        e.key.group = r.u32();
        e.key.instance = r.u32();
        if (hasInstanceHigh) {
            e.key.instanceHigh = r.u32();
        }
        e.offset = r.u32();
        e.size = r.u32();
        e.uncompressedSize = e.size;
        entries_.push_back(e);
    }
}

void Package::applyCompressionDirectory() {
    const auto dir = std::find_if(entries_.begin(), entries_.end(),
                                  [](const IndexEntry& e) { return e.key.type == types::kDirectory; });
    if (dir == entries_.end()) {
        return;
    }

    const std::vector<std::uint8_t> bytes = readRaw(*dir);
    const bool hasInstanceHigh = header_.indexMinorVersion == 2;
    const std::size_t recordSize = hasInstanceHigh ? 20 : 16;

    std::unordered_map<ResourceKey, std::uint32_t, ResourceKeyHash> uncompressedSizes;
    BinaryReader r(bytes);
    while (r.remaining() >= recordSize) {
        ResourceKey key;
        key.type = r.u32();
        key.group = r.u32();
        key.instance = r.u32();
        if (hasInstanceHigh) {
            key.instanceHigh = r.u32();
        }
        uncompressedSizes[key] = r.u32();
    }

    // A key listed twice in the index has every copy marked.
    for (IndexEntry& e : entries_) {
        if (auto it = uncompressedSizes.find(e.key); it != uncompressedSizes.end()) {
            e.compressed = true;
            e.uncompressedSize = it->second;
        }
    }
}

std::vector<std::uint8_t> Package::readRaw(const IndexEntry& entry) {
    return readBytes(entry.offset, entry.size);
}

std::vector<std::uint8_t> Package::read(const IndexEntry& entry) {
    std::vector<std::uint8_t> bytes = readRaw(entry);
    if (entry.compressed && qfs::isCompressed(bytes)) {
        std::vector<std::uint8_t> decompressed = qfs::decompress(bytes);
        // Some mods, such as the Color Enable Package, list more than their resources have.
        if (decompressed.size() > entry.uncompressedSize) {
            fail("decompressed size is larger than the compression directory's");
        }
        return decompressed;
    }
    return bytes;
}

} // namespace ts2::dbpf
