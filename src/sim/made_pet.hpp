#pragma once

#include "sim/pet_file.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

namespace ts2::sim {

struct MadePet {
    PetLook look;
    int species = 1;
    int age = 3;
    int gender = 0;
    std::int16_t sign = 1;
    std::int16_t traits = 0;
    std::string name, bio;
};

constexpr int petAgeFlag(int age) {
    return age == 4 ? 0x10 : 8;
}
scene::pet::Wearer petWearer(const MadePet& pet);

bool setPetAge(MadePet& pet, int age);
bool setPetGender(MadePet& pet, int gender);

constexpr std::size_t kMostMembers = 8, kMostPets = 6;

// The five traits are pairs of bits in person data 0xC7, from the lowest up.
constexpr int kPetTraits = 5;
enum class PetTrait : std::uint8_t { First, Middle, Second };
PetTrait petTrait(std::int16_t traits, int row);
std::int16_t withPetTrait(std::int16_t traits, int row, PetTrait choice);

std::int16_t nearestPetSign(std::int16_t traits);

bool setPetSign(MadePet& pet, std::int16_t sign);
bool setPetTraits(MadePet& pet, std::int16_t traits);

enum class PetNameProblem : std::uint8_t { None, NoName, NameLetters };
PetNameProblem petNameProblem(const std::string& name);

} // namespace ts2::sim
