#include "game.hpp"
#include "job_panel.hpp"
#include "lot_life.hpp"
#include "names.hpp"

#include "diag/log.hpp"

#include <array>
#include <optional>
#include <utility>

namespace app {

Applicant Game::applicant(std::int16_t neighbor) {
    constexpr std::uint32_t kLiveText = 0x7F96C284, kUnemployed = 0x00880008;  // string id, leakcheck: ok
    constexpr std::size_t kPersonFields = 0xE7, kCareerLow = 0x59, kCareerHigh = 0x5A, kBusinessJob = 0xC3;
    auto& simulation = lotLife_->simulation();
    const auto& world = simulation.world();
    std::vector<std::int16_t> person(kPersonFields);
    for (std::size_t i = 0; i < person.size(); ++i) {
        person[i] = world.neighborPersonValue(neighbor, i);
    }
    Applicant a;
    a.neighbor = neighbor;
    if (const auto name = lotLife_->neighborName(neighbor)) {
        a.name = fullName(name->first, name->last);
    }
    a.job = JobPanel::jobTitle(person, simulation.code());
    if (a.job.empty()) {
        a.job = data_.text(kLiveText, kUnemployed);
    }
    const auto half = [&](std::size_t field) { return static_cast<std::uint32_t>(static_cast<std::uint16_t>(person[field])); };
    const std::uint32_t career = half(kCareerHigh) << 16 | half(kCareerLow);
    // Every career is an object on the lot. A townie's number names the townie, which is no job while they are away.
    const auto isCareer = [&](const ts2::sim::SimObject& o) { return o.definition.guid() == career; };
    a.employed = (career != 0 && world.nextAfter(0, isCareer) != nullptr) || person[kBusinessJob] != 0;
    for (std::size_t i = 0; i < a.skills.size(); ++i) {
        a.skills[i] = person[Applicant::kSkills[i]];
    }
    a.badges = LotUi::talentBadges(*lotLife_, neighbor);
    if (const auto temps = simulation.askGlobalTree("CT - Business - Get Fair Wage", std::array<std::int16_t, 4>{neighbor, 0, 0, 0})) {
        a.wage = (*temps)[0];
    }
    return a;
}

void Game::updateHiring() {
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.hireAsked();
    if (asked == nullptr) {
        closeHiring();
        return;
    }
    if (hire_.isOpen() || jobOffer_.isOpen()) {
        hire_.tick(screen_, ts2::platform::ticksNs() / 1'000'000);
        jobOffer_.tick();
        return;
    }
    if (dialogOpen()) {
        return;
    }
    // The wage's script may ask for a window itself, which would move the request.
    const auto request = *asked;
    std::vector<Applicant> applicants;
    for (const std::int16_t neighbor : request.neighbors) {
        if (world.neighbor(neighbor) != nullptr) {
            applicants.push_back(applicant(neighbor));
        }
    }
    const auto badge = [this](const ts2::sim::TalentBadge& b) { return lotUi_.badgePicture(*lotLife_, b); };
    const auto portrait = [this](std::int16_t neighbor) { return lotUi_.phoneBookPicture(*lotLife_, neighbor); };
    const bool opened = request.offer ? !applicants.empty() && jobOffer_.open(screen_, uiWidth_, uiHeight_, std::move(applicants.front()), badge)
                                      : hire_.open(screen_, uiWidth_, uiHeight_, std::move(applicants), request.most, portrait, badge);
    if (opened) {
        endCameraDrag();
        pausedBeforeHiring_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("hiring: the window can't open, nobody is hired");
        world.answerHire(std::nullopt);
    }
}

bool Game::hiringEvent(const ts2::platform::Event& e, int x, int y) {
    cursors_.show(Cursors::kArrow);
    if (hire_.event(screen_, e, x, y)) {
        return true;
    }
    const auto clicked = clickAt(x, y);
    if (!clicked) {
        return true;
    }
    std::optional<std::vector<std::int16_t>> answer;
    bool answered = false;
    if (hire_.isOpen()) {
        answered = hire_.clicked(screen_, *clicked, answer);
    } else if (const auto accepted = jobOffer_.clicked(screen_, *clicked)) {
        answered = true;
        if (*accepted) {
            answer.emplace();
        }
    }
    if (answered) {
        lotLife_->simulation().world().answerHire(std::move(answer));
        closeHiring();
    }
    return true;
}

bool Game::hiringWheel(const ts2::platform::Event& e) {
    if (!hire_.isOpen() || quitBox_.isOpen() || e.type != ts2::platform::Event::Type::MouseWheel) {
        return false;
    }
    const auto [x, y] = mouseOnUi();
    return hire_.event(screen_, e, x, y);
}

void Game::closeHiring() {
    if (lotLife_ && pausedBeforeHiring_) {
        lotLife_->setPaused(*pausedBeforeHiring_);
    }
    pausedBeforeHiring_.reset();
    hire_.close(screen_);
    jobOffer_.close(screen_);
}

} // namespace app
