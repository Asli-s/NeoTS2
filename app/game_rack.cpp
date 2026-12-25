#include "game.hpp"
#include "lot_life.hpp"

#include "content/ui_text.hpp"
#include "diag/log.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace app {

void Game::updateRack() {
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.rackAsked();
    if (asked == nullptr) {
        closeRack();
        return;
    }
    if (rack_.isOpen()) {
        rack_.updatePictures(screen_, [&](std::size_t item, std::uint32_t side) {
            return item < asked->items.size() ? lotUi_.objectPicture(*lotLife_, asked->items[item].guid, side) : nullptr;
        });
        rack_.tick(screen_);
        return;
    }
    if (dialogOpen()) {
        return;
    }
    RackDialog::Goods goods;
    goods.showsPrices = asked->showsPrices;
    goods.several = asked->several;
    goods.shop = asked->shop;
    goods.funds = lotLife_->funds();
    goods.stock = asked->stock;
    goods.mostStock = asked->mostStock;
    for (const auto& item : asked->items) {
        goods.items.push_back({lotLife_->objectName(item.guid), ts2::content::moneyText(item.price), lotLife_->objectDescription(item.guid), item.price});
    }
    if (rack_.open(screen_, uiWidth_, uiHeight_, std::move(goods))) {
        endCameraDrag();
        pausedBeforeRack_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("rack: the window's UI script is missing, nothing is bought");
        world.answerRack(std::nullopt);
    }
}

bool Game::rackEvent(const ts2::platform::Event& e, int x, int y) {
    cursors_.show(Cursors::kArrow);
    if (rack_.mouseEvent(screen_, e, x, y)) {
        return true;
    }
    const auto clicked = clickAt(x, y);
    const auto answer = clicked ? rack_.clicked(screen_, *clicked) : std::nullopt;
    if (!answer) {
        return true;
    }
    auto& world = lotLife_->simulation().world();
    std::optional<std::vector<std::int16_t>> objects;
    if (const auto* asked = world.rackAsked(); asked != nullptr && answer->accepted) {
        objects.emplace();
        for (const std::size_t i : answer->picked) {
            if (i < asked->items.size()) {
                objects->push_back(asked->items[i].object);
            }
        }
    }
    world.answerRack(std::move(objects));
    closeRack();
    return true;
}

void Game::closeRack() {
    if (lotLife_ && pausedBeforeRack_) {
        lotLife_->setPaused(*pausedBeforeRack_);
    }
    pausedBeforeRack_.reset();
    rack_.close(screen_);
}

} // namespace app
