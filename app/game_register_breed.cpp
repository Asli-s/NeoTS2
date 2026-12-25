#include "game.hpp"
#include "lot_life.hpp"

#include "diag/log.hpp"
#include "sim/made_person.hpp"

namespace app {

// "Register a Breed" (Dialog type 0x3D). Pauses the game.
void Game::updateBreed() {
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.breedAsked();
    if (asked == nullptr) {
        closeBreed();
        return;
    }
    if (breedDialog_.isOpen()) {
        breedDialog_.tick(screen_, ts2::platform::ticksNs() / 1'000'000);
        return;
    }
    if (dialogOpen()) {
        return;
    }
    if (breedDialog_.open(screen_, uiWidth_, uiHeight_, asked->price)) {
        endCameraDrag();
        pausedBeforeBreed_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("breeds: the window's UI script is missing, no breed is registered");
        world.answerBreed(false);
    }
}

bool Game::breedEvent(const ts2::platform::Event& e, int x, int y) {
    using Click = RegisterBreedDialog::Click;
    constexpr std::uint32_t kFamilyText = 0x7F549C7F, kBadName = 0x8C << 16 | 0x24, kUiText = 0x7FA7DC7C, kOkText = 0x008E0001;  // string id, leakcheck: ok
    constexpr std::uint32_t kOkButton = 2;
    cursors_.show(Cursors::kArrow);
    if (hoodMessage_.isOpen()) {
        if (const auto clicked = clickAt(x, y); clicked && hoodMessage_.clicked(screen_, *clicked)) {
            hoodMessage_.close(screen_);
        }
        return true;
    }
    if (breedDialog_.event(screen_, e, x, y)) {
        return true;
    }
    const auto clicked = clickAt(x, y);
    const Click click = clicked ? breedDialog_.clicked(screen_, *clicked) : Click::None;
    if (click == Click::None) {
        return true;
    }
    auto& world = lotLife_->simulation().world();
    if (click == Click::Ok) {
        const std::string name = breedDialog_.name();
        if (ts2::sim::hasForbiddenLetter(name)) {
            hoodMessage_.open(screen_, uiWidth_, uiHeight_, {}, data_.text(kFamilyText, kBadName), {{kOkButton, data_.text(kUiText, kOkText)}}, nullptr);
            return true;
        }
        // The window stays open when the breed's file can't be written.
        const auto* asked = world.breedAsked();
        if (asked != nullptr && !lotLife_->registerBreed(asked->pet, name)) {
            return true;
        }
    }
    world.answerBreed(click == Click::Ok);
    closeBreed();
    return true;
}

bool Game::breedKeys(const ts2::platform::Event& e) {
    using Type = ts2::platform::Event::Type;
    if (!breedDialog_.isOpen() || quitBox_.isOpen() || hoodMessage_.isOpen() || (e.type != Type::Text && e.type != Type::KeyDown)) {
        return false;
    }
    const auto [x, y] = mouseOnUi();
    return breedDialog_.event(screen_, e, x, y);
}

void Game::closeBreed() {
    if (!breedDialog_.isOpen()) {
        return;
    }
    if (lotLife_ && pausedBeforeBreed_) {
        lotLife_->setPaused(*pausedBeforeBreed_);
    }
    pausedBeforeBreed_.reset();
    breedDialog_.close(screen_);
}

} // namespace app
