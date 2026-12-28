#pragma once

#include "sim/cheats.hpp"

#include <optional>
#include <span>
#include <string_view>

namespace ts2::sim {

class LotSimulation;

// The lot being played as the cheats act on it.
CheatLot cheatLot(LotSimulation& simulation);

// The cheats for the selected Sim, for aging and for the lot's type and class: aging, disablePuppyKittenAging,
// bugJarTimeDecay, aspirationPoints, aspirationLevel, unlockCareerRewards, forceTwins, changeLotZoning,
// changeLotClassification and clearLotClassValue. None when the line's first word is another command.
std::optional<CheatResult> runSimCheat(std::span<const std::string_view> args, CheatLot* lot, const CheatNames& names);

} // namespace ts2::sim
