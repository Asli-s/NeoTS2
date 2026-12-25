#include "game.hpp"
#include "lot_life.hpp"

#include "diag/log.hpp"

#include <optional>
#include <utility>

namespace app {

// "Adopt a Pet" (Dialog type 0x38). Pauses the game.
void Game::updateAdoption() {
    constexpr std::uint16_t kGender = 0x41, kSpecies = 0xBA, kPersonality = 0xC7;
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.adoptionAsked();
    if (asked == nullptr) {
        closeAdoption();
        return;
    }
    if (adoption_.isOpen()) {
        adoption_.tick(screen_, ts2::platform::ticksNs() / 1'000'000);
        return;
    }
    if (dialogOpen()) {
        return;
    }
    std::vector<AdoptPetDialog::Pet> pets;
    for (const auto& [neighbor, fee] : asked->pets) {
        AdoptPetDialog::Pet pet;
        pet.neighbor = neighbor;
        pet.fee = fee;
        pet.species = world.neighborPersonValue(neighbor, kSpecies);
        pet.female = world.neighborPersonValue(neighbor, kGender) == 1;
        pet.personality = world.neighborPersonValue(neighbor, kPersonality);
        if (const auto name = lotLife_->neighborName(neighbor)) {
            pet.first = name->first;
            pet.last = name->last;
        }
        pets.push_back(std::move(pet));
    }
    AdoptPetDialog::Sources sources;
    sources.learned = [this](std::int16_t neighbor) {
        return AdoptPetDialog::Learned{LotUi::petCommandNames(*lotLife_, neighbor), LotUi::petBehaviors(*lotLife_, neighbor)};
    };
    sources.portrait = [this](std::int16_t neighbor) { return lotUi_.adoptionPicture(*lotLife_, neighbor); };
    sources.behavior = [this](std::uint32_t type, std::uint32_t side) { return lotUi_.objectPicture(*lotLife_, type, side, side); };
    if (adoption_.open(screen_, uiWidth_, uiHeight_, pets, std::move(sources))) {
        endCameraDrag();
        pausedBeforeAdoption_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("adoption: the window's UI script is missing, no pet is adopted");
        world.answerAdoption(std::nullopt);
    }
}

bool Game::adoptionEvent(const ts2::platform::Event& e, int x, int y) {
    cursors_.show(Cursors::kArrow);
    if (adoption_.event(screen_, e, x, y)) {
        return true;
    }
    std::optional<AdoptPetDialog::Answer> answer;
    if (const auto clicked = clickAt(x, y); clicked && adoption_.clicked(screen_, *clicked, answer)) {
        using Answer = ts2::sim::World::AdoptionAnswer;
        lotLife_->simulation().world().answerAdoption(answer ? std::optional(Answer{answer->neighbor, std::move(answer->firstName)}) : std::nullopt);
        closeAdoption();
    }
    return true;
}

bool Game::adoptionKeys(const ts2::platform::Event& e) {
    using Type = ts2::platform::Event::Type;
    if (!adoption_.isOpen() || quitBox_.isOpen() || (e.type != Type::Text && e.type != Type::KeyDown && e.type != Type::MouseWheel)) {
        return false;
    }
    const auto [x, y] = mouseOnUi();
    return adoption_.event(screen_, e, x, y);
}

void Game::closeAdoption() {
    if (!adoption_.isOpen()) {
        return;
    }
    if (lotLife_ && pausedBeforeAdoption_) {
        lotLife_->setPaused(*pausedBeforeAdoption_);
    }
    pausedBeforeAdoption_.reset();
    adoption_.close(screen_);
}

} // namespace app
