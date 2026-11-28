#include "game.hpp"

#include "placement_errors.hpp"
#include "platform/platform.hpp"

#include "content/terrain_brush.hpp"
#include "content/terrain_edit.hpp"

#include <array>
#include <cmath>

namespace app {

namespace {

using Operation = ts2::content::BuildScripts::SculptBrush::Operation;

// A terrain step, the grid corner heights snap to.
constexpr float kTerrainStep = 0.1875f;
// The brush's radius in corners for the small, medium and large sizes, and the marker's scale.
constexpr std::array<float, 3> kBrushRadius{1.0f, 5.5f, 10.0f};
constexpr std::array<float, 3> kMarkerScale{2.0f, 5.5f, 10.0f};
// While the button is held the brush works this often, in milliseconds.
constexpr std::uint64_t kDabInterval = 100;
// Placement errors (UI text table 0x89, see placement_errors.cpp): the terrain tools work only on the
// ground storey, and a stroke that costs more than the household has stops.
constexpr int kGroundOnly = 0x8C, kCantAfford = 0x16;

ts2::scene::EmitterPlace placeAt(const std::array<float, 3>& point, float scale) {
    ts2::scene::EmitterPlace where;
    where.position = point;
    where.scale = scale;
    return where;
}

std::uint64_t nowMs() {
    return ts2::platform::ticksNs() / 1'000'000;
}

} // namespace

void Game::stopSculptTool() {
    if (sculptHeld_) {
        sculptButton(false);
    }
    if (sculptMarker_) {
        sculptMarker_->stop(true);
        sculptMarker_.reset();
    }
    sculptMarkerName_.clear();
    sculptPoint_.reset();
    sculptBrush_.reset();
    if (sculptTipShown_) {
        hideWorldTip();
        sculptTipShown_ = false;
    }
}

void Game::sculptTip(int code, const std::array<float, 2>& at) {
    constexpr std::uint32_t kUiText = 0x7FA7DC7C;  // string id, leakcheck: ok
    const std::string text = app::placementErrorText(
        [&](std::uint32_t table, std::uint32_t line) { return screen_.data().text(kUiText, table << 16 | line); }, code, 0, 0);
    if (text.empty()) {
        return;
    }
    // The terrain grid's x and y are the lot's object axes' y and x, from the lot's world bounds.
    const auto bounds = lotContent_->worldBounds.value_or(ts2::content::WorldBounds{});
    showWorldTip(text, lotLife_->scenePointAt(at[1] - static_cast<float>(bounds.minY), at[0] - static_cast<float>(bounds.minX), sculptStorey_, lot_));
    sculptTipShown_ = true;
}

void Game::updateSculptTool(std::span<const std::uint8_t> shown, const std::optional<std::array<float, 3>>& ray) {
    using Tool = app::LotUi::Tool;
    const auto choice = lotUi_.elevationChoice();
    if (!lotLife_ || !lotContent_ || buyTool_ != Tool::Sculpt || lotUi_.mode() != app::LotUi::Mode::Build || !choice || !choice->brush) {
        if (sculptMarker_ || sculptHeld_ || sculptBrush_) {
            stopSculptTool();
        }
        return;
    }
    // Picking a brush sets the size back to small.
    if (std::exchange(sculptPicked_, false)) {
        sculptSize_ = 0;
        lotUi_.setBrushSize(0);
    }
    if (const auto size = lotUi_.takeBrushSize()) {
        sculptSize_ = std::clamp(*size, 0, 2);
    }
    // Shift swaps raise and lower while it is held, and the brush with that operation takes over.
    Operation wanted = choice->brush->operation;
    if (ts2::platform::keyHeld(ts2::platform::Key::Shift) && wanted != Operation::Smooth) {
        wanted = wanted == Operation::Raise ? Operation::Lower : Operation::Raise;
    }
    if (!sculptBrush_ || sculptBrush_->operation != wanted) {
        const auto swapped = wanted == choice->brush->operation ? choice : lotUi_.sculptBrush(wanted);
        sculptBrush_ = swapped && swapped->brush ? swapped->brush : choice->brush;
    }
    if (ray && !freeCam_) {
        if (const auto floor = app::BuyHand::floorPoint(lot_, shown, lotPicker_, orbit_.camera().eye, *ray, lot_.groundLevel, lotContent_.get(), true)) {
            const auto at = lotLife_->routePoint(floor->point);
            const auto bounds = lotContent_->worldBounds.value_or(ts2::content::WorldBounds{});
            sculptPoint_ = std::array<float, 2>{at[1] + static_cast<float>(bounds.minX), at[0] + static_cast<float>(bounds.minY)};
            sculptStorey_ = floor->storey;
        }
    }
    if (!sculptPoint_) {
        return;
    }
    // The marker stands on the corner nearest the mouse, sized to the brush: active while the button is
    // held, and for raise and lower an error one when the last dab changed nothing.
    const char* marker = nullptr;
    switch (sculptBrush_->operation) {
    case Operation::Raise: marker = !sculptHeld_ ? "terrainRaiseInactive" : sculptNothing_ ? "terrainRaiseError" : "terrainRaiseActive"; break;
    case Operation::Lower: marker = !sculptHeld_ ? "terrainLowerInactive" : sculptNothing_ ? "terrainLowerError" : "terrainLowerActive"; break;
    case Operation::Smooth: marker = sculptHeld_ ? "smoothToolActive" : "smoothToolInactive"; break;
    }
    if (marker != sculptMarkerName_ && lotEffectPlayer_) {
        if (sculptMarker_) {
            sculptMarker_->stop(true);
        }
        sculptMarkerName_ = marker;
        sculptMarker_ = lotEffectPlayer_->create(marker);
        if (sculptMarker_) {
            sculptMarker_->start(false);
        }
    }
    if (sculptMarker_) {
        const auto bounds = lotContent_->worldBounds.value_or(ts2::content::WorldBounds{});
        const float cx = std::nearbyint((*sculptPoint_)[0]), cy = std::nearbyint((*sculptPoint_)[1]);
        sculptMarker_->place(placeAt(lotLife_->scenePointAt(cy - static_cast<float>(bounds.minY), cx - static_cast<float>(bounds.minX), sculptStorey_, lot_),
                                     kMarkerScale[static_cast<std::size_t>(sculptSize_)]));
    }
    if (sculptHeld_ && nowMs() >= sculptNextDab_) {
        sculptDab();
    }
}

void Game::sculptDab() {
    sculptNextDab_ = nowMs() + kDabInterval;
    if (sculptTipShown_) {
        hideWorldTip();
        sculptTipShown_ = false;
    }
    const auto& point = *sculptPoint_;
    if (sculptStorey_ != 1) {
        sculptNothing_ = true;
        sculptTip(kGroundOnly, point);
        return;
    }
    const auto& brush = *sculptBrush_;
    auto& profile = sculptProfiles_[brush.profile];
    if (!profile) {
        profile = ts2::content::loadBrushProfile(lotUi_.products(), brush.profile);
        if (!profile) {
            return;
        }
    }
    // The brush moves only corners inside the lot's edge, on the ground storey.
    const auto bounds = lotContent_->worldBounds.value_or(ts2::content::WorldBounds{});
    const ts2::content::BrushWindow window{bounds.minX + 1, bounds.minY + 1, bounds.maxX, bounds.maxY};
    const float radius = kBrushRadius[static_cast<std::size_t>(sculptSize_)];
    auto edit = levelEdit(sculptChanges_);
    std::vector<ts2::content::TerrainRefusal> refusals;
    bool affordable = true, changed = false;
    const auto cx = static_cast<std::int32_t>(std::nearbyint(point[0])), cy = static_cast<std::int32_t>(std::nearbyint(point[1]));
    ts2::content::stampBrush(*profile, radius, cx, cy, window, [&](std::int32_t x, std::int32_t y, std::uint8_t pixel) {
        if (!affordable) {
            return;
        }
        const ts2::content::TerrainCorner c{x, y, 0};
        const float h = edit.height(c);
        std::optional<float> target;
        switch (brush.operation) {
        case Operation::Raise: target = ts2::content::raisedHeight(h, pixel, brush.strength, kTerrainStep); break;
        case Operation::Lower: target = ts2::content::loweredHeight(h, pixel, brush.strength, kTerrainStep); break;
        case Operation::Smooth:
            target = ts2::content::smoothedHeight(x, y, radius, kTerrainStep, [&](std::int32_t ax, std::int32_t ay) { return edit.height({ax, ay, 0}); });
            break;
        }
        if (!target || !edit.check(c, *target, ts2::content::TerrainEdit::kTerrainToolFlags, &refusals)) {
            return;
        }
        // The stroke costs the catalog price for every world unit the corners move, rounded up. A corner
        // whose added cost the household can't pay stops the dab.
        const double units = sculptUnits_ + std::fabs(static_cast<double>(*target) - h);
        const std::int32_t cost = buildFree() ? 0 : static_cast<std::int32_t>(std::ceil(units * lotUi_.elevationChoice()->price));
        if (cost > sculptCost_ && cost - sculptCost_ > lotLife_->funds()) {
            affordable = false;
            return;
        }
        sculptUnits_ = units;
        sculptCost_ = cost;
        edit.putGround(c, *target);
        changed = true;
    });
    sculptNothing_ = !changed;
    if (changed) {
        groundChanged();
    }
    if (!affordable) {
        sculptTip(kCantAfford, point);
    } else if (!changed && !refusals.empty()) {
        sculptTip(refusals.front().code, {refusals.front().x, refusals.front().y});
    }
}

void Game::sculptButton(bool down) {
    if (!lotLife_ || !lotContent_) {
        return;
    }
    if (down) {
        if (!sculptPoint_ || !sculptBrush_) {
            return;
        }
        if (sculptStorey_ != 1) {
            sculptTip(kGroundOnly, *sculptPoint_);
            return;
        }
        sculptHeld_ = true;
        sculptChanges_ = {};
        sculptUnits_ = 0;
        sculptCost_ = 0;
        sculptDab();
        if (audio_) {
            sculptSound_ = audio_->playUi("ui_build_terrain_lp");
        }
        return;
    }
    if (!sculptHeld_) {
        return;
    }
    sculptHeld_ = false;
    sculptNothing_ = false;
    if (audio_ && sculptSound_ != 0) {
        audio_->stop(sculptSound_);
        sculptSound_ = 0;
    }
    // The stroke is one change in the history, paid on release.
    if (sculptChanges_.empty()) {
        return;
    }
    levelled_.push_back(std::move(sculptChanges_));
    sculptChanges_ = {};
    buyHand_.recordTerrain(static_cast<std::uint32_t>(levelled_.size() - 1), sculptCost_);
    lotLife_->handPay(sculptCost_);
    if (sculptCost_ != 0) {
        moneyText_.show(screen_, sculptCost_, lotMouseUi_[0], lotMouseUi_[1]);
    }
    terrainLevelled();
}

} // namespace app
