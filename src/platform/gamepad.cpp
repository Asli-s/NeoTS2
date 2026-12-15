#include "platform/gamepad.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace ts2::platform {

namespace {

// How far a stick or trigger must go to take control from another controller. A worn stick that
// rests off its middle stays well under it.
constexpr float kTakesOver = 0.5f;

} // namespace

void GamepadTracker::added(std::uint32_t pad) {
    if (pad != 0) {
        pads_.try_emplace(pad);
    }
}

void GamepadTracker::removed(std::uint32_t pad) {
    pads_.erase(pad);
    if (pad == active_) {
        letGo();
        active_ = 0;
    }
}

void GamepadTracker::button(std::uint32_t pad, PadButton button, bool down) {
    const auto index = static_cast<std::size_t>(button);
    if (index >= held_.size() || !pads_.contains(pad)) {
        return;
    }
    if (down) {
        takeOver(pad);
    }
    if (pad == active_ && held_[index] != down) {
        held_[index] = down;
        presses_.push_back({button, down});
    }
}

void GamepadTracker::axis(std::uint32_t pad, PadAxis axis, float value) {
    const auto index = static_cast<std::size_t>(axis);
    const auto found = pads_.find(pad);
    if (index >= static_cast<std::size_t>(PadAxis::Count) || found == pads_.end()) {
        return;
    }
    found->second[index] = std::isfinite(value) ? std::clamp(value, -1.0f, 1.0f) : 0.0f;
    if (std::abs(found->second[index]) >= kTakesOver) {
        takeOver(pad);
    }
}

GamepadFrame GamepadTracker::take() {
    GamepadFrame frame;
    frame.presses = std::exchange(presses_, {});
    if (const auto found = pads_.find(active_); found != pads_.end()) {
        frame.axes = found->second;
    }
    return frame;
}

void GamepadTracker::takeOver(std::uint32_t pad) {
    if (pad != active_) {
        letGo();
        active_ = pad;
    }
}

void GamepadTracker::letGo() {
    for (std::size_t i = 0; i < held_.size(); ++i) {
        if (std::exchange(held_[i], false)) {
            presses_.push_back({static_cast<PadButton>(i), false});
        }
    }
}

} // namespace ts2::platform
