// The household being made in Create a Sim: its Sims and the checks before it is saved.
#include "game.hpp"
#include "game_shared.hpp"
#include "sim/create_sim_ties.hpp"
#include "sim/made_household.hpp"
#include "sim/made_pet.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace app {

using ts2::sim::CreateSimEvent;

namespace {

using ts2::sim::MadeFamilyProblem;

struct FamilyMessage {
    std::uint32_t group, text;
};

FamilyMessage familyMessage(MadeFamilyProblem problem, bool college) {
    constexpr std::uint32_t kFamily = 0x7F549C7F, kCollege = 0x7F2128D7;
    switch (problem) {
    case MadeFamilyProblem::NoSims: return college ? FamilyMessage{kCollege, 0x00C80011} : FamilyMessage{kFamily, 0x008C0019};  // string ids, leakcheck: ok
    case MadeFamilyProblem::NoAdult: return {kFamily, 0x008C000A};  // string ids, leakcheck: ok
    case MadeFamilyProblem::NoParent: return {kFamily, 0x008C0009};  // string ids, leakcheck: ok
    case MadeFamilyProblem::NoName: return college ? FamilyMessage{kCollege, 0x00C8000C} : FamilyMessage{kFamily, 0x008C0007};  // string ids, leakcheck: ok
    default: return college ? FamilyMessage{kCollege, 0x00C8000D} : FamilyMessage{kFamily, 0x008C000D};  // string ids, leakcheck: ok
    }
}

} // namespace

void Game::acceptCreateSimSim() {
    CreateSim& create = *createSim_;
    auto& editing = *create.editing;
    if (auto& pet = editing.now.pet) {
        ts2::sim::cleanPetSteps(pet->look);
        if (const auto kept = lotLife_->petLook(editing.sim.neighbor); kept && !ts2::sim::samePetSteps(*kept, pet->look)) {
            lotLife_->changePetLook(editing.sim.neighbor, pet->look);
        }
    }
    CreateSim::Member accepted{editing.sim, std::move(editing.now), std::nullopt, true};
    if (editing.member && *editing.member < create.members.size()) {
        const auto ageOf = [](const CreateSim::SimState& state) {
            return state.pet ? static_cast<std::uint32_t>(ts2::sim::petAgeFlag(state.pet->age)) : state.look.age();
        };
        const std::uint32_t before = ageOf(create.members[*editing.member].state), after = ageOf(accepted.state);
        create.members[*editing.member] = std::move(accepted);
        if (ts2::sim::castie::ageChangeCutsTies(before, after)) {
            cutCreateSimTies(editing.sim.neighbor);
        }
    } else {
        create.members.push_back(std::move(accepted));
    }
    create.events.raise(CreateSimEvent::DoneEditSim, editing.sim.object);
    stopEditingCreateSim();
}

void Game::stopEditingCreateSim() {
    CreateSim& create = *createSim_;
    closeCreateSimMakeChild();
    create.editing.reset();
    create.turning = 0;
    if (std::exchange(create.dragX, std::nullopt)) {
        ts2::platform::showCursor();
    }
    create.dragged = false;
    create.breedPicked.clear();
    create.coatPicked.clear();
    create.coatTried = false;
    create.simBinPicked = false;
    create.camera.zoom(0);
    showCreateSimMembers();
    create.window.showHousehold(screen_);
    (void)create.window.takeFaceEvents();
}

// Only students have last names of their own.
void Game::showCreateSimMembers() {
    const CreateSim& create = *createSim_;
    std::vector<app::CreateSimBar::Member> shown;
    for (const auto& member : create.members) {
        const auto& pet = member.state.pet;
        const std::string last = create.college ? member.state.look.lastName() : create.window.lastName();
        const std::string& first = pet ? pet->name : member.state.look.firstName();
        constexpr std::uint32_t kAdult = 0x08, kFemale = 1, kMale = 2;
        const auto& look = member.state.look;
        shown.push_back({last.empty() ? first : first + " " + last, member.portrait ? &*member.portrait : nullptr,
                         !pet && look.age() == kAdult && look.gender() == kMale, !pet && look.age() == kAdult && look.gender() == kFemale,
                         pet ? pet->species : 0});
    }
    createSim_->window.showMembers(screen_, shown);
}

void Game::editCreateSimMember(std::size_t index) {
    CreateSim& create = *createSim_;
    if (create.editing || create.making || create.leaving || index >= create.members.size()) {
        return;
    }
    const auto& member = create.members[index];
    CreateSim::Editing editing;
    editing.sim = member.sim;
    editing.now = member.state;
    editing.member = index;
    constexpr std::uint32_t kEverythingChanged = ~0u;
    editing.history.push(editing.now, kEverythingChanged);
    create.editing = std::move(editing);
    create.events.raise(CreateSimEvent::EditSim, member.sim.object);
    showCreateSimSim();
}

void Game::revertCreateSimMember() {
    CreateSim& create = *createSim_;
    auto& editing = *create.editing;
    const CreateSim::SimState& kept = create.members[*editing.member].state;
    if (kept.pet && kept.pet->species != editing.now.pet->species) {
        // BUGFIX: the original draws a new sign for a dog that gets its old size back.
        replaceCreateSimPet(*kept.pet, true);
    } else if (editing.history.canUndo() || editing.resized) {
        editing.now = kept;
        showCreateSimPerson();
        redrawCreateSimSim(~0u);
    }
    create.events.raise(CreateSimEvent::DoneEditSim, editing.sim.object);
    stopEditingCreateSim();
}

void Game::askDeleteCreateSimMember(std::size_t index) {
    CreateSim& create = *createSim_;
    if (create.editing || create.making || create.leaving || index >= create.members.size()) {
        return;
    }
    constexpr std::uint32_t kTexts = 0x7F549C7F;
    constexpr std::uint32_t kPetTitle = 0x00960016, kPetQuestion = 0x0096000A;  // string ids, leakcheck: ok
    const bool pet = create.members[index].state.pet.has_value();
    constexpr std::uint32_t kTitle = 0x0083000D, kQuestion = 0x0083000F;  // string ids, leakcheck: ok
    create.deleting = index;
    askCreateSim(CreateSim::Asking::DeleteSim, kTexts, pet ? kPetTitle : kTitle, pet ? kPetQuestion : kQuestion);
}

void Game::deleteCreateSimMember() {
    CreateSim& create = *createSim_;
    if (create.deleting >= create.members.size()) {
        return;
    }
    const auto at = std::next(create.members.begin(), static_cast<std::ptrdiff_t>(create.deleting));
    create.events.raise(CreateSimEvent::SimDeleted, at->sim.object);
    cutCreateSimTies(at->sim.neighbor);
    create.leaving = at->sim;
    std::erase_if(create.rebuilding, [&](const auto& r) { return r.sim.object == at->sim.object; });
    create.members.erase(at);
    showCreateSimMembers();
}

// One portrait a frame, once its Sim wears what it was accepted in.
void Game::drawCreateSimPortrait() {
    CreateSim& create = *createSim_;
    if (create.editing || create.making) {
        return;
    }
    for (auto& member : create.members) {
        const bool waiting = std::ranges::any_of(create.rebuilding, [&](const auto& r) { return r.sim.object == member.sim.object; });
        if (!member.portraitDue || waiting) {
            continue;
        }
        member.portraitDue = false;
        member.portrait = drawSimPortrait(member.sim.object, createSimRandom_, false);
        renderer_.show(lotShown());
        showCreateSimMembers();
        return;
    }
}

// Otherwise a message says what is missing. A child made by Make a Child counts as having a parent, tied or not.
bool Game::checkCreateSimFamily() {
    CreateSim& create = *createSim_;
    std::vector<ts2::sim::FamilySim> sims;
    const auto* ties = lotLife_ ? lotLife_->simulation().world().allFamilyTies() : nullptr;
    for (const auto& member : create.members) {
        const auto& pet = member.state.pet;
        const bool parent = member.state.fromParents || ts2::sim::castie::hasParent(ties, member.sim.neighbor);
        sims.push_back(pet ? ts2::sim::FamilySim{static_cast<std::uint32_t>(ts2::sim::petAgeFlag(pet->age)), parent, true}
                           : ts2::sim::FamilySim{member.state.look.age(), parent});
    }
    const auto problem = ts2::sim::madeFamilyProblem(sims, create.window.familyName());
    if (problem == MadeFamilyProblem::None) {
        if (ts2::sim::onlyPets(sims) && create.window.familyName().empty()) {
            create.window.setFamilyName(screen_, data_.text(0x7F3A262A, 0x00D7000B));  // a string id, leakcheck: ok
        }
        return true;
    }
    constexpr std::uint32_t kUiText = 0x7FA7DC7C, kOkText = 0x008E0001, kOkButton = 2;  // a string id, leakcheck: ok
    const auto title = create.college ? FamilyMessage{0x7F2128D7, 0x00C8000B} : FamilyMessage{0x7F549C7F, 0x008C0004};  // string ids, leakcheck: ok
    const FamilyMessage message = familyMessage(problem, create.college);
    create.window.leaveNames(screen_);
    createSimMessage_.open(screen_, uiWidth_, uiHeight_, data_.text(title.group, title.text), data_.text(message.group, message.text),
                           {{kOkButton, data_.text(kUiText, kOkText)}});
    return false;
}

// The Family Tree page starts from the ties the neighborhood holds.
void Game::openCreateSimFamilyTree() {
    CreateSim& create = *createSim_;
    if (!lotLife_ || create.members.size() < 2) {
        return;
    }
    constexpr std::size_t kLifeStage = 0x3A;
    const auto& world = lotLife_->simulation().world();
    const auto* ties = world.allFamilyTies();
    std::vector<app::CreateSimFamilyTree::Sim> sims;
    for (const auto& member : create.members) {
        app::CreateSimFamilyTree::Sim sim;
        sim.neighbor = member.sim.neighbor;
        const std::string last = create.college ? member.state.look.lastName() : create.window.lastName();
        const auto& pet = member.state.pet;
        const std::string& first = pet ? pet->name : member.state.look.firstName();
        if (pet) {
            sim.member.species = 1u << pet->species;
        }
        sim.name = last.empty() ? first : first + " " + last;
        sim.portrait = member.portrait ? &*member.portrait : nullptr;
        if (const auto* object = world.find(member.sim.object)) {
            sim.member.lifeStage = object->personData[kLifeStage];
        }
        if (ties != nullptr) {
            if (const auto it = ties->find(sim.neighbor); it != ties->end()) {
                sim.member.ties = it->second;
            }
        }
        sims.push_back(std::move(sim));
    }
    create.familyTree.open(screen_, uiWidth_, uiHeight_, sims, create.college);
    create.window.showRelationships(screen_, true);
}

// Cuts the family ties between a household Sim and every other one, both ways.
void Game::cutCreateSimTies(std::int16_t neighbor) {
    CreateSim& create = *createSim_;
    if (!lotLife_) {
        return;
    }
    auto& world = lotLife_->simulation().world();
    const auto* all = world.allFamilyTies();
    if (all == nullptr) {
        return;
    }
    const auto without = [&](std::int16_t id, std::int16_t other) {
        auto ties = all->contains(id) ? all->at(id) : std::vector<ts2::famt::Tie>{};
        std::erase_if(ties, [&](const ts2::famt::Tie& t) { return t.other == other; });
        return ties;
    };
    for (const auto& member : create.members) {
        const std::int16_t other = member.sim.neighbor;
        if (other == neighbor || (!all->contains(neighbor) && !all->contains(other))) {
            continue;
        }
        auto mine = without(neighbor, other);
        auto theirs = without(other, neighbor);
        world.setFamilyTies(neighbor, std::move(mine));
        world.setFamilyTies(other, std::move(theirs));
    }
    create.events.raise(CreateSimEvent::RelationshipsChanged, 0);
}

// Accept tells the scripts once, for the whole page.
void Game::closeCreateSimFamilyTree(bool accept) {
    CreateSim& create = *createSim_;
    if (accept && lotLife_) {
        auto& world = lotLife_->simulation().world();
        for (const auto& [neighbor, member] : create.familyTree.household()) {
            world.setFamilyTies(neighbor, member.ties);
        }
        create.events.raise(CreateSimEvent::RelationshipsChanged, 0);
    }
    create.familyTree.close(screen_);
    create.window.showRelationships(screen_, false);
}

} // namespace app
