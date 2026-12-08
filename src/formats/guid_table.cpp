#include "formats/guid_table.hpp"

#include "formats/binary_reader.hpp"

#include <stdexcept>

namespace ts2::guid_table {

namespace {

constexpr std::uint32_t kTag = 0x47746162;  // "batG"
constexpr std::size_t kPadding = 64;

} // namespace

Pairs parse(std::span<const std::uint8_t> data) {
    BinaryReader r(data);
    r.skip(kPadding);
    if (r.u32() != kTag) {
        throw std::runtime_error("guid table: bad tag");
    }
    r.u32();  // version
    r.u32();
    const std::uint32_t count = r.u32();
    // Each pair takes 8 bytes, so a count past what is left is a broken table.
    if (count > r.remaining() / 8) {
        throw std::runtime_error("guid table: count past its end");
    }
    Pairs pairs;
    pairs.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint32_t from = r.u32();
        pairs.emplace_back(from, r.u32());
    }
    return pairs;
}

std::uint32_t map(const Pairs& pairs, std::uint32_t guid) {
    std::vector<bool> used(pairs.size(), false);
    for (bool found = true; found;) {
        found = false;
        for (std::size_t i = 0; i < pairs.size(); ++i) {
            if (!used[i] && pairs[i].first == guid) {
                guid = pairs[i].second;
                used[i] = true;
                found = true;
                break;
            }
        }
    }
    return guid;
}

} // namespace ts2::guid_table
