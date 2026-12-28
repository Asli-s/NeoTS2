#include "game.hpp"
#include "game_shared.hpp"

#include "content/downloads.hpp"
#include "diag/log.hpp"
#include "scene/pet_breeds.hpp"
#include "sim/pet_look_edit.hpp"
#include "sim/pet_size.hpp"

#include <algorithm>
#include <random>
#include <string>
#include <utility>

namespace app {

namespace {

using ts2::sim::CreateSimEvent;
using ts2::sim::CreateSimLot;
using ts2::sim::MadePet;

constexpr std::uint32_t kAgeChanged = 2, kGenderChanged = 4, kNameChanged = 0x80, kPersonalityChanged = 0x400, kBreedChanged = 0x801, kEverythingChanged = ~0u;
constexpr std::uint32_t kPetTexts = 0x7F549C7F;
constexpr int kCat = 3, kBreedsOwnSkin = 0;

} // namespace

std::size_t Game::createSimPets() const {
    return static_cast<std::size_t>(std::ranges::count_if(createSim_->members, [](const auto& m) { return m.state.pet.has_value(); }));
}

void Game::startCreateSimPet(int species) {
    CreateSim& create = *createSim_;
    if (create.college || create.editing || create.making || create.leaving || create.members.size() >= ts2::sim::kMostMembers ||
        createSimPets() >= ts2::sim::kMostPets) {
        return;
    }
    MadePet pet;
    pet.species = species;
    pet.gender = std::uniform_int_distribution<int>(0, 99)(createSimRandom_) > 49 ? 1 : 0;
    const auto who = ts2::sim::petWearer(pet);
    const auto* breed = ts2::scene::pet::randomBreed(ts2::scene::pet::keptBreeds(lotLife_->petBreeds(), who), who, lookRandom_);
    if (breed == nullptr) {
        ts2::diag::error("Create a Pet: the PetBreeds folder has no breed that fits");
        return;
    }
    CreateSim::Editing editing;
    try {
        pet.look = ts2::sim::breedPetLook(*breed, who, kBreedsOwnSkin);
        ts2::sim::setCollars(pet.look, {});
    } catch (const std::exception& e) {
        ts2::diag::error(std::string("Create a Pet: ") + e.what());
        return;
    }
    const auto made = makeCreateSimPet(pet);
    if (!made) {
        return;
    }
    editing.sim = *made;
    editing.now.pet = std::move(pet);
    editing.history.push(editing.now, kEverythingChanged);
    create.events.raise(CreateSimEvent::EditSim, editing.sim.object);
    create.editing = std::move(editing);
    showCreateSimSim();
}

std::optional<CreateSimLot::Made> Game::makeCreateSimPet(MadePet& pet) {
    CreateSimLot lot(lotLife_->simulation(), createSim_->college);
    const auto made = lot.makePet(pet.species, pet.age, pet.gender, [&](std::int16_t neighbor) { lotLife_->setMadePetLook(neighbor, pet.look); });
    if (!made) {
        ts2::diag::error("Create a Pet: no pet could be made");
        return std::nullopt;
    }
    lot.takePersonality(*made, pet);
    lot.setPet(*made, pet);
    return made;
}

void Game::showCreateSimPet() {
    const auto& editing = *createSim_->editing;
    showCreateSimBreeds();
    createSim_->window.showPet(screen_, {*editing.now.pet, editing.history.canUndo(), editing.history.canRedo(), editing.member.has_value(),
                                         pickedOwnPetLook(false) != nullptr, pickedOwnPetLook(true) != nullptr});
    showCreateSimPetBody();
}

CreateSimHeadBin::Source Game::createSimPetBin(bool coats, const ts2::scene::pet::Wearer& who) {
    CreateSimHeadBin::Source source;
    for (const auto& breed : coats ? createSim_->coats : createSim_->breeds) {
        source.heads.push_back(ts2::scene::pet::breedTag(breed));
        if (!coats) {
            source.names.push_back(breed.name);
        }
    }
    source.pictureOf = [this, coats, who](std::size_t i) -> std::optional<ts2::tga::Pixels> {
        if (!lotLife_ || !createSim_ || i >= (coats ? createSim_->coats : createSim_->breeds).size()) {
            return std::nullopt;
        }
        const auto& breed = (coats ? createSim_->coats : createSim_->breeds)[i];
        const auto [kept, isNew] = createSim_->petBinPictures.try_emplace(
            {{coats ? 1u : 0u, who.age, who.gender, who.species}, ts2::scene::pet::breedTag(breed)});
        if (!isNew) {
            return kept->second;
        }
        try {
            const auto shown = lotLife_->addPetLookSim(lot_, ts2::sim::breedPetLook(breed, who, kBreedsOwnSkin));
            kept->second = shown ? drawCasPicture(shown->actor.age, shown->actor, shown->view, shown->pose) : std::nullopt;
        } catch (const std::exception& e) {
            ts2::diag::warning(std::string("Create a Pet: no picture of a breed: ") + e.what());
        }
        return kept->second;
    };
    source.worn = [this, coats] { return !createSim_ ? std::string() : coats ? createSim_->coatPicked : createSim_->breedPicked; };
    return source;
}

void Game::showCreateSimBreeds() {
    CreateSim& create = *createSim_;
    auto& pages = create.window.petPages();
    const auto who = ts2::sim::petWearer(*create.editing->now.pet);
    const std::array key{who.age, who.gender, who.species};
    const bool listsChanged = create.breedsFor != key;
    CreateSimHeadBin::Source breeds, coats;
    if (listsChanged) {
        keepCreateSimBreedNames(true);
        create.breedsFor = key;
        create.breeds = ts2::scene::pet::keptBreeds(petLookFolder(false), who);
        if (const auto* collection = createSimCollection(CreateSimWindow::StripPage::Breeds)) {
            create.breeds = ts2::scene::pet::collectionBreeds(create.breeds, *collection);
        }
        create.coats = ts2::scene::pet::keptCoats(petLookFolder(true), who);
        if (!ts2::content::customContentAllowed()) {
            std::erase_if(create.breeds, [](const auto& b) { return b.custom; });
            std::erase_if(create.coats, [](const auto& c) { return c.custom; });
        }
        breeds = createSimPetBin(false, who);
        coats = createSimPetBin(true, who);
        pages.setOverlays(screen_, {petOverlaySource(who, std::nullopt), [this](const std::string& family) {
                                        return lotLife_ ? lotLife_->petOverlayName(family) : std::string();
                                    }},
                          who.species);
        pages.body().setTileSources(petTileSources(who));
    }
    pages.breeds().setSim(screen_, std::move(breeds), listsChanged);
    pages.coatBin().setSim(screen_, std::move(coats), listsChanged);
}

void Game::keepCreateSimPetName() {
    keepCreateSimBreedNames(true);
    auto& editing = *createSim_->editing;
    auto& pet = *editing.now.pet;
    const auto& pages = createSim_->window.petPages();
    pet.bio = pages.biography();
    if (const std::string name = pages.name(); name != pet.name) {
        pet.name = name;
        editing.history.push(editing.now, kNameChanged);
        showCreateSimPet();
    }
}

void Game::editCreateSimPet(const CreatePetPages::Click& click) {
    using Action = CreatePetPages::Action;
    auto& editing = *createSim_->editing;
    MadePet& pet = *editing.now.pet;
    std::uint32_t changed = 0;
    switch (click.action) {
    case Action::Accept:
        if (checkCreateSimPet()) {
            acceptCreateSimSim();
        }
        return;
    case Action::Cancel: askCreateSimCancel(true); return;
    case Action::Undo:
    case Action::Redo:
        if (auto step = click.action == Action::Undo ? editing.history.undo() : editing.history.redo()) {
            editing.now = std::move(step->state);
            showCreateSimPerson();
            if (ts2::sim::petPersonalityChanged(step->changed)) {
                createSim_->events.raise(CreateSimEvent::Personality, editing.sim.object);
            } else if ((step->changed & ~kNameChanged) != 0) {
                redrawCreateSimSim(step->changed);
            }
        }
        return;
    case Action::Random: {
        const auto who = ts2::sim::petWearer(pet);
        if (const auto* breed = ts2::scene::pet::randomBreed(ts2::scene::pet::keptBreeds(lotLife_->petBreeds(), who), who, lookRandom_)) {
            ts2::sim::takeBreed(pet.look, *breed);
            changed = kBreedChanged;
        }
        break;
    }
    case Action::Breed: {
        const auto i = static_cast<std::size_t>(click.value);
        if (i < createSim_->breeds.size()) {
            const auto& breed = createSim_->breeds[i];
            ts2::sim::takeBreed(pet.look, breed);
            createSim_->breedPicked = ts2::scene::pet::breedTag(breed);
            createSim_->events.raise(CreateSimEvent::UsedSimBin, editing.sim.object);
            changed = kBreedChanged;
        }
        break;
    }
    case Action::Coat:
        pet.look = createSim_->window.petPages().coat();
        changed = kBreedChanged;
        break;
    case Action::Collar:
        ts2::sim::setCollars(pet.look, createSim_->window.petPages().collars());
        changed = kBreedChanged;
        break;
    case Action::CoatBin:
        createSim_->coatBefore = pet.look;
        createSim_->coatPicked.clear();
        createSim_->coatTried = false;
        return;
    case Action::CoatBinPick: {
        const auto i = static_cast<std::size_t>(click.value);
        if (i < createSim_->coats.size()) {
            const auto& coat = createSim_->coats[i];
            ts2::sim::takeCoat(pet.look, coat.ageData);
            createSim_->coatPicked = ts2::scene::pet::breedTag(coat);
            createSim_->coatTried = true;
            createSim_->events.raise(CreateSimEvent::UsedSimBin, editing.sim.object);
            redrawCreateSimSim(kBreedChanged);
        }
        return;
    }
    case Action::CoatBinDone:
        createSim_->coatPicked.clear();
        if (const auto before = std::exchange(createSim_->coatBefore, std::nullopt); std::exchange(createSim_->coatTried, false)) {
            if (click.value == 0 && before) {
                pet.look = *before;
                redrawCreateSimSim(kBreedChanged);
            } else {
                editing.history.push(editing.now, kBreedChanged);
                showCreateSimPet();
            }
        }
        return;
    case Action::SaveBreed:
    case Action::SaveCoat: saveCreateSimPetLook(click.action == Action::SaveCoat); return;
    case Action::RemoveBreed:
    case Action::RemoveCoat: askDeleteCreateSimPetLook(click.action == Action::RemoveCoat); return;
    case Action::PackageBreed: openCreateSimPackageBreed(); return;
    case Action::Sign:
    case Action::Traits: {
        const auto value = static_cast<std::int16_t>(click.value);
        if (click.action == Action::Sign ? ts2::sim::setPetSign(pet, value) : ts2::sim::setPetTraits(pet, value)) {
            createSim_->events.raise(CreateSimEvent::Personality, editing.sim.object);
            editing.history.push(editing.now, kPersonalityChanged);
        }
        showCreateSimPerson();
        return;
    }
    case Action::Gender: changed = ts2::sim::setPetGender(pet, click.value) ? kGenderChanged : 0; break;
    case Action::Age: changed = ts2::sim::setPetAge(pet, click.value) ? kAgeChanged : 0; break;
    case Action::Size:
        if (click.value != pet.species && !createSim_->leaving) {
            resizeCreateSimPet(click.value);
        }
        return;
    case Action::None: return;
    }
    if (changed != 0) {
        editing.history.push(editing.now, changed);
        redrawCreateSimSim(changed);
    }
}

void Game::resizeCreateSimPet(int species) {
    CreateSim& create = *createSim_;
    auto& editing = *create.editing;
    MadePet resized = *editing.now.pet;
    resized.look = ts2::sim::resizedLook(std::move(resized.look), species);
    resized.species = species;
    replaceCreateSimPet(std::move(resized), false);
}

void Game::replaceCreateSimPet(MadePet pet, bool keepSign) {
    CreateSim& create = *createSim_;
    auto& editing = *create.editing;
    const auto old = editing.sim;
    const auto sign = pet.sign;
    const auto traits = pet.traits;
    const auto made = makeCreateSimPet(pet);
    if (!made) {
        showCreateSimSim();
        return;
    }
    if (keepSign) {
        pet.sign = sign;
        pet.traits = traits;
        CreateSimLot(lotLife_->simulation(), create.college).setPet(*made, pet);
    }
    constexpr std::int16_t kSizeChange = 1;
    create.events.raise(CreateSimEvent::SimDeleted, old.object, kSizeChange);
    cutCreateSimTies(old.neighbor);
    create.leaving = old;
    std::erase_if(create.rebuilding, [&](const auto& r) { return r.sim.object == old.object; });
    if (editing.member) {
        create.members[*editing.member].sim = *made;
    }
    editing.sim = *made;
    editing.now.pet = std::move(pet);
    editing.history = {};
    editing.history.push(editing.now, kEverythingChanged);
    editing.resized = true;
    create.events.raise(CreateSimEvent::Age, made->object);
    showCreateSimSim();
}

bool Game::checkCreateSimPet() {
    using ts2::sim::PetNameProblem;
    const MadePet& pet = *createSim_->editing->now.pet;
    const auto problem = ts2::sim::petNameProblem(pet.name);
    if (problem == PetNameProblem::None) {
        return true;
    }
    constexpr std::uint32_t kTitle = 0x00960016, kNoCatName = 0x00960001, kNoDogName = 0x00960002, kNameLetters = 0x00960018;  // string ids, leakcheck: ok
    constexpr std::uint32_t kUiText = 0x7FA7DC7C, kOkText = 0x008E0001, kOkButton = 2;  // a string id, leakcheck: ok
    const std::uint32_t text = problem == PetNameProblem::NameLetters ? kNameLetters : pet.species == kCat ? kNoCatName : kNoDogName;
    createSim_->petNameAsked = true;
    createSim_->window.leaveNames(screen_);
    createSimMessage_.open(screen_, uiWidth_, uiHeight_, data_.text(kPetTexts, kTitle), data_.text(kPetTexts, text),
                           {{kOkButton, data_.text(kUiText, kOkText)}});
    return false;
}

} // namespace app
