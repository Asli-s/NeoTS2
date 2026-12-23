#include "game.hpp"
#include "lot_life.hpp"

#include "diag/log.hpp"

#include <optional>

namespace app {

void Game::updatePrice() {
    auto& world = lotLife_->simulation().world();
    using Kind = ts2::sim::World::PriceRequest::Kind;
    using Dialog = PriceDialog;
    const auto* asked = world.priceAsked();
    if (asked == nullptr) {
        closePrice();
        return;
    }
    constexpr std::uint32_t kPictureSide = 96;
    const auto* object = world.find(asked->object);
    const ts2::tga::Pixels* picture = object == nullptr ? nullptr
        : object->isPerson()                            ? lotUi_.portrait(object->id)
                                                        : lotUi_.objectPicture(*lotLife_, object->definition.guid(), kPictureSide);
    if (price_.isOpen()) {
        price_.setPicture(screen_, picture);
        price_.tick(screen_, ts2::platform::ticksNs() / 1'000'000);
        return;
    }
    const Dialog::Inputs in{asked->kind == Kind::Price ? Dialog::Kind::Price
                            : asked->kind == Kind::Wage ? Dialog::Kind::Wage
                                                        : Dialog::Kind::Markup,
                            asked->price, asked->base, asked->factors, asked->level, picture};
    if (price_.open(screen_, uiWidth_, uiHeight_, in)) {
        endCameraDrag();
        pausedBeforePrice_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("price: the window's UI script is missing, the price stays as it is");
        world.answerPrice(std::nullopt);
    }
}

bool Game::priceEvent(const ts2::platform::Event& e, int x, int y) {
    cursors_.show(Cursors::kArrow);
    if (price_.event(screen_, e, x, y)) {
        return true;
    }
    std::optional<PriceDialog::Answer> answer;
    if (const auto clicked = clickAt(x, y); clicked && price_.clicked(screen_, *clicked, answer)) {
        using Answer = ts2::sim::World::PriceAnswer;
        lotLife_->simulation().world().answerPrice(answer ? std::optional(Answer{answer->level, answer->price}) : std::nullopt);
        closePrice();
    }
    return true;
}

// The keys go to the price box while it is typed in.
bool Game::priceKeys(const ts2::platform::Event& e) {
    using Type = ts2::platform::Event::Type;
    if (!price_.isOpen() || quitBox_.isOpen() || (e.type != Type::Text && e.type != Type::KeyDown)) {
        return false;
    }
    const auto [x, y] = mouseOnUi();
    return price_.event(screen_, e, x, y);
}

void Game::closePrice() {
    if (lotLife_ && pausedBeforePrice_) {
        lotLife_->setPaused(*pausedBeforePrice_);
    }
    pausedBeforePrice_.reset();
    price_.close(screen_);
}

} // namespace app
