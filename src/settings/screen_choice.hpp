#pragma once

#include <array>
#include <filesystem>
#include <vector>

namespace ts2::settings {

// The smallest screen the game lays its UI out for.
inline constexpr int kMinScreenWidth = 800, kMinScreenHeight = 600;
inline constexpr int kFirstScreenWidth = 1280, kFirstScreenHeight = 800;

inline constexpr const char* kFullscreenKey = "fullscreen";

struct ScreenChoice {
    int width = 0, height = 0;
    bool fullscreen = false;

    bool operator==(const ScreenChoice&) const = default;
};

ScreenChoice readScreenChoice(const std::filesystem::path& userFolder);
bool saveScreenSize(const std::filesystem::path& userFolder, int width, int height);
// Kept in NeoTS2's own settings, as the original may not be able to show such a size.
bool saveWindowSize(const std::filesystem::path& userFolder, int width, int height);
bool saveFullscreen(const std::filesystem::path& userFolder, bool on);

// Whether the Screen Size lists offer a size of the screen's. The original lists only sizes wider than tall,
// from the smallest its UI is laid out for. It also stops at Graphics Rules' largest size, which held
// good screens back for years, and at 100 Hz, so NeoTS2 doesn't.
bool offersScreenSize(int width, int height);

// All 0 when not known.
struct WindowRoom {
    int width = 0, height = 0;
    int screenWidth = 0, screenHeight = 0;

    [[nodiscard]] bool fits(int w, int h) const { return width <= 0 || height <= 0 || (w <= width && h <= height); }
};

// Those that fit as a window, then the screen's own size, which stands for the largest window.
std::vector<std::array<int, 2>> screenSizeRows(std::vector<std::array<int, 2>> sizes, const WindowRoom& room, std::array<int, 2> own = {});

} // namespace ts2::settings
