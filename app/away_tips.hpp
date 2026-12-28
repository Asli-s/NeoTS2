#pragma once

#include <cstdint>
#include <string>

namespace ts2::content {
class UiData;
}

namespace app {

class LotLife;

// The UI icon flags (person data 0x34), with a pet's own.
std::uint16_t awayFlagsOf(LotLife& life, std::int16_t sim);

std::uint16_t uiIconFlags(LotLife& life, std::int16_t sim);

std::string awayText(ts2::content::UiData& data, LotLife& life, std::int16_t sim, std::uint16_t flags, bool thumbnail);

std::string moodTimeText(LotLife& life, std::int16_t sim);

// Person data 0x9F, bit 0x4: the scripts want the tip made again. Clears the bit.
bool takeTipRefresh(LotLife& life, std::int16_t sim);

} // namespace app
