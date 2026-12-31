#include "game.hpp"
#include "lot_floor_rebuild.hpp"
#include "placement_errors.hpp"
#include "diag/timing.hpp"
#include "scene/lot_scene.hpp"
#include "scene/lot_parts.hpp"
#include "content/floor_edit.hpp"
#include "content/terrain_edit.hpp"
#include "sim/tile_objects.hpp"
#include "platform/platform.hpp"

#include <algorithm>
#include <optional>
#include <cmath>
#include <format>
#include <functional>
#include <limits>
#include <utility>

namespace app {

void Game::floorsChanged() {
    gridSupport_.reset();
    redrawFloors();
    lotShapeChanged();
}

void Game::supportChanged() {
    floorSupport_.reset();
    gridSupport_.reset();
    redrawFloors();
}

std::vector<ts2::sim::FloorSupport::ColumnTile> Game::liveColumns() {
    return lotLife_ && lotContent_ ? app::columnTiles(*lotContent_, *assets_.get(), lotLife_->simulation().world(), heldPieces()) : std::vector<ts2::sim::FloorSupport::ColumnTile>{};
}

app::HeldTest Game::heldPieces() {
    const std::uint32_t carried = buyHand_.carried();
    if (carried == 0 || !lotLife_) {
        return {};
    }
    // Every piece of a multi-tile object in the hand, as all of them move with it.
    const std::uint32_t lead = lotLife_->handLead(carried);
    return [this, carried, lead](std::int16_t object) {
        const auto id = static_cast<std::uint32_t>(object);
        return id == carried || lotLife_->handLead(id) == lead;
    };
}

void Game::openStoreysOverColumn() {
    constexpr std::int16_t kColumnType = 5;
    const auto& world = lotLife_->simulation().world();
    const std::uint32_t carried = buyHand_.carried();
    if (isShip(carried)) {
        constexpr std::int32_t kHighestDeck = 2;
        openStoreysTo(kHighestDeck);
        return;
    }
    const auto isColumn = [&](const ts2::sim::SimObject* o) {
        const auto* definition = o != nullptr ? assets_.get()->objectDefinition(o->definition.guid()) : nullptr;
        return definition != nullptr && definition->field(ts2::objd::field::kType) == kColumnType;
    };
    if (!isColumn(world.find(static_cast<std::int16_t>(carried)))) {
        return;
    }
    const auto held = heldPieces();
    std::int32_t storey = 0;
    for (const auto id : world.idsIncludingRemoved([&](const ts2::sim::SimObject& o) { return !o.removed && held(o.id); })) {
        if (const auto* piece = world.find(id); isColumn(piece)) {
            storey = std::max<std::int32_t>(storey, piece->level);
        }
    }
    openStoreysTo(storey);
}

void Game::checkColumns() {
    if ((lotUi_.mode() == app::LotUi::Mode::Build || buyTool_ == app::LotUi::Tool::Floor) && liveColumns() != supportColumns_) {
        supportChanged();
    }
}

std::vector<std::uint64_t> Game::twistedFloors() const {
    std::vector<std::uint64_t> twisted;
    const auto& lot = *lotContent_;
    const auto floors = lot.grids.find(ts2::content::kFloorGridInstance);
    const auto heights = lot.grids.find(ts2::content::kFloorHeightGridInstance);
    if (floors == lot.grids.end() || heights == lot.grids.end() || floors->second.elementSize != 8 || heights->second.elementSize != 4) {
        return twisted;
    }
    const auto& g = floors->second;
    const auto& h = heights->second;
    const std::int32_t ground = ts2::content::groundGridLevel(lot);
    for (std::int32_t x = 0; x + 1 < static_cast<std::int32_t>(h.width); ++x) {
        for (std::int32_t y = 0; y + 1 < static_cast<std::int32_t>(h.height); ++y) {
            if (!g.contains(ground, x, y) || !h.contains(ground, x + 1, y + 1)) {
                continue;
            }
            std::uint64_t quarters = 0;
            for (std::size_t q = 0; q < 4; ++q) {
                quarters |= (g.i16(ground, x, y, q) != 0 ? 1u : 0u) << q;
            }
            if (quarters == 0) {
                continue;
            }
            const float a = h.f32(ground, x, y, 0), b = h.f32(ground, x + 1, y, 0), c = h.f32(ground, x, y + 1, 0), d = h.f32(ground, x + 1, y + 1, 0);
            constexpr float kFlat = 1e-4f;
            if (std::abs(a + d - b - c) > kFlat) {
                twisted.push_back(static_cast<std::uint64_t>(x) << 40 | static_cast<std::uint64_t>(y) << 8 | quarters);
            }
        }
    }
    return twisted;
}

void Game::redrawFloors(const std::set<std::int32_t>& levels) {
    if (!lotContent_ || !lot_.lightMaps) {
        return;
    }
    ts2::diag::Timer timer("floors: draw again");
    // Kept for the lot, so the floors' materials and textures are read once.
    if (!floorBuilder_) {
        floorBuilder_ = std::make_unique<ts2::scene::SceneBuilder>(*assets_.get());
    }
    auto& built = floorBuilder_->scene();
    built.meshes.clear();
    built.instances.clear();
    built.walls.clear();
    built.lotWalls.reset();
    if (!gridSupport_) {
        gridSupport_.emplace(app::floorSupport(*lotContent_, *assets_.get(), lotLife_ ? &lotLife_->simulation().world() : nullptr, heldPieces()));
        supportColumns_ = liveColumns();
    }
    floorBuilder_->setFloorAllowed([this](int level, int x, int y) { return gridSupport_->allowed(level, x, y); });
    ts2::scene::rebuildLotFloors(*floorBuilder_, *lotContent_, *lot_.lightMaps, levels);
    floorBuilder_->setFloorAllowed({});
    uploadParts(app::putRebuiltFloors(lot_, built, floorBuilder_->imageKeys(), sharedImages_, levels));
    if (levels.empty() || levels.contains(ts2::content::groundGridLevel(*lotContent_))) {
        if (const int grid = ts2::scene::regridLotGround(lot_, *lotContent_); grid >= 0) {
            renderer_.replaceMeshes(lot_, {static_cast<std::size_t>(grid)});
        }
    }
    // The ground is kept under floored tiles whose corners aren't in one plane, so it moves when those change.
    // Beside a pool it also goes under the floor's edge.
    if (auto twisted = twistedFloors(); twisted != twistedFloors_) {
        twistedFloors_ = std::move(twisted);
        groundChanged();
    } else if (std::ranges::any_of(lot_.instances, [](const auto& i) { return i.poolWater; })) {
        moveGround();
    }
    renderer_.show(lotShown());
}

void Game::showFloorPlan(const std::vector<ts2::content::FloorQuarter>& plan) {
    if (!lotContent_ || (plan.empty() && floorPlanWas_.empty())) {
        floorPlan_ = plan;
        return;
    }
    ts2::content::setFloors(*lotContent_, floorPlanWas_);
    floorPlanWas_ = ts2::content::setFloors(*lotContent_, plan);
    floorPlan_ = plan;
    std::set<std::int32_t> levels = std::exchange(floorPlanLevels_, {});
    for (const auto& q : plan) {
        floorPlanLevels_.insert(q.level);
    }
    levels.insert(floorPlanLevels_.begin(), floorPlanLevels_.end());
    redrawFloors(levels);
}

ts2::sim::FloorObjects Game::floorObjects() {
    constexpr std::size_t kPlacementField = 0x2A;
    ts2::sim::FloorObjects objects;
    if (!lotLife_ || !lotContent_) {
        return objects;
    }
    const auto bounds = lotContent_->worldBounds.value_or(ts2::content::WorldBounds{});
    lotLife_->simulation().world().nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const ts2::sim::SimObject& o) {
        if (o.tile && ts2::sim::standsOnTile(o, *o.tile) && !ts2::sim::inSlot(o) && !ts2::sim::keptOffLists(o)) {
            // The simulation's tiles run the other way round from the floor grid.
            objects[{ts2::content::gridLevel(*lotContent_, o.tile->level), o.tile->y - bounds.minX, o.tile->x - bounds.minY}].push_back(
                {o.id, static_cast<std::uint16_t>(o.data[kPlacementField])});
        }
        return false;
    });
    return objects;
}

ts2::sim::FloorRules Game::floorRules(const ts2::sim::FloorObjects& objects, const ts2::sim::FloorSupport* support) {
    std::function<bool(std::int32_t, std::int32_t, std::int32_t)> heldUp;
    if (support != nullptr) {
        heldUp = [support](std::int32_t level, std::int32_t x, std::int32_t y) { return support->allowed(level, x, y); };
    }
    return {*lotContent_, objects,
            [this](const ts2::sim::FloorObject& object) {
                const auto* o = lotLife_ ? lotLife_->simulation().world().find(object.id) : nullptr;
                return o != nullptr && exemptUnderFloor(*o);
            },
            std::move(heldUp),
            lotLife_ ? lotLife_->simulation().world().lotShape().beachSide : std::nullopt, cheats_.tileLocks()};
}

void Game::stopPlans() {
    stopFloorTool();
    stopRailingTool();
    stopPaintTool();
    stopWallTool();
}

void Game::stopFloorTool() {
    showFloorPlan({});
    floorPlan_.clear();
    floorPlanWas_.clear();
    floorPlanKey_.clear();
    floorStart_.reset();
    floorHover_.reset();
    floorSupport_.reset();
    gridSupport_.reset();
    wallLabels_.hide(screen_);
    if (floorTipShown_) {
        hideWorldTip();
        floorTipShown_ = false;
    }
}

std::optional<std::array<float, 2>> Game::storeyPoint(int storey, const std::array<float, 3>& ray, std::array<float, 2> near) const {
    const auto eye = orbit_.camera().eye;
    std::optional<std::array<float, 2>> at;
    constexpr int kTries = 4;
    for (int i = 0; i < kTries; ++i) {
        const auto p0 = lotLife_->scenePointAt(near[0], near[1], storey, lot_);
        const auto p1 = lotLife_->scenePointAt(near[0] + 1, near[1], storey, lot_);
        const auto p2 = lotLife_->scenePointAt(near[0], near[1] + 1, storey, lot_);
        const std::array<float, 3> a{p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]}, b{p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2]};
        const std::array<float, 3> n{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
        const float along = n[0] * ray[0] + n[1] * ray[1] + n[2] * ray[2];
        if (std::abs(along) <= 1e-6f) {
            return std::nullopt;
        }
        const float t = (n[0] * (p0[0] - eye[0]) + n[1] * (p0[1] - eye[1]) + n[2] * (p0[2] - eye[2])) / along;
        if (t <= 0) {
            return std::nullopt;
        }
        at = lotLife_->routePoint({eye[0] + t * ray[0], eye[1] + t * ray[1], eye[2] + t * ray[2]});
        const std::array<float, 2> tile{std::floor((*at)[0]) + 0.5f, std::floor((*at)[1]) + 0.5f};
        if (tile == near) {
            return at;
        }
        near = tile;
    }
    // The mouse meets the storey only where it crosses a tile's own plane inside that tile. Near a
    // foundation the tiles' planes can send it back and forth, and then it meets none.
    return std::nullopt;
}

void Game::updateFloorTool(std::span<const std::uint8_t>, const std::optional<std::array<float, 3>>& ray) {
    using Tool = app::LotUi::Tool;
    const auto choice = lotUi_.floorChoice();
    if (!lotLife_ || !lotContent_ || buyTool_ != Tool::Floor || !lotUi_.floorCategoryOpen() || !choice) {
        if (floorHover_ || !floorPlanWas_.empty()) {
            stopFloorTool();
        }
        return;
    }
    const std::int32_t ground = ts2::content::groundGridLevel(*lotContent_);
    if (ray && !freeCam_) {
        const auto eye = orbit_.camera().eye;
        const auto onPlane = [&](std::int32_t level) -> std::optional<app::FloorSpot> {
            std::array<float, 2> near{0.5f, 0.5f};
            if (floorHover_) {
                near = {static_cast<float>(floorHover_->y) + 0.5f, static_cast<float>(floorHover_->x) + 0.5f};
            }
            const auto at = storeyPoint(level - ground + 1, *ray, near);
            // The floor grid's x and y are the route position's y and x.
            return at ? std::optional<app::FloorSpot>(app::floorSpotAt((*at)[1], (*at)[0], level)) : std::nullopt;
        };
        // The first storey the mouse meets decides: its floor, or its grid where a floor can go, else the
        // ground. The floors tested are the lot's own, not the plan shown.
        std::optional<app::FloorSpot> picked;
        const auto floored = [&](const app::FloorSpot& s) {
            const auto was = std::find_if(floorPlanWas_.begin(), floorPlanWas_.end(), [&](const auto& q) {
                return q.level == s.level && q.x == s.x && q.y == s.y && q.quarter == s.quarter;
            });
            return was != floorPlanWas_.end() ? !was->pattern.empty() : !ts2::content::floorPatternAt(*lotContent_, s.level, s.x, s.y, s.quarter).empty();
        };
        if (!floorSupport_) {
            floorSupport_.emplace(app::floorSupport(*lotContent_, *assets_.get(), lotLife_ ? &lotLife_->simulation().world() : nullptr, heldPieces()));
        }
        if (floorStart_) {
            // A drag stays on the storey it started on.
            picked = onPlane(floorStart_->level);
        } else {
            for (std::int32_t level = lotView_.view.level; level > ground && !picked; --level) {
                if (const auto s = onPlane(level); s && app::floorSurfaceAt(*lotContent_, *s) && (floored(*s) || floorSupport_->allowed(level, s->x, s->y))) {
                    picked = s;
                }
            }
        }
        if (!picked) {
            if (const auto hit = groundHit(lot_, *lotContent_, eye, *ray)) {
                const auto at = lotLife_->routePoint({eye[0] + (*ray)[0] * *hit, eye[1] + (*ray)[1] * *hit, eye[2] + (*ray)[2] * *hit});
                picked = app::floorSpotAt(at[1], at[0], ground);
            }
            // Over a pool the mouse reaches the pool's bottom.
            if (!picked || !app::floorSurfaceAt(*lotContent_, *picked)) {
                picked.reset();
                for (std::int32_t level = ground - 1; level >= 0 && !picked; --level) {
                    if (const auto s = onPlane(level); s && floored(*s)) {
                        picked = s;
                    }
                }
            }
        }
        if (picked) {
            floorHover_ = picked;
        }
    }
    if (!floorHover_) {
        return;
    }
    const bool remove = ts2::platform::ctrlHeld();
    const bool room = ts2::platform::keyHeld(ts2::platform::Key::Shift);
    const app::FloorSpot from = floorStart_.value_or(*floorHover_);
    // Dragging off the quarter pressed ends the one-quarter mode.
    if (quarterTiles_ && floorStart_ && !(*floorHover_ == from)) {
        quarterTiles_ = false;
    }
    const std::string pattern = remove ? std::string() : choice->pattern;
    const std::string key = std::format("{} {} {} {} {} {} {} {} {} {} {} {}", from.level, from.x, from.y, from.quarter, floorHover_->x, floorHover_->y,
                                        floorHover_->quarter, remove, room, quarterTiles_, pattern, lotLife_->funds());
    // A room's size counts each quarter as a quarter tile.
    const auto showLabels = [&] {
        const auto cost = static_cast<std::int32_t>(floorPlanCost_);
        const std::size_t quarters = floorPlan_.size();
        const std::string roomSize = quarters % 4 == 0 ? std::format("{}", quarters / 4) : std::format("{:g}", static_cast<double>(quarters) / 4);
        const std::string size = quarterTiles_ ? std::string("1 x 1")
                                 : room        ? roomSize
                                               : std::format("{} x {}", std::abs(floorHover_->x - from.x) + 1, std::abs(floorHover_->y - from.y) + 1);
        wallLabels_.show(screen_, cost, !lotLife_->canPay(cost), size, lotMouseUi_[0], lotMouseUi_[1]);
    };
    if (key == floorPlanKey_) {
        showLabels();
        return;
    }
    floorPlanKey_ = key;
    // The plan is worked out without the one shown.
    ts2::content::setFloors(*lotContent_, floorPlanWas_);
    const bool wasShown = !floorPlanWas_.empty();
    floorPlanWas_.clear();
    if (!floorSupport_) {
        floorSupport_.emplace(app::floorSupport(*lotContent_, *assets_.get(), lotLife_ ? &lotLife_->simulation().world() : nullptr, heldPieces()));
    }
    const auto objects = floorObjects();
    const auto rules = floorRules(objects, floorSupport_ ? &*floorSupport_ : nullptr);
    const app::FloorLimits limits{
        [&](const ts2::sim::FloorTile& tile) { return !(pattern.empty() ? floorTakeUpRefusal(rules, tile) : floorLayRefusal(rules, tile)); },
        [&](const ts2::sim::FloorTile& tile) { return floorTileOpen(*lotContent_, tile); }};
    int refused = 0;
    if (room && !quarterTiles_) {
        constexpr int kNotEnclosed = 0x58;
        refused = !ts2::sim::floorTileOpen(*lotContent_, {from.level, from.x, from.y}) ? ts2::sim::kFloorTileClosed
                  : !app::floorFillable(*lotContent_, from)                 ? kNotEnclosed
                                                                            : 0;
    }
    // A wall, fence, half wall or stage side across the tile: 1 from its low corner, 2 the other way.
    // The wall manager counts tiles from the lot's world bounds and levels from the ground storey.
    startWallManager();
    const auto wallBounds = lotContent_->worldBounds.value_or(ts2::content::WorldBounds{});
    const std::int32_t firstLevel = lotContent_->roomGraph ? lotContent_->roomGraph->firstLevel : 0;
    const auto diagonal = [&](std::int32_t level, std::int32_t x, std::int32_t y) {
        return wallManager_ ? wallManager_->partingDiagonal(x + wallBounds.minX, y + wallBounds.minY, level + firstLevel) : 0;
    };
    auto stroke = refused != 0 ? std::vector<ts2::content::FloorQuarter>{}
                               : app::floorStroke(*lotContent_, from, *floorHover_, pattern, {quarterTiles_, room}, diagonal, limits);
    // In an apartment floors can be laid in the family's rooms and none taken up.
    if (const auto& home = lotLife_->limits(); home.apartment) {
        std::erase_if(stroke, [&](const auto& q) {
            return q.pattern.empty() || !home.mayChange(app::roomOf(*lotContent_, {q.level, q.x, q.y, q.quarter}).value_or(-1));
        });
    }
    const auto plan = app::keepPlatformFloors(*lotContent_, std::move(stroke), assets_.get()->buildScripts().platformFloors);
    floorPlanCost_ = app::floorStrokeCost(*lotContent_, plan, pattern.empty() ? app::FloorStroke::Remove : app::FloorStroke::Lay, [&](const std::string& name) { return lotUi_.floorPrice(name); });
    if (refused != 0) {
        constexpr std::uint32_t kUiText = 0x7FA7DC7C;  // string id, leakcheck: ok
        const std::string text = app::placementErrorText(
            [&](std::uint32_t table, std::uint32_t line) { return screen_.data().text(kUiText, table << 16 | line); }, refused, 0, 0);
        const auto at = lotLife_->scenePointAt(static_cast<float>(from.y) + 0.5f, static_cast<float>(from.x) + 0.5f, from.level - ground + 1, lot_);
        if (!text.empty()) {
            showWorldTip(text, at);
            floorTipShown_ = true;
        }
    } else if (floorTipShown_) {
        hideWorldTip();
        floorTipShown_ = false;
    }
    if (plan == floorPlan_ && wasShown) {
        floorPlanWas_ = ts2::content::setFloors(*lotContent_, plan);
    } else if (plan.empty() && wasShown) {
        floorPlan_.clear();
        redrawFloors(std::exchange(floorPlanLevels_, {}));
    } else {
        showFloorPlan(plan);
    }
    showLabels();
}

void Game::floorButton(bool down) {
    if (!lotLife_ || !lotContent_) {
        return;
    }
    if (down) {
        floorStart_ = floorHover_;
        floorPlanKey_.clear();
        return;
    }
    if (!floorStart_) {
        return;
    }
    const app::FloorSpot start = *floorStart_;
    floorStart_.reset();
    floorPlanKey_.clear();
    const auto cost = static_cast<std::int32_t>(floorPlanCost_);
    if (floorPlan_.empty()) {
        return;
    }
    if (!lotLife_->canPay(cost)) {
        showFloorPlan({});
        floorPlanWas_.clear();
        if (audio_) {
            (void)audio_->playUi("ui_error");
        }
        return;
    }
    // A stroke on the ground storey first levels its box to the start tile's corner height, where the terrain
    // check allows. Shift levels the whole room, on any storey.
    const std::int32_t ground = ts2::content::groundGridLevel(*lotContent_);
    ts2::content::TerrainChanges groundLevelled;
    const bool room = ts2::platform::keyHeld(ts2::platform::Key::Shift) && !quarterTiles_;
    // A Ctrl stroke takes floors up and levels nothing, even where it puts a platform's own floor back.
    const bool removing = ts2::platform::ctrlHeld();
    const bool laying = !removing && std::any_of(floorPlan_.begin(), floorPlan_.end(), [](const auto& q) { return !q.pattern.empty(); });
    if (laying && (room || (start.level == ground && floorHover_))) {
        auto edit = levelEdit(groundLevelled);
        // The game levels before it lays the floors. The plan's own floors would make the check refuse
        // every corner.
        ts2::content::setFloors(*lotContent_, floorPlanWas_);
        // The terrain edit counts corners from the lot's world bounds, the floor grid from 0.
        const auto bounds = lotContent_->worldBounds.value_or(ts2::content::WorldBounds{});
        const std::int32_t storey = start.level - ground;
        const float height = edit.height({start.x + bounds.minX, start.y + bounds.minY, storey});
        if (room) {
            std::vector<ts2::content::TerrainCorner> corners;
            for (const auto& tile : app::roomTiles(*lotContent_, start)) {
                const std::int32_t x = tile.x + bounds.minX, y = tile.y + bounds.minY;
                corners.insert(corners.end(), {{x, y, storey}, {x + 1, y, storey}, {x, y + 1, storey}, {x + 1, y + 1, storey}});
            }
            edit.levelCorners(corners, height);
        } else {
            const auto end = quarterTiles_ ? start : *floorHover_;
            const ts2::content::TerrainCorner a{std::min(start.x, end.x) + bounds.minX, std::min(start.y, end.y) + bounds.minY, 0};
            const ts2::content::TerrainCorner b{std::max(start.x, end.x) + 1 + bounds.minX, std::max(start.y, end.y) + 1 + bounds.minY, 0};
            edit.flattenFloorBox(a, b, height);
        }
        floorPlanWas_ = ts2::content::setFloors(*lotContent_, floorPlan_);
    }
    auto heightsBefore = removing ? decltype(ts2::content::levelAroundFloors(*lotContent_, floorPlan_, ground)){}
                                  : ts2::content::levelAroundFloors(*lotContent_, floorPlan_, ground);
    auto heightsAfter = heightsBefore;
    if (const auto heights = lotContent_->grids.find(ts2::content::kFloorHeightGridInstance); heights != lotContent_->grids.end()) {
        for (auto& c : heightsAfter) {
            c.z = heights->second.f32(c.level, c.x, c.y, 0);
        }
    }
    floorsLaid_.push_back({floorPlanWas_, floorPlan_, std::move(heightsBefore), std::move(heightsAfter), std::move(groundLevelled)});
    keepFloorPlan(cost, "ui_build_flooring_plop");
}

void Game::keepFloorPlan(std::int32_t cost, const char* sound) {
    // A lot with no family and no Sim selected builds free.
    const std::int32_t charged = buildFree() ? 0 : cost;
    buyHand_.recordFloors(static_cast<std::uint32_t>(floorsLaid_.size() - 1), charged);
    lotLife_->handPay(charged);
    floorPlan_.clear();
    floorPlanWas_.clear();
    floorPlanLevels_.clear();
    floorSupport_.reset();
    if (audio_ && sound != nullptr) {
        (void)audio_->playUi(sound);
    }
    // A change kept in the history plays the buy or the sell sound by what it cost.
    if (charged != 0) {
        moneyText_.show(screen_, charged, lotMouseUi_[0], lotMouseUi_[1]);
        if (audio_) {
            (void)audio_->playUi(charged > 0 ? "ui_object_buy" : "ui_object_sell");
        }
    }
    const auto& laid = floorsLaid_.back();
    if (!laid.ground.empty()) {
        groundChanged();
        wallsChanged();
    }
    if (!laid.heightsBefore.empty() || !laid.ground.empty()) {
        floorsChanged();
    } else {
        lotShapeChanged();
    }
}

void Game::smashFloor(std::int32_t level, const std::array<float, 2>& at) {
    if (!lotLife_ || !lotContent_) {
        return;
    }
    // The game takes up the whole tile's floor, all four quarters. Over a foundation, deck, stage or pool it
    // takes out the platform's tile instead.
    const auto spot = app::floorSpotAt(at[1], at[0], level);
    if (smashPool(spot.level, spot.x, spot.y, static_cast<std::uint8_t>(1u << spot.quarter)) || smashPlatform(spot.level, spot.x, spot.y) ||
        app::platformTile(*lotContent_, spot.level, spot.x, spot.y)) {
        return;
    }
    std::vector<ts2::content::FloorQuarter> plan;
    for (int quarter = 0; quarter < 4; ++quarter) {
        if (!ts2::content::floorPatternAt(*lotContent_, spot.level, spot.x, spot.y, quarter).empty()) {
            plan.push_back({spot.level, spot.x, spot.y, quarter, {}, 1});
        }
    }
    if (plan.empty()) {
        return;
    }
    const auto objects = floorObjects();
    if (const auto refused = floorTakeUpRefusal(floorRules(objects, nullptr), {spot.level, spot.x, spot.y})) {
        tellPlatformSmashed(refused, spot.x, spot.y, spot.level - ts2::content::groundGridLevel(*lotContent_) + 1);
        return;
    }
    stopFloorTool();
    const auto cost = static_cast<std::int32_t>(app::floorStrokeCost(*lotContent_, plan, app::FloorStroke::Remove,
                                                                     [&](const std::string& name) { return lotUi_.floorPrice(name); }));
    showFloorPlan(plan);
    floorsLaid_.push_back({floorPlanWas_, floorPlan_, {}, {}, {}});
    keepFloorPlan(cost, nullptr);
}

void Game::toggleFloors(std::uint32_t id, bool in) {
    if (!lotContent_ || id >= floorsLaid_.size()) {
        return;
    }
    // A plan on show goes first, so it doesn't stay laid over what comes back.
    stopFloorTool();
    auto& laid = floorsLaid_[id];
    ts2::content::setFloors(*lotContent_, in ? laid.after : laid.before);
    // The stroke levelled its ground first and then round its floors, which may be the same corners.
    if (in) {
        laid.ground.toggle(*lotContent_);
        ts2::content::setCornerHeights(*lotContent_, laid.heightsAfter);
    } else {
        ts2::content::setCornerHeights(*lotContent_, laid.heightsBefore);
        laid.ground.toggle(*lotContent_);
    }
    if (!laid.ground.empty()) {
        groundChanged();
        startWallManager();
        wallsChanged();
    }
    floorsChanged();
}

} // namespace app
