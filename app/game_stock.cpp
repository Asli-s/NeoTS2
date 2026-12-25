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

void Game::updateStock() {
    constexpr std::uint32_t kPictureSide = 44;
    auto& world = lotLife_->simulation().world();
    using Kind = ts2::sim::World::StockRequest::Kind;
    const auto* asked = world.stockAsked();
    if (asked == nullptr) {
        closeStock();
        return;
    }
    if (stock_.isOpen()) {
        stock_.tick(screen_);
        bool drew = false;
        const auto* sim = world.find(asked->asker);
        const std::int16_t owner = sim != nullptr ? world.neighborIdOf(*sim) : std::int16_t{0};
        stock_.updatePictures(screen_, [&](std::size_t i) -> const ts2::tga::Pixels* {
            if (i >= std::min(asked->goods.size(), stockPictures_.size())) {
                return nullptr;
            }
            const auto& [guid, number, archive] = asked->goods[i];
            auto& shown = stockPictures_[i];
            // One a frame, so the window opens without a hitch.
            if (!shown.tried && !drew) {
                drew = shown.tried = true;
                shown.picture = storedPicture(guid, archive, owner, kPictureSide);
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
    stockPictures_.assign(asked->goods.size(), {});
    const auto kind = asked->kind == Kind::Fridge ? StockDialog::Kind::Fridge
        : asked->kind == Kind::Juicer             ? StockDialog::Kind::Juicer
                                                  : StockDialog::Kind::TakeOut;
    const auto room = static_cast<std::size_t>(std::max(asked->most - asked->held, 0));
    if (stock_.open(screen_, uiWidth_, uiHeight_, kind, asked->goods.size(), room)) {
        endCameraDrag();
        pausedBeforeStock_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("stock: the window's UI script is missing, nothing is moved");
        world.answerStock(std::nullopt);
    }
}

bool Game::stockEvent(const ts2::platform::Event& e, int x, int y) {
    cursors_.show(Cursors::kArrow);
    if (stock_.mouseEvent(screen_, e, x, y)) {
        return true;
    }
    const auto clicked = clickAt(x, y);
    const auto answer = clicked ? stock_.clicked(screen_, *clicked) : std::nullopt;
    if (!answer) {
        return true;
    }
    auto& world = lotLife_->simulation().world();
    std::optional<std::vector<std::int16_t>> numbers;
    if (const auto* asked = world.stockAsked(); asked != nullptr && answer->accepted) {
        numbers.emplace();
        for (const std::size_t i : answer->moved) {
            if (i < asked->goods.size()) {
                numbers->push_back(asked->goods[i].number);
            }
        }
    }
    world.answerStock(std::move(numbers));
    closeStock();
    return true;
}

void Game::closeStock() {
    if (lotLife_ && pausedBeforeStock_) {
        lotLife_->setPaused(*pausedBeforeStock_);
    }
    pausedBeforeStock_.reset();
    stock_.close(screen_);
}

} // namespace app
