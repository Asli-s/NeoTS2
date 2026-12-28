#include "relationships_panel.hpp"

#include "content/ui_meters.hpp"
#include "ui/edge_upscale.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kImages = 0x499DB772;
constexpr std::uint32_t kThumbnailScript = 0x49065005;

// The panel: its collapsed (one row) and expanded (two rows) halves, each with its thumbnail area,
// page buttons, expand or collapse button and art. The filter buttons sit in both.
constexpr std::uint32_t kCollapsed = 0x1000, kExpanded = 0x2000;
constexpr std::uint32_t kCollapsedArea = 0x1006, kExpandedArea = 0x2006;
constexpr std::uint32_t kPrevious[] = {0x1004, 0x2004}, kNext[] = {0x1005, 0x2005};
constexpr std::uint32_t kExpand = 0x1009, kCollapse = 0x2009, kFamilyTree = 0x0BA1677F;
constexpr std::uint32_t kMaximizedArt[] = {0x10A1, 0x10A3, 0x20A1, 0x20A3}, kMinimizedArt[] = {0x1001, 0x1003, 0x2001, 0x2003};
constexpr int kColumns = 6, kCollapsedRows = 1, kExpandedRows = 2;
constexpr int kThumbWidth = 62, kThumbHeight = 108;
// Filter buttons by filter (1 household, 2 family, 3 friends, 4 chemistry, 5 all).
constexpr std::uint32_t kFilters[] = {0x0BA16776, 0x0BA16779, 0x0BA16778, 0x0BA16775, 0x0BA16777};
constexpr int kChemistryFilter = 4, kAllFilter = 5;

// A thumbnail's windows: the daily and lifetime meters (fill 3, hidden gradient 4), their numbers,
// the portrait, the icon slots, the family icon, the enemy and contact overlays, chemistry and pet
// icons.
constexpr std::uint32_t kDailyMeter = 0xA1, kLifetimeMeter = 0xA2, kMeterFill = 3;
constexpr std::uint32_t kDailyNumber = 0xA9, kLifetimeNumber = 0xAA, kPortrait = 0xA3, kFrame = 0xA4;
constexpr std::uint32_t kLoveIcon = 0xA5, kFriendIcon = 0xA6, kCoupleIcon = 0xA7, kBestIcon = 0xA8, kFamilyIcon = 0xAB;
constexpr std::uint32_t kEnemy = 0xF0, kContact = 0xFA;
constexpr std::uint32_t kChemistryIcons[] = {0xC0, 0xC1, 0xC2, 0xC3, 0xC4};
constexpr std::uint32_t kPackIcon = 0xC5, kMasterIcon = 0xC6, kPetFamilyIcon = 0xC7, kPetFriendIcon = 0xC8, kMaleIcon = 0xC9,
                        kFemaleIcon = 0xCA, kMineIcon = 0xCB, kPetEnemyIcon = 0xCC, kPetBestFriendIcon = 0xCD;
constexpr std::uint32_t kGradient = 0xA9300047, kDailyFillPicture = 0xAB201735, kLifetimeFillPicture = 0xAB201745;
constexpr std::uint32_t kIconStrip = 0xA9300037, kEnemyStrip = 0xAB201698, kContactStrip = 0xAB201699;
constexpr int kIconFrames = 12, kOverlayFrames = 24, kOverlayWidth = 50;

// Relationship flags (value 1).
bool flag(const RelationshipsPanel::Person& p, int bit) { return (p.flags & (1 << bit)) != 0; }
constexpr float kShownAbove = 0.001f;

bool listed(const RelationshipsPanel::Person& p, int filter) {
    if (p.skip || !flag(p, 15)) {
        return false;
    }
    switch (filter) {
    case 1: return p.household;
    case 2: return p.family;
    case 3: return flag(p, 4) || flag(p, 5) || p.contact > kShownAbove;
    case 4: return p.chemistry >= 5;
    default: return true;
    }
}

// The relationship popup (UI script 0x4906502B): the Sim's name, the selected Sim's feeling about it,
// the kind of relationship and "Furious" beside it. Its texts are lines of Live text table 0x84, or
// 0xE9 when a pet is either Sim, picked as the game picks them (line numbers from 1, 0 for none).
constexpr std::uint32_t kPopupScript = 0x4906502B, kPopupName = 0xA1, kPopupDescription = 0xA2, kPopupType = 0xA3,
                        kPopupFurious = 0xA4;
constexpr std::uint32_t kLiveText = 0x7F96C284, kPeopleLines = 0x84, kPetLines = 0xE9;
// The marker under the popup's pointer, collapsed and expanded.
constexpr std::uint32_t kPopupMarker[] = {0x1007, 0x2007};

struct PopupLines {
    std::uint32_t description = 0, type = 0;
};

// Both Sims people: the first of these that holds.
PopupLines peopleLines(const RelationshipsPanel::Person& p) {
    if (flag(p, 3)) return {3, 0x19};    // married
    if (flag(p, 2)) return {0xC, 0x18};  // engaged
    if (flag(p, 6)) return {6, 0x1C};    // going steady
    if (flag(p, 1)) return {4, 0x1A};    // love
    if (flag(p, 0)) return {5, 0x1B};    // crush
    if (p.family) return {0xD, 0x23};
    if (p.coins) return {0x2A, 0x29};    // best friends forever
    if (flag(p, 5)) return {7, 0x1D};    // best friend
    if (flag(p, 4)) return {8, 0x1E};    // friend
    if (flag(p, 7)) return {9, 0x1F};    // enemy
    if (p.contact > kShownAbove) return {0xB, 0x25};
    if (p.lifetime >= 5 || p.lifetime <= -5) return {0xA, 0x20};  // acquaintance
    return {0xB, 0x21};                                            // just met
}

// A pet is the selected Sim or the other (species 1 and 2 dogs and cats, 3 the third kind).
PopupLines petLines(const RelationshipsPanel::Person& p, std::int16_t selected) {
    const std::int16_t other = p.species;
    const bool enemy = flag(p, 7);
    if (selected == 0) {
        if (other >= 1 && other <= 2 && flag(p, 10)) return {0xE, 0xD};
        if (other < 1 || other > 3) return {};
        if (flag(p, 13)) return {0x16, 0x15};
        if (flag(p, 12)) return {0x14, 0x13};
        return enemy ? PopupLines{6, 5} : PopupLines{0x18, 0x17};
    }
    if (selected >= 1 && selected <= 2) {
        if (other == 0) {
            if (flag(p, 10)) return {0xC, 0xB};
            if (flag(p, 9)) return {8, 7};
            return enemy ? PopupLines{2, 1} : PopupLines{0x1A, 0x19};
        }
        if (other < 1 || other > 3) return {};
        if (flag(p, 9)) return {0xA, 9};
        return enemy ? PopupLines{4, 3} : PopupLines{0x1C, 0x1B};
    }
    if (selected == 3) {
        if (other == 0) {
            if (flag(p, 11)) return {0x10, 0xF};
            return enemy ? PopupLines{2, 1} : PopupLines{0x1A, 0x19};
        }
        if (other < 1 || other > 3) return {};
        if (flag(p, 11)) return {0x12, 0x11};
        return enemy ? PopupLines{4, 3} : PopupLines{0x1C, 0x1B};
    }
    return {};
}

// The overlay frame for a value 0..1 (1 the first frame).
int overlayFrame(float v) { return std::clamp(static_cast<int>((1.0f - v) * kOverlayFrames), 0, kOverlayFrames - 1); }

// The picture of a thumbnail's portrait window, from its script: the shape portraits are cut to
// (rounded, inside the frame). Empty when the script has none.
ts2::tga::Pixels portraitShape(ts2::ui::Screen& screen) {
    const auto script = screen.data().script(kScripts, kThumbnailScript);
    if (!script || script->empty()) {
        return {};
    }
    const auto& children = script->front().children;
    const auto it = std::find_if(children.begin(), children.end(), [](const ts2::ui::Window& w) { return w.number("id") == kPortrait; });
    const auto image = it != children.end() ? it->list("image") : std::vector<std::int64_t>{};
    if (image.size() < 2) {
        return {};
    }
    return screen.data()
        .image(static_cast<std::uint32_t>(image[image.size() - 2]), static_cast<std::uint32_t>(image.back()))
        .value_or(ts2::tga::Pixels{});
}

} // namespace

void RelationshipsPanel::attach(ts2::ui::Screen& screen, int content) {
    drag_.reset();
    screen_ = &screen;
    content_ = content;
    gradient_ = screen.data().image(kImages, kGradient).value_or(ts2::tga::Pixels{});
    dailyFill_ = screen.data().image(kImages, kDailyFillPicture).value_or(ts2::tga::Pixels{});
    lifetimeFill_ = screen.data().image(kImages, kLifetimeFillPicture).value_or(ts2::tga::Pixels{});
    icons_ = screen.data().image(kImages, kIconStrip).value_or(ts2::tga::Pixels{});
    enemies_ = screen.data().image(kImages, kEnemyStrip).value_or(ts2::tga::Pixels{});
    contacts_ = screen.data().image(kImages, kContactStrip).value_or(ts2::tga::Pixels{});
    portraitShape_ = portraitShape(screen);
    makeThumbnails(screen.find(screen.find(content, kCollapsed), kCollapsedArea), kCollapsedRows, collapsed_);
    makeThumbnails(screen.find(screen.find(content, kExpanded), kExpandedArea), kExpandedRows, expandedThumbs_);
    layout();
}

void RelationshipsPanel::makeThumbnails(int area, int rows, std::vector<Thumbnail>& out) {
    auto& s = *screen_;
    const int columns = std::min(kColumns, s.width(area) / kThumbWidth), left = (s.width(area) - columns * kThumbWidth) / 2;
    for (int i = 0; i < columns * rows; ++i) {
        const int x = left + i % columns * kThumbWidth, y = i / columns * kThumbHeight;
        Thumbnail t;
        t.window = s.load(kScripts, kThumbnailScript, x, y, area);
        if (t.window < 0) {
            break;
        }
        t.daily = s.find(s.find(t.window, kDailyMeter), kMeterFill);
        t.lifetime = s.find(s.find(t.window, kLifetimeMeter), kMeterFill);
        s.setVisible(t.window, false);
        out.push_back(t);
    }
}

bool RelationshipsPanel::clicked(int window) {
    if (screen_ == nullptr || content_ < 0) {
        return false;
    }
    auto& s = *screen_;
    const std::uint32_t id = s.id(window);
    bool inside = false;
    for (int w = window; w >= 0 && !inside; w = s.parent(w)) {
        inside = w == content_;
    }
    if (!inside) {
        return false;
    }
    bool handled = true;
    if (id == kPrevious[0] || id == kPrevious[1]) {
        page_ = std::max(0, page_ - 1);
    } else if (id == kNext[0] || id == kNext[1]) {
        ++page_;
    } else if (id == kExpand || id == kCollapse) {
        expanded_ = id == kExpand;
    } else if (id == kFamilyTree) {
        familyTreeClicked_ = true;
        return true;
    } else if (const auto* f = std::find(std::begin(kFilters), std::end(kFilters), id); f != std::end(kFilters)) {
        clearSelection();
        filter_ = static_cast<int>(f - std::begin(kFilters)) + 1;
        page_ = 0;
    } else if (id == kFrame) {
        // A click on a thumbnail picks its Sim.
        for (const auto& t : expanded_ ? expandedThumbs_ : collapsed_) {
            if (t.shown && s.parent(window) == t.window) {
                select(t.shown->neighbor);
                return true;
            }
        }
        handled = false;
    } else {
        handled = false;
    }
    if (handled) {
        drag_.reset();
        layout();
    }
    return handled;
}

int RelationshipsPanel::tileArea() const {
    return screen_->find(screen_->find(content_, expanded_ ? kExpanded : kCollapsed), expanded_ ? kExpandedArea : kCollapsedArea);
}

void RelationshipsPanel::select(std::int16_t neighbor) {
    const auto it = std::find_if(listed_.begin(), listed_.end(), [&](const Person& p) { return p.neighbor == neighbor; });
    if (it == listed_.end()) {
        clearSelection();
        return;
    }
    selected_ = neighbor;
    auto& s = *screen_;
    for (auto* thumbs : {&collapsed_, &expandedThumbs_}) {
        for (const auto& t : *thumbs) {
            s.setChecked(s.find(t.window, kFrame), t.shown && t.shown->neighbor == selected_);
        }
    }
    if (popup_ < 0) {
        // A window of its own over the whole screen, so the panel's area doesn't cut it off.
        popup_ = s.load(kScripts, kPopupScript, 0, 0);
        if (popup_ < 0) {
            return;
        }
        popupFade_.attachPopup(s, popup_);
        s.setPassive(popup_);
        popupLeastHeight_ = s.height(popup_);
        popupMeasures_ = measurePopup(s, popup_, kPopupType);
        s.setWrapped(s.find(popup_, kPopupDescription), true);
    }
    fillPopup(*it);
    popupFade_.show(true);
    s.raise(popup_);
}

void RelationshipsPanel::clearSelection() {
    selected_ = 0;
    if (screen_ == nullptr) {
        return;
    }
    popupFade_.show(false);
    for (auto* thumbs : {&collapsed_, &expandedThumbs_}) {
        for (const auto& t : *thumbs) {
            screen_->setChecked(screen_->find(t.window, kFrame), false);
        }
    }
}

// The description takes its text's height. The kind of relationship stands under it with "Furious"
// on the same line at its right, shown only while the selected Sim is furious, and the popup keeps
// the room under each it had before, never shorter than the script.
void RelationshipsPanel::fillPopup(const Person& p) {
    auto& s = *screen_;
    auto part = [&](std::uint32_t id) { return s.find(popup_, id); };
    auto bottomOf = [&](int w) { return s.y(w) + s.height(w); };
    const bool pets = species_ != 0 || p.species != 0;
    const PopupLines lines = pets ? petLines(p, species_) : peopleLines(p);
    auto line = [&](std::uint32_t n) { return n != 0 ? s.data().text(kLiveText, (pets ? kPetLines : kPeopleLines) << 16 | n) : std::string{}; };

    s.setText(part(kPopupName), p.name);
    const int description = part(kPopupDescription);
    s.setText(description, line(lines.description));
    s.fitHeightToText(description);
    const int textBottom = bottomOf(description);
    const int rootHeight = s.height(popup_);
    int height = 0;
    if (const int type = part(kPopupType); type >= 0) {
        const int room = rootHeight - bottomOf(type);
        s.move(type, s.x(type), textBottom);
        s.setText(type, line(lines.type));
        s.fitHeightToText(type);
        height = bottomOf(type) + room;
    }
    if (const int furious = part(kPopupFurious); furious >= 0) {
        s.setVisible(furious, p.enemy > kShownAbove);
        const int room = rootHeight - bottomOf(furious);
        const int right = s.x(furious) + s.width(furious), keptHeight = s.height(furious);
        s.fitToText(furious);
        s.resize(furious, s.width(furious), keptHeight);
        s.move(furious, right - s.width(furious), textBottom);
        height = std::max(height, bottomOf(furious) + room);
    }
    height = std::max(height, popupLeastHeight_);

    // Centred over the thumbnails, its pointer on the marker.
    const int half = s.find(content_, expanded_ ? kExpanded : kCollapsed);
    const int area = tileArea(), marker = s.find(half, kPopupMarker[expanded_ ? 1 : 0]);
    if (area < 0 || marker < 0) {
        return;
    }
    auto screenAt = [&](int window) {
        std::array<int, 2> at{0, 0};
        for (int w = window; w >= 0; w = s.parent(w)) {
            at[0] += s.x(w);
            at[1] += s.y(w);
        }
        return at;
    };
    const auto areaAt = screenAt(area), markerAt = screenAt(marker);
    placePopup(s, popup_, popupMeasures_, height, popupMeasures_.pointerHeight, areaAt[0], markerAt[1] + s.height(marker), s.width(area));
}

std::optional<std::array<int, 2>> RelationshipsPanel::shownTileArea() const {
    const auto& s = *screen_;
    const int area = tileArea();
    if (area < 0) {
        return std::nullopt;
    }
    std::array<int, 2> at{};
    for (int w = area; w >= 0; w = s.parent(w)) {
        if (!s.visible(w)) {
            return std::nullopt;
        }
        at[0] += s.x(w);
        at[1] += s.y(w);
    }
    return at;
}

void RelationshipsPanel::setMeterDrag(bool on) {
    meterDrag_ = on;
    if (!on) {
        drag_.reset();
    }
}

void RelationshipsPanel::mouseButton(int x, int y, bool down) {
    if (!down) {
        drag_.reset();
        return;
    }
    if (screen_ == nullptr || !meterDrag_) {
        return;
    }
    auto& thumbs = expanded_ ? expandedThumbs_ : collapsed_;
    for (auto& t : thumbs) {
        bool visible = t.shown.has_value();
        for (int w = t.window; w >= 0 && visible; w = screen_->parent(w)) {
            visible = screen_->visible(w);
        }
        if (!visible) {
            continue;
        }
        for (std::size_t index : {std::size_t{0}, std::size_t{2}}) {
            const bool daily = index == 0;
            const int fill = daily ? t.daily : t.lifetime;
            if (fill < 0) {
                continue;
            }
            const auto at = screen_->position(fill);
            if (x > at[0] && x < at[0] + screen_->width(fill) && y > at[1] && y < at[1] + screen_->height(fill)) {
                drag_ = Drag{fill, daily ? &t.dailyRow : &t.lifetimeRow, daily ? &dailyFill_ : &lifetimeFill_, t.shown->neighbor, index,
                             daily ? t.shown->daily : t.shown->lifetime};
                dragMeter(x);
                return;
            }
        }
    }
}

// The fill's width spans -100 to 100, rounded down.
void RelationshipsPanel::dragMeter(int x) {
    constexpr int kLow = -100, kHigh = 100;
    const auto at = screen_->position(drag_->fill);
    const int width = screen_->width(drag_->fill);
    if (width <= 0) {
        return;
    }
    const int dx = std::clamp(x, at[0], at[0] + width) - at[0];
    const float v = static_cast<float>(dx) * (static_cast<float>(kHigh - kLow) / static_cast<float>(width)) + static_cast<float>(kLow);
    const int value = std::clamp(static_cast<int>(std::floor(v)), kLow, kHigh);
    if (value == drag_->value) {
        return;
    }
    drag_->value = value;
    showMeter(drag_->fill, value, *drag_->shownRow, *drag_->fillPicture);
    meterEdits_.push_back({drag_->neighbor, drag_->index, value});
}

// The popup hides when the panel hides or the mouse leaves the thumbnails. The pick stays.
void RelationshipsPanel::mouseAt(int x, int y) {
    if (drag_ && screen_ != nullptr) {
        dragMeter(x);
    }
    if (screen_ == nullptr || !popupFade_.shown()) {
        return;
    }
    const auto at = shownTileArea();
    const int area = tileArea();
    if (!at || x < (*at)[0] || y < (*at)[1] || x >= (*at)[0] + screen_->width(area) || y >= (*at)[1] + screen_->height(area)) {
        popupFade_.show(false);
    }
}

void RelationshipsPanel::tick() {
    if (screen_ != nullptr && popupFade_.shown() && !shownTileArea()) {
        popupFade_.show(false);
    }
    popupFade_.tick();
}

void RelationshipsPanel::setMaximized(bool maximized) {
    if (screen_ == nullptr) {
        return;
    }
    for (std::size_t i = 0; i < std::size(kMaximizedArt); ++i) {
        screen_->setVisible(screen_->find(content_, kMaximizedArt[i]), maximized);
        screen_->setVisible(screen_->find(content_, kMinimizedArt[i]), !maximized);
    }
}

void RelationshipsPanel::show(std::vector<Person> people, std::int16_t species) {
    if (screen_ == nullptr) {
        return;
    }
    std::erase_if(people, [&](const Person& p) { return !listed(p, filter_); });
    if (filter_ == kChemistryFilter) {
        std::stable_sort(people.begin(), people.end(), [](const Person& a, const Person& b) { return a.chemistryKey > b.chemistryKey; });
    } else {
        std::stable_sort(people.begin(), people.end(), [](const Person& a, const Person& b) {
            if (a.sortGroup != b.sortGroup) return a.sortGroup < b.sortGroup;
            if (a.lifetime != b.lifetime) return a.lifetime > b.lifetime;
            if (const int c = a.sortName.compare(b.sortName); c != 0) return c < 0;
            return a.sortName2 < b.sortName2;
        });
    }
    // The page stays while the list keeps its size.
    if (people.size() != listed_.size()) {
        page_ = 0;
    }
    const bool changed = people != listed_;
    listed_ = std::move(people);
    // A pet's list has the chemistry filter greyed out, as in the game.
    if (species != species_) {
        for (const std::uint32_t half : {kCollapsed, kExpanded}) {
            screen_->setEnabled(screen_->find(screen_->find(content_, half), kFilters[kChemistryFilter - 1]), species == 0);
        }
    }
    species_ = species;
    layout();
    // A new list fills the popup again for the picked Sim, or hides it when that Sim has gone.
    if (changed && selected_ != 0 && popupFade_.shown()) {
        select(selected_);
    }
}

void RelationshipsPanel::layout() {
    auto& s = *screen_;
    s.setVisible(s.find(content_, kCollapsed), !expanded_);
    s.setVisible(s.find(content_, kExpanded), expanded_);
    for (std::size_t i = 0; i < std::size(kFilters); ++i) {
        for (const std::uint32_t half : {kCollapsed, kExpanded}) {
            s.setChecked(s.find(s.find(content_, half), kFilters[i]), static_cast<int>(i) + 1 == filter_);
        }
    }
    auto& thumbs = expanded_ ? expandedThumbs_ : collapsed_;
    const std::size_t pageSize = thumbs.empty() ? 1 : thumbs.size();
    // A page past the end goes back to the last one with Sims on it.
    std::size_t first = static_cast<std::size_t>(page_) * pageSize;
    while (first != 0 && first >= listed_.size()) {
        --page_;
        first -= pageSize;
    }
    for (std::size_t i = 0; i < thumbs.size(); ++i) {
        const bool shown = first + i < listed_.size();
        s.setVisible(thumbs[i].window, shown);
        if (shown) {
            showThumbnail(thumbs[i], listed_[first + i], species_);
        }
    }
    // The page buttons show only when they lead somewhere.
    const int half = s.find(content_, expanded_ ? kExpanded : kCollapsed);
    const std::size_t at = expanded_ ? 1 : 0;
    s.setVisible(s.find(half, kPrevious[at]), page_ != 0);
    s.setVisible(s.find(half, kNext[at]), first + pageSize < listed_.size());
}

void RelationshipsPanel::showThumbnail(Thumbnail& t, const Person& p, std::int16_t species) {
    if (t.shown == p && t.shownFilter == filter_ && t.shownSpecies == species) {
        return;
    }
    t.shown = p;
    t.shownFilter = filter_;
    t.shownSpecies = species;
    auto& s = *screen_;
    auto window = [&](std::uint32_t id) { return s.find(t.window, id); };
    showMeter(t.daily, p.daily, t.dailyRow, dailyFill_);
    showMeter(t.lifetime, p.lifetime, t.lifetimeRow, lifetimeFill_);
    for (const auto& [id, value] : {std::pair{kDailyNumber, p.daily}, std::pair{kLifetimeNumber, p.lifetime}}) {
        const std::string text = std::to_string(value);
        if (s.text(window(id)) != text) {
            s.setText(window(id), text);
        }
    }
    s.setVisible(window(kPortrait), p.picture != nullptr);
    if (p.picture) {
        // Scaled to the window's picture and cut to its shape, as the game shows it.
        const auto& shape = portraitShape_;
        s.setImage(window(kPortrait), shape.width > 0 ? ts2::ui::cutToShape(*p.picture, shape, s.uiSize())
                                                      : *p.picture);
    }
    s.setChecked(window(kFrame), p.neighbor == selected_);
    s.setTip(window(kFrame), p.name);

    // A Sim's thumbnail shows the people icons. A pet's (or a pet's own list) shows the pet icons.
    const bool petMode = p.pet || species != 0;
    auto icon = [&](std::uint32_t id, int frame) {
        s.setVisible(window(id), frame >= 0 && !petMode);
        if (frame >= 0 && !petMode) {
            showFrame(window(id), icons_, frame, icons_.width / kIconFrames);
        }
    };
    icon(kLoveIcon, flag(p, 0) ? 1 : -1);
    icon(kFriendIcon, flag(p, 4) || p.contact > kShownAbove ? 7 : -1);
    icon(kCoupleIcon, flag(p, 3) ? 5 : flag(p, 2) ? 6 : flag(p, 6) ? 10 : flag(p, 1) ? 0 : -1);
    icon(kBestIcon, p.coins ? 11 : flag(p, 5) ? 9 : flag(p, 7) ? 8 : -1);
    s.setVisible(window(kFamilyIcon), p.family && !p.pet && !petMode);

    const bool enemy = p.enemy > kShownAbove, contact = !enemy && p.contact > kShownAbove;
    s.setVisible(window(kEnemy), enemy);
    s.setVisible(window(kContact), contact);
    if (enemy) {
        showFrame(window(kEnemy), enemies_, overlayFrame(p.enemy), kOverlayWidth);
    } else if (contact) {
        showFrame(window(kContact), contacts_, overlayFrame(p.contact), kOverlayWidth);
    }

    // Chemistry shows in the chemistry and all filters: levels 1-3 bad, 4 none, then mild, medium, strong.
    const bool chemistry = filter_ == kChemistryFilter || filter_ == kAllFilter;
    const int level = p.chemistry <= 0 || p.chemistry > 7 ? -1 : p.chemistry <= 3 ? 0 : p.chemistry - 3;
    for (int i = 0; i < 5; ++i) {
        s.setVisible(window(kChemistryIcons[i]), chemistry && i == level);
    }

    s.setVisible(window(kPackIcon), petMode && flag(p, 9) && (species == 1 || species == 2));
    s.setVisible(window(kPetFamilyIcon), petMode && p.family && p.pet);
    s.setVisible(window(kPetFriendIcon), petMode && flag(p, 12) && species == 0 && p.pet);
    s.setVisible(window(kPetBestFriendIcon), petMode && flag(p, 13) && species == 0 && p.pet);
    s.setVisible(window(kMasterIcon), petMode && flag(p, 10));
    s.setVisible(window(kMineIcon), petMode && flag(p, 11) && species == 3);
    s.setVisible(window(kPetEnemyIcon), petMode && flag(p, 7));
    s.setVisible(window(kMaleIcon), petMode && p.pet && !p.female);
    s.setVisible(window(kFemaleIcon), petMode && p.pet && p.female);
}

void RelationshipsPanel::showMeter(int fill, int value, int& shownRow, const ts2::tga::Pixels& fillPicture) {
    // Every row of the fill takes one row of the gradient, picked by the value.
    const int row = ts2::content::meterRow(value, -100, 100, static_cast<int>(gradient_.height));
    if (fill < 0 || row == shownRow || gradient_.height == 0) {
        return;
    }
    shownRow = row;
    screen_->setImage(fill, ts2::content::paintBar(fillPicture, gradient_, row));
}

void RelationshipsPanel::showFrame(int window, const ts2::tga::Pixels& strip, int frame, int frameWidth) {
    if (window < 0 || frameWidth <= 0) {
        return;
    }
    const auto w = static_cast<std::uint32_t>(screen_->width(window)), h = static_cast<std::uint32_t>(screen_->height(window));
    screen_->setImage(window, ts2::content::placed(strip, w, h, -frame * frameWidth, 0));
}

} // namespace app
