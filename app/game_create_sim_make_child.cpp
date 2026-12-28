#include "game.hpp"

#include "diag/log.hpp"
#include "portraits.hpp"
#include "scene/portrait.hpp"
#include "sim/character_models.hpp"
#include "sim/create_sim_save.hpp"
#include "sim/genetics.hpp"

#include <algorithm>
#include <format>
#include <random>
#include <utility>

namespace app {

namespace {

using ts2::sim::CreateSimEvent;
using View = CreateSimMakeChild::View;

constexpr std::uint32_t kAdult = 0x08, kFemale = 1, kMale = 2;
constexpr std::uint32_t kAgeChanged = 2, kGenderChanged = 4;
constexpr std::size_t kMixedData = 0xC7;

} // namespace

// Young adults and elders are never parents.
void Game::openCreateSimMakeChild() {
    CreateSim& create = *createSim_;
    if (!create.editing || !lotLife_) {
        return;
    }
    std::optional<std::size_t> father, mother;
    for (std::size_t i = 0; i < create.members.size(); ++i) {
        const auto& look = create.members[i].state.look;
        if (create.members[i].state.pet) {
            continue;
        }
        if (look.age() == kAdult && look.gender() == kMale && !father) {
            father = i;
        } else if (look.age() == kAdult && look.gender() == kFemale && !mother) {
            mother = i;
        }
    }
    if (!father || !mother) {
        return;
    }
    create.makingChild = CreateSim::MakingChild{*father, *mother};
    create.events.raise(CreateSimEvent::CreateBaby, create.editing->sim.object);
    create.makeChild.open(screen_, create.window.root());
    showCreateSimMakeChild();
    drawCreateSimChildView(View::Father, true);
    drawCreateSimChildView(View::Mother, true);
    makeCreateSimChild();
}

void Game::showCreateSimMakeChild() {
    CreateSim& create = *createSim_;
    if (!create.makingChild || !create.editing) {
        return;
    }
    std::vector<CreateSimMakeChild::Parent> fathers, mothers;
    for (std::size_t i = 0; i < create.members.size(); ++i) {
        const auto& member = create.members[i];
        const auto& look = member.state.look;
        if (member.state.pet || look.age() != kAdult) {
            continue;
        }
        const std::string last = create.college ? look.lastName() : create.window.lastName();
        CreateSimMakeChild::Parent parent{i, last.empty() ? look.firstName() : look.firstName() + " " + last,
                                          member.portrait ? &*member.portrait : nullptr};
        (look.gender() == kMale ? fathers : mothers).push_back(std::move(parent));
    }
    const auto& child = create.editing->now.look;
    create.makeChild.setParents(screen_, fathers, mothers, create.makingChild->father, create.makingChild->mother);
    create.makeChild.setChild(screen_, child.age(), child.gender() == kFemale);
}

// Each mix starts again from the parents. The first mix after the panel opens draws the gender too.
void Game::makeCreateSimChild() {
    CreateSim& create = *createSim_;
    if (!create.makingChild || !create.editing || !lotLife_) {
        return;
    }
    auto& making = *create.makingChild;
    if (making.father >= create.members.size() || making.mother >= create.members.size()) {
        return;
    }
    auto& world = lotLife_->simulation().world();
    const auto* genetics = world.geneticsCatalog();
    if (genetics == nullptr) {
        ts2::diag::warnOnce("Make a Child: the genetics catalog isn't loaded");
        return;
    }
    const auto& father = create.members[making.father];
    const auto& mother = create.members[making.mother];
    auto& editing = *create.editing;
    auto& look = editing.now.look;
    const auto& outfits = lotLife_->outfitCatalog().get();
    if (std::exchange(making.drawGender, false)) {
        const bool male = std::uniform_int_distribution<int>(0, 1)(createSimRandom_) != 0;
        look.setGender(male ? kMale : kFemale, outfits);
    }
    const auto genesOf = [&](const CreateSim::Member& member) {
        const auto* saved = world.neighbor(member.sim.neighbor);
        const auto& shown = member.state.look;
        return ts2::sim::madeSimGenes(saved != nullptr ? saved->genes : ts2::sim::Genome{}, shown.skin(), shown.hairColour(),
                                      shown.eyeColour(), member.state.fromParents);
    };
    ts2::sim::FacePicks picks;
    ts2::sim::Genome genes = ts2::sim::childGenome(genesOf(father), genesOf(mother), *genetics, world.geneticsRandom(), &picks);
    const auto dataOf = [&](const CreateSim::Member& member) -> std::int16_t {
        if (const auto* object = world.find(member.sim.object); object != nullptr && object->personData.size() > kMixedData) {
            return object->personData[kMixedData];
        }
        const auto* saved = world.neighbor(member.sim.neighbor);
        return saved != nullptr && saved->personData.size() > kMixedData ? saved->personData[kMixedData] : 0;
    };
    const std::int16_t mixed = ts2::sim::mixedChildData(dataOf(father), dataOf(mother), world.geneticsRandom());
    const auto traitOf = [&](bool fromFather, std::size_t index) -> std::int16_t {
        const auto& person = (fromFather ? father : mother).state.person;
        const auto at = std::ranges::find(ts2::sim::kPersonalityTraits, index);
        return at != ts2::sim::kPersonalityTraits.end() ? person.traits[static_cast<std::size_t>(at - ts2::sim::kPersonalityTraits.begin())] : 0;
    };
    const ts2::sim::Personality personality = ts2::sim::childPersonality(traitOf, world.geneticsRandom(), false);

    const auto gene = [&](std::uint32_t number) {
        const auto it = genes.find(number);
        return it != genes.end() ? it->second.dominant : std::string();
    };
    if (const std::string skin = gene(ts2::sim::kSkinGene); !skin.empty()) {
        look.setSkin(skin, outfits);
    }
    ts2::scene::SimHead head;
    head.name = std::format("made child {} mix {}", editing.sim.neighbor, ++create.childMixes);
    head.faceShape = lotLife_->childFace(father.state.look, mother.state.look, picks, look.skin(), cheats_.faceBlendLimits);
    if (!head.faceShape) {
        ts2::diag::warnOnce("Make a Child: the child's face can't be blended");
    }
    const std::string eyes = gene(ts2::sim::kEyeGene), hair = gene(ts2::sim::kHairGene);
    head.eyes = eyes.empty() ? look.eyeColour() : eyes;
    head.hairColour = hair.empty() ? look.hairColour() : hair;
    head.overlays = {head.eyes};
    head.hairs = look.hairSlots();
    look.useHead(head, outfits);
    if (const std::string brows = ts2::scene::firstEyebrows(outfits, look.age(), look.gender(), look.faceHairTone(outfits)); !brows.empty()) {
        look.setFaceOverlays({head.eyes, brows});
    }
    look.randomize(ts2::scene::EditedSim::kHairs, outfits, lookRandom_);

    auto& person = editing.now.person;
    for (std::size_t i = 0; i < ts2::sim::kPersonalityTraits.size(); ++i) {
        const auto value = personality.find(ts2::sim::kPersonalityTraits[i]);
        person.traits[i] = value != personality.end() ? value->second : 0;
    }
    person.sign = ts2::sim::zodiacSign(personality);
    person.aspiration = 0;
    editing.now.fromParents = true;
    world.setNeighborGenes(editing.sim.neighbor, std::move(genes));
    if (auto* object = world.find(editing.sim.object); object != nullptr && object->personData.size() > kMixedData) {
        object->personData[kMixedData] = mixed;
    }
    if (auto* data = world.neighborPersonData(editing.sim.neighbor); data != nullptr && data->size() > kMixedData) {
        (*data)[kMixedData] = mixed;
    }
    ts2::sim::CreateSimLot(lotLife_->simulation(), create.college).setPerson(editing.sim, person);
    redrawCreateSimSim(ts2::sim::CreateSimEvent::Age);
    showCreateSimMakeChild();
    drawCreateSimChildView(View::Child, true);
}

// Choosing a colour makes both alleles of its gene that colour at once.
void Game::chooseCreateSimGene(std::uint32_t gene, const std::string& colour) {
    if (createSim_ && createSim_->editing) {
        chooseCreateSimGene(createSim_->editing->sim.neighbor, gene, colour);
    }
}

void Game::chooseCreateSimGene(std::int16_t neighbor, std::uint32_t gene, const std::string& colour) {
    if (!lotLife_ || colour.empty()) {
        return;
    }
    auto& world = lotLife_->simulation().world();
    const auto* saved = world.neighbor(neighbor);
    if (saved == nullptr) {
        return;
    }
    ts2::sim::Genome genes = saved->genes;
    const std::string shown = ts2::sim::dashedGuid(colour);
    genes[gene] = ts2::sim::Gene{shown, shown};
    if (gene == ts2::sim::kSkinGene) {
        genes[ts2::sim::kSkinAllelesGene] = genes[gene];
    }
    world.setNeighborGenes(neighbor, std::move(genes));
}

void Game::createSimMakeChildClicked(const CreateSimMakeChild::Click& click) {
    using Kind = CreateSimMakeChild::Click::Kind;
    CreateSim& create = *createSim_;
    if (!create.makingChild || !create.editing || !lotLife_) {
        return;
    }
    auto& making = *create.makingChild;
    auto& look = create.editing->now.look;
    const auto& outfits = lotLife_->outfitCatalog().get();
    switch (click.kind) {
    case Kind::Make: makeCreateSimChild(); break;
    case Kind::Father:
    case Kind::Mother: {
        const bool isFather = click.kind == Kind::Father;
        auto& parent = isFather ? making.father : making.mother;
        if (parent != click.value) {
            parent = click.value;
            drawCreateSimChildView(isFather ? View::Father : View::Mother, true);
            makeCreateSimChild();
        }
        showCreateSimMakeChild();
        break;
    }
    case Kind::Age:
        if (look.setAge(click.value, outfits)) {
            redrawCreateSimSim(kAgeChanged);
            drawCreateSimChildView(View::Child, true);
        }
        showCreateSimMakeChild();
        break;
    case Kind::Gender:
        if (look.setGender(click.value != 0 ? kFemale : kMale, outfits)) {
            redrawCreateSimSim(kGenderChanged);
            drawCreateSimChildView(View::Child, true);
        }
        showCreateSimMakeChild();
        break;
    case Kind::Accept:
        create.events.raise(CreateSimEvent::DoneCreateBaby, create.editing->sim.object);
        closeCreateSimMakeChild();
        break;
    case Kind::Cancel: askCreateSimCancel(true); break;
    default: break;
    }
}

void Game::drawCreateSimChildView(CreateSimMakeChild::View view, bool rebuild) {
    CreateSim& create = *createSim_;
    if (!create.makingChild || !create.editing || !lotLife_ || !create.makeChild.isOpen()) {
        return;
    }
    auto& making = *create.makingChild;
    const auto at = static_cast<std::size_t>(view);
    auto& kept = making.views[at];
    if (rebuild && kept) {
        dropViewSim(*kept);
        kept.reset();
    }
    if (!kept) {
        const std::size_t parent = view == View::Father ? making.father : making.mother;
        if (view != View::Child && parent >= create.members.size()) {
            return;
        }
        const auto& look = view == View::Child ? create.editing->now.look : create.members[parent].state.look;
        auto actor = lotLife_->addHeadPictureSim(lot_, look.age(), look.look(lotLife_->outfitCatalog().get()));
        if (!actor) {
            return;
        }
        kept = keepViewSim(std::move(*actor));
    }
    const auto [width, height] = create.makeChild.viewSize(screen_, view);
    if (width <= 0 || height <= 0) {
        return;
    }
    auto picture = app::drawSimView(lot_, renderer_, lotLife_->animations(), kept->actor, ts2::scene::simViewPose(kept->actor.age),
                                    static_cast<unsigned>(width), static_cast<unsigned>(height), making.turns[at], kept->hair);
    renderer_.show(lotShown());
    if (picture) {
        create.makeChild.setView(screen_, view, *picture);
    }
}

// Dragging a view turns its Sim 0.01 radians for every UI unit the pointer moves across.
bool Game::createSimMakeChildMouse(const ts2::platform::Event& e, int x, int y, float windowX, float windowY) {
    namespace pf = ts2::platform;
    CreateSim& create = *createSim_;
    if (!create.makingChild || !create.makeChild.isOpen()) {
        return false;
    }
    auto& making = *create.makingChild;
    constexpr float kTurnPerUnit = 0.01f;
    if (e.type == pf::Event::Type::MouseMotion && making.drag) {
        if (const int moved = x - making.drag->second; moved != 0) {
            making.turns[making.drag->first] += static_cast<float>(moved) * kTurnPerUnit;
            making.drag->second = x;
            drawCreateSimChildView(static_cast<View>(making.drag->first), false);
        }
        return true;
    }
    if (e.type == pf::Event::Type::MouseUp && e.button == pf::MouseButton::Left && making.drag) {
        making.drag.reset();
        pf::showCursor();
        if (pf::Window* window = pf::mouseFocus()) {
            window->warpMouse(making.dragFrom.first, making.dragFrom.second);
        }
        return true;
    }
    if (e.type == pf::Event::Type::MouseDown && e.button == pf::MouseButton::Left) {
        if (const auto view = create.makeChild.viewAt(screen_, x, y)) {
            making.drag = std::make_pair(static_cast<std::size_t>(*view), x);
            making.dragFrom = {windowX, windowY};
            pf::hideCursor();
            return true;
        }
    }
    return false;
}

void Game::closeCreateSimMakeChild() {
    CreateSim& create = *createSim_;
    if (create.makingChild) {
        for (auto& view : create.makingChild->views) {
            if (view) {
                dropViewSim(*view);
            }
        }
        if (create.makingChild->drag) {
            ts2::platform::showCursor();
        }
    }
    create.makingChild.reset();
    create.makeChild.close(screen_);
}

} // namespace app
