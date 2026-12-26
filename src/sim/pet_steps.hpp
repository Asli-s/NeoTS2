#pragma once

#include "scene/pet_shape.hpp"
#include "sim/pet_file.hpp"

#include <optional>
#include <span>
#include <string>
#include <vector>

namespace ts2::sim {

using PetStep = scene::pet::Step;

std::vector<PetStep> petSteps(const PetLook& look);
void setPetSteps(PetLook& look, std::span<const PetStep> steps);
bool samePetSteps(const PetLook& a, const PetLook& b);

float baseShapeWeight(std::span<const PetStep> steps, const std::string& family, const std::string& regions);
bool addBaseShape(std::vector<PetStep>& steps, const std::string& family, const std::string& regions, float amount = 1);

float petSliderValue(std::span<const PetStep> steps, const std::string& family);
void addPetSlider(std::vector<PetStep>& steps, const std::string& family, float delta);

void endRegions(std::vector<PetStep>& steps);

std::vector<PetStep> savedPetSteps(std::span<const PetStep> steps);
void cleanPetSteps(PetLook& look);

struct CoatShape {
    std::string family;
    float amount = 0;
};
CoatShape coatShape(const PetLook& look);
void setCoatShape(PetLook& look, const CoatShape& shape);

} // namespace ts2::sim
