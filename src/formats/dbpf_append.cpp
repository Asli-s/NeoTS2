#include "formats/dbpf_append.hpp"

#include "formats/resource_types.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <share.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace ts2::dbpf {

namespace {

constexpr std::size_t kHeaderSize = 96;
// The header's counts and places of the index and the hole list.
constexpr std::size_t kIndexCountAt = 0x24, kHoleCountAt = 0x30;
// An index or hole list larger than this comes only from a broken file.
constexpr std::uint64_t kMostListBytes = 64ull << 20;
// A package is packed once its holes take more than this share of what the rest of it does.
constexpr float kMostHoles = 0.15f;

struct Region {
    std::uint32_t offset = 0, size = 0;
};

struct Entry {
    ResourceKey key;
    Region at;
};

std::uint32_t u32(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(p[0]) | static_cast<std::uint32_t>(p[1]) << 8 | static_cast<std::uint32_t>(p[2]) << 16 |
           static_cast<std::uint32_t>(p[3]) << 24;
}

void put(std::vector<std::uint8_t>& out, std::uint32_t v) {
    for (int k = 0; k < 4; ++k) {
        out.push_back(static_cast<std::uint8_t>(v >> (8 * k)));
    }
}

[[noreturn]] void fail(const std::filesystem::path& file, const std::string& why) {
    throw std::runtime_error("package " + file.filename().string() + " can't be added to: " + why);
}

// The holes of a package, each after the one before it, those that touch joined to one.
class Holes {
public:
    void add(Region h) {
        if (h.size == 0) {
            return;
        }
        auto next = at_.lower_bound(h.offset);
        if (next != at_.end() && std::uint64_t{h.offset} + h.size == next->first) {
            h.size += next->second;
            next = at_.erase(next);
        }
        if (next != at_.begin()) {
            const auto before = std::prev(next);
            if (std::uint64_t{before->first} + before->second == h.offset) {
                before->second += h.size;
                return;
            }
        }
        at_[h.offset] = h.size;
    }

    // Takes `size` bytes from the start of the smallest hole that holds them.
    std::optional<std::uint32_t> take(std::uint32_t size) {
        auto best = at_.end();
        for (auto it = at_.begin(); it != at_.end(); ++it) {
            if (it->second >= size && (best == at_.end() || it->second < best->second)) {
                best = it;
            }
        }
        if (best == at_.end()) {
            return std::nullopt;
        }
        const Region hole{best->first, best->second};
        at_.erase(best);
        if (hole.size > size) {
            at_[hole.offset + size] = hole.size - size;
        }
        return hole.offset;
    }

    // Takes the hole that reaches the file's end.
    std::optional<std::uint32_t> takeLast(std::uint64_t end) {
        if (at_.empty() || std::uint64_t{at_.rbegin()->first} + at_.rbegin()->second != end) {
            return std::nullopt;
        }
        const std::uint32_t offset = at_.rbegin()->first;
        at_.erase(std::prev(at_.end()));
        return offset;
    }

    [[nodiscard]] std::uint64_t bytes() const {
        std::uint64_t sum = 0;
        for (const auto& [offset, size] : at_) {
            sum += size;
        }
        return sum;
    }
    [[nodiscard]] const std::map<std::uint32_t, std::uint32_t>& all() const { return at_; }

private:
    std::map<std::uint32_t, std::uint32_t> at_;  // sizes by offset
};

// The listed holes that can be written into. Programs that edit packages can leave a list that no
// longer fits the file, so holes past the end or over anything in use are left out.
Holes usableHoles(std::vector<Region> listed, std::vector<Region> used, std::uint64_t fileSize) {
    const auto byOffset = [](const Region& a, const Region& b) { return a.offset < b.offset; };
    std::sort(listed.begin(), listed.end(), byOffset);
    std::sort(used.begin(), used.end(), byOffset);
    Holes out;
    std::size_t next = 0;
    std::uint64_t usedTo = 0, holesTo = 0;
    for (const Region& h : listed) {
        const std::uint64_t to = std::uint64_t{h.offset} + h.size;
        while (next < used.size() && used[next].offset < to) {
            usedTo = std::max(usedTo, std::uint64_t{used[next].offset} + used[next].size);
            ++next;
        }
        if (h.size != 0 && to <= fileSize && h.offset >= usedTo && h.offset >= holesTo) {
            out.add(h);
        }
        holesTo = std::max(holesTo, to);
    }
    return out;
}

// Waits until the disk has a file's bytes.
bool syncFile(const std::filesystem::path& file) {
#ifdef _WIN32
    HANDLE handle = CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return false;
    }
    const bool ok = FlushFileBuffers(handle) != 0;
    CloseHandle(handle);
    return ok;
#else
    const int handle = ::open(file.c_str(), O_RDONLY | O_CLOEXEC);
    if (handle < 0) {
        return false;
    }
    const bool ok = ::fsync(handle) == 0;
    return ::close(handle) == 0 && ok;
#endif
}

// Writes a package again without holes into a new file beside it, then puts that in its place. The
// resources keep their stored bytes and the order they lie in.
void packFile(const std::filesystem::path& package) {
    const std::filesystem::path file = std::filesystem::canonical(package);
    std::filesystem::path packed = file;
    packed += ".neots2-packing";
    try {
        Package from(file);
        const auto& entries = from.entries();
        std::vector<std::size_t> order;
        for (std::size_t i = 0; i < entries.size(); ++i) {
            if (entries[i].key.type != types::kDirectory) {
                order.push_back(i);
            }
        }
        std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return entries[a].offset < entries[b].offset; });
        std::uint32_t word = 0;
        {
            std::ifstream header(file, std::ios::binary);
            std::uint8_t bytes[4]{};
            if (!header.seekg(0x40) || !header.read(reinterpret_cast<char*>(bytes), 4)) {
                throw std::runtime_error("it can't be read");
            }
            word = u32(bytes);
        }
        std::ofstream out(packed, std::ios::binary | std::ios::trunc);
        if (!out) {
            throw std::runtime_error("no file can be made beside it");
        }
        PackageWriter writer(out);
        for (const std::size_t i : order) {
            writer.add(entries[i].key, from.readRaw(entries[i]), entries[i].compressed, entries[i].uncompressedSize);
        }
        writer.finish(word);
        out.close();
        if (!out || !syncFile(packed)) {
            throw std::runtime_error("the disk didn't take it");
        }
        {
            Package check(packed);
            const auto& written = check.entries();
            bool same = written.size() >= order.size() && written.size() <= order.size() + 1;
            for (std::size_t i = 0; same && i < order.size(); ++i) {
                const auto& a = written[i];
                const auto& b = entries[order[i]];
                same = a.key == b.key && a.size == b.size && a.compressed == b.compressed && a.uncompressedSize == b.uncompressedSize;
            }
            if (!same) {
                throw std::runtime_error("the new file reads back differently");
            }
        }
        from.close();
        std::filesystem::rename(packed, file);
    } catch (...) {
        std::error_code ec;
        std::filesystem::remove(packed, ec);
        throw;
    }
}

std::vector<std::uint8_t> readAt(std::fstream& f, const std::filesystem::path& file, std::uint64_t offset, std::uint64_t size) {
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    f.seekg(static_cast<std::streamoff>(offset));
    f.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!f) {
        fail(file, "it can't be read");
    }
    return bytes;
}

} // namespace

std::string appendToPackage(const std::filesystem::path& file, std::span<const StoredResource> added) {
    if (added.empty()) {
        return {};
    }
    std::error_code ec;
    const std::uint64_t fileSize = std::filesystem::file_size(file, ec);
    if (ec || fileSize < kHeaderSize) {
        fail(file, "it is missing or shorter than a header");
    }
    for (std::size_t i = 0; i < added.size(); ++i) {
        for (std::size_t j = i + 1; j < added.size(); ++j) {
            if (added[i].key == added[j].key) {
                fail(file, "a resource is added twice");
            }
        }
    }
    // No other program may write the file meanwhile, as the game could while it runs.
#ifdef _WIN32
    std::fstream f(file, std::ios::in | std::ios::out | std::ios::binary, _SH_DENYWR);
#else
    std::fstream f(file, std::ios::in | std::ios::out | std::ios::binary);
#endif
    if (!f) {
        fail(file, "it can't be opened for writing");
    }
    const auto header = readAt(f, file, 0, kHeaderSize);
    if (header[0] != 'D' || header[1] != 'B' || header[2] != 'P' || header[3] != 'F' || u32(&header[4]) != 1) {
        fail(file, "it is not a version 1 package");
    }
    const std::uint32_t indexMajor = u32(&header[0x20]), indexMinor = u32(&header[0x3C]);
    if (indexMajor != 7 || (indexMinor != 1 && indexMinor != 2)) {
        fail(file, "its index is not version 7.1 or 7.2");
    }
    const bool high = indexMinor == 2;
    const std::uint32_t entrySize = high ? 24 : 20, recordSize = high ? 20 : 16;
    const std::uint32_t count = u32(&header[kIndexCountAt]), indexOffset = u32(&header[0x28]);
    const std::uint32_t holeCount = u32(&header[kHoleCountAt]), holeOffset = u32(&header[0x34]);
    const auto inside = [&](std::uint64_t offset, std::uint64_t size) { return offset + size <= fileSize; };
    if (std::uint64_t{count} * entrySize > kMostListBytes || std::uint64_t{holeCount} * 8 > kMostListBytes ||
        !inside(indexOffset, std::uint64_t{count} * entrySize) || (holeCount != 0 && !inside(holeOffset, std::uint64_t{holeCount} * 8))) {
        fail(file, "its index or hole list is broken");
    }
    for (const auto& r : added) {
        if (!high && r.key.instanceHigh != 0) {
            fail(file, "its index has no instance-high fields");
        }
    }

    std::vector<Entry> entries;
    entries.reserve(count);
    const auto index = readAt(f, file, indexOffset, std::uint64_t{count} * entrySize);
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint8_t* p = &index[std::size_t{i} * entrySize];
        Entry e;
        e.key = {u32(p), u32(p + 4), u32(p + 8), high ? u32(p + 12) : 0};
        e.at = {u32(p + entrySize - 8), u32(p + entrySize - 4)};
        if (!inside(e.at.offset, e.at.size)) {
            fail(file, "a resource lies outside the file");
        }
        entries.push_back(e);
    }
    std::vector<Region> listed;
    if (holeCount != 0) {
        const auto list = readAt(f, file, holeOffset, std::uint64_t{holeCount} * 8);
        for (std::uint32_t i = 0; i < holeCount; ++i) {
            listed.push_back({u32(&list[std::size_t{i} * 8]), u32(&list[std::size_t{i} * 8 + 4])});
        }
    }
    std::vector<Region> used{{0, kHeaderSize}, {indexOffset, count * entrySize}, {holeOffset, holeCount * 8}};
    for (const Entry& e : entries) {
        used.push_back(e.at);
    }
    Holes holes = usableHoles(std::move(listed), std::move(used), fileSize);
    // The space of what is replaced. It is written into only the next time, for until the new header
    // is there the file still needs it.
    Holes freed;

    // The compression directory: the key and unpacked size of each compressed resource.
    struct Record {
        ResourceKey key;
        std::uint32_t size = 0;
    };
    std::vector<Record> records;
    const auto dir = std::find_if(entries.begin(), entries.end(), [](const Entry& e) { return e.key.type == types::kDirectory; });
    std::optional<Entry> oldDir;
    if (dir != entries.end()) {
        if (dir->at.size > kMostListBytes) {
            fail(file, "its compression directory is broken");
        }
        oldDir = *dir;
        const auto bytes = readAt(f, file, dir->at.offset, dir->at.size);
        for (std::size_t p = 0; p + recordSize <= bytes.size(); p += recordSize) {
            records.push_back({{u32(&bytes[p]), u32(&bytes[p + 4]), u32(&bytes[p + 8]), high ? u32(&bytes[p + 12]) : 0},
                               u32(&bytes[p + recordSize - 4])});
        }
    }
    bool dirChanged = false;
    for (const auto& r : added) {
        if (r.key.type == types::kDirectory) {
            fail(file, "the compression directory can't be added as a resource");
        }
        const auto before = records.size();
        std::erase_if(records, [&](const Record& d) { return d.key == r.key; });
        dirChanged = dirChanged || records.size() != before;
        if (r.compressed) {
            records.push_back({r.key, r.uncompressedSize});
            dirChanged = true;
        }
        std::erase_if(entries, [&](const Entry& e) {
            if (e.key == r.key) {
                freed.add(e.at);
                return true;
            }
            return false;
        });
    }

    // Each new piece goes into the smallest hole that holds it, else at the file's end.
    std::uint64_t end = fileSize;
    std::vector<std::pair<std::uint32_t, std::vector<std::uint8_t>>> pieces;
    const auto place = [&](std::size_t size) {
        if (size <= std::numeric_limits<std::uint32_t>::max()) {
            if (const auto hole = size == 0 ? std::nullopt : holes.take(static_cast<std::uint32_t>(size))) {
                return Region{*hole, static_cast<std::uint32_t>(size)};
            }
        }
        const std::uint64_t at = size == 0 ? end : holes.takeLast(end).value_or(static_cast<std::uint32_t>(end));
        if (end > std::numeric_limits<std::uint32_t>::max() || at + size > std::numeric_limits<std::uint32_t>::max()) {
            fail(file, "it would grow past 4 GB");
        }
        end = at + size;
        return Region{static_cast<std::uint32_t>(at), static_cast<std::uint32_t>(size)};
    };
    for (const auto& r : added) {
        entries.push_back({r.key, place(r.bytes.size())});
        pieces.emplace_back(entries.back().at.offset, r.bytes);
    }
    if (dirChanged) {
        if (oldDir) {
            freed.add(oldDir->at);
            std::erase_if(entries, [](const Entry& e) { return e.key.type == types::kDirectory; });
        }
        if (!records.empty()) {
            std::vector<std::uint8_t> bytes;
            for (const auto& d : records) {
                put(bytes, d.key.type);
                put(bytes, d.key.group);
                put(bytes, d.key.instance);
                if (high) {
                    put(bytes, d.key.instanceHigh);
                }
                put(bytes, d.size);
            }
            const ResourceKey key = oldDir ? oldDir->key : ResourceKey{types::kDirectory, types::kDirectory, 0x286B1F03, 0};
            entries.push_back({key, place(bytes.size())});
            pieces.emplace_back(entries.back().at.offset, std::move(bytes));
        }
    }
    // Measured before the old index and hole list are let go, as the game does.
    const std::uint64_t unused = holes.bytes() + freed.bytes();
    const bool pack = unused < end && static_cast<float>(unused) / static_cast<float>(end - unused) > kMostHoles;
    freed.add({indexOffset, count * entrySize});
    std::vector<std::uint8_t> newIndex;
    for (const auto& e : entries) {
        put(newIndex, e.key.type);
        put(newIndex, e.key.group);
        put(newIndex, e.key.instance);
        if (high) {
            put(newIndex, e.key.instanceHigh);
        }
        put(newIndex, e.at.offset);
        put(newIndex, e.at.size);
    }
    const Region indexAt = place(newIndex.size());
    pieces.emplace_back(indexAt.offset, std::move(newIndex));
    // A hole at the end leaves the file.
    if (const auto last = holes.takeLast(end)) {
        end = *last;
    }
    freed.add({holeOffset, holeCount * 8});
    Region holesAt = place((holes.all().size() + freed.all().size()) * 8);
    for (const auto& [offset, size] : freed.all()) {
        holes.add({offset, size});
    }
    std::vector<std::uint8_t> newHoles;
    for (const auto& [offset, size] : holes.all()) {
        put(newHoles, offset);
        put(newHoles, size);
    }
    // Joining holes can leave the list shorter than its place. The rest stays unused until the file is packed.
    holesAt.size = static_cast<std::uint32_t>(newHoles.size());
    pieces.emplace_back(holesAt.offset, std::move(newHoles));

    // In file order, so the file only ever grows from its end.
    std::sort(pieces.begin(), pieces.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& [offset, bytes] : pieces) {
        f.seekp(static_cast<std::streamoff>(offset));
        f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    f.flush();
    if (!f) {
        f.close();
        std::filesystem::resize_file(file, fileSize, ec);
        fail(file, "its new resources can't be written");
    }
    // The header last: until it is written the file reads as it did.
    std::vector<std::uint8_t> fields;
    put(fields, static_cast<std::uint32_t>(entries.size()));
    put(fields, indexAt.offset);
    put(fields, indexAt.size);
    put(fields, static_cast<std::uint32_t>(holes.all().size()));
    put(fields, holes.all().empty() ? 0 : holesAt.offset);
    put(fields, holesAt.size);
    f.seekp(static_cast<std::streamoff>(kIndexCountAt));
    f.write(reinterpret_cast<const char*>(fields.data()), static_cast<std::streamsize>(fields.size()));
    f.flush();
    if (!f) {
        fail(file, "its header can't be written");
    }
    f.close();
    std::string notPacked;
    if (pack) {
        // The file is whole either way, so one that can't be packed now is left as it is.
        try {
            packFile(file);
            return {};
        } catch (const std::exception& e) {
            notPacked = "package " + file.filename().string() + " can't be packed: " + e.what();
        }
    }
    if (end < fileSize) {
        std::filesystem::resize_file(file, end, ec);
    }
    return notPacked;
}

} // namespace ts2::dbpf
