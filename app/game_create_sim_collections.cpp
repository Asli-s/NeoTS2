#include "game.hpp"
#include "game_shared.hpp"

#include <algorithm>
#include <utility>

namespace app {

using Page = CreateSimWindow::StripPage;

namespace {

constexpr Page kPages[] = {Page::Clothes, Page::Heads, Page::Sims, Page::Breeds};

} // namespace

void Game::listCreateSimCollections() {
    const auto* bins = lotLife_ ? lotLife_->catalogBins() : nullptr;
    if (bins == nullptr) {
        return;
    }
    for (const Page page : kPages) {
        auto& strip = createSim_->window.strip(page);
        strip.setEntries(screen_, createSim_->collections.entries(strip.kind(), *bins));
    }
}

const ts2::scene::BuyCollection* Game::createSimCollection(CreateSimWindow::StripPage page) {
    return createSim_->collections.find(createSim_->window.strip(page).chosen());
}

std::vector<ts2::scene::SimTemplate> Game::createSimTemplates(CreateSimWindow::StripPage page) {
    const auto& look = createSim_->editing->now.look;
    const std::string skin = look.skin();
    const bool heads = page == Page::Heads;
    if (!createSim_->window.strip(page).collecting()) {
        return heads ? lotLife_->headBinTemplates(look.age(), look.gender(), skin) : lotLife_->simBinTemplates(look.age(), look.gender());
    }
    const auto* collection = createSimCollection(page);
    return collection != nullptr ? lotLife_->collectionTemplates(*collection, look.age(), look.gender(), heads ? &skin : nullptr)
                                 : std::vector<ts2::scene::SimTemplate>{};
}

void Game::relistCreateSimCollection(CreateSimWindow::StripPage page) {
    CreateSim& create = *createSim_;
    switch (page) {
    case Page::Clothes: create.window.clothes().refill(screen_); break;
    case Page::Heads:
    case Page::Sims: {
        auto& list = page == Page::Heads ? create.heads : create.simBinSims;
        list = createSimTemplates(page);
        CreateSimHeadBin::Source source;
        nameCreateSimTemplates(list, source);
        (page == Page::Heads ? create.window.headBin() : create.window.simBin())
            .setHeads(screen_, std::move(source.heads), std::move(source.downloaded), std::move(source.products));
        break;
    }
    case Page::Breeds: relistCreateSimBreeds(); break;
    }
}

std::optional<ts2::scenegraph::Link> Game::createSimPicked(CreateSimWindow::StripPage page) {
    CreateSim& create = *createSim_;
    const auto keyAt = [](std::optional<std::size_t> at, const auto& list, auto key) {
        return at && *at < list.size() ? std::optional<ts2::scenegraph::Link>(key(list[*at])) : std::nullopt;
    };
    const auto ageData = [](const ts2::scene::SimTemplate& sim) { return sim.ageData; };
    switch (page) {
    case Page::Clothes: return create.window.clothes().picked();
    case Page::Heads: return keyAt(create.window.headBin().picked(), create.heads, ageData);
    case Page::Sims: return keyAt(create.window.simBin().picked(), create.simBinSims, ageData);
    case Page::Breeds: return keyAt(create.window.petPages().breeds().picked(), create.breeds, ts2::scene::pet::breedKey);
    }
    return std::nullopt;
}

void Game::updateCreateSimCollections() {
    CreateSim& create = *createSim_;
    if (!lotLife_ || lotLife_->catalogBins() == nullptr || !create.window.isOpen()) {
        return;
    }
    if (create.collections.read(lotLife_->petBreeds().parent_path() / "Collections")) {
        listCreateSimCollections();
    }
    create.collections.tick();
    const auto page = create.window.openStripPage(screen_);
    if (!page || !create.editing) {
        return;
    }
    auto& strip = create.window.strip(*page);
    if (strip.takeChanged()) {
        relistCreateSimCollection(*page);
    }
    strip.showButtons(screen_, createSimPicked(*page).has_value());
}

void Game::askCreateSimCollection(bool deleting, std::uint64_t collection) {
    constexpr std::uint32_t kSimTexts = 0x7F549C7F, kUiText = 0x7FA7DC7C;
    constexpr std::uint32_t kDeleteTitle = 0x00AA0008, kDeleteQuestion = 0x00AA000B;  // string ids, leakcheck: ok
    constexpr std::uint32_t kRemoveTitle = 0x008C0015, kRemoveQuestion = 0x008C0016;  // string ids, leakcheck: ok
    createSim_->collections.asked = collection;
    askCreateSim(deleting ? CreateSim::Asking::DeleteCollection : CreateSim::Asking::TakeFromCollection, deleting ? kUiText : kSimTexts,
                 deleting ? kDeleteTitle : kRemoveTitle, deleting ? kDeleteQuestion : kRemoveQuestion);
}

void Game::deleteCreateSimCollection() {
    CreateSim& create = *createSim_;
    create.collections.remove(create.collections.asked);
    listCreateSimCollections();
    if (const auto* bins = lotLife_ ? lotLife_->catalogBins() : nullptr) {
        create.collections.showChoice(*bins, std::nullopt);
    }
}

void Game::takeFromCreateSimCollection() {
    CreateSim& create = *createSim_;
    const auto page = create.window.openStripPage(screen_);
    if (page && create.collections.item) {
        create.collections.takeOut(create.collections.asked, *create.collections.item);
        relistCreateSimCollection(*page);
    }
}

void Game::collectCreateSimBreed(const std::filesystem::path& file) {
    CreateSim& create = *createSim_;
    const auto chosen = create.window.strip(Page::Breeds).chosen();
    if (!chosen || !create.editing || !create.editing->now.pet) {
        return;
    }
    const auto& breeds = ts2::scene::pet::keptBreeds(petLookFolder(false), ts2::sim::petWearer(*create.editing->now.pet));
    if (const auto breed = std::ranges::find(breeds, file, &ts2::scene::pet::Breed::file); breed != breeds.end()) {
        create.collections.add(*chosen, ts2::scene::pet::breedKey(*breed));
    }
}

bool Game::createSimStripClicked(int window) {
    CreateSim& create = *createSim_;
    const auto page = create.window.openStripPage(screen_);
    const auto* bins = lotLife_ ? lotLife_->catalogBins() : nullptr;
    if (!page || !create.editing || bins == nullptr) {
        return false;
    }
    auto& strip = create.window.strip(*page);
    const auto click = strip.clicked(screen_, window);
    using Click = CreateSimStrip::Click;
    const auto chosen = strip.chosen();
    const auto picked = createSimPicked(*page);
    if (click == Click::New && create.collections.ready()) {
        create.window.leaveNames(screen_);
        create.collections.openMake(screen_, strip.kind());
    } else if (click == Click::Delete && chosen) {
        askCreateSimCollection(true, *chosen);
    } else if (click == Click::Add && picked) {
        create.window.leaveNames(screen_);
        create.collections.openChoose(screen_, strip.kind(), *bins, *picked);
    } else if (click == Click::Remove && picked && chosen) {
        create.collections.item = picked;
        askCreateSimCollection(false, *chosen);
    }
    return click != Click::None;
}

void Game::createSimCollectionWindowClicked(int window) {
    CreateSim& create = *createSim_;
    auto& collections = create.collections;
    const auto* bins = lotLife_ ? lotLife_->catalogBins() : nullptr;
    if (bins == nullptr) {
        return;
    }
    if (collections.makeWindow.isOpen()) {
        std::optional<MakeCollectionWindow::Answer> answer;
        if (!collections.makeWindow.clicked(window, answer)) {
            return;
        }
        collections.makeWindow.close();
        const auto made = answer ? collections.make(*answer, *bins) : std::nullopt;
        if (!made) {
            return;
        }
        listCreateSimCollections();
        if (collections.chooseWindow.isOpen()) {
            collections.showChoice(*bins, made);
        } else if (const auto page = create.window.openStripPage(screen_)) {
            create.window.strip(*page).choose(screen_, *made);
        }
        return;
    }
    const auto click = collections.chooseWindow.clicked(window);
    const auto chosen = collections.chooseWindow.chosenId();
    using Click = ChooseCollectionWindow::Click;
    if (click == Click::New) {
        collections.openMake(screen_, collections.kind);
    } else if (click == Click::Delete && chosen) {
        askCreateSimCollection(true, *chosen);
    } else if (click == Click::Accept || click == Click::Cancel) {
        collections.chooseWindow.close();
        if (click == Click::Accept && chosen && collections.item) {
            collections.add(*chosen, *collections.item);
        }
    }
}

} // namespace app
