#pragma once

#include "formats/dbpf.hpp"
#include "formats/scenegraph.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ts2::content {

constexpr std::uint32_t kCollectionType = 0x6C4F359D, kBinaryIndexType = 0x0C560F39;

// The object a binary index files and the collection it files it under. Newer indexes name them
// through the reference list (objectidx, binidx), older ones in fields of their own. Nullopt when
// they don't name both. Group 0xFFFFFFFF in such a field becomes `packageGroup`.
struct BinaryIndexKeys {
    scenegraph::Link object, collection;
};
std::optional<BinaryIndexKeys> binaryIndexKeys(const std::map<std::string, std::string>& properties,
                                               std::span<const scenegraph::Link> links,
                                               std::uint32_t packageGroup = 0xFFFFFFFF);

// Each household's wardrobe by family id: the outfits and mesh overlays (such as jewelry) it owns,
// in key order. These are the objects the package's binary indexes file under the household's
// collection (instance = family id). The game reads only family ids 1 to 31999 that have the
// collection. Entries that can't be read are left out.
//
// The game keeps two lists from this collection, outfits and cosmetics. Both start with every
// entry, so one list is kept here.
std::map<std::uint32_t, std::vector<scenegraph::Link>> readHouseholdWardrobes(dbpf::Package& package);

} // namespace ts2::content
