#include "popup_fade.hpp"

#include <algorithm>

namespace app {

void PopupFade::attach(ts2::ui::Screen& screen, int window, float fadeMs) {
    screen_ = &screen;
    window_ = window;
    fadeMs_ = fadeMs;
    shown_ = false;
    sounds_ = false;
    opacity_ = 0;
    screen.setVisible(window, false);
    screen.setOpacity(window, 0);
}

void PopupFade::show(bool show) {
    if (screen_ == nullptr || window_ < 0 || shown_ == show) {
        return;
    }
    // A fade that starts from rest counts its time from now, not from the last frame it moved in.
    if (opacity_ == (shown_ ? 1.0f : 0.0f)) {
        last_ = std::chrono::steady_clock::now();
    }
    shown_ = show;
    if (sounds_) {
        screen_->queueSound(show ? kOpenSound : kCloseSound);
    }
    if (show) {
        screen_->setVisible(window_, true);
        screen_->setOpacity(window_, opacity_);
    } else if (opacity_ == 0) {
        screen_->setVisible(window_, false);  // shown and hidden again before it faded in at all
    }
}

void PopupFade::jump() {
    if (screen_ == nullptr || window_ < 0) {
        return;
    }
    opacity_ = shown_ ? 1.0f : 0.0f;
    screen_->setOpacity(window_, opacity_);
    screen_->setVisible(window_, shown_);
}

void PopupFade::tick() {
    if (screen_ == nullptr || window_ < 0) {
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    const float step = std::chrono::duration<float, std::milli>(now - last_).count() / fadeMs_;
    last_ = now;
    const float target = shown_ ? 1.0f : 0.0f;
    if (opacity_ == target) {
        return;
    }
    opacity_ = shown_ ? std::min(1.0f, opacity_ + step) : std::max(0.0f, opacity_ - step);
    screen_->setOpacity(window_, opacity_);
    if (opacity_ == 0) {
        screen_->setVisible(window_, false);
    }
}

} // namespace app
