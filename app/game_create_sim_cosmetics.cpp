#include "game.hpp"

#include <memory>
#include <tuple>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kLookChanged = 1;
constexpr std::uint32_t kHuman = 1;

} // namespace

void Game::showCreateSimFace() {
    if (!lotLife_ || !createSim_ || !createSim_->editing) {
        return;
    }
    const auto& look = createSim_->editing->now.look;
    LotLife::AppearanceHairs sim;
    sim.age = look.age();
    sim.gender = look.gender();
    sim.species = kHuman;
    sim.tone = look.hairColour();
    const std::string faceTone = look.faceHairTone();
    // The tabs are in the mirror dialog's order: hair, jewelry, makeup, glasses, costume makeup,
    // eyebrows, stubble, beards.
    const auto tabs = lotLife_->appearanceTabs(sim);
    using Part = CreateSimCosmetics::Part;
    std::array<bool, CreateSimCosmetics::kPartCount> offered{};
    offered[static_cast<std::size_t>(Part::Eyebrows)] = tabs[5];
    offered[static_cast<std::size_t>(Part::Glasses)] = tabs[3];
    offered[static_cast<std::size_t>(Part::Makeup)] = tabs[2];
    offered[static_cast<std::size_t>(Part::CostumeMakeup)] = tabs[4];
    offered[static_cast<std::size_t>(Part::Stubble)] = tabs[6];
    offered[static_cast<std::size_t>(Part::FacialHair)] = tabs[7];
    auto key = std::make_tuple(sim.age, sim.gender, faceTone);
    const bool listsChanged = createSim_->faceListsFor != key;
    createSim_->faceListsFor = std::move(key);
    auto& page = createSim_->window.cosmetics();
    const bool rebuilt = listsChanged || look.faceOverlays() != page.worn();
    page.setSim(screen_, rebuilt ? overlaySource(std::make_shared<const LotLife::AppearanceHairs>(sim)) : OverlayRows::Source{},
                look.faceOverlays(), faceTone, offered, listsChanged);
    // The face's overlays need not hold the eye colour.
    auto& eyes = createSim_->window.hair();
    std::vector<std::string> eyeWorn = look.faceOverlays();
    if (!look.eyeColour().empty() && std::ranges::find(eyeWorn, look.eyeColour()) == eyeWorn.end()) {
        eyeWorn.push_back(look.eyeColour());
    }
    const bool eyesRebuilt = listsChanged || eyeWorn != eyes.eyeWorn();
    eyes.setEyes(screen_, eyesRebuilt ? overlaySource(std::make_shared<const LotLife::AppearanceHairs>(sim)) : OverlayRows::Source{},
                 std::move(eyeWorn), faceTone, eyesRebuilt);
}

void Game::editCreateSimFace() {
    if (!createSim_ || !createSim_->editing) {
        return;
    }
    auto& editing = *createSim_->editing;
    if (editing.now.look.setFaceOverlays(createSim_->window.cosmetics().worn())) {
        editing.history.push(editing.now, kLookChanged);
        redrawCreateSimSim(kLookChanged);
    }
}

} // namespace app
