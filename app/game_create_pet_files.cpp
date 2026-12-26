#include "game.hpp"
#include "game_shared.hpp"

#include "content/downloads.hpp"
#include "diag/log.hpp"
#include "formats/dbpf.hpp"
#include "paths/game_folders.hpp"
#include "sim/new_breed.hpp"
#include "sim/pet_look_edit.hpp"

#include <algorithm>
#include <format>
#include <iterator>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace app {

namespace {

constexpr std::uint32_t kPetTexts = 0x7F549C7F;
constexpr std::uint32_t kEnterName = 0x0097002B;  // a string id, leakcheck: ok

ts2::scene::pet::Breed* breedWithTag(std::vector<ts2::scene::pet::Breed>& breeds, const std::string& tag) {
    const auto at = std::ranges::find(breeds, tag, ts2::scene::pet::breedTag);
    return at != breeds.end() ? &*at : nullptr;
}

bool isGuid(const std::string& text) {
    static constexpr std::string_view kShape = "00000000-0000-0000-0000-000000000000";
    return std::ranges::equal(text, kShape, [](char c, char shape) {
        return shape == '-' ? c == '-' : (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    });
}

} // namespace

// What the player makes carries the GUID the game gave them. Without one it gets a random one, which
// lasts until NeoTS2 closes.
const std::string& Game::playerGuid() {
    static const std::string guid = [] {
        std::string recorded = ts2::paths::recordedPlayer().value_or(std::string());
        if (isGuid(recorded)) {
            return recorded;
        }
        std::random_device random;
        const std::uint32_t a = random(), b = random(), c = random(), d = random();
        return std::format("{:08x}-{:04x}-4{:03x}-{:04x}-{:04x}{:08x}", a, b >> 16, b & 0xFFF, 0x8000 | (c >> 16 & 0x3FFF), c & 0xFFFF, d);
    }();
    return guid;
}

std::filesystem::path Game::petLookFolder(bool coats) const {
    return coats ? lotLife_->petBreeds().parent_path() / "PetCoats" : lotLife_->petBreeds();
}

ts2::scene::pet::Breed* Game::pickedOwnPetLook(bool coat) {
    CreateSim& create = *createSim_;
    auto* picked = coat ? breedWithTag(create.coats, create.coatPicked) : breedWithTag(create.breeds, create.breedPicked);
    return picked != nullptr && picked->custom ? picked : nullptr;
}

void Game::saveCreateSimPetLook(bool coat) {
    using ts2::sim::SavedLook;
    try {
        const ts2::sim::PetLook& look = createSim_->editing->now.pet->look;
        const auto file = ts2::sim::saveLook(petLookFolder(coat), look, lotLife_->petParts(look), coat ? SavedLook::Coat : SavedLook::Breed,
                           coat ? std::string() : data_.text(kPetTexts, kEnterName), playerGuid());
        if (!coat) {
            collectCreateSimBreed(file);
        }
    } catch (const std::exception& e) {
        ts2::diag::warning(std::string("Create a Pet: the look can't be saved: ") + e.what());
        return;
    }
    relistCreateSimBreeds();
}

void Game::askDeleteCreateSimPetLook(bool coat) {
    constexpr std::uint32_t kCoatQuestion = 0x0096001C, kBreedQuestion = 0x0096001D, kCoatTitle = 0x0096001E, kBreedTitle = 0x0096001F;  // string ids, leakcheck: ok
    if (const auto* own = pickedOwnPetLook(coat)) {
        createSim_->itemToDelete = own->file;
        askCreateSim(CreateSim::Asking::DeletePetLook, kPetTexts, coat ? kCoatTitle : kBreedTitle, coat ? kCoatQuestion : kBreedQuestion);
    }
}

void Game::openCreateSimPackageBreed() {
    CreateSim& create = *createSim_;
    const auto* own = pickedOwnPetLook(false);
    if (own == nullptr) {
        return;
    }
    keepCreateSimBreedNames(true);
    create.breedToPackage = own->file;
    create.window.leaveNames(screen_);
    create.packageBreed.open(screen_);
}

void Game::answerCreateSimPackageBreed(app::PackageBreedDialog::Answer answer) {
    using Answer = app::PackageBreedDialog::Answer;
    constexpr std::uint32_t kUiText = 0x7FA7DC7C, kOkText = 0x008E0001, kOkButton = 2;  // a string id, leakcheck: ok
    constexpr std::uint32_t kTitle = 0x0096000C, kPackagedText = 0x0096000D, kFailedText = 0x00960010;  // string ids, leakcheck: ok
    if (answer == Answer::None) {
        return;
    }
    auto& dialog = createSim_->packageBreed;
    const std::string name = dialog.name(), description = dialog.description();
    dialog.close();
    if (answer == Answer::Cancel) {
        return;
    }
    // BUGFIX: the original says the pet is packaged even when its file couldn't be written.
    std::string message;
    try {
        const auto pack = ts2::sim::packBreed(createSim_->breedToPackage, options_.user / "PackagedSims", name, description);
        message = packagedMessage(data_.text(kPetTexts, kPackagedText), pack);
    } catch (const std::exception& e) {
        ts2::diag::warning(std::string("Create a Pet: the breed can't be packaged: ") + e.what());
        message = data_.text(kPetTexts, kFailedText);
    }
    createSimMessage_.open(screen_, uiWidth_, uiHeight_, data_.text(kPetTexts, kTitle), message, {{kOkButton, data_.text(kUiText, kOkText)}});
}

void Game::deleteCreateSimPetLook() {
    const auto file = std::exchange(createSim_->itemToDelete, {});
    if (!lotLife_ || !createSim_->editing || !createSim_->editing->now.pet || file.empty()) {
        return;
    }
    std::vector<ts2::scene::pet::Breed> gone;
    for (const auto* list : {&createSim_->breeds, &createSim_->coats}) {
        std::ranges::copy_if(*list, std::back_inserter(gone), [&](const auto& b) { return b.file == file; });
    }
    auto listed = ts2::sim::ageDataKeys(file);
    std::ranges::transform(gone, std::back_inserter(listed), ts2::scene::pet::breedKey);
    const bool saved = ts2::sim::deleteOwnBreed(petLookFolder(false), file) || ts2::sim::deleteOwnBreed(petLookFolder(true), file);
    if (!saved && !(ts2::sim::isOwnBreed(file) && ts2::content::deleteDownload(file))) {
        ts2::diag::warning("Create a Pet: " + ts2::diag::utf8(file.filename()) + " can't be deleted");
        return;
    }
    createSim_->collections.takeOutOfAll(listed);
    for (const auto& breed : gone) {
        const std::string tag = ts2::scene::pet::breedTag(breed);
        for (std::string* picked : {&createSim_->breedPicked, &createSim_->coatPicked}) {
            if (*picked == tag) {
                picked->clear();
            }
        }
        std::erase_if(createSim_->petBinPictures, [&](const auto& kept) { return kept.first.second == tag; });
    }
    createSim_->breedsFor.reset();
    if (saved) {
        showCreateSimPet();
        return;
    }
    if (const auto parts = lotLife_->dropDownload(file); !parts.empty()) {
        dropCreateSimParts(parts);
    }
    relistCreateSimPages(file);
}

void Game::relistCreateSimBreeds() {
    createSim_->breedsFor.reset();
    showCreateSimPet();
}

void Game::keepCreateSimBreedNames(bool typing) {
    CreateSim& create = *createSim_;
    auto& pages = create.window.petPages().breeds();
    while (const auto renamed = pages.takeRenamed(typing)) {
        const auto& [tag, name] = *renamed;
        auto* breed = breedWithTag(create.breeds, tag);
        if (breed == nullptr) {
            continue;
        }
        const std::string before = std::exchange(breed->name, name);
        if (name.empty()) {
            breed->name = data_.text(kPetTexts, kEnterName);
            pages.setItemName(screen_, tag, breed->name);
        }
        if (breed->name == before) {
            continue;
        }
        try {
            const bool installed = breed->file.parent_path() != petLookFolder(false);
            if (installed) {
                ts2::dbpf::Package::keepBytes(breed->file);
            }
            ts2::sim::nameBreed(breed->file, breed->group, breed->name);
            if (installed) {
                ts2::content::downloadChanged();
            }
        } catch (const std::exception& e) {
            ts2::diag::warning(std::string("Create a Pet: the breed can't be named: ") + e.what());
        }
    }
}

} // namespace app
