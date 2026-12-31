#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace ts2::sim {

class World;
struct SimObject;

[[nodiscard]] bool isInUse(const SimObject& object);

// Slots inside slots too.
void slotContents(const World& world, const SimObject& container, std::vector<std::int16_t>& out, int depth = 0);
[[nodiscard]] std::vector<std::int16_t> directContents(const World& world, const SimObject& container);

[[nodiscard]] bool simInSlots(const World& world, std::span<const std::int16_t> parts);

inline constexpr int kCantDelete = 0x24;

// moveRefusal and deleteRefusal give the lowest placement error code that applies, 0 when the object passes.
//
// 0x26 it can't be moved, 0x27 a part is in use, 0x39 a Sim is in its slots, 0x3A something directly in its
// slots is in use.
[[nodiscard]] int moveRefusal(const World& world, const SimObject& lead, std::span<const std::int16_t> parts, bool lotKeeps);

// 0x24 it can't be deleted, 0x38 something is in its slots, or why it can't be moved. `askObject` runs the
// check tree of its User Delete function, which replaces the flag and slot tests but not the move test.
[[nodiscard]] int deleteRefusal(const World& world, const SimObject& lead, std::span<const std::int16_t> parts, bool lotKeeps,
                                const std::function<std::optional<bool>()>& askObject);

} // namespace ts2::sim
