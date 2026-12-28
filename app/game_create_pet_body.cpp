#include "game.hpp"
#include "pet_coat_layers.hpp"

#include "scene/sims.hpp"
#include "sim/pet_look_edit.hpp"

#include <algorithm>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace app {

namespace {

constexpr std::uint32_t kShapeChanged = 1, kColoursChanged = 0x800;
constexpr std::uint32_t kEars = 0, kTail = 1;

std::uint32_t markedProduct(const ts2::scene::pet::PetRecord& option) {
    const auto creator = option.properties.find("creator");
    const bool made = creator != option.properties.end() && ts2::scene::madeByPlayer(creator->second);
    return made ? 0 : ts2::propset::number(option.properties, "product");
}

} // namespace

void Game::showCreateSimPetBody() {
    auto& body = createSim_->window.petPages().body();
    if (!lotLife_ || !createSim_->editing || !createSim_->editing->now.pet || !body.isOpen(screen_)) {
        return;
    }
    const auto& pet = *createSim_->editing->now.pet;
    const auto who = ts2::sim::petWearer(pet);
    const auto steps = ts2::sim::petSteps(pet.look);
    if (auto* sliders = body.sliders()) {
        std::vector<FaceSliderComponent::Item> items;
        for (const auto& s : lotLife_->petSliders(static_cast<std::uint32_t>(sliders->part()), who, pet.look)) {
            items.push_back({s.family, s.negativeLimit, s.positiveLimit, s.images, ts2::sim::petSliderValue(steps, s.family), s.enabled, s.tips});
        }
        sliders->setItems(screen_, std::move(items));
    }
    if (auto* shapes = body.shapes()) {
        std::vector<FacePresetComponent::Item> items;
        for (const auto& family : lotLife_->petBaseShapes(who)) {
            items.push_back({family, ts2::sim::baseShapeWeight(steps, family, shapes->regions())});
        }
        auto& pictures = createSim_->shapePictures[{who.species, shapes->pictureRegion()}];
        if (!pictures) {
            pictures = petShapePictures(who.species, shapes->pictureRegion());
        }
        shapes->setItems(screen_, std::move(items), pictures);
    }
    switch (body.tiles()) {
    case CreatePetBody::Tiles::Eyes: {
        const auto eyes = ts2::sim::petEyes(pet.look);
        body.showEyes(screen_, {ts2::scene::catalogGuid(eyes.right), eyes.left.empty() ? std::string() : ts2::scene::catalogGuid(eyes.left)});
        break;
    }
    case CreatePetBody::Tiles::Ears:
    case CreatePetBody::Tiles::Tail: {
        const auto family = ts2::sim::bodyOption(pet.look, body.tiles() == CreatePetBody::Tiles::Ears ? kEars : kTail);
        body.showTiles(screen_, family.empty() ? std::vector<std::string>{} : catalogFamilies({family}));
        break;
    }
    case CreatePetBody::Tiles::Fur: body.showTiles(screen_, catalogFamilies(ts2::sim::furPieces(pet.look))); break;
    case CreatePetBody::Tiles::None: body.showCoatShape(screen_, ts2::sim::coatShape(pet.look)); break;
    }
}

CreatePetBody::TileSources Game::petTileSources(const ts2::scene::pet::Wearer& who) {
    CreatePetBody::TileSources sources;
    sources[0] = petOverlaySource(who, std::nullopt);
    for (const std::uint32_t option : {kEars, kTail}) {
        auto& source = sources[1 + option];
        source.overlaysOf = [this, who, option](const auto&, const auto&, const auto&) {
            std::vector<OverlayRows::Choice> choices;
            for (const auto* record : lotLife_->petBodyOptions(who, option)) {
                OverlayRows::Choice choice;
                choice.family = ts2::scene::catalogGuid(record->properties.at("family"));
                choice.product = markedProduct(*record);
                choices.push_back(std::move(choice));
            }
            return choices;
        };
        source.pictureOf = [pictures = petOptionPictures(who.species, option)](const OverlayRows::Choice& choice, const std::string&) {
            return pictures(choice.family);
        };
    }
    auto& fur = sources[3];
    fur = petOverlaySource(who, std::nullopt);
    const auto place = [](std::uint32_t subtype, std::uint32_t bin) { return subtype << 16 | bin; };
    fur.overlaysOf = [this, who, place](const auto& subtypes, const auto& bins, const auto&) {
        const auto& pet = createSim_->editing->now.pet;
        const std::uint32_t parts = pet ? lotLife_->petParts(pet->look) : 0;
        std::vector<OverlayRows::Choice> choices;
        for (const auto& piece : lotLife_->petOverlays(who, std::nullopt, subtypes, bins)) {
            OverlayRows::Choice choice;
            choice.family = piece.part->family;
            choice.product = ts2::scene::markedProduct(*piece.part);
            choice.subtype = piece.part->subtype;
            choice.bin = place(piece.part->subtype, piece.part->bin);
            choice.disabled = (piece.parts & parts) == 0;
            choices.push_back(std::move(choice));
        }
        return choices;
    };
    fur.binOf = [this, place](const std::string& family) -> std::optional<std::uint32_t> {
        const auto* part = lotLife_->petOverlayOf(family);
        return part != nullptr ? std::optional(place(part->subtype, part->bin)) : std::nullopt;
    };
    return sources;
}

void Game::takeCreateSimPetTiles(CreatePetBody& body) {
    auto& editing = *createSim_->editing;
    auto& look = editing.now.pet->look;
    const auto dashed = [](const std::string& family) { return family.empty() ? family : ts2::scene::dashedGuid(family); };
    std::uint32_t changed = 0;
    if (const auto eyes = body.takeEyes()) {
        ts2::sim::setPetEyes(look, {dashed(eyes->right), dashed(eyes->left)});
        changed = kColoursChanged;
    }
    if (const auto pick = body.takeTiles()) {
        std::vector<std::string> families;
        std::ranges::transform(pick->worn, std::back_inserter(families), dashed);
        if (pick->tiles == CreatePetBody::Tiles::Fur) {
            ts2::sim::setFurPieces(look, families);
        } else if (!families.empty()) {
            ts2::sim::setBodyOption(look, pick->tiles == CreatePetBody::Tiles::Ears ? kEars : kTail, families.front());
        }
        changed = kShapeChanged;
    }
    if (const auto shape = body.takeCoatShape()) {
        ts2::sim::setCoatShape(look, *shape);
        changed = kShapeChanged;
    }
    if (changed != 0) {
        editing.history.push(editing.now, changed);
        redrawCreateSimSim(changed);
    }
}

void Game::changeCreateSimPetSteps(const std::vector<ts2::sim::PetStep>& steps) {
    auto& editing = *createSim_->editing;
    ts2::sim::setPetSteps(editing.now.pet->look, steps);
    editing.history.push(editing.now, kShapeChanged);
    redrawCreateSimSim(kShapeChanged);
}

void Game::updateCreateSimPetBody() {
    auto& body = createSim_->window.petPages().body();
    auto& editing = *createSim_->editing;
    for (const auto& [event, place] : body.takeEvents()) {
        createSim_->events.raise(event, editing.sim.object, place);
    }
    if (body.takeLeft()) {
        auto& look = editing.now.pet->look;
        auto steps = ts2::sim::petSteps(look);
        const auto before = steps.size();
        ts2::sim::endRegions(steps);
        if (steps.size() != before) {
            ts2::sim::setPetSteps(look, steps);
            showCreateSimPet();
        }
    }
    if (body.takeViewOpened()) {
        showCreateSimPetBody();
    }
    if (const auto pick = body.takePick(); pick && body.shapes() != nullptr) {
        constexpr float kNudge = 0.1f;
        auto steps = ts2::sim::petSteps(editing.now.pet->look);
        if (ts2::sim::addBaseShape(steps, pick->family, body.shapes()->regions(), pick->nudge ? kNudge : 1.0f)) {
            changeCreateSimPetSteps(steps);
        } else {
            showCreateSimPetBody();
        }
    }
    takeCreateSimPetTiles(body);
    if (const auto change = body.takeChange()) {
        auto steps = ts2::sim::petSteps(editing.now.pet->look);
        if (const float delta = change->value - ts2::sim::petSliderValue(steps, change->family); delta != 0) {
            ts2::sim::addPetSlider(steps, change->family, delta);
            changeCreateSimPetSteps(steps);
        }
    }
}

} // namespace app
