#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace ts2::content {

// The Build mode stairs tool's planning. Tiles and points are in the lot's object axes (an object's
// saved position), levels count from 0 for the ground storey. Edges are 1 for -x, 2 for +y, 4 for +x
// and 8 for -y. A staircase's facing is the way its run goes down: 0 along +y, 2 along -x, 4 along -y
// and 6 along +x. Its pieces' direction (object data 1) is facing + 4.

struct StairTile {
    std::int32_t x = 0, y = 0, level = 0;
    bool operator==(const StairTile&) const = default;
};

struct StairPoint {
    float x = 0, y = 0;
    std::int32_t level = 0;
};

// What the planner asks of the lot.
struct StairWorld {
    // Whether every quarter of the tile has a floor (always on the ground storey).
    std::function<bool(const StairTile&)> hasFloor;
    // A corner's height, and the floor's height at a point of its own storey (between corners the
    // heights are blended, no stage lift or water).
    std::function<float(const StairTile& corner)> cornerHeight;
    std::function<float(const StairPoint&)> floorHeight;
    std::function<bool(const StairTile&)> tileInLot;
    std::function<bool(const StairTile& corner)> cornerInLot;
    std::int32_t lowestLevel = 0;
    // Whether a ground storey corner is under pond water.
    std::function<bool(std::int32_t x, std::int32_t y)> cornerWet;
    // Whether a quarter of the tile (one edge bit) is in a stage, any quarter of the tile is, and a
    // quarter around a corner is in platform region 4.
    std::function<bool(const StairTile&, std::uint8_t quarter)> stageQuarter;
    std::function<bool(const StairTile&)> stageTile;
    std::function<bool(const StairTile& corner)> stageCorner;
    // Whether the four quarters one storey down share one region and it is a pool.
    std::function<bool(const StairTile&)> poolBelow;
    // Whether another object is in the way of a staircase piece at the tile's middle.
    std::function<bool(std::uint32_t guid, const StairTile&, int facing)> pieceBlocked;
    // Whether a wall stands from (ax, ay) to (bx, by) on the level, and the room walls of every level.
    std::function<bool(float ax, float ay, float bx, float by, std::int32_t level)> wallOn;
    struct Wall {
        float ax = 0, ay = 0, bx = 0, by = 0;
        std::int32_t level = 0;
    };
    std::function<std::vector<Wall>()> roomWalls;
    // The terrain check of putting a corner at a height (TerrainEdit::check with the wall flags), and
    // putting it there.
    std::function<bool(const StairTile& corner, float height)> cornerMay;
    std::function<void(const StairTile& corner, float height)> setCorner;
};

// A staircase product's pieces (modularstairs.txt). A missing bottom step is a step.
struct StairProduct {
    std::uint32_t landing = 0, placeholder = 0, step = 0, topStep = 0, bottomStep = 0;
    std::int32_t stepPrice = 0;
};

// A piece the builder adds, in the order the game adds them: where, its facing, the height its step
// stands at, its price, whether it is a step of the run, and object data 0x0D when it sets it. Returns
// false when the piece doesn't fit.
struct StairPiece {
    std::uint32_t guid = 0;
    StairPoint at;
    int facing = 0;
    float height = 0;
    std::int32_t price = 0;
    bool step = false;
    std::optional<std::int16_t> wallFlags;
};
using AddStairPiece = std::function<bool(const StairPiece&)>;

// A placement error code and where it is.
struct StairError {
    int code = 0;
    StairPoint at;
};

// The edge the stairs go down over, from the tile and edge under the cursor and where in the tile it is
// (fx, fy from 0 to 1).
std::uint8_t pickStairEdge(const StairWorld& world, const StairTile& tile, std::uint8_t edgeUnder, float fx, float fy);
// The edge under a point of a tile (fx, fy from 0 to 1).
std::uint8_t stairEdgeUnder(float fx, float fy);

// Where a staircase down from `tile` over `edge` meets the floor, as a click builds it. None, with the
// reasons in `errors`, when it doesn't.
std::optional<StairPoint> findStairBottom(const StairWorld& world, const StairProduct& product, const StairTile& tile,
                                          std::uint8_t edge, bool levelGround, std::vector<StairError>& errors);

// Builds the staircase from `tile` over `edge` down to `target`: corners levelled through the world when
// `levelGround`, pieces added through `add` when given. False, with the reasons in `errors`, when it
// can't be built. `wholeTiles` rounds the steps up to a whole number of tiles.
bool buildStairs(const StairWorld& world, const StairProduct& product, const StairTile& tile, std::uint8_t edge, bool wholeTiles,
                 const StairPoint& target, bool levelGround, const AddStairPiece* add, std::vector<StairError>& errors);

// A click's staircase: findStairBottom, then buildStairs to that point.
bool buildStairsDown(const StairWorld& world, const StairProduct& product, const StairTile& tile, std::uint8_t edge,
                     bool levelGround, const AddStairPiece* add, std::vector<StairError>& errors);

} // namespace ts2::content
