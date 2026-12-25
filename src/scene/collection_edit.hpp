#pragma once

#include "scene/buy_collections.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

// Making and changing the collections of Buy mode, as its collection windows do. Each change is
// written to the collection's own package at once: beside the old file first, which it then replaces.
// All of them throw std::runtime_error when the file can't be read or written, and then neither the
// file nor the collection in memory has changed.
namespace ts2::scene {

// A new package in `folder` for a collection of `kind` (home, community or both) with no items.
// `sortIndex` is its place among the others (see nextSortIndex).
[[nodiscard]] BuyCollection makeCollection(const std::filesystem::path& folder, const std::string& name, const tga::Pixels& icon, std::uint32_t kind,
                                           std::int32_t sortIndex);

// The place after the last collection of `kind`, 0 when there is none.
[[nodiscard]] std::int32_t nextSortIndex(const std::vector<BuyCollection>& collections, const CatalogBins& bins, std::uint32_t kind);

// What a change leaves empty stays as it is.
struct CollectionChange {
    std::optional<std::string> name;  // for the game's language only
    std::optional<tga::Pixels> icon;
    std::optional<std::uint32_t> kind;
    std::optional<std::int32_t> sortIndex;
};
void changeCollection(BuyCollection& collection, const CollectionChange& change);

// Deletes the collection's package.
void deleteCollection(const BuyCollection& collection);

[[nodiscard]] bool holds(const BuyCollection& collection, CollectionItem::Kind kind, std::uint32_t id);

// Adds an item after the last one. Nothing happens when the collection already has it.
void addCollectionItem(BuyCollection& collection, CollectionItem::Kind kind, std::uint32_t id);

void removeCollectionItem(BuyCollection& collection, std::size_t place);

enum class CollectionMove : std::uint8_t { Earlier, Later, ToFront, ToBack };

// Moves the item at `place` and returns its new place, the same one when it can't go that way.
std::size_t moveCollectionItem(BuyCollection& collection, std::size_t place, CollectionMove move);

// The places in `collections` of those Buy mode's organize window lists, homes' and community lots'
// together in their order. Those that share a sort index are given one of their own, so that they can
// be moved.
[[nodiscard]] std::vector<std::size_t> organizedCollections(std::vector<BuyCollection>& collections, const CatalogBins& bins);

// The same for the collection at `place` of the list `order`, which follows the move.
std::size_t moveCollection(std::vector<BuyCollection>& collections, std::vector<std::size_t>& order, std::size_t place, CollectionMove move);

// The pictures the player keeps in `folder` for icons, by file name: bitmaps, Targas, JPEGs and PNGs.
// Files that can't be read or are too large are left out.
[[nodiscard]] std::vector<tga::Pixels> playerCollectionIcons(const std::filesystem::path& folder);

} // namespace ts2::scene
