#pragma once

#include "ui/animated_bitmap.hpp"
#include "ui/screen.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>
#include <utility>

namespace app {

class BitmapGlow {
public:
    bool play(ts2::ui::Screen& screen, int window, bool reverse) {
        stop(screen);
        if (window < 0) {
            return false;
        }
        constexpr std::uint32_t kConstantsTable = 0x8D9DF6D4;
        const auto constants = screen.childTexts(screen.find(screen.parent(window), kConstantsTable));
        ts2::ui::AnimatedBitmap bitmap(constants, screen.imageSize(window)[0], screen.width(window));
        if (bitmap.type() != ts2::ui::AnimatedBitmap::Type::AlphaFade || !bitmap.play(0)) {
            return false;
        }
        screen.queueSound(bitmap.startSound());
        window_ = window;
        reverse_ = reverse;
        bitmap_ = std::move(bitmap);
        started_ = std::chrono::steady_clock::now();
        showFrame(screen, 0);
        screen.setVisible(window, true);
        return true;
    }
    // True once it has ended, or when it isn't playing.
    bool step(ts2::ui::Screen& screen) {
        if (!bitmap_) {
            return true;
        }
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started_).count();
        const auto state = bitmap_->at(static_cast<std::uint32_t>(std::clamp<long long>(ms, 0, UINT32_MAX)));
        showFrame(screen, state.frame);
        return state.done;
    }
    void stop(ts2::ui::Screen& screen) {
        if (bitmap_) {
            screen.setVisible(window_, false);
        }
        bitmap_.reset();
    }

private:
    void showFrame(ts2::ui::Screen& screen, int frame) {
        const int shown = reverse_ ? bitmap_->frames() - 1 - frame : frame;
        screen.setImageColor(window_, {1, 1, 1, static_cast<float>(bitmap_->alpha(shown)) / 255.0f});
    }

    int window_ = -1;
    bool reverse_ = false;
    std::optional<ts2::ui::AnimatedBitmap> bitmap_;
    std::chrono::steady_clock::time_point started_;
};

} // namespace app
