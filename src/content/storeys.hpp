#pragma once

#include "content/lot.hpp"

#include <cstdint>

namespace ts2::content {

// The highest level building opens by itself, the fifth storey. A lot saved with more keeps them.
constexpr std::int32_t kHighestOpenedLevel = 4;

// Gives the lot its storeys up to `level` (0 is the ground storey, kHighestOpenedLevel the most), so
// that it can be looked at and built on. A new storey's floor lies 3 above the one below, with nothing
// built on it. False when the lot has the storey already, or its grids don't agree on its storeys.
bool openStoreysTo(Lot& lot, std::int32_t level);

} // namespace ts2::content
