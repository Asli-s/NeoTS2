#include "game.hpp"
#include "game_shared.hpp"

#include "content/downloads.hpp"
#include "sim/genetics.hpp"

#include <algorithm>
#include <utility>

namespace app {

// Create a Sim's Delete Custom Content button, for what is picked on the open page. The pages show it
// only while that comes from a package of Downloads.
bool Game::askCreateSimItemDelete(int window) {
    constexpr std::uint32_t kDeleteButton = 0x2CFD6FDC;
    if (!lotLife_ || !createSim_ || !createSim_->editing || window < 0 || screen_.id(window) != kDeleteButton) {
        return false;
    }
    CreateSim& create = *createSim_;
    auto& pages = create.window;
    std::filesystem::path file;
    if (const auto piece = pages.clothes().toDelete(screen_, window)) {
        file = lotLife_->deletablePackage(*piece);
    } else if (const auto hair = pages.hair().hairToDelete(screen_, window)) {
        file = lotLife_->deletablePackage(*hair);
    } else if (const auto eyes = pages.hair().eyeToDelete(screen_, window)) {
        file = lotLife_->deletableOverlay(*eyes);
    } else if (const auto overlay = pages.cosmetics().toDelete(screen_, window)) {
        file = lotLife_->deletableOverlay(*overlay);
    } else if (const auto head = pages.headBin().toDelete(screen_, window); head && *head < create.heads.size()) {
        file = create.heads[*head].package;
    } else if (const auto sim = pages.simBin().toDelete(screen_, window); sim && *sim < create.simBinSims.size()) {
        file = create.simBinSims[*sim].package;
    } else if (const auto skin = pages.skinBin().toDelete(screen_, window); skin && *skin < create.skinBinTones.size()) {
        file = lotLife_->deletableSkin(create.skinBinTones[*skin].family);
    }
    if (file.empty()) {
        return true;
    }
    constexpr std::uint32_t kTexts = 0x7F549C7F, kUiText = 0x7FA7DC7C;
    constexpr std::uint32_t kTitle = 0x008C0017, kQuestion = 0x008C0018, kYesText = 0x008E0003, kNoText = 0x008E0004;  // string ids, leakcheck: ok
    create.asking = CreateSim::Asking::DeleteItem;
    create.itemToDelete = file;
    pages.leaveNames(screen_);
    createSimAsk_.open(screen_, uiWidth_, uiHeight_, data_.text(kTexts, kTitle), data_.text(kTexts, kQuestion),
                       {{kYesButton, data_.text(kUiText, kYesText)}, {kNoButton, data_.text(kUiText, kNoText)}});
    return true;
}

// The whole package goes. Every Sim of the household being made that wore something of it wears one of
// the game's instead.
void Game::deleteCreateSimItem() {
    const auto file = std::exchange(createSim_->itemToDelete, {});
    if (!lotLife_ || !createSim_->editing || file.empty() || !ts2::content::deleteDownload(file)) {
        return;
    }
    const auto gone = lotLife_->dropDownload(file);
    if (!gone.empty()) {
        dropCreateSimParts(gone);
    }
    relistCreateSimPages(file);
}

void Game::dropCreateSimParts(const std::vector<ts2::scene::CatalogPart>& gone) {
    constexpr std::uint32_t kLookChanged = 1, kHairChanged = 8, kSkinChanged = 0x10;
    CreateSim& create = *createSim_;
    const auto& catalog = lotLife_->outfitCatalog().get();
    const auto& clothing = lotLife_->clothing();
    // What changed, or 0.
    const auto drop = [&](const ts2::sim::CreateSimLot::Made& sim, ts2::scene::EditedSim& look) -> std::uint32_t {
        const std::string skin = look.skin(), hair = look.hairColour(), eyes = look.eyeColour();
        const auto slots = look.hairSlots();
        if (!look.dropParts(gone, catalog, clothing)) {
            return 0;
        }
        std::uint32_t changed = kLookChanged;
        if (look.skin() != skin) {
            chooseCreateSimGene(sim.neighbor, ts2::sim::kSkinGene, look.skin());
            changed |= kSkinChanged;
        }
        if (look.hairColour() != hair) {
            chooseCreateSimGene(sim.neighbor, ts2::sim::kHairGene, look.hairColour());
        }
        if (look.eyeColour() != eyes) {
            chooseCreateSimGene(sim.neighbor, ts2::sim::kEyeGene, look.eyeColour());
        }
        return look.hairSlots() != slots ? changed | kHairChanged : changed;
    };
    auto& editing = *create.editing;
    for (std::size_t i = 0; i < create.members.size(); ++i) {
        auto& member = create.members[i];
        if (drop(member.sim, member.state.look) == 0 || editing.member == i) {
            continue;
        }
        lotLife_->setMadeLook(member.sim.neighbor, member.state.look.look(catalog));
        lotLife_->remakeSim(lot_, member.sim.object);
        member.portraitDue = true;
    }
    editing.history.changeAll([&](CreateSim::SimState& state) { state.look.dropParts(gone, catalog, clothing); });
    if (const std::uint32_t changed = drop(editing.sim, editing.now.look)) {
        redrawCreateSimSim(changed);
    }
    if (std::ranges::any_of(gone, [&](const auto& p) { return p.family == create.skinBinStart; })) {
        create.skinBinStart = ts2::scene::catalogGuid(editing.now.look.skin());
    }
}

// What is left stays on the page it was on.
void Game::relistCreateSimPages(const std::filesystem::path& deleted) {
    CreateSim& create = *createSim_;
    auto& pages = create.window;
    for (auto [sims, bin] : {std::pair{&create.heads, &pages.headBin()}, std::pair{&create.simBinSims, &pages.simBin()}}) {
        for (std::size_t i = sims->size(); i-- > 0;) {
            if ((*sims)[i].package == deleted) {
                sims->erase(sims->begin() + static_cast<std::ptrdiff_t>(i));
                bin->remove(screen_, i);
            }
        }
    }
    const auto& tones = lotLife_->outfitCatalog().get().skinTones;
    for (std::size_t i = create.skinBinTones.size(); i-- > 0;) {
        if (std::ranges::none_of(tones, [&](const auto& t) { return t.key == create.skinBinTones[i].key; })) {
            create.skinBinTones.erase(create.skinBinTones.begin() + static_cast<std::ptrdiff_t>(i));
            pages.skinBin().remove(screen_, i);
        }
    }
    pages.clothes().relist(screen_);
    pages.cosmetics().relist();
    pages.hair().relist();
    create.hairShownFor.reset();
    showCreateSimSim();
}

} // namespace app
