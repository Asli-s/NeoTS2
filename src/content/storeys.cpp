#include "content/storeys.hpp"

#include "content/awnings.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>

namespace ts2::content {

namespace {

constexpr float kStoreyHeight = 3.0f;

// Each grid's element size and the byte its elements get on a new storey. The heights and the locked
// tiles take theirs from the storey below instead. Room 0 is outside.
struct NewCells {
    std::uint32_t instance = 0;
    std::size_t elementSize = 0;
    std::uint8_t fill = 0;
};
constexpr std::array kNewCells{
    NewCells{kFloorGridInstance, 8, 0x00},
    NewCells{kFloorTurnGridInstance, 2, 0x11},
    NewCells{kFloorHeightGridInstance, 4, 0x00},
    NewCells{kLockedTileGridInstance, 1, 0x00},
    NewCells{kSurfaceGridInstance, 4, 0x01},
    NewCells{kRoomGridInstance, 8, 0x00},
    NewCells{0x0A, 8, 0x00},
    NewCells{0x0B, 8, 0x00},
    NewCells{kPlatformRegionGridInstance, 16, 0xFF},
    NewCells{kAwningGridInstance, 8, 0xFF},
    NewCells{0x5D00, 2, 0x00},
    NewCells{0x5D01, 8, 0x00},
    NewCells{0x5D02, 2, 0x11},
};

const NewCells* newCellsOf(std::uint32_t instance) {
    const auto it = std::ranges::find(kNewCells, instance, &NewCells::instance);
    return it == kNewCells.end() ? nullptr : &*it;
}

// The platform regions' grid has a level less than the lot. Whether the grid has the levels it should
// and its cells fill them. One with no levels has no element size yet.
bool agrees(std::uint32_t instance, const array3d::Array3D& grid, std::int64_t levels) {
    const NewCells* cells = newCellsOf(instance);
    const std::int64_t own = levels - (instance == kPlatformRegionGridInstance ? 1 : 0);
    return cells != nullptr && grid.levels == own && (own == 0 || grid.elementSize == cells->elementSize) &&
           grid.elements.size() == static_cast<std::size_t>(grid.width) * grid.height * grid.levels * grid.elementSize;
}

void addLevel(std::uint32_t instance, array3d::Array3D& grid) {
    const NewCells& cells = *newCellsOf(instance);
    grid.elementSize = cells.elementSize;
    const std::size_t level = static_cast<std::size_t>(grid.width) * grid.height * grid.elementSize;
    const std::size_t before = grid.elements.size();
    grid.elements.resize(before + level, cells.fill);
    ++grid.levels;
    if (instance == kLockedTileGridInstance) {
        std::copy_n(grid.elements.begin() + static_cast<std::ptrdiff_t>(before - level), level, grid.elements.begin() + static_cast<std::ptrdiff_t>(before));
    } else if (instance == kFloorHeightGridInstance) {
        for (std::size_t at = before; at < grid.elements.size(); at += sizeof(float)) {
            float height = 0;
            std::memcpy(&height, grid.elements.data() + at - level, sizeof height);
            height += kStoreyHeight;
            std::memcpy(grid.elements.data() + at, &height, sizeof height);
        }
    }
}

} // namespace

bool openStoreysTo(Lot& lot, std::int32_t level, std::int32_t highestOpened) {
    if (!lot.worldBounds || !lot.roomGraph || lot.roomGraph->firstLevel != lot.worldBounds->minLevel) {
        return false;
    }
    const std::int32_t highest = lot.worldBounds->maxLevel, wanted = std::min(level, highestOpened);
    if (wanted <= highest) {
        return false;
    }
    const std::int64_t levels = std::int64_t{highest} - lot.worldBounds->minLevel + 1;
    constexpr std::int64_t kMostLevels = 64;  // for broken files
    if (std::int64_t{wanted} - lot.worldBounds->minLevel + 1 > kMostLevels) {
        return false;
    }
    const auto graphAgrees = [levels](const auto& entry) { return entry.second.levels == levels; };
    if (!lot.grids.contains(kFloorGridInstance) || !lot.grids.contains(kFloorHeightGridInstance) || lot.roomGraph->levels != levels ||
        !std::ranges::all_of(lot.grids, [&](const auto& entry) { return agrees(entry.first, entry.second, levels); }) ||
        !std::ranges::all_of(lot.listGrids, graphAgrees) || !std::ranges::all_of(lot.wallLayers, graphAgrees)) {
        return false;
    }
    const std::int32_t added = wanted - highest;
    for (auto& [instance, grid] : lot.grids) {
        for (std::int32_t i = 0; i < added; ++i) {
            addLevel(instance, grid);
        }
    }
    for (auto& [instance, grid] : lot.listGrids) {
        grid.levels += static_cast<std::uint32_t>(added);
        grid.cells.resize(static_cast<std::size_t>(grid.width) * grid.height * grid.levels);
    }
    const auto raise = [added](wallgraph::WallGraph& graph) { graph.levels += added; };
    raise(*lot.roomGraph);
    for (auto& [instance, graph] : lot.wallLayers) {
        raise(graph);
    }
    for (auto& [instance, graph] : lot.layerGraphs) {
        raise(graph);
    }
    if (lot.stageWalls) {
        raise(*lot.stageWalls);
    }
    lot.worldBounds->maxLevel = wanted;
    return true;
}

} // namespace ts2::content
