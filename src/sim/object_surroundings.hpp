#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace ts2::sim {

class CodeSource;
class World;
struct SimObject;

// What an object tells its neighbors, and takes from them, as it comes to a spot, turns or leaves.
// Counters read the walls around them to pick their shape, and a table top whose tile has a seat
// facing it gets a bit its scripts read.

// A tile by its x, y and level (1 = ground).
struct TileSpot {
    int x = 0, y = 0;
    std::int32_t level = 1;

    bool operator==(const TileSpot&) const = default;
};

// How the object functions (OBJf entries) below are run. Each may delete or move objects.
struct FunctionRunner {
    std::function<void(std::int16_t id, std::uint16_t entry)> function;
    std::function<void(std::int16_t id)> placement;  // Placement (9) with the Room Changed after it
};

// Object data 5, the walls on the object's tile as it faces: bits 0x01 to 0x08 for its sides, 0x40 and
// 0x80 for the diagonals, and below the ground 0x10 and 0x20 for two sides of the tile above.
// The high byte stays as it was.
std::int16_t wallAdjacency(const World& world, const SimObject& object);

// Sets object data 5 and runs Wall Adjacency Changed (OBJf 6) when it changed. Only an object that has
// the function is looked at, unless `always` is set.
void updateWallAdjacency(World& world, CodeSource& code, std::int16_t id, const FunctionRunner& run, bool always = false);

// The tile `object` faces when it can be sat on (it has the Sit function, OBJf 0x1A) and stands on the
// lot, facing a side of its tile.
std::optional<TileSpot> tileSatAt(CodeSource& code, const SimObject& object);

// Sets object data 8 bit 0x100 on everything on `spot`, in slots too, when a seat on one of the four tiles
// beside it faces it, and clears it otherwise. An eating surface (OBJf 0x19) whose bit changed runs
// Placement again.
void updateSeatFacing(World& world, CodeSource& code, const TileSpot& spot, const FunctionRunner& run);

// The object and, for one of several tiles, its other parts.
std::vector<std::int16_t> objectAndParts(const World& world, const SimObject& object);

// Call once the objects `ids` have left the lot or as they are about to move: clears their bit 0x100
// and returns the tiles their seats faced, to be updated after the move.
std::vector<TileSpot> leaveSeatTiles(World& world, CodeSource& code, const std::vector<std::int16_t>& ids);

// After the objects `ids` came to a spot or turned: the tiles in `left`, their own tiles and those
// their seats face are updated, then their walls.
void settleSurroundings(World& world, CodeSource& code, const std::vector<std::int16_t>& ids, const std::vector<TileSpot>& left,
                        const FunctionRunner& run);

} // namespace ts2::sim
