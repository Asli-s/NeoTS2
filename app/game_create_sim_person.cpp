#include "game.hpp"

#include <array>
#include <utility>

namespace app {

namespace {

using ts2::sim::CreateSimEvent;
using ts2::sim::MadeSimProblem;

constexpr std::uint32_t kUiText = 0x7FA7DC7C, kOkText = 0x8E << 16 | 1, kOkButton = 2;
// The turn-ons share the names' change flag.
constexpr std::uint32_t kPersonDataChanged = 0x80, kPersonalityChanged = 0x400;

struct Message {
    std::uint32_t group, text;
};

Message messageOf(MadeSimProblem problem) {
    constexpr std::uint32_t kFamily = 0x7F549C7F, kCollege = 0x7F2128D7, kFamilyLines = 0x8C << 16, kCollegeLines = 200 << 16;
    switch (problem) {
    case MadeSimProblem::Aspiration: return {kFamily, kFamilyLines | 0x1B};
    case MadeSimProblem::TurnOns: return {kFamily, kFamilyLines | 0x22};
    case MadeSimProblem::Points: return {kFamily, kFamilyLines | 0x0B};
    case MadeSimProblem::FirstNameLetters: return {kFamily, kFamilyLines | 0x0C};
    case MadeSimProblem::LastName: return {kCollege, kCollegeLines | 0x0F};
    case MadeSimProblem::LastNameLetters: return {kCollege, kCollegeLines | 0x10};
    default: return {kFamily, kFamilyLines | 0x12};
    }
}

} // namespace

void Game::showCreateSimPerson() {
    const auto& editing = *createSim_->editing;
    ts2::sim::CreateSimLot lot(lotLife_->simulation(), createSim_->college);
    if (editing.now.pet) {
        lot.setPet(editing.sim, *editing.now.pet);
    } else {
        lot.setPerson(editing.sim, editing.now.person);
    }
    showCreateSimSim();
}

void Game::editCreateSimPerson(const app::CreateSimWindow::Click& click) {
    using Action = app::CreateSimWindow::Action;
    auto& editing = *createSim_->editing;
    auto& person = editing.now.person;
    const auto before = person;
    const auto value = static_cast<std::int16_t>(click.flag);
    if (click.action == Action::TurnOnSlot) {
        if (click.flag < person.turnOns.size()) {
            createSim_->window.leaveNames(screen_);
            createSim_->turnOnSlot = click.flag;
            createSim_->turnOns.open(screen_, uiWidth_, uiHeight_, person.turnOns[click.flag], person.turnOns);
        }
        return;
    }
    if (click.action == Action::Aspiration) {
        // A toddler or child has only Grow Up, which isn't chosen here.
        constexpr std::uint32_t kToddlerOrChild = 1 | 2;
        if ((editing.now.look.age() & kToddlerOrChild) == 0) {
            person.aspiration = value;
        }
    } else if (value != person.sign) {
        person.setSign(value);
        createSim_->events.raise(CreateSimEvent::Zodiac, editing.sim.object);
    }
    if (person != before) {
        editing.history.push(editing.now, kPersonalityChanged);
    }
    showCreateSimPerson();
}

void Game::pickCreateSimTurnOn(int number) {
    createSim_->turnOns.close(screen_);
    if (!createSim_->editing) {
        return;
    }
    auto& editing = *createSim_->editing;
    if (int& slot = editing.now.person.turnOns[createSim_->turnOnSlot]; slot != number) {
        slot = number;
        editing.history.push(editing.now, kPersonDataChanged);
        showCreateSimPerson();
    }
}

// The sliders set the Sim's traits as they move. Letting go makes the drag one change.
void Game::followCreateSimSliders() {
    auto& sliders = createSim_->window.personality();
    if (!createSim_->editing || createSim_->editing->now.pet || !lotLife_) {
        return;
    }
    auto& editing = *createSim_->editing;
    if (const auto moved = sliders.takeMoved()) {
        keepCreateSimNames();
        editing.now.person.setTrait(moved->trait, moved->value);
        editing.traitsMoved = true;
        if (const auto sound = ts2::sim::traitStepSound(moved->value); audio_ && !sound.empty()) {
            (void)audio_->playUi(sound);
        }
        showCreateSimPerson();
    }
    if (sliders.takeReleased()) {
        if (std::exchange(editing.traitsMoved, false)) {
            editing.history.push(editing.now, kPersonalityChanged);
            showCreateSimSim();
        }
        createSim_->events.raise(CreateSimEvent::Personality, editing.sim.object);
    }
}

// True when the Sim can be accepted. Otherwise a message says what is missing.
bool Game::checkCreateSimSim() {
    const auto& now = createSim_->editing->now;
    const auto problem = ts2::sim::madeSimProblem(now.person, static_cast<int>(now.look.age()), now.look.firstName(), now.look.lastName(),
                                                  createSim_->college);
    if (problem == MadeSimProblem::None) {
        return true;
    }
    constexpr std::uint32_t kTitleGroup = 0x7F549C7F, kTitle = 0x8C << 16 | 0x10;
    const Message message = messageOf(problem);
    createSim_->problem = problem;
    createSim_->window.leaveNames(screen_);
    createSimMessage_.open(screen_, uiWidth_, uiHeight_, data_.text(kTitleGroup, kTitle), data_.text(message.group, message.text),
                           {{kOkButton, data_.text(kUiText, kOkText)}});
    return false;
}

void Game::closeCreateSimMessage() {
    createSimMessage_.close(screen_);
    if (std::exchange(createSim_->petNameAsked, false)) {
        createSim_->window.openPetName(screen_);
        return;
    }
    createSim_->window.showProblem(screen_, std::exchange(createSim_->problem, MadeSimProblem::None));
}

} // namespace app
