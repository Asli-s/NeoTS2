#pragma once

#include "content/lot.hpp"
#include "formats/array3d.hpp"
#include "formats/terrain.hpp"
#include "sim/placement_walls.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace ts2::sim {

// What the placement test's tile rules read of an object: object data 8 (flags), 0x2A (placement
// flags) and 0x52.
struct PlacedFlags {
    std::uint16_t flags = 0;
    std::uint16_t placement = 0;
    std::uint16_t flags3 = 0;
    int type = 0;  // OBJD field 9, the object type
    bool postTrans = false;  // its model has a node named "post_trans", as a deck's support column does
    bool needsPoolEdge = false;
    std::uint32_t guid = 0;
};

// Whether an object that stands in for a floor (object data 0x62 bit 0) is on tile (x, y) of `level`,
// in the game's axes and levels (0 = ground).
using FloorStandIn = std::function<bool(std::int32_t level, std::int32_t x, std::int32_t y)>;

// A spot the test is asked about, in tiles on the game's axes and levels.
struct GroundSpot {
    float x = 0, y = 0;
    std::int32_t level = 0;
    // The lot's beach side on a beach lot (see content::isBeachLocation).
    std::optional<std::uint8_t> beachSide = std::nullopt;
    // The footprint of an object that spans tiles (OBJD 0x4E, or a door that keeps room), else empty.
    // All its corners must then be on the lot and level, and the first corner of each part on a floor.
    std::span<const GameRect> footprint = {};
    bool poolWater = false;    // the spot is in a pool's water
    int snowDepth = 0;         // see snowDepth
    bool onFencePost = false;  // it is a corner with the post of a fence or half wall
};

// The ground part of the game's object placement test for one object on one tile: whether the
// spot is on the lot, has a floor, is out of the water and pools, is level, and is floor or ground
// as the object allows. Positions are in tiles on the game's axes (the lot's x is a position's y),
// levels count from 0 for the ground storey.
//
// The roof rule is PlacementRoofs.
class PlacementGround {
public:
    explicit PlacementGround(const content::Lot& lot);

    // The game's placement codes for the rules the spot breaks, empty when it passes them all.
    // 2 off the lot, 3 no such storey, 0x13 a big object with a corner over nothing (none of these three
    // comes with others), 0x8F no floor, 0x91 in water, 0x90 in a pool, 0x12 not level, 0x8D on a floor
    // the object may not stand on, 0x8E on the ground it may not stand on, 0xA6 either for an object
    // that needs a beach, 0x9F, 0xA0 and 0xA1 in the beach bands, 0x7A not on a fence post, 0x2F under a
    // ceiling lower than a storey, 0x3C not on deep snow, 0x3F on deep snow, 0x3E not beside a pond.
    [[nodiscard]] std::vector<std::int16_t> codes(const PlacedFlags& object, const GroundSpot& spot, const FloorStandIn& standIn) const;

    [[nodiscard]] bool surfaceAt(std::int32_t level, std::int32_t x, std::int32_t y, int quarter) const;
    [[nodiscard]] bool flatAt(float x, float y, std::int32_t level) const { return flat(tileAt(x, y, level)); }

private:
    static constexpr unsigned kAllQuarters = 0xF;
    struct Tile {
        std::int32_t x = 0, y = 0, level = 0;
    };
    bool onLot(float x, float y) const;
    static Tile tileAt(float x, float y, std::int32_t level);
    // The code a footprint that spans tiles stops at, none when it passes.
    std::optional<std::int16_t> footprintCode(const PlacedFlags& object, const GroundSpot& spot, const FloorStandIn& standIn) const;
    bool footprintFlat(const GroundSpot& spot) const;
    bool anyCornerUnderWater(const Tile& t) const;
    // Whether the tile is dry and one that shares a side with it has a corner under water.
    bool besidePond(const Tile& t) const;
    bool validTile(const Tile& t) const;
    bool validCorner(std::int32_t x, std::int32_t y, std::int32_t level) const;
    // The floor test over all quarters of `quarters` (`all`) or any of them, needing the surface flag
    // too when `surface` is set and `all` is. Quarter k is bit k, as World::pointQuarter numbers them.
    bool floorTest(const Tile& t, bool all, bool surface, unsigned quarters = kAllQuarters) const;
    // The same, with the ground storey always counting as floored.
    bool solidFloor(const Tile& t, bool all, bool surface, unsigned quarters = kAllQuarters) const;
    // Whether an object may stand on the tile's floor: one the object needs no surface flag for, or a
    // stand-in, and no pool below those quarters.
    bool standable(const Tile& t, bool surface, const FloorStandIn& standIn, unsigned quarters = kAllQuarters) const;
    // The tile's region, when all four quarters share one, else -1.
    std::int32_t wholeRegion(const Tile& t) const;
    bool anyQuarterRegion(const Tile& t, std::int32_t a, std::int32_t b, unsigned quarters = kAllQuarters) const;
    bool cornerUnderWater(std::int32_t x, std::int32_t y, std::int32_t level) const;
    bool flat(const Tile& t) const;
    bool lowCeiling(const Tile& t, bool needFloorAbove) const;
    bool beach(std::optional<std::uint8_t> side, float x, float y, std::int32_t level, int mask) const;

    std::optional<content::WorldBounds> bounds_;
    std::int32_t firstLevel_ = 0;  // the level of grid level 0
    std::optional<array3d::Array3D> floors_, surfaces_, heights_, regions_;
    std::optional<terrain::Array2D> water_;
    std::vector<content::CurvedPoolCorner> roundCorners_;
};

} // namespace ts2::sim
