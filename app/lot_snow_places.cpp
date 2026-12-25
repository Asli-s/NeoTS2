#include "lot_snow_places.hpp"

#include "scene/lot_parts.hpp"
#include "scene/pool_water.hpp"
#include "scene/terrain_water.hpp"
#include "sim/object_snow.hpp"
#include "sim/outside_grid.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <utility>

namespace app {

namespace {

using ts2::content::Lot;

// The tiles with an object deep snow keeps off: one whose data 0x62 has bit 0x10 or 0x20, and those of
// categories 0x76 and 0x3D (object data 0x3B), but for two kinds of the latter.
std::set<std::pair<std::int32_t, std::int32_t>> clearedTiles(const ts2::sim::World& world) {
    constexpr std::size_t kCategory = 0x3B, kSnowFlags = 0x62;
    constexpr std::int16_t kFlattensSnow = 0x30, kClears = 0x76, kMostlyClears = 0x3D;
    static constexpr std::uint32_t kKept[2] = {0x4C8DA668, 0x2DBA063D};
    std::set<std::pair<std::int32_t, std::int32_t>> tiles;
    world.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const ts2::sim::SimObject& o) {
        const std::int16_t category = o.data[kCategory];
        const bool clears = (o.data[kSnowFlags] & kFlattensSnow) != 0 || category == kClears ||
                            (category == kMostlyClears && std::ranges::find(kKept, o.definition.guid()) == std::end(kKept));
        if (clears && !o.removed && o.tile && o.tile->level == 1) {
            tiles.emplace(o.tile->y, o.tile->x);  // a Sim position's x runs along the lot's y
        }
        return false;
    });
    return tiles;
}

// Everything that decides where snow lies on the lot, as it is built now.
struct LotSnowGround {
    LotSnowGround(std::shared_ptr<const Lot> given, const ts2::sim::World& world) : lot(std::move(given)), heights(*lot), reach(*lot, world) {
        for (std::size_t layer = 0; layer < 2; ++layer) {
            if (const auto graph = lot->layerGraphs.find(ts2::content::kLayerGraphInstances[layer]); graph != lot->layerGraphs.end()) {
                regions[layer] = ts2::sim::RoomMap(graph->second);
            }
        }
        for (const auto& q : ts2::scene::poolwater::waterQuarters(*lot)) {
            pools.insert(std::array{q.x, q.y, q.quarter});
        }
        if (const auto grid = lot->flatGrids.find(ts2::content::kWaterHeightGridInstance); grid != lot->flatGrids.end()) {
            water = &grid->second;
        }
    }

    std::shared_ptr<const Lot> lot;
    ts2::scene::Heights heights;
    std::array<ts2::sim::RoomMap, 2> regions;
    ts2::sim::SnowReach reach;
    std::set<std::array<int, 3>> pools;  // tile and quarter
    const ts2::terrain::Array2D* water = nullptr;
    std::set<std::pair<std::int32_t, std::int32_t>> cleared;
};

} // namespace

ts2::scene::SnowPlaces lotSnowPlaces(std::shared_ptr<const Lot> lot, const ts2::sim::World& world, bool poolStylePonds) {
    const auto on = std::make_shared<LotSnowGround>(std::move(lot), world);
    on->cleared = clearedTiles(world);
    ts2::scene::SnowPlaces p;
    const auto* grid = on->heights.grid();
    if (grid == nullptr || grid->width < 2 || grid->height < 2) {
        return p;
    }
    p.width = static_cast<std::int32_t>(grid->width) - 1;
    p.height = static_cast<std::int32_t>(grid->height) - 1;
    p.groundLevel = ts2::content::groundGridLevel(*on->lot);
    p.open = [on](std::int32_t storey, float x, float y) { return on->reach.open(storey, x, y); };
    p.openToDeep = [on](float x, float y) { return on->reach.unsheltered(0, x, y); };
    p.noRoom = [on](float x, float y) { return on->regions[0].roomAt(0, x, y) <= 0 && on->regions[1].roomAt(0, x, y) <= 0; };
    p.locked = [locked = world.lockedTile()](std::int32_t storey, std::int32_t x, std::int32_t y) { return locked && locked(storey, x, y).value_or(false); };
    p.beach = [on, side = world.lotShape().beachSide](float x, float y) {
        constexpr int kSandBands = 3;
        return on->lot->worldBounds && ts2::content::isBeachLocation(*on->lot->worldBounds, side, y, x, kSandBands);
    };
    p.pool = [on](float x, float y) {
        const float dx = x - std::floor(x) - 0.5f, dy = y - std::floor(y) - 0.5f;
        const int quarter = std::abs(dx) >= std::abs(dy) ? (dx < 0 ? 0 : 2) : (dy < 0 ? 3 : 1);
        return on->pools.contains(std::array{static_cast<int>(std::floor(x)), static_cast<int>(std::floor(y)), quarter});
    };
    p.wet = [on, ground = p.groundLevel](std::int32_t x, std::int32_t y) {
        for (const auto& [dx, dy] : {std::pair{0, 0}, std::pair{1, 0}, std::pair{1, 1}, std::pair{0, 1}}) {
            const auto top = on->water != nullptr ? ts2::scene::terrainwater::cornerHeight(*on->water, x + dx, y + dy) : std::nullopt;
            if (top && on->heights.corner(ground, static_cast<float>(x + dx), static_cast<float>(y + dy)) < *top) {
                return true;
            }
        }
        return false;
    };
    p.waterHeight = [on, ground = p.groundLevel, poolStylePonds](float x, float y) -> std::optional<float> {
        if (on->water == nullptr) {
            return std::nullopt;
        }
        const auto bed = [&](int cx, int cy) { return on->heights.corner(ground, static_cast<float>(cx), static_cast<float>(cy)); };
        return poolStylePonds ? ts2::scene::terrainwater::levelAround(*on->water, bed, x, y) : ts2::scene::terrainwater::drawnHeightAt(*on->water, x, y);
    };
    p.cleared = [on](std::int32_t x, std::int32_t y) { return on->cleared.contains({x, y}); };
    p.floorHeight = [on, ground = p.groundLevel](float x, float y) { return on->heights.blended(ground, x, y); };
    p.curvedPools = on->lot->curvedPools;
    constexpr std::uint32_t kWalls = 24;  // the walls and fences as built
    if (const auto walls = on->lot->wallLayers.find(kWalls); walls != on->lot->wallLayers.end()) {
        const ts2::wallgraph::PointIndex points(walls->second);
        for (const auto& w : walls->second.walls) {
            const auto *from = points(w.from), *to = points(w.to);
            if (from != nullptr && to != nullptr && from->level == 0 && to->level == 0) {
                p.walls.push_back({from->x, from->y, to->x, to->y});
            }
        }
    }
    return p;
}

std::optional<std::array<float, 2>> fencePlace(const ts2::scene::Instance& instance) {
    const bool rail = instance.name.starts_with("rail ");
    if (!rail && !instance.name.starts_with("post ") && !instance.name.starts_with("arch ") && !instance.name.starts_with("awning ")) {
        return std::nullopt;
    }
    float at[3] = {rail ? 0.5f : 0.0f, 0, 0};
    instance.transform.apply(at, true);
    return std::array{at[0], at[1]};
}

} // namespace app
