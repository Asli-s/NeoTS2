#pragma once

#include "content/nhood_catalog.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/nhood_paint_rules.hpp"
#include "scene/beach_sea_bed.hpp"
#include "scene/neighborhood_scene.hpp"
#include "scene/scene.hpp"
#include "sim/lot_move.hpp"
#include "sim/lot_place.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <future>
#include <map>
#include <memory>
#include <string>
#include <optional>
#include <set>
#include <vector>

namespace app {

// The tunables the tool reads from the newest Neighborhood.ini, [LotPlopTunables], and the smoothing
// under a new empty lot from [SmoothingUnderNewLot].
struct LotPlopTunables {
    float maxSlope = 30;          // MaxLotSlope, degrees (the game's default without the key)
    float highlightOffset = 3.0f;  // HighlightOffsetAboveTerrain (the game's default without the key)
    ts2::sim::LotSmoothing smoothing;
};
LotPlopTunables readLotPlopTunables(const std::filesystem::path& install);

// The lots bin's Move or Rotate Lot tool: the lot it carries and where it would go.
struct MoveLotTool {
    // What the tool reads once, on another thread from when it is first chosen: the neighborhood
    // object catalog, the tunables and the ground's paint rules (none without NeighborhoodTerrain.ini).
    struct Data {
        std::map<std::uint32_t, ts2::content::NeighborhoodObjectType> catalog;
        LotPlopTunables tunables;
        std::optional<ts2::nhood::PaintRules> paints;
    };
    std::shared_future<std::shared_ptr<const Data>> data;
    // The neighborhood's package as last read or written by a move, kept while the file is unchanged,
    // so that a pick-up doesn't read it again.
    struct ReadHood {
        std::filesystem::path file;
        std::filesystem::file_time_type written;
        ts2::dbpf::PackageImage package;
        ts2::sim::MoveHood hood;
    };
    std::optional<ReadHood> read;
    // What placing a lot on another thread brings back: the problem met (empty when it was saved),
    // the neighborhood as written, its ground painted again (none when the scene must be built
    // again to show it) and the plants and decorations that moved or were taken away.
    struct Placed {
        std::string problem;
        std::optional<ReadHood> read;
        std::optional<ts2::scene::GroundRepaint> ground;
        std::vector<ts2::scene::BeachLot> beachLots;  // those the ground was repainted with
        bool night = false;  // the ground's light map is the night one
        struct Plant {
            std::array<float, 3> from{};
            std::array<float, 4> bounds{};
            std::optional<float> z;  // its new height, none when it was taken away
        };
        std::vector<Plant> plants;
        // A new lot's parts, made to be added to the scene shown (see ts2::scene::addPlacedLot).
        struct Added {
            ts2::scene::PaintedTerrain parts;
            ts2::scene::Scene scene;
            ts2::scene::AddedLot lot;
        };
        std::optional<Added> added;
    };
    // The lot being placed, and its placing.
    std::int32_t placing = 0;
    std::future<Placed> saved;
    // A moved lot's neighborhood being written after it is shown. Gives the problem met, empty when
    // saved. `read` holds what it writes.
    std::future<std::string> writing;
    std::uint32_t cursor = 0;  // the cursor the tool shows over the neighborhood
    std::map<std::uint32_t, bool> movable;  // by lot id: whether its package is there to move it
    ts2::dbpf::PackageImage package;  // the neighborhood's package as read at the pick-up
    std::uint32_t hover = 0;  // the movable lot under the mouse, 0 for none
    bool pressed = false;     // the left button went down over that lot
    std::optional<ts2::sim::MoveHood> hood;  // read when a lot is picked up
    std::int32_t lot = 0;                    // the carried lot, 0 for none
    ts2::sim::LotSpot spot;
    bool ok = false;
    // A press while carrying turns the lot by the direction the mouse is dragged from this point
    // (world x and y). The lot stays on its tiles meanwhile.
    std::optional<std::array<float, 2>> turnFrom;
    // How far the carried lot's imposter has been moved from where the scene was built with it.
    ts2::scene::Transform moved;
    // The tool's materials in the neighborhood's scene: the house rect good and bad, the road strips
    // good and bad, and the front arrow. -1 until made.
    std::array<int, 5> materials{-1, -1, -1, -1, -1};
    int mesh = -1, instance = -1;  // the ghost's mesh and instance, -1 until made
};

// The lots bin's placing of a new lot: a house from the lot catalog, or an empty lot of one of the
// bin's sizes, carried until it is dropped where it fits and named.
struct PlaceLotTool {
    std::filesystem::path catalogLot;                // a house's catalog package, empty for an empty lot
    bool household = false;                          // the house holds its household, which joins with it
    bool specialty = false;                          // a specialty lot's template
    std::set<std::uint32_t> householdObjects;        // the objects its Sims' inventories name that the game has
    std::optional<ts2::sim::EmptyLotSize> size;      // an empty lot's size
    std::optional<ts2::sim::MoveHood> hood;          // the neighborhood, a carried house in it past the map's edge
    ts2::dbpf::PackageImage package;                 // the neighborhood's package as read
    std::int32_t id = 0;                             // the id the new lot takes
    std::int32_t nextId = 0;                         // the next id to try once it is placed
    ts2::sim::LotSpot spot;
    bool ok = false;
    std::optional<std::array<float, 2>> turnFrom;    // see MoveLotTool
    bool asking = false;                             // dropped where it fits, its dialog open
    std::future<MoveLotTool::Placed> saved;          // its placing and save, on another thread
    std::int32_t placing = 0;                        // the id being saved
    std::uint32_t cursor = 0;                        // the cursor shown over the neighborhood
    bool imposterShown = false;                      // the house's imposter is in the neighborhood's
    ts2::scene::Transform moved;                     // how far it has been moved from where it was added
    bool carrying() const { return hood.has_value() && !asking; }
};

// Reads a neighborhood's package and what the tools change in it, from `tool.read` while the file
// is unchanged. False with `why` set when it can't be read.
bool readHoodOnce(MoveLotTool& tool, const std::filesystem::path& file, ts2::dbpf::PackageImage& package, std::optional<ts2::sim::MoveHood>& hood,
                  std::string& why);

// The neighborhood object catalog's rules for the plants and decorations under a placed lot.
ts2::sim::CatalogRules catalogRules(const std::map<std::uint32_t, ts2::content::NeighborhoodObjectType>& types);
// The neighborhood's terrain and roads as a placing left them, as the neighborhood scene reads them.
ts2::nhood::Terrain sceneTerrain(const ts2::nhood::TerrainRecord& r);
std::vector<ts2::nhood::RoadTile> sceneRoads(const ts2::nhood::ObjectsRecord& objects);

// `built` is what the shown ground was made with.
void repaintPlaced(MoveLotTool::Placed& out, const ts2::sim::MoveHood& hood, ts2::scene::PaintedTerrain built, const ts2::nhood::PaintRules& paints,
                   const ts2::scene::NeighborhoodLight& light, bool night, bool deepenSea);

// The plants and decorations a placing moved or removed, from the lists before and after it.
void plantChanges(const std::vector<ts2::nhood::PlacedRecord>& before, const std::vector<ts2::nhood::PlacedRecord>& after,
                  std::vector<MoveLotTool::Placed::Plant>& out);

// The quarter turn a drag from (x0, y0) to (x1, y1) in the world asks for, as the game rounds it.
// None while the drag is shorter than 16 (x and y distance added).
std::optional<std::uint8_t> facingFromDrag(float x0, float y0, float x1, float y1);

// The cursor that shows the carried lot's turn while it is turned.
std::uint32_t turnCursor(std::uint8_t facing);

// Where a lot's imposter goes at a spot (as the neighborhood scene places it): turned by the spot's
// facing less the one it was built with, its corner on the spot's tiles, at `elevation`.
ts2::scene::Transform imposterPlace(const ts2::nhood::LotDescriptionRecord& lot, const ts2::sim::LotSpot& spot, float elevation);

// The height a carried lot's imposter stands at: the highest ground corner of its tiles. Empty when
// the tiles are not all on the map.
std::optional<float> highestCorner(const ts2::scene::PaintedTerrain& ground, const ts2::sim::TileRect& rect);

// The description the neighborhood scene places a lot's imposter by.
ts2::nhood::LotDescription imposterDescription(const ts2::nhood::LotDescriptionRecord& lot);

// The ghost the tool shows under the carried lot, as the game draws it: the lot's tiles less a row
// along each of its road sides in `house`, each road side's row in `road` (both rows left out at a
// corner where two road sides meet), copies of the ground lifted by `lift`, with the textures
// stretched once over them, and the front arrow at the middle of the facing side. `roadSides` are
// the lot's own road sides turned to the spot.
ts2::scene::Mesh lotGhost(const ts2::scene::PaintedTerrain& ground, const ts2::sim::TileRect& rect, const std::array<bool, 4>& roadSides,
                          std::uint8_t facing, float lift, int house, int road, int arrow);

// Where a neighborhood's beach lots stand, for the sea bed around them.
std::vector<ts2::scene::BeachLot> beachLotsOf(const ts2::sim::MoveHood& hood);

// The point of the ground the camera's ray from `eye` along `ray` hits first, none when it misses.
std::optional<std::array<float, 3>> hoodGroundHit(const ts2::scene::PaintedTerrain& ground, const std::array<float, 3>& eye, const std::array<float, 3>& ray);

} // namespace app
