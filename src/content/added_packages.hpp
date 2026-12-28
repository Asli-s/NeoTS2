#pragma once

#include "content/install.hpp"
#include "content/resource_index.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace ts2::content {

// The packages mods add to the install, in the order the game opens them. They count as the game's own content.
[[nodiscard]] std::vector<std::filesystem::path> addedPackages(const std::vector<Product>& products);

// Those directly in Res/Catalog/`folder` and those mods added anywhere below Res/Catalog, in opening order.
[[nodiscard]] std::vector<std::filesystem::path> catalogPackages(const Product& product, std::string_view folder);

// Of two resources with one key the game takes the last.
[[nodiscard]] std::vector<std::filesystem::path> catalogPackages(const std::vector<Product>& products, std::string_view folder);

// Those directly in Res/Locale/<language>/`folder`, in opening order.
[[nodiscard]] std::vector<std::filesystem::path> languagePackages(const Product& product, std::string_view folder);

// The game opens these after all the shared ones.
[[nodiscard]] std::vector<std::filesystem::path> languageModelPackages(const std::vector<Product>& products);

[[nodiscard]] bool isLanguagePackage(const std::filesystem::path& package);

// None for a package of the game's.
[[nodiscard]] std::optional<std::uint32_t> addedPackageGroup(const std::filesystem::path& package);

// Puts the package's own group in place of 0xFFFFFFFF.
[[nodiscard]] dbpf::ResourceKey packageKey(const std::filesystem::path& package, dbpf::ResourceKey key);

// Which copy of a resource the game takes when several packages hold its key: the last one opened.
class LastCopies {
public:
    LastCopies(const std::vector<std::filesystem::path>& packages, std::span<const std::uint32_t> types);
    [[nodiscard]] bool isIn(std::size_t place, const std::filesystem::path& package, const dbpf::ResourceKey& key) const;

private:
    std::unordered_map<dbpf::ResourceKey, std::size_t, dbpf::ResourceKeyHash> places_;
};

void addInstallPackages(ResourceIndex& index, const std::vector<std::filesystem::path>& packages);

void addAddedPackages(ResourceIndex& index, const std::vector<Product>& products);

} // namespace ts2::content
