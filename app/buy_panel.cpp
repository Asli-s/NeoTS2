#include "buy_panel.hpp"

#include <algorithm>
#include <array>
#include <span>

namespace app {

namespace {

// The strip: each sort's background (function, room, community and collections), its stretching middle
// and end cap.
// Each has a twin shown while buying at wholesale.
constexpr std::uint32_t kSortArt[2][4] = {{0x4CC48AA1, 0x4CC48AA2, 0x4CC48AA5, 0x4CC48AA3},
                                           {0x5CC48AA1, 0x5CC48AA2, 0x5CC48AA5, 0x5CC48AA3}};
constexpr std::uint32_t kMiddle[] = {0x4CC48AA6, 0x5CC48AA6}, kEndCap[] = {0x4CC48AA4, 0x5CC48AA4};
// Pieces no sort uses.
constexpr std::uint32_t kOtherArt[] = {0x4CC48AA7, 0x4CC48AA8, 0x5CC48AA8};
constexpr std::uint32_t kFunctionSort = 0x2C584E6C, kRoomSort = 0x4C578F23, kCommunitySort = 0x0D87DCF9, kCollectionsSort = 0x2CACE0CD;
constexpr std::uint32_t kCollections = 0x00000E00;
// The function sort's container, its category buttons and each category's subcategory buttons.
constexpr std::uint32_t kSorts = 0x00000A00, kCategories = 0x0000A000;
// A category's button, its function bit and its subcategories' container.
struct Category {
    std::uint32_t button;
    int function;
    std::uint32_t panel;
};
constexpr std::array<Category, 9> kCategoryList{{{0xA100, 0x001, 0xB100},
                                                 {0xA200, 0x002, 0xB200},
                                                 {0xA300, 0x004, 0xB300},
                                                 {0xA400, 0x008, 0xB400},
                                                 {0xA500, 0x010, 0xB500},
                                                 {0xA600, 0x020, 0xB600},
                                                 {0xA700, 0x040, 0xB700},
                                                 {0xA800, 0x080, 0xB800},
                                                 {0xA900, 0x100, 0xB900}}};
// A subcategory button and its subsort bit (0: the whole category). Button N010 of each
// container goes back to the categories.
struct Subcategory {
    std::uint32_t button;
    int subsort;
};
constexpr std::uint32_t kBackButton = 0x10;
constexpr Subcategory kSubcategories[] = {
    {0xB120, 0x01}, {0xB130, 0x02}, {0xB140, 0x04}, {0xB150, 0x08}, {0xB160, 0x80}, {0xB170, 0}, {0xB180, 0x10},
    {0xB220, 0x01}, {0xB230, 0x02}, {0xB240, 0x04}, {0xB250, 0x08}, {0xB260, 0x80}, {0xB270, 0}, {0xB280, 0x10}, {0xB290, 0x20},
    {0xB320, 0x01}, {0xB330, 0x02}, {0xB340, 0x04}, {0xB350, 0x08}, {0xB360, 0x80}, {0xB370, 0},
    {0xB420, 0x01}, {0xB430, 0x02}, {0xB440, 0x04}, {0xB450, 0x08}, {0xB460, 0x80}, {0xB470, 0},
    {0xB520, 0x01}, {0xB530, 0x02}, {0xB540, 0x04}, {0xB550, 0x08}, {0xB560, 0x80}, {0xB570, 0},
    {0xB620, 0x01}, {0xB630, 0x02}, {0xB640, 0x20}, {0xB650, 0x08}, {0xB660, 0x80}, {0xB670, 0}, {0xB680, 0x10}, {0xB690, 0x04},
    {0xB740, 0x08}, {0xB750, 0x02}, {0xB760, 0x10}, {0xB770, 0x80}, {0xB780, 0}, {0xB790, 0x20}, {0xB7A0, 0x40},
    {0xB820, 0x01}, {0xB830, 0x02}, {0xB840, 0x08}, {0xB850, 0x04}, {0xB860, 0x80}, {0xB870, 0}, {0xB880, 0x10},
    {0xB920, 0x01}, {0xB940, 0x02}, {0xB950, 0x04}, {0xB960, 0x80}, {0xB970, 0}, {0xB980, 0x08},
};
// The room and the community sort: each group's button, its flag and the picture shown once it is
// chosen, and the buttons of the functions in a group with their flags. The community sort has a back
// button for each group.
struct GroupButton {
    std::uint32_t button;
    int flag;
    std::uint32_t picture, back;
};
struct FunctionButton {
    std::uint32_t button;
    int function;
};
struct GroupSort {
    std::uint32_t container, groups, functions;
    std::span<const GroupButton> groupButtons;
    std::span<const FunctionButton> functionButtons;
};
constexpr GroupButton kRooms[] = {{0xC100, 0x008, 0xE100, 0xDA00}, {0xC200, 0x020, 0xE200, 0xDA00}, {0xC300, 0x010, 0xE300, 0xDA00},
                                  {0xC400, 0x040, 0xE400, 0xDA00}, {0xC500, 0x080, 0xE500, 0xDA00}, {0xC600, 0x002, 0xE600, 0xDA00},
                                  {0xC700, 0x001, 0xE700, 0xDA00}, {0xC800, 0x100, 0xE800, 0xDA00}, {0xC900, 0x004, 0xE900, 0xDA00}};
constexpr GroupButton kCommunities[] = {{0xF100, 0x01, 0xB1001, 0xB1000}, {0xF200, 0x02, 0xB2001, 0xB2000}, {0xF300, 0x04, 0xB3001, 0xB3000},
                                        {0xF400, 0x08, 0xB4001, 0xB4000}, {0xF500, 0x80, 0xB5001, 0xB5000}};
constexpr FunctionButton kRoomFunctions[] = {{0xD100, 0x001}, {0xD200, 0x002}, {0xD300, 0x004}, {0xD400, 0x008}, {0xD500, 0x010},
                                             {0xD600, 0x020}, {0xD700, 0x040}, {0xD800, 0x080}, {0xD900, 0x100}};
constexpr FunctionButton kCommunityFunctions[] = {{0xA1000, 0x001}, {0xA2000, 0x002}, {0xA5000, 0x004}, {0xA4000, 0x008}, {0xA6000, 0x010},
                                                  {0xA3000, 0x020}, {0xA8000, 0x040}, {0xA7000, 0x080}, {0xA9000, 0x100}};
constexpr GroupSort kRoomGroups{0x00000C00, 0xC000, 0xD000, kRooms, kRoomFunctions};
constexpr GroupSort kCommunityGroups{0x00000F00, 0xF000, 0xA0000, kCommunities, kCommunityFunctions};
struct CollectionPageButton {
    std::uint32_t window;
    BuyPanel::PageButton button;
};
constexpr CollectionPageButton kPageButtons[] = {{0xF001, BuyPanel::PageButton::New}, {0xF002, BuyPanel::PageButton::Delete},
                                                 {0xF003, BuyPanel::PageButton::Organize}, {0xF004, BuyPanel::PageButton::Modify}};
constexpr std::uint32_t kPageBarTrack = 0xA9200330;
// The catalog, beside the chosen buttons.
constexpr std::uint32_t kCatalog = 0x898F42CD;

int indexOf(int function) {
    for (std::size_t i = 0; i < kCategoryList.size(); ++i) {
        if (kCategoryList[i].function == function) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

} // namespace

void BuyPanel::attach(ts2::ui::Screen& screen, int root) {
    screen_ = &screen;
    root_ = root;
    if (root < 0) {
        return;
    }
    auto& s = screen;
    sorts_ = s.find(root, kSorts);
    categories_ = s.find(sorts_, kCategories);
    subPanels_.clear();
    for (const auto& c : kCategoryList) {
        subPanels_.push_back(s.find(sorts_, c.panel));
    }
    subsorts_.assign(kCategoryList.size(), 0);
    for (const std::uint32_t id : kOtherArt) {
        s.setVisible(s.find(root, id), false);
    }
    collectionPage_.attach(screen, s.find(root, kCollections), {.columns = 3, .rows = 2, .barTrack = kPageBarTrack});
    grid_.attach(screen, s.find(root, kCatalog));
}

void BuyPanel::setWholesale(bool wholesale) {
    wholesale_ = wholesale;
    grid_.setWholesale(wholesale);
}

void BuyPanel::setCatalog(std::vector<Entry> entries, bool byCommunity) {
    entries_ = std::move(entries);
    byCommunity_ = byCommunity;
    // The community sort chosen on another lot has no button on one that sorts by room.
    if (byCommunity || sort_ == Sort::Community) {
        sort_ = Sort::Function;
    }
    if (screen_ != nullptr && root_ >= 0) {
        layout();
    }
}

void BuyPanel::setCollections(std::vector<Collection> collections, std::optional<std::uint64_t> open) {
    collections_ = std::move(collections);
    std::vector<CollectionPage::Entry> shown;
    for (const auto& c : collections_) {
        shown.push_back(c.shown);
    }
    collectionPage_.setEntries(std::move(shown));
    if (open) {
        const auto it = std::ranges::find_if(collections_, [&](const Collection& c) { return c.shown.id == *open; });
        collectionPage_.choose(it != collections_.end() ? std::optional(static_cast<std::size_t>(it - collections_.begin())) : std::nullopt);
    }
    if (screen_ != nullptr && root_ >= 0 && collectionsOpen()) {
        layout();
    }
}

std::optional<std::uint64_t> BuyPanel::openCollection() const {
    const auto place = collectionPage_.chosen();
    return place ? std::optional(collections_[*place].shown.id) : std::nullopt;
}

void BuyPanel::removeItems(const std::set<std::uint32_t>& guids) {
    std::erase_if(entries_, [&](const Entry& e) { return guids.contains(e.guid); });
    if (screen_ != nullptr && root_ >= 0) {
        layout();
    }
}

void BuyPanel::open() {
    if (screen_ == nullptr || root_ < 0) {
        return;
    }
    grid_.closeDescription();
    layout();
}

void BuyPanel::chooseSort(Sort sort, bool back) {
    sort_ = sort;
    if (back) {
        (sort == Sort::Function ? function_ : sort == Sort::Room ? room_.chosen : community_.chosen) = -1;
    }
    layout();
}

bool BuyPanel::clickedGroupSort(std::uint32_t id) {
    const GroupSort& windows = sort_ == Sort::Room ? kRoomGroups : kCommunityGroups;
    Group& group = sort_ == Sort::Room ? room_ : community_;
    for (const auto& g : windows.groupButtons) {
        if (id == g.button) {
            group.chosen = g.flag;
            layout();
            return true;
        }
        if (id == g.back) {
            chooseSort(sort_, true);
            return true;
        }
    }
    for (const auto& f : windows.functionButtons) {
        if (id == f.button) {
            group.function = f.function;
            layout();
            return true;
        }
    }
    return false;
}

bool BuyPanel::clicked(int window) {
    const bool before = std::exchange(relisted_, false);
    const bool own = clickedOwn(window);
    listOpened_ = relisted_;
    relisted_ = relisted_ || before;
    return own;
}

bool BuyPanel::clickedOwn(int window) {
    if (screen_ == nullptr || root_ < 0) {
        return false;
    }
    // The grid's description popup is a window of its own, outside the panel.
    if (grid_.clicked(window)) {
        return true;
    }
    auto& s = *screen_;
    bool inside = false;
    for (int w = window; w >= 0 && !inside; w = s.parent(w)) {
        inside = w == root_;
    }
    if (!inside) {
        return false;
    }
    grid_.closeDescription();
    const std::uint32_t id = s.id(window);
    const int parent = s.parent(window);
    if (id == kFunctionSort || id == kRoomSort || id == kCommunitySort || id == kCollectionsSort) {
        chooseSort(id == kFunctionSort ? Sort::Function : id == kRoomSort ? Sort::Room : id == kCommunitySort ? Sort::Community : Sort::Collections, false);
        return true;
    }
    if (collectionsOpen()) {
        for (const auto& b : kPageButtons) {
            if (id == b.window) {
                pageButton_ = b.button;
                return true;
            }
        }
        if (collectionPage_.clicked(window)) {
            layout();
        }
        return true;
    }
    if (sort_ != Sort::Function) {
        clickedGroupSort(id);
        return true;
    }
    for (const auto& c : kCategoryList) {
        if (id == c.button && parent == categories_) {
            function_ = c.function;
            noteFirstSubsort();
            layout();
            return true;
        }
    }
    const int category = indexOf(function_);
    if (category >= 0 && parent == subPanels_[static_cast<std::size_t>(category)]) {
        if ((id & 0xFF) == kBackButton) {
            chooseSort(sort_, true);
            return true;
        }
        for (const auto& sub : kSubcategories) {
            if (id == sub.button) {
                subsorts_[static_cast<std::size_t>(category)] = sub.subsort;
                noteFirstSubsort();
                layout();
                return true;
            }
        }
    }
    return true;
}

bool BuyPanel::showItem(std::uint32_t guid) {
    const auto entry = std::find_if(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.guid == guid; });
    if (screen_ == nullptr || root_ < 0 || entry == entries_.end()) {
        return false;
    }
    const auto& sorts = entry->sorts;
    if (byCommunity_ && !wholesale_) {
        // An item with several community uses opens the first of these.
        static constexpr int kOrder[] = {0x01, 0x04, 0x02, 0x08, 0x80};
        const auto use = std::ranges::find_if(kOrder, [&](int flag) { return (sorts.communities & flag) != 0; });
        if (use == std::end(kOrder) || sorts.functions == 0) {
            return false;
        }
        sort_ = Sort::Community;
        community_ = {*use, sorts.functions};
        grid_.closeDescription();
        layout();
        grid_.showItem(guid);
        return true;
    }
    const auto category = std::find_if(kCategoryList.begin(), kCategoryList.end(), [&](const Category& c) { return (sorts.functions & c.function) != 0; });
    if (category == kCategoryList.end()) {
        return false;
    }
    int subsort = 0;
    for (const auto& sub : kSubcategories) {
        if ((sub.button & 0xFF00) == category->panel && sub.subsort != 0 && (sorts.subsorts & sub.subsort) != 0) {
            subsort = sub.subsort;
            break;
        }
    }
    sort_ = Sort::Function;
    function_ = category->function;
    subsorts_[static_cast<std::size_t>(category - kCategoryList.begin())] = subsort;
    noteFirstSubsort();
    grid_.closeDescription();
    layout();
    grid_.showItem(guid);
    return true;
}

void BuyPanel::noteFirstSubsort() {
    constexpr int kFirst = 1;
    const int category = indexOf(function_);
    if (category >= 0 && subsorts_[static_cast<std::size_t>(category)] == kFirst && anyInFunction(function_, kFirst)) {
        firstSubsortOpened_ = true;
    }
}

bool BuyPanel::anyInFunction(int function, int subsort) const {
    return std::ranges::any_of(entries_, [&](const Entry& e) { return ts2::sim::inFunctionSort(e.sorts, function, subsort, byCommunity_, wholesale_); });
}

bool BuyPanel::anyInGroup(int group, int function) const {
    return std::ranges::any_of(entries_, [&](const Entry& e) {
        return ts2::sim::inGroupSort(sort_ == Sort::Room ? e.sorts.rooms : e.sorts.communities, e.sorts.functions, group, function);
    });
}

bool BuyPanel::categoryChosen() const {
    if (collectionsOpen()) {
        return collectionPage_.chosen().has_value();
    }
    const Group& group = sort_ == Sort::Room ? room_ : community_;
    return sort_ == Sort::Function ? indexOf(function_) >= 0 : group.chosen >= 0 && group.function >= 0;
}

bool BuyPanel::listed(const Entry& entry) const {
    if (!categoryChosen()) {
        return false;
    }
    if (sort_ == Sort::Function) {
        return ts2::sim::inFunctionSort(entry.sorts, function_, subsorts_[static_cast<std::size_t>(indexOf(function_))], byCommunity_, wholesale_);
    }
    const Group& group = sort_ == Sort::Room ? room_ : community_;
    return ts2::sim::inGroupSort(sort_ == Sort::Room ? entry.sorts.rooms : entry.sorts.communities, entry.sorts.functions, group.chosen, group.function);
}

int BuyPanel::showFunctionSort() {
    auto& s = *screen_;
    const int category = indexOf(function_);
    s.setVisible(categories_, category < 0);
    for (std::size_t i = 0; i < subPanels_.size(); ++i) {
        s.setVisible(subPanels_[i], static_cast<int>(i) == category);
    }
    if (category < 0) {
        for (const auto& c : kCategoryList) {
            s.setEnabled(s.find(categories_, c.button), anyInFunction(c.function, 0));
        }
        return categories_;
    }
    const int panel = subPanels_[static_cast<std::size_t>(category)];
    for (const auto& sub : kSubcategories) {
        const int button = s.find(panel, sub.button);
        if (button >= 0 && s.parent(button) == panel) {
            s.setEnabled(button, anyInFunction(function_, sub.subsort));
            s.setChecked(button, sub.subsort == subsorts_[static_cast<std::size_t>(category)]);
        }
    }
    return panel;
}

int BuyPanel::showGroupSort() {
    auto& s = *screen_;
    const GroupSort& windows = sort_ == Sort::Room ? kRoomGroups : kCommunityGroups;
    Group& group = sort_ == Sort::Room ? room_ : community_;
    const int container = s.find(root_, windows.container);
    const int groups = s.find(container, windows.groups), functions = s.find(container, windows.functions);
    s.setVisible(groups, group.chosen < 0);
    s.setVisible(functions, group.chosen >= 0);
    if (group.chosen < 0) {
        for (const auto& g : windows.groupButtons) {
            s.setEnabled(s.find(groups, g.button), anyInGroup(g.flag, 0));
        }
        return groups;
    }
    // A function chosen in another group is let go when this one has nothing under it.
    if (group.function >= 0 && !anyInGroup(group.chosen, group.function)) {
        group.function = -1;
    }
    // The rooms share one back button.
    for (const auto& g : windows.groupButtons) {
        s.setVisible(s.find(functions, g.picture), g.flag == group.chosen);
        s.setVisible(s.find(functions, g.back), g.flag == group.chosen || sort_ == Sort::Room);
    }
    for (const auto& f : windows.functionButtons) {
        const int button = s.find(functions, f.button);
        s.setEnabled(button, anyInGroup(group.chosen, f.function));
        s.setChecked(button, f.function == group.function);
    }
    return functions;
}

// The strip follows the buttons shown: the sort container takes their width, the middle stretches
// from the sort art to the container's right edge, and the catalog starts there. Without a catalog
// the end cap closes the strip.
void BuyPanel::layout() {
    auto& s = *screen_;
    // The sort shown has its button pressed, or hidden once something is chosen in it, as its back
    // button is there.
    struct SortWindows {
        Sort sort;
        std::uint32_t button, container;
        int chosen;
        bool offered;
    };
    const SortWindows sorts[] = {{Sort::Function, kFunctionSort, kSorts, indexOf(function_), true},
                                 {Sort::Room, kRoomSort, kRoomGroups.container, room_.chosen, !byCommunity_},
                                 {Sort::Community, kCommunitySort, kCommunityGroups.container, community_.chosen, byCommunity_},
                                 {Sort::Collections, kCollectionsSort, kCollections, -1, true}};
    int container = -1;
    for (const auto& w : sorts) {
        const bool current = w.sort == sort_;
        const int button = s.find(root_, w.button);
        s.setVisible(button, w.offered && !(current && w.chosen >= 0));
        s.setChecked(button, current);
        const int found = s.find(root_, w.container);
        s.setVisible(found, current);
        container = current ? found : container;
    }
    // The collections' container keeps its width.
    const int shown = sort_ == Sort::Function ? showFunctionSort() : collectionsOpen() ? -1 : showGroupSort();
    if (shown >= 0 && container >= 0) {
        s.resize(container, s.x(shown) + s.width(shown), s.height(container));
    }
    std::vector<std::uint32_t> items;
    const auto collection = collectionsOpen() ? collectionPage_.chosen() : std::nullopt;
    if (collection) {
        items = collections_[*collection].items;
    } else if (!collectionsOpen()) {
        for (const auto& e : entries_) {
            if (listed(e)) {
                items.push_back(e.guid);
            }
        }
    }
    relisted_ = true;
    for (const auto& b : kPageButtons) {
        const bool needsOne = b.button == PageButton::Modify || b.button == PageButton::Delete;
        s.setEnabled(s.find(s.find(root_, kCollections), b.window), !needsOne || collectionPage_.chosen().has_value());
    }
    grid_.setCollectionShown(collection.has_value());

    const std::size_t look = wholesale_ ? 1 : 0;
    const std::size_t sortIndex = static_cast<std::size_t>(sort_);
    const int art = s.find(root_, kSortArt[look][sortIndex]), middle = s.find(root_, kMiddle[look]), endCap = s.find(root_, kEndCap[look]);
    for (const auto& looks : kSortArt) {
        for (const std::uint32_t id : looks) {
            const int window = s.find(root_, id);
            s.setVisible(window, window == art);
        }
    }
    for (const std::uint32_t id : {kMiddle[1 - look], kEndCap[1 - look]}) {
        s.setVisible(s.find(root_, id), false);
    }
    const int right = s.x(container) + s.width(container);
    s.move(middle, s.x(art) + s.width(art), s.y(middle));
    const bool middleShown = right > s.x(middle);
    s.setVisible(middle, middleShown);
    if (middleShown) {
        s.resize(middle, right - s.x(middle), s.height(middle));
    }
    s.move(endCap, middleShown ? s.x(middle) + s.width(middle) : s.x(middle), s.y(endCap));
    const bool catalogShown = categoryChosen();
    const int catalog = grid_.window();
    s.move(catalog, right, s.y(catalog));
    s.setVisible(catalog, catalogShown);
    const int category = indexOf(function_);
    const Group list = sort_ == Sort::Function ? Group{function_, category >= 0 ? subsorts_[static_cast<std::size_t>(category)] : 0}
                                               : sort_ == Sort::Room ? room_ : community_;
    const std::uint64_t number = collection ? collections_[*collection].shown.id
                                            : static_cast<std::uint64_t>(sortIndex) << 32 |
                                                  static_cast<std::uint64_t>(static_cast<std::uint16_t>(list.chosen)) << 16 |
                                                  static_cast<std::uint16_t>(list.function);
    grid_.setItems(std::move(items), number);
    if (catalogShown) {
        grid_.fit();
    }
    s.setVisible(endCap, !catalogShown);
    s.resize(root_, catalogShown ? s.x(catalog) + s.width(catalog) : s.x(endCap) + s.width(endCap), s.height(root_));
}

} // namespace app
