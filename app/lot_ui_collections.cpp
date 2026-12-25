#include "lot_ui.hpp"

#include "diag/log.hpp"
#include "scene/buy_collections.hpp"
#include "scene/collection_edit.hpp"
#include "sim/buy_sorts.hpp"

#include <algorithm>
#include <chrono>
#include <exception>
#include <format>
#include <map>
#include <utility>

// Buy mode's collections: the ones the lot shows, and the windows that make, change, organize and
// delete them.
namespace app {

namespace {

namespace scene = ts2::scene;
using Kind = scene::CollectionItem::Kind;

constexpr std::uint32_t kGoodsPicture = 40;
constexpr std::uint32_t kIcons = 0x0DBE5391;  // the images a collection can have for its icon
// String ids.
constexpr std::uint32_t kUiText = 0x7FA7DC7C;
constexpr std::uint32_t kDeleteTitle = 0x00AA0008, kDeleteAsk = 0x00AA000B, kRemoveTitle = 0x00AA0001;  // leakcheck: ok
constexpr std::uint32_t kRemoveAsk = 0x00AA000A, kYesText = 0x008E0003, kNoText = 0x008E0004;  // leakcheck: ok
constexpr std::uint32_t kYes = 1, kNo = 2;

std::uint64_t idOf(const scene::BuyCollection& collection) {
    const auto& key = collection.collection.key;
    return static_cast<std::uint64_t>(key.group) << 32 | key.instance;
}

CollectionPage::Entry entryOf(const scene::BuyCollection& c) {
    return {idOf(c), c.collection.kind, c.name, c.icon, true};
}

// Runs a change to a collection's file. A failed one is logged and leaves things as they were.
template <typename Change>
bool changed(const char* what, Change&& change) {
    try {
        change();
        return true;
    } catch (const std::exception& e) {
        ts2::diag::warning(std::format("collections: {}: {}", what, e.what()));
        return false;
    }
}

} // namespace

void LotUi::listCollections(LotLife& life) {
    if (!collections_ && !collectionsAhead_.valid() && !collectionsFolder_.empty() && !products_.empty()) {
        collectionsAhead_ = std::async(std::launch::async, [folder = collectionsFolder_, products = products_, read = !coverings_.empty()] {
            return ReadCollections{scene::readBuyCollections(folder), read ? std::vector<ts2::content::Covering>{} : ts2::content::loadCoverings(products)};
        });
    }
    if (collectionsAhead_.valid() && collectionsAhead_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        auto read = collectionsAhead_.get();
        collections_ = std::move(read.collections);
        if (coverings_.empty()) {
            takeCoverings(std::move(read.coverings));
        }
    }
    const std::uint8_t lotType = life.simulation().world().lotType();
    const auto* bins = life.catalogBins();
    if (!collections_ || bins == nullptr || collectionsLot_ == lotType) {
        return;
    }
    collectionsLot_ = lotType;
    std::vector<BuyPanel::Collection> listed;
    for (const std::size_t place : scene::shownCollections(*collections_, *bins, ts2::sim::sortsByCommunity(lotType))) {
        const auto& c = (*collections_)[place];
        BuyPanel::Collection shown{entryOf(c), {}};
        for (const auto& good : collectionGoods(life, c)) {
            shown.items.push_back(good.guid);
        }
        listed.push_back(std::move(shown));
    }
    buyPanel_.setCollections(std::move(listed), std::exchange(collectionToOpen_, std::nullopt));
}

std::vector<LotUi::CollectionGood> LotUi::collectionGoods(LotLife& life, const scene::BuyCollection& collection) {
    if (coveringsHashed_ != coverings_.size()) {
        coveringsHashed_ = coverings_.size();
        for (std::size_t i = 0; i < coverings_.size(); ++i) {
            const auto& c = coverings_[i];
            coveringByHash_.try_emplace({c.kind == ts2::content::CoveringKind::Wall, scene::coveringHash(c.guid)}, i);
        }
    }
    auto& code = life.simulation().code();
    std::vector<CollectionGood> goods;
    for (std::size_t place = 0; place < collection.items.size(); ++place) {
        const auto& item = collection.items[place];
        // Items of a pack or custom content that isn't installed are left out.
        if (item.kind == Kind::Object) {
            if (code.objectType(item.id) != nullptr && !deletedTypes_.contains(item.id)) {
                goods.push_back({item.id, place});
            }
        } else if (const auto it = coveringByHash_.find({item.kind == Kind::Wall, item.id}); it != coveringByHash_.end()) {
            const std::uint32_t guid = coverings_[it->second].guid;
            goods.push_back({guid, place});
            collectionCoverings_.insert(guid);
        }
    }
    return goods;
}

const ts2::content::Covering* LotUi::collectionCovering(std::uint32_t guid) const {
    if (!buyPanel_.collectionsOpen() || !collectionCoverings_.contains(guid)) {
        return nullptr;
    }
    return coveringOf(guid);
}

const ts2::content::Covering* LotUi::coveringOf(std::uint32_t guid) const {
    for (const bool wall : {false, true}) {
        if (const auto it = coveringByGuid_.find({wall, guid}); it != coveringByGuid_.end()) {
            return &coverings_[it->second];
        }
    }
    return nullptr;
}

scene::BuyCollection* LotUi::collectionBy(std::optional<std::uint64_t> id) {
    if (!collections_ || !id) {
        return nullptr;
    }
    const auto it = std::ranges::find_if(*collections_, [&](const auto& c) { return idOf(c) == *id; });
    return it != collections_->end() ? &*it : nullptr;
}

bool LotUi::collectionWindowOpen() const {
    const auto& w = collectionWindows_;
    return w.ask.isOpen() || w.make.isOpen() || w.organize.isOpen() || w.choose.isOpen();
}

void LotUi::closeCollectionWindows() {
    // The last opened goes first, as each gives the mouse back to the one under it.
    auto& w = collectionWindows_;
    w.ask.close(screen_);
    w.make.close();
    w.choose.close();
    w.organize.close();
    w.adding.reset();
    w.waiting.reset();
}

// Buy mode's page and catalog show the collections as they are now, with this one open.
void LotUi::relistCollections(LotLife& life, std::optional<std::uint64_t> open) {
    collectionsLot_.reset();
    collectionToOpen_ = open;
    listCollections(life);
}

void LotUi::openMakeCollection(LotLife& life, std::optional<std::uint64_t> changing) {
    auto& w = collectionWindows_;
    if (w.packageIcons.empty()) {
        w.packageIcons = screen_.data().sharedImages(kIcons);
    }
    // The player's own icons are read each time, so that one just added shows.
    w.icons = w.packageIcons;
    std::ranges::move(scene::playerCollectionIcons(collectionsFolder_ / "Icons"), std::back_inserter(w.icons));
    const auto* collection = collectionBy(changing);
    w.changing = collection != nullptr ? changing : std::nullopt;
    const bool community = ts2::sim::sortsByCommunity(life.simulation().world().lotType());
    const std::uint32_t kind = collection != nullptr ? collection->collection.kind : community ? scene::kCommunityCollection : scene::kHomeCollection;
    if (!w.make.open(screen_, collection != nullptr ? collection->name : std::string(), kind, w.icons)) {
        ts2::diag::warnOnce("collections: the window that makes one is missing");
    }
}

void LotUi::makeOrChangeCollection(LotLife& life, const MakeCollectionWindow::Answer& answer) {
    auto& w = collectionWindows_;
    const auto* bins = life.catalogBins();
    const ts2::tga::Pixels* icon = answer.icon && *answer.icon < w.icons.size() ? &w.icons[*answer.icon] : nullptr;
    if (auto* collection = collectionBy(w.changing)) {
        scene::CollectionChange change;
        if (answer.name != collection->name) {
            change.name = answer.name;
        }
        if (icon != nullptr) {
            change.icon = *icon;
        }
        if (answer.kind != collection->collection.kind) {
            change.kind = answer.kind;
        }
        if (change.name || change.icon || change.kind) {
            changed("changing one", [&] { scene::changeCollection(*collection, change); });
        }
        relistCollections(life, w.changing);
        return;
    }
    if (icon == nullptr || bins == nullptr) {
        return;
    }
    std::optional<std::uint64_t> made;
    changed("making one", [&] {
        collections_->push_back(scene::makeCollection(collectionsFolder_, answer.name, *icon, answer.kind, scene::nextSortIndex(*collections_, *bins, answer.kind)));
        made = idOf(collections_->back());
    });
    relistCollections(life, made);
    showCollectionChoice(life, made);
}

void LotUi::askCollection(CollectionWindows::Question question, std::uint64_t collection, std::uint32_t guid) {
    auto& w = collectionWindows_;
    const bool deleting = question == CollectionWindows::Question::Delete;
    w.question = question;
    w.asked = collection;
    w.askedGood = guid;
    auto& data = screen_.data();
    const auto [width, height] = screen_.size();
    w.ask.open(screen_, width, height, data.text(kUiText, deleting ? kDeleteTitle : kRemoveTitle), data.text(kUiText, deleting ? kDeleteAsk : kRemoveAsk),
               {{kYes, data.text(kUiText, kYesText)}, {kNo, data.text(kUiText, kNoText)}});
}

void LotUi::answerCollectionQuestion(bool yes, LotLife& life) {
    auto& w = collectionWindows_;
    if (!w.ask.isOpen()) {
        return;
    }
    w.ask.close(screen_);
    auto* collection = collectionBy(w.asked);
    if (!yes || collection == nullptr) {
        return;
    }
    if (w.question == CollectionWindows::Question::Delete) {
        if (changed("deleting one", [&] { scene::deleteCollection(*collection); })) {
            collections_->erase(collections_->begin() + (collection - collections_->data()));
        }
    } else {
        const auto goods = collectionGoods(life, *collection);
        const auto it = std::ranges::find(goods, w.askedGood, &CollectionGood::guid);
        if (it != goods.end()) {
            changed("removing an item", [&] { scene::removeCollectionItem(*collection, it->place); });
        }
    }
    relistCollections(life, buyPanel_.openCollection());
    showCollectionChoice(life, std::nullopt);
}

// The list of the window that asks which collection an item goes in.
void LotUi::showCollectionChoice(LotLife& life, std::optional<std::uint64_t> chosen) {
    auto& w = collectionWindows_;
    const auto* bins = life.catalogBins();
    if (!w.choose.isOpen() || !w.adding || bins == nullptr) {
        return;
    }
    std::vector<CollectionPage::Entry> entries;
    std::optional<std::size_t> place;
    for (const std::size_t at : scene::shownCollections(*collections_, *bins, ts2::sim::sortsByCommunity(life.simulation().world().lotType()))) {
        const auto& c = (*collections_)[at];
        if (idOf(c) == chosen) {
            place = entries.size();
        }
        entries.push_back(entryOf(c));
        entries.back().enabled = !scene::holds(c, w.adding->kind, w.adding->id);
    }
    w.choose.setEntries(std::move(entries), place);
}

// The list of the window that puts collections or a collection's items in order.
void LotUi::showOrganized(LotLife& life, std::optional<std::size_t> chosen) {
    auto& w = collectionWindows_;
    std::vector<CollectionPage::Entry> entries;
    w.goods.clear();
    if (const auto* collection = collectionBy(w.organizing)) {
        w.goods = collectionGoods(life, *collection);
        for (std::size_t i = 0; i < w.goods.size(); ++i) {
            entries.push_back({.id = i});
        }
    } else {
        for (const std::size_t at : w.order) {
            entries.push_back(entryOf((*collections_)[at]));
        }
    }
    w.organize.setEntries(std::move(entries), chosen);
}

void LotUi::openOrganize(LotLife& life, std::optional<std::uint64_t> collection) {
    auto& w = collectionWindows_;
    const auto* bins = life.catalogBins();
    if (bins == nullptr) {
        return;
    }
    w.organizing = collection;
    std::optional<std::size_t> chosen;
    if (!collection) {
        w.order.clear();
        if (!changed("numbering them", [&] { w.order = scene::organizedCollections(*collections_, *bins); })) {
            return;
        }
        const auto open = buyPanel_.openCollection();
        const auto it = std::ranges::find_if(w.order, [&](std::size_t at) { return idOf((*collections_)[at]) == open; });
        if (open && it != w.order.end()) {
            chosen = static_cast<std::size_t>(it - w.order.begin());
        }
    }
    if (w.organize.open(screen_, !collection)) {
        showOrganized(life, chosen);
    } else {
        ts2::diag::warnOnce("collections: the window that organizes them is missing");
    }
}

void LotUi::moveOrganized(LotLife& life, scene::CollectionMove move) {
    auto& w = collectionWindows_;
    const auto chosen = w.organize.chosen();
    if (!chosen) {
        return;
    }
    std::optional<std::size_t> moved = chosen;
    if (auto* collection = collectionBy(w.organizing)) {
        if (*chosen >= w.goods.size()) {
            return;
        }
        std::size_t place = w.goods[*chosen].place;
        changed("moving an item", [&] { place = scene::moveCollectionItem(*collection, place, move); });
        // The item can pass one that isn't installed, which the list leaves out.
        const auto goods = collectionGoods(life, *collection);
        const auto it = std::ranges::find(goods, place, &CollectionGood::place);
        moved = it != goods.end() ? std::optional(static_cast<std::size_t>(it - goods.begin())) : std::nullopt;
    } else {
        changed("moving one", [&] { moved = scene::moveCollection(*collections_, w.order, *chosen, move); });
    }
    showOrganized(life, moved);
}

void LotUi::collectionWindowClicked(int window, LotLife& life) {
    auto& w = collectionWindows_;
    if (!collections_) {
        return;
    }
    if (w.ask.isOpen()) {
        if (const auto button = w.ask.clicked(screen_, window)) {
            answerCollectionQuestion(*button == kYes, life);
        }
    } else if (w.make.isOpen()) {
        std::optional<MakeCollectionWindow::Answer> answer;
        if (w.make.clicked(window, answer)) {
            w.make.close();
            if (answer) {
                makeOrChangeCollection(life, *answer);
            }
        }
    } else if (w.organize.isOpen()) {
        if (w.organize.clicked(window)) {
            w.organize.close();
            relistCollections(life, buyPanel_.openCollection());
        }
    } else if (w.choose.isOpen()) {
        const auto click = w.choose.clicked(window);
        const auto chosen = w.choose.chosenId();
        using Click = ChooseCollectionWindow::Click;
        if (click == Click::New) {
            openMakeCollection(life, std::nullopt);
        } else if (click == Click::Delete && chosen) {
            askCollection(CollectionWindows::Question::Delete, *chosen);
        } else if (click == Click::Accept || click == Click::Cancel) {
            w.choose.close();
            if (auto* collection = collectionBy(chosen); click == Click::Accept && collection != nullptr && w.adding) {
                changed("adding an item", [&] { scene::addCollectionItem(*collection, w.adding->kind, w.adding->id); });
                relistCollections(life, buyPanel_.openCollection());
            }
            w.adding.reset();
        }
    }
}

void LotUi::collectionWindowEvent(const ts2::platform::Event& e, int x, int y) {
    auto& w = collectionWindows_;
    if (w.ask.isOpen()) {
        return;
    }
    if (w.make.isOpen()) {
        w.make.event(e, x, y);
    } else if (w.organize.isOpen()) {
        w.organize.event(e, x, y);
    } else if (w.choose.isOpen()) {
        w.choose.event(e, x, y);
    }
}

void LotUi::showCollectionWindows(LotLife& life) {
    auto& w = collectionWindows_;
    // The buttons of the panels wait for the collections to be read.
    if (const auto button = buyPanel_.takePageButton()) {
        w.waiting = [button = *button](LotUi& ui, LotLife& on) {
            using Button = BuyPanel::PageButton;
            const auto open = ui.buyPanel_.openCollection();
            if (button == Button::New) {
                ui.openMakeCollection(on, std::nullopt);
            } else if (button == Button::Organize) {
                ui.openOrganize(on, std::nullopt);
            } else if (open && button == Button::Modify) {
                ui.openMakeCollection(on, open);
            } else if (open) {
                ui.askCollection(CollectionWindows::Question::Delete, *open);
            }
        };
    }
    for (CatalogGrid* grid : {&buyPanel_.grid(), &buildPanel_.grid()}) {
        if (const auto click = grid->takeCollectionClick()) {
            w.waiting = [click = *click](LotUi& ui, LotLife& on) { ui.collectionButtonClicked(on, click); };
        }
    }
    if (w.waiting) {
        listCollections(life);
        if (collections_ && life.catalogBins() != nullptr && !collectionWindowOpen()) {
            (*std::exchange(w.waiting, std::nullopt))(*this, life);
        }
    }
    w.make.tick();
    w.choose.tick();
    w.organize.tick();
    if (const auto move = w.organize.takeMove()) {
        moveOrganized(life, *move);
    }
    if (w.organize.isOpen() && w.organizing) {
        w.organize.showPictures([&](std::size_t place) -> const ts2::tga::Pixels* {
            if (place >= w.goods.size()) {
                return nullptr;
            }
            const std::uint32_t guid = w.goods[place].guid;
            const auto* covering = life.simulation().code().objectType(guid) == nullptr ? coveringOf(guid) : nullptr;
            return covering != nullptr ? coveringPicture(guid, covering->kind == ts2::content::CoveringKind::Wall, kGoodsPicture)
                                       : objectPicture(life, guid, kGoodsPicture);
        });
    }
}

void LotUi::collectionButtonClicked(LotLife& life, const CatalogGrid::CollectionClick& click) {
    using Button = CatalogGrid::CollectionButton;
    const auto open = buyPanel_.openCollection();
    if (click.button == Button::Organize) {
        if (open) {
            openOrganize(life, open);
        }
        return;
    }
    if (click.button == Button::Remove) {
        if (open) {
            askCollection(CollectionWindows::Question::Remove, *open, click.guid);
        }
        return;
    }
    auto& w = collectionWindows_;
    if (life.simulation().code().objectType(click.guid) != nullptr) {
        w.adding = CollectionWindows::Adding{Kind::Object, click.guid};
    } else if (const auto* covering = coveringOf(click.guid)) {
        const bool wall = covering->kind == ts2::content::CoveringKind::Wall;
        w.adding = CollectionWindows::Adding{wall ? Kind::Wall : Kind::Floor, scene::coveringHash(click.guid)};
    } else {
        return;
    }
    if (w.choose.open(screen_)) {
        showCollectionChoice(life, std::nullopt);
    } else {
        ts2::diag::warnOnce("collections: the window that chooses one is missing");
    }
}

} // namespace app
