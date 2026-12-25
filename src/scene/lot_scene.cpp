#include "scene/lot_scene.hpp"
#include "scene/lot_scene_builder.hpp"

#include "content/awnings.hpp"
#include "content/lot.hpp"
#include "content/missing_walls.hpp"
#include "content/neighborhood.hpp"
#include "diag/log.hpp"
#include "diag/timing.hpp"
#include "formats/dbpf.hpp"
#include "formats/objd.hpp"
#include "formats/resource_types.hpp"
#include "scene/curved_pool.hpp"
#include "scene/light_map_texels.hpp"
#include "scene/lot_parts.hpp"
#include "scene/view.hpp"
#include "scene/pool_water.hpp"
#include "scene/terrain_water.hpp"
#include "scene/rig.hpp"
#include "scene/sim_builder.hpp"
#include "scene/sims.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string_view>
#include <tuple>

namespace sg = ts2::scenegraph;

namespace ts2::scene {

Heights::Heights(const content::Lot& lot) {
    if (const auto g = lot.grids.find(content::kFloorHeightGridInstance); g != lot.grids.end() && g->second.elementSize == 4) {
        grid_ = &g->second;
    }
}

Heights::Heights(std::shared_ptr<const array3d::Array3D> grid) : kept_(std::move(grid)), grid_(kept_.get()) {}

float Heights::at(int level, int x, int y, bool& found) const {
    found = grid_ != nullptr && grid_->contains(level, x, y);
    if (!found) {
        // Past the saved storeys (the top of an attic wall under the roof), a storey up from the
        // highest saved floor, so a window's hole in that wall lines up with the window.
        const int highest = grid_ != nullptr ? static_cast<int>(grid_->levels) - 1 : -1;
        if (highest >= 0 && level > highest && grid_->contains(highest, x, y)) {
            return grid_->f32(highest, x, y, 0) + static_cast<float>(level - highest) * kLevelHeight;
        }
        return static_cast<float>(level) * kLevelHeight;
    }
    return grid_->f32(level, x, y, 0);
}

float Heights::corner(int level, float x, float y) const {
    bool found = false;
    return at(level, static_cast<int>(std::lround(x)), static_cast<int>(std::lround(y)), found);
}

namespace {

// A beach lot's bed drops 3 within 2 tiles of the shore, while along the lot's sides its edge goes down
// evenly over the 10 tiles between the neighborhood's corners, which left a wall under water along both
// sides. Raises the points that `moves` marks until the bed falls no faster than those edges from the
// points that stay put or were raised, up to the sea's `level`. The rest keeps the game's slope, which
// the Sims' wading clips are made for. `h` holds `columns` by `rows` points, `steps` to a tile.
void raiseBeachBed(std::vector<float>& h, const std::vector<char>& moves, std::uint32_t columns, std::uint32_t rows, std::uint32_t steps, float level) {
    constexpr float kFall = 0.3f;  // a tile
    const float beside = kFall / static_cast<float>(steps), across = beside * 1.41421356f;
    std::vector<char> raised(h.size(), 0);
    const auto raise = [&](std::uint32_t i, std::uint32_t j, int di, int dj, float fall) {
        const std::size_t k = static_cast<std::size_t>(i) * rows + j;
        const std::size_t from = static_cast<std::size_t>(static_cast<int>(i) + di) * rows + static_cast<std::size_t>(static_cast<int>(j) + dj);
        if (moves[from] && !raised[from]) {
            return;
        }
        if (const float to = std::min(h[from], level) - fall; to > h[k]) {
            h[k] = to;
            raised[k] = 1;
        }
    };
    // Once from each corner of the grid to the other carries every point's height to all the others.
    for (std::uint32_t i = 1; i + 1 < columns; ++i) {
        for (std::uint32_t j = 1; j + 1 < rows; ++j) {
            if (moves[static_cast<std::size_t>(i) * rows + j]) {
                raise(i, j, -1, 0, beside);
                raise(i, j, 0, -1, beside);
                raise(i, j, -1, -1, across);
                raise(i, j, -1, 1, across);
            }
        }
    }
    for (std::uint32_t i = columns - 2; i > 0; --i) {
        for (std::uint32_t j = rows - 2; j > 0; --j) {
            if (moves[static_cast<std::size_t>(i) * rows + j]) {
                raise(i, j, 1, 0, beside);
                raise(i, j, 0, 1, beside);
                raise(i, j, 1, 1, across);
                raise(i, j, 1, -1, across);
            }
        }
    }
}

} // namespace

std::vector<float> Heights::drawnGrid(int level, std::uint32_t steps, const std::optional<LotSea>& sea) const {
    if (grid_ == nullptr || grid_->width < 2 || grid_->height < 2 || steps == 0) {
        return {};
    }
    const std::uint32_t columns = (grid_->width - 1) * steps + 1, rows = (grid_->height - 1) * steps + 1;
    std::vector<float> h(static_cast<std::size_t>(columns) * rows);
    for (std::uint32_t i = 0; i < columns; ++i) {
        for (std::uint32_t j = 0; j < rows; ++j) {
            const std::uint32_t x = i / steps, y = j / steps;
            const float fx = static_cast<float>(i % steps) / static_cast<float>(steps), fy = static_cast<float>(j % steps) / static_cast<float>(steps);
            bool found = false;
            const auto at = [&](std::uint32_t cx, std::uint32_t cy) {
                return this->at(level, static_cast<int>(std::min(cx, grid_->width - 1)), static_cast<int>(std::min(cy, grid_->height - 1)), found);
            };
            const float top = at(x, y) * (1 - fx) + at(x + 1, y) * fx;
            const float bottom = at(x, y + 1) * (1 - fx) + at(x + 1, y + 1) * fx;
            h[static_cast<std::size_t>(i) * rows + j] = top * (1 - fy) + bottom * fy;
        }
    }
    if (!sea || columns < 3 || rows < 3) {
        return h;
    }
    // A few passes of each point taking its neighbours' average, about a tile and a half across.
    constexpr int kPasses = 24;
    constexpr float kAboveSea = 0.6f;
    std::vector<char> moves(h.size(), 0);
    for (std::uint32_t i = 1; i + 1 < columns; ++i) {
        for (std::uint32_t j = 1; j + 1 < rows; ++j) {
            const std::size_t k = static_cast<std::size_t>(i) * rows + j;
            moves[k] = h[k] < sea->level + kAboveSea && sea->covers(static_cast<float>(i) / static_cast<float>(steps), static_cast<float>(j) / static_cast<float>(steps));
        }
    }
    if (sea->beachLot) {
        raiseBeachBed(h, moves, columns, rows, steps, sea->level);
    }
    std::vector<float> next = h;
    for (int pass = 0; pass < kPasses; ++pass) {
        for (std::uint32_t i = 1; i + 1 < columns; ++i) {
            for (std::uint32_t j = 1; j + 1 < rows; ++j) {
                const std::size_t k = static_cast<std::size_t>(i) * rows + j;
                if (!moves[k]) {
                    continue;
                }
                float sum = 0;
                for (int di = -1; di <= 1; ++di) {
                    for (int dj = -1; dj <= 1; ++dj) {
                        sum += h[static_cast<std::size_t>(static_cast<int>(i) + di) * rows + static_cast<std::size_t>(static_cast<int>(j) + dj)];
                    }
                }
                next[k] = sum / 9;
            }
        }
        h.swap(next);
        next = h;
    }
    return h;
}

float Heights::blended(int level, float x, float y) const {
    const float fx = std::floor(x), fy = std::floor(y);
    const auto at = [&](float cx, float cy) { return corner(level, cx, cy); };
    const float u = x - fx, v = y - fy;
    return (at(fx, fy) * (1 - u) + at(fx + 1, fy) * u) * (1 - v) + (at(fx, fy + 1) * (1 - u) + at(fx + 1, fy + 1) * u) * v;
}

float Heights::surface(int level, float x, float y) const {
    const float fx = std::floor(x), fy = std::floor(y);
    const float u = x - fx, v = y - fy;
    float sum = 0, weights = 0;
    for (const int dx : {0, 1}) {
        for (const int dy : {0, 1}) {
            bool found = false;
            const float h = at(level, static_cast<int>(fx) + dx, static_cast<int>(fy) + dy, found);
            const float w = (dx != 0 ? u : 1 - u) * (dy != 0 ? v : 1 - v);
            if (found && w > 0) {
                sum += h * w;
                weights += w;
            }
        }
    }
    return weights > 0 ? sum / weights : tile(level, x, y);
}

float Heights::tile(int level, float x, float y) const {
    float sum = 0;
    int n = 0;
    for (const int dx : {0, 1}) {
        for (const int dy : {0, 1}) {
            bool found = false;
            const float v = at(level, static_cast<int>(x) + dx, static_cast<int>(y) + dy, found);
            if (found) {
                sum += v;
                ++n;
            }
        }
    }
    return n ? sum / static_cast<float>(n) : static_cast<float>(level) * kLevelHeight;
}

bool isExtraTile(Assets& assets, const content::LotObject& object) {
    const auto* d = object.type ? assets.objectDefinition(object.type->guid) : nullptr;
    return d && d->field(objd::field::kMultiTileMasterId) != 0 && d->field(objd::field::kMultiTileSubIndex) != 0xFFFF &&
           object.state.data[lotscene::kLeadTileData] > 0 && object.state.data[lotscene::kLeadTileData] != static_cast<std::int32_t>(object.id);
}

std::map<std::uint32_t, std::vector<const content::LotObject*>> partsByLead(Assets& assets, const content::Lot& lot) {
    std::map<std::uint32_t, std::vector<const content::LotObject*>> parts;
    for (const auto& o : lot.objects) {
        if (isExtraTile(assets, o)) {
            parts[static_cast<std::uint32_t>(o.state.data[lotscene::kLeadTileData])].push_back(&o);
        }
    }
    return parts;
}

namespace {

std::vector<WallMask> tilesFrom(const Transform& place, int leadLevel, const std::vector<TileSpot>& parts) {
    std::vector<WallMask> tiles{{}};
    const Transform toObject = place.rigidInverse();
    for (const TileSpot& part : parts) {
        float at[3] = {part.x, part.y, 0};
        toObject.apply(at, true);
        // A part saved far off its lead (a broken file) names no tile of it.
        if (!std::isfinite(at[0]) || !std::isfinite(at[1]) || std::fabs(at[0]) > 64 || std::fabs(at[1]) > 64) {
            continue;
        }
        // The object's front is +y, and a mask name counts tiles south as positive.
        tiles.push_back({static_cast<int>(std::lround(at[0])), static_cast<int>(-std::lround(at[1])), part.level - leadLevel, {}, {}});
    }
    return tiles;
}

} // namespace

std::vector<WallMask> objectTiles(const content::Lot& lot, const content::LotObject& lead,
                                  const std::vector<const content::LotObject*>& parts, const Transform& place) {
    std::vector<TileSpot> spots;
    for (const auto* part : parts) {
        const auto& header = part->state.header;
        spots.push_back({header.location[1], header.location[0], content::gridLevel(lot, header.value1)});
    }
    return tilesFrom(place, content::gridLevel(lot, lead.state.header.value1), spots);
}

std::vector<WallMask> objectTiles(const TileSpot& lead, std::int32_t direction, const std::vector<TileSpot>& parts) {
    return tilesFrom(Transform::at(lead.x, lead.y, 0, lotscene::facingAngle(direction)), lead.level, parts);
}

std::vector<WallMask> wallMasksByName(Assets& assets, const std::string& model, const std::vector<WallMask>& tiles) {
    constexpr std::uint32_t kTxmt = 0x49596978;
    std::vector<WallMask> found;
    for (auto tile : tiles) {
        for (const auto face : kWallMaskFaces) {
            tile.face = face;
            tile.material = wallMaskName(model, tile);
            if (assets.byName(kTxmt, tile.material + "_txmt")) {
                found.push_back(tile);
            }
        }
    }
    return found;
}

namespace {

// The quarter of its tile a point lies in, by the nearest tile edge: x low, y high, x high, y low.
std::size_t nearestQuarter(float x, float y) {
    const float u = x - std::floor(x), v = y - std::floor(y);
    const std::array<float, 4> distance{u, 1 - v, 1 - u, v};
    return static_cast<std::size_t>(std::min_element(distance.begin(), distance.end()) - distance.begin());
}

} // namespace

bool surfaceOpen(const array3d::Array3D& surface, int level, float x, float y) {
    if (surface.elementSize != 4 || !(x >= 0) || !(y >= 0) || x >= static_cast<float>(surface.width) || y >= static_cast<float>(surface.height)) {
        return false;
    }
    const auto tileX = static_cast<std::int32_t>(x), tileY = static_cast<std::int32_t>(y);
    const auto quarters = surface.at(level, tileX, tileY);
    return quarters.size() == 4 && quarters[nearestQuarter(x, y)] == 0;
}

bool surfaceQuarterOpen(const array3d::Array3D& surface, int level, int x, int y, std::size_t quarter) {
    const auto quarters = surface.at(level, x, y);
    return surface.elementSize == 4 && quarters.size() == 4 && quarter < 4 && quarters[quarter] == 0;
}

bool floorQuarterEmpty(const content::Lot& lot, int level, int x, int y, std::size_t quarter) {
    const auto floors = lot.grids.find(content::kFloorGridInstance);
    if (floors == lot.grids.end() || floors->second.i16(level, x, y, quarter) == 0) {
        return true;
    }
    const auto surface = lot.grids.find(content::kSurfaceGridInstance);
    return surface != lot.grids.end() && surfaceQuarterOpen(surface->second, level, x, y, quarter);
}

std::string withSavedCutout(const std::string& material, const std::string& group,
                            const std::vector<scenegraph::MaterialOverride>& saved) {
    static constexpr std::string_view kCutout = "-cutout-";
    if (group.empty()) {
        return material;
    }
    const std::string low = lower(group);
    const auto named = std::find_if(saved.rbegin(), saved.rend(),
                                    [&](const scenegraph::MaterialOverride& o) { return lower(o.group) == low; });
    if (named == saved.rend()) {
        return material;
    }
    const auto mask = lower(named->material).find(kCutout);
    if (mask == std::string::npos) {
        return material;
    }
    return material.substr(0, lower(material).find(kCutout)) + named->material.substr(mask);
}

void setLotHeights(Scene& scene, const content::Lot& lot) {
    const Heights heights(lot);
    // Where something the simulation moves stands: the floor of its storey (1 = ground), kept past the lot.
    const auto kept = std::make_shared<const Heights>(heights.grid() ? std::make_shared<const array3d::Array3D>(*heights.grid()) : nullptr);
    const int groundLevel = content::gridLevel(lot, 1);
    scene.floorHeight = [kept, groundLevel](int storey, float x, float y) { return kept->surface(storey - 1 + groundLevel, x, y); };
    const auto waterGrid = lot.flatGrids.find(content::kWaterHeightGridInstance);
    const auto water = waterGrid != lot.flatGrids.end() ? std::make_shared<const terrain::Array2D>(waterGrid->second) : nullptr;
    scene.objectHeight = [kept, water, groundLevel](int storey, float x, float y, std::int32_t direction, std::int16_t wallPlacement,
                                                         std::int16_t placement) {
        const auto [fx, fy] = floorPoint(x, y, direction, wallPlacement);
        const float floor = kept->blended(storey - 1 + groundLevel, fx, fy);
        return lotscene::floatingHeight(water.get(), placement, storey == 1, x, y, floor).value_or(floor);
    };
    scene.groundLevel = groundLevel;
    scene.stageQuarter = nullptr;
    if (const auto regions = lot.grids.find(content::kPlatformRegionGridInstance); regions != lot.grids.end()) {
        const auto grid = std::make_shared<const array3d::Array3D>(regions->second);
        scene.stageQuarter = [grid](int level, int x, int y, std::size_t quarter) { return onStage(*grid, level, x, y, quarter); };
    }
    scene.boundsTopLevel = content::topGridLevel(lot);
    scene.hasFloor = nullptr;
    if (const auto floors = lot.grids.find(content::kFloorGridInstance); floors != lot.grids.end() && floors->second.elementSize == 8) {
        const auto grid = std::make_shared<const std::remove_cvref_t<decltype(floors->second)>>(floors->second);
        const auto openings = lot.grids.find(content::kSurfaceGridInstance);
        const auto surface = openings != lot.grids.end() ? std::make_shared<const array3d::Array3D>(openings->second) : nullptr;
        scene.hasFloor = [grid, surface, groundLevel](int level, float x, float y) {
            if (level < 0 || level >= static_cast<int>(grid->levels) || !(x >= 0) || !(y >= 0) || x >= static_cast<float>(grid->width) ||
                y >= static_cast<float>(grid->height)) {
                return false;
            }
            return level == groundLevel ||
                   (grid->i16(level, static_cast<int>(x), static_cast<int>(y), static_cast<int>(nearestQuarter(x, y))) != 0 &&
                    !(surface && surfaceOpen(*surface, level, x, y)));
        };
        scene.floorCorner = [kept, grid](int level, int x, int y) -> std::optional<float> {
            if (level < 0 || x < 0 || y < 0 || level >= static_cast<int>(grid->levels) || x >= static_cast<int>(grid->width) ||
                y >= static_cast<int>(grid->height)) {
                return std::nullopt;
            }
            for (int q = 0; q < 4; ++q) {
                if (grid->i16(level, x, y, q) != 0) {
                    return kept->corner(level, static_cast<float>(x), static_cast<float>(y));
                }
            }
            return std::nullopt;
        };
    }
}

namespace lotscene {

LotSceneStats LotSceneBuilder::build() {
    b_.setDrawShadows(true);
    edge_ = b_.colorMaterial("wall edge", {0.36f, 0.25f, 0.18f});
    // Wall tops: the game's wall_top material, its texture tiled and unlit (no light map or lights).
    wallTop_ = b_.textureMaterial("wall-top");
    if (wallTop_ >= 0) {
        b_.scene().materials[static_cast<std::size_t>(wallTop_)].unlit = true;
    } else {
        wallTop_ = edge_;
    }
    collectWalls();
    placeFencePosts();
    placeArches();
    placeAwnings();
    setLotHeights(b_.scene(), lot_);
    placeObjects();
    placeSims();
    cutWalls();
    shapeRoofs(lot_.roofs);
    drawWalls();
    drawTerrain();
    drawFloors();
    drawUpperGrids();
    drawPoolWater();
    drawCurvedPoolCorners();
    drawPondWater();
    placeRoofs();
    // The sky behind a lot by day, as the game's lot sky effect draws it (its plain-weather
    // skybox, seasons and weather pick others). Lighting the lot puts in its state's sky.
    b_.scene().skybox = assets_.textureFaces("skymap-generic-day-highres-envcube");
    keepWalls();
    return stats_;
}

void LotSceneBuilder::keepGables(LotWalls& kept) {
    std::map<const RoofShape*, const RoofShape*> copies;
    for (auto& w : kept.walls) {
        for (auto& g : w.ceiling.gables) {
            auto copy = copies.find(g);
            if (copy == copies.end()) {
                auto shape = std::make_shared<const RoofShape>(*g);
                copy = copies.emplace(g, shape.get()).first;
                kept.gables.push_back(std::move(shape));
            }
            g = copy->second;
        }
    }
}

// Keeps the walls as drawn, with copies of the roof shapes their attic tops follow.
void LotSceneBuilder::keepWalls() {
    auto kept = std::make_shared<LotWalls>();
    kept->walls = walls_;
    kept->instances = wallParts_;
    kept->firstWall = wallBase_;
    keepGables(*kept);
    kept->hiddenPosts = hiddenPosts_;
    kept->edges = roomEdges();
    for (auto& instance : b_.scene().instances) {
        if (instance.object != 0 && instance.mesh >= 0) {
            instance.wallShadows = wallShadowsAt(b_.scene().meshes[static_cast<std::size_t>(instance.mesh)], instance.transform, instance.level, *kept);
        }
    }
    b_.scene().lotWalls = std::move(kept);
}

std::set<EdgeKey> LotSceneBuilder::roomEdges() const {
    std::set<EdgeKey> out;
    if (!lot_.roomGraph) {
        return out;
    }
    const wallgraph::PointIndex pointById(*lot_.roomGraph);
    for (const auto& w : lot_.roomGraph->walls) {
        const auto* a = pointById(w.from);
        const auto* b = pointById(w.to);
        // Points off the lot (or not numbers, in a broken file) make no edge.
        const auto onLot = [](const wallgraph::Point* p) { return p != nullptr && p->x >= -1 && p->x <= 257 && p->y >= -1 && p->y <= 257; };
        if (onLot(a) && onLot(b)) {
            out.insert(edgeKey(a->x, a->y, b->x, b->y, content::gridIndex(lot_, a->level)));
        }
    }
    return out;
}

void LotSceneBuilder::rebuildFloors(const LightMaps& maps, const std::set<std::int32_t>& levels) {
    rebuilding_ = true;
    onlyLevels_ = levels;
    edge_ = b_.colorMaterial("wall edge", {0.36f, 0.25f, 0.18f});
    b_.scene().lightMaps = maps;
    // The walls decide which floor edges run over a wall below.
    collectWalls();
    drawFloors();
    drawUpperGrids();
}

void LotSceneBuilder::rebuildGround(const LightMaps& maps, bool wholePaints) {
    rebuilding_ = true;
    wholePaints_ = wholePaints;
    b_.scene().lightMaps = maps;
    drawTerrain();
    drawPondWater();
}

void LotSceneBuilder::rebuildWalls(const LotWalls& before, const LightMaps& maps, bool roofsChanged) {
    rebuilding_ = true;
    groundCutHeight_ = before.groundCutHeight;
    edge_ = b_.colorMaterial("wall edge", {0.36f, 0.25f, 0.18f});
    wallTop_ = b_.textureMaterial("wall-top");
    if (wallTop_ >= 0) {
        b_.scene().materials[static_cast<std::size_t>(wallTop_)].unlit = true;
    } else {
        wallTop_ = edge_;
    }
    b_.scene().lightMaps = maps;
    std::optional<diag::Timer> part("walls: collect");
    collectWalls();
    part.emplace("walls: cuts");
    // Walls standing where they stood keep their cuts and attic tops.
    std::map<EdgeKey, const ThickWall*> old;
    for (const auto& w : before.walls) {
        old.emplace(edgeKey(w.q.x0, w.q.y0, w.q.x1, w.q.y1, w.level), &w);
    }
    // So do walls standing again under doors and windows that still stand.
    for (const auto& g : before.gone) {
        old.insert_or_assign(edgeKey(g.wall.q.x0, g.wall.q.y0, g.wall.q.x1, g.wall.q.y1, g.wall.level), &g.wall);
    }
    for (auto& w : walls_) {
        const auto it = old.find(edgeKey(w.q.x0, w.q.y0, w.q.x1, w.q.y1, w.level));
        if (it == old.end()) {
            continue;
        }
        const ThickWall& o = *it->second;
        // The cuts belong to the doors and windows, so a side painted over keeps them.
        const bool sameWay = o.q.x0 == w.q.x0 && o.q.y0 == w.q.y0;
        w.leftMask = sameWay ? o.leftMask : o.rightMask;
        w.rightMask = sameWay ? o.rightMask : o.leftMask;
        if (!roofsChanged) {
            w.ceiling = o.ceiling;
        }
    }
    if (roofsChanged) {
        shapeRoofs(lot_.roofs);
    }
    for (auto& w : walls_) {
        for (auto [side, mask] : {std::pair{&w.left, &w.leftMask}, std::pair{&w.right, &w.rightMask}}) {
            if (!side->empty() && !mask->empty()) {
                if (const int cut = b_.maskedMaterial(*side, *mask); cut >= 0) {
                    *side = b_.scene().materials[static_cast<std::size_t>(cut)].name;
                }
            }
        }
    }
    part.emplace("walls: draw");
    drawWalls();
    placeFencePosts();
    placeArches();
    placeAwnings();
    drawCurvedPoolCorners();
    part.reset();
    auto kept = std::make_shared<LotWalls>();
    kept->walls = walls_;
    kept->instances = wallParts_;
    if (roofsChanged) {
        keepGables(*kept);
    } else {
        kept->gables = before.gables;
    }
    kept->gone = before.gone;
    kept->groundCutHeight = groundCutHeight_;
    kept->hiddenPosts = hiddenPosts_;
    kept->edges = roomEdges();
    b_.scene().lotWalls = std::move(kept);
}

namespace {

// The region of the game's room layer 0 each room of the lot's room graph lies in, read off the
// edges both graphs have a wall on. Region 0 is outdoors, balconies and decks too.
std::map<std::int32_t, std::int32_t> layerRegions(const content::Lot& lot) {
    std::map<std::int32_t, std::int32_t> regions;
    const auto layer = lot.layerGraphs.find(content::kLayerGraphInstances[0]);
    if (!lot.roomGraph || layer == lot.layerGraphs.end()) {
        return regions;
    }
    using Edge = std::array<long, 5>;
    auto edge = [](const wallgraph::Point& a, const wallgraph::Point& b) {
        return Edge{a.level, std::lround(a.x * 2), std::lround(a.y * 2), std::lround(b.x * 2), std::lround(b.y * 2)};
    };
    // Each layer wall's regions by its edge, both ways round, left region first.
    std::map<Edge, std::array<std::int32_t, 2>> sides;
    const wallgraph::PointIndex layerPoint(layer->second);
    for (const auto& w : layer->second.walls) {
        const auto* a = layerPoint(w.from);
        const auto* b = layerPoint(w.to);
        if (a != nullptr && b != nullptr) {
            sides[edge(*a, *b)] = {w.leftRoom, w.rightRoom};
            sides[edge(*b, *a)] = {w.rightRoom, w.leftRoom};
        }
    }
    const wallgraph::PointIndex roomPoint(*lot.roomGraph);
    for (const auto& w : lot.roomGraph->walls) {
        const auto* a = roomPoint(w.from);
        const auto* b = roomPoint(w.to);
        if (a == nullptr || b == nullptr) {
            continue;
        }
        if (const auto it = sides.find(edge(*a, *b)); it != sides.end()) {
            regions.emplace(w.leftRoom, it->second[0]);
            regions.emplace(w.rightRoom, it->second[1]);
        }
    }
    return regions;
}

} // namespace

void LotSceneBuilder::collectWalls() {
    if (!lot_.roomGraph) {
        return;
    }
    std::map<std::int32_t, const walllayer::Entry*> coverings;
    for (const auto& c : lot_.wallCoverings) {
        coverings[static_cast<std::int32_t>(c.wall)] = &c;
    }
    const auto& rooms = *lot_.roomGraph;
    const auto& styles = assets_.buildScripts().wallStyles;
    // The graph also traces the lot's border, where there is no wall.
    auto onBorder = [&](const wallgraph::Point* p) {
        return p->x <= 0 || p->y <= 0 || p->x >= static_cast<float>(rooms.width) || p->y >= static_cast<float>(rooms.height);
    };
    // Points off the lot (or not numbers, in a broken file) make no wall.
    auto onLot = [](const wallgraph::Point* p) { return p->x >= -1 && p->x <= 257 && p->y >= -1 && p->y <= 257; };
    // A door or window leaves out the rail of a fence in its edge, so a gate stands in an open gap.
    // The fence itself stays, for routing too.
    // Each doorway edge and the objects standing in it. A gate's parts on both sides of the fence name
    // the same edge, and it counts once.
    std::map<EdgeKey, std::set<std::uint32_t>> doorways;
    if (doorways_ != nullptr) {
        for (const auto& d : *doorways_) {
            doorways[edgeKey(d.x, d.y, d.x, d.y, d.level)].insert(d.object);
        }
    } else {
        for (const auto& o : lot_.objects) {
            const auto* definition = o.type ? assets_.objectDefinition(o.type->guid) : nullptr;
            if (definition == nullptr) {
                continue;
            }
            const auto& h = o.state.header;
            const std::int16_t lead = o.state.data[kLeadTileData];
            const auto object = static_cast<std::uint32_t>(lead > 0 ? lead : o.id);
            for (const auto& d : doorwaysOf(lot_, definition->field(objd::field::kType), o.state.data[kWallPlacementData], h.location[1],
                                            h.location[0], h.value1, o.state.data[kFacingData], object)) {
                doorways[edgeKey(d.x, d.y, d.x, d.y, d.level)].insert(d.object);
            }
        }
    }
    // How many rails each object leaves out end at each corner.
    std::map<std::tuple<std::uint32_t, int, float, float>, int> railEnds;
    hiddenPosts_.clear();
    stageHalfWalls_.clear();
    const wallgraph::PointIndex pointById(rooms);
    const auto regions = layerRegions(lot_);
    // A room the layer graph doesn't place counts as indoors unless it is room 0.
    auto region = [&](std::int32_t room) {
        const auto it = regions.find(room);
        return it != regions.end() ? it->second : room;
    };
    auto indoor = [&](std::int32_t room) {
        const auto it = regions.find(room);
        return it != regions.end() ? it->second > 0 : room != 0;
    };
    for (const auto& w : rooms.walls) {
        const auto* a = pointById(w.from);
        const auto* b = pointById(w.to);
        if (a == nullptr || b == nullptr || !onLot(a) || !onLot(b)) {
            continue;
        }
        const int level = content::gridIndex(lot_, a->level);
        const auto covering = coverings.find(w.id);
        // A segment with no covering only divides rooms: there is no wall there.
        if (covering == coverings.end()) {
            continue;
        }
        // A fence rail is a wall segment whose type is the fence's GUID: one tile of rail from a to b.
        const auto* fence = assets_.fence(covering->second->type);
        // A fence or half wall with both ends beside a stage stands on it.
        const bool onStage = fence != nullptr && cornerOnStage(level, a->x, a->y) && cornerOnStage(level, b->x, b->y);
        if (onStage && fence->halfWall) {
            stageHalfWalls_.insert({level, a->x, a->y, covering->second->type});
            stageHalfWalls_.insert({level, b->x, b->y, covering->second->type});
        }
        if (fence != nullptr) {
            const float dx = b->x - a->x, dy = b->y - a->y;
            const std::string& model = dx != 0 && dy != 0 ? fence->diagonalRail : fence->rail;
            // Half walls keep theirs.
            const auto doorway = fence->halfWall ? doorways.end() : doorways.find(edgeKey(a->x, a->y, b->x, b->y, level));
            const bool inDoorway = doorway != doorways.end();
            if (inDoorway) {
                for (const std::uint32_t object : doorway->second) {
                    for (const auto* p : {a, b}) {
                        if (++railEnds[{object, level, p->x, p->y}] == 2) {
                            hiddenPosts_.insert({level, p->x, p->y});
                        }
                    }
                }
            }
            if (const int mesh = model.empty() || inDoorway ? -1 : b_.model(model, {}); mesh >= 0) {
                // On a slope the game shears the rail rather than tilting it, so the pickets stay upright.
                // Each vertex rises by the slope times its distance along the rail.
                const float za = heights_.corner(level, a->x, a->y);
                Transform place = Transform::at(a->x, a->y, za + (onStage ? kStageHeight : 0), std::atan2(dy, dx));
                // A broken file can give a segment no length, which gets no slope.
                const float length = std::sqrt(dx * dx + dy * dy);
                place.m[8] = length > 0 ? (heights_.corner(level, b->x, b->y) - za) / length : 0.0f;
                placeFencePiece(mesh, "rail " + model, place, level, fence->halfWall);
                ++stats_.fenceRails;
            }
            if (!fence->halfWall) {
                continue;
            }
        }
        const auto style = fence != nullptr ? styles.end() : styles.find(covering->second->type);
        // A type that is neither a fence nor a wall style is drawn as nothing at all, as the game draws a
        // style it doesn't have.
        if (fence == nullptr && style == styles.end()) {
            continue;
        }
        const bool toRoof = style != styles.end() && style->second.toRoof;
        // A wall is drawn even with the outdoors on both sides, as lone, attic and half walls are.
        if (onBorder(a) && onBorder(b)) {
            continue;
        }
        ThickWall t;
        t.q = {a->x, a->y, b->x, b->y, heights_.corner(level, a->x, a->y), heights_.corner(level + 1, a->x, a->y),
               heights_.corner(level, b->x, b->y), heights_.corner(level + 1, b->x, b->y)};
        t.bottomRise = middleRise(level, *a, *b);
        t.topRise = fence != nullptr ? t.bottomRise : middleRise(level + 1, *a, *b);
        if (fence != nullptr) {
            t.q.top0 = t.q.bottom0 + kHalfWallHeight;
            t.q.top1 = t.q.bottom1 + kHalfWallHeight;
            t.coveringFromBottom = true;
            t.flatOutdoorLight = true;
            t.halfWall = true;
            t.cuttable = false;  // the game keeps half walls whole in the cutaway and walls-down views
        }
        t.coveredEnds = true;
        t.points = {w.from, w.to};
        t.level = level;
        t.toRoof = toRoof;
        // Room 0 is the outdoors, on every level.
        t.roomLeft = w.leftRoom != 0;
        t.roomRight = w.rightRoom != 0;
        t.indoorLeft = indoor(w.leftRoom);
        t.indoorRight = indoor(w.rightRoom);
        t.rooms = {w.leftRoom, w.rightRoom};
        t.regions = {region(w.leftRoom), region(w.rightRoom)};
        if (style != styles.end()) {
            if (!style->second.rendered) {
                continue;
            }
            t.thick = style->second.thick;
            t.cuttable = style->second.cutAway;
            t.clear = !style->second.blocksLight && style->first != kPoolEdgeStyle;
            t.blocksLight = style->second.blocksLight;
            t.foundation = style->first == kFoundationStyle;
            t.coveringFromBottom = !style->second.flatTop;
            if (style->second.belowFloor) {
                t.q.top0 -= kFloorThickness;
                t.q.top1 -= kFloorThickness;
                t.coveringAbove = kFloorThickness;
            }
        }
        // The game draws walls a hundredth lower than their floors, so a wall top under an upper
        // floor's edge stays just under whatever stands on that floor, a staircase's top step too.
        // The sides of foundations and decks are not lowered, and half walls on a stage stand on its
        // floor and are thinner.
        const bool onStageHalfWall = onStage && fence->halfWall;
        const bool platformSide = style != styles.end() && style->second.belowFloor;
        const float shift = onStageHalfWall ? kStageHeight : platformSide ? 0.0f : -0.01f;
        for (float* z : {&t.q.bottom0, &t.q.bottom1, &t.q.top0, &t.q.top1}) {
            *z += shift;
        }
        // The ground round a pool is drawn lower than its height here, and in the game it hides the
        // outer half of the pool's edge. So the edge goes down with the ground.
        if (style != styles.end() && style->first == kPoolEdgeStyle) {
            t.q.top0 -= kGroundDrop;
            t.q.top1 -= kGroundDrop;
        }
        if (onStageHalfWall) {
            t.halfThickness = kStageSideHalfThickness;
            t.onStage = true;
        }
        auto side = [&](std::uint16_t id) {
            const auto pattern = lot_.wallPatterns.find(id);
            if (pattern == lot_.wallPatterns.end()) {
                return std::string();
            }
            const std::string material = patternMaterial(pattern->second.name, true);
            if (material.empty()) {
                return material;
            }
            // The pool's own walls show its caustics (the game names their material "PoolWall").
            return style != styles.end() && style->first == kPoolEdgeStyle ? b_.poolWallMaterial(material) : material;
        };
        t.left = t.leftCovering = side(covering->second->left);
        t.right = t.rightCovering = side(covering->second->right);
        ++stats_.coveredWalls;
        walls_.push_back(std::move(t));
    }
    collectStageSides();
    stats_.walls = walls_.size();
    wallBase_ = static_cast<int>(b_.scene().walls.size());
    for (std::size_t i = 0; i < walls_.size(); ++i) {
        const auto& t = walls_[i];
        b_.scene().walls.push_back({t.q.x0, t.q.y0, t.q.x1, t.q.y1, t.level, t.indoorLeft, t.indoorRight, t.cuttable, t.toRoof});
        auto& info = b_.scene().walls.back();
        info.blocksLight = t.blocksLight;
        info.rooms = t.rooms;
        info.regions = t.regions;
        info.tiles = {static_cast<std::int16_t>(std::lround(t.q.x0)), static_cast<std::int16_t>(std::lround(t.q.y0)),
                      static_cast<std::int16_t>(std::lround(t.q.x1)), static_cast<std::int16_t>(std::lround(t.q.y1))};
        wallAt_[edgeKey(t.q.x0, t.q.y0, t.q.x1, t.q.y1, t.level)] = i;
    }
    numberWallCorners(b_.scene().walls);
}

// A pattern the game doesn't have, such as removed custom content, shows the scripts' default
// pattern, as in the game (wallboard for walls, plywood for floors). A pattern it has but with no
// material (the inside of a foundation) is not drawn.
std::string LotSceneBuilder::patternMaterial(const std::string& name, bool wall) {
    std::string material = assets_.patternMaterial(name, wall);
    if (b_.material(material) < 0 && !assets_.knowsPattern(name, wall)) {
        const auto& scripts = assets_.buildScripts();
        material = assets_.patternMaterial(wall ? scripts.defaultWallPattern : scripts.defaultFloorPattern, wall);
    }
    return b_.material(material) >= 0 ? material : std::string();
}

// How far a storey's floor at the middle of the diagonal from a to b lies above a straight line between
// them. Along a tile's edge the floor is straight.
float LotSceneBuilder::middleRise(int level, const wallgraph::Point& a, const wallgraph::Point& b) const {
    if (a.x == b.x || a.y == b.y) {
        return 0;
    }
    return (heights_.corner(level, a.x, b.y) + heights_.corner(level, b.x, a.y) - heights_.corner(level, a.x, a.y) - heights_.corner(level, b.x, b.y)) / 4;
}

// A stage's (split-level platform's) sides are walls of their own graph, 0.1 thick, from just under
// the storey's floor to just under the stage's. A side with no covering shows the stage wall
// style's own pattern.
void LotSceneBuilder::collectStageSides() {
    constexpr std::uint32_t kStageWallStyle = 301;
    constexpr float kStageSideDrop = 0.01f;  // how far under each floor the sides' bottom and top lie
    const auto& styles = assets_.buildScripts().wallStyles;
    const auto style = styles.find(kStageWallStyle);
    if (!lot_.stageWalls || style == styles.end()) {
        return;
    }
    const auto& graph = *lot_.stageWalls;
    std::map<std::int32_t, const walllayer::Entry*> coverings;
    for (const auto& c : lot_.stageWallCoverings) {
        coverings[static_cast<std::int32_t>(c.wall)] = &c;
    }
    const std::string fallback = assets_.patternMaterial(style->second.defaultPattern, true);
    auto side = [&](std::uint16_t id) {
        const auto pattern = lot_.stageWallPatterns.find(id);
        if (id != 0 && pattern != lot_.stageWallPatterns.end()) {
            return patternMaterial(pattern->second.name, true);
        }
        return b_.material(fallback) >= 0 ? fallback : std::string();
    };
    // Points off the lot (or not numbers, in a broken file) make no side.
    auto onLot = [](const wallgraph::Point* p) { return p->x >= -1 && p->x <= 257 && p->y >= -1 && p->y <= 257; };
    // The sides' corners get ids below zero, apart from the other walls' corners where they join.
    auto pointId = [](std::int32_t id) { return -1 - (id & 0x3FFFFFFF); };
    const wallgraph::PointIndex pointById(graph);
    for (const auto& w : graph.walls) {
        const auto* a = pointById(w.from);
        const auto* b = pointById(w.to);
        if (a == nullptr || b == nullptr || !onLot(a) || !onLot(b)) {
            continue;
        }
        const int level = content::gridIndex(lot_, a->level);
        const float za = heights_.corner(level, a->x, a->y), zb = heights_.corner(level, b->x, b->y);
        ThickWall t;
        t.q = {a->x, a->y, b->x, b->y, za - kStageSideDrop, za + kStageHeight - kStageSideDrop, zb - kStageSideDrop, zb + kStageHeight - kStageSideDrop};
        t.bottomRise = t.topRise = middleRise(level, *a, *b);
        t.points = {pointId(w.from), pointId(w.to)};
        t.level = level;
        t.thick = style->second.thick;
        t.halfThickness = kStageSideHalfThickness;
        t.coveringFromBottom = true;
        t.cuttable = style->second.cutAway;
        t.blocksLight = style->second.blocksLight;
        // Its style lets light through, but the game still draws it with the wall light map, its faces
        // lit as the room walls' are (see wallruns::wallsOf).
        t.stageSide = true;
        t.roomLeft = t.roomRight = t.indoorLeft = t.indoorRight = true;
        const auto covering = coverings.find(w.id);
        t.left = t.leftCovering = side(covering != coverings.end() ? covering->second->left : 0);
        t.right = t.rightCovering = side(covering != coverings.end() ? covering->second->right : 0);
        walls_.push_back(std::move(t));
    }
}

// A fence's rail or post.
void LotSceneBuilder::placeFencePiece(int mesh, const std::string& name, const Transform& at, int level, bool halfWall) {
    const auto parts = b_.fenceParts(mesh);
    for (const int part : {parts.always, parts.wallsShown}) {
        if (auto* placed = b_.place(part, name, at, Part::Object, level)) {
            placed->sunTest = SunTest::AboveBox;
            placed->goneWithWallsDown = halfWall || part == parts.wallsShown;
            wallParts_.push_back(b_.scene().instances.size() - 1);
        }
    }
}

// A post is not drawn where a wall that stops light (wall graph 7) meets its corner, so a fence ending
// at a wall shows no post there. Fences and half walls are never in that graph. The lot still keeps
// the post, as the game does.
void LotSceneBuilder::placeFencePosts() {
    constexpr std::uint32_t kLightBlockingGraph = 7;
    std::set<std::tuple<int, float, float>> atWalls;
    if (const auto graph = lot_.wallLayers.find(kLightBlockingGraph); graph != lot_.wallLayers.end()) {
        const wallgraph::PointIndex pointById(graph->second);
        for (const auto& w : graph->second.walls) {
            for (const auto* p : {pointById(w.from), pointById(w.to)}) {
                if (p != nullptr) {
                    atWalls.insert({content::gridIndex(lot_, p->level), p->x, p->y});
                }
            }
        }
    }
    for (const auto& post : lot_.fencePosts) {
        if (atWalls.contains({content::gridIndex(lot_, post.level), post.x, post.y})) {
            continue;
        }
        // A post of a fence arch's style is the arch's own post, upright and never lifted on a stage.
        const auto* fence = assets_.fence(post.fence);
        const auto* arch = fence == nullptr ? assets_.buildScripts().arch(post.fence) : nullptr;
        const std::string& model = fence != nullptr ? fence->post : arch != nullptr ? arch->post : std::string();
        if (model.empty() || (fence != nullptr && hiddenPosts_.contains({content::gridIndex(lot_, post.level), post.x, post.y}))) {
            continue;
        }
        if (const int mesh = b_.model(model, {}); mesh >= 0) {
            const int level = content::gridIndex(lot_, post.level);
            // At a stage the post stands on it. One that holds up the storey above keeps to the
            // storey's floor, and so does a half wall's unless such a half wall stands on the stage there.
            const bool raised = fence != nullptr && !fence->bearsLoad && cornerOnStage(level, post.x, post.y) &&
                                (!fence->halfWall || stageHalfWalls_.contains({level, post.x, post.y, post.fence}));
            const float z = heights_.corner(level, post.x, post.y) + (raised ? kStageHeight : 0);
            placeFencePiece(mesh, "post " + model, Transform::at(post.x, post.y, z, 0), level, fence != nullptr && fence->halfWall);
            ++stats_.fencePosts;
        }
    }
}

// Fence arches stand in their own wall graph (19), each section's style in wall layer 0x12. A section
// from a to b shows the arch's middle at a, turned along the section. A run of arches in one line has
// its west end at its first corner and its east end at its last: an end is left out where the next
// section along the same line is an arch too.
void LotSceneBuilder::placeArches() {
    const auto graph = lot_.wallLayers.find(content::kArchWallGraphInstance);
    if (graph == lot_.wallLayers.end() || lot_.archCoverings.empty()) {
        return;
    }
    std::map<std::int32_t, std::uint32_t> styles;
    for (const auto& c : lot_.archCoverings) {
        styles[static_cast<std::int32_t>(c.wall)] = c.type;
    }
    const wallgraph::PointIndex pointById(graph->second);
    // Points off the lot (or not numbers, in a broken file) make no arch.
    const auto onLot = [](const wallgraph::Point* p) { return p != nullptr && p->x >= -1 && p->x <= 257 && p->y >= -1 && p->y <= 257; };
    std::set<std::tuple<std::int32_t, float, float, float, float>> sections;
    for (const auto& w : graph->second.walls) {
        const auto* a = pointById(w.from);
        const auto* b = pointById(w.to);
        if (onLot(a) && onLot(b) && styles.contains(w.id)) {
            sections.insert({a->level, a->x, a->y, b->x, b->y});
            sections.insert({a->level, b->x, b->y, a->x, a->y});
        }
    }
    const auto place = [&](const std::string& model, float x, float y, float angle, int level) {
        const int mesh = model.empty() ? -1 : b_.model(model, {});
        if (mesh < 0) {
            return;
        }
        if (auto* placed = b_.place(mesh, "arch " + model, Transform::at(x, y, heights_.corner(level, x, y), angle), Part::Object, level)) {
            placed->sunTest = SunTest::AboveBox;
            wallParts_.push_back(b_.scene().instances.size() - 1);
        }
        ++stats_.archPieces;
    };
    for (const auto& w : graph->second.walls) {
        const auto* a = pointById(w.from);
        const auto* b = pointById(w.to);
        const auto style = styles.find(w.id);
        const auto* arch = style != styles.end() ? assets_.buildScripts().arch(style->second) : nullptr;
        if (!onLot(a) || !onLot(b) || arch == nullptr) {
            continue;
        }
        const int level = content::gridIndex(lot_, a->level);
        const float dx = b->x - a->x, dy = b->y - a->y, angle = std::atan2(dy, dx);
        place(arch->center, a->x, a->y, angle, level);
        if (!sections.contains({a->level, a->x - dx, a->y - dy, a->x, a->y})) {
            place(arch->west, a->x, a->y, angle, level);
        }
        if (!sections.contains({a->level, b->x, b->y, b->x + dx, b->y + dy})) {
            place(arch->east, b->x, b->y, angle, level);
        }
    }
}

// An awning has a model for each tile, in the middle of the tile on the floor of its storey. Posts that
// aren't part of that model stand beside it, turned the same way.
void LotSceneBuilder::placeAwnings() {
    const auto grid = lot_.grids.find(content::kAwningGridInstance);
    if (grid == lot_.grids.end() || grid->second.elementSize != 8) {
        return;
    }
    using content::AwningModel;
    const auto& scripts = assets_.buildScripts();
    const content::Awnings awnings(grid->second, content::awningWalls(lot_));
    const auto& g = grid->second;
    const auto place = [&](const std::string& model, float x, float y, float angle, int level) {
        const int mesh = model.empty() ? -1 : b_.model(model, {});
        if (mesh < 0) {
            return;
        }
        if (auto* placed = b_.place(mesh, "awning " + model, Transform::at(x, y, heights_.blended(level, x, y), angle), Part::Object, level)) {
            placed->sunTest = SunTest::AboveBox;
            placed->needsWallsUp = true;
            wallParts_.push_back(b_.scene().instances.size() - 1);
        }
        ++stats_.awningPieces;
    };
    for (std::int32_t level = 0; level < static_cast<std::int32_t>(g.levels); ++level) {
        for (std::int32_t x = 0; x < static_cast<std::int32_t>(g.width); ++x) {
            for (std::int32_t y = 0; y < static_cast<std::int32_t>(g.height); ++y) {
                const content::AwningTile tile{x, y, level};
                const auto look = scripts.awnings.find(awnings.awningAt(tile));
                const std::int32_t shape = look != scripts.awnings.end() ? awnings.shapeAt(tile) : -1;
                if (shape < 0) {
                    continue;
                }
                const auto modelOf = [&](AwningModel m) -> const std::string& { return look->second[static_cast<std::size_t>(m)]; };
                auto [part, direction] = content::awningPiece(shape);
                const float angle = static_cast<float>(direction) * kPi / 4;
                const bool ownPosts = part == AwningModel::QCap || part == AwningModel::HCorner || part == AwningModel::HCap;
                const auto posts = ownPosts ? awnings.posts(tile) : std::vector<std::array<float, 2>>{};
                // A half cap has a second model with its posts on it.
                const bool withPosts = part == AwningModel::HCap && !posts.empty() && b_.model(modelOf(AwningModel::HCapPole), {}) >= 0;
                place(modelOf(withPosts ? AwningModel::HCapPole : part), static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, angle, level);
                if (!withPosts) {
                    for (const auto& post : posts) {
                        place(modelOf(AwningModel::Pole), post[0], post[1], angle, level);
                    }
                }
            }
        }
    }
}

LightMaps& LotSceneBuilder::lightMaps() {
    if (!b_.scene().lightMaps) {
        b_.scene().lightMaps.emplace();
    }
    return *b_.scene().lightMaps;
}

// An incidence map for a light map (see incidenceMap): straight out until the light is filled
// in. Added after the light map's own image.
int LotSceneBuilder::addIncidence(const Image& lightMap) {
    Image incidence;
    incidence.width = std::max(1u, lightMap.width / 2);
    incidence.height = std::max(1u, lightMap.height / 2);
    incidence.rgba.reserve(static_cast<std::size_t>(incidence.width) * incidence.height * 4);
    for (std::size_t i = 0; i < static_cast<std::size_t>(incidence.width) * incidence.height; ++i) {
        incidence.rgba.insert(incidence.rgba.end(), {128, 128, 255, 255});
    }
    b_.scene().images.push_back(std::move(incidence));
    return static_cast<int>(b_.scene().images.size()) - 1;
}

// Each level's floor light map, 8 texels a tile, grey (no light worked out yet) until it is filled.
void LotSceneBuilder::makeFloorLightMaps() {
    auto& maps = lightMaps();
    const auto floors = lot_.grids.find(content::kFloorGridInstance);
    if (!maps.floors.empty() || floors == lot_.grids.end()) {
        return;
    }
    // Each map has 8 texels per tile side, and each level a map and an incidence map. A lot larger
    // than the lighting accepts gets none, so a broken grid size can't ask for gigabytes. In all
    // the maps stay under 256 x 256 tiles over 4 levels, about 128 MB.
    constexpr std::uint64_t kMaxTiles = 256, kMaxLevels = 64, kMaxTileLevels = 256 * 256 * 4;
    const auto& grid = floors->second;
    if (grid.width > kMaxTiles || grid.height > kMaxTiles || grid.levels > kMaxLevels ||
        std::uint64_t{grid.width} * grid.height * grid.levels > kMaxTileLevels) {
        diag::warnOnce("lot: a floor grid larger than lighting accepts is left unlit");
        return;
    }
    // Every level, from the lowest (a pool's storey under the ground one), as the lot is lit.
    maps.lowest = -content::groundGridLevel(lot_);
    for (std::uint32_t level = 0; level < floors->second.levels; ++level) {
        Image map;
        map.width = 8 * floors->second.width;
        map.height = 8 * floors->second.height;
        map.rgba.assign(static_cast<std::size_t>(map.width) * map.height * 4, 128);
        maps.floors.push_back(static_cast<int>(b_.scene().images.size()));
        b_.scene().images.push_back(std::move(map));
        maps.floorIncidence.push_back(addIncidence(b_.scene().images.back()));
    }
}

void LotSceneBuilder::log(const content::LotObject& o, const std::string& what, const std::string& model) {
    if (!log_) {
        return;
    }
    const auto& h = o.state.header;
    std::ostringstream line;
    line << o.id << " " << (o.type ? o.type->name : std::string("?")) << " (" << model << ") at " << h.location[1] << " "
         << h.location[0] << " level " << h.value1 << " dir " << o.state.data[kFacingData] << ": " << what;
    stats_.objectLog.push_back(line.str());
}

void LotSceneBuilder::tieToWalls(const Shown& o) {
    const auto& data = o.object->state.data;
    const int level = content::gridLevel(lot_, o.object->state.header.value1);
    for (const auto& middle : hidesWithWalls(data[kFlagsData], data[kWallPlacementData])) {
        float at[3] = {middle[0], middle[1], 0};
        o.world.apply(at, true);
        if (const auto wall = wallAt_.find(edgeKey(at[0], at[1], at[0], at[1], level)); wall != wallAt_.end()) {
            b_.scene().instances[o.instance].walls.push_back(wallBase_ + static_cast<int>(wall->second));
            ++stats_.onWalls;
        }
    }
}

// Doors and windows cut their wall masks out of the wall faces they sit in, and hide with those walls
// when a view cuts them down. Objects the game treats as windows do too (see hidesWithWalls).
void LotSceneBuilder::cutWalls() {
    if (walls_.empty()) {
        return;
    }
    const auto masks = wallMasks(assets_.materialNames());
    const auto parts = partsByLead(assets_, lot_);
    for (const auto& o : shown_) {
        const auto list = masks.find(lower(o.model));
        std::vector<WallMask> named;
        if (list == masks.end()) {
            // Custom content lists no material names, so its masks are found by name.
            static const std::vector<const content::LotObject*> kNoParts;
            const auto more = parts.find(o.object->id);
            named = wallMasksByName(assets_, o.model, objectTiles(lot_, *o.object, more != parts.end() ? more->second : kNoParts, o.world));
            if (named.empty()) {
                tieToWalls(o);
                continue;
            }
        }
        for (const auto& cut : wallCuts(walls_, list != masks.end() ? list->second : named, o.world,
                                        content::gridLevel(lot_, o.object->state.header.value1))) {
            ThickWall& w = walls_[cut.wall];
            (cut.left ? w.leftMask : w.rightMask) = cut.material;
            b_.scene().instances[o.instance].walls.push_back(wallBase_ + static_cast<int>(cut.wall));
            ++stats_.wallCuts;
        }
    }
    for (auto& w : walls_) {
        for (auto [side, mask] : {std::pair{&w.left, &w.leftMask}, std::pair{&w.right, &w.rightMask}}) {
            if (!side->empty() && !mask->empty()) {
                if (const int cut = b_.maskedMaterial(*side, *mask); cut >= 0) {
                    *side = b_.scene().materials[static_cast<std::size_t>(cut)].name;
                }
            }
        }
    }
}

// One texel in from each side, half of one for the narrowest rects, as the game does.
LightRect LotSceneBuilder::insetLight(const LightMaps::Rect& rect, float mapWidth, float mapHeight) {
    const float in = rect.x1 - rect.x0 == 4 ? 0.5f : 1.0f;
    return {(static_cast<float>(rect.x0) + in) / mapWidth, (static_cast<float>(rect.y0) + in) / mapHeight,
            (static_cast<float>(rect.x1) - in) / mapWidth, (static_cast<float>(rect.y1) - in) / mapHeight};
}

// Each wall and each hub on its own, in full and cut down, so that views can choose.
void LotSceneBuilder::drawWalls() {
    if (walls_.empty()) {
        return;
    }
    const auto hubs = joinWalls(walls_);
    // Each face its own light-map rect at the foot of its place in the wall light map, 64 places to a
    // row: 8 texels along a tile by 24 up a storey, or by its own height on foundations and attic walls,
    // as in the game. Grey until the light is worked out.
    auto& maps = lightMaps();
    constexpr int kRectWidth = 8, kRectHeight = 32, kStoreyTexels = 24, kAtlasWidth = 512, kPerRow = kAtlasWidth / kRectWidth;
    const int ground = content::groundGridLevel(lot_);
    auto faceKey = [ground](const ThickWall& w, bool left) {
        const int x0 = static_cast<int>(std::lround(w.q.x0)), y0 = static_cast<int>(std::lround(w.q.y0));
        const int x1 = static_cast<int>(std::lround(w.q.x1)), y1 = static_cast<int>(std::lround(w.q.y1));
        const int level = w.level - ground;
        return left ? std::array<int, 5>{level, x0, y0, x1, y1} : std::array<int, 5>{level, x1, y1, x0, y0};
    };
    // The curved pool walls come first, each four faces wide.
    constexpr std::size_t kMostCurvedWalls = 1024;  // far more than fit on a lot, for broken files
    for (std::size_t n = 0; n < std::min(lot_.curvedPools.size(), kMostCurvedWalls); ++n) {
        LightMaps::CurvedWall curved;
        curved.faces = curvedpool::facesBehind(lot_.curvedPools[n]);
        if (std::ranges::any_of(maps.curvedWalls, [&](const auto& had) { return had.faces == curved.faces; })) {
            continue;
        }
        // Its four places lie in one row.
        maps.wallSlots = (maps.wallSlots + 3) / 4 * 4;
        const int x0 = (maps.wallSlots % kPerRow) * kRectWidth, y1 = (maps.wallSlots / kPerRow + 1) * kRectHeight;
        curved.rect = {x0, y1 - kStoreyTexels, x0 + 4 * kRectWidth, y1};
        maps.wallSlots += 4;
        maps.curvedWalls.push_back(curved);
    }
    for (const auto& w : walls_) {
        for (const bool left : {true, false}) {
            const auto key = faceKey(w, left);
            const auto [place, added] = maps.wallRects.try_emplace(key);
            auto& rect = place->second;
            if (added) {
                const int i = maps.wallSlots++;
                rect.x0 = (i % kPerRow) * kRectWidth;
                rect.y1 = (i / kPerRow + 1) * kRectHeight;
            }
            // A roof put over a wall or taken off it changes its height.
            const auto size = lightmaptexels::panelSize(w.rooms[left ? 0 : 1] != 0, lightMetres(w));
            rect.x1 = rect.x0 + size.width;
            rect.y0 = rect.y1 - size.height;
            if (w.toRoof) {
                maps.atticFaces[key] = metresHigh(w);
            } else {
                maps.atticFaces.erase(key);
            }
            if (w.flatOutdoorLight && std::find(maps.outdoorFaces.begin(), maps.outdoorFaces.end(), key) == maps.outdoorFaces.end()) {
                maps.outdoorFaces.push_back(key);
            }
        }
    }
    const auto atlasHeight = static_cast<std::uint32_t>(std::max(1, (maps.wallSlots + kPerRow - 1) / kPerRow) * kRectHeight);
    const float atlasW = static_cast<float>(kAtlasWidth), atlasH = static_cast<float>(atlasHeight);
    wallMapSize_ = {atlasW, atlasH};
    // A rebuild keeps the scene's wall light map, which the caller grows by the new rows.
    if (!rebuilding_) {
        Image atlas;
        atlas.width = kAtlasWidth;
        atlas.height = atlasHeight;
        atlas.rgba.assign(static_cast<std::size_t>(atlas.width) * atlas.height * 4, 128);
        maps.walls = static_cast<int>(b_.scene().images.size());
        b_.scene().images.push_back(std::move(atlas));
        maps.wallIncidence = addIncidence(b_.scene().images.back());
    }
    auto lightRect = [&](const ThickWall& w, bool left) -> std::optional<LightRect> {
        const auto it = maps.wallRects.find(faceKey(w, left));
        if (it == maps.wallRects.end()) return std::nullopt;
        return insetLight(it->second, atlasW, atlasH);
    };
    for (auto& w : walls_) {
        w.cutHeight = w.level == ground ? groundCutHeight_ : kCutWallHeight;
    }
    for (std::size_t i = 0; i < walls_.size(); ++i) {
        const auto& w = walls_[i];
        const std::array<std::optional<LightRect>, 2> rects{lightRect(w, true), lightRect(w, false)};
        // Full, sloped down from either end, and cut down whole.
        for (std::uint8_t lowered = 0; lowered < 4; ++lowered) {
            const bool cut = lowered != 0;
            if (cut && !w.cuttable) {
                continue;
            }
            Surfaces surfaces;
            addThickWall(b_, surfaces, w, wallTop_, cut ? w.cutHeight : 0, &rects, lowered);
            if (auto* instance = b_.place(b_.addMesh("wall", std::move(surfaces)), "wall", Transform{}, Part::Wall, w.level)) {
                wallParts_.push_back(b_.scene().instances.size() - 1);
                instance->cut = cut;
                instance->loweredEnds = lowered;
                instance->walls = {wallBase_ + static_cast<int>(i)};
                instance->halfWall = w.halfWall;
                if (w.indoorLeft != w.indoorRight) {
                    // Its left side faces (dy, -dx).
                    const float out = w.indoorLeft ? -1.0f : 1.0f, nx = (w.q.y1 - w.q.y0) * out, ny = (w.q.x0 - w.q.x1) * out;
                    instance->outdoorSide = {nx, ny, nx * w.q.x0 + ny * w.q.y0};
                }
                if (w.clear) {
                    instance->litOutdoors = true;
                    continue;
                }
                instance->lightMap = maps.walls;
                instance->incidenceMap = maps.wallIncidence;
                instance->lightMapOnly = true;  // the game's wall shader leaves the covering's diffuse out
            }
        }
    }
    // Fan from each hub's point to each pair of neighboring corners (counterclockwise, so facing up).
    for (const auto& hub : hubs) {
        for (const bool cut : {false, true}) {
            const auto topOf = [&](float top) { return cut ? std::min(top, hub.bottom + walls_[hub.walls.front()].cutHeight) : top; };
            Surfaces surfaces;
            for (std::size_t i = 0; i < hub.corners.size(); ++i) {
                const auto& c0 = hub.corners[i];
                const std::size_t next = (i + 1) % hub.corners.size();
                const auto& c1 = hub.corners[next];
                for (const auto& p : {std::array<float, 3>{hub.x, hub.y, topOf(hub.top)}, std::array<float, 3>{c0[0], c0[1], topOf(hub.tops[i])},
                                      std::array<float, 3>{c1[0], c1[1], topOf(hub.tops[next])}}) {
                    addVertex(surfaces[wallTop_], p, {0, 0, 1}, {p[0], p[1]});
                }
            }
            if (!cut) {
                for (const auto& f : hubEndFaces(hub)) {
                    const float ex = f[1][0] - f[0][0], ey = f[1][1] - f[0][1];
                    const float len = std::sqrt(ex * ex + ey * ey);
                    if (!(len > 0)) {
                        continue;
                    }
                    const std::array<float, 3> normal{ey / len, -ex / len, 0};
                    for (const std::size_t k : {0, 1, 2, 0, 2, 3}) {
                        const float along = k == 1 || k == 2 ? len : 0.0f;
                        addVertex(surfaces[wallTop_], f[k], normal, {along, f[k][2]});
                    }
                }
            }
            if (auto* instance = b_.place(b_.addMesh("wall hub", std::move(surfaces)), "wall hub", Transform{}, Part::WallHub,
                                          walls_[hub.walls.front()].level)) {
                wallParts_.push_back(b_.scene().instances.size() - 1);
                instance->cut = cut;
                instance->halfWall = walls_[hub.walls.front()].halfWall;
                for (const std::size_t i : hub.walls) {
                    instance->walls.push_back(wallBase_ + static_cast<int>(i));
                }
            }
        }
    }
}

} // namespace lotscene

ObjectLighting outdoorLighting(const content::Lighting::State& state) {
    ObjectLighting out;
    out.ambient = state.skylight;
    for (const char* name : {"sun", "fill1", "sky", "simFill1", "simFill2"}) {
        const auto it = state.lights.find(name);
        if (it == state.lights.end()) {
            continue;
        }
        const auto& l = it->second;
        const float len = std::sqrt(l.direction[0] * l.direction[0] + l.direction[1] * l.direction[1] + l.direction[2] * l.direction[2]);
        if (len <= 0) {
            continue;
        }
        ObjectLighting::Light light;
        light.sun = std::string_view(name) == "sun";
        light.direction = {l.direction[0] / len, l.direction[1] / len, l.direction[2] / len};
        for (int i = 0; i < 3; ++i) {
            light.color[static_cast<std::size_t>(i)] = l.strength * (l.color[static_cast<std::size_t>(i)] - state.skylight[static_cast<std::size_t>(i)]);
        }
        (std::string_view(name).starts_with("sim") ? out.simLights : out.lights).push_back(light);
    }
    return out;
}

std::optional<ObjectLighting> objectDaylight(const content::Lighting& lighting) {
    const auto day = lighting.states.find("day");
    if (day == lighting.states.end()) {
        return std::nullopt;
    }
    return outdoorLighting(day->second);
}

LotSceneStats addLot(SceneBuilder& builder, const std::filesystem::path& lot, bool logObjects) {
    content::Lot loaded = content::loadLot(lot);
    useFallbackTypes(loaded, builder.assets());
    return addLot(builder, loaded, lot, logObjects);
}

void useFallbackTypes(content::Lot& lot, Assets& assets) {
    content::useFallbackTypes(lot, [&assets](std::uint32_t guid) {
        const auto* definition = assets.objectDefinition(guid);
        return definition != nullptr && definition->field(objd::field::kType) != objt::kPersonKind;
    });
    (void)content::replaceMissingWalls(lot, assets.buildScripts(), [&assets](std::uint32_t style) -> std::optional<content::WallManager::Fence> {
        const auto* fence = assets.fence(style);
        if (fence == nullptr) {
            return std::nullopt;
        }
        return content::WallManager::Fence{fence->halfWall, fence->postSpacing, 0, fence->bearsLoad, fence->greenhouse};
    });
}

std::vector<Doorway> doorwaysOf(const content::Lot& lot, int type, std::int16_t wallPlacement, float x, float y, std::int32_t storey,
                                std::int32_t direction, std::uint32_t object) {
    std::vector<Doorway> out;
    // Off the lot, or not a number in a broken file.
    if (!(x >= 0 && x <= 256 && y >= 0 && y <= 256)) {
        return out;
    }
    const Transform at = Transform::at(x, y, 0, lotscene::facingAngle(direction));
    for (const auto& middle : doorwayEdges(type, wallPlacement)) {
        float p[3] = {middle[0], middle[1], 0};
        at.apply(p, true);
        out.push_back({p[0], p[1], content::gridLevel(lot, storey), object});
    }
    return out;
}

void rebuildLotWalls(SceneBuilder& builder, const content::Lot& lot, const LotWalls& before, const LightMaps& maps,
                     const std::vector<Doorway>* doorways, bool roofsChanged) {
    lotscene::LotSceneBuilder walls(builder, lot, {}, false);
    walls.setDoorways(doorways);
    walls.rebuildWalls(before, maps, roofsChanged);
}

void rebuildLotRoofs(SceneBuilder& builder, const content::Lot& lot, const roofs::Roof* preview) {
    lotscene::LotSceneBuilder(builder, lot, {}, false)
        .rebuildRoofs(preview != nullptr ? std::vector<roofs::Roof>{*preview} : lot.roofs, preview != nullptr);
}

void rebuildLotFloors(SceneBuilder& builder, const content::Lot& lot, const LightMaps& maps, const std::set<std::int32_t>& levels) {
    lotscene::LotSceneBuilder(builder, lot, {}, false).rebuildFloors(maps, levels);
}

void rebuildLotPools(SceneBuilder& builder, const content::Lot& lot) {
    lotscene::LotSceneBuilder(builder, lot, {}, false).rebuildPools();
}

void rebuildLotGround(SceneBuilder& builder, const content::Lot& lot, const LightMaps& maps, bool wholePaints) {
    lotscene::LotSceneBuilder(builder, lot, {}, false).rebuildGround(maps, wholePaints);
}

LotSceneStats addLot(SceneBuilder& builder, const content::Lot& loaded, const std::filesystem::path& lot, bool logObjects) {
    builder.scene().objectLighting = objectDaylight(builder.assets().lighting());
    return lotscene::LotSceneBuilder(builder, loaded, lot, logObjects).build();
}

} // namespace ts2::scene
