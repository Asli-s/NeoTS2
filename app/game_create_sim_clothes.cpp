#include "game.hpp"

#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kLookChanged = 1;
constexpr std::uint32_t kHuman = 1;

} // namespace

void Game::showCreateSimClothes() {
    if (!lotLife_ || !createSim_ || !createSim_->editing) {
        return;
    }
    const auto& look = createSim_->editing->now.look;
    const std::uint32_t age = look.age(), gender = look.gender();
    const auto key = std::make_pair(age, gender);
    const bool listsChanged = createSim_->clothesListsFor != key;
    createSim_->clothesListsFor = key;
    CreateSimClothes::Source source;
    if (listsChanged) {
        LotLife::AppearanceHairs sim;
        sim.age = age;
        sim.gender = gender;
        sim.species = kHuman;
        source.pieces = [this, sim](std::uint32_t category, std::uint32_t part) {
            return lotLife_ ? lotLife_->clothingPieces(sim, part, category) : std::vector<ts2::scenegraph::Link>{};
        };
        source.worn = [this](std::uint32_t category, std::uint32_t part) {
            return createSim_ && createSim_->editing ? createSim_->editing->now.look.clothes(category, part)
                                                     : std::vector<ts2::scenegraph::Link>{};
        };
        source.pictureOf = clothingPictures(age, gender);
        source.downloaded = [this](const auto& piece) { return lotLife_ && lotLife_->downloadedPart(piece); };
    }
    createSim_->window.clothes().setSim(screen_, std::move(source), listsChanged);
}

// A category picked is shown on the Sim but is no undo step.
void Game::editCreateSimClothes(const app::CreateSimClothes::Click& click) {
    if (!lotLife_ || !createSim_ || !createSim_->editing) {
        return;
    }
    auto& editing = *createSim_->editing;
    switch (click.kind) {
    case CreateSimClothes::Click::Kind::Wear:
        if (editing.now.look.wearClothing(click.piece, click.category, click.part, lotLife_->outfitCatalog().get())) {
            editing.history.push(editing.now, kLookChanged);
            redrawCreateSimSim(kLookChanged);
        }
        return;
    case CreateSimClothes::Click::Kind::Category:
        lotLife_->setMadeCategory(editing.sim.neighbor, click.category);
        redrawCreateSimSim(kLookChanged);
        return;
    case CreateSimClothes::Click::Kind::None: return;
    }
}

} // namespace app
