#pragma once

#include "formats/scenegraph.hpp"
#include "formats/tga.hpp"
#include "scene/catalog_bins.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace ts2::scene {

// The kinds of collection Buy mode shows, by their "type" text: collection for homes, and
// communitylotcollection for community lots and hotels. A lotcollection is both.
inline constexpr std::uint32_t kHomeCollection = 0x100, kCommunityCollection = 0x400;

// An item of a collection: an object by its GUID, or a floor or wall covering by the CRC-32 of its
// GUID, which is written in lowercase hex without leading zeros for it (see coveringHash).
struct CollectionItem {
    enum class Kind : std::uint8_t { Object, Floor, Wall };
    Kind kind = Kind::Object;
    std::uint32_t id = 0;
    std::uint32_t record = 0;  // the instance of its record
    std::int32_t sortIndex = 0;
    std::filesystem::path elsewhere;  // the package its record is in, empty for the collection's own
};

// A collection of Buy mode's catalog: a package of the player's Collections folder.
struct BuyCollection {
    std::filesystem::path package;
    CatalogCollection collection;
    std::string name;  // in the game's language
    std::optional<tga::Pixels> icon;
    std::vector<CollectionItem> items;  // in the order the catalog lists them
};

std::uint32_t coveringHash(std::uint32_t guid);

// The collections of every package in `folder`. Anything that can't be read is left out. A collection
// with flag 0x10 has only the items of its own package, and others those of every package in `folder`.
std::vector<BuyCollection> readBuyCollections(const std::filesystem::path& folder);

// The places in `collections` of all of them in the game's order (see shownCollections).
std::vector<std::size_t> rankedPlaces(const std::vector<BuyCollection>& collections, const CatalogBins& bins);

// The places in `collections` of those a lot shows, in the order it shows them. The game orders them
// among every collection it knows, those of the catalog's `bins` too.
std::vector<std::size_t> shownCollections(const std::vector<BuyCollection>& collections, const CatalogBins& bins, bool communityLot);

} // namespace ts2::scene
