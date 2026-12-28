#include "game.hpp"
#include "lot_life.hpp"
#include "portraits.hpp"

#include "content/downloads.hpp"
#include "diag/log.hpp"
#include "formats/propset.hpp"
#include "sim/pet_file.hpp"

#include <algorithm>
#include <utility>

namespace app {

// A mirror's "Change Your Pet's Appearance" (Dialog type 0x3B).
void Game::updatePetLook() {
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.petLookAsked();
    if (asked == nullptr) {
        closePetLook();
        return;
    }
    if (petLook_.window.isOpen()) {
        petLook_.window.update(screen_);
        return;
    }
    if (dialogOpen()) {
        return;
    }
    auto source = petLookSource(asked->pet);
    if (!source || !petLook_.window.open(screen_, uiWidth_, uiHeight_, std::move(*source))) {
        ts2::diag::warnOnce("Change Your Pet's Appearance: the pet's look or the UI script can't be read, the pet stays as it is");
        dropPetLookSim();
        world.answerPetLook(false);
        return;
    }
    endCameraDrag();
    petLook_.pausedBefore = lotLife_->paused();
    lotLife_->setPaused(true);
}

OverlayRows::Source Game::petOverlaySource(const ts2::scene::pet::Wearer& wearer, std::optional<std::uint32_t> household) {
    OverlayRows::Source overlays;
    overlays.overlaysOf = [this, wearer, household](const auto& subtypes, const auto& bins, const auto&) {
        constexpr std::uint32_t kMeshOverlay = 0x0C1FE246;
        std::vector<OverlayRows::Choice> choices;
        for (const auto& [part, icon, parts] : lotLife_->petOverlays(wearer, household, subtypes, bins)) {
            choices.push_back({part->family, ts2::scene::markedProduct(*part), icon, part->subtype, part->bin, part->key.type == kMeshOverlay, part->downloaded});
        }
        return choices;
    };
    overlays.binOf = [this](const std::string& family) {
        const auto* part = lotLife_ ? lotLife_->petOverlayOf(family) : nullptr;
        return part != nullptr ? std::optional(part->bin) : std::nullopt;
    };
    overlays.pictureOf = [this, markings = markingPictures(), collars = collarPictures()](const OverlayRows::Choice& choice, const std::string&) -> PetLookDialog::Picture {
        constexpr std::uint32_t kCollar = 5;
        const auto* part = lotLife_->petOverlayOf(choice.family);
        if (part == nullptr) {
            return std::nullopt;
        }
        return choice.subtype == kCollar ? collars(part->key) : markings(part->key);
    };
    return overlays;
}

std::optional<PetLookDialog::Source> Game::petLookSource(std::int16_t pet) {
    auto look = lotLife_->petLook(pet);
    constexpr std::size_t kFamily = 0x3D;
    const auto* neighbor = lotLife_->simulation().world().neighbor(pet);
    if (!look || neighbor == nullptr) {
        return std::nullopt;
    }
    const std::uint32_t household = neighbor->personData.size() > kFamily ? static_cast<std::uint16_t>(neighbor->personData[kFamily]) : 0;
    const auto data = ts2::propset::parse(ts2::propset::writeBinary(look->ageData));
    const ts2::scene::pet::Wearer wearer{ts2::propset::number(data, "age"), ts2::propset::number(data, "gender"), ts2::propset::number(data, "species")};
    PetLookDialog::Source source;
    source.look = std::move(*look);
    source.species = wearer.species;
    source.coats = ts2::scene::pet::keptCoats(openFolder_.parent_path().parent_path() / "PetCoats", wearer);
    if (!ts2::content::customContentAllowed()) {
        std::erase_if(source.coats, [](const auto& c) { return c.custom; });
    }
    source.overlays = petOverlaySource(wearer, household);
    source.overlays.binOf = [](const std::string&) { return std::optional<std::uint32_t>(1); };
    source.nameOf = [this](const std::string& family) { return lotLife_->petOverlayName(family); };
    source.coatPicture = [this, wearer](const ts2::scene::pet::Breed& coat) -> PetLookDialog::Picture {
        constexpr std::uint32_t kGrown = 8, kElder = 0x10;
        const auto shown = lotLife_->addPetLookSim(lot_, ts2::sim::breedPetLook(coat, {wearer.age == kElder ? kElder : kGrown, wearer.gender, wearer.species}, 0));
        return shown ? drawCasPicture(shown->actor.age, shown->actor, shown->view, shown->pose) : std::nullopt;
    };
    source.petView = [this](const ts2::sim::PetLook& shown, unsigned width, unsigned height, float turn, float zoom) {
        return drawPetLookView(shown, width, height, turn, zoom);
    };
    return source;
}

std::optional<ts2::tga::Pixels> Game::drawPetLookView(const ts2::sim::PetLook& look, unsigned width, unsigned height, float turn, float zoom) {
    if (!lotLife_) {
        return std::nullopt;
    }
    // Building the pet is slow, so a turn reuses it.
    auto& kept = petLook_.shown;
    if (!kept || !std::ranges::equal(kept->look, look.ageData, [](const auto& a, const auto& b) { return a.name == b.name && a.word == b.word && a.text == b.text; })) {
        auto built = lotLife_->addPetLookSim(lot_, look);
        if (!built) {
            return std::nullopt;
        }
        dropPetLookSim();
        kept = PetLookShown{look.ageData, keepViewSim(std::move(built->actor)), std::move(built->pose)};
    }
    auto view = app::drawOutfitView(lot_, renderer_, lotLife_->animations(), kept->sim.actor, kept->pose, width, height, turn, kept->sim.hair, zoom,
                                    ts2::scene::ViewLens{0.17453293f, false});
    renderer_.show(lotShown());
    return view;
}

void Game::answerPetLook(bool ok) {
    if (lotLife_) {
        auto& world = lotLife_->simulation().world();
        const auto* asked = world.petLookAsked();
        if (ok && asked != nullptr && petLook_.window.changed()) {
            lotLife_->changePetLook(asked->pet, petLook_.window.look());
        }
        world.answerPetLook(ok);
    }
    closePetLook();
}

void Game::dropPetLookSim() {
    if (petLook_.shown) {
        dropViewSim(petLook_.shown->sim);
    }
    petLook_.shown.reset();
}

void Game::closePetLook() {
    if (!petLook_.window.isOpen()) {
        return;
    }
    if (petLook_.window.turning()) {
        ts2::platform::showCursor();
    }
    if (lotLife_ && petLook_.pausedBefore) {
        lotLife_->setPaused(*petLook_.pausedBefore);
    }
    petLook_.pausedBefore.reset();
    dropPetLookSim();
    petLook_.window.close(screen_);
}

} // namespace app
