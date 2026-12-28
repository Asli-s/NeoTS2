#pragma once

#include "sim/cheats.hpp"

#include <optional>
#include <span>
#include <string_view>

namespace ts2::sim {

// The cheats that change the lot's building or a Sim's skeleton: deleteAllWalls, deleteAllFences,
// deleteAllHalfwalls, deleteAllAwnings, deleteAllObjects <doors|windows|stairs>, roofSlopeAngle and
// individualRoofSlopeAngle <15-75>, and stretchSkeleton <0.02-50>. They answer with a LotRequest. None when the
// line's first word is another command.
std::optional<CheatResult> runBuildCheat(std::span<const std::string_view> args, const CheatLot* lot, const CheatNames& names);

} // namespace ts2::sim
