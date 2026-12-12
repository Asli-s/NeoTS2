#include "trait_slider.hpp"

#include "content/ui_meters.hpp"

#include <algorithm>

namespace app {

namespace {

constexpr std::uint32_t kImages = 0x499DB772;
constexpr std::uint32_t kFill = 3, kRing = 6, kFillPicture = 0xCA100130, kRingPicture = 0xCA100135;

} // namespace

void TraitSlider::attach(ts2::ui::Screen& screen, int window) {
    *this = {};
    const int fill = window >= 0 ? screen.find(window, kFill) : -1;
    if (fill < 0 || screen.width(fill) <= 0) {
        return;
    }
    screen_ = &screen;
    window_ = window;
    trackX_ = screen.x(fill);
    trackWidth_ = screen.width(fill);
    ring_ = screen.find(window, kRing);
    ringX_ = ring_ >= 0 ? screen.x(ring_) : 0;
    // Only the button's hovered look, its last, has a picture. It stands in for the usual look, as the
    // button never gets the mouse itself.
    if (const auto picture = screen.data().image(kImages, kRingPicture); picture && ring_ >= 0) {
        screen.setImage(ring_, ts2::content::placed(*picture, picture->width, picture->height, -static_cast<int>(picture->width / 2), 0));
    }
    hideRing();
    bar_ = MeterBar(screen, fill, kFillPicture, false, kMost);
}

void TraitSlider::show(int value, int most) {
    if (screen_ == nullptr) {
        return;
    }
    value_ = value;
    most_ = std::clamp(most, 0, kMost);
    bar_.show(value_, kMost / kStep);
}

void TraitSlider::showRing(int value) {
    if (ring_ >= 0) {
        screen_->move(ring_, ringX_ + value * trackWidth_ / kMost, screen_->y(ring_));
        screen_->setVisible(ring_, true);
    }
}

void TraitSlider::hideRing() {
    if (ring_ >= 0) {
        screen_->setVisible(ring_, false);
    }
}

bool TraitSlider::under(int x, int y) const {
    if (screen_ == nullptr) {
        return false;
    }
    for (int w = screen_->mouseWindow(x, y); w >= 0; w = screen_->parent(w)) {
        if (w == window_) {
            return true;
        }
    }
    return false;
}

int TraitSlider::valueAt(int x) const {
    constexpr int kSteps = kMost / kStep;
    const int along = std::clamp(x - screen_->position(window_)[0] - trackX_, 0, trackWidth_ - 1);
    return (along * kSteps / trackWidth_ + 1) * kStep;
}

void TraitSlider::pick(int value) {
    value = std::clamp(value, 0, most_);
    show(value - value % kStep, most_);
}

// A press on the last filled step empties it, the only way to get to 0.
void TraitSlider::mouseDown(int x) {
    const int pressed = valueAt(x);
    held_ = true;
    hideRing();
    pick(pressed == value_ ? pressed - kStep : pressed);
}

void TraitSlider::mouseMove(int x, int y) {
    if (screen_ == nullptr) {
        return;
    }
    if (held_) {
        pick(valueAt(x));
    } else if (under(x, y)) {
        showRing(std::min(valueAt(x), most_));
    } else {
        hideRing();
    }
}

} // namespace app
