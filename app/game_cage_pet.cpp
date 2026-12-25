#include "game.hpp"
#include "lot_life.hpp"

#include "diag/log.hpp"
#include "sim/made_person.hpp"

namespace app {

// "Choose a Pet" (Dialog type 0x3E). Pauses the game.
void Game::updateCagePet() {
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.cagePetAsked();
    if (asked == nullptr) {
        closeCagePet();
        return;
    }
    if (cagePetDialog_.isOpen()) {
        cagePetDialog_.tick(screen_, ts2::platform::ticksNs() / 1'000'000);
        if (lotUi_.takeColoursDrawn()) {
            if (const auto strips = lotUi_.productPictures(*lotLife_, CagePetDialog::kPictureSide); !strips.empty()) {
                cagePetDialog_.showPictures(screen_, strips.front());
            }
        }
        return;
    }
    if (dialogOpen()) {
        return;
    }
    auto strips = lotUi_.productColours(*lotLife_, static_cast<std::uint32_t>(asked->pet), CagePetDialog::kPictureSide);
    if (cagePetDialog_.open(screen_, uiWidth_, uiHeight_, strips.empty() ? SwatchStrip::Choices{} : std::move(strips.front()))) {
        endCameraDrag();
        pausedBeforeCagePet_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("cages: the window's UI script is missing, the pet keeps its look and name");
        world.answerCagePet(std::string());
    }
}

bool Game::cagePetEvent(const ts2::platform::Event& e, int x, int y) {
    using Click = CagePetDialog::Click;
    constexpr std::uint32_t kFamilyText = 0x7F549C7F, kBadName = 0x8C << 16 | 0x24, kUiText = 0x7FA7DC7C, kOkText = 0x008E0001;  // string id, leakcheck: ok
    constexpr std::uint32_t kOkButton = 2;
    cursors_.show(Cursors::kArrow);
    if (hoodMessage_.isOpen()) {
        if (const auto clicked = clickAt(x, y); clicked && hoodMessage_.clicked(screen_, *clicked)) {
            hoodMessage_.close(screen_);
        }
        return true;
    }
    if (cagePetDialog_.event(screen_, e, x, y)) {
        return true;
    }
    const auto clicked = clickAt(x, y);
    const Click click = clicked ? cagePetDialog_.clicked(screen_, *clicked) : Click::None;
    if (click == Click::None) {
        return true;
    }
    auto& world = lotLife_->simulation().world();
    if (click == Click::Ok) {
        const std::string name = cagePetDialog_.name();
        if (ts2::sim::hasForbiddenLetter(name)) {
            hoodMessage_.open(screen_, uiWidth_, uiHeight_, {}, data_.text(kFamilyText, kBadName), {{kOkButton, data_.text(kUiText, kOkText)}}, nullptr);
            return true;
        }
        if (const auto* asked = world.cagePetAsked()) {
            lotLife_->handRecolour(static_cast<std::uint32_t>(asked->pet), lotUi_.designedColours(std::vector{cagePetDialog_.chosen()}));
        }
        world.answerCagePet(name);
    } else {
        world.answerCagePet(std::nullopt);
    }
    closeCagePet();
    return true;
}

bool Game::cagePetKeys(const ts2::platform::Event& e) {
    using Type = ts2::platform::Event::Type;
    if (!cagePetDialog_.isOpen() || quitBox_.isOpen() || hoodMessage_.isOpen() || (e.type != Type::Text && e.type != Type::KeyDown)) {
        return false;
    }
    const auto [x, y] = mouseOnUi();
    return cagePetDialog_.event(screen_, e, x, y);
}

void Game::closeCagePet() {
    if (!cagePetDialog_.isOpen()) {
        return;
    }
    if (lotLife_ && pausedBeforeCagePet_) {
        lotLife_->setPaused(*pausedBeforeCagePet_);
    }
    pausedBeforeCagePet_.reset();
    cagePetDialog_.close(screen_);
}

} // namespace app
