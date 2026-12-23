#pragma once

#include "formats/dbpf_writer.hpp"
#include "formats/lot_description.hpp"
#include "formats/nhood_objects.hpp"
#include "formats/nhood_terrain.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>

namespace ts2::content {
struct Lot;
}

namespace ts2::sim {

// What the lots bin's Move or Rotate Lot tool reads and changes in a neighborhood's package: its
// terrain, what stands on it and its lots' descriptions, by lot id.
struct MoveHood {
    nhood::TerrainRecord terrain;
    nhood::ObjectsRecord objects;
    std::map<std::int32_t, nhood::LotDescriptionRecord> lots;
    std::set<std::int32_t> changedLots;  // descriptions to write back
    std::set<std::int32_t> newLots;      // lots added from the lots bin (see writeNewLots)
};

// Reads them from a neighborhood's package. Lot descriptions of the University templates' older
// version are upgraded as the game reads them. Empty with `why` set when a record is missing or of a
// version that can't be written.
std::optional<MoveHood> readMoveHood(const dbpf::PackageImage& hood, std::string& why);

// Puts the terrain, the objects and the changed lot descriptions back. Every other resource stays
// byte for byte.
void writeMoveHood(const MoveHood& hood, dbpf::PackageImage& package);

// Where a lot is to go: its corner tile and its quarter turn in the neighborhood.
struct LotSpot {
    std::int32_t x = 0, y = 0;
    std::uint8_t facing = 0;
};

// A rectangle of tiles [x0, x1) x [y0, y1). Its corners are the vertices x0..x1, y0..y1.
struct TileRect {
    std::int32_t x0 = 0, y0 = 0, x1 = 0, y1 = 0;
};

// The tiles a lot covers at a spot: its own width and depth, swapped when it is turned by an odd
// number of quarters from the facing it was built at.
TileRect lotRectAt(const nhood::LotDescriptionRecord& lot, const LotSpot& spot);

// What the tool finds at a spot for the lot it carries, as the game checks it on every move.
struct SpotCheck {
    bool ok = false;
    // The sides of the spot (0 -x, 1 +y, 2 +x, 3 -y) whose edge row is a full row of road. Its
    // highlight leaves these rows out of the lot and marks them as road.
    std::array<bool, 4> roadSides{};
};

// The plants and decorations a lot is placed over, by their catalog guid: whether they may stand
// on a lot (the catalog's "allowedinlot"), and whether placing a lot takes them away
// ("removeonlotplop").
struct CatalogRules {
    std::function<bool(std::uint32_t)> allowedOnLot;
    std::function<bool(std::uint32_t)> removedByLot;
};

// The game's checks for a lot at a spot: the spot lies on the map, other lots overlap it only on
// road tiles, nothing that can't stand on a lot is in it, no corner is under the sea, its ground is
// not steeper than `maxSlope` (a tangent), its edge rows are either full rows of road or have no road
// past their corners, those roads lie at one height, they match the lot's own road sides turned to
// the spot, and its ground can take the lot's heights. A beach lot may reach under the sea, and must do so
// at its sea side (see beachFits).
SpotCheck checkLotSpot(const MoveHood& hood, std::int32_t lot, const LotSpot& spot, const CatalogRules& catalog, float maxSlope);

// Places a lot that checkLotSpot found fit, as the game's drop does: its old spot's ground goes flat
// at its old elevation, removable plants under the new spot go, the road beside it goes flat at its
// new elevation and the roads beyond are graded smoothly into it, its ground takes its heights, and
// the plants and roads on changed ground follow it. The lot's description takes the spot and its
// elevation and is marked as moved. An apartment building's tenant lots move with it.
void placeLot(MoveHood& hood, std::int32_t lot, const LotSpot& spot, const CatalogRules& catalog);

// Puts the ground height at each neighborhood tile corner of a lot into the description its package
// keeps, as each save does. A lot whose description lacks them can't be moved. False when nothing
// changes or the ground doesn't have the described size.
bool putCornerHeights(dbpf::PackageImage& package, const content::Lot& lot);

namespace movedetail {

// The re-grade the game runs on a straight run of road samples: `passes` sweeps, each moving height
// from a sample to a lower neighbour (the one before, then the one after) where the drop is more
// than `talus`, by (drop - talus) * 0.3, kept within each sample's lowest and highest. Exposed for
// tests.
struct Sample {
    float height = 0, highest = 0, lowest = 0;
};
void smoothRun(std::vector<Sample>& samples, int passes, float talus);

// The game's lot elevation rounding: to the nearest multiple of 3/16.
float roundElevation(float height);

} // namespace movedetail

} // namespace ts2::sim
