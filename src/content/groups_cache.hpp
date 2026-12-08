#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>

namespace ts2::content {

// The user folder's Groups.cache: the group number (0x6F000000 and up) the game gave each package
// file it has seen, which it keeps from one session to the next. A package's own resources (group
// 0xFFFFFFFF in the file) count as that group while the game runs, and some of the game's orders
// follow it. Paths are lower case with forward slashes, under "%userdatadir%/" or, for files of
// the install, "%gamedatadirN%/" (N the pack's game number, none for the base game) and the path
// under TSData.
struct GroupsCache {
    std::unordered_map<std::string, std::uint32_t> groups;

    std::optional<std::uint32_t> group(std::string_view path) const;
};

// Reads a Groups.cache file (a package holding one record 0x54535053 at version 5). Throws
// std::runtime_error for a file that can't be read.
GroupsCache readGroupsCache(std::span<const std::uint8_t> file);

// The key of a file of the install: `gameNumber` as gameNumber gives it and `underTsData` its path
// under the pack's TSData folder ("Res/NeighborhoodTemplate/F002/Characters/F002_User00005.package").
std::string installFileKey(int gameNumber, std::string_view underTsData);

} // namespace ts2::content
