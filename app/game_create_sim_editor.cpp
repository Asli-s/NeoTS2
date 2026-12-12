#include "game.hpp"

#include "diag/log.hpp"

#include <format>
#include <random>
#include <utility>

namespace app {

namespace {

using ts2::scene::EditedSim;
using ts2::sim::CreateSimEvent;

constexpr std::uint32_t kAgeChanged = 2, kGenderChanged = 4, kSkinChanged = 0x10, kNameChanged = 0x80, kPersonalityChanged = 0x400, kEverythingChanged = ~0u;
constexpr std::uint32_t kAdult = 8, kYoungAdult = 0x40, kFemale = 1, kMale = 2;

} // namespace

// A new Sim is an adult, or a young adult in a college, and as often a woman as a man.
void Game::startCreateSimSim() {
    CreateSim& create = *createSim_;
    // One sent away just now still has to go.
    if (create.editing || create.making || create.leaving) {
        return;
    }
    const auto catalog = lotLife_->outfitCatalog();
    const std::uint32_t age = create.college ? kYoungAdult : kAdult;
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
}

// Each frame: the scripts hear of one thing at a time, in order.
void Game::updateCreateSimSim() {
    CreateSim& create = *createSim_;
    if (create.making && lotLife_->madeSimPrepared()) {
        finishCreateSimSim();
    }
    while (const auto remade = lotLife_->takeRemadeSim()) {
        if (!create.editing || create.editing->sim.object != *remade || create.editing->changed == 0) {
            continue;
        }
        auto& editing = *create.editing;
        const std::uint32_t changed = std::exchange(editing.changed, 0);
        ts2::sim::CreateSimLot(lotLife_->simulation(), create.college)
            .changeSim(editing.sim, static_cast<int>(editing.now.look.age()), static_cast<int>(editing.now.look.gender()));
        if (changed & kAgeChanged) {
            create.events.raise(CreateSimEvent::Age, editing.sim.object);
        } else if (changed & kGenderChanged) {
            create.events.raise(CreateSimEvent::Gender, editing.sim.object);
        }
    }
    if (create.editing && create.window.isOpen()) {
        const std::int16_t sim = create.editing->sim.object;
        if (const int way = create.window.turning(screen_); way != create.turning) {
            create.turning = way;
            create.events.raise(way > 0   ? CreateSimEvent::RotateClockwise
                                : way < 0 ? CreateSimEvent::RotateCounterClockwise
                                          : CreateSimEvent::RotateStop,
                                sim);
        }
        if (std::exchange(create.dragged, false)) {
            create.events.raise(CreateSimEvent::SimRotated, sim);
        }
        create.camera.zoom(create.window.zooming(screen_));
    }
    if (const auto event = create.events.next()) {
        ts2::sim::CreateSimLot lot(lotLife_->simulation(), create.college);
        ts2::diag::step(std::format("Create a Sim tells its scripts event {}", static_cast<int>(event->event)));
        std::string problem;
        if (!lot.tell(*event, problem)) {
            ts2::diag::warnOnce("Create a Sim: its scripts missed an event: " + problem);
        }
        if (event->event == CreateSimEvent::SimDeleted && create.leaving) {
            lot.removeSim(*std::exchange(create.leaving, std::nullopt));
        }
    }
}

void Game::showCreateSimSim() {
    const auto& editing = *createSim_->editing;
    createSim_->window.showSim(screen_, {editing.now.look.age(), editing.now.look.gender(), editing.now.look.skin(), editing.now.look.firstName(),
                                         editing.now.look.lastName(), editing.now.person, editing.history.canUndo(), editing.history.canRedo()});
}

// Any button pressed keeps the names typed since the last one, as one change that can be undone. The
// biography is kept too, but is no change of its own.
void Game::keepCreateSimNames() {
    if (!createSim_->editing) {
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

// The scripts hear of the change once the new body is worn.
void Game::redrawCreateSimSim(std::uint32_t changed) {
    auto& editing = *createSim_->editing;
    editing.changed |= changed;
    lotLife_->setMadeLook(editing.sim.neighbor, editing.now.look.look(lotLife_->outfitCatalog().get()));
    lotLife_->remakeSim(lot_, editing.sim.object);
    showCreateSimSim();
}

void Game::editCreateSimSim(const app::CreateSimWindow::Click& click) {
    using Action = app::CreateSimWindow::Action;
    if (!lotLife_) {
        return;
    }
    if (click.action == Action::NewSimMenu) {
        createSim_->window.toggleNewSimMenu(screen_);
    } else if (click.action == Action::NewSim) {
        startCreateSimSim();
    }
    if (!createSim_->editing) {
        return;
    }
    auto& editing = *createSim_->editing;
    const auto& catalog = lotLife_->outfitCatalog().get();
    std::uint32_t changed = 0;
    switch (click.action) {
    case Action::Age: changed = editing.now.look.setAge(click.flag, catalog) ? kAgeChanged : 0; break;
    case Action::Gender: changed = editing.now.look.setGender(click.flag, catalog) ? kGenderChanged : 0; break;
    case Action::Skin: changed = editing.now.look.setSkin(click.tone, catalog) ? kSkinChanged : 0; break;
    case Action::Random:
        editing.now.look.randomize(EditedSim::kEverything, catalog, lookRandom_);
        changed = kEverythingChanged;
        break;
    case Action::Undo:
    case Action::Redo:
        if (auto step = click.action == Action::Undo ? editing.history.undo() : editing.history.redo()) {
            editing.now = std::move(step->state);
            showCreateSimPerson();
            if ((step->changed & ~(kNameChanged | kPersonalityChanged)) != 0) {
                redrawCreateSimSim(step->changed);
            }
        }
        return;
    case Action::Aspiration:
    case Action::Zodiac:
    case Action::TurnOnSlot: editCreateSimPerson(click); return;
    case Action::AcceptSim: checkCreateSimSim(); return;
    default: return;
    }
    if (changed != 0) {
        editing.history.push(editing.now, changed);
        redrawCreateSimSim(changed);
    }
}

void Game::cancelCreateSimSim() {
    CreateSim& create = *createSim_;
    if (!create.editing) {
        return;
    }
    create.events.raise(CreateSimEvent::SimDeleted, create.editing->sim.object);
    create.leaving = create.editing->sim;
    create.editing.reset();
    create.turning = 0;
    create.dragX.reset();
    create.dragged = false;
    create.camera.zoom(0);
    create.window.showHousehold(screen_);
}

} // namespace app
