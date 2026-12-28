#pragma once

// Placing a new lot from the lots bin: a house from the lot catalog, or an empty lot of one of the
// bin's sizes. A house is placed by the Move or Rotate Lot tool's rules (lot_move.hpp), as a lot
// that has no old spot. An empty lot has rules of its own.

#include "formats/dbpf_writer.hpp"
#include "formats/lot_description.hpp"
#include "sim/lot_move.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace ts2::sim {

// One of the bin's empty lot sizes, in tiles before the road row is added.
struct EmptyLotSize {
    std::int32_t width = 0, depth = 0;
    bool beach = false;
};

// The bin's empty lot sizes by the bin's index (0 to 19, its buttons in order). The last four are
// beach lots. Empty for any other index.
std::optional<EmptyLotSize> emptyLotSize(int index);

// The tiles an empty lot takes at a spot: its size from the corner, width and depth swapped on an
// odd facing, and one more row on its facing side for the road.
TileRect emptyLotRect(const EmptyLotSize& size, const LotSpot& spot);

// The game's checks for an empty lot at a spot: those of checkLotSpot for its tiles, road row
// included, with no lot of its own, and no road on the tiles past its road row. Its road sides
// need not match anything. A beach lot may reach under the sea, and must do so at its sea side.
SpotCheck checkEmptyLotSpot(const MoveHood& hood, const EmptyLotSize& size, const LotSpot& spot, const CatalogRules& catalog, float maxSlope);

// How the ground under a new empty lot is smoothed: Neighborhood.ini's [SmoothingUnderNewLot]
// SmoothingTalusAngle (degrees) and NumberOfSmoothingPasses. These are the game's values when the
// file lacks them.
struct LotSmoothing {
    float talusAngle = 2.0f;
    int passes = 8;
};

// Places a new empty lot that checkEmptyLotSpot found fit, as the game's drop does, under `id`
// with the name and type (0 residential, 1 community) the player chose: removable plants under it
// go, its road rows go flat at their elevations, each road row just outside it goes flat (at the
// lot's elevation where it meets its front row), the roads beyond are graded into it, its ground is
// smoothed and its corner heights are rounded to the lot elevation steps. Its front is its first
// road side. The new description goes into `hood.lots` and `hood.newLots`, with no texture yet
// (see lotPaintUnder). A beach lot's sea side goes down to the sea floor before its roads are
// graded. False when the spot has no road side.
bool placeEmptyLot(MoveHood& hood, std::int32_t id, const EmptyLotSize& size, const LotSpot& spot, const std::string& name, std::uint8_t type,
                   const CatalogRules& catalog, const LotSmoothing& smoothing);

// Adds a catalog lot (its lot info, resource 0x6C589723 of a LotCatalog package) to the
// neighborhood under `id`, not yet on the map, for checkLotSpot and placeLot to place: it stands
// past the map's edge, so that no lookup finds it and placing it flattens no old spot. It is in
// `hood.newLots`, with no texture yet.
void addCatalogLot(MoveHood& hood, std::int32_t id, const nhood::LotInfoRecord& info);

// The id the game gives a new lot: the first from `next` whose lot file is not in the
// neighborhood's Lots folder, `next` then moved past it. The game starts `next` at 1 each time it
// runs. Empty when no id up to 32767 is free (lot ids are 16 bits in the neighborhood record).
std::optional<std::int32_t> newLotId(std::int32_t& next, const std::function<bool(std::int32_t)>& lotFileExists);

// A new empty lot's package: a header with no resources.
std::vector<std::uint8_t> emptyLotPackage();

// Replaces or adds a lot's installed packs record (0xEBFEE342, instance 1), which the game writes into
// every lot it saves.
void putInstalledPacks(dbpf::PackageImage& lot, std::span<const std::uint8_t> installedPacks);

// A placed catalog lot's package: the catalog package with its installed packs record (0xEBFEE342,
// instance 1) replaced and "sig" (0x45585069, instance 1) added.
dbpf::PackageImage catalogLotPackage(dbpf::PackageImage catalog, std::span<const std::uint8_t> installedPacks);

// Whether a lot other than `except` (0 for none) has the name. Capitals and small letters (a to z)
// are alike.
bool lotNameTaken(const MoveHood& hood, const std::string& name, std::int32_t except = 0);

// Renames a lot in `hood` and in its package: its description, and its string table (0x8000 + its
// id) in `language` and in US English (1). False when the lot or the table can't be written, and then
// nothing has changed.
bool renameLot(MoveHood& hood, dbpf::PackageImage& package, std::int32_t id, const std::string& name, std::uint8_t language);
bool describeLot(MoveHood& hood, dbpf::PackageImage& package, std::int32_t id, const std::string& description, std::uint8_t language);

// The bio is the second text of the string table with the family's id in the main neighborhood's package.
// The game writes the name again with it. False when the table can't be read, and then nothing has changed.
bool setHouseholdBio(dbpf::PackageImage& package, std::uint32_t family, const std::string& bio, std::uint8_t language);

// The first two texts of catalog string set 1. False when it can't be read, and then nothing has changed.
bool setNeighborhoodTexts(dbpf::PackageImage& package, const std::array<std::string, 2>& texts, std::uint8_t language);

// Person data 0x2E, by character GUID. Returns how many were written.
int giveAspirations(dbpf::PackageImage& package, const std::map<std::uint32_t, std::int16_t>& aspirations);

// Puts into a lot's package what the game packs with it: its lot info, its name and description as
// the first two texts of string table 0xA46 in `language`, and its inventory from the neighborhood.
// Empty, or why it can't.
std::string prepareLotForPack(const MoveHood& hood, const dbpf::PackageImage& hoodPackage, std::int32_t id, std::uint8_t language, dbpf::PackageImage& lot);

// Adds the new lots' records to a neighborhood's package: each one's description, its string table
// (0x8000 + its id: its name and description in language 1, replacing a table left there) and an
// empty inventory in the neighborhood record, after the others. Empty, or why it can't.
std::string writeNewLots(const MoveHood& hood, dbpf::PackageImage& package);

} // namespace ts2::sim
