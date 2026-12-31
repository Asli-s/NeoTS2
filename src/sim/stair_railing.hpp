#pragma once

#include <cstdint>

namespace ts2::sim {

// The railings of a stair piece, by the model type its object functions 0x2F (Set Model by Type) and
// 0x30 (Get Model Type) take and give: 1 none, 2 on side 0, 3 on side 1, 4 on both.

// `facing` is object data 1. Stairs of OBJD type 10 (`typeTen`) have their sides the other way round.
int railingSide(float pointerX, float pointerY, float objectX, float objectY, std::int16_t facing, bool typeTen);

// A piece that never had a model type (0) counts as having both railings for OBJD type 10, else none.
std::int16_t startingRailings(std::int16_t modelType, bool typeTen);

std::int16_t withRailing(std::int16_t modelType, int side);
std::int16_t withoutRailing(std::int16_t modelType, int side);

} // namespace ts2::sim
