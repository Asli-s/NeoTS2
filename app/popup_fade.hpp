#pragma once

#include "ui/screen.hpp"

#include <chrono>

namespace app {

// Plays when a part of a panel opens or closes, apart from the click of its button.
constexpr const char* panelSound(bool open) { return open ? "ui_panel_open" : "ui_panel_close"; }

// A popup that fades in when shown and out when hidden, as the game's popups do: their windows have
// fade effects on, which take 500 ms each way at an even pace. A popup shown again while fading out
// fades back in from where it was.
class PopupFade {
public:
    static constexpr const char* kOpenSound = "ui_softwindow_open";
    static constexpr const char* kCloseSound = "ui_softwindow_close";

    // Takes over showing `window`, which starts hidden. A window can set its own fade time, as the
    // platinum thumbnail background's 1500 ms.
    void attach(ts2::ui::Screen& screen, int window, float fadeMs = 500);
    void attachPopup(ts2::ui::Screen& screen, int window) {
        attach(screen, window);
        sounds_ = true;
    }
    void show(bool show);
    // Ends a fade at once, where show last asked.
    void jump();
    // Whether the popup is shown or fading in. A popup fading out isn't.
    bool shown() const { return shown_; }
    // Moves the fade on by the time since the last call. Call it every frame.
    void tick();

private:
    ts2::ui::Screen* screen_ = nullptr;
    int window_ = -1;
    bool shown_ = false, sounds_ = false;
    float opacity_ = 0;
    float fadeMs_ = 500;
    std::chrono::steady_clock::time_point last_;
};

} // namespace app
