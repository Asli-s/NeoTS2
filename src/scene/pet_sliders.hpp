#pragma once

#include "scene/catalog_bins.hpp"
#include "scene/outfit_catalog.hpp"
#include "scene/pet_parts.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace ts2::scene::pet {

struct SliderChoice {
    std::string family;
    float negativeLimit = -1.5f, positiveLimit = 1.5f;
    std::array<std::uint32_t, 2> images{};
    bool enabled = true;
    std::array<std::string, 2> tips{};
};

std::vector<SliderChoice> sliderChoices(const CatalogBins& bins, const OutfitCatalog& catalog, std::uint32_t page, const Wearer& wearer,
                                        std::uint32_t worn);

std::vector<std::string> baseShapeChoices(const CatalogBins& bins, const OutfitCatalog& catalog, const Wearer& wearer);

std::vector<const PetRecord*> bodyOptionChoices(const CatalogBins& bins, const std::vector<PetRecord>& records, std::uint32_t option,
                                                const Wearer& wearer);

} // namespace ts2::scene::pet
