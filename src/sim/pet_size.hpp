#pragma once

#include "sim/pet_file.hpp"

#include <span>
#include <string_view>

namespace ts2::sim {

struct DogSizePair {
    std::string_view largeDog, smallDog;
};
std::span<const DogSizePair> dogShapeStepPairs();
std::span<const DogSizePair> dogCollarPairs();
std::span<const DogSizePair> dogMeshOverlayPairs();

PetLook resizedLook(PetLook look, int species);

} // namespace ts2::sim
