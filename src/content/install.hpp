#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace ts2::content {

struct Product {
    std::string code;
    std::string name;
    int releaseOrder = 0;
    std::vector<std::filesystem::path> objectPackages;
    std::vector<std::filesystem::path> objectBundles;  // catalog bundles that hold objects
    // Packages below TSData/Res/Catalog that the game doesn't ship, such as the Color Enable Package. The game
    // reads every package there at any depth.
    std::vector<std::filesystem::path> addedPackages;
};

std::vector<Product> findProducts(const std::filesystem::path& installRoot);

bool isAddedPackage(const std::filesystem::path& path);

// For two packages of one folder. Files and folders alike go in the order Windows lists them.
bool opensBefore(const std::filesystem::path& a, const std::filesystem::path& b);

// Those without a number come first.
std::vector<Product> openingOrder(std::vector<Product> products);

// Treats every objects.package as a cumulative snapshot, so a larger one is newer. Snapshots load smallest-first, ties in release
// order, then the stuff packs' own SPObjects.package files. Catalog bundles with objects load last, as their resources win
// over the object packages' in the game. The Holiday snowman's group is also the Pets car emitter's in every later pack.
std::vector<std::filesystem::path> objectLoadOrder(const std::vector<Product>& products);

// The object packages the game reads: the newest objects.package snapshot only, then the stuff
// packs' SPObjects.package files and the catalog bundles. Resources only an older snapshot holds
// don't exist for the game, such as the stereos' own interaction tables.
std::vector<std::filesystem::path> gameObjectPackages(const std::vector<Product>& products);

// The game's mask of installed products (what scripts test with
// nGameState.IsEPInstalled): one bit per product in the order of the game's "EPsInstalled" registry
// list. The base game is bit 0, EP1 bit 1 and Mansion & Garden bit 17. Bit 12 is always set.
std::uint32_t installedPacksMask(const std::vector<Product>& products);

// The products as the game numbers them: the base game, then the packs in the order of its
// "EPsInstalled" list. Folders that aren't known packs are left out.
std::vector<Product> inGameOrder(const std::vector<Product>& products);

// The game's number for a product: 0 for the base game, then each pack's place in its
// "EPsInstalled" list, from 1. -1 for a folder that isn't a known pack.
int gameNumber(const Product& product);

// The newest product's copy of a file under TSData (e.g. "Sys/NeighborhoodTerrain.ini"). Empty when
// no product has one.
[[nodiscard]] std::optional<std::filesystem::path> newestDataFile(const std::vector<Product>& products, const std::filesystem::path& relative);

// The packages of the newest product's TSData/Res/Overrides folder, by name. Each pack ships the
// whole folder again, so older packs' copies are left out. Their object definitions replace the
// definitions of the same GUID (see IndexCodeSource::setOverridePackages).
[[nodiscard]] std::vector<std::filesystem::path> overridePackages(const std::vector<Product>& products);

} // namespace ts2::content
