#include "content/awning_edit.hpp"

#include <algorithm>
#include <cstring>
#include <utility>

namespace ts2::content {

namespace {

constexpr std::size_t kCellSize = 8;

} // namespace

array3d::Array3D emptyAwningGrid(std::uint32_t width, std::uint32_t height, std::uint32_t levels) {
    array3d::Array3D grid;
    grid.width = width;
    grid.height = height;
    grid.levels = levels;
    grid.elementSize = kCellSize;
    grid.elements.assign(static_cast<std::size_t>(width) * height * levels * kCellSize, 0xFF);
    return grid;
}

void applyAwnings(array3d::Array3D& grid, std::span<const AwningChange> changes, bool undo) {
    if (grid.elementSize != kCellSize) {
        return;
    }
    for (const auto& c : changes) {
        if (grid.contains(c.tile.level, c.tile.x, c.tile.y)) {
            std::memcpy(grid.at(c.tile.level, c.tile.x, c.tile.y).data(), (undo ? c.before : c.after).data(), kCellSize);
        }
    }
}

std::set<AwningTileKey> reshapeAwnings(array3d::Array3D& grid, const Awnings::WallBetween& shapeWalls) {
    std::set<AwningTileKey> unfit;
    const Awnings awnings(grid, shapeWalls);
    for (std::int32_t level = 0; level < static_cast<std::int32_t>(grid.levels); ++level) {
        for (std::int32_t x = 0; x < static_cast<std::int32_t>(grid.width); ++x) {
            for (std::int32_t y = 0; y < static_cast<std::int32_t>(grid.height); ++y) {
                const AwningTile tile{x, y, level};
                if (awnings.awningAt(tile) == -1) {
                    continue;
                }
                if (const std::int32_t shape = awnings.computeShape(tile); shape >= 0) {
                    std::memcpy(grid.at(level, x, y).data() + sizeof shape, &shape, sizeof shape);
                } else {
                    unfit.insert({level, x, y});
                }
            }
        }
    }
    return unfit;
}

AwningEdit::AwningEdit(array3d::Array3D& grid, Awnings::WallBetween shapeWalls, Awnings::WallBetween anyWall)
    : grid_(grid), shapeWalls_(std::move(shapeWalls)), anyWall_(std::move(anyWall)) {}

AwningEdit::Cell AwningEdit::read(const AwningTile& t) const {
    Cell cell{-1, -1};
    if (grid_.elementSize == kCellSize && grid_.contains(t.level, t.x, t.y)) {
        std::memcpy(cell.data(), std::as_const(grid_).at(t.level, t.x, t.y).data(), kCellSize);
    }
    return cell;
}

void AwningEdit::write(const AwningTile& t, const Cell& cell) {
    const auto known = std::ranges::find_if(changes_, [&](const AwningChange& c) { return c.tile.level == t.level && c.tile.x == t.x && c.tile.y == t.y; });
    if (known == changes_.end()) {
        changes_.push_back({t, read(t), cell});
    } else {
        known->after = cell;
    }
    std::memcpy(grid_.at(t.level, t.x, t.y).data(), cell.data(), kCellSize);
}

void AwningEdit::set(const AwningTile& t, std::int32_t id) {
    if (grid_.elementSize == kCellSize && grid_.contains(t.level, t.x, t.y)) {
        write(t, {id, -1});
    }
}

bool AwningEdit::reshapeFrom(const AwningTile& start, std::int32_t only) {
    std::vector<AwningTile> open{start};
    while (!open.empty()) {
        const AwningTile t = open.back();
        open.pop_back();
        // Awnings on the lot's outer ring of tiles are left as they are.
        if (t.x <= 0 || t.y <= 0 || t.x >= static_cast<std::int32_t>(grid_.width) - 1 || t.y >= static_cast<std::int32_t>(grid_.height) - 1) {
            continue;
        }
        const auto [id, shape] = read(t);
        // One without a shape was reached already.
        if (id == -1 || shape == -1) {
            continue;
        }
        if (only != -1 && id != only) {
            return false;
        }
        set(t, id);
        const std::array<std::int32_t, 2> a{t.x, t.y}, b{t.x + 1, t.y}, c{t.x + 1, t.y + 1}, d{t.x, t.y + 1};
        if (!anyWall_(b, c, t.level)) {
            open.push_back({t.x + 1, t.y, t.level});
        }
        if (!anyWall_(a, d, t.level)) {
            open.push_back({t.x - 1, t.y, t.level});
        }
        if (!anyWall_(d, c, t.level)) {
            open.push_back({t.x, t.y + 1, t.level});
        }
        if (!anyWall_(a, b, t.level)) {
            open.push_back({t.x, t.y - 1, t.level});
        }
    }
    return true;
}

bool AwningEdit::reshapeBeside(const std::array<std::int32_t, 2>& low, const std::array<std::int32_t, 2>& high, std::int32_t level, std::int32_t only) {
    // The tiles right beside the rectangle count whether or not a wall stands between.
    for (std::int32_t x = low[0]; x < high[0]; ++x) {
        if (!reshapeFrom({x, low[1] - 1, level}, only) || !reshapeFrom({x, high[1], level}, only)) {
            return false;
        }
    }
    for (std::int32_t y = low[1]; y < high[1]; ++y) {
        if (!reshapeFrom({low[0] - 1, y, level}, only) || !reshapeFrom({high[0], y, level}, only)) {
            return false;
        }
    }
    return true;
}

bool AwningEdit::put(const std::array<std::int32_t, 2>& low, const std::array<std::int32_t, 2>& high, std::int32_t level, std::int32_t id) {
    for (std::int32_t x = low[0]; x < high[0]; ++x) {
        for (std::int32_t y = low[1]; y < high[1]; ++y) {
            const auto was = read({x, y, level})[0];
            if (!grid_.contains(level, x, y) || (was != -1 && was != id)) {
                return false;
            }
            set({x, y, level}, id);
        }
    }
    return reshapeBeside(low, high, level, id);
}

void AwningEdit::take(const std::array<std::int32_t, 2>& low, const std::array<std::int32_t, 2>& high, std::int32_t level) {
    for (std::int32_t x = low[0]; x < high[0]; ++x) {
        for (std::int32_t y = low[1]; y < high[1]; ++y) {
            if (read({x, y, level})[0] != -1) {
                set({x, y, level}, -1);
            }
        }
    }
    (void)reshapeBeside(low, high, level, -1);
}

bool AwningEdit::fit() {
    const Awnings awnings(grid_, shapeWalls_);
    const auto touched = changes_;
    for (const auto& c : touched) {
        const std::int32_t id = awnings.awningAt(c.tile);
        if (id == -1) {
            continue;
        }
        const std::int32_t shape = awnings.computeShape(c.tile);
        if (shape == -1) {
            return false;
        }
        write(c.tile, {id, shape});
    }
    return true;
}

void AwningEdit::revert() {
    applyAwnings(grid_, changes_, true);
    changes_.clear();
}

} // namespace ts2::content
