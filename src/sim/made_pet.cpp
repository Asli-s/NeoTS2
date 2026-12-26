#include "sim/made_pet.hpp"

#include "sim/genetics.hpp"
#include "sim/made_person.hpp"

#include <algorithm>
#include <bit>

namespace ts2::sim {

namespace {

constexpr unsigned firstBit(int row) {
    return 1u << (2 * row);
}

constexpr unsigned secondBit(int row) {
    return 2u << (2 * row);
}

void setNumber(PetLook& look, const char* name, std::uint32_t value) {
    if (const auto at = std::ranges::find(look.ageData, name, &propset::Property::name); at != look.ageData.end()) {
        at->word = value;
    }
}

constexpr std::uint32_t petGenderFlag(int gender) {
    constexpr std::uint32_t kFemale = 1, kMale = 2;
    return gender == 1 ? kFemale : kMale;
}

} // namespace

scene::pet::Wearer petWearer(const MadePet& pet) {
    return {static_cast<std::uint32_t>(petAgeFlag(pet.age)), petGenderFlag(pet.gender), 1u << pet.species};
}

bool setPetAge(MadePet& pet, int age) {
    constexpr std::uint32_t kElder = 0x10;
    if (pet.age == age) {
        return false;
    }
    pet.age = age;
    const auto flag = static_cast<std::uint32_t>(petAgeFlag(age));
    setNumber(pet.look, "age", flag);
    pet.look.stages = {flag, kElder};
    return true;
}

bool setPetGender(MadePet& pet, int gender) {
    if (pet.gender == gender) {
        return false;
    }
    pet.gender = gender;
    setNumber(pet.look, "gender", petGenderFlag(gender));
    return true;
}

PetTrait petTrait(std::int16_t traits, int row) {
    if (row < 0 || row >= kPetTraits) {
        return PetTrait::Middle;
    }
    const unsigned bits = static_cast<std::uint16_t>(traits);
    if ((bits & firstBit(row)) != 0) {
        return PetTrait::First;
    }
    return (bits & secondBit(row)) != 0 ? PetTrait::Second : PetTrait::Middle;
}

// Every row is written again, so a row with both of its bits set is put right too.
std::int16_t withPetTrait(std::int16_t traits, int row, PetTrait choice) {
    unsigned bits = 0;
    for (int i = 0; i < kPetTraits; ++i) {
        const PetTrait trait = i == row ? choice : petTrait(traits, i);
        if (trait == PetTrait::First) {
            bits |= firstBit(i);
        } else if (trait == PetTrait::Second) {
            bits |= secondBit(i);
        }
    }
    return static_cast<std::int16_t>(bits);
}

std::int16_t nearestPetSign(std::int16_t traits) {
    constexpr std::int16_t kSigns = 12;
    const auto difference = [&](std::int16_t sign) { return std::popcount(static_cast<std::uint16_t>(traits ^ signPetValue(sign))); };
    std::int16_t nearest = 1;
    for (std::int16_t sign = 2; sign <= kSigns; ++sign) {
        if (difference(sign) < difference(nearest)) {
            nearest = sign;
        }
    }
    return nearest;
}

bool setPetSign(MadePet& pet, std::int16_t sign) {
    constexpr std::int16_t kSigns = 12;
    if (sign < 1 || sign > kSigns) {
        sign = 1;
    }
    if (pet.sign == sign) {
        return false;
    }
    pet.sign = sign;
    pet.traits = signPetValue(sign);
    return true;
}

bool setPetTraits(MadePet& pet, std::int16_t traits) {
    if (pet.traits == traits) {
        return false;
    }
    pet.traits = traits;
    pet.sign = nearestPetSign(traits);
    return true;
}

PetNameProblem petNameProblem(const std::string& name) {
    if (name.empty()) {
        return PetNameProblem::NoName;
    }
    return hasForbiddenLetter(name) ? PetNameProblem::NameLetters : PetNameProblem::None;
}

} // namespace ts2::sim
