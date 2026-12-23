#pragma once

#include "ui/screen.hpp"

#include <chrono>
#include <cstdint>

namespace app {

// A panel that slides out of the right side of a window, cut to a clip window it stands in. The window
// grows to the right to hold it.
class SlidingPanel {
public:
    void attach(ts2::ui::Screen& screen, int root, std::uint32_t clip, std::uint32_t panel);
    void detach() { root_ = -1; }
    void slideOut() { out_ = true; }
    void toggle() { out_ = !out_; }
    // Moves the slide on. Call it every frame.
    void tick(ts2::ui::Screen& screen);

private:
    int root_ = -1, clip_ = -1, panel_ = -1, rootWidth_ = 0;
    bool out_ = false;
    float x_ = 0;
    std::chrono::steady_clock::time_point lastTick_;
};

} // namespace app
