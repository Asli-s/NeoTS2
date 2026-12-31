#pragma once
// Kinds of Sim the game tests for by their data.

#include "sim/clock.hpp"
#include "sim/code_source.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace ts2::sim {

// Whether a Sim of `type` is a servo: one made from the servo template while Open for Business is
// installed.
inline bool isServo(const ObjectType& type, std::span<const std::int16_t> globals) {
    constexpr std::uint32_t kServoTemplate = 0xD07B9CE9;
    constexpr std::int16_t kOpenForBusiness = 0x08;  // its Game Edition bit
    return templateGuid(type) == kServoTemplate && globals.size() > global::kGameEdition && (globals[global::kGameEdition] & kOpenForBusiness) != 0;
}

// Only while Apartment Life is installed.
inline bool isSpectralCat(std::int16_t species, std::int16_t npcType, std::span<const std::int16_t> globals) {
    constexpr std::int16_t kCat = 3, kSpectral = 66;
    constexpr std::int16_t kApartmentLife = 0x01;  // its bit in the second Game Edition global
    return species == kCat && npcType == kSpectral && globals.size() > global::kGameEditionHigh &&
           (globals[global::kGameEditionHigh] & kApartmentLife) != 0;
}

inline bool isSpectralCat(std::span<const std::int16_t> personData, std::span<const std::int16_t> globals) {
    constexpr std::size_t kSpecies = 0xBA, kNpcType = 0x9B;
    return personData.size() > kSpecies && isSpectralCat(personData[kSpecies], personData[kNpcType], globals);
}

} // namespace ts2::sim
