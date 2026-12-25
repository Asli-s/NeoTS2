#include "game.hpp"
#include "lot_life.hpp"

#include "diag/log.hpp"

namespace app {

// The sewing machine's "Custom Clothing" (Dialog type 0x4E). Pauses the game.
void Game::updateCustomClothing() {
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.customClothingAsked();
    if (asked == nullptr) {
        closeCustomClothing();
        return;
    }
    if (customClothing_.isOpen() || dialogOpen()) {
        return;
    }
    if (customClothing_.open(screen_, uiWidth_, uiHeight_, asked->age, asked->gender)) {
        endCameraDrag();
        pausedBeforeCustomClothing_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("custom clothing: the window's UI script is missing, nothing is sewn");
        world.answerCustomClothing(std::nullopt);
    }
}

bool Game::customClothingEvent(int x, int y) {
    using Click = CustomClothingDialog::Click;
    cursors_.show(Cursors::kArrow);
    const auto clicked = clickAt(x, y);
    const Click click = clicked ? customClothing_.clicked(screen_, *clicked) : Click::None;
    if (click == Click::None) {
        return true;
    }
    std::optional<ts2::scenegraph::Link> outfit;
    if (click == Click::Ok) {
        // The window stays open when the outfit can't be stored.
        outfit = lotLife_->sewClothes(customClothing_.clothes());
        if (!outfit) {
            return true;
        }
    }
    lotLife_->simulation().world().answerCustomClothing(outfit);
    closeCustomClothing();
    return true;
}

void Game::closeCustomClothing() {
    if (!customClothing_.isOpen()) {
        return;
    }
    if (lotLife_ && pausedBeforeCustomClothing_) {
        lotLife_->setPaused(*pausedBeforeCustomClothing_);
    }
    pausedBeforeCustomClothing_.reset();
    customClothing_.close(screen_);
}

} // namespace app
