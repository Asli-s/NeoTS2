#pragma once

#include "formats/face_shape.hpp"
#include "scene/catalog_bins.hpp"
#include "scene/outfit_hair.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ts2::scene {

// The Sim templates "gamesim" collections file whose age, gender and species share a bit with the
// Sim's and whose skin tone is the Sim's, by collection, then sort index. A template comes once.
std::vector<SimTemplate> headBinTemplates(const CatalogBins& bins, std::uint32_t age, std::uint32_t gender, const std::string& skinTone);

// What picking a head gives a Sim. An outfit the template has no hair for takes its everyday hair.
struct SimHead {
    std::string name;  // the template's group in hex
    std::shared_ptr<const faceshape::FaceShape> faceShape;
    std::vector<std::string> overlays;
    std::string eyes, hairColour;
    HairSlots hairs;
};

// None, with a warning, when the template can't be read.
std::optional<SimHead> readSimHead(const SimTemplate& sim);

} // namespace ts2::scene
