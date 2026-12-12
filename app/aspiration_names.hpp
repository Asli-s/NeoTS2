#pragma once

#include <cstdint>

namespace app {

constexpr std::uint32_t kAspirationTextGroup = 0x7F96C284;

// The text that names a Sim's aspiration level ("Solid Provider"), as table << 16 | line. `level` runs
// from 0 failure to 5 gold. 0 when there is none, as for a baby or a Sim without an aspiration.
std::uint32_t aspirationLevelName(std::int16_t lifeStage, bool woman, std::int16_t aspiration, std::int32_t level);

// The text that names an aspiration ("Family"), as table << 16 | line, 0 for none.
std::uint32_t aspirationName(std::int16_t aspiration);

} // namespace app
