#pragma once

#include "formats/dbpf_writer.hpp"
#include "formats/propset.hpp"
#include "formats/scenegraph.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string_view>
#include <vector>

namespace ts2::sim {

// Clothes of a player's own design from the sewing machine: a pattern in three parts, each of one of
// six fabrics.
inline constexpr std::size_t kSewnParts = 3, kSewnFabrics = 6;
struct SewnClothes {
    std::uint32_t age = 8, gender = 1;  // as flags
    std::array<std::uint8_t, kSewnParts> fabrics{};
};

// The collection that lists the patterns, one outfit for each age and gender.
inline constexpr std::string_view kSewingPatterns = "custom skins ep7";

// An outfit's property set and the resources it points to.
struct OutfitRecord {
    std::vector<propset::Property> properties;
    std::vector<scenegraph::Link> links;
};

// `pattern` in the clothes' fabrics, for their age. The skin's material stays the pattern's own. Throws
// std::runtime_error for a pattern without one.
OutfitRecord sewnOutfit(OutfitRecord pattern, const SewnClothes& clothes);

// Adds the outfit to a package and returns its key, which is the pattern's with a number for the fabrics
// added. An outfit the package already holds is used again. `taken` says whether a key belongs to an
// outfit from elsewhere.
scenegraph::Link addSewnOutfit(dbpf::PackageImage& package, const scenegraph::Link& pattern, const SewnClothes& clothes, const OutfitRecord& outfit,
                               const std::function<bool(const scenegraph::Link&)>& taken);

// The same for the package `file`, which is made when missing. Throws std::runtime_error, leaving the
// file as it was, when it is broken or can't be written.
scenegraph::Link storeSewnOutfit(const std::filesystem::path& file, const scenegraph::Link& pattern, const SewnClothes& clothes,
                                 const OutfitRecord& outfit, const std::function<bool(const scenegraph::Link&)>& taken);

} // namespace ts2::sim
