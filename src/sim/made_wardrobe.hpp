#pragma once

#include "formats/dbpf_writer.hpp"
#include "formats/scenegraph.hpp"
#include "scene/age_data.hpp"

#include <cstdint>
#include <functional>
#include <span>
#include <vector>

namespace ts2::sim {

// Each top, bottom and whole outfit of the Sims once, in key order. Jewelry isn't included yet,
// which the game adds in every colour it comes in.
std::vector<scenegraph::Link> broughtOutfits(std::span<const scene::AgeData* const> sims);

// An outfit's "product" property, 1 for one without.
using ProductOf = std::function<std::uint32_t(const scenegraph::Link& outfit)>;

// The binary indexes are numbered on from `firstEntry`, skipping numbers in use. The first 16 outfits
// sort as 0, each later one one past the highest of its product.
void addWardrobe(dbpf::PackageImage& hood, std::int16_t household, std::span<const scenegraph::Link> outfits, std::uint32_t firstEntry,
                 const ProductOf& productOf);

} // namespace ts2::sim
