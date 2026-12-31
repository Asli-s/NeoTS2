#pragma once

#include <cstdint>

namespace ts2::sim {

class World;

// Scripts know the secret lots by these numbers.
enum class WitchLot { None = 0, Evil = 1, Good = 2 };

// Only the lot's name tells them apart. The game compares it exactly, case included.
WitchLot playedWitchLot(const World& world);

// The evil witches' lot always has a rainy fall and the good witches' a clear spring. The climate scripts
// take the lot's season from the neighborhood's four, so those change too, for this run only.
bool setWitchLotWeather(World& world, std::uint32_t installedPacks);

} // namespace ts2::sim
