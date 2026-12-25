#include "game.hpp"
#include "lot_life.hpp"

#include "diag/log.hpp"

#include <optional>
#include <utility>

namespace app {

void Game::updateNaming() {
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.namingAsked();
    if (asked == nullptr) {
        closeNaming();
        return;
    }
    if (naming_.isOpen()) {
        naming_.tick(screen_, ts2::platform::ticksNs() / 1'000'000);
        if (asked->product && lotUi_.takeColoursDrawn()) {
            naming_.showPictures(lotUi_.productPictures(*lotLife_));
        }
        return;
    }
    if (dialogOpen()) {
        return;
    }
    std::optional<NamingDialog::Colours> colours;
    if (asked->product) {
        const auto object = static_cast<std::uint32_t>(asked->object);
        const auto* product = world.find(asked->object);
        colours.emplace(NamingDialog::Colours{lotUi_.productColours(*lotLife_, object), product != nullptr && !product->recolours.empty()});
        lotLife_->designKeep(object);
    }
    if (naming_.open(screen_, uiWidth_, uiHeight_, asked->title, {asked->name, asked->description}, colours)) {
        endCameraDrag();
        pausedBeforeNaming_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("naming: the window's UI script is missing, the object keeps its name");
        world.answerNaming(std::nullopt);
    }
}

bool Game::namingEvent(const ts2::platform::Event& e, int x, int y) {
    cursors_.show(Cursors::kArrow);
    if (naming_.event(screen_, e, x, y)) {
        return true;
    }
    std::optional<NamingDialog::Texts> answer;
    if (const auto clicked = clickAt(x, y); clicked && naming_.clicked(screen_, *clicked, answer)) {
        using Texts = ts2::sim::World::NamingAnswer;
        auto& world = lotLife_->simulation().world();
        if (const auto* asked = world.namingAsked(); asked != nullptr && asked->product && !answer) {
            lotLife_->designRestore();
        }
        world.answerNaming(answer ? std::optional(Texts{std::move(answer->name), std::move(answer->description)}) : std::nullopt);
        closeNaming();
    } else if (naming_.takePicked()) {
        // A colour shows on the product at once.
        if (const auto* asked = lotLife_->simulation().world().namingAsked()) {
            lotLife_->designRestore();
            lotLife_->handRecolour(static_cast<std::uint32_t>(asked->object), lotUi_.designedColours(naming_.chosen()));
        }
    }
    return true;
}

bool Game::namingKeys(const ts2::platform::Event& e) {
    using Type = ts2::platform::Event::Type;
    if (!naming_.isOpen() || quitBox_.isOpen() || (e.type != Type::Text && e.type != Type::KeyDown)) {
        return false;
    }
    const auto [x, y] = mouseOnUi();
    return naming_.event(screen_, e, x, y);
}

void Game::closeNaming() {
    if (!naming_.isOpen()) {
        return;
    }
    if (lotLife_ && pausedBeforeNaming_) {
        lotLife_->setPaused(*pausedBeforeNaming_);
    }
    pausedBeforeNaming_.reset();
    naming_.close(screen_);
}

} // namespace app
