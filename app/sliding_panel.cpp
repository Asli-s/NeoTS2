#include "sliding_panel.hpp"

#include <algorithm>
#include <cmath>

namespace app {

void SlidingPanel::attach(ts2::ui::Screen& screen, int root, std::uint32_t clip, std::uint32_t panel) {
    root_ = root;
    rootWidth_ = screen.width(root);
    clip_ = screen.find(root, clip);
    panel_ = screen.find(root, panel);
    out_ = false;
    x_ = 0;
    lastTick_ = std::chrono::steady_clock::now();
    if (panel_ >= 0) {
        screen.move(panel_, 0, screen.y(panel_));
    }
}

void SlidingPanel::tick(ts2::ui::Screen& screen) {
    const auto now = std::chrono::steady_clock::now();
    const float dt = std::chrono::duration<float, std::milli>(now - lastTick_).count();
    lastTick_ = now;
    if (root_ < 0 || clip_ < 0 || panel_ < 0) {
        return;
    }
    const float target = out_ ? static_cast<float>(screen.width(clip_) - screen.width(panel_)) : 0.0f;
    // Each frame the panel moves a part of the way left, at least a pixel, and stops on the spot.
    const float diff = target - x_;
    const float step = dt * diff * 0.02f / 4;
    if (step * step < 1) {
        x_ = diff * diff <= 1 ? target : x_ + (diff > 0 ? 1.0f : -1.0f);
    } else {
        x_ = diff * diff < step * step ? target : x_ + step;
    }
    const int x = static_cast<int>(std::lround(x_));
    if (x != screen.x(panel_)) {
        screen.move(panel_, x, screen.y(panel_));
        const int right = screen.x(clip_) + x + screen.width(panel_);
        screen.resize(root_, std::max(rootWidth_, right), screen.height(root_));
    }
}

} // namespace app
