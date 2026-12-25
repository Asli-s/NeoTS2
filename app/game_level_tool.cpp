#include "game.hpp"
#include "game_shared.hpp"

#include "placement_errors.hpp"
#include "wall_tool.hpp"

#include "content/floor_edit.hpp"
#include "content/terrain_edit.hpp"

#include <algorithm>
#include <cmath>

namespace app {

namespace {

// A terrain step, the grid corner heights snap to.
constexpr float kTerrainStep = 0.1875f;

} // namespace

ts2::content::TerrainEdit Game::levelEdit(ts2::content::TerrainChanges& changes) {
    startWallManager();
    return ts2::content::TerrainEdit(*lotContent_, *wallManager_, assets_.get()->buildScripts(),
                                     [this](std::int32_t x, std::int32_t y, std::int32_t l) { return terrainObjects(x, y, l); }, changes,
                                     lotLife_->simulation().world().lotShape().beachSide);
}

// The terrain edit counts corners in the floor grid's axes, the tool's y and x, from the lot's world
// bounds.
ts2::content::TerrainCorner Game::levelCorner(std::int32_t x, std::int32_t y, int level) const {
    const auto bounds = lotContent_->worldBounds.value_or(ts2::content::WorldBounds{});
    return {y + bounds.minX, x + bounds.minY, level};
}

void Game::stopLevelTool() {
    for (auto* effect : {&levelAnchor_, &levelMarker_}) {
        if (*effect) {
            (*effect)->stop(true);
            effect->reset();
        }
    }
    levelHover_.reset();
    levelStart_.reset();
    levelEnd_.reset();
    levelLabels_.hide(screen_);
    if (lotLife_) {
        lotLife_->setToolTiles({}, 1, true);
    }
}

void Game::lightLevelTiles(const PlatformCorner& from, const PlatformCorner& to, bool checked) {
    ts2::content::TerrainChanges unused;
    auto edit = levelEdit(unused);
    auto& lot = *lotContent_;
    const std::int32_t gridGround = ts2::content::groundGridLevel(lot);
    const int level = from.level;
    std::vector<LotLife::ToolTile> tiles;
    for (std::int32_t x = std::min(from.x, to.x); x <= std::max(from.x, to.x); ++x) {
        for (std::int32_t y = std::min(from.y, to.y); y <= std::max(from.y, to.y); ++y) {
            const auto h = [&](std::int32_t dx, std::int32_t dy) { return edit.height(levelCorner(x + dx, y + dy, level)); };
            // The floor grid's x and y are the tool's y and x.
            const auto floored = [&](int q) { return !ts2::content::floorPatternAt(lot, gridGround + level, y, x, q).empty(); };
            const bool bare = level == 0 && !floored(0) && !floored(1) && !floored(2) && !floored(3);
            // A tile lights red when any of its corners can't go to the target height.
            bool refused = false;
            for (std::int32_t dx = 0; checked && dx < 2; ++dx) {
                for (std::int32_t dy = 0; dy < 2; ++dy) {
                    refused = refused ||
                              !edit.check(levelCorner(x + dx, y + dy, level), levelTarget_, ts2::content::TerrainEdit::kTerrainToolFlags, nullptr);
                }
            }
            tiles.push_back({static_cast<float>(x), static_cast<float>(y), {h(0, 0), h(1, 0), h(0, 1), h(1, 1)}, bare, 0x0F, refused});
        }
    }
    lotLife_->setToolTiles(std::move(tiles), level + 1, true);
}

void Game::placeLevelAnchor(const std::array<float, 2>& at) {
    // The anchor is the start tile's corner on the side away from the mouse in each axis, and the box
    // levels to the ground or floor height there.
    const auto& start = *levelStart_;
    const float cx = static_cast<float>(start.x) + 0.5f, cy = static_cast<float>(start.y) + 0.5f;
    const std::int32_t ax = at[0] <= cx ? start.x + 1 : start.x;
    const std::int32_t ay = at[1] <= cy ? start.y + 1 : start.y;
    ts2::content::TerrainChanges unused;
    levelTarget_ = levelEdit(unused).height(levelCorner(ax, ay, start.level));
    if (levelAnchor_) {
        levelAnchor_->place(ts2::scene::EmitterPlace::at(lotLife_->scenePointAt(static_cast<float>(ax), static_cast<float>(ay), start.level + 1, lot_)));
    }
    // The marker stands at the box's far corner: the mouse tile's corner on the side away from the anchor.
    const auto mx = static_cast<std::int32_t>(std::floor(at[0])), my = static_cast<std::int32_t>(std::floor(at[1]));
    if (levelMarker_) {
        levelMarker_->place(ts2::scene::EmitterPlace::at(lotLife_->scenePointAt(static_cast<float>(at[0] <= cx ? mx : mx + 1),
                                                           static_cast<float>(at[1] <= cy ? my : my + 1), start.level + 1, lot_)));
    }
}

std::int32_t Game::levelCost(const PlatformCorner& from, const PlatformCorner& to) {
    // Each corner of the box the check lets move costs the tool's price for every terrain step it
    // moves, rounded to the nearest, a half to the even one. Nothing across storeys.
    if (from.level != to.level || buildFree()) {
        return 0;
    }
    ts2::content::TerrainChanges unused;
    auto edit = levelEdit(unused);
    std::int32_t cost = 0;
    for (std::int32_t x = std::min(from.x, to.x); x <= std::max(from.x, to.x) + 1; ++x) {
        for (std::int32_t y = std::min(from.y, to.y); y <= std::max(from.y, to.y) + 1; ++y) {
            const auto c = levelCorner(x, y, from.level);
            if (edit.check(c, levelTarget_, ts2::content::TerrainEdit::kTerrainToolFlags, nullptr)) {
                cost += static_cast<std::int32_t>(std::nearbyint(std::fabs(levelTarget_ - edit.height(c)) / kTerrainStep)) * lotUi_.levelPrice();
            }
        }
    }
    return cost;
}

void Game::updateLevelTool(std::span<const std::uint8_t> shown, const std::optional<std::array<float, 3>>& ray) {
    using Tool = app::LotUi::Tool;
    if (!lotLife_ || !lotContent_ || buyTool_ != Tool::Level || lotUi_.mode() != app::LotUi::Mode::Build) {
        if (levelHover_ || levelAnchor_) {
            stopLevelTool();
        }
        return;
    }
    if (!ray || freeCam_) {
        return;
    }
    const auto floor = app::BuyHand::floorPoint(lot_, shown, lotPicker_, orbit_.camera().eye, *ray, lot_.groundLevel, lotContent_.get(), true);
    if (!floor) {
        return;
    }
    const auto at = lotLife_->routePoint(floor->point);
    levelMouse_ = std::array<float, 2>{at[0], at[1]};
    const PlatformCorner tile{static_cast<std::int32_t>(std::floor(at[0])), static_cast<std::int32_t>(std::floor(at[1])), floor->storey - 1};
    const bool changed = tile != levelHover_;
    levelHover_ = tile;
    if (!levelStart_) {
        // Hovering lights the tile under the mouse, unchecked. The markers show only while the button
        // is held.
        if (changed) {
            lightLevelTiles(tile, tile, false);
        }
        return;
    }
    // Dragging, a new tile on the start's storey moves the anchor and makes it the box's far end, lit by
    // whether each tile's corners may go to the target, with the box's price.
    if (!changed || tile.level != levelStart_->level) {
        return;
    }
    placeLevelAnchor(at);
    levelEnd_ = tile;
    lightLevelTiles(*levelStart_, tile, true);
    levelCost_ = levelCost(*levelStart_, tile);
    // The size beside the price, between the box's outer corners.
    const app::WallTool::Corner from{std::min(levelStart_->x, tile.x), std::min(levelStart_->y, tile.y)};
    const app::WallTool::Corner to{std::max(levelStart_->x, tile.x) + 1, std::max(levelStart_->y, tile.y) + 1};
    levelSize_ = app::WallTool::sizeText(from, app::WallTool::Plan{.end = to});
    levelLabels_.show(screen_, levelCost_, !lotLife_->canPay(levelCost_), levelSize_, lotMouseUi_[0], lotMouseUi_[1]);
}

std::string Game::cantAffordText() {
    constexpr std::uint32_t kUiText = 0x7FA7DC7C;  // string id, leakcheck: ok
    constexpr int kCantAfford = 0x16;
    return app::placementErrorText([&](std::uint32_t table, std::uint32_t line) { return screen_.data().text(kUiText, table << 16 | line); }, kCantAfford, 0, 0);
}

void Game::levelButton(bool down) {
    if (!lotLife_ || !lotContent_) {
        return;
    }
    if (down) {
        if (!levelHover_ || !levelMouse_) {
            return;
        }
        const auto bounds = lotContent_->worldBounds.value_or(ts2::content::WorldBounds{});
        const auto& t = *levelHover_;
        // A press off the lot starts nothing.
        if (t.y + bounds.minX < bounds.minX || t.y + bounds.minX > bounds.maxX || t.x + bounds.minY < bounds.minY || t.x + bounds.minY > bounds.maxY) {
            return;
        }
        levelStart_ = t;
        levelEnd_ = t;
        // The anchor post and the marker show while the drag lasts.
        if (lotEffectPlayer_) {
            for (auto [effect, name] : {std::pair{&levelAnchor_, "AnchorPost"}, std::pair{&levelMarker_, "levelToolActive"}}) {
                *effect = lotEffectPlayer_->create(name);
                if (*effect) {
                    (*effect)->start(false);
                }
            }
        }
        placeLevelAnchor(*levelMouse_);
        lightLevelTiles(t, t, false);
        levelCost_ = 0;
        if (audio_) {
            (void)audio_->playUi("ui_build_terrain_level_mdown");
        }
        return;
    }
    if (!levelStart_) {
        return;
    }
    const PlatformCorner start = *levelStart_;
    const PlatformCorner end = levelHover_.value_or(start);
    const std::int32_t cost = levelCost(start, end);
    if (!lotLife_->canPay(cost)) {
        const std::string text = cantAffordText();
        if (!text.empty()) {
            showWorldTip(text, lotLife_->scenePointAt(static_cast<float>(end.x), static_cast<float>(end.y), end.level + 1, lot_));
        }
    } else {
        applyLevel(start, end, cost);
        if (audio_) {
            (void)audio_->playUi("ui_build_terrain_level_mup");
        }
    }
    for (auto* effect : {&levelAnchor_, &levelMarker_}) {
        if (*effect) {
            (*effect)->stop(true);
            effect->reset();
        }
    }
    levelStart_.reset();
    levelEnd_.reset();
    levelHover_.reset();
    levelLabels_.hide(screen_);
    lotLife_->setToolTiles({}, 1, true);
}

void Game::applyLevel(const PlatformCorner& from, const PlatformCorner& to, std::int32_t cost) {
    if (from.level != to.level) {
        return;
    }
    // Every corner of the box, in the terrain edit's x then y order, goes to the target where the check
    // lets it. The storeys above move with it where their floors stay held up. A refused corner is
    // skipped without a word.
    ts2::content::TerrainChanges changes;
    auto edit = levelEdit(changes);
    const auto a = levelCorner(std::min(from.x, to.x), std::min(from.y, to.y), from.level);
    const auto b = levelCorner(std::max(from.x, to.x) + 1, std::max(from.y, to.y) + 1, from.level);
    for (std::int32_t x = a.x; x <= b.x; ++x) {
        for (std::int32_t y = a.y; y <= b.y; ++y) {
            const ts2::content::TerrainCorner c{x, y, from.level};
            if (edit.check(c, levelTarget_, ts2::content::TerrainEdit::kTerrainToolFlags, nullptr)) {
                edit.putCorner(c, levelTarget_, true);
            }
        }
    }
    keepLevelled(std::move(changes), cost);
}

void Game::keepLevelled(ts2::content::TerrainChanges changes, std::int32_t cost) {
    if (changes.empty()) {
        return;
    }
    levelled_.push_back({std::move(changes), {}});
    buyHand_.recordTerrain(static_cast<std::uint32_t>(levelled_.size() - 1), cost);
    lotLife_->handPay(cost);
    if (cost != 0) {
        moneyText_.show(screen_, cost, lotMouseUi_[0], lotMouseUi_[1]);
    }
    terrainLevelled();
}

void Game::askFlattenLot() {
    // String ids, leakcheck: ok
    constexpr std::uint32_t kUiText = 0x7FA7DC7C, kAsk = 0x0099000C, kYes = 0x008E0003, kNo = 0x008E0004;  // leakcheck: ok
    auto& data = screen_.data();
    flattenAsk_.open(screen_, uiWidth_, uiHeight_, {}, data.text(kUiText, kAsk), {{kYesButton, data.text(kUiText, kYes)}, {kNoButton, data.text(kUiText, kNo)}},
                     nullptr);
}

void Game::answerFlattenLot(bool yes) {
    flattenAsk_.close(screen_);
    if (!yes || !lotLife_ || !lotContent_) {
        return;
    }
    ts2::content::TerrainChanges changes;
    auto edit = levelEdit(changes);
    const std::int32_t cost = buildFree() ? 0 : edit.flattenLotSteps() * lotUi_.levelPrice();
    if (!lotLife_->canPay(cost)) {
        // The message stands on the floor in the middle of the view.
        const auto ray = screenRay(orbit_.camera(), width_, height_, static_cast<float>(width_) / 2, static_cast<float>(height_) / 2);
        const auto floor = app::BuyHand::floorPoint(lot_, lotVisible_, lotPicker_, orbit_.camera().eye, ray, lot_.groundLevel, lotContent_.get(), true);
        const std::string text = cantAffordText();
        if (floor && !text.empty()) {
            showWorldTip(text, floor->point);
        }
        return;
    }
    edit.flattenLot();
    keepLevelled(std::move(changes), cost);
    if (audio_) {
        (void)audio_->playUi("ui_flatten_lot");
    }
}

void Game::toggleLevelled(std::uint32_t id, bool) {
    if (!lotContent_ || id >= levelled_.size()) {
        return;
    }
    stopLevelTool();
    auto& change = levelled_[id];
    if (!change.paints.empty()) {
        change.paints.toggle(*lotContent_);
        groundPainted();
        return;
    }
    change.corners.toggle(*lotContent_);
    terrainLevelled();
}

void Game::terrainLevelled() {
    floorBlocked_.clear();
    groundChanged();
    wallsChanged();
    floorsChanged();
    if (snow_.onLot.level > 0) {
        layLotSnow(snow_.onLot);
    }
}

} // namespace app
