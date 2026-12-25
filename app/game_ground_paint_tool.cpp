#include "game.hpp"

#include "platform/platform.hpp"

#include "content/paint_brush.hpp"

#include <array>
#include <cmath>

namespace app {

namespace {

// The brush's width in tiles for the small, medium and large sizes, and the marker's scale.
constexpr std::array<float, 3> kBrushTiles{1.0f, 5.5f, 10.0f};
constexpr std::array<float, 3> kMarkerScale{1.5f, 6.9f, 13.0f};
constexpr std::uint32_t kBrushPicture = 0x0B8AF6BA;
// A stroke costs this part of the paint's catalog price for each point it works on.
constexpr double kPointPrice = 0.001;
// Placement errors (UI text table 0x89, see placement_errors.cpp): ground that takes no paint, and a
// stroke that costs more than the household has.
constexpr int kNotHere = 0x8C, kCantAfford = 0x16;

std::uint64_t nowMs() {
    return ts2::platform::ticksNs() / 1'000'000;
}

} // namespace

void Game::stopGroundPaintTool() {
    if (groundPaint_.held) {
        groundPaintButton(false);
    }
    if (groundPaint_.marker) {
        groundPaint_.marker->stop(true);
        groundPaint_.marker.reset();
    }
    groundPaint_.markerName.clear();
    groundPaint_.point.reset();
    if (std::exchange(groundPaint_.tipShown, false)) {
        hideWorldTip();
    }
}

void Game::updateGroundPaintTool(std::span<const std::uint8_t> shown, const std::optional<std::array<float, 3>>& ray) {
    auto& tool = groundPaint_;
    if (!lotLife_ || !lotContent_ || buyTool_ != app::LotUi::Tool::GroundPaint || lotUi_.mode() != app::LotUi::Mode::Build ||
        lotUi_.groundPaintChoice() == nullptr) {
        if (tool.marker || tool.held || tool.point) {
            stopGroundPaintTool();
        }
        return;
    }
    if (std::exchange(tool.picked, false)) {
        tool.size = 0;
        lotUi_.setBrushSize(0);
    }
    if (const auto size = lotUi_.takeBrushSize()) {
        tool.size = std::clamp(*size, 0, 2);
    }
    if (ray && !freeCam_) {
        if (const auto floor = app::BuyHand::floorPoint(lot_, shown, lotPicker_, orbit_.camera().eye, *ray, lot_.groundLevel, lotContent_.get(), true)) {
            tool.point = terrainPoint(floor->point);
            tool.storey = floor->storey;
        }
    }
    if (!tool.point) {
        return;
    }
    // The marker stands on the paint point nearest the mouse, sized to the brush.
    const char* marker = !tool.held ? "terrainPaintInactive" : ts2::platform::ctrlHeld() ? "terrainPaintRemove" : "terrainPaintAdd";
    if (marker != tool.markerName && lotEffectPlayer_) {
        if (tool.marker) {
            tool.marker->stop(true);
        }
        tool.markerName = marker;
        tool.marker = lotEffectPlayer_->create(marker);
        if (tool.marker) {
            tool.marker->start(false);
        }
    }
    if (tool.marker) {
        constexpr float kSteps = ts2::content::kPaintStepsPerTile;
        const auto bounds = lotContent_->worldBounds.value_or(ts2::content::WorldBounds{});
        const float x = std::nearbyint((*tool.point)[0] * kSteps) / kSteps, y = std::nearbyint((*tool.point)[1] * kSteps) / kSteps;
        ts2::scene::EmitterPlace where;
        where.position = lotLife_->scenePointAt(y - static_cast<float>(bounds.minY), x - static_cast<float>(bounds.minX), tool.storey, lot_);
        where.scale = kMarkerScale[static_cast<std::size_t>(tool.size)];
        tool.marker->place(where);
    }
    if (tool.held && nowMs() >= tool.nextDab) {
        groundPaintDab();
    }
}

void Game::groundPaintDab() {
    auto& tool = groundPaint_;
    const auto& rules = assets_.get()->paintBrushRules();
    tool.nextDab = nowMs() + static_cast<std::uint64_t>(rules.interval);
    if (std::exchange(tool.tipShown, false)) {
        hideWorldTip();
    }
    const auto tip = [&](int code, const std::array<float, 2>& at) {
        showTerrainTip(code, at, tool.storey);
        tool.tipShown = true;
    };
    if (tool.storey != 1) {
        tip(kNotHere, *tool.point);
        return;
    }
    const auto* choice = lotUi_.groundPaintChoice();
    if (!tool.brush) {
        tool.brush = ts2::content::loadBrushProfile(lotUi_.products(), kBrushPicture);
    }
    if (choice == nullptr || !tool.brush) {
        return;
    }
    const auto bounds = lotContent_->worldBounds.value_or(ts2::content::WorldBounds{});
    const auto pointAt = [](float v, std::int32_t low) {
        return static_cast<std::int32_t>(std::nearbyint((v - static_cast<float>(low)) * ts2::content::kPaintStepsPerTile));
    };
    ts2::content::PaintDab dab;
    dab.paint = ts2::platform::ctrlHeld() ? std::string{} : choice->texture;
    dab.width = kBrushTiles[static_cast<std::size_t>(tool.size)] * ts2::content::kPaintStepsPerTile;
    dab.x = pointAt((*tool.point)[0], bounds.minX);
    dab.y = pointAt((*tool.point)[1], bounds.minY);
    dab.strength = rules.strength;
    const std::size_t paintsBefore = lotContent_->terrainTextures ? lotContent_->terrainTextures->paints.size() : 0;
    const bool free = buildFree();
    const auto result = ts2::content::dabPaint(*lotContent_, *tool.brush, dab, [&] {
        const auto cost = free ? 0 : static_cast<std::int32_t>(std::ceil((tool.units + 1) * kPointPrice * choice->price));
        if (cost != tool.cost && !lotLife_->canPay(std::int64_t{cost} - tool.cost)) {
            return false;
        }
        tool.units += 1;
        tool.cost = cost;
        return true;
    }, tool.changes);
    // The first dab, and one with a paint new to the lot, draws the ground with every paint over all of
    // it, so that the next dabs only change its points.
    const bool newPaint = lotContent_->terrainTextures && lotContent_->terrainTextures->paints.size() != paintsBefore;
    if (result.changed && (!groundPaintsWhole_ || newPaint)) {
        pondsChanged({});
    } else if (result.changed && lot_.lotGround && !lot_.lotGround->meshes.empty()) {
        const auto runs = ts2::scene::repaintLotGround(lot_, *lotContent_);
        renderer_.updateMeshVertices(lot_, static_cast<std::size_t>(lot_.lotGround->meshes.front()), runs);
    }
    if (!result.affordable) {
        tip(kCantAfford, *tool.point);
    } else if (!result.changed && result.refused) {
        tip(kNotHere, {static_cast<float>(result.refused->first + bounds.minX), static_cast<float>(result.refused->second + bounds.minY)});
    }
}

void Game::groundPaintButton(bool down) {
    auto& tool = groundPaint_;
    if (!lotLife_ || !lotContent_) {
        return;
    }
    if (down) {
        if (tool.held) {
            groundPaintButton(false);
        }
        if (!tool.point) {
            return;
        }
        if (tool.storey != 1) {
            showTerrainTip(kNotHere, *tool.point, tool.storey);
            tool.tipShown = true;
            return;
        }
        tool.held = true;
        tool.changes = {};
        tool.units = 0;
        tool.cost = 0;
        groundPaintDab();
        if (audio_) {
            tool.sound = audio_->playUi("ui_build_terrain_paint_lp");
        }
        return;
    }
    if (!std::exchange(tool.held, false)) {
        return;
    }
    if (audio_ && tool.sound != 0) {
        audio_->stop(tool.sound);
        tool.sound = 0;
    }
    if (tool.changes.empty()) {
        return;
    }
    levelled_.push_back({{}, std::exchange(tool.changes, {})});
    buyHand_.recordTerrain(static_cast<std::uint32_t>(levelled_.size() - 1), tool.cost);
    lotLife_->handPay(tool.cost);
    if (tool.cost != 0) {
        moneyText_.show(screen_, tool.cost, lotMouseUi_[0], lotMouseUi_[1]);
    }
    groundPainted();
}

void Game::groundPainted() {
    pondsChanged({});
    lotLife_->simulation().groundPainted(*lotContent_);
    if (snow_.onLot.level > 0) {
        layLotSnow(snow_.onLot);
    }
}

} // namespace app
