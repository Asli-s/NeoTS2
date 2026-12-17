#pragma once

#include <cstdint>

namespace ts2::sim {

struct SnapTarget;
class CodeSource;
class Vm;
class World;

// The unseen objects Buy and Build mode leave where something was bought or sold. Their scripts call
// Sims over to look and see to the wants about buying, owning and losing objects.
constexpr std::uint32_t kComeAndSeeGuid = 0x4C859106;
constexpr std::uint32_t kComeAndSeeDeletedGuid = 0xACC53DFF;

// Makes one of them at `spot` for `object` and runs its tree "CT - Owner Object", given the object's
// id. The object must still be on the lot. Returns the new object's id, or 0 when its type is missing.
std::int16_t placeComeAndSee(World& world, Vm& vm, CodeSource& code, std::uint32_t guid, std::int16_t object, const SnapTarget& spot);

} // namespace ts2::sim
