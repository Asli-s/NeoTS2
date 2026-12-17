#pragma once

#include "content/lot_outfits.hpp"
#include "scene/age_data.hpp"
#include "scene/outfit_catalog.hpp"

#include <cstdint>

namespace ts2::scene {

// The outfit category Sims wear to work, a career's uniform or a business outfit.
inline constexpr std::uint32_t kWorkOutfit = 0x400;

// Copies an outfit's part lists from category `from` to category `to`, only those of the part flags
// in `parts` (0 for all). A part `from` has no list for loses its list in `to`.
void copyOutfit(AgeData& data, std::uint32_t from, std::uint32_t to, std::uint32_t parts = 0);

// What Plan Business Outfit starts from: the Sim's own age data with a work outfit to edit. It is
// the outfit the Sim wears now, whose category is `wearing`. A Sim in its work outfit starts from the
// hair and clothes of `worn`, the business outfit it has (null for none).
AgeData businessOutfitStart(AgeData sim, std::uint32_t wearing, const AgeData* worn);

// The business outfit made of planned age data, as a lot keeps it: the clothes of the work outfit,
// the everyday hair, the hair colour, and the age, gender and species it is for.
content::LotOutfit businessOutfit(const AgeData& planned);

// Whether a business outfit is made for a Sim of these flags. One without an age, gender or species
// suits all.
bool businessOutfitSuits(const content::LotOutfit& outfit, std::uint32_t age, std::uint32_t gender, std::uint32_t species);

} // namespace ts2::scene
