#pragma once

// The neighborhood ground the Move or Rotate Lot tool works on (see lot_move.hpp): heights, the lots
// and the objects on it, looked up the way the game's neighborhood looks them up. Used by the lot
// move, lot place, lot first entry, beach shape and decoration place code only.

#include "sim/lot_move.hpp"

#include <array>
#include <cstdint>
#include <set>
#include <vector>

namespace ts2::sim::movedetail {

// What a neighborhood object is, as the game's object queries pick kinds by bit.
enum Kind : std::uint8_t { kFlora = 1, kRoad = 2, kBridge = 4, kDecoration = 8 };

struct ObjectRef {
    Kind kind = kFlora;
    std::size_t index = 0;  // into its list in the objects record
};

struct Vertex {
    std::int32_t x = 0, y = 0;
    bool operator<(const Vertex& o) const { return x != o.x ? x < o.x : y < o.y; }
    bool operator==(const Vertex& o) const = default;
};

class Ground {
public:
    explicit Ground(MoveHood& hood);

    std::int32_t width() const { return width_; }    // tiles
    std::int32_t height() const { return height_; }  // tiles

    // A tile corner's height, 0 off the map.
    float heightAt(std::int32_t x, std::int32_t y) const;
    // Sets a corner's height and remembers it changed, for refit.
    void setHeight(std::int32_t x, std::int32_t y, float h);
    // The ground's height at a point in world units (10 a tile), on the triangle of its tile the
    // game splits along u = v. 0 off the map.
    float groundAt(float x, float y) const;
    float seaLevel() const { return hood_.terrain.seaLevel; }

    // The tiles an object covers: its bounds over 10, an edge counting the next tile only when it
    // reaches more than 0.07 of a tile into it.
    TileRect objectTiles(const std::array<float, 4>& bounds) const;
    // Objects of the given kinds whose tiles overlap `rect`, in the game's order: by blocks of 4 by 4
    // tiles row by row, each block's objects in record order, each object once.
    std::vector<ObjectRef> objectsIn(const TileRect& rect, std::uint8_t kinds) const;
    bool anyObjectIn(const TileRect& rect, std::uint8_t kinds) const { return !objectsIn(rect, kinds).empty(); }
    const std::array<float, 4>& boundsOf(const ObjectRef& o) const;
    std::uint32_t typeOf(const ObjectRef& o) const;

    // The lot whose tiles overlap `rect`, the lowest id first, leaving out lots marked as apartment
    // tenants (flag 0x10) and id 0. 0 for none.
    std::int32_t lotAt(const TileRect& rect) const;
    std::vector<std::int32_t> lotsIn(const TileRect& rect) const;
    TileRect lotRect(std::int32_t lot) const;

    // A road piece's connections, a bit per side.
    bool connected(std::size_t road, int side) const;
    // Connected on a side along x and on one along y: a corner or crossing piece.
    bool turning(std::size_t road) const;
    TileRect roadTiles(std::size_t road) const { return objectTiles(hood_.objects.roads[road].bounds); }
    // The first road piece on a tile, if any.
    std::optional<std::size_t> roadOn(std::int32_t x, std::int32_t y) const;

    // Grows a rectangle by n tiles each way, kept on the map.
    TileRect grown(TileRect r, std::int32_t n) const;

    // Drops the plants and decorations and refits the roads standing on changed ground, as the game
    // does on each height change: an object z on the ground at its position, a road's corners and
    // centre 0.4 above it.
    void refitChanged();
    void removeObject(const ObjectRef& o) { removed_.insert({o.kind, o.index}); }
    // Takes the removed plants and decorations out of the record.
    void dropRemoved();

    // Road pieces marked as already graded (the game's own mark, not saved).
    std::set<std::size_t> touched;

    MoveHood& hood() { return hood_; }
    const MoveHood& hood() const { return hood_; }

private:
    MoveHood& hood_;
    std::int32_t width_ = 0, height_ = 0;
    std::uint32_t columns_ = 0, rows_ = 0;
    std::set<Vertex> changed_;
    std::set<std::pair<Kind, std::size_t>> removed_;
};

// The road pieces in each edge row of a lot rect (see Ground::objectsIn), a side's own row.
TileRect edgeRow(int side, const TileRect& rect);

// Sets each road side group's elevation (the game's per-side elevations) from the roads in the
// lot's edge rows. With `apply`, those road pieces' corners go flat at it. False when the roads of a
// group can't agree on one.
bool roadElevations(Ground& ground, const TileRect& rect, const std::array<bool, 4>& roadSides, std::array<float, 4>& elevations, bool apply);

// The height a group of road pieces lies at (see roadElevations): where a lot touching a piece (the
// piece grown by a tile) shares corners with it, they must all be at one height, which is the
// elevation. With `given`, they must also be at `elevation` as it comes in. Without shared corners
// the elevation is the given one, else the first piece's first corner's height. False for no pieces
// or corners that differ.
bool groupElevation(const Ground& ground, const std::vector<std::size_t>& roads, float& elevation, bool given);

// Sets every corner of the road pieces to `elevation`.
void flattenRoads(Ground& ground, const std::vector<std::size_t>& roads, float elevation);

// The game's spot test before the road sides and the ground (see checkLotSpot), for `lot` (0 for a
// new empty lot). Fills the sides of the spot whose edge row is a full row of road. A beach lot may have
// corners under the sea.
bool spotFits(const Ground& ground, std::int32_t lot, const TileRect& r, bool beach, const CatalogRules& catalog, float maxSlope,
              std::array<bool, 4>& roadSides);

// Takes away the plants and decorations under a rect that a lot removes.
void clearPlants(Ground& ground, const TileRect& r, const CatalogRules& catalog);

// Grades the roads around a lot rect into it (the game's re-grade after a lot is placed).
void gradeRoadsAround(Ground& ground, const TileRect& rect);

// `talusAngle` is in degrees. `share` is the part of a drop past it that moves to the lower corner.
void smoothCorners(Ground& ground, const TileRect& r, float talusAngle, int passes, float share, bool keepNearThings);

// The height a lot's own ground corner takes for `height`: the nearest multiple of 3/16 (ties to even).
float roundCorner(double height);

// The neighborhood corner a lot stands over with its own corner (i, j), in neighborhood tiles.
Vertex lotCornerAt(const nhood::LotDescriptionRecord& lot, std::int32_t i, std::int32_t j);

// The road piece corners that must take a corner's height with it: the corner across the road.
std::vector<Vertex> roadPartners(const Ground& ground, std::size_t road, const Vertex& corner);

} // namespace ts2::sim::movedetail
