#pragma once

// The decorations bin's placing tool: where a held decoration stands and whether it may be placed
// there, as the game checks it on every move.

#include "formats/nhood_objects.hpp"
#include "sim/lot_move.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace ts2::sim {

// What a decoration's catalog entry allows: standing on a lot ("allowedinlot", and not
// "removeonlotplop"), standing on a road ("allowedonroad") and the ground it needs
// ("placementsurface": 0 land, 1 water, 2 either).
struct DecorationRules {
    bool allowedOnLot = true;
    bool removedByLot = false;
    bool allowedOnRoad = false;
    std::uint32_t surface = 0;
};

// Why a decoration can't be placed, numbered as the lines of the neighborhood's placing messages
// (Neighborhood strings 0x89, from 1).
enum class DecorationProblem : std::uint8_t { None = 0, OnLot = 1, OnRoad = 2, NotLand = 3, NotWater = 4 };

// The ground a decoration's model covers at `position`, turned by `angle` degrees counter-clockwise:
// the box of its model's x and y extents (x0, y0, x1, y1) turned and moved there.
std::array<float, 4> decorationBounds(const std::array<float, 4>& extents, const std::array<float, 3>& position, float angle);

// The height a decoration stands at, at world point (x, y): the ground there, raised to the sea
// level when it needs land or water (surface 0 or 1) and the ground is lower.
float decorationHeight(MoveHood& hood, float x, float y, std::uint32_t surface);

// The game's checks for a decoration at its place, in its order: lots it may not stand on, the
// ground it needs under every tile it covers, then roads its bounds touch.
DecorationProblem checkDecoration(MoveHood& hood, const nhood::PlacedRecord& decoration, const DecorationRules& rules);

// A change to a neighborhood's plants (`flora`) or decorations: a new one (`after`), one moved
// from `before` to `after`, or one removed (`before`).
struct DecorationChange {
    enum class Kind : std::uint8_t { Add, Move, Remove } kind = Kind::Add;
    bool flora = false;
    nhood::PlacedRecord before, after;
};

// Makes the changes in order. A moved or removed one is found by its type, place, bounds and turn.
// Returns how many of those were not found, as when the neighborhood changed since.
std::size_t applyDecorationChanges(nhood::ObjectsRecord& objects, const std::vector<DecorationChange>& changes);

} // namespace ts2::sim
