// Builds a lot's scene from its saved file, as addLot runs it. Split over lot_scene.cpp and the
// lot_scene_*.cpp files beside it, each a part of the lot.
#pragma once

#include "content/lot.hpp"
#include "formats/scenegraph.hpp"
#include "formats/terrain.hpp"
#include "scene/builder.hpp"
#include "scene/lot_parts.hpp"
#include "scene/lot_scene.hpp"
#include "scene/pool_water.hpp"
#include "scene/rig.hpp"
#include "scene/sim_builder.hpp"
#include "scene/terrain_water.hpp"

#include <array>
#include <cmath>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <vector>

namespace ts2::scene {

// Whether a tile quarter (in the floor grid's order) on a grid level is on a stage, a split-level
// platform: region 4 of the platform region grid `regions`.
bool onStage(const array3d::Array3D& regions, std::int32_t level, std::int32_t x, std::int32_t y, std::size_t quarter);

// Whether any of the eight tile quarters meeting at the lot corner nearest (x, y) is on a stage. The
// game raises a fence post by a stage's height there, and a rail or half wall with both ends so.
bool cornerOnStage(const array3d::Array3D& regions, std::int32_t level, float x, float y);

} // namespace ts2::scene

namespace ts2::scene::lotscene {

// A placed object, before objects held in slots are moved onto their container's slot.
struct Shown {
    const content::LotObject* object;
    int mesh;
    std::string model;
    Transform world;
    float yaw;
    std::size_t instance = 0;  // index into the scene's instances once placed
    std::string boneModel;     // the name the builder knows its posed model's bones by
    std::vector<scenegraph::MaterialOverride> overrides;
    std::vector<scenegraph::MaterialOverride> chosen;  // see PlacedObject::chosen
};

// Lot object data: 1 its facing, 2 the object it is held by, 3 its slot there, 8 its flags, 0x0D its
// wall placement, 0x13 a multi-tile part's lead, 0x2A its placement flags, 0x45 its wall cutout flags and
// from 0x6C how far from its slot it is drawn.
constexpr std::size_t kFacingData = 1, kContainerData = 2, kSlotData = 3, kFlagsData = 8, kWallPlacementData = 0x0D, kLeadTileData = 0x13,
                      kPlacementData = 0x2A, kWallCutoutsData = 0x45, kDrawnOffsetData = 0x6C;

// The pool's edge (wall style 0x1D) lets light through by walls.txt but the game treats it as stopping it.
constexpr std::uint32_t kPoolEdgeStyle = 0x1D;
constexpr std::uint32_t kFoundationStyle = 0x17;

// The turn of a saved facing: direction d faces 180 - 45d degrees (0 along -X, 6 along -Y), and
// models face +Y.
inline float facingAngle(std::int32_t direction) {
    return kPi / 2 - static_cast<float>(direction) * kPi / 4;
}

// Objects with placement flag 15 (object data 0x2A bit 0x4000, as lily pads and cattails) float: on
// the ground, where a pond's water stands above their floor, they sit on its surface. Empty for
// anything else.
inline std::optional<float> floatingHeight(const terrain::Array2D* water, std::int16_t placement, bool onGround, float x, float y,
                                           float floor) {
    if ((placement & 0x4000) == 0 || !onGround || water == nullptr) {
        return std::nullopt;
    }
    if (const auto surface = terrainwater::heightAt(*water, x, y); surface && floor < *surface) {
        return surface;
    }
    return std::nullopt;
}

class LotSceneBuilder {
public:
    LotSceneBuilder(SceneBuilder& builder, const content::Lot& lot, const std::filesystem::path& path, bool log)
        : b_(builder), assets_(builder.assets()), lot_(lot), path_(path), heights_(lot), log_(log) {}

    LotSceneStats build();
    // See rebuildLotWalls. New wall faces get grey light-map rows past the last of `maps`.
    void rebuildWalls(const LotWalls& before, const LightMaps& maps, bool roofsChanged);
    // The doorways the fences leave gaps in, instead of the saved doors' and windows' (see rebuildLotWalls).
    void setDoorways(const std::vector<Doorway>* doorways) { doorways_ = doorways; }
    // See rebuildLotFloors.
    void rebuildFloors(const LightMaps& maps, const std::set<std::int32_t>& levels);
    // See rebuildLotGround.
    void rebuildGround(const LightMaps& maps, bool wholePaints);
    void rebuildPools() { drawPoolWater(); }
    // Draws only these roofs (see rebuildLotRoofs). With `preview`, as they show while dragged.
    void rebuildRoofs(const std::vector<roofs::Roof>& roofs, bool preview = false);

private:
    const std::vector<Doorway>* doorways_ = nullptr;
    // Fence posts left out between two rails one door or gate leaves out, by level and lot corner.
    std::set<std::tuple<int, float, float>> hiddenPosts_;
    // The corners and styles of the half walls standing on a stage, by level and lot corner.
    std::set<std::tuple<int, float, float, std::uint32_t>> stageHalfWalls_;
    // Walls, fences and light maps (lot_scene.cpp).
    void collectWalls();
    float middleRise(int level, const wallgraph::Point& a, const wallgraph::Point& b) const;
    void collectStageSides();
    // The material of floor or wall pattern `name`, or "" when it has none to draw.
    std::string patternMaterial(const std::string& name, bool wall);
    void placeFencePosts();
    void placeFencePiece(int mesh, const std::string& name, const Transform& at, int level, bool halfWall);
    void placeArches();
    void placeAwnings();
    LightMaps& lightMaps();
    int addIncidence(const Image& lightMap);
    void makeFloorLightMaps();
    void log(const content::LotObject& o, const std::string& what, const std::string& model);
    void cutWalls();
    // Ties an object the game treats as a window to the walls it is placed against (see hidesWithWalls).
    void tieToWalls(const Shown& o);
    void drawWalls();
    // A wall face's light in the wall light map, as texture coordinates.
    static LightRect insetLight(const LightMaps::Rect& rect, float mapWidth, float mapHeight);
    // Copies the roof shapes the kept walls' attic tops follow, which go with this builder.
    static void keepGables(LotWalls& kept);
    void keepWalls();
    std::set<EdgeKey> roomEdges() const;

    // Objects and Sims (lot_scene_objects.cpp).
    void placeObjects();
    objectshadow::Facts shadowFactsOf(const content::LotObject& object, const std::string& model, int mesh);
    SunTest sunTestOf(const content::LotObject& object);
    void drawRug(Instance& instance, const Shown& shown);
    void placeSims();
    void holdBySim(const content::LotObject& sim, const std::filesystem::path& characterFile, Actor& actor,
                   const std::vector<Transform>& world);
    std::array<float, 3> heightRange(int mesh) const;

    // The terrain and the floors (lot_scene_floors.cpp).
    void drawTerrain();
    void drawFloors();
    bool onStage(std::int32_t level, std::int32_t x, std::int32_t y, std::size_t quarter) const;
    bool cornerOnStage(std::int32_t level, float x, float y) const;
    void drawUpperGrids();

    // Pool and pond water (lot_scene_water.cpp).
    std::array<float, 6> poolBox(const std::vector<poolwater::Quarter>& quarters, int ground);
    void drawPoolWater();
    void drawPoolGrid(const std::vector<poolwater::Quarter>& quarters);
    void drawCurvedPoolCorners();
    void lightCurvedPoolWall(Primitive& wall, std::size_t corner);
    void drawPondWater();
    void drawPondsAsPools(const terrain::Array2D& water, const std::function<float(int, int)>& terrain, int ground);

    // Roofs (lot_scene_roofs.cpp).
    void shapeRoofs(const std::vector<roofs::Roof>& roofs);
    void placeRoofs();
    static RoofShape gridShape(const roofs::Roof& roof, float eave, RoofGrid grid);

    SceneBuilder& b_;
    Assets& assets_;
    const content::Lot& lot_;
    std::filesystem::path path_;
    Heights heights_;
    bool log_;
    LotSceneStats stats_;
    int edge_ = -1;
    int wallTop_ = -1;
    std::vector<ThickWall> walls_;
    std::array<float, 2> wallMapSize_{1, 1};  // the wall light map's width and height, once the walls are drawn
    float groundCutHeight_ = kCutWallHeight;  // see LotWalls::groundCutHeight
    int wallBase_ = 0;  // index of walls_[0] in the scene's walls
    std::map<EdgeKey, std::size_t> wallAt_;  // walls_ by their middle
    std::vector<std::size_t> wallParts_;     // the instances of the walls, their hubs, the round pool corners and the fences' rails and posts
    bool wholePaints_ = false;  // see rebuildLotGround
    bool rebuilding_ = false;                // drawing walls or floors again into a loaded lot
    std::set<std::int32_t> onlyLevels_;      // the grid levels rebuildFloors draws, all when empty
    bool drawsLevel(std::int32_t level) const { return onlyLevels_.empty() || onlyLevels_.contains(level); }
    struct ShapedRoof {
        Surfaces surfaces;
        RoofShape shape;
        RoofLook look;
        std::vector<GreenhousePiece> greenhouse;
        int level = 0;
        int valley = -1;
    };

    bool previewing_ = false;        // the roofs are a drag's preview
    std::vector<ShapedRoof> roofs_;  // reserved up front: walls point at their shapes
    std::vector<Shown> shown_;
    RigLibrary rigs_{assets_};
};

} // namespace ts2::scene::lotscene
