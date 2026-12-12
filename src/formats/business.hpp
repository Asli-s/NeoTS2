#pragma once

#include "formats/fcns.hpp"

#include <cstdint>
#include <map>
#include <span>

namespace ts2::business {

constexpr std::uint32_t kType = 0x104F6A6E;

// Kept in the neighborhood's package, instance = lot id. Only what it is worth is read.
struct Business {
    std::int32_t rank = 0;
    std::map<std::int16_t, std::int32_t> wages;  // by neighbor id
};

// Throws for a record cut short or of a version before 3, whose layout isn't read yet.
Business parse(std::span<const std::uint8_t> data);

// Its rank and its employees' wages, each times its "BusinessRankValue_..." tuning (FCNS instance 4 of
// the global group), the fraction dropped and never below 0.
std::int32_t value(const Business& business, const fcns::Tunings* tunings);

} // namespace ts2::business
