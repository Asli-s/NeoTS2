#pragma once

#include "formats/dbpf.hpp"
#include "scene/pet_breeds.hpp"
#include "sim/pet_look_edit.hpp"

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

struct BreedFile {
    std::uint32_t id = 0;
    std::int32_t sortIndex = 0;
    scenegraph::Link collection = scene::pet::kBreedCollection;
    std::string creator{};
    std::string name{};
};

std::vector<std::uint8_t> breedPackage(const scene::pet::Breed& pet, const BreedFile& file);

// Writes the breed to the user's PetBreeds folder, which is made when missing. Throws
// std::runtime_error when it can't be written.
void registerBreed(const std::filesystem::path& petBreeds, const scene::pet::Breed& pet, const std::string& name, const std::string& creator);

// What Create a Pet saves of a look. A breed keeps the shape, the coat and the fur, and a coat only the
// markings and the eyes. Neither keeps the collars. `parts` are the bits of every part the pet has, with
// the ears and tail it was given.
enum class SavedLook : std::uint8_t { Breed, Coat };
scene::pet::Breed savedLook(const PetLook& look, std::uint32_t parts, SavedLook as);

std::filesystem::path saveLook(const std::filesystem::path& folder, const PetLook& look, std::uint32_t parts, SavedLook as,
                               const std::string& name, const std::string& creator);

void nameBreed(const std::filesystem::path& file, std::uint32_t group, const std::string& name);

bool isOwnBreed(const std::filesystem::path& file);

std::filesystem::path packBreed(const std::filesystem::path& file, const std::filesystem::path& folder, const std::string& name,
                                const std::string& description);

bool deleteOwnBreed(const std::filesystem::path& folder, const std::filesystem::path& file);

} // namespace ts2::sim
