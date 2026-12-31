#pragma once

#include "formats/face_shape.hpp"
#include "scene/buy_collections.hpp"
#include "scene/catalog_bins.hpp"
#include "scene/outfit_hair.hpp"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ts2::scene {

// The Sim templates "gamesim" collections file whose age, gender and species share a bit with the
// Sim's and whose skin tone is the Sim's, in a catalog list's order. A template comes once.
std::vector<SimTemplate> headBinTemplates(const CatalogBins& bins, std::uint32_t age, std::uint32_t gender, const std::string& skinTone);
std::vector<SimTemplate> simBinTemplates(const CatalogBins& bins, std::uint32_t age, std::uint32_t gender);

// The templates of the collection named `collection`, whatever its flags, of any skin tone.
std::vector<SimTemplate> collectionTemplates(const CatalogBins& bins, const std::string& collection, std::uint32_t age, std::uint32_t gender);

std::vector<SimTemplate> collectionTemplates(const CatalogBins& bins, const BuyCollection& collection, std::uint32_t age, std::uint32_t gender,
                                             const std::string* skinTone);
std::vector<const CatalogPart*> collectionClothes(const OutfitCatalog& catalog, const BuyCollection& collection);

// The face shape a template wears: the one plastic surgery gave it (instance 2), else its own. Null when it has none.
std::shared_ptr<const faceshape::FaceShape> templateFaceShape(const SimTemplate& sim);

// What picking a head gives a Sim. An outfit the template has no hair for takes its everyday hair.
struct SimHead {
    std::string name;  // the template's group in hex
    std::shared_ptr<const faceshape::FaceShape> faceShape;
    std::vector<std::string> overlays;
    std::string eyes, hairColour;
    HairSlots hairs;
    // For the Sim bin: tops, bodies and bottoms by age data list key (category << 16 | part).
    std::string skinTone;
    std::map<std::uint32_t, std::vector<scenegraph::Link>> clothes;
    // None when it leaves the build alone.
    std::optional<bool> fat;
};

// The build an age data's "validparts" and "fitness" give a Sim. A fit one counts as normal.
std::optional<bool> givenBuild(std::uint32_t validParts, std::uint32_t fitness);

// None, with a warning, when the template can't be read.
std::optional<SimHead> readSimHead(const SimTemplate& sim);

} // namespace ts2::scene
