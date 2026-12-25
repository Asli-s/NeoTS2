#pragma once

#include "formats/face_shape.hpp"
#include "formats/scenegraph.hpp"
#include "scene/age_data.hpp"
#include "scene/outfit_catalog.hpp"
#include "scene/outfit_hair.hpp"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ts2::scene {

// The outfit categories a mirror sets jewelry for, all but the bald scalp (0x80), the uniform
// (0x400) and the PlantSim skin (0x800).
inline constexpr std::uint32_t kJewelryOutfits = 0x137F;

// The jewelry of each outfit category, which the age data keeps as that outfit's accessory list.
using JewelryLists = std::map<std::uint32_t, std::vector<scenegraph::Link>>;
JewelryLists jewelryLists(const AgeData& data);

// Puts `piece` in place of the one of catalog bin `bin` in each of `outfits` (category bits), or only
// takes that one off when there is no piece. A Sim wears one piece of a bin at a time.
void wearJewelry(JewelryLists& lists, const OutfitCatalog& catalog, std::uint32_t outfits, std::uint32_t bin,
                 const std::optional<scenegraph::Link>& piece);

// `piece`, or the catalog's first of its family when it isn't made for these age, gender and outfit
// category flags. Nullopt when the family has none for them.
std::optional<scenegraph::Link> jewelryFor(const OutfitCatalog& catalog, const scenegraph::Link& piece, std::uint32_t category,
                                           std::uint32_t age, std::uint32_t gender);

// Gives the age data the jewelry of the outfits a mirror sets. False when nothing changed.
bool setJewelryLists(AgeData& data, const JewelryLists& lists);

// A jewelry family and the outfit categories it is worn in.
struct WornJewelry {
    std::string family;
    std::uint32_t outfits = 0;
    scenegraph::Link piece;  // the first one listed
};

// Each family once, in the order the outfits first list it. The face is built with these, and each
// one's part shows only in its own outfits, whatever the catalog says of the piece.
std::vector<WornJewelry> wornJewelry(const OutfitCatalog& catalog, const JewelryLists& lists);

// The families without the jewelry ones. A face material lists jewelry among its overlays too, but
// the outfits' lists say what is worn.
std::vector<std::string> withoutJewelry(const OutfitCatalog& catalog, std::vector<std::string> families);

// The look picked in the appearance editor, shown by its Sim view and worn after OK.
struct AppearanceLook {
    HairSlots hairs;
    std::string hairTone;
    std::vector<std::string> faceFamilies;  // jewelry left out
    std::string faceTone;                   // colours eyebrows and facial hair
    JewelryLists jewelry;
    std::uint32_t outfit = 1;  // the category the Sim view shows
    std::shared_ptr<const faceshape::FaceShape> faceShape = nullptr;  // plastic surgery's face, null for the Sim's own

    bool operator==(const AppearanceLook&) const = default;
};

} // namespace ts2::scene
