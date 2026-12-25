#include "game.hpp"
#include "lot_life.hpp"

#include "diag/log.hpp"

#include <optional>
#include <string>
#include <utility>

namespace app {

void Game::updateSong() {
    auto& world = lotLife_->simulation().world();
    if (world.songAsked() == nullptr) {
        closeSong();
        return;
    }
    if (song_.isOpen() || dialogOpen()) {
        return;
    }
    if (song_.open(screen_, uiWidth_, uiHeight_)) {
        endCameraDrag();
        pausedBeforeSong_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("synthesizer: the window that names a song has no UI script, the song isn't saved");
        world.answerSong(std::nullopt);
    }
}

bool Game::songEvent(const ts2::platform::Event& e, int x, int y) {
    cursors_.show(Cursors::kArrow);
    if (song_.event(screen_, e, x, y)) {
        return true;
    }
    std::optional<std::string> answer;
    if (const auto clicked = clickAt(x, y); clicked && song_.clicked(screen_, *clicked, answer)) {
        lotLife_->simulation().world().answerSong(std::move(answer));
        closeSong();
    }
    return true;
}

bool Game::songKeys(const ts2::platform::Event& e) {
    using Type = ts2::platform::Event::Type;
    if (!song_.isOpen() || quitBox_.isOpen() || (e.type != Type::Text && e.type != Type::KeyDown)) {
        return false;
    }
    if (e.type == Type::KeyDown && e.key == ts2::platform::Key::Return) {
        if (auto name = song_.returned()) {
            lotLife_->simulation().world().answerSong(std::move(name));
            closeSong();
        }
        return true;
    }
    const auto [x, y] = mouseOnUi();
    return song_.event(screen_, e, x, y);
}

void Game::closeSong() {
    if (!song_.isOpen()) {
        return;
    }
    if (lotLife_ && pausedBeforeSong_) {
        lotLife_->setPaused(*pausedBeforeSong_);
    }
    pausedBeforeSong_.reset();
    song_.close(screen_);
}

} // namespace app
