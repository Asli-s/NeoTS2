#pragma once

#include "content/genetics_catalog.hpp"
#include "sim/sim_random.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ts2::sim {

// A gene of a Sim's DNA (SDNA): a dominant and a recessive value, each a catalog GUID or text.
struct Gene {
    std::string dominant, recessive;
    bool operator==(const Gene&) const = default;
};

// Genes by number: 1 hair tone, 2 skin tone alleles, 3 eye colour, 5 face (the dominant value
// lists the face regions passed on dominant, as "nose,mouth,"), 6 skin tone shown. What 4 holds is
// not known yet. The rest are a pet's (see petGenes): 7 tail, 8 ears, 9 coat flags, 10 how many coat
// layers, 11 how many shape steps, 12 and 13 coat shape and its amount, 14 second eye colour, 15 how
// many mesh overlays. Then come the lists: 1024 on the layers' colours, 2048 on their masks, 3072 on
// their amounts, 4096 on the shape steps and 5120 on the mesh overlays.
using Genome = std::map<std::uint32_t, Gene>;

constexpr std::uint32_t kHairGene = 1, kSkinAllelesGene = 2, kEyeGene = 3, kFaceGene = 5, kSkinGene = 6;
constexpr std::uint32_t kTailGene = 7, kEarGene = 8, kCoatFlagsGene = 9, kCoatLayersGene = 10, kShapeStepsGene = 11, kCoatShapeGene = 12,
                        kCoatShapeAmountGene = 13, kSecondEyeGene = 14, kMeshOverlaysGene = 15;
constexpr std::uint32_t kCoatColourGenes = 1024, kCoatMaskGenes = 2048, kCoatAmountGenes = 3072, kShapeStepGenes = 4096, kMeshOverlayGenes = 5120;
constexpr std::uint32_t kMostListGenes = 1024;  // the room between two lists

// A Sim's genome from its SDNA properties: key "n" holds gene n's dominant value, n + 0x10000000
// its recessive value. Keys that are no gene's are left out.
Genome genomeFromProperties(const std::map<std::string, std::string>& properties);

// The face regions a baby's face is blended from, in the order drawn, each from parent `a` (true)
// or `b`: nose, brow, mouth, cheek, eyes, cheekbones, jaw, ears.
using FacePicks = std::vector<std::pair<std::string, bool>>;

// The regions a Sim without saved genes passes on dominant, each followed by a comma.
std::string drawnFaceRegions(bool female, SimRandom& random);

// For a Sim without saved genes. A colour that is missing or all zeros becomes medium skin, black hair
// or the game's first eye colour.
Genome genomeFromColours(const std::string& skin, const std::string& hair, const std::string& eyes, bool female, SimRandom& random);

enum class FaceDraw { None, Birth, CreateSim };

// The genes a human baby inherits from `a` (the parent who carried it) and `b`, on the game's
// genetics random generator. `own` holds the genes it has without parents, and with FaceDraw::None it
// keeps its own face gene.
// - Genes 1-15 either parent has: one allele from each, dominant or recessive by a coin, `a` first.
// - Hair and eyes: the more dominant colour (lower "genetic") leads, a tie or unknown by a coin.
// - Skin: gene 2 keeps gene 6's alleles. Gene 6 shows a random catalog skin whose genetic value lies
//   between theirs, drawn twice. When either value is 0 nothing is blended: a parent with matching
//   skin values who passed a 0 skin leads (a coin when both or neither do), and gene 6 is that pair.
// - Genes 7-15 other than 11 keep both alleles in a random order. Genes 4 and 11 aren't given here.
// - Face regions nose, brow, mouth, eyes, jaw, ears: one only `b` passes dominant stays dominant two
//   times in three at a birth. Otherwise, and always for a child made in Create a Sim, a coin picks the
//   parent, dominant when theirs is. Gene 5 lists the dominant ones, and `facePicks` gets which parent gave each.
Genome childGenome(const Genome& a, const Genome& b, const content::GeneticsCatalog& catalog, SimRandom& random,
                   FacePicks* facePicks = nullptr, Genome own = {}, FaceDraw faces = FaceDraw::Birth);

// The genes a puppy or kitten inherits from `a` (the parent who carried it) and `b`, on the same
// generator. `species` is the species flag (2 large dog, 4 small dog, 8 cat).
// - Genes 1-15 are drawn as a human baby's, without a face.
// - Coat: each parent's dominant layers lead two times in three, its recessive ones otherwise. The
//   leading layers of both are mixed into the shown coat and the others into the hidden one: layers
//   with the same mask all come from one parent by a coin, and keep about their place in the coat.
// - Up to three layers of the shown coat then replace the hidden coat's in the same place.
// - The shape steps come from one parent, and so do the mesh overlays.
Genome petChildGenome(const Genome& a, const Genome& b, std::uint32_t species, const content::GeneticsCatalog& catalog, SimRandom& random,
                      Genome own = {});

// A Sim's personality traits by person data index: 6 outgoing, 2 nice, 5 playful, 7 neat and 3
// active, in points times 100 (0 to 1000).
constexpr std::array<std::size_t, 5> kPersonalityTraits{6, 2, 5, 7, 3};
// Person data 0x2F to 0x33 copy the personality a Sim was made with: neat, nice, active, outgoing and
// playful, in that order.
constexpr std::size_t kTraitCopies = 0x2F;
constexpr std::array<std::size_t, 5> kCopiedTraits{7, 2, 3, 6, 5};
using Personality = std::map<std::size_t, std::int16_t>;

// A baby's personality, drawn right after its genes on the same generator. The traits go in a
// random order, and each takes parent `a`'s value, parent `b`'s or a random 100 to 1000, a third of
// the time each, never more than the points left of the budget (3500 for a baby, 2500 otherwise).
// While more than 1000 points are left (any otherwise), each trait from 400 to 600 gets a random
// part of what is left on top, up to 1000, or when none is in that range every trait does.
// `parentValue(fromA, index)` gives a parent's trait.
Personality childPersonality(const std::function<std::int16_t(bool fromA, std::size_t index)>& parentValue, SimRandom& random, bool baby);

// Make a Child's person data 0xC7: each two-bit field from parent `a` or `b` by one random draw.
// It is drawn after the genes and before the personality, on the same generator.
std::int16_t mixedChildData(std::int16_t a, std::int16_t b, SimRandom& random);

// The zodiac sign (1 to 12) a personality is nearest to, as person data 0x46 holds it.
std::int16_t zodiacSign(const Personality& personality);

// What a Sim Make New Character makes takes from its zodiac sign (1 to 12, see fillMadeSimPersonData): a
// human gets the sign's own personality (each trait its points times 100), an aspiration (0x2E) by
// sign, or Grow Up (0x40) up to a child, and a pet gets the sign's value for person data 0xC7.
// Empty or 0 for a sign out of range.
Personality signPersonality(std::int16_t sign);
std::int16_t signAspiration(std::int16_t sign, std::int16_t lifeStage);
std::int16_t signPetValue(std::int16_t sign);

// The person data a Sim Make New Character makes gets from its zodiac sign, drawn 1 to 12 on the
// genetics generator: the sign (0x46), the low half of its GUID (0x58), and for a human the sign's
// personality, its trait copy (0x2F..0x33) and aspiration, for a pet 0xC7. Returns the face regions
// drawn next for its face gene (drawnFaceRegions), empty for a pet.
std::string fillMadeSimPersonData(std::span<std::int16_t> personData, std::uint32_t guid, SimRandom& random);

} // namespace ts2::sim
