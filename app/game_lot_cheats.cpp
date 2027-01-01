#include "game.hpp"

#include "diag/log.hpp"
#include "scene/roof_plan.hpp"
#include "sim/cheats.hpp"

#include <algorithm>
#include <format>
#include <limits>
#include <optional>

namespace app {

namespace {

// Cones, octagonal spires and roof type 22, which the roof slope cheats leave alone.
bool keepsItsSlope(std::uint32_t type) {
    return type == 7 || type == 9 || type == 22;
}

} // namespace

void Game::runLotCheat(const ts2::sim::LotRequest& request) {
    using What = ts2::sim::LotRequest::What;
    if (!lotLife_ || !lotContent_) {
        return;
    }
    const auto isFence = [this](std::uint32_t style, bool half) {
        const auto fence = wallManager_->fence(style);
        return fence && fence->halfWall == half;
    };
    switch (request.what) {
    case What::DeleteWalls: demolishAll([](std::uint32_t style) { return style == 1; }); break;
    case What::DeleteFences: demolishAll([&](std::uint32_t style) { return isFence(style, false); }); break;
    case What::DeleteHalfWalls: demolishAll([&](std::uint32_t style) { return isFence(style, true); }); break;
    case What::DeleteAwnings: smashAllAwnings(); break;
    case What::DeleteObjects: smashAllOfType(request.objectType); break;
    case What::AllRoofSlopes: slopeAllRoofs(request.number); break;
    case What::PickedRoofSlope: pickedRoofDegrees_ = request.number; break;
    case What::StretchSkeleton: lotLife_->stretchSkeleton(lot_, lotLife_->selected(), request.number); break;
    case What::LightingFile: changeLotLighting(request.file); break;
    }
}

void Game::changeLotLighting(const std::string& file) {
    lotContent_->lightingFile = file.empty() ? std::nullopt : std::optional(file);
    if (!file.empty() && assets_.get()->lightingFor(file).get() == &assets_.get()->lighting()) {
        ts2::diag::info(std::format("setLotLightingFile: {} isn't in the Lights folder", file));
    }
    if (lotDaylight_) {
        lotDaylight_->lotChanged(*assets_.get(), lot_, *lotContent_);
    }
}

void Game::demolishAll(const std::function<bool(std::uint32_t style)>& wanted) {
    startWallManager();
    std::vector<ts2::content::WallSegment> walls;
    for (const auto& wall : wallManager_->allWalls()) {
        if (wanted(wall.style)) {
            walls.push_back(wall.segment);
        }
    }
    planDemolish(walls, true);
    if (!keepDemolished()) {
        planDemolish({}, true);
    }
}

void Game::smashAllAwnings() {
    auto* grid = awningGrid();
    if (grid == nullptr) {
        return;
    }
    auto edit = awningEdit(*grid);
    const std::array<std::int32_t, 2> size{static_cast<std::int32_t>(grid->width), static_cast<std::int32_t>(grid->height)};
    for (std::int32_t level = 0; level < static_cast<std::int32_t>(grid->levels); ++level) {
        edit.take({0, 0}, size, level);
    }
    if (edit.changes().empty() || !edit.fit()) {
        edit.revert();
        return;
    }
    // They give no money back. The original can't undo this either, but a step missing from the undo
    // history would make its other awning steps wrong.
    AwningsBuilt built{edit.changes(), {}};
    startWallManager();
    wallsChanged();
    keepAwnings(std::move(built), 0);
}

void Game::smashAllOfType(std::uint32_t objectType) {
    std::vector<std::uint32_t> objects;
    lotLife_->simulation().world().nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const ts2::sim::SimObject& o) {
        const auto lead = lotLife_->handLead(static_cast<std::uint32_t>(o.id));
        if (!o.removed && o.tile && o.definition.field(ts2::objd::field::kType) == objectType && std::ranges::find(objects, lead) == objects.end()) {
            objects.push_back(lead);
        }
        return false;
    });
    // This can run the objects' check trees, so not while walking the world's objects.
    std::erase_if(objects, [&](std::uint32_t lead) { return lotLife_->simInSlots(lead) || lotLife_->deleteRefusal(lead) != 0; });
    if (const auto sold = buyHand_.smashAll(*lotLife_, objects)) {
        recutPending_ = true;
        if (audio_) {
            (void)audio_->playUi("ui_object_sell");
        }
        moneyText_.show(screen_, -*sold, lotMouseUi_[0], lotMouseUi_[1]);
    }
}

void Game::slopeAllRoofs(float degrees) {
    startWallManager();
    stopFloorTool();
    RoofChange change;
    change.before = lotContent_->roofs;
    for (auto& roof : lotContent_->roofs) {
        if (!keepsItsSlope(roof.type)) {
            roof.slope = ts2::scene::slopeForAngle(roof.type, degrees);
        }
    }
    change.after = lotContent_->roofs;
    if (change.before != change.after) {
        keepRoofChange(std::move(change), 0);
    }
}

void Game::slopeRoofAtMouse() {
    constexpr std::uint32_t kMansard = 6;
    if (!pickedRoofDegrees_ || !lotContent_) {
        return;
    }
    auto& lot = *lotContent_;
    const ts2::scene::RoofHeights roofs(lot, assets_.get()->pagodaTuning());
    std::array<float, 3> point{};
    const auto* picked = roofAtMouse(roofs, point);
    const auto roof = picked != nullptr ? std::ranges::find(lot.roofs, picked->id, &ts2::roofs::Roof::id) : lot.roofs.end();
    if (roof == lot.roofs.end() || roof->type == kMansard || keepsItsSlope(roof->type)) {
        return;
    }
    startWallManager();
    stopFloorTool();
    RoofChange change;
    change.before = lot.roofs;
    roof->slope = ts2::scene::slopeForAngle(roof->type, *pickedRoofDegrees_);
    change.after = lot.roofs;
    keepRoofChange(std::move(change), 0);
}

} // namespace app
