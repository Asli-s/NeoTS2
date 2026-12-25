#pragma once

#include "content/wall_manager.hpp"
#include "sim/snap.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace ts2::sim {

// Elevator cars and shaft extensions, the objects of category 118 (object data 0x3B). Object data
// 0x67 of each tile has a bit for every side the shaft's edge runs along (1, 2, 4 and 8, as in object
// data 0x0D). The game keeps an invisible wall there that only stops light.
[[nodiscard]] bool isElevator(const SimObject& object);

// The sides of the shaft round `parts`, the tiles of one elevator, where they stand.
[[nodiscard]] std::vector<content::WallSegment> shaftSides(const World& world, std::span<const std::int16_t> parts);
// Those of them that go with the elevator. A side with an elevator on both of its tiles stays.
[[nodiscard]] std::vector<content::WallSegment> ownShaftSides(const World& world, std::span<const std::int16_t> parts);

// Whether `placed` at `at` lines up with the elevators on the storeys above and below. On each, either
// all four tiles of the shaft have one or none does. An extension also needs one below it.
[[nodiscard]] bool shaftLinesUp(const World& world, const SimObject& placed, const SnapTarget& at);

// Gives every elevator's lead tile the elevators it stands between: object data 0x50 and attribute 1
// the one above, 0x51 and attribute 0 the one below, -1 for none. The riding scripts follow them.
// `held`, the elevator in the hand or 0, is left out.
void linkElevators(World& world, std::int16_t held);
// The elevators linked above `lead`, then those below it, then `lead` itself.
[[nodiscard]] std::vector<std::int16_t> elevatorStack(const World& world, const SimObject& lead);

// The tiles of the elevators standing on the lot, and whether each opens into a room: a tile with any
// of the wall cutout bits in object data 0x45.
struct ElevatorTile {
    const SimObject* object = nullptr;
    bool opens = false;
};
[[nodiscard]] std::vector<ElevatorTile> elevatorTiles(const World& world);

} // namespace ts2::sim
