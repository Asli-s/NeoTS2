#pragma once
// A Sim's memories: singular tokens of its inventory with flag 2 and at least 12 values.

#include "sim/inventory.hpp"

#include <cstdint>

namespace ts2::sim {

// A day passes: each memory's strength (value 10) moves by its fading (value 9) from where it
// started (value 7) towards where it ends (value 8).
void fadeMemories(Inventory& inventory);

// With more than 1000 singular tokens, drops the hidden memories that have fully faded. The last
// 100 tokens are left alone.
void dropFadedMemories(Inventory& inventory);

// The Memory Score (person data 0x36) of the memories shown: from the three best and the three worst
// as strong as they are now, and from all of them as strong as they started. Those that matter to
// the Sim's `aspiration` (person data 0x2E, a bit of value 11) count more.
std::int16_t memoryScore(const Inventory& inventory, std::int16_t aspiration);

} // namespace ts2::sim
