#pragma once

#include "content/lot_outfits.hpp"
#include "formats/array3d.hpp"
#include "formats/cobject.hpp"
#include "formats/datatables.hpp"
#include "formats/objm.hpp"
#include "formats/objt.hpp"
#include "formats/stringmap.hpp"
#include "formats/fencepostlayer.hpp"
#include "formats/lot_records.hpp"
#include "formats/neighbor_remap.hpp"
#include "formats/roofs.hpp"
#include "formats/simi.hpp"
#include "formats/terrain.hpp"
#include "formats/walllayer.hpp"
#include "formats/wallgraph.hpp"
#include "formats/xobj.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ts2::content {

struct LotObject {
    std::uint32_t id = 0;
    std::uint32_t resourceType = 0;
    std::optional<objt::Entry> type;
    xobj::SavedObject state;
    bool fallback = false;  // its own type isn't installed, so it has another (see useFallbackTypes)
};

struct LotProblem {
    std::uint32_t id = 0;
    std::string message;
};

// The lot's bounds from its cWorldDB record: first and last tile on each axis and the lowest and
// highest level, in the game's own axes (its x is the engine's second coordinate, as
// nWorld.GetObjectTile gives it) and levels counted from 0.
struct WorldBounds {
    std::int32_t minX = 0, minY = 0, minLevel = 0;
    std::int32_t maxX = 0, maxY = 0, maxLevel = 0;
};

// Whether a point of a lot's ground lies in a band along a beach lot's beach side (`beachSide`, the
// lot description's ownFacing when its flag 0x80 is set). x and y are in tiles on the game's axes,
// as `bounds` has them. The bands run from that side's edge: mask 4 from 12 to 20 tiles, 2 from 8 to
// 12, 1 from 0 to 8, ends included. True when the point is in any band asked for. False off the lot,
// whose far edges count as on it, and on lots that aren't beach lots.
bool isBeachLocation(const WorldBounds& bounds, std::optional<std::uint8_t> beachSide, double x, double y, int mask);

// A pool corner rounded with the curved pool tool. It fills the 2 by 2 tiles around the tile corner
// (x, y), and the pool's edge there is a quarter circle about the block's inner corner: (x - 1, y - 1)
// for direction 0, (x + 1, y - 1) for 2, (x + 1, y + 1) for 4 and (x - 1, y + 1) for 6.
struct CurvedPoolCorner {
    std::int32_t x = 0, y = 0, direction = 0;
    std::uint32_t id = 0;  // its number in the lot's record
    bool operator==(const CurvedPoolCorner&) const = default;
};

// The rounded corners of a lot's curved pool records (0x916DA14D, version 1: an id, x, y and the
// direction per corner). Corners off the lot or with a direction the game doesn't draw are left out.
std::vector<CurvedPoolCorner> curvedPoolCorners(std::span<const std::uint8_t> data);

struct Lot {
    std::optional<WorldBounds> worldBounds;
    // The file in the Lights folder that changes the lighting on this lot, by setLotLightingFile.
    std::optional<std::string> lightingFile;
    objt::ObjectTypeTable types;
    objm::ObjectMap objectMap;
    objm::ObjectGroups objectGroups;  // ObjM instance 2
    std::vector<LotObject> objects;
    std::vector<LotProblem> problems;
    // Saved-object records of objects the object map does not list (left behind by the game).
    std::size_t staleRecords = 0;
    // The wall graph whose walls name the rooms on each side (instance 5).
    std::optional<wallgraph::WallGraph> roomGraph;
    // The wall graphs of the game's two other room layers (instances 7 and 6), by instance.
    std::map<std::uint32_t, wallgraph::WallGraph> layerGraphs;
    // c3DArray grids by instance. Instance 9 holds the room of every quarter tile.
    std::map<std::uint32_t, array3d::Array3D> grids;
    // c3DArray grids whose tiles hold lists of numbers, by instance (kListGridInstance).
    std::map<std::uint32_t, array3d::ListGrid> listGrids;
    // The floor and wall-covering patterns its grids and walls use, by id (pattern maps 0xE, 0xD).
    std::map<std::uint16_t, stringmap::Entry> floorPatterns, wallPatterns;
    // The coverings of the room graph's wall segments (wall layer instance 4).
    std::vector<walllayer::Entry> wallCoverings;
    // Every wall graph the game's wall manager saves, by instance, and wall layer 4 as saved (by the
    // ids of wall graph 24), for editing walls (see WallManager and refreshRoomWalls).
    std::map<std::uint32_t, wallgraph::WallGraph> wallLayers;
    std::vector<walllayer::Entry> savedWallCoverings;
    // The sides of the lot's stages (split-level platforms): their own wall graph (instance 0x1C),
    // coverings (wall layer 0x1D, by that graph's wall ids) and wall patterns (pattern map 0x1E).
    std::optional<wallgraph::WallGraph> stageWalls;
    std::vector<walllayer::Entry> stageWallCoverings;
    // The fence arches' styles (wall layer 0x12, by the ids of the arches' wall graph 19).
    std::vector<walllayer::Entry> archCoverings;
    // The style to use for a wall style, fence or arch that isn't installed, by the missing one (pair
    // table 2). The game saves one only for styles that have a stand-in, which mods' fences don't.
    std::map<std::uint32_t, std::uint32_t> standInWalls;
    std::map<std::uint16_t, stringmap::Entry> stageWallPatterns;
    // Fence posts (fence rails are wall segments whose wall layer type is the fence's GUID).
    std::vector<fencepostlayer::Post> fencePosts;
    std::vector<roofs::Roof> roofs;
    std::vector<CurvedPoolCorner> curvedPools;
    std::uint32_t curvedPoolIds = 0;  // the id given last, one past the highest saved after loading
    // The terrain's canvas and paint textures, and c2DArray grids by instance (paint i's strength,
    // 0-255 at four points per tile, is instance kFirstPaintMapInstance + i).
    std::optional<terrain::LotTexture> terrainTextures;
    std::map<std::uint32_t, terrain::Array2D> flatGrids;
    // Each object's model (its scene object record's resource node name, without "_cres"), by object
    // id. Multi-tile parts other than the lead have none.
    std::map<std::uint32_t, std::string> objectModels;
    // The animations each object was playing when the lot was saved, by object id (objects playing
    // none are left out).
    std::map<std::uint32_t, std::vector<cobject::SavedAnimation>> savedAnimations;
    // Each Sim's walk list when the lot was saved, by object id.
    std::map<std::uint32_t, cobject::SavedWalks> savedWalks;
    std::map<std::uint32_t, cobject::SavedLastClip> savedLastClips;
    // The lot's clock as it was saved, which the times of saved clips go by.
    std::optional<std::int32_t> savedClock;
    // Each object's model joints as they were posed when the lot was saved, by object id.
    std::map<std::uint32_t, std::vector<cobject::SavedJoint>> savedJoints;
    // Each object's model morphs with the weights they had when the lot was saved, by object id.
    std::map<std::uint32_t, std::vector<cobject::SavedBlend>> savedBlends;
    // Where each object stood as the lot was saved (see cobject::SavedObject::position), by object id.
    std::map<std::uint32_t, std::array<float, 3>> savedPositions;
    // Each object's script data tables (instance = object id).
    std::map<std::uint32_t, datatables::DataTables> dataTables;
    // Relationship variables one of the lot's objects holds towards another (SREL, instance =
    // from << 16 | to), by object ids: e.g. a Sim already aware of another's greeting.
    std::map<std::pair<std::int16_t, std::int16_t>, std::vector<std::int32_t>> relationships;
    // The simulator's global variables as saved with the lot (SIMI), empty when it has none.
    std::vector<std::int16_t> globals;
    std::int32_t simulatorTicks = 0;
    std::optional<simi::Budget> householdBudget;
    // The random number state the simulator's ticks run on, as saved with the lot (SIMI), when it has one.
    std::optional<std::uint32_t> randomState;
    // The lot's neighbor id remap tables at instance 2, when it has them: those of a lot placed with
    // its household (kNeighborRemapOther), which the game looks for first, else kNeighborRemap.
    std::optional<neighbor_remap::NeighborRemap> neighborRemap;
    // The lot ids of kNeighborRemap's first table, which the other tables don't have.
    std::unordered_map<std::uint32_t, std::uint32_t> lotRemap;
    LotOutfits outfits;
    std::set<std::uint32_t> outfitNumbers;  // those of every work outfit saved, read or not
    // Routes of Sims saved part way through a walk, by Sim id, the first started first.
    std::map<std::uint32_t, std::vector<lotrecords::RouteObject>> savedRoutes;
    std::map<std::uint32_t, std::vector<std::uint16_t>> savedDestinations;
    // The pause along those routes asked for by Generic Sims Call 0x43: the caller's id, then the
    // caller's temps 1 to 3.
    std::map<std::uint32_t, std::array<std::uint16_t, 4>> savedRoutePauses;
    // The instances of the lot's import signatures (kImportSignature). The game runs every object's
    // "import lot" tree as a lot that has one loads.
    std::vector<std::uint32_t> importSignatures;
};

constexpr std::uint32_t kRoomGridInstance = 9;
// A byte per tile per level, from the lowest level up: not 0 on the tiles the game counts as locked
// (nWorld.IsLocked).
constexpr std::uint32_t kLockedTileGridInstance = 3;
constexpr std::uint32_t kFirstPaintMapInstance = 0x5CBC;
// A c2DArray grid of up to three bytes per point.
constexpr std::uint32_t kByteListGridInstance = 0x5CEE;
// A c3DArray grid of the ids of the objects on each tile, in the order they were put there. The id of an
// object that spans tiles is negated.
constexpr std::uint32_t kListGridInstance = 0x0C;
// Wall graphs of room layers 0 and 1 (room fields 1 "outside" and 7 read them).
constexpr std::uint32_t kLayerGraphInstances[2] = {7, 6};
// Floor pattern ids, one per quarter tile per level (ids into Lot::floorPatterns, 0 for none).
constexpr std::uint32_t kFloorGridInstance = 0;
// The floor patterns' texture turns, two bytes per tile per level (see drawFloors).
constexpr std::uint32_t kFloorTurnGridInstance = 0x20;
constexpr std::uint32_t kFloorPatternMapInstance = 0xE;
constexpr std::uint32_t kWallPatternMapInstance = 0xD;
constexpr std::uint32_t kWallCoveringLayerInstance = 4;
constexpr std::uint32_t kStageWallGraphInstance = 0x1C, kStageWallLayerInstance = 0x1D, kStageWallPatternMapInstance = 0x1E;
// The graph of the lot's actual walls and fences. The wall covering layer names its walls.
constexpr std::uint32_t kWallGraphInstance = 24;
constexpr std::uint32_t kStandInWallsInstance = 2;  // pair table
constexpr std::uint32_t kArchWallGraphInstance = 19, kArchWallLayerInstance = 0x12;
// Corner heights per level, as floats, from the lot's lowest level up (one more corner than tiles
// along each side). On most lots grid level 0 is the terrain.
constexpr std::uint32_t kFloorHeightGridInstance = 1;
// A byte per quarter tile per level, in the floor grid's quarter order: 0 where the level has no
// surface (on the ground storey, over a pool or a sunken pond).
constexpr std::uint32_t kSurfaceGridInstance = 21;
// Four 32-bit platform region ids per tile per level, in the floor grid's quarter order and from its
// lowest level, -1 where no platform is (see World::platformRegion).
constexpr std::uint32_t kPlatformRegionGridInstance = 0x14;
// The water's height at each terrain corner (a float per corner, c2DArray). A ground corner whose
// terrain lies below it is under water: ponds are dug below it.
constexpr std::uint32_t kWaterHeightGridInstance = 0x3B76;

// The wall manager's graphs, by the instances it saves them as.
constexpr std::uint32_t kWallLayerInstances[12] = {22, 8, 23, 19, 7, 6, 5, 24, 25, 26, 28, 31};
// After its walls changed, the room graph, the two room layers and the room walls' coverings again
// from the wall manager's graphs and saved coverings.
void refreshRoomWalls(Lot& lot);
// The covering layer names the walls of the wall graph (instance 24), whose ids the room graph shares
// only on lots whose walls were never renumbered: this gives the coverings by room graph wall, matched
// by place. A room graph segment with no wall there only divides rooms and gets none.
std::vector<walllayer::Entry> coveringsOfRoomWalls(const wallgraph::WallGraph& rooms, const wallgraph::WallGraph& walls,
                                                   const std::vector<walllayer::Entry>& coverings);

// Loads the objects saved in a lot package (Neighborhoods/<hood>/Lots/<hood>_Lot<n>.package).
// Like the game, the objects are those the object map (ObjM) lists, read with the map's version.
Lot loadLot(const std::filesystem::path& path);

// The game's "Social Download Test", whose menu line is "DEBUG - Super Duper Hug". Mods cloned from it
// often name it as their fallback by mistake.
constexpr std::uint32_t kDebugHugGuid = 0x6DB7E00F;

// Gives each object whose type isn't installed, such as one from a removed mod, the fallback type saved
// with it, when that one is installed. Sims keep their type. `installed` answers for types other than Sims.
// BUGFIX: the debug hug is never a fallback, and an object of that type gets no type, so the lot
// loads without it. The original puts it on the lot, saves it there, and Sims hug without end.
void useFallbackTypes(Lot& lot, const std::function<bool(std::uint32_t)>& installed);

// Only a lot's ground: its room graph (for its lowest level), floor, floor height and surface grids
// and its water height grid, for what is drawn of it without opening it, such as its ponds and pools
// in the neighborhood view.
Lot loadLotGround(const std::filesystem::path& path);

// The index into the lot's grids of a level as walls, fences and roofs save it (0 = the ground
// storey). Grids start at the lot's lowest level, the room graph's firstLevel.
int gridIndex(const Lot& lot, std::int64_t level);
// The grid level an object saved on `storey` (its header's value1, 1 = the ground storey) stands on.
int gridLevel(const Lot& lot, std::int32_t storey);
// The grid level of the ground storey, or 0 when the floor grid has no such level.
int groundGridLevel(const Lot& lot);
// The grid level of the highest storey the lot's saved world bounds reach, which can be above its
// highest built storey. -1 when the lot has no bounds or the floor grid has no such level.
int topGridLevel(const Lot& lot);
// The lot from its ground storey up: its grids without the levels below the ground storey and its
// wall graphs without their walls there, so that grid level 0 is the ground storey, as the lot
// lighting counts levels.
Lot fromGroundStorey(const Lot& lot);

} // namespace ts2::content
