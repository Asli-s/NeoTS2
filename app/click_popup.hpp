#pragma once

#include "popup_fade.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstdint>
#include <functional>

namespace app {

// A popup a button opens at once, as Simology's reputation and bio popups open: it fades in over the
// screen with its marker window (id 0xAAAA, whose text names the anchor) on an anchor of the page it
// belongs to, kept inside the screen. It fades out once the mouse leaves the rectangle around the
// popup and the button that opened it, or the button or a window above it is hidden.
class ClickPopup {
public:
    // `page` is the window the anchor is in, `script` the popup's UI script.
    void attach(ts2::ui::Screen& screen, int page, std::uint32_t script);

    // Loads the popup when it isn't yet, lets `fill` fill its root window, places and shows it.
    // `button` is the window that opened it.
    void show(int button, const std::function<void(int popup)>& fill);
    void hide() { fade_.show(false); }
    void close() {
        fade_.show(false);
        fade_.jump();
    }
    bool shown() const { return fade_.shown(); }
    // The popup's root window, -1 before it is first shown.
    int window() const { return popup_; }

    // The mouse at (x, y) in screen pixels.
    void mouseAt(int x, int y) {
        mouseX_ = x;
        mouseY_ = y;
    }
    // Hides the popup when the mouse is off it and its button or the button isn't showing, and moves
    // the fade on. Call it every frame.
    void tick();

private:
    void place();

    ts2::ui::Screen* screen_ = nullptr;
    int page_ = -1, popup_ = -1, button_ = -1;
    int mouseX_ = 0, mouseY_ = 0;
    std::array<int, 4> hoverArea_{};  // left, top, right, bottom in screen pixels
    std::uint32_t script_ = 0;
    PopupFade fade_;
};

} // namespace app
