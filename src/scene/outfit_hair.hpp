#pragma once

#include "formats/scenegraph.hpp"
#include "scene/age_data.hpp"
#include "scene/outfit_catalog.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>

namespace ts2::scene {

// The appearance editor's hair for each outfit category, by category bit number (0 everyday ... 12
// outerwear). A Sim's hair is the last of an outfit's hair list.
using HairSlots = std::array<std::optional<scenegraph::Link>, 13>;
HairSlots hairSlots(const AgeData& data);

// Whether a hair tone (a GUID) is one of the game's own five (black, brown, blond, red, grey).
bool isStockHairTone(const std::string& tone);

// The hairs the game's Sim builder found by searching the catalog for a family, kept by family for
// the whole run, each family's in key order. The builder looks here before searching, so a run keeps
// giving a family the hair it found for it before. Its parts point into one catalog.
struct HairFamilies {
    std::map<std::string, std::set<const CatalogPart*>> found;
};

// The version of `hair` a Sim of this age data wears in outfit `category` (one category bit) with
// hair colour `tone`, as the game's Sim builder picks it. The hair itself when it fits that outfit,
// else a hair of the same family, else another hair of that colour made for that outfit. With
// `customTones` a hair of a colour the game doesn't ship counts as any colour. Nullopt when no hair
// fits the outfit at all. With `families` the hairs found before come first, and a family's hair
// found now is kept there.
std::optional<scenegraph::Link> outfitHair(const OutfitCatalog& catalog, const AgeData& data, const scenegraph::Link& hair,
                                           std::uint32_t category, const std::string& tone, bool customTones,
                                           HairFamilies* families = nullptr);

// What a Sim wears instead of `hair`, which is no longer in the catalog: a hair of the same family, else
// another of the colour `tone`, for the outfits the lost hair was made for.
std::optional<scenegraph::Link> hairInstead(const OutfitCatalog& catalog, const AgeData& data, const CatalogPart& hair,
                                            const std::string& tone);

// The appearance editor's OK: the Sim takes the hair colour `tone`, then every outfit with a hair
// slot wears its version of that slot's hair. The bald scalp (0x80) and the PlantSim skin (0x800)
// stay as they are.
void wearHairs(AgeData& data, const OutfitCatalog& catalog, const HairSlots& slots, const std::string& tone,
               HairFamilies* families = nullptr);

} // namespace ts2::scene
