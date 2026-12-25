#include "game.hpp"
#include "lot_life.hpp"

#include "diag/log.hpp"

namespace app {

void Game::updateBusinessInfo() {
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.businessInfoAsked();
    if (asked == nullptr) {
        closeBusinessInfo();
        return;
    }
    if (lotUi_.businessWindowOpen()) {
        lotUi_.updateBusinessWindow(*lotLife_, asked->lot);
        return;
    }
    if (dialogOpen()) {
        return;
    }
    if (lotUi_.openBusinessWindow()) {
        endCameraDrag();
        pausedBeforeBusinessInfo_ = lotLife_->paused();
        lotLife_->setPaused(true);
        lotUi_.updateBusinessWindow(*lotLife_, asked->lot);
    } else {
        ts2::diag::warnOnce("business info: the window's UI script is missing");
        world.answerBusinessInfo(true);
    }
}

bool Game::businessInfoEvent(int x, int y) {
    cursors_.show(Cursors::kArrow);
    lotUi_.businessWindowMouseAt(x, y);
    if (const auto clicked = clickAt(x, y); clicked && lotUi_.businessWindowClicked(*clicked)) {
        lotLife_->simulation().world().answerBusinessInfo(true);
        closeBusinessInfo();
    }
    return true;
}

void Game::closeBusinessInfo() {
    if (!lotUi_.businessWindowOpen()) {
        return;
    }
    if (lotLife_ && pausedBeforeBusinessInfo_) {
        lotLife_->setPaused(*pausedBeforeBusinessInfo_);
    }
    pausedBeforeBusinessInfo_.reset();
    lotUi_.closeBusinessWindow();
}

} // namespace app
