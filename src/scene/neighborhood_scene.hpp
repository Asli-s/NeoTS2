#pragma once

#include "content/nhood_catalog.hpp"
#include "formats/lot_description.hpp"
#include "formats/nhood_objects.hpp"
#include "formats/nhood_paint_rules.hpp"
#include "formats/nhood_terrain.hpp"
#include "scene/imposters.hpp"
#include "scene/neighborhood_lighting.hpp"
#include "scene/neighborhood_paint.hpp"
#include "scene/builder.hpp"
#include "scene/car_routes.hpp"
#include "scene/effect_models.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace ts2::scene {

// Where a lot lies in the neighborhood: the ground it covers (world units) at its elevation.
struct LotFootprint {
    std::uint32_t id = 0;
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0, z = 0;
    float top = 0;  // the height of its imposter's highest point (its elevation without one)
    Transform place;  // where the lot itself goes in the neighborhood (from its own coordinates)
    std::string texture;  // its terrain texture (the ground around it in lot view)
    bool hasImposter = false;
    std::uint32_t building = 0;  // on an apartment's own lot (type 9), the building it is in
    // On an apartment building (type 8), each lived-in apartment's own lot, in the neighborhood's order.
    std::optional<std::vector<std::uint32_t>> apartments;
    std::optional<std::uint8_t> beachSide;  // on a beach lot, its beach's side (see content::isBeachLocation)
    // Where the game starts the effect shown over the lot (its plumbob): the middle of its tiles
    // less the row along each road side, 2 above the top of the lot's box.
    std::array<float, 3> effectAnchor{};
    // The instance of its highlight, hidden until the mouse is over the lot. -1 for none.
    int highlight = -1;
    // The instance of the highlight shown in place of its imposter while it has none. -1 for none.
    int placeholder = -1;
    // Its tiles less the row along each road side (see effectTiles), which its highlights cover.
    std::array<std::int64_t, 4> highlightTiles{};
};

// A decoration from the catalog's effects section: it shows the visual effects its model names
// (see effectSlots), not the model.
struct EffectDecoration {
    std::string model;
    std::array<float, 3> position{};
    float angle = 0;  // degrees, counter-clockwise
};

// An effect a decoration's model names at one of its slots, and where it plays: the slot's place
// in the world, turned with the decoration (radians, counter-clockwise).
struct SlotEffect {
    std::string effect;
    std::array<float, 3> position{};
    float turn = 0;
    std::vector<std::array<float, 3>> path;  // the points in the world a car's effect drives along, none for others
};

// Where the lot imposters NeoTS2 drew are kept. `high` is the High option's, empty when it is off.
// `redrawn` keeps those of lots saved since their packages got an imposter, and the notes of which lots
// these are.
struct ImposterFolders {
    std::filesystem::path high;
    std::filesystem::path redrawn;
};

struct NeighborhoodSceneStats {
    std::uint32_t width = 0, height = 0;  // tiles
    float seaLevel = 0;
    // The saved terrain's corner heights, row by row, (width + 1) by (height + 1).
    std::vector<float> cornerHeights;
    std::string terrainType;
    std::optional<nhood::SavedCamera> camera;  // where the view was when last saved
    std::size_t lots = 0, imposters = 0;      // lots, and those shown as their imposters
    std::size_t plants = 0, plantsShown = 0;  // plants, and those whose model was found
    std::vector<std::array<float, 3>> plantPlaces;
    std::size_t decorations = 0, decorationsShown = 0;
    std::size_t imposterObjects = 0, imposterObjectsShown = 0;  // the lots' imposter objects, and those whose model was found
    std::size_t bridgesShown = 0;
    std::vector<RoadCell> roads;  // what cars drive on
    std::vector<EffectDecoration> effectDecorations;
    std::vector<SlotEffect> slotEffects;  // filled by whoever plays them: the decorations' effects and the cars
    EffectModels effectModels;            // the instances those effects' models are drawn by
    std::vector<LotFootprint> lotFootprints;
    // The lots shown as their imposters, and those with a package that holds none.
    struct ImposterLot {
        nhood::LotDescription lot;
        std::filesystem::path file;
        bool high = false;    // shows High pictures
        bool redraw = false;  // its imposter is laid out from the lot itself (see imposterOutdated)
        bool drawn = false;   // and shown so already
        bool empty = false;   // the package has none, as for a lot never entered
    };
    std::vector<ImposterLot> imposterLots;
    float imposterZOffset = 0;
    weather::Weather weather;  // as saved
    SeasonLook season;         // the season its plants wear, from its weather
};

// The tiles (x0, y0, x1, y1, the ends exclusive) the effect over a lot is centred on and its
// highlights cover: the lot's tiles less the row along each road side (a bit per side as the lot was
// built, turned with it).
std::array<std::int64_t, 4> effectTiles(const nhood::LotDescription& lot);

// The same tiles in the neighborhood's units (x0, y0, x1, y1), or the whole lot when nothing is left
// beside its roads.
std::array<float, 4> groundBesideRoads(const LotFootprint& lot);

// A lot's footprint as addNeighborhood places it, before its imposter and highlights are added.
LotFootprint lotFootprint(const nhood::LotDescription& lot);

// Adds the models a lot's imposter carries, as addNeighborhood adds them.
void placeImposterObjects(SceneBuilder& builder, const std::vector<ImposterObject>& objects, std::uint32_t lot);

// A lot placed in an already built neighborhood scene, made as addNeighborhood makes each lot. Its
// imposter's parts go into `parts` (for replaceImposter). The models its imposter carries and its
// highlight, or a placeholder when it has no imposter, go into `builder`'s scene, and the footprint
// numbers them there. `ground` is the neighborhood's ground with the lot placed.
struct AddedLot {
    LotFootprint footprint;
    std::optional<NeighborhoodSceneStats::ImposterLot> imposter;  // none without a package of its own to show
};
AddedLot addPlacedLot(SceneBuilder& builder, PaintedTerrain& parts, const PaintedTerrain& ground, const std::filesystem::path& file,
                      const nhood::LotDescription& lot, float imposterZOffset, std::vector<std::string>& warnings);

// Adds a neighborhood's terrain, painted by NeighborhoodTerrain.ini's rules, and its water from its
// own package: <hood>_Neighborhood.package, or a sub-neighborhood's such as <hood>_University001.package.
// Its lots' packages are in the Lots folder beside it. Lots show as imposters lifted by
// `imposterZOffset` (Neighborhood.ini's ImposterZOffset), plants and decorations as the models the object catalog `objectTypes` names. The
// ground's texture variants change on every load as in the game, unless `variantSeed` fixes them. Lots
// take the up-to-date imposters kept in the `imposters` folders (see imposter_cache.hpp).
NeighborhoodSceneStats addNeighborhood(SceneBuilder& builder, const std::filesystem::path& package,
                                       const nhood::PaintRules& rules, const NeighborhoodLight& light,
                                       const std::map<std::string, std::string>& roadTextures, float imposterZOffset,
                                       const std::map<std::uint32_t, content::NeighborhoodObjectType>& objectTypes,
                                       std::optional<std::uint32_t> variantSeed = std::nullopt,
                                       const ImposterFolders& imposters = {});

// A neighborhood's ground painted again after its heights or roads changed (a lot was moved), as
// addNeighborhood paints it, to take the place of these parts of the PaintedTerrain it built.
struct GroundRepaint {
    std::vector<float> heights, normals;
    std::vector<std::uint8_t> alphas;      // in the built ground's paint order
    Image lightMap;
    std::vector<std::uint8_t> waterTiles;
    std::vector<PaintedTerrain::RoadQuad> roads;
};

// Paints `terrain` with `roads` for the ground `built` that addNeighborhood made before, lit by
// `light`. Reads only built's size, paints, roads and beach lots. Empty when the size changed or the ground now
// needs a paint or a road piece `built` has no texture for, which only a new build shows.
std::optional<GroundRepaint> repaintGround(const PaintedTerrain& built, const nhood::Terrain& terrain, const std::vector<nhood::RoadTile>& roads,
                                           const nhood::PaintRules& rules, const NeighborhoodLight& light);

// The paints on a neighborhood's terrain with `roads` on it, as addNeighborhood paints it.
TerrainPaints neighborhoodPaints(const nhood::Terrain& terrain, const std::vector<nhood::RoadTile>& roads, const nhood::PaintRules& rules);

// A lot's highlight, as the game makes it: a copy of its imposter's ground lifted a little, or for a
// lot without an imposter a copy of the ground's mesh over its highlightTiles lifted a little, with the
// texture stretched once over the whole lot. A `placeholder` (see LotFootprint::placeholder) always
// copies the ground and lies on it. No primitives when the lot lies off the terrain.
Mesh lotHighlightMesh(const PaintedTerrain& ground, const LotFootprint& lot, int material, bool placeholder = false);
// None off the map.
std::optional<Primitive> friendLotHighlight(const PaintedTerrain& ground, const LotFootprint& lot, int material);

// The outline round a lot a household can move into, 1.5 over the neighborhood's ground: one tile wide
// along the inside of its highlightTiles, each piece with its own texture stretched over the tile.
// Short pieces close the ends of a lot one tile wide.
enum class OutlinePiece { Corner1, Corner4, Corner3, Corner2, Edge4, Edge3, Edge2, Edge1, Short4, Short3, Short2, Short1 };
constexpr std::size_t kOutlinePieces = 12;
// The tiles of a lot's outline and the piece on each, in the order they are drawn.
struct OutlineTile {
    std::int64_t x = 0, y = 0;
    OutlinePiece piece{};
    bool operator==(const OutlineTile&) const = default;
};
std::vector<OutlineTile> lotOutlineTiles(const LotFootprint& lot);
// Adds a lot's outline to `pieces`, one primitive for each piece. Nothing for a lot off the terrain.
void addLotOutline(const PaintedTerrain& ground, const LotFootprint& lot, std::array<Primitive, kOutlinePieces>& pieces);

// The neighborhood camera's hill test: true when `point` is less than 50 above the highest corner
// of the tile under it and its corners one tile on, with heights held between -200 and 10000.
// `corners` are a `width` by `height` tile neighborhood's corner heights, row by row. False when
// they don't fit that size.
bool tooNearHoodGround(std::span<const float> corners, std::uint32_t width, std::uint32_t height, const std::array<float, 3>& point);

} // namespace ts2::scene
