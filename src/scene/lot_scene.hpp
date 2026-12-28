#pragma once

#include "content/lighting.hpp"
#include "formats/roofs.hpp"
#include "scene/builder.hpp"

#include <cstddef>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace ts2::content {
struct Lot;
}

namespace ts2::scene {

// What adding a lot to a scene found.
struct LotSceneStats {
    std::size_t objects = 0;           // objects placed
    std::size_t sims = 0;              // Sims placed
    std::size_t inSlots = 0;           // of those, held in another object's slot
    std::size_t withoutRecord = 0;     // objects with no scene record
    std::size_t withoutModel = 0;      // objects whose model wasn't found
    std::size_t walls = 0, coveredWalls = 0, wallCuts = 0;
    std::size_t onWalls = 0;  // walls objects other than doors and windows hide with (see hidesWithWalls)
    std::size_t fenceRails = 0, fencePosts = 0, archPieces = 0, awningPieces = 0;
    std::size_t floorPatterns = 0, roofs = 0;
    std::size_t terrainPaints = 0;  // paints drawn over the terrain's canvas
    // One line per object (where it is, what it shows), when asked for.
    std::vector<std::string> objectLog;
};

// Adds a saved lot (Neighborhoods/<hood>/Lots/<hood>_Lot<n>.package) to the builder's scene: its
// objects in place (including those held in other objects' slots), walls with their coverings and
// door and window openings, floors and floor slabs, fences, roofs and the terrain.
LotSceneStats addLot(SceneBuilder& builder, const std::filesystem::path& lot, bool logObjects = false);
// The same with the lot already loaded from that package (content::loadLot), its missing types replaced
// (useFallbackTypes below).
LotSceneStats addLot(SceneBuilder& builder, const content::Lot& loaded, const std::filesystem::path& lot, bool logObjects = false);
// Gives the lot's objects of types `assets` doesn't have their fallback types, and does the same for
// its fences (see content::useFallbackTypes and content::replaceMissingWalls).
void useFallbackTypes(content::Lot& lot, Assets& assets);
// The middle of a tile edge or diagonal a door or window stands in, on the lot's axes, its grid level and the
// object it belongs to (a multi-tile object's lead).
struct Doorway {
    float x = 0, y = 0;
    int level = 0;
    std::uint32_t object = 0;
};
// The edges an object with the wall cutout flags `wallCutouts` (object data 0x45, see doorwayEdges) at
// (x, y) on storey `storey` (1 for the ground) facing `direction` stands in, where a fence shows no rail.
std::vector<Doorway> doorwaysOf(const content::Lot& lot, std::int16_t wallCutouts, float x, float y, std::int32_t storey,
                                std::int32_t direction, std::uint32_t object = 0);
// Draws only a lot's walls, hubs and fence parts again, in the lot's own space. Walls standing where
// `before` has them keep its door and window cuts and attic tops. With `doorways`, the fences leave
// out their rails there instead of in the doorways of the lot's saved doors and windows. A fence post
// where two rails one object leaves out meet (a double gate's middle) is left out too. With
// `roofsChanged`, attic tops follow the lot's roofs as they are now instead of those in `before`.
void rebuildLotWalls(SceneBuilder& builder, const content::Lot& lot, const LotWalls& before, const LightMaps& maps,
                     const std::vector<Doorway>* doorways = nullptr, bool roofsChanged = false);
// Draws only a lot's roofs again, or only `preview`, a roof not on the lot yet, standing by itself.
void rebuildLotRoofs(SceneBuilder& builder, const content::Lot& lot, const roofs::Roof* preview = nullptr);
// Draws only a lot's floors, ceilings, floor edges and upper storeys' grids again, the grids where the
// builder's floorAllowed lets a floor go. With `levels`, only those grid levels.
void rebuildLotFloors(SceneBuilder& builder, const content::Lot& lot, const LightMaps& maps, const std::set<std::int32_t>& levels = {});
// Draws only the water of a lot's pools and the grid on it again.
void rebuildLotPools(SceneBuilder& builder, const content::Lot& lot);
// Draws only a lot's ground with its paints, the Buy and Build grid on it and its pond water again. The
// builder needs the settings the lot was drawn with (see SceneBuilder::setPoolStylePonds and setLotSea).
// With `wholePaints` every paint's triangles cover all of the ground, seen or not, so that drawing it
// once more after another change only changes its points.
void rebuildLotGround(SceneBuilder& builder, const content::Lot& lot, const LightMaps& maps, bool wholePaints = false);
// Moves the lot ground's points (see Scene::lotGround) to the lot's corner heights and returns the
// meshes changed. With `runs`, also the moved vertices as (first, count) runs, the same in each mesh.
std::vector<std::size_t> moveLotGround(Scene& scene, const content::Lot& lot, std::vector<std::pair<std::uint32_t, std::uint32_t>>* runs = nullptr);
// Gives the lot's ground (see Scene::lotGround) the lot's paint strengths where it is drawn with whole
// paints (see rebuildLotGround), and returns the changed vertices as (first, count) runs.
std::vector<std::pair<std::uint32_t, std::uint32_t>> repaintLotGround(Scene& scene, const content::Lot& lot);
// Lays the Buy and Build grid of the lot's ground (see Scene::lotGround) on the quarter tiles that
// have no floor now, as the game does. Returns the grid mesh, or -1 when the lot has none.
int regridLotGround(Scene& scene, const content::Lot& lot);
// Sets the scene's floorHeight, objectHeight, hasFloor, floorCorner and stageQuarter from the lot as it is now.
void setLotHeights(Scene& scene, const content::Lot& lot);

// The object definition type (field 0x09) of rugs.
constexpr std::uint16_t kRugType = 0x13;
// Whether the object is a rug drawn in its own colour, which its scripts set in object data 0x49 to
// 0x4B, and not in the room's light. Of the game's rugs only the dance floor is.
bool showsOwnColor(const objd::ObjectDefinition& definition);
// Lays a rug as the game draws rugs: its texinfo model (mesh `texinfo`) on the floor, its texture
// (material `texture`, the own model's first part's) times the floor light map times 1.6 (the rug
// material's doubled 0.8 diffuse), at most 1. It blends over the floor before other blended surfaces
// without writing depth. `inLot` is the rug's place in the lot, and `own` the own model's mesh, which
// it is clicked as but isn't drawn. With `replace` the rug overwrites the instance's mesh, else it is
// added. Sets the instance's mesh and light map. With `ownColor` (see showsOwnColor) it is its texture
// times the instance's shape colour, with no light on it. False, changing nothing, when there is no floor light map for the instance's level.
bool layRug(Scene& scene, Instance& instance, int texinfo, int texture, int own, const Transform& inLot, bool replace,
            bool ownColor = false);
// Draws a laid rug as its own flat model (mesh `own`) again, in the light objects take.
void liftRug(Instance& instance, int own);

// How the game lights objects outdoors in a lighting state: the skylight as the ambient, then the
// sun, fill and sky lights, each as strength * (colour - skylight) per channel. Sims also get the
// state's simFill1 and simFill2 the same way (ObjectLighting::simLights).
[[nodiscard]] ObjectLighting outdoorLighting(const content::Lighting::State& state);
// The same for the "day" state, none without one.
[[nodiscard]] std::optional<ObjectLighting> objectDaylight(const content::Lighting& lighting);

} // namespace ts2::scene
