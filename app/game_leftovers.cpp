#include "game.hpp"
#include "lot_life.hpp"

#include "diag/log.hpp"
#include "ui/edge_upscale.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace app {

void Game::updateLeftovers() {
    constexpr std::uint32_t kPictureSide = 44;
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.leftoversAsked();
    if (asked == nullptr) {
        closeLeftovers();
        return;
    }
    if (leftovers_.isOpen()) {
        bool drew = false;
        leftovers_.updatePictures(screen_, [&](std::size_t dish) -> const ts2::tga::Pixels* {
            if (dish >= std::min(asked->dishes.size(), leftoverPictures_.size())) {
                return nullptr;
            }
            const auto& [guid, number, archive] = asked->dishes[dish];
            auto& shown = leftoverPictures_[dish];
            // One a frame, so the window opens without a hitch.
            if (!shown.tried && !drew) {
                drew = shown.tried = true;
                shown.picture = storedPicture(guid, archive, asked->contestant, kPictureSide);
            }
            if (shown.picture) {
                return &*shown.picture;
            }
            return shown.tried ? lotUi_.objectPicture(*lotLife_, guid, kPictureSide) : nullptr;
        });
        return;
    }
    if (dialogOpen()) {
        return;
    }
    leftoverPictures_.assign(asked->dishes.size(), {});
    if (leftovers_.open(screen_, uiWidth_, uiHeight_, asked->dishes.size(), asked->contestant != 0)) {
        endCameraDrag();
        pausedBeforeLeftovers_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("leftovers: the window's UI script is missing, no food is taken");
        world.answerLeftovers(std::nullopt);
    }
}

// An object whose type has a picture of its own shows that, and any other is drawn as it was put away,
// a dish with what is on it.
std::optional<ts2::tga::Pixels> Game::storedPicture(std::uint32_t guid, std::uint32_t archive, std::int16_t owner, std::uint32_t side) {
    auto image = lotUi_.ownImage(*lotLife_, guid);
    if (!image) {
        image = drawPicture(lotLife_->addStoredPicture(lot_, archive, owner));
    }
    return image ? std::optional(ts2::ui::fitForWindow(*image, side, side, screen_.uiSize())) : std::nullopt;
}

void Game::leftoversClicked(int window) {
    const auto answer = leftovers_.clicked(screen_, window);
    if (!answer) {
        return;
    }
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.leftoversAsked();
    std::int16_t number = 0;
    if (asked != nullptr && answer->dish && *answer->dish < asked->dishes.size()) {
        number = asked->dishes[*answer->dish].number;
    }
    world.answerLeftovers(answer->accepted ? std::optional(number) : std::nullopt);
    closeLeftovers();
}

void Game::closeLeftovers() {
    if (lotLife_ && pausedBeforeLeftovers_) {
        lotLife_->setPaused(*pausedBeforeLeftovers_);
    }
    pausedBeforeLeftovers_.reset();
    leftovers_.close(screen_);
}

} // namespace app
