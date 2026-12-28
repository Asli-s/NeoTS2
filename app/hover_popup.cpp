#include "hover_popup.hpp"

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11;
constexpr auto kDelay = std::chrono::milliseconds(500);
// The live panel's wants pop-out background and tile: while the pop-out shows, the pointer grows by
// the distance between their tops.
constexpr std::uint32_t kWantsPopout = 0x2E9CAC56, kWantsTile = 0xA94E97E5;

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

void HoverPopup::setHoverWindow(int window) {
    if (window != hoverWindow_ && over_) {
        hide();
        over_ = false;
    }
    hoverWindow_ = window;
}

// Whether the mouse at (x, y) goes to the window or one inside it, as the game sends a window the
// mouse coming and going: where two windows overlap, only the one on top has it.
bool HoverPopup::overHover(int x, int y) const {
    auto& s = *screen_;
    const int window = hoverWindow_ >= 0 ? hoverWindow_ : hover_ != 0 ? s.find(panel_, hover_) : -1;
    if (window < 0) {
        return false;
    }
    for (int w = s.mouseWindow(x, y); w >= 0; w = s.parent(w)) {
        if (w == window) {
            return true;
        }
    }
    return false;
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
        fade_.attachPopup(s, popup_);
        s.setPassive(popup_);
        measures_ = measurePopup(s, popup_, last_);
    }
    place(fill(popup_));
    filled_ = true;
    fade_.show(true);
    s.raise(popup_);
}

// While the wants pop-out showed as the mouse came, the pointer is its margin plus the pop-out's
// raise, and the popup is that much taller than the script's pointer.
void HoverPopup::place(int contentBottom) {
    auto& s = *screen_;
    const int anchor = s.find(panel_, anchor_);
    if (anchor < 0) {
        return;
    }
    const int pointerHeight = popoutRaise_ ? measures_.side + *popoutRaise_ : measures_.pointerHeight;
    int anchorX = 0, anchorY = 0;
    for (int w = anchor; w >= 0; w = s.parent(w)) {
        anchorX += s.x(w);
        anchorY += s.y(w);
    }
    placePopup(s, popup_, measures_, contentBottom + (pointerHeight - measures_.pointerHeight) + measures_.bottom, pointerHeight, anchorX,
               anchorY + s.height(anchor), s.width(anchor));
}

} // namespace app
