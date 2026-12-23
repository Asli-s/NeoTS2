#include "game.hpp"
#include "lot_life.hpp"
#include "names.hpp"

#include "content/ui_text.hpp"
#include "diag/log.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace app {

void Game::updateMajor() {
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.majorAsked();
    if (asked == nullptr) {
        closeMajor();
        return;
    }
    if (major_.isOpen()) {
        major_.tick(screen_);
        return;
    }
    if (dialogOpen()) {
        return;
    }
    constexpr std::uint32_t kLiveText = 0x7F96C284;
    constexpr std::size_t kGender = 0x41, kMajorLow = 0xAA, kMajorHigh = 0xAB;
    // The question for a man, one line before a woman's, by whether the Sim has a major.
    constexpr std::uint32_t kFirstMajor = 0x00C90003, kNewMajor = 0x00C90007;  // string ids, leakcheck: ok
    std::int16_t sim = 0;
    world.nextAfter(0, [&](const ts2::sim::SimObject& o) {
        sim = o.isPerson() && world.neighborIdOf(o) == asked->neighbor ? o.id : std::int16_t{0};
        return sim != 0;
    });
    // A Sim on the lot can have changed since the neighborhood's copy was made.
    const auto own = sim != 0 ? lotLife_->personData(sim) : std::span<const std::int16_t>{};
    const auto* saved = world.neighborPersonData(asked->neighbor);
    const auto value = [&](std::size_t index) {
        return static_cast<std::uint16_t>(index < own.size() ? own[index] : own.empty() && saved != nullptr && index < saved->size() ? (*saved)[index] : 0);
    };
    MajorDialog::Inputs in;
    in.major = static_cast<std::uint32_t>(value(kMajorHigh)) << 16 | value(kMajorLow);
    in.majors = lotUi_.majors(*lotLife_);
    const bool studies = in.major != 0;
    const std::uint32_t question = (studies ? kNewMajor : kFirstMajor) + (value(kGender) == 1 ? 1 : 0);
    const auto name = lotLife_->neighborName(asked->neighbor);
    in.question = ts2::content::formatted(screen_.data().text(kLiveText, question), {name ? fullName(name->first, name->last) : std::string{}});
    in.portrait = lotUi_.portrait(sim);
    if (major_.open(screen_, uiWidth_, uiHeight_, std::move(in))) {
        endCameraDrag();
        pausedBeforeMajor_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("major: the window's UI script is missing, the Sim keeps their major");
        world.answerMajor(std::nullopt);
    }
}

void Game::majorClicked(int window) {
    std::optional<std::uint32_t> answer;
    if (lotLife_ && major_.clicked(screen_, window, answer)) {
        lotLife_->simulation().world().answerMajor(answer);
        closeMajor();
    }
}

void Game::closeMajor() {
    if (lotLife_ && pausedBeforeMajor_) {
        lotLife_->setPaused(*pausedBeforeMajor_);
    }
    pausedBeforeMajor_.reset();
    major_.close(screen_);
}

} // namespace app
