#pragma once

#include "content/lot.hpp"

#include <cstdint>

namespace ts2::content {

// The highest level building opens by itself, the fifth storey. A lot saved with more keeps them.
// A roof on it opens one more.
constexpr std::int32_t kHighestOpenedLevel = 4;
// The original has no end. A lot's rooms, floors and light are worked out for 16 storeys: these 14, one
// below the ground for pools and one a roof opens.
constexpr std::int32_t kHighestAllowedLevel = 13;

// Gives the lot its empty storeys up to `level`, at most `highest`. False when it has the storey
// already, or its grids don't agree on its storeys.
bool openStoreysTo(Lot& lot, std::int32_t level, std::int32_t highest = kHighestOpenedLevel);

// Gives a lot that starts at the ground storey the storey pools are dug in, 3 below the ground at every
// corner. False when the lot has it already, or its grids don't agree on its storeys.
bool openStoreyBelow(Lot& lot);
// Whether the lot has a storey below the ground with no floor, wall or platform on it.
bool storeyBelowEmpty(const Lot& lot);
// Takes an empty storey below the ground away again.
void closeStoreyBelow(Lot& lot);

} // namespace ts2::content
