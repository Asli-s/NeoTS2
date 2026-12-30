#pragma once

#include "platform/platform.hpp"

#include <array>
#include <cstdint>
#include <optional>

namespace app {

// Tells a size the player gave the window from the game's own changes.
class WindowSizeKeeper {
public:
    struct Chosen {
        int width = 0, height = 0;
        bool maximized = false;
    };

    void gameSized(std::uint64_t nowNs) { settlesAt_ = nowNs + kRestNs; }

    std::optional<Chosen> look(int width, int height, const ts2::platform::WindowState& state, std::uint64_t nowNs, bool closing = false) {
        const Seen now{width, height, state};
        if (state.fullscreen) {
            seen_ = now;
            return std::nullopt;
        }
        const bool sameScreen = now.state.screen == kept_.state.screen && now.state.screenWidth == kept_.state.screenWidth &&
                                now.state.screenHeight == kept_.state.screenHeight;
        if (nowNs < settlesAt_ || !sameScreen) {
            seen_ = kept_ = now;
            return std::nullopt;
        }
        if (now != seen_) {
            seen_ = now;
            changedAt_ = nowNs;
        }
        if (now == kept_ || (!closing && nowNs - changedAt_ < kRestNs)) {
            return std::nullopt;
        }
        kept_ = now;
        return Chosen{width, height, state.maximized};
    }

private:
    static constexpr std::uint64_t kRestNs = 1'000'000'000;
    struct Seen {
        int width = 0, height = 0;
        ts2::platform::WindowState state;
        bool operator==(const Seen&) const = default;
    };
    Seen seen_, kept_;
    std::uint64_t settlesAt_ = 0, changedAt_ = 0;
};

} // namespace app
