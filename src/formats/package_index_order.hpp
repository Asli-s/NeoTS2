#pragma once

#include "formats/dbpf_writer.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace ts2::dbpf {

// The order the game lists the resources of a package it opened with 64 or more of them. It keeps
// them by type and group, and a group of 0xFFFFFFFF counts as `ownGroup`, the group the game's
// resource manager gave the file when it first saw its path. That number depends on every package
// the game touched before in the session, so it is not in any file.
// - Each type and group pair goes into a hash map (see hashmap::Map) on type + group, in index order.
// - The pairs walked in that map's order fill a table of as many slots: a pair takes slot
//   (type + group) mod the number of pairs when it is the first to want it, and every other one
//   fills the next empty slot, taken from the earliest slot wanted by two or more, last wanter first.
// - Each pair lists its resources by instance-high, then instance.
std::vector<ResourceKey> largeIndexOrder(std::span<const ResourceKey> indexOrder, std::uint32_t ownGroup);

// The order of the index of a package the game is writing: a hash map (see hashmap::Map) on the
// instance that took `listed` in order, then each change in order.
struct IndexChange {
    ResourceKey key;
    bool erase = false;
};
std::vector<ResourceKey> writtenIndexOrder(std::span<const ResourceKey> listed, std::span<const IndexChange> changes);

} // namespace ts2::dbpf
