#include "game.hpp"
#include "lot_life.hpp"

#include "diag/log.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace app {

void Game::updateGift() {
    constexpr std::uint32_t kPictureSide = 60;
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.giftAsked();
    if (asked == nullptr) {
        closeGift();
        return;
    }
    if (gift_.isOpen()) {
        gift_.tick(screen_);
        bool drew = false;
        gift_.updatePictures(screen_, lotUi_.adoptionPicture(*lotLife_, asked->receiver), [&](std::size_t i) -> const ts2::tga::Pixels* {
            if (i >= std::min(asked->gifts.size(), giftPictures_.size())) {
                return nullptr;
            }
            const auto& [guid, number, archive] = asked->gifts[i];
            auto& shown = giftPictures_[i];
            // One a frame, so the window opens without a hitch.
            if (!shown.tried && !drew) {
                drew = shown.tried = true;
                shown.picture = storedPicture(guid, archive, asked->giver, kPictureSide);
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
    giftPictures_.assign(asked->gifts.size(), {});
    if (gift_.open(screen_, uiWidth_, uiHeight_, asked->gifts.size())) {
        endCameraDrag();
        pausedBeforeGift_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("gift: the window's UI script is missing, nothing is given");
        world.answerGift(std::nullopt);
    }
}

bool Game::giftEvent(const ts2::platform::Event& e, int x, int y) {
    cursors_.show(Cursors::kArrow);
    if (gift_.mouseEvent(screen_, e, x, y)) {
        return true;
    }
    const auto clicked = clickAt(x, y);
    const auto answer = clicked ? gift_.clicked(screen_, *clicked) : std::nullopt;
    if (!answer) {
        return true;
    }
    auto& world = lotLife_->simulation().world();
    std::optional<std::vector<std::int16_t>> numbers;
    if (const auto* asked = world.giftAsked(); asked != nullptr && answer->accepted) {
        numbers.emplace();
        for (const std::size_t i : answer->gifts) {
            if (i < asked->gifts.size()) {
                numbers->push_back(asked->gifts[i].number);
            }
        }
    }
    world.answerGift(std::move(numbers));
    closeGift();
    return true;
}

void Game::closeGift() {
    if (lotLife_ && pausedBeforeGift_) {
        lotLife_->setPaused(*pausedBeforeGift_);
    }
    pausedBeforeGift_.reset();
    gift_.close(screen_);
}

} // namespace app
