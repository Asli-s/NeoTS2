#include "game.hpp"
#include "job_panel.hpp"
#include "lot_life.hpp"
#include "names.hpp"

#include "diag/log.hpp"

#include <optional>
#include <utility>

namespace app {

// "Roommate postings for the day" (Dialog type 0x56). Pauses the game.
void Game::updateRoommates() {
    constexpr std::uint32_t kLiveText = 0x7F96C284, kUnemployed = 0x00880008;  // string id, leakcheck: ok
    constexpr std::size_t kPersonFields = 0xE7;
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.roommateAsked();
    if (asked == nullptr) {
        closeRoommates();
        return;
    }
    if (roommates_.isOpen()) {
        roommates_.tick(screen_, ts2::platform::ticksNs() / 1'000'000);
        return;
    }
    if (dialogOpen()) {
        return;
    }
    std::vector<RoommateDialog::Candidate> candidates;
    for (const std::int16_t neighbor : asked->candidates) {
        if (world.neighbor(neighbor) == nullptr) {
            continue;
        }
        RoommateDialog::Candidate c;
        c.neighbor = neighbor;
        if (const auto name = lotLife_->neighborName(neighbor)) {
            c.name = fullName(name->first, name->last);
        }
        std::vector<std::int16_t> person(kPersonFields);
        for (std::size_t i = 0; i < person.size(); ++i) {
            person[i] = world.neighborPersonValue(neighbor, i);
        }
        c.job = JobPanel::jobTitle(person, lotLife_->simulation().code());
        if (c.job.empty()) {
            c.job = data_.text(kLiveText, kUnemployed);
        }
        for (std::size_t i = 0; i < c.traits.size(); ++i) {
            c.traits[i] = person[RoommateDialog::kTraits[i]];
        }
        for (std::size_t i = 0; i < c.skills.size(); ++i) {
            c.skills[i] = person[RoommateDialog::kSkills[i]];
        }
        candidates.push_back(std::move(c));
    }
    const auto picture = [this](std::int16_t neighbor) { return lotUi_.phoneBookPicture(*lotLife_, neighbor); };
    if (roommates_.open(screen_, uiWidth_, uiHeight_, std::move(candidates), picture)) {
        endCameraDrag();
        pausedBeforeRoommates_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("roommates: the window's UI script is missing, nobody moves in");
        world.answerRoommate(std::nullopt);
    }
}

bool Game::roommatesEvent(const ts2::platform::Event& e, int x, int y) {
    cursors_.show(Cursors::kArrow);
    if (roommates_.event(screen_, e, x, y)) {
        return true;
    }
    std::optional<std::int16_t> answer;
    if (const auto clicked = clickAt(x, y); clicked && roommates_.clicked(screen_, *clicked, answer)) {
        lotLife_->simulation().world().answerRoommate(answer);
        closeRoommates();
    }
    return true;
}

bool Game::roommatesWheel(const ts2::platform::Event& e) {
    if (!roommates_.isOpen() || quitBox_.isOpen() || e.type != ts2::platform::Event::Type::MouseWheel) {
        return false;
    }
    const auto [x, y] = mouseOnUi();
    return roommates_.event(screen_, e, x, y);
}

void Game::closeRoommates() {
    if (!roommates_.isOpen()) {
        return;
    }
    if (lotLife_ && pausedBeforeRoommates_) {
        lotLife_->setPaused(*pausedBeforeRoommates_);
    }
    pausedBeforeRoommates_.reset();
    roommates_.close(screen_);
}

} // namespace app
