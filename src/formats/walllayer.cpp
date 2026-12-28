#include "formats/walllayer.hpp"

#include "formats/binary_reader.hpp"
#include "formats/binary_writer.hpp"

#include <array>
#include <atomic>
#include <bitset>
#include <stdexcept>
#include <string>

namespace ts2::walllayer {

namespace {

std::array<std::atomic<bool>, kFirstFenceGuid> scriptFences{};  // read on any thread

} // namespace

bool isFence(std::uint32_t type) {
    return type >= kFirstFenceGuid || type == kPicketFence || scriptFences[type].load(std::memory_order_relaxed);
}

void setScriptFences(std::span<const std::uint32_t> ids) {
    std::bitset<kFirstFenceGuid> fences;
    for (const std::uint32_t id : ids) {
        if (id < fences.size()) {
            fences.set(id);
        }
    }
    for (std::size_t id = 0; id < fences.size(); ++id) {
        scriptFences[id].store(fences.test(id), std::memory_order_relaxed);
    }
}

std::vector<Entry> parse(std::span<const std::uint8_t> data) {
    BinaryReader r(data);
    r.skip(64);
    r.u32();  // type id
    r.u32();  // version
    const auto cls = r.bytes(r.u8());
    if (std::string(cls.begin(), cls.end()) != "cWallLayer") {
        throw std::runtime_error("cWallLayer: unexpected class name");
    }
    const std::uint32_t count = r.u32();
    if (count > r.remaining() / 12) {
        throw std::runtime_error("cWallLayer: too many entries");
    }
    std::vector<Entry> entries(count);
    for (auto& e : entries) {
        e.wall = r.u32();
        e.type = r.u32();
        e.left = r.u16();
        e.right = r.u16();
    }
    return entries;
}

std::vector<std::uint8_t> write(const std::vector<Entry>& entries) {
    BinaryWriter w;
    w.recordHeader(kType, 1, "cWallLayer");
    w.count(entries.size());
    for (const Entry& e : entries) {
        w.u32(e.wall);
        w.u32(e.type);
        w.u16(e.left);
        w.u16(e.right);
    }
    return w.take();
}

} // namespace ts2::walllayer
