#include "sim/beach_shape.hpp"

#include "content/terrain_edit.hpp"
#include "formats/qfs.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <map>
#include <utility>
#include <vector>

namespace ts2::sim {

namespace {

constexpr std::int32_t kSeaFloorRows = 8, kShoreRows = 12, kBeachRows = 20;
constexpr float kSeaFloorDepth = 3.0f, kShoreDrop = 1.36f, kShoreStep = 1.0f / 3.0f;
constexpr float kHighestOverSea = 10.0f, kMostFromBuilt = 1.0f;
// A neighborhood tile is this many lot tiles wide.
constexpr std::int32_t kLotTiles = 10;

// A lot's axes as its beach has them: `across` from the sea edge to the front, `along` the shore.
struct Shore {
    bool acrossX = false, seaAtEnd = false;
    std::int32_t across = 0, along = 0;  // lengths in tiles

    Shore(int side, std::int32_t width, std::int32_t depth)
        : acrossX(side % 2 == 0), seaAtEnd(side == 0 || side == 3), across(acrossX ? width : depth), along(acrossX ? depth : width) {}
    // The corner `row` rows from the sea edge and `at` along the shore.
    movedetail::Vertex corner(std::int32_t row, std::int32_t at) const {
        const std::int32_t a = seaAtEnd ? across - row : row;
        return acrossX ? movedetail::Vertex{a, at} : movedetail::Vertex{at, a};
    }
};

} // namespace

void shapeBeach(int side, std::int32_t width, std::int32_t depth, float sea, const PutLotCorner& put) {
    const Shore shore(side & 3, width, depth);
    // A lot is never this narrow in the game, so rows past its front are left out.
    for (std::int32_t row = 0; row < std::min(kBeachRows, shore.across - 1); ++row) {
        float height = sea;
        if (row < kSeaFloorRows) {
            height = sea - kSeaFloorDepth;
        } else if (row < kShoreRows) {
            height = sea - (1.0f - static_cast<float>(row - kSeaFloorRows) * kShoreStep) * kShoreDrop;
        }
        height = movedetail::roundCorner(height);
        for (std::int32_t at = 1; at < shore.along; ++at) {
            const auto c = shore.corner(1 + row, at);
            put(c.x, c.y, height);
        }
    }
}

bool beachMoved(std::uint32_t lotFlags) {
    constexpr std::uint32_t kBoth = kBeachLotFlag | kMovedLotFlag;
    return (lotFlags & kBoth) == kBoth;
}

void clearBeachMoved(dbpf::PackageImage& lot) {
    for (auto& r : lot.resources) {
        if (r.key.type != nhood::kLotInfoType) {
            continue;
        }
        if (auto info = nhood::readLotInfo(r.compressed ? qfs::decompress(r.bytes) : r.bytes)) {
            info->flags &= ~kMovedLotFlag;
            r = dbpf::storeResource(r.key, nhood::writeLotInfo(*info));
        }
    }
}

bool reshapeMovedBeach(content::Lot& lot, const MoveHood& hood, std::int32_t id) {
    const auto found = hood.lots.find(id);
    const auto heights = lot.grids.find(content::kFloorHeightGridInstance);
    if (found == hood.lots.end() || heights == lot.grids.end() || heights->second.elementSize != 4) {
        return false;
    }
    const auto& d = found->second;
    const auto& grid = heights->second;
    const auto columns = static_cast<std::int64_t>(d.own.width) * kLotTiles, rows = static_cast<std::int64_t>(d.own.depth) * kLotTiles;
    if (columns <= 0 || rows <= 0 || columns + 1 != grid.width || rows + 1 != grid.height) {
        return false;
    }
    const auto w = static_cast<std::int32_t>(columns), h = static_cast<std::int32_t>(rows);
    const std::int32_t level = content::groundGridLevel(lot);
    const TileRect rect = lotRectAt(d, {static_cast<std::int32_t>(d.x), static_cast<std::int32_t>(d.y), d.facing});
    const auto& ground = hood.terrain;
    if (!grid.contains(level, w, h) || rect.x0 < 0 || rect.y0 < 0 || rect.x1 < rect.x0 || rect.y1 < rect.y0 ||
        static_cast<std::uint32_t>(rect.x1) >= ground.heightColumns || static_cast<std::uint32_t>(rect.y1) >= ground.heightRows) {
        return false;
    }
    const float elevation = std::bit_cast<float>(d.elevation);
    std::map<std::pair<std::int32_t, std::int32_t>, float> put;
    const auto lotHeight = [&](const movedetail::Vertex& c) {
        const auto changed = put.find({c.x, c.y});
        return changed != put.end() ? changed->second : grid.f32(level, c.x, c.y, 0);
    };
    const auto hoodHeight = [&](const movedetail::Vertex& c) {
        const auto at = movedetail::lotCornerAt(d, c.x / kLotTiles, c.y / kLotTiles);
        return ground.heights[static_cast<std::size_t>(at.y) * ground.heightColumns + static_cast<std::size_t>(at.x)] - elevation;
    };
    const int side = d.own.ownFacing & 3;
    shapeBeach(side, w, h, ground.seaLevel - elevation, [&](std::int32_t x, std::int32_t y, float height) { put[{x, y}] = height; });
    // One neighborhood tile of an edge takes a straight line between its two corners' heights, unless
    // both corners have them already. The far corner is left to the next tile's line.
    const auto join = [&](const auto& corner, std::int32_t from) {
        const float first = hoodHeight(corner(from)), last = hoodHeight(corner(from + kLotTiles));
        if (lotHeight(corner(from)) == first && lotHeight(corner(from + kLotTiles)) == last) {
            return;
        }
        for (std::int32_t i = 0; i < kLotTiles; ++i) {
            const auto c = corner(from + i);
            put[{c.x, c.y}] = i == 0 ? first : static_cast<float>(i) * 0.1f * (last - first) + first;
        }
    };
    const Shore shore(side, w, h);
    for (std::int32_t row = 0; row < shore.across; row += kLotTiles) {
        for (const std::int32_t at : {shore.along, 0}) {
            join([&](std::int32_t r) { return shore.corner(r, at); }, row);
        }
    }
    for (std::int32_t at = 0; at < shore.along; at += kLotTiles) {
        join([&](std::int32_t a) { return shore.corner(0, a); }, at);
    }
    const auto bounds = lot.worldBounds.value_or(content::WorldBounds{});
    std::vector<content::GroundHeight> corners;
    corners.reserve(put.size());
    for (const auto& [at, height] : put) {
        corners.push_back({at.first + bounds.minX, at.second + bounds.minY, height});
    }
    content::TerrainChanges changes;
    content::setGround(lot, corners, changes);
    return true;
}

namespace movedetail {

namespace {

// The corner of a rect in the neighborhood `row` rows from its sea edge and `at` along the shore.
Vertex underShore(const TileRect& r, const Shore& shore, std::int32_t row, std::int32_t at) {
    const Vertex c = shore.corner(row, at);
    return {r.x0 + c.x, r.y0 + c.y};
}

} // namespace

bool beachFits(const Ground& ground, const TileRect& rect, const std::array<bool, 4>& roadSides, const std::array<float, 4>& elevations,
               std::optional<float> builtAt) {
    int side = -1;
    for (std::size_t i = 0; i < roadSides.size(); ++i) {
        if (roadSides[i]) {
            side = static_cast<int>(i);
        }
    }
    if (side < 0) {
        return false;
    }
    const float elevation = elevations[static_cast<std::size_t>(side)];
    if (!(elevation - ground.seaLevel() <= kHighestOverSea) || (builtAt && !(std::fabs(elevation - *builtAt) <= kMostFromBuilt))) {
        return false;
    }
    const Shore shore(side, rect.x1 - rect.x0, rect.y1 - rect.y0);
    for (std::int32_t at = 0; at <= shore.along; ++at) {
        const Vertex c = underShore(rect, shore, 0, at);
        if (ground.heightAt(c.x, c.y) <= ground.seaLevel()) {
            return true;
        }
    }
    return false;
}

void shapeBeachUnder(Ground& ground, const TileRect& rect, int side) {
    const Shore shore(side & 3, rect.x1 - rect.x0, rect.y1 - rect.y0);
    const float sea = roundElevation(ground.seaLevel()), floor = roundElevation(ground.seaLevel() - kSeaFloorDepth);
    for (std::int32_t at = 0; at <= shore.along; ++at) {
        for (std::int32_t row = 0; row < std::max(shore.across, 3); ++row) {
            const Vertex c = underShore(rect, shore, row, at);
            if (row == 0) {
                ground.setHeight(c.x, c.y, floor);
            } else if (row < 3 || ground.heightAt(c.x, c.y) < sea) {
                ground.setHeight(c.x, c.y, sea);
            }
        }
    }
}

} // namespace movedetail

} // namespace ts2::sim
