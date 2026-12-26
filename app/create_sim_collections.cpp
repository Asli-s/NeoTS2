#include "create_sim_collections.hpp"

#include "scene/collection_edit.hpp"

#include <algorithm>
#include <chrono>
#include <iterator>
#include <utility>

namespace app {

namespace scene = ts2::scene;

bool CreateSimCollections::read(const std::filesystem::path& folder) {
    if (all_) {
        return false;
    }
    if (!reading_.valid()) {
        folder_ = folder;
        reading_ = std::async(std::launch::async, [folder] { return scene::readBuyCollections(folder); });
    }
    if (reading_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        return false;
    }
    all_ = reading_.get();
    return true;
}

std::vector<CollectionPage::Entry> CreateSimCollections::entries(std::uint32_t of, const scene::CatalogBins& bins) const {
    std::vector<CollectionPage::Entry> entries;
    if (all_) {
        for (const std::size_t place : scene::shownCollectionsOf(of, *all_, bins)) {
            entries.push_back(collectionEntry((*all_)[place]));
        }
    }
    return entries;
}

scene::BuyCollection* CreateSimCollections::find(std::optional<std::uint64_t> id) {
    if (!all_ || !id) {
        return nullptr;
    }
    const auto it = std::ranges::find(*all_, *id, collectionId);
    return it != all_->end() ? &*it : nullptr;
}

std::optional<std::uint64_t> CreateSimCollections::make(const MakeCollectionWindow::Answer& answer, const scene::CatalogBins& bins) {
    std::optional<std::uint64_t> made;
    if (all_ && answer.icon && *answer.icon < icons_.size()) {
        changeCollections("making one", [&] {
            all_->push_back(scene::makeCollection(folder_, answer.name, icons_[*answer.icon], answer.kind, scene::nextSortIndex(*all_, bins, answer.kind)));
            made = collectionId(all_->back());
        });
    }
    return made;
}

void CreateSimCollections::remove(std::uint64_t id) {
    if (const auto* collection = find(id)) {
        changeCollections("deleting one", [&] {
            scene::deleteCollection(*collection);
            all_->erase(all_->begin() + (collection - all_->data()));
        });
    }
}

void CreateSimCollections::add(std::uint64_t id, const ts2::scenegraph::Link& added) {
    if (auto* collection = find(id)) {
        changeCollections("adding an item", [&] { scene::addCollectionItem(*collection, added); });
    }
}

void CreateSimCollections::takeOut(std::uint64_t id, const ts2::scenegraph::Link& taken) {
    if (auto* collection = find(id)) {
        const auto at = std::ranges::find(collection->items, taken, &scene::CollectionItem::resource);
        changeCollections("removing an item",
                          [&] { scene::removeCollectionItem(*collection, static_cast<std::size_t>(at - collection->items.begin())); });
    }
}

void CreateSimCollections::takeOutOfAll(std::span<const ts2::scenegraph::Link> items) {
    if (all_) {
        for (const auto& collection : *all_) {
            for (const auto& taken : items) {
                takeOut(collectionId(collection), taken);
            }
        }
    }
}

void CreateSimCollections::openMake(ts2::ui::Screen& screen, std::uint32_t of) {
    kind = of;
    icons_ = collectionIcons(screen, folder_);
    makeWindow.open(screen, {}, of, icons_);
}

void CreateSimCollections::openChoose(ts2::ui::Screen& screen, std::uint32_t of, const scene::CatalogBins& bins, const ts2::scenegraph::Link& adding) {
    kind = of;
    item = adding;
    if (chooseWindow.open(screen)) {
        chooseWindow.setEntries(entries(of, bins), 0);
    }
}

void CreateSimCollections::showChoice(const scene::CatalogBins& bins, std::optional<std::uint64_t> chosen) {
    if (chooseWindow.isOpen()) {
        auto listed = entries(kind, bins);
        const auto at = std::ranges::find_if(listed, [&](const auto& e) { return e.id == chosen; });
        const auto place = at != listed.end() ? std::optional(static_cast<std::size_t>(at - listed.begin())) : std::nullopt;
        chooseWindow.setEntries(std::move(listed), place);
    }
}

void CreateSimCollections::event(const ts2::platform::Event& e, int x, int y) {
    if (makeWindow.isOpen()) {
        makeWindow.event(e, x, y);
    } else {
        chooseWindow.event(e, x, y);
    }
}

void CreateSimCollections::tick() {
    makeWindow.tick();
    chooseWindow.tick();
}

void CreateSimCollections::close() {
    makeWindow.close();
    chooseWindow.close();
}

} // namespace app
