#include "rewards_panel.hpp"

#include "content/ui_meters.hpp"
#include "ui/edge_upscale.hpp"

#include <algorithm>
#include <array>
#include <iterator>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kImages = 0x499DB772;

// The backgrounds by tab, normal and with the wants open. The inventory and cart also have expanded ones.
constexpr std::uint32_t kCareerArt[] = {0x20000000, 0x10000000}, kAspirationArt[] = {0x40000000, 0x30000000};
constexpr std::uint32_t kInventoryArt[] = {0x12000000, 0x11000000}, kInventoryExpandedArt[] = {0x18000000, 0x17000000};
constexpr std::uint32_t kCartArt[] = {0x1C000000, 0x1B000000}, kCartExpandedArt[] = {0x1E000000, 0x1D000000};
// Each tab's contents, and the "inventory is empty" message.
constexpr std::uint32_t kCareerList = 0x50000000, kAspirationList = 0x60000000, kInventoryList = 0x13000000,
                        kCartList = 0x19000000, kAddToInventory = 0x16000000;
constexpr std::uint32_t kAddButton = 0x16001000, kAddText = 0x16001001, kAddPicture = 0x16001002, kEmptyText = 0x16001003;
// The tab buttons. The aspiration tab's button shows the Sim's aspiration (buttons 1-8) and comes
// in two sets, for when a reward can be had or not. So does the career tab's.
constexpr std::uint32_t kInventoryButton = 0x14000000, kCartButton = 0x1A000000;
constexpr std::uint32_t kAspirationOpen = 0xC0000000, kAspirationClosed = 0xD0000000;
constexpr std::uint32_t kCareerOpen = 0xA0000000, kCareerClosed = 0xB0000000;
// The hand (picks objects up), undo and redo.
constexpr std::uint32_t kHand = 0x70000000, kUndo = 0x80000000, kRedo = 0x90000000;
// An aspiration flag's button, as the aspiration meter picks it.
struct AspirationButton {
    std::int16_t flag;
    std::uint32_t button;
};
constexpr AspirationButton kAspirationButtons[] = {{0x01, 5}, {0x02, 1}, {0x04, 2}, {0x10, 3}, {0x20, 4}, {0x40, 6}, {0x80, 7}, {0x100, 8}};
// The aspiration tab's points, and the lifetime aspiration tree's buttons and glow.
constexpr std::uint32_t kPoints = 0xA1;
constexpr std::uint32_t kTreeOpen = 0xE0000000, kTreeClosed = 0xE0000001, kTreeGlow = 0xE0000005;

// A list's windows: its halves (the inventory's), page buttons, expand buttons and scrollbars.
constexpr std::uint32_t kHalves[] = {0x1000, 0x2000};
constexpr std::uint32_t kAreas[] = {0x1006, 0x2006}, kPrevious[] = {0x1004, 0x2004}, kNext[] = {0x1005, 0x2005};
constexpr std::uint32_t kExpand = 0x1009, kCollapse = 0x2009, kScrollbars[] = {0x1008, 0x2008};
constexpr std::uint32_t kDelete[] = {0x100A, 0x200A};
// The thumbnail scripts (inventory, aspiration rewards, career rewards) and their windows.
constexpr std::uint32_t kInventoryThumbnail = 0x49064812, kAspirationThumbnail = 0x49064805, kCareerThumbnail = 0x49064810;
constexpr std::uint32_t kThumbButton = 0xA001, kThumbPicture = 0xA002, kThumbOverlay = 0xA003, kThumbCount = 0x2000;
constexpr std::uint32_t kThumbCareerIcon = 0xA006;
// The pictures' shapes, for things that can be had or not, in the small and the large thumbnails.
constexpr std::uint32_t kSmallEnabledMask = 0x000B0357, kSmallDisabledMask = 0x000B0358;
constexpr std::uint32_t kLargeEnabledMask = 0x000B0349, kLargeDisabledMask = 0x000B0346;
// The rows of each half, as the script's constants give them.
constexpr int kRows[] = {1, 2};
// The item popup: its name, description, giver and picture frame. Its debug line shows object paths
// only with a debug setting. The popup marker of each half of a list.
constexpr std::uint32_t kItemPopup = 0x49064817;
constexpr std::uint32_t kItemName = 0x3000, kItemText = 0x4000, kItemGiver = 0x5000, kItemDebug = 0x6000, kItemFrame = 0x8000,
                        kItemPicture = 0x8001;
constexpr std::uint32_t kPopupMarkers[] = {0x1007, 0x2007};
constexpr auto kItemDelay = std::chrono::milliseconds(500);

// A number with commas between its thousands.
std::string grouped(int value) {
    std::string digits = std::to_string(std::abs(static_cast<long long>(value)));
    for (int i = static_cast<int>(digits.size()) - 3; i > 0; i -= 3) {
        digits.insert(static_cast<std::size_t>(i), ",");
    }
    return (value < 0 ? "-" : "") + digits;
}

} // namespace

void RewardsPanel::attach(ts2::ui::Screen& screen, int content) {
    screen_ = &screen;
    content_ = content;
    if (content < 0) {
        return;
    }
    makeList(inventory_, kInventoryList, true, kInventoryThumbnail, kSmallEnabledMask, kSmallDisabledMask);
    makeList(cart_, kCartList, true, kInventoryThumbnail, kSmallEnabledMask, kSmallDisabledMask);
    makeList(aspiration_, kAspirationList, false, kAspirationThumbnail, kSmallEnabledMask, kSmallDisabledMask);
    makeList(career_, kCareerList, false, kCareerThumbnail, kLargeEnabledMask, kLargeDisabledMask);
    setHistory(false, false);
    screen.setChecked(screen.find(content, kHand), true);
    addTemplate_ = screen.text(screen.find(screen.find(content, kAddToInventory), kAddText));
    layout();
}

void RewardsPanel::makeList(List& list, std::uint32_t group, bool expands, std::uint32_t thumbnailScript,
                            std::uint32_t enabledMask, std::uint32_t disabledMask) {
    auto& s = *screen_;
    list.group = s.find(content_, group);
    list.enabledMask = s.data().image(kImages, enabledMask).value_or(ts2::tga::Pixels{});
    list.disabledMask = s.data().image(kImages, disabledMask).value_or(ts2::tga::Pixels{});
    // Both halves are found before any thumbnail is made, as a thumbnail's count has the expanded
    // half's id.
    for (int h = 0; h < (expands ? 2 : 1); ++h) {
        list.halves[h] = expands ? s.find(list.group, kHalves[h]) : list.group;
    }
    for (int h = 0; h < (expands ? 2 : 1); ++h) {
        const int area = s.find(list.halves[h], kAreas[h]);
        s.setVisible(s.find(list.halves[h], kScrollbars[h]), false);
        // As many columns as fit the area, centred.
        const int probe = s.load(kScripts, thumbnailScript, 0, 0, area);
        if (probe < 0) {
            continue;
        }
        const int w = std::max(1, s.width(probe)), height = std::max(1, s.height(probe));
        s.remove(probe);
        const int columns = s.width(area) / w;
        const int left = (s.width(area) - columns * w) / 2;
        for (int i = 0; i < columns * kRows[h]; ++i) {
            const int slot = s.load(kScripts, thumbnailScript, left + (i % columns) * w, (i / columns) * height, area);
            s.setVisible(slot, false);
            list.slots[h].push_back(slot);
            list.shown[h].push_back(Item{nullptr, 0, false, -1});
        }
    }
}

bool RewardsPanel::clicked(int window) {
    if (screen_ == nullptr || content_ < 0) {
        return false;
    }
    if (stack_.clicked(window)) {
        if (const auto place = stack_.takePicked()) {
            picked_ = Picked{From::Inventory, stackGuid_, -1, static_cast<int>(stackCount_), sim_.canBuild, false, *place};
            selectStack();
            cannotHave_ = !sim_.canBuild;
            layout();
        }
        return true;
    }
    if (reward_.clicked(window)) {
        return true;
    }
    auto& s = *screen_;
    bool inside = false;
    for (int w = window; w >= 0 && !inside; w = s.parent(w)) {
        inside = w == content_;
    }
    if (!inside) {
        return false;
    }
    const std::uint32_t id = s.id(window);
    const int parent = s.parent(window);
    if (parent >= 0 && (s.id(parent) == kAspirationOpen || s.id(parent) == kAspirationClosed)) {
        selectTab(kAspiration);
    } else if (id == kCareerOpen || id == kCareerClosed) {
        selectTab(kCareer);
    } else if (id == kInventoryButton) {
        selectTab(kInventory);
    } else if (id == kCartButton) {
        selectTab(kCart);
    } else if (id == kAddButton && adding_) {
        addClicked_ = true;
        return true;
    } else if (id == kUndo || id == kRedo) {
        historyClicked_ = id == kRedo;
        return true;
    } else if (id == kTreeOpen || id == kTreeClosed) {
        treeClicked_ = true;
        return true;
    } else if (id == kHand) {
        // It stays pressed: the hand it gives is empty.
        handClicked_ = true;
        cannotHave_ = false;
        s.setChecked(window, true);
        return true;
    } else if (!listClicked(openList(), window)) {
        return false;
    }
    layout();
    return true;
}

void RewardsPanel::selectStack() {
    const auto stack = std::ranges::find(sim_.inventory, stackGuid_, &Item::guid);
    if (stack != sim_.inventory.end()) {
        selectedList_ = &inventory_;
        selected_ = static_cast<int>(stack - sim_.inventory.begin());
        cannotHave_ = false;
    }
}

RewardsPanel::List& RewardsPanel::openList() {
    return tab_ == kCareer ? career_ : tab_ == kAspiration ? aspiration_ : tab_ == kCart ? cart_ : inventory_;
}

int RewardsPanel::deleteButton(const List& list, std::size_t half) const {
    // The cart, and every list of the panel for small screens, has the collapsed half's id in both halves.
    const int own = screen_->find(list.halves[half], kDelete[half]);
    return own >= 0 ? own : screen_->find(list.halves[half], kDelete[0]);
}

void RewardsPanel::selectNone() {
    selectedList_ = nullptr;
    selected_ = -1;
    cannotHave_ = false;
    if (screen_ != nullptr && content_ >= 0) {
        layout();
    }
}

bool RewardsPanel::listClicked(List& list, int window) {
    const std::uint32_t id = screen_->id(window);
    // A click anywhere on a thumbnail is a click on its button.
    const int h = list.expanded && list.halves[1] >= 0 ? 1 : 0;
    const auto& slots = list.slots[h];
    auto slot = slots.end();
    for (int w = window; w >= 0 && slot == slots.end(); w = screen_->parent(w)) {
        slot = std::find(slots.begin(), slots.end(), w);
    }
    if (slot != slots.end()) {
        const Item& item = list.shown[h][static_cast<std::size_t>(slot - slots.begin())];
        const From from = &list == &career_ ? From::Career : &list == &aspiration_ ? From::Aspiration : &list == &cart_ ? From::Cart : From::Inventory;
        if (item.guid != 0) {
            picked_ = Picked{from, item.guid, *slot, item.count, item.enabled && sim_.canBuild};
            selectedList_ = &list;
            selected_ = list.page * static_cast<int>(slots.size()) + static_cast<int>(slot - slots.begin());
            if (from == From::Cart) {
                picked_->stackPlace = static_cast<std::size_t>(selected_);
            }
            cannotHave_ = !picked_->canHave || from == From::Cart;
            if (cannotHave_) {
                handClicked_ = true;
                screen_->setChecked(screen_->find(content_, kHand), true);
            }
        }
        return true;
    }
    if (id == kPrevious[0] || id == kPrevious[1]) {
        list.page = std::max(0, list.page - 1);
    } else if (id == kNext[0] || id == kNext[1]) {
        ++list.page;
    } else if ((id == kExpand || id == kCollapse) && list.halves[1] >= 0) {
        list.expanded = id == kExpand;
    } else if (list.halves[1] >= 0 && (window == deleteButton(list, 0) || window == deleteButton(list, 1))) {
        const bool selected = selectedList_ == &list && selected_ >= 0;
        if (selected && &list == &cart_) {
            cartRemoved_ = static_cast<std::size_t>(selected_);
        } else {
            deleteClicked_ = selected;
        }
    } else {
        return false;
    }
    return true;
}

void RewardsPanel::setMaximized(bool maximized) {
    if (maximized != maximized_) {
        maximized_ = maximized;
        layout();
    }
}

void RewardsPanel::show(const Sim& sim) {
    if (sim.id != sim_.id) {
        hideItemPopup();
        picked_.reset();
        selectedList_ = nullptr;
        selected_ = next_ = -1;
        cannotHave_ = false;
    }
    const int next = std::exchange(next_, -1);
    const bool follows = next >= 0 && static_cast<std::size_t>(next) < sim.inventory.size();
    if (sim == sim_ && !follows) {
        return;
    }
    sim_ = sim;
    const auto stack = std::ranges::find(sim_.inventory, stackGuid_, &Item::guid);
    if (stackCount_ > 1 && (stack == sim_.inventory.end() || static_cast<std::size_t>(stack->count) != stackCount_)) {
        hideItemPopup();
    }
    if (follows) {
        const Item& item = sim_.inventory[static_cast<std::size_t>(next)];
        picked_ = Picked{From::Inventory, item.guid, -1, item.count, true, true};
        cannotHave_ = false;
        selectedList_ = &inventory_;
        selected_ = next;
        hideItemPopup();
    }
    if (screen_ != nullptr && content_ >= 0) {
        layout();
    }
}

bool RewardsPanel::available(int tab) const {
    switch (tab) {
    case kCareer: return sim_.careerTab;
    case kAspiration: return sim_.aspirationTab;
    case kCart: return sim_.cartTab;
    default: return true;
    }
}

void RewardsPanel::setHistory(bool undo, bool redo) {
    if (screen_ != nullptr && content_ >= 0) {
        screen_->setEnabled(screen_->find(content_, kUndo), undo);
        screen_->setEnabled(screen_->find(content_, kRedo), redo);
    }
}

void RewardsPanel::setHolding(bool holding) {
    if (screen_ == nullptr || content_ < 0 || (holding == holding_ && (holding || selected_ < 0 || cannotHave_))) {
        return;
    }
    holding_ = holding;
    if (!holding && !cannotHave_) {
        selectedList_ = nullptr;
        selected_ = -1;
    }
    screen_->setChecked(screen_->find(content_, kHand), !holding);
    layout();
}

void RewardsPanel::selectTab(int tab) {
    const int before = std::exchange(tab_, available(tab) ? tab : kInventory);
    tabChanged_ = tabChanged_ || tab_ != before;
    adding_ = false;
    hideItemPopup();
}

void RewardsPanel::startItemPopup(ItemPopup item, int slot) {
    if (screen_ == nullptr || content_ < 0) {
        return;
    }
    item_ = std::move(item);
    itemSlot_ = slot;
    itemList_ = &openList();
    itemWaiting_ = true;
    itemSince_ = std::chrono::steady_clock::now();
    itemFade_.show(false);
    stack_.hide();
    stackCount_ = 0;
    reward_.hide();
    rewardItem_.reset();
}

void RewardsPanel::startRewardPopup(RewardPopup::Item item, int slot) {
    startItemPopup({}, slot);
    rewardItem_ = std::move(item);
}

void RewardsPanel::showRewardPictures(const std::vector<SwatchStrip::Choices>& strips) {
    if (rewardItem_ && itemWaiting_) {
        rewardItem_->strips = strips;
    } else if (reward_.shown()) {
        reward_.showStripPictures(strips);
    }
}

void RewardsPanel::startStackPopup(StackPopup::Item item, std::uint32_t guid, std::size_t count, std::size_t place, int slot) {
    startItemPopup({}, slot);
    stackItem_ = std::move(item);
    stackCount_ = count;
    stackPlace_ = place;
    stackGuid_ = guid;
}

void RewardsPanel::refillStackPopup(StackPopup::Item item, std::uint32_t guid, std::size_t count) {
    if (screen_ == nullptr || content_ < 0 || count == 0) {
        return;
    }
    startStackPopup(std::move(item), guid, count, count - 1, -1);
    itemWaiting_ = false;
    if (const auto anchor = listShown() ? popupAnchor() : std::nullopt) {
        stack_.show(*screen_, stackItem_, stackCount_, stackPlace_, *anchor);
    }
}

void RewardsPanel::close() {
    hideItemPopup();
    itemFade_.jump();
    stack_.close();
    reward_.close();
    sim_ = {};
    picked_.reset();
    selectedList_ = nullptr;
    selected_ = next_ = -1;
    cannotHave_ = false;
}

void RewardsPanel::hideItemPopup() {
    itemWaiting_ = false;
    itemFade_.show(false);
    stack_.hide();
    reward_.hide();
}

bool RewardsPanel::listShown() const {
    if (itemList_ == nullptr || itemList_->group < 0) {
        return false;
    }
    for (int w = itemList_->group; w >= 0; w = screen_->parent(w)) {
        if (!screen_->visible(w)) {
            return false;
        }
    }
    return true;
}

void RewardsPanel::mouseAt(int x, int y) {
    mouseX_ = x;
    mouseY_ = y;
}

void RewardsPanel::tick() {
    if (screen_ == nullptr) {
        return;
    }
    itemFade_.tick();
    stack_.tick();
    reward_.tick();
    if (!itemWaiting_ && !itemFade_.shown() && !stack_.shown() && !reward_.shown()) {
        return;
    }
    auto& s = *screen_;
    const auto inside = [&](int window) {
        for (int w = s.mouseWindow(mouseX_, mouseY_); w >= 0; w = s.parent(w)) {
            if (w == window) {
                return true;
            }
        }
        return false;
    };
    const bool overList = listShown() && (inside(itemList_->group) || (reward_.shown() && reward_.staysOpenAt(itemList_->group, mouseX_, mouseY_)));
    if (!listShown() || (!overList && !(stack_.shown() && inside(stack_.window())))) {
        hideItemPopup();
        return;
    }
    if (itemWaiting_ && std::chrono::steady_clock::now() - itemSince_ >= kItemDelay) {
        itemWaiting_ = false;
        if (inside(itemSlot_) && stackCount_ > 1) {
            if (const auto anchor = popupAnchor()) {
                stack_.show(s, stackItem_, stackCount_, stackPlace_, *anchor);
            }
        } else if (inside(itemSlot_) && rewardItem_) {
            if (const auto anchor = popupAnchor()) {
                reward_.show(s, *rewardItem_, anchor->left, anchor->bottom, anchor->width);
            }
        } else if (inside(itemSlot_)) {
            fillItemPopup();
        }
    }
}

// The name, description and giver stack from the name's top, each its text's height, and the popup
// keeps the name's top margin under the last of them, never shorter than its script. The picture's
// frame sits centred up and down beside them, 2 pixels low. The game's giver line is only the
// giver's name, put in place of the script's text.
void RewardsPanel::fillItemPopup() {
    auto& s = *screen_;
    if (itemPopup_ < 0) {
        // A window of its own over the whole screen, so the panel's area doesn't cut it off.
        itemPopup_ = s.load(kScripts, kItemPopup, 0, 0);
        if (itemPopup_ < 0) {
            return;
        }
        itemFade_.attachPopup(s, itemPopup_);
        s.setPassive(itemPopup_);
        itemLeastHeight_ = s.height(itemPopup_);
        itemMeasures_ = measurePopup(s, itemPopup_, kItemName);
        s.setWrapped(s.find(itemPopup_, kItemText), true);
        s.setVisible(s.find(itemPopup_, kItemDebug), false);
    }
    const auto part = [&](std::uint32_t id) { return s.find(itemPopup_, id); };
    const auto bottomOf = [&](int w) { return s.y(w) + s.height(w); };
    const int name = part(kItemName), text = part(kItemText), giver = part(kItemGiver);
    s.setText(name, item_.name);
    s.fitHeightToText(name);
    s.move(text, s.x(text), bottomOf(name));
    s.setText(text, item_.text);
    s.fitHeightToText(text);
    int last = text;
    s.setVisible(giver, !item_.giver.empty());
    if (!item_.giver.empty()) {
        s.move(giver, s.x(giver), bottomOf(text));
        s.setText(giver, item_.giver);
        s.fitHeightToText(giver);
        last = giver;
    }
    const int height = std::max(bottomOf(last) + s.y(name) + itemMeasures_.pointerHeight - itemMeasures_.overlap, itemLeastHeight_);
    const int picture = part(kItemPicture);
    s.setVisible(picture, item_.picture.has_value());
    if (item_.picture) {
        s.setImage(picture, *item_.picture);
    }
    const int frame = part(kItemFrame);
    s.move(frame, s.x(frame), (height - itemMeasures_.pointerHeight - s.height(frame)) / 2 + 2);
    const auto anchor = popupAnchor();
    if (!anchor) {
        return;
    }
    placePopup(s, itemPopup_, itemMeasures_, height, itemMeasures_.pointerHeight, anchor->left, anchor->bottom, anchor->width);
    itemFade_.show(true);
    s.raise(itemPopup_);
}

std::optional<StackPopup::Anchor> RewardsPanel::popupAnchor() const {
    const auto& s = *screen_;
    const List& list = *itemList_;
    const int h = list.expanded && list.halves[1] >= 0 ? 1 : 0;
    const int area = s.find(list.halves[h], kAreas[h]), marker = s.find(list.halves[h], kPopupMarkers[h]);
    if (area < 0 || marker < 0) {
        return std::nullopt;
    }
    const auto screenAt = [&](int window) {
        std::array<int, 2> at{0, 0};
        for (int w = window; w >= 0; w = s.parent(w)) {
            at[0] += s.x(w);
            at[1] += s.y(w);
        }
        return at;
    };
    const auto areaAt = screenAt(area), markerAt = screenAt(marker);
    return StackPopup::Anchor{areaAt[0], markerAt[1] + s.height(marker), s.width(area)};
}

void RewardsPanel::showAdd(const std::string& name, const ts2::tga::Pixels* picture) {
    if (screen_ == nullptr || content_ < 0 || tab_ != kInventory) {
        return;
    }
    auto& s = *screen_;
    const int add = s.find(content_, kAddToInventory);
    std::string text = addTemplate_;
    if (const auto at = text.find("%s"); at != std::string::npos) {
        text.replace(at, 2, name);
    }
    s.setText(s.find(add, kAddText), text);
    const int image = s.find(add, kAddPicture);
    s.setVisible(image, picture != nullptr);
    if (picture != nullptr) {
        s.setImage(image, *picture);
    }
    adding_ = true;
    layout();
}

void RewardsPanel::hideAdd() {
    if (adding_) {
        adding_ = false;
        if (screen_ != nullptr && content_ >= 0) {
            layout();
        }
    }
}

void RewardsPanel::layout() {
    auto& s = *screen_;
    if (!available(tab_)) {
        selectTab(kInventory);
    }
    const int wide = maximized_ ? 1 : 0;
    const bool empty = sim_.inventory.empty();
    const bool adding = adding_ && tab_ == kInventory;
    const std::uint32_t art = adding                ? kInventoryArt[wide]
                              : tab_ == kCareer     ? kCareerArt[wide]
                              : tab_ == kAspiration ? kAspirationArt[wide]
                              : tab_ == kCart       ? (cart_.expanded ? kCartExpandedArt[wide] : kCartArt[wide])
                                                    : (inventory_.expanded && !empty ? kInventoryExpandedArt[wide] : kInventoryArt[wide]);
    for (const auto* set : {kCareerArt, kAspirationArt, kInventoryArt, kInventoryExpandedArt, kCartArt, kCartExpandedArt}) {
        for (int i = 0; i < 2; ++i) {
            s.setVisible(s.find(content_, set[i]), set[i] == art);
        }
    }
    s.setVisible(career_.group, tab_ == kCareer);
    s.setVisible(aspiration_.group, tab_ == kAspiration);
    s.setVisible(inventory_.group, tab_ == kInventory && !empty && !adding);
    s.setVisible(s.find(content_, kCartList), tab_ == kCart);
    // An empty inventory says so in place of the list, and so does the offer to take an object.
    const int add = s.find(content_, kAddToInventory);
    s.setVisible(add, tab_ == kInventory && (empty || adding));
    for (const std::uint32_t id : {kAddButton, kAddText}) {
        s.setVisible(s.find(add, id), adding);
    }
    if (!adding) {
        s.setVisible(s.find(add, kAddPicture), false);
    }
    s.setVisible(s.find(add, kEmptyText), !adding);

    // The tab buttons: the chosen one pressed, the ones the Sim can't use disabled. The aspiration
    // and career buttons show an open chest when a reward can be had.
    std::uint32_t aspirationButton = 0;
    for (const auto& [flag, button] : kAspirationButtons) {
        if (sim_.aspiration == flag) {
            aspirationButton = button;
        }
    }
    auto any = [](const std::vector<Item>& items) { return std::any_of(items.begin(), items.end(), [](const Item& i) { return i.enabled; }); };
    const bool aspirationOpen = any(sim_.aspirationRewards), careerOpen = any(sim_.careerRewards);
    for (const std::uint32_t group : {kAspirationOpen, kAspirationClosed}) {
        const int g = s.find(content_, group);
        s.setVisible(g, (group == kAspirationOpen) == aspirationOpen);
        s.setEnabled(g, sim_.aspirationTab);
        for (std::uint32_t id = 1; id <= 8; ++id) {
            const int button = s.find(g, id);
            s.setVisible(button, id == aspirationButton);
            s.setEnabled(button, sim_.aspirationTab);
            s.setChecked(button, tab_ == kAspiration);
        }
    }
    for (const std::uint32_t id : {kCareerOpen, kCareerClosed}) {
        const int button = s.find(content_, id);
        s.setVisible(button, (id == kCareerOpen) == careerOpen);
        s.setEnabled(button, sim_.careerTab);
        s.setChecked(button, tab_ == kCareer);
    }
    s.setEnabled(s.find(content_, kHand), sim_.canBuild);
    s.setChecked(s.find(content_, kInventoryButton), tab_ == kInventory);
    s.setEnabled(s.find(content_, kCartButton), sim_.cartTab);
    s.setChecked(s.find(content_, kCartButton), tab_ == kCart);

    if (tab_ == kInventory && !empty && !adding) {
        layoutList(inventory_, sim_.inventory);
    } else if (tab_ == kAspiration) {
        s.setText(s.find(aspiration_.group, kPoints), grouped(sim_.points));
        // The lifetime aspiration tree: open with a glow when it has levels to spend, else closed.
        s.setVisible(s.find(aspiration_.group, kTreeOpen), sim_.lifetimeTree && sim_.lifetimeLevels);
        s.setVisible(s.find(aspiration_.group, kTreeClosed), !(sim_.lifetimeTree && sim_.lifetimeLevels));
        s.setEnabled(s.find(aspiration_.group, kTreeClosed), sim_.lifetimeTree);
        s.setVisible(s.find(aspiration_.group, kTreeGlow), sim_.lifetimeTree && sim_.lifetimeLevels);
        layoutList(aspiration_, sim_.aspirationRewards);
    } else if (tab_ == kCareer) {
        layoutList(career_, sim_.careerRewards);
    } else if (tab_ == kCart) {
        layoutList(cart_, sim_.cart);
    }
}

void RewardsPanel::layoutList(List& list, const std::vector<Item>& items) {
    auto& s = *screen_;
    const int h = list.expanded && list.halves[1] >= 0 ? 1 : 0;
    if (list.halves[1] >= 0) {
        s.setVisible(list.halves[0], h == 0);
        s.setVisible(list.halves[1], h == 1);
    }
    const auto& slots = list.slots[h];
    const std::size_t pageSize = std::max<std::size_t>(1, slots.size());
    // A page past the end goes back to the last one with items on it.
    std::size_t first = static_cast<std::size_t>(list.page) * pageSize;
    while (first != 0 && first >= items.size()) {
        --list.page;
        first -= pageSize;
    }
    for (std::size_t i = 0; i < slots.size(); ++i) {
        const bool shown = first + i < items.size();
        s.setVisible(slots[i], shown);
        if (shown) {
            showItem(list, slots[i], items[first + i], list.shown[h][i]);
        }
        // The selected thumbnail's frame shows pressed, which is green.
        s.setChecked(s.find(slots[i], kThumbOverlay), &list == selectedList_ && static_cast<int>(first + i) == selected_);
    }
    // Expand shows only when the collapsed list can't hold every item, as in the neighborhood bins.
    if (list.halves[1] >= 0) {
        s.setVisible(s.find(list.halves[0], kExpand), items.size() > list.slots[0].size());
    }
    // Delete can be used only while an item is selected. BUGFIX: the game updates only the collapsed
    // half's button, so the expanded one always looked usable.
    if (list.halves[1] >= 0) {
        for (int half = 0; half < 2; ++half) {
            s.setEnabled(deleteButton(list, static_cast<std::size_t>(half)), selectedList_ == &list && selected_ >= 0);
        }
    }
    // The page buttons show only when they lead somewhere.
    s.setVisible(s.find(list.halves[h], kPrevious[h]), list.page != 0);
    s.setVisible(s.find(list.halves[h], kNext[h]), first + pageSize < items.size());
}

void RewardsPanel::showItem(const List& list, int slot, const Item& item, Item& shown) {
    if (item == shown) {
        return;
    }
    shown = item;
    auto& s = *screen_;
    s.setEnabled(s.find(slot, kThumbButton), item.enabled);
    const int picture = s.find(slot, kThumbPicture);
    s.setVisible(picture, item.picture != nullptr);
    if (item.picture != nullptr) {
        // The picture takes the shape of the thumbnail's frame. What can't be had is grey.
        s.setImage(picture, item.enabled ? ts2::ui::cutToShape(*item.picture, list.enabledMask, s.uiSize())
                                         : ts2::ui::cutToShape(ts2::content::greyed(*item.picture), list.disabledMask, s.uiSize()));
    }
    if (const int icon = s.find(slot, kThumbCareerIcon); icon >= 0) {
        s.setVisible(icon, item.icon != nullptr);
        if (item.icon != nullptr) {
            s.setImage(icon, *item.icon);
        }
    }
    s.setTip(s.find(slot, kThumbOverlay), item.price > 0 ? grouped(item.price) : item.name);
    const int count = s.find(slot, kThumbCount);
    s.setVisible(count, item.count >= 2);
    if (item.count >= 2) {
        s.setText(count, "x" + std::to_string(item.count));
    }
}

} // namespace app
