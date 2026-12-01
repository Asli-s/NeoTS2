#include "hover_popup.hpp"

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11;
constexpr auto kDelay = std::chrono::milliseconds(500);
// The live panel's wants pop-out background and tile: while the pop-out shows, the pointer grows by
// the distance between their tops.
constexpr std::uint32_t kWantsPopout = 0x2E9CAC56, kWantsTile = 0xA94E97E5;
// Every such popup's background and pointer, and the pointer's marker child, whose left edge is the
// pointer's margin beside the anchor.
constexpr std::uint32_t kBackground = 0x1, kPointer = 0x2, kPointerMarker = 0x1;

} // namespace

void HoverPopup::attach(ts2::ui::Screen& screen, int panel, std::uint32_t script, std::uint32_t last) {
    screen_ = &screen;
    panel_ = panel;
    script_ = script;
    last_ = last;
}

void HoverPopup::setPlace(std::uint32_t hover, std::uint32_t anchor) {
    if (hover != hover_ && over_) {
        hide();
        over_ = false;
    }
    hover_ = hover;
    anchor_ = anchor;
}

bool HoverPopup::overHover(int x, int y) const {
    auto& s = *screen_;
    const int window = s.find(panel_, hover_);
    if (window < 0) {
        return false;
    }
    int left = 0, top = 0;
    for (int w = window; w >= 0; w = s.parent(w)) {
        if (!s.visible(w)) {
            return false;
        }
        left += s.x(w);
        top += s.y(w);
    }
    return x >= left && y >= top && x < left + s.width(window) && y < top + s.height(window);
}

void HoverPopup::mouseAt(int x, int y) {
    if (screen_ == nullptr) {
        return;
    }
    mouseX_ = x;
    mouseY_ = y;
    const bool over = overHover(x, y);
    if (over && !over_) {
        since_ = std::chrono::steady_clock::now();
        filled_ = false;
        // The pointer's height is taken as the mouse comes. While the wants pop-out shows, it
        // grows by the distance between the pop-out's top and the wants tile's.
        auto& s = *screen_;
        const int popout = s.find(panel_, kWantsPopout), tile = s.find(panel_, kWantsTile);
        popoutRaise_.reset();
        if (growsWithPopout_ && popout >= 0 && tile >= 0 && s.visible(popout)) {
            popoutRaise_ = s.y(tile) - s.y(popout);
        }
    } else if (!over && over_) {
        hide();
    }
    over_ = over;
}

void HoverPopup::hide() {
    filled_ = false;
    fade_.show(false);
}

void HoverPopup::update(const std::function<int(int popup)>& fill) {
    if (screen_ == nullptr || !over_) {
        return;
    }
    // The popup hides as soon as the mouse is off its window or that window is hidden, without
    // waiting for the mouse to move.
    if (!overHover(mouseX_, mouseY_)) {
        hide();
        over_ = false;
        return;
    }
    if (filled_ || std::chrono::steady_clock::now() - since_ < kDelay) {
        return;
    }
    auto& s = *screen_;
    if (popup_ < 0) {
        // A window of its own over the whole screen, so the panel's area doesn't cut it off.
        popup_ = s.load(kScripts, script_, 0, 0);
        if (popup_ < 0) {
            return;
        }
        fade_.attach(s, popup_);
        s.setPassive(popup_);
        // The pointer's measures as the script has them, which the layout keeps.
        const int pointer = s.find(popup_, kPointer), background = s.find(popup_, kBackground), last = s.find(popup_, last_);
        if (pointer >= 0 && background >= 0 && last >= 0) {
            measures_.pointerHeight = s.height(pointer);
            measures_.overlap = s.y(background) + s.height(background) - s.y(pointer);
            measures_.right = s.width(popup_) - s.x(pointer) - s.width(pointer);
            measures_.side = s.x(s.find(pointer, kPointerMarker));
            measures_.bottom = s.height(popup_) - s.y(last) - s.height(last);
        }
    }
    place(fill(popup_));
    filled_ = true;
    fade_.show(true);
    s.raise(popup_);
}

// The pointer runs down from the background to the popup's bottom, which stands on the anchor.
// While the wants pop-out showed as the mouse came, the pointer is its margin plus the pop-out's
// raise, and the popup is that much taller than the script's pointer.
void HoverPopup::place(int contentBottom) {
    auto& s = *screen_;
    const int background = s.find(popup_, kBackground), pointer = s.find(popup_, kPointer), anchor = s.find(panel_, anchor_);
    if (background < 0 || pointer < 0 || anchor < 0) {
        return;
    }
    const int pointerHeight = popoutRaise_ ? measures_.side + *popoutRaise_ : measures_.pointerHeight;
    const int height = contentBottom + (pointerHeight - measures_.pointerHeight) + measures_.bottom;
    const int width = s.width(popup_);
    s.resize(popup_, width, height);
    s.resize(background, width, height - pointerHeight + measures_.overlap - s.y(background));
    // The pointer is the anchor's width and its margin each side, and keeps its right edge.
    const int pointerWidth = s.width(anchor) + 2 * measures_.side;
    s.resize(pointer, pointerWidth, pointerHeight);
    s.move(pointer, width - measures_.right - pointerWidth, height - pointerHeight);
    int anchorX = 0, anchorY = 0;
    for (int w = anchor; w >= 0; w = s.parent(w)) {
        anchorX += s.x(w);
        anchorY += s.y(w);
    }
    s.move(popup_, anchorX - measures_.side - s.x(pointer), anchorY + s.height(anchor) - height);
}

} // namespace app
