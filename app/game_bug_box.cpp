#include "game.hpp"
#include "lot_life.hpp"

#include "diag/log.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace app {

void Game::updateBugBox() {
    constexpr std::uint32_t kUiText = 0x7FA7DC7C, kTitleText = 0x00C00002;  // string ids, leakcheck: ok
    constexpr std::size_t kBugFields[] = {0xE2, 0xE3};
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.bugBoxAsked();
    if (asked == nullptr) {
        closeBugBox();
        return;
    }
    if (bugBox_.isOpen() || dialogOpen()) {
        return;
    }
    std::string title = screen_.data().text(kUiText, kTitleText);
    const auto name = lotLife_->neighborName(asked->neighbor);
    if (const auto at = title.find("%s"); at != std::string::npos && name) {
        title.replace(at, 2, name->last.empty() ? name->first : name->first + " " + name->last);
    }
    // A Sim on the lot has newer values than their saved copy.
    const std::int16_t sim = world.neighborData(asked->neighbor, 0).value_or(0);
    const auto data = sim > 0 ? lotLife_->personData(sim) : std::span<const std::int16_t>();
    const auto value = [&](std::size_t field) {
        return field < data.size() ? data[field] : world.neighborPersonValue(asked->neighbor, field);
    };
    const BugBoxDialog::Caught caught{value(kBugFields[0]), value(kBugFields[1])};
    if (bugBox_.open(screen_, uiWidth_, uiHeight_, title, caught)) {
        endCameraDrag();
        pausedBeforeBugBox_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("bug box: the window's UI script is missing");
        world.answerBugBox(true);
    }
}

bool Game::bugBoxEvent(int x, int y) {
    cursors_.show(Cursors::kArrow);
    if (const auto clicked = clickAt(x, y); clicked && bugBox_.clicked(screen_, *clicked)) {
        lotLife_->simulation().world().answerBugBox(true);
        closeBugBox();
    }
    return true;
}

// A script's progress window (nUI.OpenProgressDialog and the two beside it).
bool Game::changeProgressWindow(const ts2::sim::World::ProgressWindow& change) {
    using Do = ts2::sim::World::ProgressWindow::Do;
    if (change.action == Do::ShowControl) {
        return !progressWindow_.isOpen() || progressWindow_.showControl(screen_, change.id, change.flag);
    }
    if (change.action == Do::Close) {
        closeProgressWindow();
    } else if (progressWindow_.open(screen_, change.id, uiWidth_, uiHeight_) && change.flag && lotLife_) {
        pausedBeforeProgress_ = lotLife_->paused();
        lotLife_->setPaused(true);
    }
    return true;
}

void Game::closeProgressWindow() {
    if (lotLife_ && pausedBeforeProgress_) {
        lotLife_->setPaused(*pausedBeforeProgress_);
    }
    pausedBeforeProgress_.reset();
    progressWindow_.close(screen_);
}

void Game::closeBugBox() {
    if (!bugBox_.isOpen()) {
        return;
    }
    if (lotLife_ && pausedBeforeBugBox_) {
        lotLife_->setPaused(*pausedBeforeBugBox_);
    }
    pausedBeforeBugBox_.reset();
    bugBox_.close(screen_);
}

} // namespace app
