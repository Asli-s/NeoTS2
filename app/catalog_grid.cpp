#include "catalog_grid.hpp"

#include "content/downloads.hpp"
#include "content/ui_meters.hpp"
#include "platform/platform.hpp"

#include <algorithm>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11;

// The catalog, collapsed and expanded, and the same two with their wholesale look. The windows of each
// half have its id plus these: the background's left end and its stretching middle, the page buttons,
// the cells' area, the description popup's anchor, the scroll bar, the expand or collapse button and
// the box of the Remove from Collection button.
constexpr std::uint32_t kInfoText = 0x00004000;
constexpr std::uint32_t kHalves[] = {0x1000, 0x2000, 0x3300, 0x5500};
constexpr std::uint32_t kLeftEnd = 1, kStretched = 2, kPrevious = 4, kNext = 5, kArea = 6, kPopupAnchor = 7, kScrollbar = 8, kResize = 9,
                        kRemoveBox = 0xA;
// The scroll bars' track and thumb pictures (the script's containerimage and thumbimage).
constexpr std::uint32_t kBarImages = 0x499DB772, kBarTrack = 0xA9200330, kBarThumb = 0xA9200335;
// The Organize Items and Remove from Collection buttons, shown only for a collection, and the text
// in the place of an empty one's items.
constexpr std::uint32_t kOrganize = 0x3001, kRemove = 0x000A;
// The Delete Custom Content button, in the same box.
constexpr std::uint32_t kDeleteCustom = 0x8003;
constexpr std::uint32_t kUiText = 0x7FA7DC7C, kEmptyCollection = 0x00AA000C;  // string ids, leakcheck: ok
// The plain strip shown in place of the collapsed catalog's rounded left end when joined.
constexpr std::uint32_t kJoinedLeft = 0x00B7;
// A catalog cell (44 x 44): its background, which holds four 44 pixel frames, its picture and button.
constexpr std::uint32_t kCell = 0x49063002, kCellBackground = 0x00000001, kCellPicture = 0x00000002, kCellButton = 0x00000003;
constexpr std::uint32_t kCellCustomMark = 0x00000004, kCellWholesale = 0x00000006, kCellNotResellable = 0x00000007;
constexpr int kFrameTooDear = 0, kFramePlain = 1, kFrameChosen = 2, kFrameMouseOver = 3;
constexpr int kCellSide = 44;
// Cells sit 4 pixels apart, filling the area from its top left a row at a time, the rows centred
// up and down in it.
constexpr int kCellStep = 48;
// The collapsed catalog keeps room for this many columns, the script's kCollapsedColumns, however few
// its items.
constexpr int kLeastCollapsedColumns = 3;

// The description popup a clicked cell opens. Its bottom sits a pixel below the top of the catalog's
// hidden anchor and its bottom strip meets the cells (see placeDescription). Top down it holds the
// name with the price after it, the description, the ratings and the strip of colour choices, the
// button beside the strip centred on it, and its background ends 2 pixels into the bottom strip,
// which closes it.
constexpr std::uint32_t kPopup = 0x49063003;
constexpr std::uint32_t kPopupBackground = 0x0001, kPopupBottom = 0x0002, kPopupName = 0x3000, kPopupText = 0x4000,
                        kPopupRatings = 0x5000, kPopupChoices = 0x9000, kPopupMoreChoices = 0xA000, kPopupButton = 0x7000,
                        kPopupPictureImage = 0x8001, kPopupShortBar = 0x1000, kPopupLongBar = 0x2000;
constexpr std::uint32_t kPopupHidden[] = {0x6000, 0x7122A8B5, 0x8003, kPopupMoreChoices, kPopupLongBar};
constexpr std::uint32_t kPopupPicture = 0x8000;
// A hidden child of the bottom strip whose x is how far the strip reaches past the catalog on each side.
constexpr std::uint32_t kBottomOverhangMark = 0x0001;
// The colour choice strips, seven a page. The divider over the second is as wide as the longer
// strip's cells less 4 pixels.
constexpr std::uint32_t kStrips[] = {kPopupChoices, kPopupMoreChoices};
constexpr std::uint32_t kStripDivider = 0x2323;
constexpr int kSwatchStep = 50, kSwatchesShown = 7, kDividerShort = 4;
constexpr int kNameTop = 17, kChoicesGap = 5, kButtonGap = 5, kBottomGap = 16, kBackgroundOverlap = 2;
// The name and its price are one line, three spaces apart.
constexpr const char* kPriceGap = "   ";

} // namespace

void CatalogGrid::attach(ts2::ui::Screen& screen, int catalog) {
    screen_ = &screen;
    catalog_ = catalog;
    if (catalog < 0) {
        return;
    }
    auto& s = screen;
    popup_ = s.load(kScripts, kPopup, 0, 0);
    popupFade_.attachPopup(s, popup_);
    popupLeastHeight_ = s.height(popup_);
    const int button = s.find(popup_, kPopupButton);
    buttonMargin_ = popupLeastHeight_ - (s.y(button) + s.height(button));
    const int bottom = s.find(popup_, kPopupBottom);
    bottomMargin_ = s.width(popup_) - (s.x(bottom) + s.width(bottom));
    bottomOverhang_ = s.x(s.find(bottom, kBottomOverhangMark));
    // The strip hides the background's bottom border where they overlap, so the popup opens into it
    // with no line between them.
    s.setCovers(bottom, true);
    for (const std::uint32_t id : kPopupHidden) {
        s.setVisible(s.find(popup_, id), false);
    }
    s.setWrapped(s.find(popup_, kPopupText), true);
    s.setWrapped(s.find(popup_, kPopupRatings), true);
    for (int k = 0; k < 2; ++k) {
        strips_[k].attach(s, s.find(popup_, kStrips[k]), kSwatchesShown);
    }

    s.setText(s.find(catalog, kInfoText), s.data().text(kUiText, kEmptyCollection));
    s.setWrapped(s.find(catalog, kInfoText), true);
    for (int h = 0; h < kHalfCount; ++h) {
        Half& half = geometry_[h];
        halves_[h] = s.find(catalog, kHalves[h]);
        if (halves_[h] < 0) {
            continue;
        }
        half.area = s.find(halves_[h], kHalves[h] + kArea);
        half.width = s.width(halves_[h]);
        half.areaWidth = s.width(half.area);
        s.setVisible(half.area, true);
        bars_[h].attach(s, s.find(halves_[h], kHalves[h] + kScrollbar), kBarImages, kBarTrack, kBarThumb, true);
        // What sits right of the area keeps its distance from the half's right edge, and the
        // background, area and scroll bar stretch.
        const int areaRight = s.x(half.area) + half.areaWidth;
        for (const int c : s.children(halves_[h])) {
            const std::uint32_t id = s.id(c);
            const bool stretches = c == half.area || id == kHalves[h] + kStretched || id == kHalves[h] + kScrollbar;
            if (stretches || s.x(c) >= areaRight) {
                half.parts.push_back({c, s.x(c), s.width(c), stretches});
            }
        }
    }
    showCollectionButtons();
}

void CatalogGrid::setCollectionShown(bool shown) {
    collectionShown_ = shown;
    showCollectionButtons();
}

void CatalogGrid::showCollectionButtons() {
    if (screen_ == nullptr || catalog_ < 0) {
        return;
    }
    auto& s = *screen_;
    s.setVisible(s.find(catalog_, kInfoText), collectionShown_ && items_.empty());
    for (int h = 0; h < kHalfCount; ++h) {
        s.setVisible(s.find(halves_[h], kOrganize), collectionShown_);
        const int remove = s.find(s.find(halves_[h], kHalves[h] + kRemoveBox), kRemove);
        s.setVisible(remove, collectionShown_);
        s.setEnabled(remove, chosen_.has_value());
    }
    deleteChecked_.reset();
    showDeleteButton();
}

void CatalogGrid::showDeleteButton() {
    const std::uint32_t item = chosen_.value_or(0);
    if (screen_ == nullptr || catalog_ < 0 || deleteChecked_ == item) {
        return;
    }
    deleteChecked_ = item;
    deleteShown_ = !collectionShown_ && item != 0 && deletable_ && std::ranges::find(items_, item) != items_.end() && deletable_(item);
    for (int h = 0; h < kHalfCount; ++h) {
        const int button = screen_->find(screen_->find(halves_[h], kHalves[h] + kRemoveBox), kDeleteCustom);
        screen_->setVisible(button, deleteShown_);
        screen_->setEnabled(button, deleteShown_);
    }
}

std::size_t CatalogGrid::placeOf(std::uint32_t guid) const {
    return static_cast<std::size_t>(std::ranges::find(items_, guid) - items_.begin());
}

void CatalogGrid::showPlace(std::size_t place, int page) {
    closeDescription();
    page_ = page;
    if (!items_.empty()) {
        chosen_ = firstPicked_ = items_[std::min(place, items_.size() - 1)];
    }
    if (screen_ != nullptr && catalog_ >= 0) {
        showPage();
        showCollectionButtons();
    }
}

void CatalogGrid::setJoined(bool joined) {
    if (screen_ == nullptr || catalog_ < 0) {
        return;
    }
    // The wholesale half has no plain strip and keeps its left end.
    if (const int strip = screen_->find(halves_[0], kJoinedLeft); strip >= 0) {
        screen_->setVisible(screen_->find(halves_[0], kHalves[0] + kLeftEnd), !joined);
        screen_->setVisible(strip, joined);
    }
}

void CatalogGrid::setItems(std::vector<std::uint32_t> items, std::uint64_t list) {
    items_ = std::move(items);
    if (deletable_ && !ts2::content::customContentAllowed()) {
        std::erase_if(items_, deletable_);
    }
    list_ = list;
    deleteChecked_.reset();
    expanded_ = expandedLists_.contains(list);
    page_ = 0;
    closeDescription();
    if (screen_ != nullptr && catalog_ >= 0) {
        showPage();
    }
}

void CatalogGrid::fit() {
    if (screen_ == nullptr || catalog_ < 0) {
        return;
    }
    auto& s = *screen_;
    const int h = shownHalf();
    Half& half = geometry_[h];
    if (halves_[h] < 0 || half.area < 0) {
        return;
    }
    // As many columns as the items need over the half's rows, at most as many as fit before the
    // screen's right edge.
    const int rows = std::max(1, (s.height(half.area) + kCellStep - kCellSide) / kCellStep);
    const int room = s.size()[0] - s.position(halves_[h])[0] - (half.width - half.areaWidth);
    const int fitting = std::max(1, (room + kCellStep - kCellSide) / kCellStep);
    const int needed = static_cast<int>((items_.size() + static_cast<std::size_t>(rows) - 1) / static_cast<std::size_t>(rows));
    const int columns = std::min(std::max(needed, expanded_ ? 1 : kLeastCollapsedColumns), fitting);
    const int grow = columns * kCellStep - (kCellStep - kCellSide) - half.areaWidth;
    for (const auto& part : half.parts) {
        if (part.stretches) {
            s.resize(part.window, part.width + grow, s.height(part.window));
        } else {
            s.move(part.window, part.x + grow, s.y(part.window));
        }
    }
    s.resize(halves_[h], half.width + grow, s.height(halves_[h]));
    s.resize(catalog_, half.width + grow, s.height(catalog_));
    // The text of an empty collection takes the whole half.
    const int info = s.find(catalog_, kInfoText);
    s.move(info, s.x(halves_[h]), s.y(halves_[h]));
    s.resize(info, s.width(halves_[h]), s.height(halves_[h]));
    if (static_cast<int>(slots_[h].size()) != columns * rows) {
        for (const int slot : slots_[h]) {
            s.remove(slot);
        }
        slots_[h].clear();
        const int top = (s.height(half.area) - (rows * kCellStep - (kCellStep - kCellSide))) / 2;
        for (int i = 0; i < columns * rows; ++i) {
            const int slot = s.load(kScripts, kCell, (i % columns) * kCellStep, top + (i / columns) * kCellStep, half.area);
            s.setImagePart(s.find(slot, kCellBackground), {kFramePlain * kCellSide, 0, (kFramePlain + 1) * kCellSide, kCellSide});
            s.setVisible(slot, false);
            slots_[h].push_back(slot);
        }
    }
    showPage();
}

void CatalogGrid::turnPage(int way) {
    page_ = std::max(0, page_ + way);
    showPage();
}

void CatalogGrid::pageKey(int way) {
    if (screen_ == nullptr || catalog_ < 0) {
        return;
    }
    for (int w = catalog_; w >= 0; w = screen_->parent(w)) {
        if (!screen_->visible(w)) {
            return;
        }
    }
    const std::size_t pageSize = std::max<std::size_t>(1, slots_[shownHalf()].size());
    if (way < 0 ? page_ > 0 : items_.size() > pageSize * (static_cast<std::size_t>(page_) + 1)) {
        closeDescription();
        turnPage(way < 0 ? -1 : 1);
    }
}

bool CatalogGrid::clicked(int window) {
    if (screen_ == nullptr || catalog_ < 0) {
        return false;
    }
    auto& s = *screen_;
    bool inside = false, inPopup = false;
    for (int w = window; w >= 0 && !inside && !inPopup; w = s.parent(w)) {
        inside = w == catalog_;
        inPopup = w == popup_;
    }
    if (inPopup) {
        return clickedPopup(window);
    }
    if (!inside) {
        return false;
    }
    const std::uint32_t id = s.id(window);
    const int parent = s.parent(window);
    // A cell's button picks its item, shown pressed, and opens its description.
    const auto& slots = slots_[shownHalf()];
    for (std::size_t i = 0; i < slots.size() && i < shown_.size(); ++i) {
        if (id == kCellButton && parent == slots[i] && shown_[i].guid != 0) {
            chosen_ = chosenNow_ = shown_[i].guid;
            for (std::size_t k = 0; k < slots.size(); ++k) {
                s.setChecked(s.find(slots[k], kCellButton), k == i);
            }
            showCollectionButtons();
            return true;
        }
    }
    const std::uint32_t here = kHalves[shownHalf()];
    if (id == kDeleteCustom && s.id(parent) == here + kRemoveBox) {
        deleteClick_ = chosen_;
        closeDescription();
        return true;
    }
    if (id == kOrganize) {
        collectionClick_ = CollectionClick{CollectionButton::Organize};
        return true;
    }
    if (id == kRemove && s.id(parent) == here + kRemoveBox) {
        if (chosen_) {
            collectionClick_ = CollectionClick{CollectionButton::Remove, *chosen_};
        }
        return true;
    }
    closeDescription();
    if (id == here + kPrevious) {
        turnPage(-1);
    } else if (id == here + kNext) {
        turnPage(1);
    } else if (id == here + kResize) {
        expanded_ = !expanded_;
        if (expanded_) {
            expandedLists_.insert(list_);
        } else {
            expandedLists_.erase(list_);
        }
        fit();
    }
    return true;
}

void CatalogGrid::pickFirst(std::size_t skipped) {
    const auto from = items_.begin() + static_cast<std::ptrdiff_t>(std::min(skipped, items_.size()));
    const auto first = std::find_if(from, items_.end(), [](std::uint32_t guid) { return guid != 0; });
    if (first == items_.end()) {
        return;
    }
    firstPicked_ = *first;
    choose(*first);
}

void CatalogGrid::choose(std::uint32_t guid) {
    chosen_ = guid;
    if (screen_ == nullptr) {
        return;
    }
    showDeleteButton();
    const auto& slots = slots_[shownHalf()];
    for (std::size_t i = 0; i < slots.size() && i < shown_.size(); ++i) {
        screen_->setChecked(screen_->find(slots[i], kCellButton), shown_[i].guid != 0 && shown_[i].guid == guid);
    }
}

void CatalogGrid::showItem(std::uint32_t guid) {
    chosen_ = guid;
    const auto it = std::find(items_.begin(), items_.end(), guid);
    if (screen_ == nullptr || it == items_.end()) {
        choose(guid);
        return;
    }
    const std::size_t pageSize = std::max<std::size_t>(1, slots_[shownHalf()].size());
    page_ = static_cast<int>(static_cast<std::size_t>(it - items_.begin()) / pageSize);
    showPage();
}

void CatalogGrid::showPage() {
    auto& s = *screen_;
    const int h = shownHalf();
    for (int i = 0; i < kHalfCount; ++i) {
        s.setVisible(halves_[i], i == h);
    }
    const auto& slots = slots_[h];
    const std::size_t pageSize = std::max<std::size_t>(1, slots.size());
    // A page past the end goes back to the last one with items on it.
    std::size_t first = static_cast<std::size_t>(page_) * pageSize;
    while (first != 0 && first >= items_.size()) {
        --page_;
        first -= pageSize;
    }
    shown_.assign(slots.size(), Shown{});
    for (std::size_t i = 0; i < slots.size(); ++i) {
        const bool shown = first + i < items_.size();
        s.setVisible(slots[i], shown);
        s.setVisible(s.find(slots[i], kCellPicture), false);
        if (shown) {
            shown_[i].guid = items_[first + i];
        }
        s.setVisible(s.find(slots[i], kCellCustomMark), shown && deletable_ && deletable_(shown_[i].guid));
        s.setChecked(s.find(slots[i], kCellButton), shown && chosen_ == shown_[i].guid);
    }
    showDeleteButton();
    s.setVisible(s.find(halves_[h], kHalves[h] + kPrevious), page_ != 0);
    s.setVisible(s.find(halves_[h], kHalves[h] + kNext), first + pageSize < items_.size());
    const int pages = static_cast<int>((items_.size() + pageSize - 1) / pageSize);
    bars_[h].set(s, pages, 1, page_);
    // Expand shows only when the collapsed catalog has more than one page. Collapse always shows.
    if (!expanded_) {
        s.setVisible(s.find(halves_[h], kHalves[h] + kResize), items_.size() > pageSize);
    }
    showCollectionButtons();
}

void CatalogGrid::showPictures(const Picture& picture) {
    if (screen_ == nullptr || catalog_ < 0 || !screen_->visible(catalog_)) {
        return;
    }
    const auto& slots = slots_[shownHalf()];
    for (std::size_t i = 0; i < shown_.size() && i < slots.size(); ++i) {
        if (shown_[i].guid == 0 || shown_[i].picture) {
            continue;
        }
        if (const auto* pixels = picture(shown_[i].guid)) {
            const int window = screen_->find(slots[i], kCellPicture);
            screen_->setImage(window, shown_[i].grey ? ts2::content::greyed(*pixels) : *pixels);
            screen_->setVisible(window, true);
            shown_[i].picture = true;
        }
    }
}

void CatalogGrid::showLooks(const std::function<CellLook(std::uint32_t guid)>& look) {
    if (screen_ == nullptr || catalog_ < 0 || !screen_->visible(catalog_)) {
        return;
    }
    const auto& slots = slots_[shownHalf()];
    for (std::size_t i = 0; i < shown_.size() && i < slots.size(); ++i) {
        if (shown_[i].guid == 0) {
            continue;
        }
        auto& s = *screen_;
        const CellLook now = look(shown_[i].guid);
        const bool unsellable = now.wholesale && !now.resellable;
        if (shown_[i].look != now) {
            const bool grey = unsellable || !now.fitsLot;
            if (grey != shown_[i].grey) {
                shown_[i].grey = grey;
                shown_[i].picture = false;
            }
            s.setTip(s.find(slots[i], kCellButton), now.tip);
            shown_[i].look = now;
        }
        const int frame = !now.affordable                  ? kFrameTooDear
                          : chosen_ == shown_[i].guid      ? kFrameChosen
                          : mouseOver(slots[i])            ? kFrameMouseOver
                                                           : kFramePlain;
        const std::uint32_t window = unsellable ? kCellNotResellable : now.wholesale && now.affordable ? kCellWholesale : kCellBackground;
        if (shown_[i].background == std::pair(window, frame)) {
            continue;
        }
        shown_[i].background = std::pair(window, frame);
        for (const std::uint32_t id : {kCellBackground, kCellWholesale, kCellNotResellable}) {
            s.setVisible(s.find(slots[i], id), id == window);
        }
        s.setImagePart(s.find(slots[i], kCellBackground), {frame * kCellSide, 0, (frame + 1) * kCellSide, kCellSide});
    }
}

void CatalogGrid::showDescription(const Description& description) {
    if (screen_ == nullptr || popup_ < 0) {
        return;
    }
    auto& s = *screen_;
    stripCount_ = std::min<std::size_t>(description.strips.size(), 2);
    folderButton_ = description.folderButton;
    for (std::size_t k = 0; k < 2; ++k) {
        strips_[k].set(k < stripCount_ ? &description.strips[k] : nullptr);
    }
    showStrips();
    s.setText(s.find(popup_, kPopupName), description.name + kPriceGap + description.price);
    s.setText(s.find(popup_, kPopupText), description.text);
    const int ratings = s.find(popup_, kPopupRatings);
    s.setText(ratings, description.ratings);
    s.setVisible(ratings, !description.ratings.empty());
    const int picture = s.find(popup_, kPopupPictureImage);
    s.setVisible(picture, description.picture != nullptr);
    if (description.picture != nullptr) {
        s.setImage(picture, *description.picture);
    }
    placeDescription();
    popupFade_.show(true);
    s.raise(popup_);
}

void CatalogGrid::pictureChanged(std::uint32_t guid) {
    for (auto& cell : shown_) {
        if (cell.guid == guid) {
            cell.picture = false;
        }
    }
}

void CatalogGrid::showDescriptionPicture(const ts2::tga::Pixels* picture) {
    if (screen_ == nullptr || popup_ < 0) {
        return;
    }
    const int window = screen_->find(popup_, kPopupPictureImage);
    screen_->setVisible(window, picture != nullptr);
    if (picture != nullptr) {
        screen_->setImage(window, *picture);
    }
}

std::optional<std::uint32_t> CatalogGrid::itemAt(int window) const {
    if (screen_ == nullptr) {
        return std::nullopt;
    }
    const auto& slots = slots_[shownHalf()];
    for (std::size_t i = 0; i < slots.size() && i < shown_.size(); ++i) {
        if (shown_[i].guid != 0 && (window == slots[i] || screen_->parent(window) == slots[i])) {
            return shown_[i].guid;
        }
    }
    return std::nullopt;
}

void CatalogGrid::showStripPictures(const std::vector<Strip>& strips) {
    for (std::size_t k = 0; k < stripCount_ && k < strips.size(); ++k) {
        strips_[k].setPictures(strips[k]);
    }
}

std::vector<std::size_t> CatalogGrid::chosenColours() const {
    std::vector<std::size_t> chosen;
    for (std::size_t k = 0; k < stripCount_; ++k) {
        chosen.push_back(strips_[k].choices()->chosen);
    }
    return chosen;
}

void CatalogGrid::showStrips() {
    auto& s = *screen_;
    const std::size_t longest = std::max(strips_[0].count(), strips_[1].count());
    s.setVisible(s.find(popup_, kPopupMoreChoices), stripCount_ > 1);
    const int divider = s.find(s.find(popup_, kPopupMoreChoices), kStripDivider);
    s.resize(divider, kSwatchStep * static_cast<int>(std::min<std::size_t>(longest, kSwatchesShown)) - kDividerShort, s.height(divider));
}

bool CatalogGrid::clickedPopup(int window) {
    auto& s = *screen_;
    for (std::size_t k = 0; k < stripCount_; ++k) {
        bool handled = false;
        const auto at = strips_[k].clicked(window, handled);
        if (at) {
            colourPicked_ = true;
            previewPicked_ = true;
            const auto& large = strips_[k].choices()->large;
            if (*at < large.size() && large[*at] != nullptr) {
                const int picture = s.find(popup_, kPopupPictureImage);
                s.setImage(picture, *large[*at]);
                s.setVisible(picture, true);
            }
        }
        if (handled) {
            return true;
        }
    }
    if (s.id(window) == kPopupButton && chosen_) {
        collectionClick_ = CollectionClick{CollectionButton::Add, *chosen_};
        return true;
    }
    return false;
}

void CatalogGrid::closeDescription() {
    chosen_.reset();
    if (screen_ != nullptr && popup_ >= 0) {
        popupFade_.show(false);
        for (const int slot : slots_[shownHalf()]) {
            screen_->setChecked(screen_->find(slot, kCellButton), false);
        }
        showCollectionButtons();
    }
}

void CatalogGrid::remove() {
    if (screen_ != nullptr && popup_ >= 0) {
        screen_->remove(popup_);
    }
    *this = CatalogGrid{};
}

bool CatalogGrid::mouseOver(int window) const {
    if (screen_ == nullptr || window < 0) {
        return false;
    }
    const auto [left, top] = screen_->position(window);
    return mouseX_ >= left && mouseY_ >= top && mouseX_ < left + screen_->width(window) && mouseY_ < top + screen_->height(window);
}

void CatalogGrid::mouseAt(int x, int y) {
    mouseX_ = x;
    mouseY_ = y;
    if (screen_ != nullptr && catalog_ >= 0) {
        bars_[shownHalf()].mouseMove(*screen_, x, y);
        followBar();
    }
    if (screen_ == nullptr || !popupFade_.shown()) {
        return;
    }
    if (!mouseOver(popup_) && !mouseOver(catalog_)) {
        popupFade_.show(false);
    }
}

void CatalogGrid::mouseButton(int x, int y, bool down) {
    if (screen_ == nullptr || catalog_ < 0) {
        return;
    }
    auto& bar = bars_[shownHalf()];
    if (down) {
        if (bar.mouseDown(*screen_, x, y, ts2::platform::ticksNs() / 1'000'000)) {
            closeDescription();
        }
    } else {
        bar.mouseUp(*screen_, x, y);
    }
    followBar();
}

void CatalogGrid::tick() {
    popupFade_.tick();
    if (screen_ != nullptr && catalog_ >= 0 && bars_[shownHalf()].tick(*screen_, ts2::platform::ticksNs() / 1'000'000)) {
        followBar();
    }
}

void CatalogGrid::followBar() {
    const int value = bars_[shownHalf()].value();
    if (value != page_) {
        page_ = value;
        showPage();
    }
}

void CatalogGrid::placeDescription() {
    auto& s = *screen_;
    const int name = s.find(popup_, kPopupName), text = s.find(popup_, kPopupText), ratings = s.find(popup_, kPopupRatings);
    const int choices = s.find(popup_, kPopupChoices), bottom = s.find(popup_, kPopupBottom);
    s.fitHeightToText(name);
    s.fitHeightToText(text);
    s.fitHeightToText(ratings);
    s.move(name, s.x(name), kNameTop);
    s.move(text, s.x(text), s.y(name) + s.height(name));
    s.move(ratings, s.x(ratings), s.y(text) + s.height(text));
    // Without ratings, the strips sit under the description, the second 5 pixels under the first.
    // Strips take no room when there are none.
    const int above = s.visible(ratings) ? ratings : text;
    const bool strips = stripCount_ > 0;
    s.setVisible(choices, strips);
    s.move(choices, s.x(choices), s.y(above) + s.height(above) + kChoicesGap);
    const int more = s.find(popup_, kPopupMoreChoices);
    const bool two = s.visible(more);
    s.move(more, s.x(more), s.y(choices) + s.height(choices) + kChoicesGap);
    const int last = !strips ? above : two ? more : choices;
    // The popup is never shorter than in its script.
    int height = std::max(s.y(last) + s.height(last) + kBottomGap + s.height(bottom), popupLeastHeight_);
    // The folder button and the bar beside the strips sit centred on them, the long bar beside two.
    // Without strips the button sits low on the right with no bar, at least 5 pixels under the
    // description, which makes the popup taller when it must.
    const int button = s.find(popup_, kPopupButton);
    s.setVisible(button, folderButton_);
    s.setVisible(s.find(popup_, kPopupShortBar), folderButton_ && strips && !two);
    s.setVisible(s.find(popup_, kPopupLongBar), folderButton_ && two);
    if (strips) {
        const int choicesMiddle = (s.y(choices) + s.y(last) + s.height(last)) / 2;
        for (const std::uint32_t id : {kPopupButton, kPopupShortBar, kPopupLongBar}) {
            const int w = s.find(popup_, id);
            s.move(w, s.x(w), choicesMiddle - s.height(w) / 2);
        }
    } else if (folderButton_) {
        int y = height - buttonMargin_ - s.height(button);
        const int gap = y - (s.y(text) + s.height(text));
        if (gap < kButtonGap) {
            height += kButtonGap - gap;
            y += kButtonGap - gap;
        }
        s.move(button, s.x(button), y);
    }
    s.move(bottom, s.x(bottom), height - s.height(bottom));
    const int background = s.find(popup_, kPopupBackground);
    s.resize(background, s.width(background), s.y(bottom) + kBackgroundOverlap);
    // The picture's frame sits centred up and down on the background, a pixel low.
    const int frame = s.find(popup_, kPopupPicture);
    s.move(frame, s.x(frame), (s.height(background) + kBackgroundOverlap - s.height(frame)) / 2);
    s.resize(popup_, s.width(popup_), s.y(bottom) + s.height(bottom));
    const int h = shownHalf();
    const int area = geometry_[h].area, anchor = s.find(halves_[h], kHalves[h] + kPopupAnchor);
    if (halves_[h] < 0 || area < 0 || anchor < 0) {
        return;
    }
    // The bottom strip joins the popup to the catalog's cells. It reaches past them by the overhang on
    // each side and keeps its margin from the popup's right end, so a narrow catalog has the popup
    // end just past it. Cells too wide for that have the strip as wide as the popup allows and the
    // popup centred on them.
    const int catalogX = s.position(area)[0], catalogWidth = s.width(area);
    const int width = s.width(popup_), room = width - 2 * bottomMargin_;
    int left = catalogX, stripX = 0, stripWidth = 0;
    if (room - 2 * bottomOverhang_ < catalogWidth) {
        left += (2 * bottomOverhang_ - room + catalogWidth) / 2;
        stripX = bottomMargin_;
        stripWidth = room;
    } else {
        stripWidth = catalogWidth + 2 * bottomOverhang_;
        stripX = width - bottomMargin_ - stripWidth;
    }
    int x = left - bottomOverhang_ - stripX;
    // The popup stays on the screen, its strip moved back so it still meets the catalog.
    int shift = 0;
    if (x < 0) {
        shift = -x;
    }
    if (x + width > s.size()[0]) {
        shift = s.size()[0] - (x + width);
    }
    x += shift;
    s.move(bottom, stripX - shift, s.y(bottom));
    s.resize(bottom, stripWidth, s.height(bottom));
    // Its bottom sits a pixel below the top of the catalog's hidden anchor.
    s.move(popup_, x, s.position(anchor)[1] + 1 - s.height(popup_));
}

} // namespace app
