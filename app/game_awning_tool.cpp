// Build mode's awning tool: a drag covers every tile of its rectangle with the awning chosen, which is
// shown as it will be built. With Ctrl held at the press it takes awnings away instead.
#include "game.hpp"

#include "floor_tool.hpp"
#include "placement_errors.hpp"
#include "wall_tool.hpp"
#include "platform/platform.hpp"

#include "content/awning_edit.hpp"
#include "content/floor_edit.hpp"
#include "content/terrain_edit.hpp"
#include "sim/floor_support.hpp"
#include "sim/world.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace app {

namespace {

// Whether a post at (x, y) comes within 0.05 tiles of an object's footprint.
bool touches(const ts2::content::TerrainObject& object, float x, float y) {
    constexpr float kPostRadius = 0.05f;
    return std::ranges::any_of(object.footprint, [&](const std::array<float, 4>& r) {
        const auto [x0, y0, x1, y1] = r;
        if (x0 >= x1 || y0 >= y1) {
            return false;
        }
        const float dx = x - std::clamp(x, x0, x1), dy = y - std::clamp(y, y0, y1);
        return dx * dx + dy * dy < kPostRadius * kPostRadius;
    });
}

// The kind of platform on a quarter of a tile, none when there is none.
std::optional<ts2::content::BuildScripts::Platform::Kind> platformAt(const ts2::content::Lot& lot, const ts2::content::BuildScripts& scripts,
                                                                    const FloorSpot& spot) {
    constexpr std::size_t kCellSize = 16;  // four 32-bit product ids
    const auto grid = lot.grids.find(ts2::content::kPlatformRegionGridInstance);
    if (grid == lot.grids.end() || grid->second.elementSize != kCellSize || !grid->second.contains(spot.level, spot.x, spot.y)) {
        return std::nullopt;
    }
    const auto product = static_cast<std::int32_t>(grid->second.u32(spot.level, spot.x, spot.y, static_cast<std::size_t>(spot.quarter)));
    const auto found = scripts.platforms.find(product);
    return found != scripts.platforms.end() ? std::optional(found->second.kind) : std::nullopt;
}

} // namespace

ts2::array3d::Array3D* Game::awningGrid() {
    auto& grids = lotContent_->grids;
    if (!grids.contains(ts2::content::kAwningGridInstance)) {
        // A lot last saved before there were awnings has no grid for them.
        const auto floors = grids.find(ts2::content::kFloorGridInstance);
        if (floors == grids.end()) {
            return nullptr;
        }
        auto empty = ts2::content::emptyAwningGrid(floors->second.width, floors->second.height, floors->second.levels);
        grids.emplace(ts2::content::kAwningGridInstance, std::move(empty));
    }
    auto& grid = grids.at(ts2::content::kAwningGridInstance);
    return grid.elementSize == 2 * sizeof(std::int32_t) ? &grid : nullptr;
}

ts2::content::AwningEdit Game::awningEdit(ts2::array3d::Array3D& grid) {
    startWallManager();
    wallManager_->save();
    const std::int32_t ground = ts2::content::groundGridLevel(*lotContent_);
    const auto anyWall = [this, ground](const std::array<std::int32_t, 2>& a, const std::array<std::int32_t, 2>& b, std::int32_t level) {
        return wallManager_->has({static_cast<float>(a[0]), static_cast<float>(a[1]), static_cast<float>(b[0]), static_cast<float>(b[1]), level - ground});
    };
    return {grid, ts2::content::awningWalls(*lotContent_), anyWall};
}

void Game::showAwningMarker(const std::string& name) {
    if (!lotEffectPlayer_ || name == awningMarkerName_) {
        return;
    }
    if (awningMarker_) {
        awningMarker_->stop(true);
    }
    awningMarkerName_ = name;
    awningMarker_ = lotEffectPlayer_->create(name);
    if (awningMarker_) {
        awningMarker_->start(false);
    }
}

void Game::hideAwningTip() {
    if (awningTipShown_) {
        hideWorldTip();
        awningTipShown_ = false;
    }
}

void Game::stopAwningTool() {
    if (awningMarker_) {
        awningMarker_->stop(true);
        awningMarker_.reset();
    }
    awningMarkerName_.clear();
    awningCorner_.reset();
    if (awningStart_) {
        endAwningDrag(false);
    }
    hideAwningTip();
}

void Game::updateAwningTool(std::span<const std::uint8_t> shown, const std::optional<std::array<float, 3>>& ray) {
    if (!lotLife_ || !lotContent_ || buyTool_ != app::LotUi::Tool::Awning || lotUi_.mode() != app::LotUi::Mode::Build || !lotUi_.awningChoice()) {
        if (awningCorner_ || awningMarker_) {
            stopAwningTool();
        }
        return;
    }
    if (ray && !freeCam_) {
        if (const auto floor = app::BuyHand::floorPoint(lot_, shown, lotPicker_, orbit_.camera().eye, *ray, lot_.groundLevel, lotContent_.get(), true)) {
            const auto at = lotLife_->routePoint(floor->point);
            // The nearest tile corner, on the storey the drag started on.
            const PlatformCorner corner{static_cast<std::int32_t>(std::floor(at[0] + 0.5f)), static_cast<std::int32_t>(std::floor(at[1] + 0.5f)),
                                        awningStart_ ? awningStart_->level : floor->storey - 1};
            if (awningStart_ && awningCorner_ && corner != *awningCorner_ && audio_) {
                (void)audio_->playUi("ui_build_deck_section");
            }
            awningCorner_ = corner;
        }
    }
    if (!awningCorner_) {
        return;
    }
    if (!awningStart_) {
        awningRemove_ = ts2::platform::ctrlHeld();
    }
    const std::string marker = awningRemove_ ? "deckDrawDemolish" : "awningDrawCreate";
    showAwningMarker(awningStart_ ? marker + "Active" : marker);
    if (awningMarker_) {
        awningMarker_->place(ts2::scene::EmitterPlace::at(plotScenePoint(*awningCorner_)));
    }
    if (!awningStart_) {
        return;
    }
    planAwnings();
    if (awningPlanned_) {
        awningLabels_.show(screen_, awningCost_, !lotLife_->canPay(awningCost_), awningSize_, lotMouseUi_[0], lotMouseUi_[1]);
    }
}

void Game::takeBackAwningPlan() {
    if (auto* grid = awningGrid()) {
        ts2::content::applyAwnings(*grid, awningPlan_.tiles, true);
    }
    awningPlan_.ground.toggle(*lotContent_);
    awningPlan_ = {};
}

void Game::planAwnings() {
    // Back at the corner pressed, the last plan stays, as in the original.
    if (awningPlanned_ == awningCorner_ || awningCorner_ == awningStart_) {
        return;
    }
    awningPlanned_ = awningCorner_;
    const bool groundBefore = !awningPlan_.ground.empty();
    const bool tilesBefore = !awningPlan_.tiles.empty();
    takeBackAwningPlan();
    hideAwningTip();
    const auto& start = *awningStart_;
    const auto& end = *awningCorner_;
    const auto [lowX, highX] = std::minmax({start.x, end.x});
    const auto [lowY, highY] = std::minmax({start.y, end.y});
    awningPlaceable_ = layAwningPlan({lowY, lowX}, {highY, highX}, start.level);
    if (!awningPlaceable_) {
        takeBackAwningPlan();
    }
    const bool groundMoved = groundBefore || !awningPlan_.ground.empty();
    if (tilesBefore || groundMoved || !awningPlan_.tiles.empty()) {
        wallsChanged();
    }
    if (groundMoved) {
        groundChanged();
    }
    awningSize_ = app::WallTool::sizeText({lowX, lowY}, app::WallTool::Plan{.end = {highX, highY}});
    // BUGFIX: the original puts the box's top on the ground storey at one height whatever the ground's, so
    // the box is buried or floats on high and low ground. It follows the corner pressed here.
    constexpr float kDeep = 150.0f, kAboveGround = 3.1f, kAboveFloor = 3.0f;
    const int storey = start.level + 1;
    const float ground = lot_.floorHeight ? lot_.floorHeight(storey, static_cast<float>(start.y), static_cast<float>(start.x)) : 0.0f;
    lotLife_->setToolBox(LotLife::ToolBox{static_cast<float>(lowX), static_cast<float>(lowY), static_cast<float>(highX - lowX), 0.0f, 0.0f,
                                          static_cast<float>(highY - lowY), start.level == 0 ? ground - kDeep : ground,
                                          ground + (start.level == 0 ? kAboveGround : kAboveFloor), storey, awningPlaceable_});
}

bool Game::layAwningPlan(const std::array<std::int32_t, 2>& low, std::array<std::int32_t, 2> high, int storey) {
    auto& lot = *lotContent_;
    auto* grid = awningGrid();
    const auto choice = lotUi_.awningChoice();
    if (grid == nullptr || !choice) {
        return false;
    }
    startWallManager();
    ts2::content::TerrainEdit terrain(lot, *wallManager_, assets_.get()->buildScripts(),
                                      [this](std::int32_t x, std::int32_t y, std::int32_t level) { return terrainObjects(x, y, level); },
                                      awningPlan_.ground, lotLife_->simulation().world().lotShape().beachSide);
    if (!awningRemove_ && !levelForAwnings(terrain, low, high, storey)) {
        return false;
    }
    // A rectangle with no area covers the one tile at its low corner.
    if (low[0] == high[0] || low[1] == high[1]) {
        high = {low[0] + 1, low[1] + 1};
    }
    const std::int32_t level = ts2::content::groundGridLevel(lot) + storey;
    auto edit = awningEdit(*grid);
    if (awningRemove_) {
        edit.take(low, high, level);
    } else if (!edit.put(low, high, level, choice->id)) {
        edit.revert();
        return false;
    }
    if (!edit.fit() || !awningPostsFree(edit.changes(), terrain)) {
        edit.revert();
        return false;
    }
    awningPlan_.tiles = edit.changes();
    awningCost_ = awningsCost(awningPlan_.tiles);
    return true;
}

// An awning taken away gives its whole price back.
std::int32_t Game::awningsCost(const std::vector<ts2::content::AwningChange>& changes) {
    if (buildFree()) {
        return 0;
    }
    std::int32_t cost = 0;
    for (const auto& c : changes) {
        cost += lotUi_.awningPrice(c.after[0]) - lotUi_.awningPrice(c.before[0]);
    }
    return cost;
}

bool Game::levelForAwnings(ts2::content::TerrainEdit& terrain, const std::array<std::int32_t, 2>& low, const std::array<std::int32_t, 2>& high, int storey) {
    const auto bounds = lotContent_->worldBounds.value_or(ts2::content::WorldBounds{});
    const auto corner = [&](std::int32_t x, std::int32_t y) { return ts2::content::TerrainCorner{x + bounds.minX, y + bounds.minY, storey}; };
    const float height = terrain.height(corner(awningStart_->y, awningStart_->x));
    constexpr float kSame = 0.0001f;
    for (std::int32_t x = low[0]; x <= high[0]; ++x) {
        for (std::int32_t y = low[1]; y <= high[1]; ++y) {
            const auto c = corner(x, y);
            if (std::abs(terrain.height(c) - height) < kSame) {
                continue;
            }
            // Only the ground storey is levelled. A floor higher up has to be level already.
            std::vector<ts2::content::TerrainRefusal> refusals;
            if (storey == 0 && terrain.check(c, height, ts2::content::TerrainEdit::kWallFlags, &refusals)) {
                terrain.putCorner(c, height);
                continue;
            }
            if (!refusals.empty()) {
                showAwningRefusal(refusals.front().code, {y, x, storey});
            }
            return false;
        }
    }
    return true;
}

void Game::showAwningRefusal(int code, const PlatformCorner& at) {
    constexpr std::uint32_t kUiText = 0x7FA7DC7C;  // string id, leakcheck: ok
    const std::string text = app::placementErrorText([&](std::uint32_t table, std::uint32_t line) { return screen_.data().text(kUiText, table << 16 | line); }, code, 0, 0);
    if (!text.empty()) {
        showWorldTip(text, plotScenePoint(at));
        awningTipShown_ = true;
    }
}

bool Game::awningPostsFree(const std::vector<ts2::content::AwningChange>& changes, const ts2::content::TerrainEdit& terrain) {
    using Kind = ts2::content::BuildScripts::Platform::Kind;
    const auto& lot = *lotContent_;
    const auto& scripts = assets_.get()->buildScripts();
    const std::int32_t ground = ts2::content::groundGridLevel(lot);
    const auto bounds = lot.worldBounds.value_or(ts2::content::WorldBounds{});
    const auto beachSide = lotLife_->simulation().world().lotShape().beachSide;
    const auto support = app::floorSupport(lot, *assets_.get(), &lotLife_->simulation().world(), heldPieces());
    const ts2::content::Awnings awnings(lot.grids.at(ts2::content::kAwningGridInstance), ts2::content::awningWalls(lot));
    // A post needs ground, or a floor or what holds one up, off the road, the beach and any foundation, deck
    // or pool, and clear of objects.
    const auto free = [&](const std::array<float, 2>& post, std::int32_t level) {
        constexpr int kNearBands = 3;  // the two beach bands nearest the sea
        const auto spot = app::floorSpotAt(post[0], post[1], level);
        const std::int32_t storey = level - ground, x = spot.x + bounds.minX, y = spot.y + bounds.minY;
        if (terrain.tileLocked({x, y, storey})) {
            return false;
        }
        if (storey > 0 && ts2::content::floorPatternAt(lot, level, spot.x, spot.y, spot.quarter).empty() &&
            !support.heldFromBelow(level, spot.x, spot.y, spot.quarter)) {
            return false;
        }
        if (storey == 0 && ts2::content::isBeachLocation(bounds, beachSide, post[0] + static_cast<float>(bounds.minX), post[1] + static_cast<float>(bounds.minY), kNearBands)) {
            return false;
        }
        const auto on = platformAt(lot, scripts, spot);
        if (on == Kind::Foundation || on == Kind::Deck || platformAt(lot, scripts, {level - 1, spot.x, spot.y, spot.quarter}) == Kind::Pool) {
            return false;
        }
        return std::ranges::none_of(terrainObjects(x, y, storey), [&](const auto& o) { return o.hidden == 0 && touches(o, post[0], post[1]); });
    };
    return std::ranges::all_of(changes, [&](const auto& c) {
        return std::ranges::all_of(awnings.posts(c.tile), [&](const auto& post) { return free(post, c.tile.level); });
    });
}

void Game::keepAwnings(AwningsBuilt built, std::int32_t cost) {
    const bool levelled = !built.ground.empty();
    awningsBuilt_.push_back(std::move(built));
    buyHand_.recordAwnings(static_cast<std::uint32_t>(awningsBuilt_.size() - 1), cost);
    lotLife_->handPay(cost);
    if (cost != 0) {
        moneyText_.show(screen_, cost, lotMouseUi_[0], lotMouseUi_[1]);
    }
    if (levelled) {
        floorBlocked_.clear();
    }
    lotShapeChanged();
}

void Game::endAwningDrag(bool keep) {
    if (keep) {
        keepAwnings(std::exchange(awningPlan_, {}), awningCost_);
    } else if (lotContent_ && (!awningPlan_.tiles.empty() || !awningPlan_.ground.empty())) {
        const bool levelled = !awningPlan_.ground.empty();
        takeBackAwningPlan();
        wallsChanged();
        if (levelled) {
            groundChanged();
        }
    }
    awningStart_.reset();
    awningPlanned_.reset();
    awningLabels_.hide(screen_);
    if (lotLife_) {
        lotLife_->setToolBox(std::nullopt);
    }
}

void Game::awningButton(bool down) {
    if (!lotLife_ || !lotContent_ || !awningCorner_) {
        return;
    }
    const auto poof = [&] {
        if (auto dust = lotEffectPlayer_ ? lotEffectPlayer_->create("build_mode_tool_poof") : nullptr) {
            dust->start(false);
            dust->place(ts2::scene::EmitterPlace::at(plotScenePoint(*awningCorner_)));
            wallPoofs_.push_back(std::move(dust));
        }
    };
    const auto sound = [&](const char* name) {
        if (audio_) {
            (void)audio_->playUi(name);
        }
    };
    if (down) {
        hideAwningTip();
        awningStart_ = awningCorner_;
        awningPlanned_.reset();
        awningPlaceable_ = false;
        awningCost_ = 0;
        poof();
        sound("ui_build_deck_mdown");
        return;
    }
    if (!awningStart_) {
        return;
    }
    planAwnings();
    const bool affordable = lotLife_->canPay(awningCost_);
    const bool keep = awningPlaceable_ && affordable && !awningPlan_.tiles.empty();
    endAwningDrag(keep);
    if (keep) {
        sound("ui_build_deck_mup");
    } else if (awningPlaceable_ && !affordable) {
        constexpr int kCantAfford = 0x16;
        showAwningRefusal(kCantAfford, *awningCorner_);
    }
    poof();
}

void Game::toggleAwnings(std::uint32_t id, bool in) {
    if (!lotContent_ || id >= awningsBuilt_.size()) {
        return;
    }
    stopAwningTool();
    auto& built = awningsBuilt_[id];
    if (auto* grid = awningGrid()) {
        ts2::content::applyAwnings(*grid, built.tiles, !in);
    }
    built.ground.toggle(*lotContent_);
    startWallManager();
    wallsChanged();
    if (!built.ground.empty()) {
        floorBlocked_.clear();
        groundChanged();
    }
    lotShapeChanged();
}

void Game::noteAwnings() {
    if (!awningMisfits_) {
        wallManager_->save();
        (void)awningsStillFit(false);
    }
}

bool Game::awningsStillFit(bool planning) {
    const auto grid = lotContent_->grids.find(ts2::content::kAwningGridInstance);
    if (grid == lotContent_->grids.end()) {
        return true;
    }
    auto misfits = ts2::content::reshapeAwnings(grid->second, ts2::content::awningWalls(*lotContent_));
    // Some lots come with awnings no shape fits, which don't count against a change of walls.
    if (!planning || !awningMisfits_) {
        awningMisfits_ = std::move(misfits);
        return true;
    }
    return std::ranges::includes(*awningMisfits_, misfits);
}

std::optional<std::int32_t> Game::awningAt(const ts2::scene::Picker::Hit& hit, const std::array<float, 3>& point) {
    if (!lotLife_ || !lotContent_ || hit.object != 0 || hit.instance >= lot_.instances.size() || !lot_.instances[hit.instance].name.starts_with("awning ")) {
        return std::nullopt;
    }
    const auto* grid = awningGrid();
    const auto at = lotLife_->routePoint(point);
    // The awning grid's x and y are the route's y and x.
    const auto x = static_cast<std::int32_t>(std::floor(at[1])), y = static_cast<std::int32_t>(std::floor(at[0]));
    const std::int32_t level = lot_.instances[hit.instance].level;
    if (grid == nullptr || !grid->contains(level, x, y)) {
        return std::nullopt;
    }
    std::int32_t id = -1;
    std::memcpy(&id, grid->at(level, x, y).data(), sizeof id);
    return id >= 0 ? std::optional(id) : std::nullopt;
}

void Game::smashAwning(std::int32_t level, const std::array<float, 2>& at) {
    auto* grid = lotContent_ ? awningGrid() : nullptr;
    if (!lotLife_ || grid == nullptr) {
        return;
    }
    // The awning grid's x and y are the route's y and x.
    const std::array<std::int32_t, 2> tile{static_cast<std::int32_t>(std::floor(at[1])), static_cast<std::int32_t>(std::floor(at[0]))};
    auto edit = awningEdit(*grid);
    edit.take(tile, {tile[0] + 1, tile[1] + 1}, level);
    // Where no shape fits what is left the awning stays, without a message.
    if (edit.changes().empty() || !edit.fit()) {
        edit.revert();
        return;
    }
    AwningsBuilt built{edit.changes(), {}};
    const std::int32_t cost = awningsCost(built.tiles);
    wallsChanged();
    keepAwnings(std::move(built), cost);
}

} // namespace app
