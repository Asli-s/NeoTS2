#pragma once

#include "formats/propset.hpp"
#include "formats/scenegraph.hpp"
#include "scene/pet_breeds.hpp"
#include "sim/character_file.hpp"
#include "sim/genetics.hpp"

#include <cstdint>
#include <map>
#include <set>
#include <span>
#include <string>
#include <vector>

namespace ts2::scene {
class Assets;
}

namespace ts2::sim {

// The look a made pet is given: its age data's properties, the skeleton they name, and the life stages
// (age flags) its file holds parts for.
struct PetLook {
    std::vector<propset::Property> ageData;
    scenegraph::Link skeleton;
    std::set<std::uint32_t> stages;
};

// Whether an outfit is for a pet of this age, gender and species. A pet made in another gets a breed's look.
bool petOutfitFits(std::span<const TemplateResource> outfit, const scene::pet::Wearer& who);

// The look of a pet made in an outfit, from every resource of the outfit object. Throws
// std::runtime_error when it has no pet's age data or parts, or leaves part of the look to be drawn
// (validparts).
PetLook outfitPetLook(std::span<const TemplateResource> outfit);

// The look of a pet made without an outfit: its breed's, at its own age (flag 8 or 16), gender and
// species (flag 2, 4 or 8), with skin tone 1 to 4 or none. Throws std::runtime_error for another age.
PetLook breedPetLook(const scene::pet::Breed& breed, const scene::pet::Wearer& pet, int skin);

// A pet's age data as the game writes it: the fields of `saved` in their order, the ones pets share
// with Sims (age, stretch, tones...) taken from `changed` when it has them, its outfit lists (category
// << 16 | part) and its skeleton. The parts and the skeleton take their places in `references`, the
// data's resource list, added at its end when it lacks them.
std::vector<propset::Property> petAgeData(std::span<const propset::Property> saved, const std::map<std::string, std::string>& changed,
                                          const std::map<std::uint32_t, std::vector<dbpf::ResourceKey>>& lists,
                                          dbpf::ResourceKey skeleton, std::vector<dbpf::ResourceKey>& references);

// The look of a puppy or kitten born with these genes, from their dominant values. Its file holds its
// grown and elder parts too. `species` is a flag as above.
PetLook bornPetLook(scene::Assets& assets, const Genome& genes, std::uint32_t gender, std::uint32_t species);

// The look of the pet a collar's picture is drawn on: a grown one with the plain coat of its species,
// wearing overlay family `collar`. `gender` and `species` are flags.
PetLook collarPictureLook(scene::Assets& assets, std::uint32_t gender, std::uint32_t species, const std::string& collar);

struct PetLookParts {
    PetLook look;
    // The number in the file's own names (see ownGroupName), and the first number to try in the
    // names of its materials (faceMaterialName), which skip the ones in `takenMaterials`.
    std::uint32_t group = 0x6F000000;
    std::uint32_t materialCounter = 0;
    std::set<std::uint64_t> takenMaterials;
};

// A made pet's whole character file: the template copy, its age data, and its face, body, fur cards,
// tail and ears built from that data at each life stage of its look, each a skin part (GZPS) with its
// model, shape, nodes, meshes and coat materials. Portraits are left out. Throws std::runtime_error
// when the look names something the catalog lacks.
dbpf::PackageImage petCharacterPackage(scene::Assets& assets, std::span<const TemplateResource> templ, const NewCharacter& character,
                                       std::span<const std::uint8_t> installedPacks, const PetLookParts& parts);

// Adds the pet's age data and its parts at each life stage of its look to a character file without any.
void addPetLook(dbpf::PackageImage& package, scene::Assets& assets, const PetLookParts& parts);

// Only what the pet is drawn from: its age data and its parts at its own age, as its character file
// has them. Throws as petCharacterPackage does.
dbpf::PackageImage petLookPackage(scene::Assets& assets, const PetLookParts& parts);

// A made pet's genes, all from its age data, each value both dominant and recessive.
Genome petGenes(scene::Assets& assets, const std::map<std::string, std::string>& ageData);
Genome petGenes(scene::Assets& assets, const PetLook& look);

} // namespace ts2::sim
