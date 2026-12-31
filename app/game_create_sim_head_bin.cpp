#include "game.hpp"

#include "content/downloads.hpp"
#include "formats/image.hpp"
#include "formats/resource_types.hpp"
#include "sim/genetics.hpp"

#include <cstdio>
#include <memory>
#include <set>
#include <tuple>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kLookChanged = 1, kHairChanged = 8, kBuildChanged = 0x80;

} // namespace

void Game::nameCreateSimTemplates(const std::vector<ts2::scene::SimTemplate>& templates, CreateSimHeadBin::Source& source) {
    for (const auto& t : templates) {
        char name[16];
        std::snprintf(name, sizeof name, "%08x", static_cast<unsigned>(t.ageData.group));
        source.heads.push_back(name);
        source.downloaded.push_back(t.downloaded);
        source.products.push_back(ts2::scene::markedProduct(t));
    }
}

void Game::showCreateSimHeadBin() {
    if (!lotLife_ || !createSim_ || !createSim_->editing) {
        return;
    }
    const auto& look = createSim_->editing->now.look;
    auto key = std::make_tuple(look.age(), look.gender(), look.skin());
    const bool listsChanged = createSim_->headsFor != key;
    CreateSimHeadBin::Source source;
    if (listsChanged) {
        createSim_->headsFor = std::move(key);
        createSim_->heads = createSimTemplates(CreateSimWindow::StripPage::Heads);
        nameCreateSimTemplates(createSim_->heads, source);
        source.pictureOf = [this](std::size_t i) -> std::optional<ts2::tga::Pixels> {
            if (!lotLife_ || !createSim_ || !createSim_->editing || i >= createSim_->heads.size()) {
                return std::nullopt;
            }
            const auto head = ts2::scene::readSimHead(createSim_->heads[i]);
            if (!head) {
                return std::nullopt;
            }
            auto sim = createSim_->editing->now.look;
            const auto& catalog = lotLife_->outfitCatalog().get();
            sim.useHead(*head, catalog);
            return drawHeadPicture(sim.age(), sim.look(catalog));
        };
        source.worn = [this] {
            return createSim_ && createSim_->editing ? createSim_->editing->now.look.headName() : std::string();
        };
    }
    createSim_->window.headBin().setSim(screen_, std::move(source), listsChanged);
}

// The Sim bin lists every skin tone.
void Game::showCreateSimSimBin() {
    if (!lotLife_ || !createSim_ || !createSim_->editing) {
        return;
    }
    const auto& look = createSim_->editing->now.look;
    auto key = std::make_pair(look.age(), look.gender());
    const bool listsChanged = createSim_->simBinFor != key;
    CreateSimHeadBin::Source source;
    if (listsChanged) {
        createSim_->simBinFor = key;
        createSim_->simBinSims = createSimTemplates(CreateSimWindow::StripPage::Sims);
        nameCreateSimTemplates(createSim_->simBinSims, source);
        source.pictureOf = [this](std::size_t i) -> std::optional<ts2::tga::Pixels> {
            if (!lotLife_ || !createSim_ || !createSim_->editing || i >= createSim_->simBinSims.size()) {
                return std::nullopt;
            }
            const auto head = ts2::scene::readSimHead(createSim_->simBinSims[i]);
            if (!head) {
                return std::nullopt;
            }
            auto sim = createSim_->editing->now.look;
            const auto& catalog = lotLife_->outfitCatalog().get();
            sim.useSim(*head, catalog);
            return drawWholeSimPicture(sim.age(), sim.look(catalog));
        };
        source.worn = [this] {
            return createSim_ && createSim_->editing ? createSim_->editing->now.look.headName() : std::string();
        };
    }
    createSim_->window.simBin().setSim(screen_, std::move(source), listsChanged);
}

void Game::editCreateSimFromBin(std::size_t i) {
    if (!lotLife_ || !createSim_ || !createSim_->editing || i >= createSim_->simBinSims.size()) {
        return;
    }
    const auto head = ts2::scene::readSimHead(createSim_->simBinSims[i]);
    if (!head) {
        return;
    }
    auto& editing = *createSim_->editing;
    constexpr std::uint32_t kSkinChanged = 0x10;
    std::uint32_t changed = editing.now.look.useSim(*head, lotLife_->outfitCatalog().get()) ? kLookChanged | kHairChanged | kSkinChanged : 0;
    if (head->fat && setCreateSimBuild(*head->fat)) {
        changed |= kLookChanged | kBuildChanged;
    }
    if (changed != 0) {
        redrawCreateSimSim(changed);
        createSim_->simBinPicked = true;
        createSim_->events.raise(ts2::sim::CreateSimEvent::UsedSimBin, editing.sim.object);
    }
}

void Game::closeCreateSimSimBin(bool accept) {
    if (!createSim_ || !createSim_->editing) {
        return;
    }
    auto& editing = *createSim_->editing;
    if (!std::exchange(createSim_->simBinPicked, false)) {
        return;
    }
    constexpr std::uint32_t kSimTaken = 0xBB9, kEverythingChanged = ~0u;
    editing.history.push(editing.now, accept ? kSimTaken : kEverythingChanged);
    if (accept) {
        showCreateSimSim();
        return;
    }
    if (auto step = editing.history.takeBack()) {
        editing.now = std::move(step->state);
        showCreateSimPerson();
        redrawCreateSimSim(step->changed);
    }
}

void Game::editCreateSimHead(std::size_t i) {
    if (!lotLife_ || !createSim_ || !createSim_->editing || i >= createSim_->heads.size()) {
        return;
    }
    const auto head = ts2::scene::readSimHead(createSim_->heads[i]);
    if (!head) {
        return;
    }
    auto& editing = *createSim_->editing;
    std::uint32_t changed = editing.now.look.useHead(*head, lotLife_->outfitCatalog().get()) ? kLookChanged | kHairChanged : 0;
    // Counts as a new look too, so that undo draws the Sim again.
    if (head->fat && setCreateSimBuild(*head->fat)) {
        changed |= kLookChanged | kBuildChanged;
    }
    if (changed != 0) {
        editing.history.push(editing.now, changed);
        redrawCreateSimSim(changed);
        createSim_->events.raise(ts2::sim::CreateSimEvent::UsedHeadBin, editing.sim.object);
    }
}

// The custom skins panel lists the skin tones with a "creator" GUID that fit the Sim's age and
// gender. Each one's picture is the image with its property set's group and instance.
void Game::showCreateSimSkinBin() {
    if (!lotLife_ || !createSim_ || !createSim_->editing) {
        return;
    }
    const auto& look = createSim_->editing->now.look;
    const auto key = std::make_pair(look.age(), look.gender());
    const bool listsChanged = createSim_->skinBinFor != key;
    CreateSimHeadBin::Source source;
    if (listsChanged) {
        createSim_->skinBinFor = key;
        createSim_->skinBinTones.clear();
        constexpr std::uint32_t kHuman = 1;
        const std::string noMaker = ts2::scene::catalogGuid("00000000-0000-0000-0000-000000000000");
        std::set<std::string> listed;
        for (const auto& tone : lotLife_->outfitCatalog().get().skinTones) {
            if (tone.creator.empty() || tone.creator == noMaker || tone.family.empty() || !(tone.species & kHuman) || !(tone.age & look.age()) ||
                !(tone.gender & look.gender()) || !ts2::content::customContentAllowed() || !listed.insert(tone.family).second) {
                continue;
            }
            createSim_->skinBinTones.push_back(tone);
            source.heads.push_back(tone.family);
            source.downloaded.push_back(tone.downloaded);
            source.names.push_back(tone.name);
        }
        source.pictureOf = [this](std::size_t i) -> std::optional<ts2::tga::Pixels> {
            if (!createSim_ || i >= createSim_->skinBinTones.size()) {
                return std::nullopt;
            }
            const auto& tone = createSim_->skinBinTones[i].key;
            const auto bytes = assets_.get()->byKey({ts2::types::kImage, tone.group, tone.instance, 0});
            return bytes ? ts2::image::decode(*bytes) : std::nullopt;
        };
        source.worn = [this] {
            return createSim_ && createSim_->editing ? ts2::scene::catalogGuid(createSim_->editing->now.look.skin()) : std::string();
        };
    }
    createSim_->window.setCustomSkins(screen_, !createSim_->skinBinTones.empty());
    createSim_->window.skinBin().setSim(screen_, std::move(source), listsChanged);
}

void Game::editCreateSimSkin(std::size_t i) {
    if (!lotLife_ || !createSim_ || !createSim_->editing || i >= createSim_->skinBinTones.size()) {
        return;
    }
    auto& editing = *createSim_->editing;
    constexpr std::uint32_t kSkinChanged = 0x10;
    chooseCreateSimGene(ts2::sim::kSkinGene, createSim_->skinBinTones[i].family);
    if (editing.now.look.setSkin(createSim_->skinBinTones[i].family, lotLife_->outfitCatalog().get())) {
        redrawCreateSimSim(kSkinChanged);
    }
}

void Game::closeCreateSimSkinBin(bool accept) {
    if (!lotLife_ || !createSim_ || !createSim_->editing) {
        return;
    }
    auto& editing = *createSim_->editing;
    constexpr std::uint32_t kSkinChanged = 0x10;
    const bool changed = ts2::scene::catalogGuid(editing.now.look.skin()) != createSim_->skinBinStart;
    if (changed && accept) {
        editing.history.push(editing.now, kSkinChanged);
        showCreateSimSim();
    } else if (changed && editing.now.look.setSkin(createSim_->skinBinStart, lotLife_->outfitCatalog().get())) {
        redrawCreateSimSim(kSkinChanged);
    }
}

} // namespace app
