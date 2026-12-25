#pragma once

#include "formats/array3d.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace ts2::content {

struct Lot;

// Per tile and level, an awning's id in awnings.txt and its shape (two 32-bit numbers), -1 for none.
constexpr std::uint32_t kAwningGridInstance = 0x1B;

// The models an awning of awnings.txt is built from, one for each kind of tile. An "H" model covers the
// half of a tile that a slanted side leaves.
enum class AwningModel : std::uint8_t { Tile, HCross, QCross, QExt, QT, QCap, HExt, HT, HCorner, HCap, HCapPole, Pole };
constexpr std::size_t kAwningModels = 12;

// A shape is one of 40: a model and how far it is turned, in eighths of a circle to the left.
constexpr std::int32_t kAwningShapes = 40;
struct AwningPiece {
    AwningModel model = AwningModel::Tile;
    int direction = 0;
};
AwningPiece awningPiece(std::int32_t shape);

struct AwningTile {
    std::int32_t x = 0, y = 0, level = 0;
};

// The awnings of a lot: the shape of each tile's piece and where its posts stand. Both follow from which
// tiles around have an awning of any kind and which tile sides have a plain or attic wall.
class Awnings {
public:
    // Whether such a wall stands between two neighbouring tile corners.
    using WallBetween = std::function<bool(const std::array<std::int32_t, 2>& a, const std::array<std::int32_t, 2>& b, std::int32_t level)>;

    // `grid` is the lot's awning grid, which must outlive this. Levels count from the grid's lowest.
    Awnings(const array3d::Array3D& grid, WallBetween wall) : grid_(grid), wall_(std::move(wall)) {}

    // The tile's awning, or -1.
    std::int32_t awningAt(const AwningTile& tile) const;
    // The shape saved with the tile, or the one worked out where none is saved. -1 without an awning.
    std::int32_t shapeAt(const AwningTile& tile) const;
    // The shape worked out from the tiles and walls around, or -1 where none fits.
    std::int32_t computeShape(const AwningTile& tile) const;
    // Where the tile's posts stand, 1/16 tile in from its corners. Most are part of the tile's own model,
    // and only those of QCap, HCorner and HCap tiles are drawn on their own.
    std::vector<std::array<float, 2>> posts(const AwningTile& tile) const;

private:
    std::optional<AwningPiece> pieceAt(const AwningTile& tile) const;
    bool hasModel(const AwningTile& tile, AwningModel model) const;
    bool wallBetween(const AwningTile& tile, int corner, int other) const;
    std::uint32_t wallsAround(const AwningTile& tile) const;
    int halfCornersBeside(const AwningTile& tile, int direction) const;
    std::vector<std::array<float, 2>> capPosts(const AwningTile& tile, int direction) const;
    std::vector<std::array<float, 2>> halfCornerPosts(const AwningTile& tile, int direction) const;

    const array3d::Array3D& grid_;
    WallBetween wall_;
};

// Where the posts of all the lot's awnings stand, on the game's axes, by level (0 for the ground).
std::map<std::int32_t, std::vector<std::array<float, 2>>> awningPosts(const Lot& lot);

// Whether a wall awnings take as one stands between two tile corners of the lot, as Awnings asks it.
Awnings::WallBetween awningWalls(const Lot& lot);

} // namespace ts2::content
