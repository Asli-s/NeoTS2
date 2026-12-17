#include "formats/neighbor_remap.hpp"

#include "formats/binary_reader.hpp"
#include "formats/game_hash_map.hpp"

#include <algorithm>
#include <stdexcept>

namespace ts2::neighbor_remap {

namespace {

// Reads the remap tables as the game does: a number past the end reads as 0 and is not an error.
class LenientReader {
public:
    explicit LenientReader(std::span<const std::uint8_t> data) : data_(data) {}

    bool atEnd() const { return data_.size() - at_ < 4; }

    std::uint32_t u32() {
        if (atEnd()) {
            return 0;
        }
        std::uint32_t v = 0;
        for (int b = 0; b < 4; ++b) {
            v |= static_cast<std::uint32_t>(data_[at_ + static_cast<std::size_t>(b)]) << (8 * b);
        }
        at_ += 4;
        return v;
    }

    // Skips `count` entries of `words` numbers each, stopping at the end.
    void skip(std::uint64_t count, std::uint64_t words) {
        const std::uint64_t left = (data_.size() - at_) / 4;
        at_ += static_cast<std::size_t>(std::min(count * words, left) * 4);
    }

private:
    std::span<const std::uint8_t> data_;
    std::size_t at_ = 0;
};

void skipPairs(LenientReader& r) {
    r.skip(r.u32(), 2);
}

void skipList(LenientReader& r) {
    r.skip(r.u32(), 1);
}

// A table of id pairs. Pairs past the end read as 0 and 0, which the game's map holds once.
void readIds(LenientReader& r, std::unordered_map<std::uint32_t, std::uint32_t>& ids) {
    const std::uint32_t count = r.u32();
    for (std::uint32_t i = 0; i < count; ++i) {
        if (r.atEnd()) {
            ids[0] = 0;
            return;
        }
        const std::uint32_t from = r.u32();
        ids[from] = r.u32();
    }
}

void put(std::vector<std::uint8_t>& out, std::uint32_t v) {
    for (int b = 0; b < 4; ++b) {
        out.push_back(static_cast<std::uint8_t>(v >> (8 * b)));
    }
}

void putPairs(std::vector<std::uint8_t>& out, const Pairs& pairs) {
    std::vector<std::pair<std::uint32_t, std::uint32_t>> kept;
    hashmap::Map<std::uint32_t, std::uint32_t (*)(std::uint32_t)> map([](std::uint32_t key) { return key; });
    for (const auto& pair : pairs) {
        if (map.insert(pair.first)) {
            kept.push_back(pair);
        }
    }
    const std::vector<std::uint32_t> order = map.keys();
    put(out, static_cast<std::uint32_t>(order.size()));
    for (const std::uint32_t key : order) {
        const auto it = std::find_if(kept.begin(), kept.end(), [&](const auto& p) { return p.first == key; });
        put(out, key);
        put(out, it->second);
    }
}

constexpr std::uint32_t kWrittenVersion = 2;

} // namespace

std::vector<std::uint8_t> write(const Tables& tables) {
    std::vector<std::uint8_t> out;
    put(out, kWrittenVersion);
    putPairs(out, tables.lots);
    putPairs(out, tables.households);
    put(out, static_cast<std::uint32_t>(tables.sims.size()));
    for (const std::uint32_t id : tables.sims) {
        put(out, id);
    }
    put(out, 0);  // table 4, which the game leaves empty here
    putPairs(out, tables.simGuids);
    putPairs(out, tables.neighborIds);
    putPairs(out, tables.guids);
    return out;
}

namespace {

Pairs readPairs(BinaryReader& r) {
    Pairs out(r.u32Count(8));
    for (auto& [from, to] : out) {
        from = r.u32();
        to = r.u32();
    }
    return out;
}

} // namespace

std::optional<Tables> readExport(std::span<const std::uint8_t> data) {
    try {
        BinaryReader r(data);
        if (r.u32() != kWrittenVersion) {
            return std::nullopt;
        }
        Tables out;
        out.sims.resize(r.u32Count(4));
        for (std::uint32_t& id : out.sims) {
            id = r.u32();
        }
        out.others.resize(r.u32Count(4));
        for (std::uint32_t& id : out.others) {
            id = r.u32();
        }
        out.simGuids = readPairs(r);
        out.neighborIds = readPairs(r);
        out.guids = readPairs(r);
        if (r.remaining() != 0) {
            return std::nullopt;
        }
        return out;
    } catch (const std::runtime_error&) {
        return std::nullopt;
    }
}

std::vector<std::uint8_t> writeExport(const Tables& tables) {
    std::vector<std::uint8_t> out;
    put(out, kWrittenVersion);
    put(out, static_cast<std::uint32_t>(tables.sims.size()));
    for (const std::uint32_t id : tables.sims) {
        put(out, id);
    }
    put(out, static_cast<std::uint32_t>(tables.others.size()));
    for (const std::uint32_t id : tables.others) {
        put(out, id);
    }
    putPairs(out, tables.simGuids);
    putPairs(out, tables.neighborIds);
    putPairs(out, tables.guids);
    return out;
}

NeighborRemap parseExport(std::span<const std::uint8_t> data) {
    LenientReader r(data);
    NeighborRemap remap;
    remap.version = r.u32();
    if (remap.version < 1) {
        return remap;
    }
    skipList(r);
    skipList(r);
    skipPairs(r);
    if (remap.version < 2) {
        return remap;
    }
    readIds(r, remap.neighborIds);
    return remap;
}

NeighborRemap parse(std::span<const std::uint8_t> data) {
    LenientReader r(data);
    NeighborRemap remap;
    remap.version = r.u32();
    if (remap.version < 1) {
        return remap;
    }
    readIds(r, remap.lots);
    if (remap.version < 2) {
        return remap;
    }
    skipPairs(r);
    skipList(r);
    skipList(r);
    skipPairs(r);
    readIds(r, remap.neighborIds);
    return remap;
}

} // namespace ts2::neighbor_remap
