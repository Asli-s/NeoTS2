#pragma once

#include "formats/propset.hpp"
#include "formats/scenegraph.hpp"
#include "scene/pet_parts.hpp"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace ts2::scene {
class OutfitRandom;
struct BuyCollection;
}

namespace ts2::scene::pet {

struct Breed {
    std::vector<propset::Property> ageData;
    scenegraph::Link skeleton;
    std::filesystem::path file{};
    std::uint32_t id = 0;
    std::uint32_t group = 0;
    std::uint32_t product = 0;
    bool custom = false;
    std::string creator{};
    std::string name{};
    std::int32_t sortIndex = 0;
    scenegraph::Link collection{};
};

std::vector<Breed> readBreeds(const std::filesystem::path& folder, const Wearer& wearer);

// The coats of the user folder's PetCoats folder for a pet of this age, gender and species, as the coat
// bin sorts them. Only the ones in the game's own coat collection count.
std::vector<Breed> readCoats(const std::filesystem::path& folder, const Wearer& wearer);
const std::vector<Breed>& keptCoats(const std::filesystem::path& folder, const Wearer& wearer);

inline constexpr scenegraph::Link kBreedCollection{0x6C4F359D, 0xFF89B128, 0x2000, 0};

inline constexpr scenegraph::Link kCoatCollection{0x6C4F359D, 0xFF89B156, 0x0FFE4000, 0};

std::int32_t nextBreedSortIndex(const std::filesystem::path& folder, const scenegraph::Link& collection = kBreedCollection);

inline constexpr std::uint32_t kBreedNameTable = 0x258;

const dbpf::IndexEntry* breedNameEntry(const dbpf::Package& package, const std::filesystem::path& file, std::uint32_t group);

} // namespace ts2::scene::pet
