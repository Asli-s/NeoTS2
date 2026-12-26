#include "game.hpp"
#include "pack_marks.hpp"

#include "sim/genetics.hpp"

#include <memory>
#include <tuple>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kHairChanged = 8;
constexpr std::uint32_t kHuman = 1;

} // namespace

// Filled anew only when the Sim's hairs differ from what it last showed, so a pick keeps its page.
void Game::showCreateSimHair() {
    if (!lotLife_ || !createSim_ || !createSim_->editing) {
        return;
    }
    const auto& look = createSim_->editing->now.look;
    auto shown = std::make_tuple(look.age(), look.gender(), look.hairColour(), look.hairSlots());
    if (createSim_->hairShownFor == shown) {
        return;
    }
    createSim_->hairShownFor = std::move(shown);
    auto sim = std::make_shared<LotLife::AppearanceHairs>();
    sim->age = look.age();
    sim->gender = look.gender();
    sim->species = kHuman;
    sim->tone = look.hairColour();
    sim->data = look.look(lotLife_->outfitCatalog().get()).data;
    sim->slots = look.hairSlots();
    HairComponent::Source source;
    source.hairsOf = [this, sim](const std::string& tone, bool onlyTone, std::uint32_t category) {
        return lotLife_ ? lotLife_->appearanceHairs(*sim, tone, onlyTone, category) : std::vector<ts2::scenegraph::Link>{};
    };
    source.pictureOf = [this, age = sim->age, gender = sim->gender](const auto& hair) { return drawHairPicture(age, gender, hair); };
    source.product = [this](const auto& hair) { return lotLife_ ? lotLife_->pieceMark(hair) : kNoPackMark; };
    source.toneOf = [this](const auto& hair) { return lotLife_ ? lotLife_->hairTone(hair) : std::string(); };
    source.deletable = [this](const auto& hair) { return lotLife_ && !lotLife_->deletablePackage(hair).empty(); };
    source.outfitHair = [this, sim](const auto& hair, std::uint32_t category, const std::string& tone, bool customTones) {
        return lotLife_ ? lotLife_->outfitHair(*sim, hair, category, tone, customTones) : std::nullopt;
    };
    source.hasOutfit = outfitsWithClothes(*sim);
    createSim_->window.hair().setHairs(screen_, sim->tone, sim->slots, std::move(source));
}

void Game::editCreateSimHair() {
    if (!lotLife_ || !createSim_ || !createSim_->editing) {
        return;
    }
    auto& editing = *createSim_->editing;
    auto& page = createSim_->window.hair();
    constexpr std::uint32_t kLookChanged = 1;
    // A new eye colour tells the scripts nothing.
    if (const auto eyes = page.takeEyeColour()) {
        chooseCreateSimGene(ts2::sim::kEyeGene, eyes->family);
        if (eyes->family != editing.now.look.eyeColour() && editing.now.look.setEyeColour(eyes->family, eyes->overlays)) {
            editing.history.push(editing.now, kLookChanged);
            redrawCreateSimSim(kLookChanged);
        }
        return;
    }
    // Another outfit's hair shows on the Sim wearing it, which is no undo step.
    if (const auto outfit = page.takeOutfitShown()) {
        lotLife_->setMadeCategory(editing.sim.neighbor, *outfit);
        redrawCreateSimSim(kLookChanged);
        if (page.faceSliders() == nullptr) {
            return;
        }
    }
    if (const auto preset = page.takePresetPick()) {
        pickCreateSimFacePreset(*preset);
        return;
    }
    if (const auto change = page.takeFaceChange()) {
        editCreateSimFace(*change);
        return;
    }
    if (page.faceSliders() != nullptr) {
        showCreateSimFaceSliders();
        return;
    }
    if (ts2::scene::catalogGuid(page.hairTone()) != ts2::scene::catalogGuid(editing.now.look.hairColour())) {
        chooseCreateSimGene(ts2::sim::kHairGene, page.hairTone());
    }
    if (editing.now.look.setHairs(page.hairTone(), page.hairSlots(), lotLife_->outfitCatalog().get())) {
        const auto& look = editing.now.look;
        createSim_->hairShownFor = std::make_tuple(look.age(), look.gender(), look.hairColour(), look.hairSlots());
        editing.history.push(editing.now, kHairChanged);
        redrawCreateSimSim(kHairChanged);
    }
}

} // namespace app
