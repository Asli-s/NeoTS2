#pragma once

#include "content/awnings.hpp"

#include <array>
#include <cstdint>
#include <set>
#include <span>
#include <tuple>
#include <vector>

namespace ts2::content {

// One tile's awning and shape (see kAwningGridInstance) before and after a change.
struct AwningChange {
    AwningTile tile;
    std::array<std::int32_t, 2> before{-1, -1}, after{-1, -1};
};

// Writes the changes to a lot's awning grid, or with `undo` takes them back.
void applyAwnings(array3d::Array3D& grid, std::span<const AwningChange> changes, bool undo);

// A grid as a lot without one gets, with no awning on any tile.
array3d::Array3D emptyAwningGrid(std::uint32_t width, std::uint32_t height, std::uint32_t levels);

using AwningTileKey = std::tuple<std::int32_t, std::int32_t, std::int32_t>;  // level, x and y
// Works out the shape of every awning on the lot again, as its walls changed. Where no shape fits the tile
// keeps the one it has. Returns those tiles.
std::set<AwningTileKey> reshapeAwnings(array3d::Array3D& grid, const Awnings::WallBetween& shapeWalls);

// Puts awnings on a lot's grid or takes them off, as the awning tool and the sledgehammer do. The awnings
// next to the change get new shapes, and so do those connected to them with no wall or fence between.
class AwningEdit {
public:
    // `shapeWalls` are the walls that shape awnings (see awningWalls) and `anyWall` every wall and fence.
    // `grid` must outlive this.
    AwningEdit(array3d::Array3D& grid, Awnings::WallBetween shapeWalls, Awnings::WallBetween anyWall);

    // Puts awning `id` on every tile from `low` up to but not including `high`. False when one has another
    // awning or touches one with no wall between. The grid then keeps what was done so far, to be reverted.
    bool put(const std::array<std::int32_t, 2>& low, const std::array<std::int32_t, 2>& high, std::int32_t level, std::int32_t id);
    // Takes the awnings off those tiles.
    void take(const std::array<std::int32_t, 2>& low, const std::array<std::int32_t, 2>& high, std::int32_t level);
    // Gives the changed tiles their new shapes. False when none fits one of them.
    bool fit();
    // Puts the grid back as it was.
    void revert();
    // What changed, each tile once.
    const std::vector<AwningChange>& changes() const { return changes_; }

private:
    using Cell = std::array<std::int32_t, 2>;
    Cell read(const AwningTile& tile) const;
    void write(const AwningTile& tile, const Cell& cell);
    void set(const AwningTile& tile, std::int32_t id);
    // Clears the shapes of the awnings connected to `tile`. With `only` it stops with false at another kind.
    bool reshapeFrom(const AwningTile& tile, std::int32_t only);
    bool reshapeBeside(const std::array<std::int32_t, 2>& low, const std::array<std::int32_t, 2>& high, std::int32_t level, std::int32_t only);

    array3d::Array3D& grid_;
    Awnings::WallBetween shapeWalls_, anyWall_;
    std::vector<AwningChange> changes_;
};

} // namespace ts2::content
