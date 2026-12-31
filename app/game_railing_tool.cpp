#include "game.hpp"

#include "platform/platform.hpp"
#include "sim/stair_railing.hpp"

#include <format>
#include <utility>

// Build mode's stair railing tool. A click adds a railing on the mouse's side of the stairs, Ctrl takes it out.

namespace app {

void Game::updateRailingTool(const std::optional<std::array<float, 3>>& ray) {
    if (!lotLife_ || !lotContent_ || buyTool_ != LotUi::Tool::Railing || lotUi_.mode() != LotUi::Mode::Build) {
        stopRailingTool();
        return;
    }
    railingRay_ = ray;
    const bool ctrl = ts2::platform::ctrlHeld(), alt = ts2::platform::altHeld();
    const int keys = (ctrl ? 1 : 0) | (alt ? 2 : 0) | (ts2::platform::keyHeld(ts2::platform::Key::Shift) ? 4 : 0);
    if (std::exchange(railingKeys_, keys) != keys) {
        dropRailingPlan();
    }
    if (!alt) {
        railingRemoves_ = ctrl;
    }
    if (!ray || freeCam_) {
        dropRailingPlan();
    } else if (std::exchange(railingDue_, false)) {
        planRailings();
    }
    if (railingPlan_.empty()) {
        railingLabels_.hide(screen_);
        return;
    }
    const std::int32_t cost = railingPlanCost();
    railingLabels_.show(screen_, cost, !lotLife_->canPay(cost), std::string(), lotMouseUi_[0], lotMouseUi_[1]);
}

void Game::planRailings() {
    if (!railingRay_ || freeCam_) {
        return;
    }
    const auto& eye = orbit_.camera().eye;
    const auto& ray = *railingRay_;
    const auto hit = lotPicker_.pick(lot_, lotVisible_, eye, ray, &lotPose_);
    std::optional<LotLife::RailingTarget> target;
    if (hit && hit->object != 0) {
        target = lotLife_->railingTarget(hit->object, lotLife_->routePoint({eye[0] + ray[0] * hit->distance, eye[1] + ray[1] * hit->distance,
                                                                            eye[2] + ray[2] * hit->distance}));
    }
    if (!target) {
        dropRailingPlan();
        return;
    }
    const std::string key = std::format("{} {} {}", target->pieces.front(), target->side, railingRemoves_);
    if (key == railingPlanKey_) {
        return;
    }
    dropRailingPlan();
    railingPlanKey_ = key;
    auto& sim = lotLife_->simulation();
    for (const std::uint32_t piece : target->pieces) {
        const auto id = static_cast<std::int16_t>(piece);
        const auto type = sim.modelType(id);
        if (!type) {
            continue;
        }
        const std::int16_t before = ts2::sim::startingRailings(*type, target->typeTen);
        const std::int16_t after = railingRemoves_ ? ts2::sim::withoutRailing(before, target->side) : ts2::sim::withRailing(before, target->side);
        if (after != before) {
            sim.setModelType(id, after);
            railingPlan_.push_back({id, before, after});
        }
    }
}

std::int32_t Game::railingPlanCost() const {
    const std::int32_t each = lotLife_->simulation().stairRailingPrice();
    const auto pieces = static_cast<std::int32_t>(railingPlan_.size());
    return railingRemoves_ ? -each * pieces : each * pieces;
}

void Game::dropRailingPlan() {
    if (lotLife_) {
        for (const auto& change : railingPlan_) {
            lotLife_->simulation().setModelType(change.piece, change.before);
        }
    }
    railingPlan_.clear();
    railingPlanKey_.clear();
}

void Game::railingButton(bool down) {
    railingHeld_ = down;
    if (!lotLife_ || !lotContent_) {
        return;
    }
    if (down) {
        planRailings();
        return;
    }
    if (railingPlan_.empty()) {
        return;
    }
    const std::int32_t cost = railingPlanCost();
    railingLabels_.hide(screen_);
    if (!lotLife_->canPay(cost)) {
        dropRailingPlan();
        if (audio_) {
            (void)audio_->playUi("ui_error");
        }
        return;
    }
    const std::int32_t charged = buildFree() ? 0 : cost;
    railingsDone_.push_back(std::exchange(railingPlan_, {}));
    railingPlanKey_.clear();
    buyHand_.recordRailings(static_cast<std::uint32_t>(railingsDone_.size() - 1), charged);
    lotLife_->handPay(charged);
    if (audio_) {
        (void)audio_->playUi("ui_build_rail_plop");
    }
    if (charged != 0) {
        moneyText_.show(screen_, charged, lotMouseUi_[0], lotMouseUi_[1]);
        if (audio_) {
            (void)audio_->playUi(charged > 0 ? "ui_object_buy" : "ui_object_sell");
        }
    }
}

void Game::stopRailingTool() {
    dropRailingPlan();
    railingRay_.reset();
    railingHeld_ = false;
    railingDue_ = false;
    railingLabels_.hide(screen_);
}

void Game::toggleRailings(std::uint32_t id, bool in) {
    if (!lotLife_ || id >= railingsDone_.size()) {
        return;
    }
    dropRailingPlan();
    for (const auto& change : railingsDone_[id]) {
        lotLife_->simulation().setModelType(change.piece, in ? change.after : change.before);
    }
}

} // namespace app
