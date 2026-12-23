#include "sim/template_lots.hpp"

#include "formats/dbpf_writer.hpp"
#include "formats/package_index_order.hpp"
#include "formats/qfs.hpp"
#include "formats/resource_types.hpp"

#include <algorithm>
#include <array>
#include <map>
#include <stdexcept>
#include <string>
#include <tuple>

namespace ts2::sim {

namespace {

constexpr std::size_t kHeaderSize = 96;
constexpr std::size_t kIndexCountAt = 0x24, kHoleCountAt = 0x30;
constexpr std::uint32_t kLocalGroup = 0xFFFFFFFF;
constexpr std::uint32_t kGuidTableInstance = 1;
constexpr std::uint32_t kGuidTableVersion = 0x55;
constexpr std::size_t kGuidTablePadding = 64;
constexpr std::array<std::uint8_t, 3> kSignature{'s', 'i', 'g'};
// The game compacts a package whose holes exceed this share of the rest of the file.
constexpr double kCompactShare = 0.15;
// Lists larger than this come only from a broken file.
constexpr std::uint64_t kMostListBytes = 64ull << 20;

[[noreturn]] void fail(const std::string& why) {
    throw std::runtime_error("template lot copy: " + why);
}

std::uint32_t u32(std::span<const std::uint8_t> data, std::size_t at) {
    return data[at] | data[at + 1] << 8 | data[at + 2] << 16 | static_cast<std::uint32_t>(data[at + 3]) << 24;
}

void put(std::vector<std::uint8_t>& out, std::uint32_t v) {
    for (int b = 0; b < 4; ++b) {
        out.push_back(static_cast<std::uint8_t>(v >> (8 * b)));
    }
}

void putAt(std::vector<std::uint8_t>& out, std::size_t at, std::uint32_t v) {
    for (int b = 0; b < 4; ++b) {
        out[at + b] = static_cast<std::uint8_t>(v >> (8 * b));
    }
}

struct Space {
    std::uint32_t at = 0, size = 0;
};

// Adds `space` to `holes` (kept by place), joining it with the holes it touches.
void addHole(std::vector<Space>& holes, Space space) {
    if (space.size == 0) {
        return;
    }
    holes.push_back(space);
    std::sort(holes.begin(), holes.end(), [](const Space& a, const Space& b) { return a.at < b.at; });
    std::vector<Space> joined;
    for (const Space& h : holes) {
        if (!joined.empty() && std::uint64_t{joined.back().at} + joined.back().size >= h.at) {
            const std::uint64_t end = std::max(std::uint64_t{joined.back().at} + joined.back().size, std::uint64_t{h.at} + h.size);
            joined.back().size = static_cast<std::uint32_t>(end - joined.back().at);
        } else {
            joined.push_back(h);
        }
    }
    holes = std::move(joined);
}

// The game's package writer's space: holes it reuses, and space freed while it writes, which it
// keeps apart until the package is saved.
class WriterSpace {
public:
    WriterSpace(std::vector<Space> holes, std::uint64_t end) : end_(end) {
        for (const Space& h : holes) {
            addHole(free_, h);
        }
    }

    // The smallest hole that fits (the first of equal ones), from its start. Without one, the last
    // hole when it reaches the end of the file, which grows, else the end of the file.
    Space allocate(std::uint32_t size) {
        std::erase_if(free_, [&](const Space& h) { return h.at >= end_; });
        Space* best = nullptr;
        for (Space& h : free_) {
            if (h.size >= size && (best == nullptr || h.size < best->size)) {
                best = &h;
            }
        }
        if (best != nullptr) {
            const Space taken{best->at, size};
            best->at += size;
            best->size -= size;
            std::erase_if(free_, [](const Space& h) { return h.size == 0; });
            return taken;
        }
        std::uint64_t at = end_;
        if (!free_.empty() && std::uint64_t{free_.back().at} + free_.back().size >= end_) {
            at = free_.back().at;
            free_.pop_back();
        }
        if (at + size > 0xFFFFFFFFull) {
            fail("the file would grow past 4 GB");
        }
        end_ = at + size;
        return {static_cast<std::uint32_t>(at), size};
    }

    void hold(Space space) { addHole(held_, space); }

    // Cuts a hole at the end off the file.
    void cutEnd() {
        if (!free_.empty() && std::uint64_t{free_.back().at} + free_.back().size >= end_) {
            end_ = free_.back().at;
            free_.pop_back();
        }
    }

    std::uint64_t holeBytes() const {
        std::uint64_t total = 0;
        for (const auto* list : {&free_, &held_}) {
            for (const Space& h : *list) {
                total += h.size;
            }
        }
        return total;
    }

    std::size_t listedHoles() const { return free_.size() + held_.size(); }

    std::vector<Space> allHoles() const {
        std::vector<Space> all = free_;
        for (const Space& h : held_) {
            addHole(all, h);
        }
        return all;
    }

    std::uint64_t end() const { return end_; }

private:
    std::vector<Space> free_, held_;
    std::uint64_t end_;
};

struct Entry {
    dbpf::ResourceKey key;
    Space at;
};

} // namespace

std::vector<std::uint8_t> writeGuidTable(const neighbor_remap::Pairs& guids) {
    neighbor_remap::Pairs sorted = guids;
    std::stable_sort(sorted.begin(), sorted.end(),
                     [](const auto& a, const auto& b) { return static_cast<std::int32_t>(a.first) < static_cast<std::int32_t>(b.first); });
    std::vector<std::uint8_t> out(kGuidTablePadding, 0);
    for (const char c : std::string("batG")) {
        out.push_back(static_cast<std::uint8_t>(c));
    }
    put(out, kGuidTableVersion);
    put(out, 0);
    put(out, static_cast<std::uint32_t>(sorted.size()));
    for (const auto& [from, to] : sorted) {
        put(out, from);
        put(out, to);
    }
    return out;
}

std::vector<std::uint8_t> copyTemplateLot(std::span<const std::uint8_t> tmpl, std::uint32_t ownGroup, const neighbor_remap::Tables& tables) {
    if (tmpl.size() < kHeaderSize || tmpl[0] != 'D' || tmpl[1] != 'B' || tmpl[2] != 'P' || tmpl[3] != 'F' || u32(tmpl, 4) != 1) {
        fail("not a version 1 package");
    }
    const std::uint32_t indexMinor = u32(tmpl, 0x3C);
    if (u32(tmpl, 0x20) != 7 || (indexMinor != 1 && indexMinor != 2)) {
        fail("its index is not version 7.1 or 7.2");
    }
    const bool high = indexMinor == 2;
    const std::uint32_t entrySize = high ? 24 : 20, recordSize = high ? 20 : 16;
    const std::uint32_t count = u32(tmpl, kIndexCountAt), indexAt = u32(tmpl, 0x28), indexSize = u32(tmpl, 0x2C);
    const std::uint32_t holeCount = u32(tmpl, kHoleCountAt), holesAt = u32(tmpl, 0x34), holesSize = u32(tmpl, 0x38);
    const auto inside = [&](std::uint64_t at, std::uint64_t size) { return at + size <= tmpl.size(); };
    if (std::uint64_t{count} * entrySize > kMostListBytes || std::uint64_t{holeCount} * 8 > kMostListBytes ||
        !inside(indexAt, std::uint64_t{count} * entrySize) || (holeCount != 0 && !inside(holesAt, std::uint64_t{holeCount} * 8)) ||
        indexSize != count * entrySize || (holeCount != 0 && holesSize != holeCount * 8)) {
        fail("its index or hole list is broken");
    }
    std::vector<Entry> entries;
    std::vector<dbpf::ResourceKey> fileOrder;
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::size_t p = indexAt + std::size_t{i} * entrySize;
        Entry e;
        e.key = {u32(tmpl, p), u32(tmpl, p + 4), u32(tmpl, p + 8), high ? u32(tmpl, p + 12) : 0};
        e.at = {u32(tmpl, p + entrySize - 8), u32(tmpl, p + entrySize - 4)};
        if (!inside(e.at.at, e.at.size)) {
            fail("a resource lies outside the file");
        }
        entries.push_back(e);
        fileOrder.push_back(e.key);
    }
    std::vector<Space> holes;
    for (std::uint32_t i = 0; i < holeCount; ++i) {
        const Space h{u32(tmpl, holesAt + i * 8), u32(tmpl, holesAt + i * 8 + 4)};
        // A hole over the header or past the end would have the copy written there.
        if (h.at < kHeaderSize || !inside(h.at, h.size)) {
            fail("its hole list is broken");
        }
        holes.push_back(h);
    }
    const auto dir = std::find_if(entries.begin(), entries.end(), [](const Entry& e) { return e.key.type == types::kDirectory; });
    if (dir == entries.end()) {
        fail("it has no compression directory");
    }
    if (dir->at.size > kMostListBytes) {
        fail("its compression directory is broken");
    }
    const dbpf::ResourceKey dirKey = dir->key;
    const Space oldDir = dir->at;
    std::map<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t>, std::uint32_t> unpacked;
    for (std::size_t p = oldDir.at; p + recordSize <= std::size_t{oldDir.at} + oldDir.size; p += recordSize) {
        unpacked[{u32(tmpl, p), u32(tmpl, p + 4), u32(tmpl, p + 8), high ? u32(tmpl, p + 12) : 0}] = u32(tmpl, p + recordSize - 4);
    }

    // The game opens the copy with the index it lists the template's resources in, then writes the
    // GUID table (once empty, then with its data), "sig" and the remap tables.
    const std::vector<std::uint8_t> remapBody = neighbor_remap::write(tables);
    const std::array<dbpf::StoredResource, 3> added{
        dbpf::storeResource({kGuidTableType, kLocalGroup, kGuidTableInstance, 0}, writeGuidTable(tables.guids)),
        dbpf::storeResource({kSignatureType, kLocalGroup, kRemapInstance, 0}, kSignature),
        dbpf::storeResource({types::kNeighborRemap, kLocalGroup, kRemapInstance, 0}, remapBody)};
    for (const auto& r : added) {
        if (std::any_of(entries.begin(), entries.end(), [&](const Entry& e) { return e.key == r.key; })) {
            fail("the template already has a resource the copy adds");
        }
    }
    const std::vector<dbpf::IndexChange> changes{
        {added[0].key, false}, {added[0].key, true}, {added[0].key, false}, {added[1].key, false},
        {added[2].key, false}, {dirKey, true},       {dirKey, false}};
    const std::vector<dbpf::ResourceKey> order = dbpf::writtenIndexOrder(dbpf::largeIndexOrder(fileOrder, ownGroup), changes);

    WriterSpace space(holes, tmpl.size());
    std::vector<std::uint8_t> out(tmpl.begin(), tmpl.end());
    const auto write = [&](Space at, std::span<const std::uint8_t> bytes) {
        if (out.size() < std::size_t{at.at} + bytes.size()) {
            out.resize(std::size_t{at.at} + bytes.size());
        }
        std::copy(bytes.begin(), bytes.end(), out.begin() + at.at);
    };
    std::map<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t>, Space> places;
    for (const Entry& e : entries) {
        places[{e.key.type, e.key.group, e.key.instance, e.key.instanceHigh}] = e.at;
    }
    for (const auto& r : added) {
        const Space at = space.allocate(static_cast<std::uint32_t>(r.bytes.size()));
        write(at, r.bytes);
        places[{r.key.type, r.key.group, r.key.instance, r.key.instanceHigh}] = at;
        if (r.compressed) {
            unpacked[{r.key.type, r.key.group, r.key.instance, r.key.instanceHigh}] = r.uncompressedSize;
        }
    }

    // Saving: the directory, the index, then the hole list, each old one kept as a hole.
    std::vector<std::uint8_t> directory;
    for (const dbpf::ResourceKey& k : order) {
        const auto it = unpacked.find({k.type, k.group, k.instance, k.instanceHigh});
        if (k.type == types::kDirectory || it == unpacked.end()) {
            continue;
        }
        put(directory, k.type);
        put(directory, k.group);
        put(directory, k.instance);
        if (high) {
            put(directory, k.instanceHigh);
        }
        put(directory, it->second);
    }
    space.hold(oldDir);
    const Space dirAt = space.allocate(static_cast<std::uint32_t>(directory.size()));
    write(dirAt, directory);
    places[{dirKey.type, dirKey.group, dirKey.instance, dirKey.instanceHigh}] = dirAt;
    const std::uint64_t holeBytes = space.holeBytes();
    if (static_cast<double>(holeBytes) > kCompactShare * static_cast<double>(space.end() - holeBytes)) {
        throw TemplateLotCompacts("template lot copy: the game would compact the copy, which is not known yet");
    }

    std::vector<std::uint8_t> index;
    for (const dbpf::ResourceKey& k : order) {
        const Space at = places.at({k.type, k.group, k.instance, k.instanceHigh});
        put(index, k.type);
        put(index, k.group);
        put(index, k.instance);
        if (high) {
            put(index, k.instanceHigh);
        }
        put(index, at.at);
        put(index, at.size);
    }
    space.hold({indexAt, indexSize});
    const Space newIndexAt = space.allocate(static_cast<std::uint32_t>(index.size()));
    write(newIndexAt, index);

    if (holeCount != 0) {
        space.hold({holesAt, holesSize});
    }
    space.cutEnd();
    const std::uint64_t endBefore = space.end();
    const std::size_t listedRoom = space.listedHoles() * 8;
    const std::vector<Space> all = space.allHoles();
    std::vector<std::uint8_t> holeList;
    for (const Space& h : all) {
        put(holeList, h.at);
        put(holeList, h.size);
    }
    Space holeListAt{};
    if (listedRoom != 0) {
        holeListAt = space.allocate(static_cast<std::uint32_t>(listedRoom));
        write(holeListAt, holeList);
    }
    // The file ends with the last bytes written: a hole list placed at the end is shorter than the
    // room it was given.
    out.resize(static_cast<std::size_t>(std::max<std::uint64_t>(endBefore, std::uint64_t{holeListAt.at} + holeList.size())));

    putAt(out, kIndexCountAt, static_cast<std::uint32_t>(order.size()));
    putAt(out, kIndexCountAt + 4, newIndexAt.at);
    putAt(out, kIndexCountAt + 8, newIndexAt.size);
    putAt(out, kHoleCountAt, static_cast<std::uint32_t>(all.size()));
    putAt(out, kHoleCountAt + 4, all.empty() ? 0 : holeListAt.at);
    putAt(out, kHoleCountAt + 8, static_cast<std::uint32_t>(holeList.size()));
    return out;
}

bool hasGuidTable(const dbpf::PackageImage& lot) {
    return std::any_of(lot.resources.begin(), lot.resources.end(), [](const dbpf::StoredResource& r) {
        return r.key.type == kGuidTableType && r.key.group == kLocalGroup && r.key.instance == kGuidTableInstance;
    });
}

dbpf::PackageImage copyTemplateLotWhole(const dbpf::PackageImage& lot, const neighbor_remap::Tables& tables) {
    // The older templates' tables, 0x50 in Open for Business, are laid out as the newest one.
    constexpr std::uint32_t kTemplateGuidTableVersion = 0x4F, kBusinessGuidTableVersion = 0x50;
    constexpr std::size_t kPairsAt = kGuidTablePadding + 16;
    dbpf::PackageImage out = lot;
    for (dbpf::StoredResource& r : out.resources) {
        if (r.key.type != kGuidTableType || r.key.group != kLocalGroup || r.key.instance != kGuidTableInstance) {
            continue;
        }
        neighbor_remap::Pairs pairs;
        const std::vector<std::uint8_t> body = r.compressed ? qfs::decompress(r.bytes) : r.bytes;
        if (body.size() < kPairsAt || !std::equal(body.begin() + kGuidTablePadding, body.begin() + kGuidTablePadding + 4, "batG")) {
            fail("its GUID table can't be read");
        }
        const std::uint32_t version = u32(body, kGuidTablePadding + 4);
        const std::uint32_t count = u32(body, kGuidTablePadding + 12);
        if ((version != kTemplateGuidTableVersion && version != kBusinessGuidTableVersion && version != kGuidTableVersion) || count > (body.size() - kPairsAt) / 8 ||
            body.size() != kPairsAt + std::size_t{count} * 8) {
            fail("its GUID table can't be read");
        }
        for (std::uint32_t i = 0; i < count; ++i) {
            pairs.emplace_back(u32(body, kPairsAt + i * 8), u32(body, kPairsAt + i * 8 + 4));
        }
        pairs.insert(pairs.end(), tables.guids.begin(), tables.guids.end());
        r = dbpf::storeResource(r.key, writeGuidTable(pairs));
    }
    std::vector<dbpf::StoredResource> added;
    if (!hasGuidTable(lot)) {
        added.push_back(dbpf::storeResource({kGuidTableType, kLocalGroup, kGuidTableInstance, 0}, writeGuidTable(tables.guids)));
    }
    added.push_back(dbpf::storeResource({kSignatureType, kLocalGroup, kRemapInstance, 0}, kSignature));
    added.push_back(dbpf::storeResource({types::kNeighborRemap, kLocalGroup, kRemapInstance, 0}, neighbor_remap::write(tables)));
    for (const dbpf::StoredResource& r : added) {
        if (std::any_of(out.resources.begin(), out.resources.end(), [&](const dbpf::StoredResource& o) { return o.key == r.key; })) {
            fail("the template already has a resource the copy adds");
        }
        out.resources.push_back(r);
        out.dataOrder.push_back(out.resources.size() - 1);
    }
    return out;
}

} // namespace ts2::sim
