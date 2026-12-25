#include "game.hpp"
#include "lot_life.hpp"

#include "diag/log.hpp"

#include <cstdint>
#include <optional>
#include <utility>

namespace app {

void Game::updateNovel() {
    auto& world = lotLife_->simulation().world();
    if (world.novelAsked() == nullptr) {
        closeNovel();
        return;
    }
    if (novel_.isOpen() || dialogOpen()) {
        return;
    }
    const auto pictureOf = [this](std::uint32_t picture, std::uint32_t width, std::uint32_t height) {
        return lotLife_ ? lotUi_.objectPicture(*lotLife_, NovelDialog::kPictures, width, height, picture) : nullptr;
    };
    if (novel_.open(screen_, uiWidth_, uiHeight_, pictureOf)) {
        endCameraDrag();
        pausedBeforeNovel_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("novel: the window's UI script is missing, no novel is started");
        world.answerNovel(std::nullopt);
    }
}

bool Game::novelEvent(int x, int y) {
    cursors_.show(Cursors::kArrow);
    std::optional<NovelDialog::Answer> answer;
    if (const auto clicked = clickAt(x, y); clicked && novel_.clicked(screen_, *clicked, answer)) {
        std::optional<ts2::sim::World::NovelPlot> plot;
        if (answer) {
            plot.emplace(ts2::sim::World::NovelPlot{std::move(answer->plot), answer->cover});
        }
        lotLife_->simulation().world().answerNovel(std::move(plot));
        closeNovel();
    }
    return true;
}

void Game::closeNovel() {
    if (!novel_.isOpen()) {
        return;
    }
    if (lotLife_ && pausedBeforeNovel_) {
        lotLife_->setPaused(*pausedBeforeNovel_);
    }
    pausedBeforeNovel_.reset();
    novel_.close(screen_);
}

} // namespace app
