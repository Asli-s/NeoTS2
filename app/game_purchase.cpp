#include "game.hpp"
#include "lot_life.hpp"
#include "names.hpp"

#include "diag/log.hpp"

#include <optional>
#include <string>

namespace app {

void Game::updatePurchase() {
    auto& world = lotLife_->simulation().world();
    using Kind = ts2::sim::World::PurchaseRequest::Kind;
    using Dialog = PurchaseDialog;
    const auto* asked = world.purchaseAsked();
    if (asked == nullptr) {
        closePurchase();
        return;
    }
    if (purchase_.isOpen() || dialogOpen()) {
        return;
    }
    Dialog::Inputs in;
    in.kind = asked->kind == Kind::ShopFood ? Dialog::Kind::ShopFood
        : asked->kind == Kind::Resurrection ? Dialog::Kind::Resurrection
        : asked->kind == Kind::Matchmaking  ? Dialog::Kind::Matchmaking
                                            : Dialog::Kind::Groceries;
    in.amount = asked->amount;
    in.stockMost = asked->stockMost;
    in.funds = lotLife_->funds();
    if (asked->neighbor != 0) {
        const auto name = lotLife_->neighborName(asked->neighbor);
        in.name = name ? fullName(name->first, name->last) : std::string();
        in.portrait = lotUi_.phoneBookPicture(*lotLife_, asked->neighbor);
    }
    if (purchase_.open(screen_, uiWidth_, uiHeight_, in)) {
        endCameraDrag();
        pausedBeforePurchase_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("purchase: the window's UI script is missing, nothing is bought");
        world.answerPurchase(std::nullopt);
    }
}

bool Game::purchaseEvent(const ts2::platform::Event& e, int x, int y) {
    cursors_.show(Cursors::kArrow);
    if (purchase_.event(screen_, e, x, y)) {
        return true;
    }
    std::optional<std::int32_t> answer;
    if (const auto clicked = clickAt(x, y); clicked && purchase_.clicked(screen_, *clicked, answer)) {
        lotLife_->simulation().world().answerPurchase(answer);
        closePurchase();
    }
    return true;
}

void Game::closePurchase() {
    if (lotLife_ && pausedBeforePurchase_) {
        lotLife_->setPaused(*pausedBeforePurchase_);
    }
    pausedBeforePurchase_.reset();
    purchase_.close(screen_);
}

} // namespace app
