#pragma once

#include "formats/dbpf.hpp"
#include "scene/pet_breeds.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace ts2::sim {

// The look a pet's character file holds, as the breed it can be registered as. Empty when the file
// has no pet's age data. Throws std::runtime_error for a broken file.
std::optional<scene::pet::Breed> breedOf(dbpf::Package& characterFile);

// The package of a breed the player registers: the pet's age data without its outfits, for grown and
// elder pets of either gender, its name in the game's language and its entry in the breed collection.
// `id` numbers the resources, and `sortIndex` places the breed among the others.
std::vector<std::uint8_t> breedPackage(const scene::pet::Breed& pet, const std::string& name, std::uint32_t id, std::int32_t sortIndex);

// Writes the breed to the user's PetBreeds folder, which is made when missing. Throws
// std::runtime_error when it can't be written.
void registerBreed(const std::filesystem::path& petBreeds, const scene::pet::Breed& pet, const std::string& name);

} // namespace ts2::sim
