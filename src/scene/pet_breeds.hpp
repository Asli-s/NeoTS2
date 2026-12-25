#pragma once

#include "formats/propset.hpp"
#include "formats/scenegraph.hpp"
#include "scene/pet_parts.hpp"

#include <cstdint>
#include <filesystem>
#include <vector>

namespace ts2::scene::pet {

// A breed a pet can be made as: its age data's properties, and the skeleton they name.
struct Breed {
    std::vector<propset::Property> ageData;
    scenegraph::Link skeleton;
};

// The breeds of the user folder's PetBreeds folder for a pet of this age, gender and species, by file
// name. Only the ones in the game's own breed collection count, which leaves the locked breeds out. A
// file that can't be read is passed over.
std::vector<Breed> readBreeds(const std::filesystem::path& folder, const Wearer& wearer);

// The coats of the user folder's PetCoats folder for a pet of this age, gender and species, as the coat
// bin sorts them. Only the ones in the game's own coat collection count.
std::vector<Breed> readCoats(const std::filesystem::path& folder, const Wearer& wearer);

// The collection the breeds are listed in.
inline constexpr scenegraph::Link kBreedCollection{0x6C4F359D, 0xFF89B128, 0x2000, 0};

// Where a newly registered breed is sorted: after the ones registered before it, 0 for the first.
std::int32_t nextBreedSortIndex(const std::filesystem::path& folder);

} // namespace ts2::scene::pet
