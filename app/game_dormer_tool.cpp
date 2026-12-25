#include "game.hpp"

#include "placement_errors.hpp"

#include "content/storeys.hpp"
#include "content/terrain_edit.hpp"
#include "platform/platform.hpp"
#include "scene/lot_scene.hpp"
#include "scene/roof_plan.hpp"

#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// The dormers of Build mode's roofs: four walls with a roof on them in a set size, placed with one click.

namespace app {

namespace {

constexpr std::uint32_t kDormerWalls = 1;  // the wall style (walls.txt) of a dormer's sides
constexpr int kDormerTurns = 4;
// Placement errors (UI text table 0x89, see placement_errors.cpp).
constexpr int kTooHigh = 0x06, kWallInTheWay = 0x08, kCantAfford = 0x16;

} // namespace

void Game::updateDormer(const app::LotUi::RoofChoice& choice) {
    if (roofMarker_) {
        roofMarker_->stop(true);
        roofMarker_.reset();
        roofMarkerName_.clear();
    }
    // A drag with the button held turns the dormer once, by the side it goes to, and places nothing.
    constexpr float kTurnDrag = 16;
    if (roofStart_ && roofMouse_ && !dormerTurned_) {
        const float dx = (*roofMouse_)[0] - dormerPress_[0], dy = (*roofMouse_)[1] - dormerPress_[1];
        if (std::abs(dx) + std::abs(dy) > kTurnDrag) {
            dormerTurned_ = true;
            turnDormer(dx > 0 || (dx == 0 && dy < 0) ? 1 : -1);
            cursors_.show(app::Cursors::kSimsRotate);
        }
    }
    const DormerShown wanted{*roofCorner_, dormerTurn_, choice.style};
    if (dormerShown_ == wanted) {
        return;
    }
    dormerShown_ = wanted;
    startRoofBuilder();
    if (const int mesh = roofBuilder_->model(choice.previewModel, {}); mesh >= 0) {
        // The model stands half its width along from the corner.
        constexpr float kQuarterTurn = 1.57079632679f;
        const float half = static_cast<float>(ts2::scene::dormerWidth(choice.style)) / 2;
        const bool alongX = dormerTurn_ % 2 == 0;
        const float x = static_cast<float>(roofCorner_->y), y = static_cast<float>(roofCorner_->x);
        const int level = ts2::content::gridIndex(*lotContent_, roofCorner_->level);
        const float z = ts2::scene::Heights(*lotContent_).corner(level, x, y);
        roofBuilder_->place(mesh, choice.previewModel,
                            ts2::scene::Transform::at(x + (alongX ? half : 0), y + (alongX ? 0 : half), z,
                                                      kQuarterTurn * static_cast<float>((dormerTurn_ + kDormerTurns - 1) % kDormerTurns)),
                            ts2::scene::Part::Roof, level);
    }
    roofPreviewShown_ = true;
    uploadParts(app::putRebuiltRoofs(lot_, roofBuilder_->scene(), roofBuilder_->imageKeys(), sharedImages_, true));
    renderer_.show(lotShown());
}

void Game::hideDormer() {
    if (dormerShown_) {
        dormerShown_.reset();
        showRoofPreview(std::nullopt);
    }
}

bool Game::dormerPicked() const {
    const auto choice = lotUi_.mode() == app::LotUi::Mode::Build && buyTool_ == app::LotUi::Tool::Roof ? lotUi_.roofChoice() : std::nullopt;
    return choice && ts2::scene::dormerWidth(choice->style) > 0;
}

void Game::turnDormer(int quarters) { dormerTurn_ = (dormerTurn_ + quarters + kDormerTurns) % kDormerTurns; }

void Game::dormerButton(bool down, const app::LotUi::RoofChoice& choice) {
    if (down) {
        roofStart_ = roofCorner_;
        dormerPress_ = roofMouse_.value_or(std::array<float, 2>{});
        dormerTurned_ = false;
        return;
    }
    if (!roofStart_) {
        return;
    }
    const PlatformCorner corner = *roofStart_;
    roofStart_.reset();
    if (dormerTurned_) {
        cursors_.show(app::Cursors::kArrow);
        return;
    }
    if (roofTipShown_) {
        hideWorldTip();
    }
    placeDormer(corner, choice);
    // The reason for a refusal stays up.
    roofTipShown_ = false;
}

void Game::placeDormer(const PlatformCorner& corner, const app::LotUi::RoofChoice& choice) {
    auto& lot = *lotContent_;
    if (corner.level > ts2::content::kHighestOpenedLevel) {
        showRoofError(kTooHigh, roofScenePoint(corner));
        return;
    }
    // Roofs and walls are kept in the wall graph's axes, the tool's y and x.
    auto roof = ts2::scene::dormerRoof(choice.style, corner.y, corner.x, corner.level, dormerTurn_);
    if (!roof) {
        return;
    }
    roof->slope = choice.slope.value_or(ts2::scene::kNewRoofSlope);
    roof->pattern = roofPattern_;
    const auto sides = ts2::scene::dormerSides(*roof);
    const auto& scripts = assets_.get()->buildScripts();
    ts2::content::TerrainChanges unused;
    const auto edit = roofTerrain(unused);
    const auto rules = wallRules(*assets_.get(), scripts, kDormerWalls);
    for (const auto& side : sides) {
        const auto refuse = [&](int code, float x, float y) { showRoofError(code, lotLife_->scenePointAt(y, x, side.level + 1, lot_)); };
        if (!wallManager_->wallsAt(side.ax, side.ay, side.level).empty()) {
            return refuse(kWallInTheWay, side.ax, side.ay);
        }
        if (!wallManager_->wallsAt(side.bx, side.by, side.level).empty()) {
            return refuse(kWallInTheWay, side.bx, side.by);
        }
        std::vector<ts2::content::TerrainRefusal> reasons;
        if (!edit.checkWall(side, rules, reasons)) {
            return refuse(reasons.empty() ? 0 : reasons.front().code, side.ax, side.ay);
        }
    }
    const auto area = static_cast<std::int32_t>((roof->x1 - roof->x0) * (roof->y1 - roof->y0));
    const std::int32_t cost = buildFree() ? 0 : area * choice.price + static_cast<std::int32_t>(sides.size()) * lotUi_.wallStylePrice(kDormerWalls);
    // BUGFIX: the original places a dormer the household can't pay for, unlike every other roof.
    if (!lotLife_->canPay(cost)) {
        showRoofError(kCantAfford, roofScenePoint(corner));
        return;
    }
    openStoreyForRoof(roof->level0);
    RoofChange change;
    const auto style = scripts.wallStyles.find(kDormerWalls);
    const std::string pattern = style != scripts.wallStyles.end() ? style->second.defaultPattern : std::string();
    for (const auto& side : sides) {
        if (wallManager_->add(kDormerWalls, pattern, pattern, side)) {
            change.walls.push_back({{side, kDormerWalls, pattern, pattern}, true});
        }
    }
    // The roof stands on the walls the lot keeps.
    wallManager_->save();
    ts2::content::refreshRoomWalls(lot);
    buildRoof(*roof, cost, std::move(change));
}

} // namespace app
