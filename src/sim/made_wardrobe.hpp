#pragma once

#include "formats/dbpf_writer.hpp"
#include "formats/scenegraph.hpp"
#include "scene/age_data.hpp"
#include "scene/outfit_catalog.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <span>
#include <vector>

namespace ts2::sim {

// Each piece once, in key order. A human brings its jewelry in every version, for all ages and both genders.
// A pet brings only collars, in the versions for its own age, gender and species.
std::vector<scenegraph::Link> broughtOutfits(std::span<const scene::AgeData* const> sims, const scene::OutfitCatalog& catalog);

// An outfit's "product" property, 1 for one without.
using ProductOf = std::function<std::uint32_t(const scenegraph::Link& outfit)>;

// The binary indexes are numbered on from `firstEntry`, skipping numbers in use. The first 16 outfits
// sort as 0, each later one one past the highest of its product.
void addWardrobe(dbpf::PackageImage& hood, std::int16_t household, std::span<const scenegraph::Link> outfits, std::uint32_t firstEntry,
                 const ProductOf& productOf);

// Files what households got since the neighborhood loaded (see World::addedToWardrobes) with the
// clothes they own already, numbered and sorted the same way. A household without a wardrobe gets one,
// and one that isn't in the package gets nothing. Gives how many pieces are new.
int addToWardrobes(dbpf::PackageImage& hood, const std::map<std::uint32_t, std::vector<scenegraph::Link>>& added, std::uint32_t firstEntry,
                   const ProductOf& productOf);

} // namespace ts2::sim
