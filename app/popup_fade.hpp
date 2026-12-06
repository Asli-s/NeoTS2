#pragma once

#include "ui/screen.hpp"

#include <chrono>

namespace app {

// A popup that fades in when shown and out when hidden, as the game's popups do: their windows have
// fade effects on, which take 500 ms each way at an even pace. A popup shown again while fading out
// fades back in from where it was.
class PopupFade {
public:
    // Takes over showing `window`, which starts hidden.
    void attach(ts2::ui::Screen& screen, int window);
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
    bool shown_ = false;
    float opacity_ = 0;
    std::chrono::steady_clock::time_point last_;
};

} // namespace app
