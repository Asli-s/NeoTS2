#pragma once

#include <cstdint>
#include <vector>

namespace ts2::render {

// The film grain's noise: a square of gradient noise with cells 20 texels wide and 10 high, each byte
// 128 where it adds nothing. The game makes it from a seed whose first random number isn't known, so
// its dots lie elsewhere, but they are as large, as strong and as many.
inline constexpr unsigned kFilmGrainSide = 512;
std::vector<std::uint8_t> filmGrainNoise();

} // namespace ts2::render
