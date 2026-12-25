#pragma once

#include <cstdint>

namespace ts2::sim {

struct ObjectType;
class World;

// Whether the Rewards panel lists this object type as a career's (object definition field 0x28, bit 0x800).
// The parts of a larger object aren't listed.
bool isCareerReward(const ObjectType& type);

// The career rewards a Sim has earned are counted tokens in its own inventory, one per type.
bool hasCareerReward(World& world, std::int16_t neighbor, std::uint32_t guid);
void giveCareerReward(World& world, std::int16_t neighbor, std::uint32_t guid);

} // namespace ts2::sim
