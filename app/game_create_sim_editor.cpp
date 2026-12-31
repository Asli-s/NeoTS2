#include "game.hpp"

#include "diag/log.hpp"
#include "sim/genetics.hpp"

#include <algorithm>
#include <chrono>
#include <random>
#include <utility>

namespace app {

namespace {

using ts2::scene::EditedSim;
using ts2::sim::CreateSimEvent;

constexpr std::uint32_t kLookChanged = 1, kAgeChanged = 2, kGenderChanged = 4, kSkinChanged = 0x10, kFitnessChanged = 0x90, kNameChanged = 0x80, kPersonalityChanged = 0x400, kEverythingChanged = ~0u;
constexpr std::uint32_t kAdult = 8, kYoungAdult = 0x40, kFemale = 1, kMale = 2;

} // namespace

// A new Sim is an adult, or a young adult in a college, and as often a woman as a man.
void Game::startCreateSimSim(bool child) {
    CreateSim& create = *createSim_;
    // One sent away just now still has to go.
    if (create.editing || create.making || create.leaving || create.members.size() >= ts2::sim::kMostMembers) {
        return;
    }
    const auto catalog = lotLife_->outfitCatalog();
    constexpr std::uint32_t kChild = 0x02;
    const std::uint32_t age = child ? kChild : create.college ? kYoungAdult : kAdult;
    create.childWanted = child;
    const std::uint32_t gender = std::uniform_int_distribution<int>(0, 99)(createSimRandom_) > 49 ? kFemale : kMale;
    const auto ages = create.college ? std::vector<std::uint32_t>{kYoungAdult} : std::vector<std::uint32_t>{1, 2, 4, 8, 0x10};
    create.making = EditedSim::made(age, gender, ages, catalog.get(), lookRandom_);
    lotLife_->prepareMadeSim(lot_, create.making->look(catalog.get()));
}

void Game::finishCreateSimSim() {
    CreateSim& create = *createSim_;
    CreateSim::Editing editing;
    editing.now.look = std::move(*std::exchange(create.making, std::nullopt));
    const auto made = ts2::sim::CreateSimLot(lotLife_->simulation(), create.college)
                          .makeSim(static_cast<int>(editing.now.look.age()), static_cast<int>(editing.now.look.gender()),
                                   [&](std::int16_t neighbor) { lotLife_->givePreparedSim(neighbor); });
    if (!made) {
        ts2::diag::error("Create a Sim: no Sim could be made");
        return;
    }
    editing.sim = *made;
    if (const auto* data = lotLife_->simulation().world().neighborPersonData(made->neighbor)) {
        editing.now.person = ts2::sim::MadePerson::fromPersonData(*data);
    }
    editing.history.push(editing.now, kEverythingChanged);
    create.events.raise(CreateSimEvent::EditSim, editing.sim.object);
    create.editing = std::move(editing);
    showCreateSimSim();
    if (std::exchange(create.childWanted, false)) {
        openCreateSimMakeChild();
    }
}

// Each frame: the scripts hear of one thing at a time, in order.
void Game::updateCreateSimSim() {
    CreateSim& create = *createSim_;
    if (create.making && lotLife_->madeSimPrepared()) {
        finishCreateSimSim();
    }
    while (const auto remade = lotLife_->takeRemadeSim()) {
        const auto at = std::ranges::find_if(create.rebuilding, [&](const auto& r) { return r.sim.object == *remade; });
        if (at == create.rebuilding.end()) {
            continue;
        }
        const CreateSim::Rebuilding rebuilt = *at;
        create.rebuilding.erase(at);
        ts2::sim::CreateSimLot(lotLife_->simulation(), create.college).changeSim(rebuilt.sim, rebuilt.age, rebuilt.gender);
        lotLife_->shapeDrawnSim(*remade, lot_);
        if (!create.editing || create.editing->sim.object != *remade) {
            continue;
        }
        for (const CreateSimEvent event : rebuilt.events) {
            create.events.raise(event, *remade);
        }
    }
    drawCreateSimPortrait();
    if (create.editing && create.window.isOpen()) {
        const std::int16_t sim = create.editing->sim.object;
        if (const int way = create.window.turning(screen_); way != create.turning) {
            create.turning = way;
            create.events.raise(way > 0   ? CreateSimEvent::RotateClockwise
                                : way < 0 ? CreateSimEvent::RotateCounterClockwise
                                          : CreateSimEvent::RotateStop,
                                sim);
        }
        if (create.editing->now.pet) {
            updateCreateSimPetBody();
            keepCreateSimBreedNames(false);
        }
        if (create.window.petPages().takeCoatChange() && create.editing->now.pet) {
            editCreateSimPet({CreatePetPages::Action::Coat});
        }
        // Leaving the clothes or makeup page puts the Sim back in everyday, with no undo step and no event.
        constexpr std::uint32_t kEveryday = 1;
        if (create.window.takeOutfitsLeft() && lotLife_) {
            if (const auto shown = lotLife_->madeCategory(create.editing->sim.neighbor); shown && *shown != kEveryday) {
                lotLife_->setMadeCategory(create.editing->sim.neighbor, kEveryday);
                redrawCreateSimSim(kLookChanged);
            }
        }
        for (const auto& [event, place] : create.window.takeFaceEvents()) {
            create.events.raise(event, sim, place);
        }
        if (std::exchange(create.dragged, false)) {
            create.events.raise(CreateSimEvent::SimRotated, sim);
        }
        create.camera.zoom(create.window.zooming(screen_));
    }
    if (const auto event = create.events.next()) {
        ts2::sim::CreateSimLot lot(lotLife_->simulation(), create.college);
        std::string problem;
        if (!lot.tell(*event, problem)) {
            ts2::diag::warnOnce("Create a Sim: its scripts missed an event: " + problem);
        }
        if (event->event == CreateSimEvent::SimDeleted && create.leaving) {
            lotLife_->forgetLook(create.leaving->neighbor);
            lot.removeSim(*std::exchange(create.leaving, std::nullopt));
        }
    }
    stepCreateSimFlash();
    // The family is saved a little after the scripts set it up.
    constexpr auto kSaveDelay = std::chrono::milliseconds(950);
    if (create.saving && create.events.empty() && std::chrono::steady_clock::now() - *create.saving >= kSaveDelay) {
        create.saving.reset();
        finishCreateSimSave();
    }
}

void Game::showCreateSimSim() {
    if (createSim_->editing->now.pet) {
        showCreateSimPet();
        return;
    }
    const auto& editing = *createSim_->editing;
    createSim_->window.showSim(screen_, {editing.now.look.age(), editing.now.look.gender(), editing.now.look.skin(), editing.now.look.firstName(),
                                         editing.now.look.lastName(), editing.now.person, editing.history.canUndo(), editing.history.canRedo(),
                                         editing.member.has_value(), editing.now.look.fitness() == 2});
    showCreateSimFace();
    showCreateSimClothes();
    showCreateSimHair();
    showCreateSimFaceSliders();
    showCreateSimHeadBin();
    showCreateSimSimBin();
    showCreateSimSkinBin();
}

// Any button pressed keeps the names typed since the last one, as one change that can be undone. The
// biography is kept too, but is no change of its own.
void Game::keepCreateSimNames() {
    if (!createSim_->editing) {
        showCreateSimMembers();  // the family name may have changed
        return;
    }
    if (createSim_->editing->now.pet) {
        keepCreateSimPetName();
        return;
    }
    auto& editing = *createSim_->editing;
    const std::string first = createSim_->window.firstName(), last = createSim_->college ? createSim_->window.lastName() : std::string();
    editing.now.person.bio = createSim_->window.biography();
    if (first != editing.now.look.firstName() || last != editing.now.look.lastName()) {
        editing.now.look.setNames(first, last);
        editing.history.push(editing.now, kNameChanged);
        showCreateSimSim();
    }
}

bool Game::setCreateSimBuild(bool fat) {
    using ts2::sim::MadePerson;
    auto& editing = *createSim_->editing;
    const std::int16_t fitness = fat ? MadePerson::kFatFitness : MadePerson::kNormalFitness;
    if (editing.now.person.fitness == fitness) {
        return false;
    }
    editing.now.person.setFitness(fitness);
    editing.now.look.setFitness(fat ? 2 : 0);
    ts2::sim::CreateSimLot(lotLife_->simulation(), createSim_->college).setPerson(editing.sim, editing.now.person);
    return true;
}

// The scripts hear of the change once the new body is worn.
void Game::redrawCreateSimSim(std::uint32_t changed) {
    constexpr std::uint32_t kPetLookChanged = 0x801;
    if (createSim_->editing->now.pet && (changed & kPetLookChanged) != 0) {
        createSim_->window.petPages().body().startEyesOver();
    }
    redrawCreateSimSim(ts2::sim::lookEvent(changed));
}

void Game::redrawCreateSimSim(std::optional<ts2::sim::CreateSimEvent> event) {
    auto& editing = *createSim_->editing;
    auto& rebuilding = createSim_->rebuilding;
    auto at = std::ranges::find_if(rebuilding, [&](const auto& r) { return r.sim.object == editing.sim.object; });
    if (at == rebuilding.end()) {
        at = rebuilding.insert(at, {editing.sim, 0, 0, {}});
    }
    const auto& pet = editing.now.pet;
    const auto wearer = pet ? ts2::sim::petWearer(*pet) : ts2::scene::pet::Wearer{editing.now.look.age(), editing.now.look.gender()};
    at->age = static_cast<int>(wearer.age);
    at->gender = static_cast<int>(wearer.gender);
    if (event) {
        at->events.push_back(*event);
    }
    if (pet) {
        lotLife_->remakePet(lot_, editing.sim.object, pet->look);
    } else {
        lotLife_->setMadeLook(editing.sim.neighbor, editing.now.look.look(lotLife_->outfitCatalog().get()));
        lotLife_->remakeSim(lot_, editing.sim.object);
    }
    showCreateSimSim();
}

void Game::editCreateSimSim(const app::CreateSimWindow::Click& click) {
    using Action = app::CreateSimWindow::Action;
    if (!lotLife_) {
        return;
    }
    switch (click.action) {
    case Action::AcceptHousehold:
        if (!createSim_->saving && checkCreateSimFamily()) {
            startCreateSimSave();
        }
        return;
    case Action::NewSim: startCreateSimSim(); return;
    case Action::MakeChild: startCreateSimSim(true); return;
    case Action::NewDog: startCreateSimPet(1); return;
    case Action::NewCat: startCreateSimPet(3); return;
    case Action::EditMember: editCreateSimMember(click.flag); return;
    case Action::DeleteMember: askDeleteCreateSimMember(click.flag); return;
    default: break;
    }
    if (!createSim_->editing) {
        return;
    }
    auto& editing = *createSim_->editing;
    if (editing.now.pet) {
        editCreateSimPet(click.pet);
        return;
    }
    const auto& catalog = lotLife_->outfitCatalog().get();
    std::uint32_t changed = 0;
    switch (click.action) {
    case Action::Age: changed = editing.now.look.setAge(click.flag, catalog) ? kAgeChanged : 0; break;
    case Action::Gender: changed = editing.now.look.setGender(click.flag, catalog) ? kGenderChanged : 0; break;
    case Action::Skin:
        chooseCreateSimGene(ts2::sim::kSkinGene, click.tone);
        changed = editing.now.look.setSkin(click.tone, catalog) ? kSkinChanged : 0;
        break;
    case Action::Fitness:
        // No event is raised.
        changed = setCreateSimBuild(click.flag != 0) ? kFitnessChanged : 0;
        break;
    case Action::Random:
        editing.now.person.startOver(static_cast<std::int16_t>(std::uniform_int_distribution<int>(1, 12)(createSimRandom_)));
        editing.now.look.setFitness(0);
        ts2::sim::CreateSimLot(lotLife_->simulation(), createSim_->college).setPerson(editing.sim, editing.now.person);
        editing.now.look.randomize(EditedSim::kEverything, catalog, lookRandom_);
        editing.history.push(editing.now, kEverythingChanged);
        redrawCreateSimSim(CreateSimEvent::Age);
        return;
    case Action::Undo:
    case Action::Redo:
        if (auto step = click.action == Action::Undo ? editing.history.undo() : editing.history.redo()) {
            editing.now = std::move(step->state);
            showCreateSimPerson();
            if ((step->changed & ~(kNameChanged | kPersonalityChanged)) != 0) {
                redrawCreateSimSim(step->changed);
            } else if ((step->changed & kPersonalityChanged) != 0) {
                createSim_->events.raise(CreateSimEvent::Personality, editing.sim.object);
            }
        }
        return;
    case Action::Face: editCreateSimFace(); return;
    case Action::Jewelry:
        if (click.flag == 0) {
            lotLife_->setMadeCategory(editing.sim.neighbor, createSim_->window.cosmetics().outfit());
            redrawCreateSimSim(kLookChanged);
            return;
        }
        changed = kLookChanged;  // the page's source put the piece on
        break;
    case Action::Clothes: editCreateSimClothes(click.clothes); return;
    case Action::Hair: editCreateSimHair(); return;
    case Action::Head: editCreateSimHead(click.flag); return;
    case Action::SimBin:
        showCreateSimSimBin();
        return;
    case Action::SimBinPick: editCreateSimFromBin(click.flag); return;
    case Action::SimBinDone: closeCreateSimSimBin(click.flag != 0); return;
    case Action::SkinBin:
        if (createSim_->editing && click.flag != 0) {
            createSim_->skinBinStart = ts2::scene::catalogGuid(createSim_->editing->now.look.skin());
        }
        showCreateSimSkinBin();
        return;
    case Action::SkinBinPick: editCreateSimSkin(click.flag); return;
    case Action::SkinBinDone: closeCreateSimSkinBin(click.flag != 0); return;
    case Action::Aspiration:
    case Action::Zodiac:
    case Action::TurnOnSlot: editCreateSimPerson(click); return;
    case Action::AcceptSim:
        if (checkCreateSimSim()) {
            acceptCreateSimSim();
        }
        return;
    default: return;
    }
    if (changed != 0) {
        editing.history.push(editing.now, changed);
        redrawCreateSimSim(changed);
    }
}

// A new Sim is gone once the scripts have heard it was deleted.
void Game::cancelCreateSimSim() {
    CreateSim& create = *createSim_;
    if (!create.editing) {
        return;
    }
    if (create.editing->member) {
        revertCreateSimMember();
        return;
    }
    create.events.raise(CreateSimEvent::SimDeleted, create.editing->sim.object);
    cutCreateSimTies(create.editing->sim.neighbor);
    create.leaving = create.editing->sim;
    std::erase_if(create.rebuilding, [&](const auto& r) { return r.sim.object == create.leaving->object; });
    stopEditingCreateSim();
}

} // namespace app
