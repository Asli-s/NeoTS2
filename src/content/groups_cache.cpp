#include "content/groups_cache.hpp"

#include "formats/dbpf.hpp"

#include <algorithm>
#include <stdexcept>

namespace ts2::content {

namespace {

constexpr std::uint32_t kRecordType = 0x54535053;
constexpr std::uint32_t kVersion = 5;
// A path or group list longer than this comes only from a broken file.
constexpr std::uint32_t kMostPathBytes = 4096, kMostGroups = 1u << 16;

[[noreturn]] void fail(const char* why) {
    throw std::runtime_error(std::string("Groups.cache: ") + why);
}

std::string lowerSlashes(std::string_view text) {
    std::string out(text);
    for (char& c : out) {
        if (c == '\\') {
            c = '/';
        } else if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

} // namespace

std::optional<std::uint32_t> GroupsCache::group(std::string_view path) const {
    const auto it = groups.find(lowerSlashes(path));
    return it == groups.end() ? std::nullopt : std::optional<std::uint32_t>{it->second};
}

GroupsCache readGroupsCache(std::span<const std::uint8_t> file) {
    dbpf::Package package(file);
    const auto& entries = package.entries();
    const auto record = std::find_if(entries.begin(), entries.end(), [](const dbpf::IndexEntry& e) { return e.key.type == kRecordType; });
    if (record == entries.end()) {
        fail("no group record");
    }
    const std::vector<std::uint8_t> data = package.read(*record);
    std::size_t at = 0;
    const auto u32 = [&]() {
        if (data.size() - at < 4) {
            fail("cut short");
        }
        const std::uint32_t v = data[at] | data[at + 1] << 8 | data[at + 2] << 16 | static_cast<std::uint32_t>(data[at + 3]) << 24;
        at += 4;
        return v;
    };
    if (data.size() < 8 || u32() != kVersion) {
        fail("not version 5");
    }
    const std::uint32_t count = u32();
    GroupsCache cache;
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint32_t length = u32();
        if (length > kMostPathBytes || data.size() - at < length) {
            fail("a path is broken");
        }
        const std::string path(data.begin() + static_cast<std::ptrdiff_t>(at), data.begin() + static_cast<std::ptrdiff_t>(at + length));
        at += length;
        u32();  // a time stamp
        const std::uint32_t group = u32();
        const std::uint32_t more = u32();
        if (more > kMostGroups || (data.size() - at) / 4 < more) {
            fail("a group list is broken");
        }
        at += std::size_t{more} * 4;
        cache.groups[lowerSlashes(path)] = group;
    }
    return cache;
}

std::string installFileKey(int gameNumber, std::string_view underTsData) {
    const std::string number = gameNumber > 0 ? std::to_string(gameNumber) : std::string{};
    return "%gamedatadir" + number + "%/" + lowerSlashes(underTsData);
}

} // namespace ts2::content
