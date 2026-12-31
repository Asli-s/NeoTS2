#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <vector>

namespace ts2::sim {

struct SimObject;
class World;

// A Sim as the lot's file has it, before its neighbor's present values replace these.
struct SimAsSaved {
    bool ofHousehold = false;  // Person Type (person data 0x20) 0
    int stage = 0;
};
std::map<std::int16_t, SimAsSaved> simsAsSaved(const World& world);

// 0 baby to 5 elder, from person data 0x3A. A young adult counts as an adult.
int stageOf(std::int16_t age);

// Gives the played household's Sims Person Type 0, so one who joined it elsewhere is no visitor here.
void countInHousehold(World& world);

// The Sims in the lot's file who moved away, went to the family bin, belong to another lot or changed life
// stage since. Only Sims `hasCharacterFile` accepts count, and none on a trip to a lot the household owns.
std::vector<std::int16_t> simsWhoLeft(const World& world, const std::map<std::int16_t, SimAsSaved>& saved,
                                      const std::function<bool(const SimObject&)>& hasCharacterFile);

} // namespace ts2::sim
