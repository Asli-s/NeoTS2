#pragma once

// Pieces of a lot's scene shared by lot_scene.cpp, walls.cpp and roofs.cpp.

#include "content/lot.hpp"
#include "content/user_props.hpp"
#include "formats/roofs.hpp"
#include "scene/builder.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <string_view>
#include <vector>

namespace ts2::scene {

constexpr float kPi = 3.14159265358979f;
constexpr float kLevelHeight = 3.0f;      // storey height, used where a lot has no height grid
constexpr float kWallThickness = 0.15f;   // walls with thickness
constexpr float kFloorThickness = 0.15f;  // the slab under floors above the ground
constexpr float kHalfWallHeight = 1.025f;  // a half wall's painted part, from the floor at each end
constexpr float kStageSideHalfThickness = 0.05f;  // half the thickness of a stage's sides and of half walls on one
constexpr float kStageHeight = 0.75f;  // a stage (split-level platform, region 4) above its storey's floor
// How high the walls-down view leaves cut walls (the game's, and cutaway is taken to cut them the same).
constexpr float kCutWallHeight = 0.2f;
// The same on the ground storey while deep snow lies, which would bury them otherwise.
constexpr float kCutWallHeightInSnow = 0.45f;

// The lot's corner heights per grid level (grid 1), from the lot's lowest level up.
class Heights {
public:
    explicit Heights(const content::Lot& lot);
    // Keeping its own copy of the height grid, so it outlives the lot.
    explicit Heights(std::shared_ptr<const array3d::Array3D> grid);

    // The height at the grid corner nearest (x, y).
    float corner(int level, float x, float y) const;
    // The average height of the four corners of the tile containing (x, y).
    float tile(int level, float x, float y) const;
    // The height at (x, y), blended between the four corners of its tile, as the game places a Sim.
    float blended(int level, float x, float y) const;
    // As blended, but from the tile's saved corners only, so past the lot's edge it keeps the height
    // of the corners still there (tile does the same). Where a Sim stands as it walks.
    float surface(int level, float x, float y) const;
    // The heights the lot's ground is drawn through: `steps` points a tile each way, blended between tile
    // corners, by column then row ((width - 1) * steps + 1 columns). With `sea` (smooth lot skirts, not in
    // the game) points it covers, under it or less than 0.6 above, are evened with their neighbours,
    // rounding a steep sea bed drop. On a beach lot those beside its sides are first raised to a gentle
    // slope (see raiseBeachBed). The outermost ring, where the skirt meets, and the rest stay put.
    std::vector<float> drawnGrid(int level, std::uint32_t steps, const std::optional<LotSea>& sea) const;

    const array3d::Array3D* grid() const { return grid_; }

private:
    float at(int level, int x, int y, bool& found) const;

    std::shared_ptr<const array3d::Array3D> kept_;
    const array3d::Array3D* grid_ = nullptr;
};

// Whether a level of the surface grid (content::kSurfaceGridInstance) is open at (x, y): the
// quarter of the tile holding the point has no surface there.
bool surfaceOpen(const array3d::Array3D& surface, int level, float x, float y);

// Whether one quarter of a tile has no surface. Quarters are in the grid's order: left, bottom,
// right, top, as the floor grid stores its patterns.
bool surfaceQuarterOpen(const array3d::Array3D& surface, int level, int x, int y, std::size_t quarter);
// Whether one quarter of a tile, in the same order, shows no floor: it has no pattern, or no surface.
bool floorQuarterEmpty(const content::Lot& lot, int level, int x, int y, std::size_t quarter);

// The name a script's material takes on a mesh group the lot's save cut a hole in. A counter top is
// saved as "<top>-cutout-<mask>", and the mask stays with the group, so that a top turning from clean
// to dirty keeps the sink's hole. Any other material or group keeps its name, as does a whole-model
// change (an empty group).
std::string withSavedCutout(const std::string& material, const std::string& group,
                            const std::vector<scenegraph::MaterialOverride>& saved);

// Whether a lot object is an extra tile of a multi-tile object. Its lead tile draws the whole model
// and shines its lights, and a scene record filed under an extra tile's id is left over from an
// earlier object.
bool isExtraTile(Assets& assets, const content::LotObject& object);

// A wall segment: its two ends and, at each, the heights of its bottom and top.
struct WallQuad {
    float x0, y0, x1, y1, bottom0, top0, bottom1, top1;
};

// A roof as the game builds it: heights in grid steps on points half a tile apart over the roof's
// rectangle and overhang (see roof_grid.cpp). Only roof types built this way so far have one.
struct RoofGrid {
    // gable (types 3, 4), hip (5), hipped shed (2), single slope (1), hip with a flat top (6)
    enum class Kind { gable, hip, shed, slope, flatHip };
    int type = 0;
    Kind kind = Kind::gable;
    // The saved roof id. Of two roofs meeting at the same height, the lower id keeps its top.
    std::uint32_t id = 0;
    float minX = 0, minY = 0;  // the first grid point
    int nx = 0, ny = 0;        // grid points along x and y
    float maxX() const;        // the last grid point
    float maxY() const;
    // The saved rectangle, the grid without its overhang.
    float rectMinX = 0, rectMinY = 0, rectMaxX = 0, rectMaxY = 0;
    float scale = 0.5f;        // rise per grid step (the saved slope)
    float eave = 0;            // the height of the eaves' storey
    int level = 0;             // the level the roof is saved on
    bool ridgeAlongX = true;
    // Which way the roof lies, as the game keeps it: for gables and hips the ridge runs along x, for
    // sheds and slopes the roof is longer along y. It sets which faces the ridge stands between.
    bool lengthwise = true;
    int high = -1;             // a shed's or slope's high side: 0 low x, 1 high x, 2 low y, 3 high y
    int cap = 0;               // a flat-topped hip's height, in grid steps
    std::vector<float> steps;  // per point (row by row), in grid steps
    // A pagoda's pieces follow the heights of the plain roof of its shape (empty: `steps`).
    std::vector<float> shapeSteps;
    float peak = 0;

    // Pagodas (types 16 to 18) are built only when `pagodas` gives the install's settings.
    [[nodiscard]] static std::optional<RoofGrid> of(const roofs::Roof& roof, float eave,
                                                    const content::PagodaTuning* pagodas = nullptr);
    // Which way the triangles at a cell point (row + col even: split along (0,0)-(1,1)).
    int parity(int row, int col) const;
    // Facing bits, by a triangle's uphill direction: 1 -x, 2 +x, 4 -y, 8 +y. Another roof touching
    // this one at a ridge or hip point does not join a triangle facing one of the point's bits.
    int ridgeMask(int row, int col) const;  // on the ridge (the highest points), 0 elsewhere
    int hipMask(int row, int col) const;    // on a hip (a diagonal from a corner), 0 elsewhere
    // A grid point's height in a layer (0 the top, 1 between the edge board's bands, 2 the underside).
    float z(int row, int col, int layer) const;
    // The top's height anywhere over the grid.
    float surface(float x, float y) const;
    // The top's height at a grid point (none elsewhere or outside the grid).
    [[nodiscard]] std::optional<float> pointHeight(float x, float y) const;
    // The top's height as a roof on fromLevel sees it: for a lower level only within the walls, for
    // its own level or above out to the overhang's edge. The lowest float elsewhere.
    float heightFrom(float x, float y, int fromLevel) const;
    // Whether a point is on the grid, edges included.
    bool inGrid(float x, float y) const;
    // Whether a point is on the grid but outside the saved rectangle.
    bool inOverhang(float x, float y) const;
};

// A diagonal roof (types 10 to 14 and the pagodas 19 to 21): points a quarter tile apart along both
// diagonals over the saved diamond and its overhang, built like the grid roof of its shape.
struct DiagonalRoof {
    int type = 0;
    std::uint32_t id = 0;
    int level = 0;  // the saved level
    std::array<std::array<float, 2>, 4> corners{};  // the grid's left, bottom, right and top corners
    std::array<std::array<float, 2>, 4> walls{};    // the same corners of the saved diamond, inside the overhang
    int nx = 0, ny = 0;          // grid points along (1, 1) and (-1, 1)
    std::vector<float> steps;    // per point, row (along (-1, 1)) by row, in grid steps
    std::vector<float> shapeSteps;  // a pagoda's plain roof's, which its pieces follow (empty: `steps`)
    float scale = 0.5f;          // rise per grid step across the slope
    float base = 0;              // the floor height under the first saved corner
    bool overhang = true;        // the eaves reach past the walls
    // Whether a gable's ridge runs along (1, 1), and which way the saved corners run along each diagonal.
    bool lengthwise = false, upRight = false, upLeft = false;
    // The tiles under the saved diamond, edges included.
    std::vector<std::array<int, 2>> tiles;

    [[nodiscard]] static constexpr bool hasType(std::uint32_t type) { return (type >= 10 && type <= 14) || (type >= 19 && type <= 21); }
    // `tuning` shapes the pagodas (types 19 to 21).
    [[nodiscard]] static std::optional<DiagonalRoof> of(const roofs::Roof& roof, float base, const content::PagodaTuning& tuning = {});
    // A grid point's place on the lot.
    std::array<float, 2> at(int i, int j) const;
    // A grid point's height, 0 off the grid.
    float z(int i, int j) const;
    // A grid point's height in a layer (0 the top, 1 between the edge board's bands, 2 the underside).
    float z(int i, int j, int layer) const;
    // The top's height at a point as the sun's shadow reads it, the lowest float off the grid.
    float height(float x, float y) const { return heightFrom(x, y, level); }
    // The same as a roof on fromLevel sees it. A lower level sees the overhang too, unlike a straight
    // roof's, but not its very edge.
    float heightFrom(float x, float y, int fromLevel) const;
    // Whether a point is on the grid, edges included, and whether it is inside the saved diamond.
    bool inGrid(float x, float y) const;
    bool inWalls(float x, float y) const;
    // The drawn top's height anywhere over the grid, on its triangles.
    float surface(float x, float y) const;
    // Where the drawn top bends on the way from p to q, as fractions of the way, with 0 and 1.
    std::vector<float> bends(const std::array<float, 2>& p, const std::array<float, 2>& q) const;
    // Facing bits as a grid roof's. A point is on the ridge when it is as high as top(), which a
    // single slope never reaches and a hipped shed has twice too high, so neither marks a ridge.
    int ridgeMask(int i, int j) const;
    int hipMask(int i, int j) const;

    // The plain type whose shape the roof keeps: a pagoda's (19 to 21) is 12, 10 or 13.
    int shape() const;

private:
    float top() const;
};

// A cone, dome or octagonal spire (types 7 to 9). A spire reaches a tile past its rectangle, within the
// lot (lotWidth x lotHeight tiles).
struct RoundRoof {
    int type = 0;
    int level = 0;  // the saved level
    float minX = 0, minY = 0, maxX = 0, maxY = 0;  // with the overhang
    float slope = 0.5f;  // the saved slope
    float base = 0;      // the floor height the roof stands on

    [[nodiscard]] static std::optional<RoundRoof> of(const roofs::Roof& roof, float lotWidth, float lotHeight);
    // Half the diagonal, which the game takes for the radius and the rise whatever the rectangle's shape.
    float radius() const;
    // The top's height as a roof on fromLevel sees it and whether a point is on the roof, as RoofGrid
    // has them. They know the rectangle round the roof, not its outline.
    float heightFrom(float x, float y, int fromLevel) const;
    bool inGrid(float x, float y) const;
    // The rectangle's low and high corners (x, y, x, y).
    std::array<float, 4> withoutOverhang() const;
};

// The corners round (0, 0) of a spire `width` tiles wide with its overhang, each moved out by `extra`.
std::array<std::array<float, 2>, 8> spireCorners(float width, float extra);

// A roof that casts the sun's shadow, of one of the kinds.
struct ShadowRoof {
    std::optional<RoofGrid> grid;
    std::optional<DiagonalRoof> diagonal;
    std::optional<RoundRoof> round;
};

// Whether a roof on otherLevel can cover or meet one on `level`. The game looks among the roofs
// saved from one level below to two above `level` counted up from the lot's lowest level, while it
// files roofs by their saved level. So on a lot with a level below the ground, a roof never sees the
// roofs one level down.
bool roofWithinReach(int level, int otherLevel, int lowestLevel);

// Whether a saved roof's corners and slope are real numbers on a lot-sized area. A broken file's
// roof is left out rather than built huge.
bool sensibleRoof(const roofs::Roof& roof);
// An id for a new roof: one past the highest, or the lowest free one when that is the last there is.
std::uint32_t unusedRoofId(const std::vector<roofs::Roof>& roofs);

// A roof's shape: its height anywhere is the lowest of the planes rising from its sloped edges. Its
// gable ends are left open, to be closed by the walls under them.
struct RoofShape {
    float eave = 0, slope = 1;
    float thickness = 0;  // the slab's depth: its underside runs this far below its top
    // Its sloped faces in plan, each with its plane: height = c + cx * x + cy * y.
    struct Face {
        std::vector<std::array<float, 2>> outline;
        std::array<float, 3> plane;
    };
    std::vector<Face> faces;
    std::vector<std::array<float, 4>> planes;  // a point on a sloped edge and its inward normal (x, y, nx, ny)
    // The lines under the gable ends (the sides of the roof's rectangle) from a to b, and outward.
    struct Gable {
        std::array<float, 2> a, b, out;
    };
    std::vector<Gable> gables;
    std::optional<RoofGrid> grid;  // when set, the roof's surface (the rest is not used)
    std::optional<DiagonalRoof> diagonal;  // the same for a diagonal roof

    float height(float x, float y) const;
    // Where the roof's height bends on the way from p to q, as fractions of the way, with 0 and 1.
    std::vector<float> bends(const std::array<float, 2>& p, const std::array<float, 2>& q) const;
};


// An attic wall (the wall style the game adds under a roof's gable end) reaches from its floor to the
// underside of the roofs it closes (the higher one where it closes two), above or below its own top.
// With none it keeps its own top.
struct WallCeiling {
    std::vector<const RoofShape*> gables;

    float at(float x, float y, float top) const;
    // Where the top bends on the way from p to q, as fractions of the way, with 0 and 1.
    std::vector<float> bends(const std::array<float, 2>& p, const std::array<float, 2>& q) const;
};

// A wall segment drawn with thickness: the material of each side by name (empty: not drawn) and
// where each side's edge ends at both ends of the segment.
struct ThickWall {
    WallQuad q;
    // How far its bottom and its top are at its middle above a straight line between its ends. A diagonal
    // wall crosses its tile's middle, whose height is the average of all four corners.
    float bottomRise = 0, topRise = 0;
    std::array<std::int32_t, 2> points{};  // wall graph point ids at (x0, y0) and (x1, y1)
    int level = 0;
    bool thick = true;  // wall styles without thickness (deck skirts) are a single plane
    float halfThickness = kWallThickness / 2;  // a stage's sides are thinner than other walls
    // The covering runs a full storey up from the wall's bottom instead of down from its top, as on
    // walls whose style doesn't need a flat top (attic walls). A stage's sides and half walls show the
    // foot of their paint, with its baseboard.
    bool coveringFromBottom = false;
    float coveringAbove = 0;  // how far over its top the covering starts: a deck's side hangs it from the floor above
    // A free end shows the paint of the side it is on the left of, as seen from that side, instead of
    // the top's material (walls and half walls, not stage sides).
    bool coveredEnds = false;
    // A side looking outdoors (as the lot's light counts it) takes the outdoor light for its facing,
    // flat and without shadows, instead of the lot's wall light (half walls, which it leaves out).
    bool flatOutdoorLight = false;
    bool cuttable = true;  // the wall style may be cut down in views (foundations and deck skirts not)
    // The style lets light through (walls.txt blocksLight false, but not the pool's edge or a
    // stage's side): the game draws it with its pattern's own material, lit as things outdoors, without a light map.
    bool clear = false;
    bool blocksLight = true;  // the style's own blocksLight
    float cutHeight = kCutWallHeight;  // how high it and the walls it meets stand when cut down
    bool stageSide = false;  // a stage's side, which takes the foot of a wall face's light
    bool toRoof = false;   // an attic wall: up to the roof over it (see WallCeiling)
    bool foundation = false;  // a foundation's side, from the ground to its floor
    bool roomLeft = false, roomRight = false;  // a room, not outdoors, on that side
    // Indoors on that side by the game's room layer 0, which counts balconies and decks as outdoors.
    // Cutaway decides by it.
    bool indoorLeft = false, indoorRight = false;
    std::array<std::int32_t, 2> rooms{}, regions{};  // see WallInfo
    std::string left, right;
    std::string leftCovering, rightCovering;  // each side's covering, without door and window holes
    WallCeiling ceiling;
    std::string leftMask, rightMask;  // wall masks of doors and windows in this wall
    std::array<float, 2> leftA{}, leftB{}, rightA{}, rightB{};
    bool halfWall = false;
    bool onStage = false;  // a half wall standing on a stage
    // Another wall of its sort meets it at (x0, y0), at (x1, y1) (see joinWalls).
    std::array<bool, 2> joined{};
};

// The top of the space where three or more walls meet, which no wall's own top covers: the point
// and the side corners around it, each at its wall's top height there, under a roof the roof's.
struct WallHub {
    float x = 0, y = 0, top = 0, bottom = 0;
    std::vector<std::array<float, 2>> corners;
    std::vector<float> tops;  // by corner
    std::vector<std::size_t> walls;  // the walls meeting there
};

// A door or window's wall mask: the wall tile it cuts, as a tile offset from the object's own
// (east, south) and level, and the face it cuts by the direction it faces (n: the object's front).
struct WallMask {
    int east = 0, south = 0, level = 0;
    std::string face, material;
};

// Where along a wall face, as a fraction of the way, its top crosses the wall's own top, given how far
// above its own top the top is at each end (negative below). Empty when it doesn't cross between them.
// A wall closing a gable is drawn in two pieces, below and above its own top, split there.
std::optional<float> topCrossing(float above0, float above1);

// A floor quarter's texture turn as the lot saves it (a nibble per quarter, grid 0x20): 1 for none,
// 2, 4 and 8 for 3, 2 and 1 steps. Anything else is no turn, as the game reads it.
int floorTurnSteps(int nibble);

// Where on a floor's texture a point of the tile whose centre is `centre` lies, its texture turned
// `steps` times about the centre. Each step takes a quarter's corners to the previous quarter's
// (the quarters as the floor grid orders them), so the sun pattern's four tiles meet at its middle.
std::array<float, 2> turnedFloorPoint(const std::array<float, 2>& point, const std::array<float, 2>& centre, int steps);

// Where an object's floor height is read: at its own spot, or for one placed against the wall behind
// it (wall placement bit 0x4, object data 0x0D) half a tile back, in the middle of that tile edge.
// That keeps a window on a foundation's outer edge, or on sloped ground, level with the floor at the
// wall. `direction` is the saved facing (object data 1).
std::array<float, 2> floorPoint(float x, float y, std::int32_t direction, std::int16_t wallPlacement);

// The height an object stood at as the lot was saved, which the game keeps over its floor's: a wall
// shelf hung lower, a lily pad on the pond's surface. Empty when its scene record holds none, or holds
// another spot (an object held by another, or one moved since).
std::optional<float> savedHeight(const content::Lot& lot, const content::LotObject& object);

// Wall masks by lowercase model name, from material names "<model>_<east>_<south>_<level>_<face>_wallmask".
std::map<std::string, std::vector<WallMask>> wallMasks(const std::vector<std::string>& materialNames);

// The faces a wall mask may cut, as its name gives them.
inline constexpr std::array<std::string_view, 8> kWallMaskFaces{"n", "ne", "e", "se", "s", "sw", "w", "nw"};

// The material name the game looks up for a door or window's wall mask, without "_txmt": its model,
// then the tile's offset from the lead tile in the object's own frame, its storey above the lead's
// and the face, as "<model>_1e_0_0_n_wallmask". A model named with its group ("##0x1c050000!...")
// keeps it, so the mask is looked up in that group. Custom content has no name list to find these.
std::string wallMaskName(const std::string& model, const WallMask& tile);

// A lot's multi-tile objects' other parts by the id of their lead.
std::map<std::uint32_t, std::vector<const content::LotObject*>> partsByLead(Assets& assets, const content::Lot& lot);

// The tiles of an object standing at `place`, as offsets from it in its own frame (east, south,
// storey): its own first, then those of its other `parts`.
std::vector<WallMask> objectTiles(const content::Lot& lot, const content::LotObject& lead,
                                  const std::vector<const content::LotObject*>& parts, const Transform& place);

// Where an object's tile stands on the lot, in tiles.
struct TileSpot {
    float x = 0, y = 0;
    int level = 0;
};

// The same for an object of the running simulation, whose lead tile stands at `lead` and faces
// `direction` (object data 1). Objects bought since the lot opened are only there.
std::vector<WallMask> objectTiles(const TileSpot& lead, std::int32_t direction, const std::vector<TileSpot>& parts);

// A door or window's wall masks found by name, each of `tiles` tried with every face. Empty when its
// model has none.
std::vector<WallMask> wallMasksByName(Assets& assets, const std::string& model, const std::vector<WallMask>& tiles);

// A wall face a door or window cuts. `left` is the wall graph's left side, which faces (dy, -dx).
struct WallCut {
    std::size_t wall = 0;
    bool left = false;
    std::string material;
};
// The faces of `walls` a door or window's `masks` cut, placed at `place` on grid level `level`. A
// straight face's wall runs along the tile edge behind the mask's tile, a diagonal one's through its middle.
std::vector<WallCut> wallCuts(const std::vector<ThickWall>& walls, const std::vector<WallMask>& masks, const Transform& place, int level);

// The walls an object hides with when a view cuts them down, as the game picks them: only an object
// it treats as a window (object data 8 bit 0x400, wall lamps among them), and then the walls along
// the tile edges its wall placement (object data 0x0D) names. Bits 0x1, 0x2, 0x4 and 0x8 name the
// edge in front, to the left (-x), behind and to the right (+x), and 0x10 and 0x40 the two diagonals,
// all in the object's own frame (+y its front). Bit 0x1000 leaves it out. Ceiling lamps and hanging
// plants name no edge, so they stay. Each wall is given by its middle, in tiles from the object's
// centre.
std::vector<std::array<float, 2>> hidesWithWalls(std::int16_t flags, std::int16_t wallPlacement);

// The tile edges a door or window stands in (object definition type 8 or 9, a fence gate is a door),
// where the game leaves out a fence rail. These are the edges its wall placement (object data 0x0D)
// names with bits 0x1, 0x2, 0x4 and 0x8, in the object's own frame as for hidesWithWalls. Other
// objects stand in none. Whether the diagonal bits count is not known yet. Each edge is given by its
// middle, in tiles from the object's centre.
std::vector<std::array<float, 2>> doorwayEdges(int definitionType, std::int16_t wallPlacement);

// Joins the walls meeting at each wall graph point: going around the point, each wall's side line
// ends where it meets the facing side line of the next wall (mitred corners, T and cross joins). Full
// walls, attic walls, half walls, half walls on a stage and stage sides each join only their own sort.
std::vector<WallHub> joinWalls(std::vector<ThickWall>& walls);

// The hub's upright face across each wall's end, facing along that wall, as four points: bottom
// left, bottom right, top right, top left as seen from the wall. A standing wall hides its face.
// With the wall cut down, the face closes the gap it leaves between the walls still standing, as the
// game's join shows the wall top's colour there.
std::vector<std::array<std::array<float, 3>, 4>> hubEndFaces(const WallHub& hub);

struct UncutGround {
    std::size_t between = 0;
    std::vector<std::vector<std::uint32_t>> indices;
};

// A lot's ground as drawn, kept to move its points (see moveLotGround). The terrain and ground grid
// meshes share `columns` by `rows` points, `steps` to a tile, then the points cut cells add.
struct LotGround {
    struct Between {
        std::uint32_t i = 0, j = 0;
        float fx = 0, fy = 0;  // across the cell, 0 to 1
    };
    std::vector<int> meshes;  // the terrain mesh and the ground grid mesh
    std::uint32_t steps = 0, columns = 0, rows = 0;
    int level = 0;  // the grid level drawn
    std::optional<LotSea> sea;
    std::vector<Between> between;
    // The paints drawn, as the part of the terrain mesh and the paint's number on the lot, and whether
    // their edge row and column take the strengths before them (see drawTerrain).
    std::vector<std::pair<std::size_t, std::uint32_t>> paints;
    bool smoothEdge = false;
    int grid = -1;  // the ground grid mesh
    // The ground grid's triangles on every quarter tile, each inside one quarter, before those with
    // a floor are left out (see regridLotGround).
    std::vector<std::uint32_t> gridQuarters;
    std::optional<UncutGround> uncut;  // while holes are cut in it (see cutGroundHoles)
};

// Middles of wall segments (doubled, so they are whole numbers) by level.
using EdgeKey = std::tuple<int, int, int>;
inline EdgeKey edgeKey(float x0, float y0, float x1, float y1, int level) {
    return {static_cast<int>(std::lround(x0 + x1)), static_cast<int>(std::lround(y0 + y1)), level};
}

// A lot's walls as drawn, kept to draw them again after they change (see rebuildLotWalls).
struct LotWalls {
    // Every edge of the lot's room graph, with a wall, a fence or nothing drawn on it.
    std::set<EdgeKey> edges;
    std::vector<ThickWall> walls;        // in the lot's own space, with their door and window cuts
    std::vector<std::size_t> instances;  // the scene's instances drawing them, their hubs and the fences' rails and posts
    int firstWall = 0;                   // where walls[0] is in the scene's walls
    float groundCutHeight = kCutWallHeight;  // how high cut walls stand on the ground storey
    Transform place;                     // from the lot's space to the scene's
    // The roof shapes attic walls reach up to (WallCeiling::gables points into them).
    std::vector<std::shared_ptr<const RoofShape>> gables;
    // Walls taken out while doors or windows were tied to them, with those objects' instances, so a
    // wall built there again gets its cuts back.
    struct Gone {
        ThickWall wall;
        std::vector<std::size_t> tied;
    };
    std::vector<Gone> gone;
    // The fence posts a gate leaves out, by grid level and point.
    std::set<std::tuple<int, float, float>> hiddenPosts;
};

// A light-map rect a wall face reads, as texture coordinates: u0, v0 (its top) and u1, v1 (its bottom).
using LightRect = std::array<float, 4>;

// A wall's faces: each side's covering, its top (in `topMaterial`, the texture tiled once a tile over the
// ground plan, its ends too). With `cutHeight` they are cut down to that
// height above its bottom, otherwise up to its ceiling. With `lightRects` (left, right side), the
// sides also get light-map coordinates as the game lays them: along the face from its start to
// its end (cut short at inside corners), from the bottom of the rect up a storey, or up the wall's height
// in whole metres. Cut down, a wall shows its whole light squeezed into what stands. `loweredEnds` says
// which ends are cut down (1 the start, 2 the end). With one of them, the top slopes from the other
// end down to the middle.
void addThickWall(SceneBuilder& builder, Surfaces& surfaces, const ThickWall& w, int topMaterial, float cutHeight = 0,
                  const std::array<std::optional<LightRect>, 2>* lightRects = nullptr, int loweredEnds = 3);

// How many whole metres high a wall stands between its lowest bottom and its highest top end.
int metresHigh(const ThickWall& w);

// How many metres of light each of a wall's faces has in the light map, 1 to 4: a storey's three, except
// for foundations and attic walls, which have their own height.
int lightMetres(const ThickWall& w);

// The materials a roof is drawn with.
struct RoofLook {
    int top = -1, under = -1, trim = -1, edges = -1, cap = -1, valley = -1;
    int atlas = -1;  // the whole top texture (grid roofs pick their pieces from it)
};

// A grid roof's top, underside and edge board. `others` are the lot's other grid roofs, which cut
// this one where they are above it and change the pieces where they meet it.
void addRoofGrid(Surfaces& surfaces, const RoofGrid& roof, const std::vector<const RoofGrid*>& others, const RoofLook& look);

// A diagonal roof's top, underside and edge board, built like a grid roof's. Other roofs do not cut
// it or change its pieces yet.
void addDiagonalRoof(Surfaces& surfaces, const DiagonalRoof& roof, const RoofLook& look);

// A round roof as the game builds it. False for other types.
bool addRoundRoof(Surfaces& surfaces, const roofs::Roof& roof, float eave, const RoofLook& look, float lotWidth, float lotHeight);

// The Seasons greenhouse roof: a glass gable built from model pieces, with no shingles.
constexpr std::uint32_t kGreenhouseRoof = 15;

// One piece of a greenhouse roof: its model, where it stands and its turn about the vertical.
struct GreenhousePiece {
    std::string model;
    float x = 0, y = 0, z = 0, angle = 0;
};

// A greenhouse roof's pieces, eaves at height `eave`: one per tile, rising one unit per tile
// to the ridge, and a stack at each gable end one tile past the rectangle.
std::vector<GreenhousePiece> greenhousePieces(const roofs::Roof& roof, float eave);
// The material it shows in while it is dragged, by its colour.
std::string greenhousePreviewGlass(const roofs::Roof& roof);

// A roof over its rectangle, eaves at height `eave`. `slope` is rise over run.
RoofShape addRoof(Surfaces& surfaces, const roofs::Roof& roof, float eave, float slope, const RoofLook& look);

// Where roof `a` runs into roof `b` (a dormer into the main roof): a strip of `material` along the
// line where their surfaces meet.
void addValleys(Surfaces& surfaces, const RoofShape& a, const RoofShape& b, int material);

inline constexpr const char* kPoolWaterName = "pool water";
inline constexpr const char* kPoolGridName = "pool grid";
// A lot's ponds have both surfaces, and the weather decides which one shows.
inline constexpr const char* kPondWaterName = "pond water";
// Each has a mesh of its own.
inline constexpr const char* kCurvedPoolWallName = "curved pool wall";
inline constexpr const char* kPondIceName = "pond ice";
// Shows the ponds' ice in place of their water, or the water again. Ponds keep their water where the
// game has no ice. The instances changed are returned.
std::vector<std::size_t> freezePonds(Scene& scene, bool frozen);

} // namespace ts2::scene
