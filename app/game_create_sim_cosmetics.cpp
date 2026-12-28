#include "game.hpp"

#include <algorithm>
#include <functional>
#include <memory>
#include <tuple>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kLookChanged = 1;
constexpr std::uint32_t kHuman = 1;

// Create a Sim offers the pieces of the game's own collection, whoever owns them, and puts them on the
// Sim being made, which `edited` gives.
JewelryPage::Source madeJewelrySource(JewelryPage::Source source, const LotLife::AppearanceHairs& sim, LotLife& lotLife,
                                      std::function<ts2::scene::EditedSim*()> edited) {
    source.piecesOf = [&lotLife, sim](const std::vector<std::uint32_t>& bins, std::uint32_t category) {
        std::vector<JewelryPage::Piece> pieces;
        for (const auto& [o, key] : lotLife.madeSimJewelry(sim, bins, category)) {
            pieces.push_back({{o.family, o.product, o.icon, o.subtype, o.bin, o.mesh, o.downloaded}, key});
        }
        return pieces;
    };
    source.wear = [&lotLife, edited](ts2::scene::JewelryLists& lists, std::uint32_t outfits, std::uint32_t bin,
                                     const std::optional<ts2::scenegraph::Link>& piece) {
        if (auto* look = edited()) {
            look->wearJewelry(outfits, bin, piece, lotLife.outfitCatalog().get());
            lists = look->jewelry();
        }
    };
    const auto offered = lotLife.jewelryBins(sim);
    for (std::size_t i = 0; i < JewelryPage::kPlaceCount; ++i) {
        source.hasPlace[i] = std::ranges::any_of(JewelryPage::binsOf(i), [&](std::uint32_t bin) { return offered.contains(bin); });
    }
    return source;
}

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
    sim.skin = look.skin();
    const std::string faceTone = look.faceHairTone(lotLife_->outfitCatalog().get());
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
    offered[static_cast<std::size_t>(Part::Jewelry)] = !lotLife_->jewelryBins(sim).empty();
    auto key = std::make_tuple(sim.age, sim.gender, sim.skin, faceTone);
    const bool listsChanged = createSim_->faceListsFor != key;
    createSim_->faceListsFor = std::move(key);
    auto& page = createSim_->window.cosmetics();
    const bool rebuilt = listsChanged || look.faceOverlays() != page.worn();
    page.setSim(screen_, rebuilt ? overlaySource(std::make_shared<const LotLife::AppearanceHairs>(sim)) : OverlayRows::Source{},
                look.faceOverlays(), faceTone, offered, listsChanged);
    page.setJewelry(screen_, listsChanged ? madeJewelrySource(jewelrySource(std::make_shared<const LotLife::AppearanceHairs>(sim)), sim, *lotLife_,
                                                              [this] { return createSim_ && createSim_->editing ? &createSim_->editing->now.look : nullptr; })
                                          : JewelryPage::Source{},
                    look.jewelry(), listsChanged);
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
