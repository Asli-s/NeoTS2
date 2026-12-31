#pragma once

#include "card_sims.hpp"
#include "formats/scenegraph.hpp"
#include "scene/outfit_catalog.hpp"
#include "sim/made_wardrobe.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace app {

// A Sim without a character file, or with one that can't be read, brings nothing.
std::vector<ts2::scenegraph::Link> clothesOf(const CharacterFiles& files, std::span<const std::uint32_t> guids,
                                             const ts2::scene::OutfitCatalog& catalog);

// `catalog` must outlive the result.
ts2::sim::ProductOf productsIn(const ts2::scene::OutfitCatalog& catalog);

} // namespace app
