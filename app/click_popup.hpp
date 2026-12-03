#pragma once

#include "popup_fade.hpp"
#include "ui/screen.hpp"

#include <cstdint>
#include <functional>

namespace app {

// A popup a button opens at once, as Simology's reputation and bio popups open: it fades in over the
// screen with its marker window (id 0xAAAA, whose text names the anchor) on an anchor of the page it
// belongs to, kept inside the screen, and fades out on a mouse press outside it.
class ClickPopup {
public:
    // `page` is the window the anchor is in, `script` the popup's UI script.
    void attach(ts2::ui::Screen& screen, int page, std::uint32_t script);

    // Loads the popup when it isn't yet, lets `fill` fill its root window, places and shows it.
    void show(const std::function<void(int popup)>& fill);
    void hide() { fade_.show(false); }
    bool shown() const { return fade_.shown(); }
    // The popup's root window, -1 before it is first shown.
    int window() const { return popup_; }

    // A left press (`down`) or release at (x, y) in screen pixels: a press outside the popup closes it.
    void mouseButton(int x, int y, bool down);
    // Moves the fade on. Call it every frame.
    void tick() { fade_.tick(); }

private:
    void place();

    ts2::ui::Screen* screen_ = nullptr;
    int page_ = -1, popup_ = -1;
    std::uint32_t script_ = 0;
    PopupFade fade_;
};

} // namespace app
