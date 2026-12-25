#pragma once

#include "sim/pet_file.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace ts2::dbpf {
class Package;
}

namespace ts2::sim {

// One layer of a pet's coat. The first is the base colour and has no marking.
struct CoatMark {
    std::string colour, marking;  // GUIDs
    std::uint32_t amount = 255;   // how strongly the marking shows
    bool operator==(const CoatMark&) const = default;
};

// The colour a new layer starts with. `species` is a flag (2 large dog, 4 small dog, 8 cat).
std::string plainCoatColour(std::uint32_t species);

// What the pet look editor changes in a pet's age data: the coat's layers, bottom first, the kind of
// fur (1 smooth, 2 shag, 4 furry, 8 flowing, 16 curly) and the collars worn.
std::vector<CoatMark> coatMarks(const PetLook& look);
void setCoatMarks(PetLook& look, const std::vector<CoatMark>& marks);
std::uint32_t furKind(const PetLook& look);
void setFurKind(PetLook& look, std::uint32_t kind);
std::vector<std::string> collars(const PetLook& look);
void setCollars(PetLook& look, const std::vector<std::string>& families);

// Gives the pet a coat of the coat bin: its layers and eye colours. The fur, shape and collar stay.
void takeCoat(PetLook& look, const std::vector<propset::Property>& coat);

// The look a pet's character file holds. None when the file isn't a pet's.
std::optional<PetLook> petLookOf(dbpf::Package& character);

// A pet's character file with its age data and every part built anew for `parts`. Its portraits
// stay. Throws std::runtime_error when the look names something the catalog lacks or the file
// can't be read.
std::vector<std::uint8_t> withPetLook(scene::Assets& assets, std::span<const std::uint8_t> characterFile, const PetLookParts& parts);

} // namespace ts2::sim
