#include "formats/neighbor_remap.hpp"

#include "formats/binary_reader.hpp"
#include "formats/game_hash_map.hpp"

#include <algorithm>

namespace ts2::neighbor_remap {

namespace {

void skipPairs(BinaryReader& r) {
    r.bytes(r.u32Count(8) * 8);
}

void skipList(BinaryReader& r) {
    r.bytes(r.u32Count(4) * 4);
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

NeighborRemap parse(std::span<const std::uint8_t> data) {
    BinaryReader r(data);
    NeighborRemap remap;
    remap.version = r.u32();
    if (remap.version < 1) {
        return remap;
    }
    skipPairs(r);
    if (remap.version < 2) {
        return remap;
    }
    skipPairs(r);
    skipList(r);
    skipList(r);
    skipPairs(r);
    const std::size_t count = r.u32Count(8);
    for (std::size_t i = 0; i < count; ++i) {
        const std::uint32_t from = r.u32();
        remap.neighborIds[from] = r.u32();
    }
    skipPairs(r);
    return remap;
}

} // namespace ts2::neighbor_remap
