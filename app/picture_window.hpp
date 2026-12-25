#pragma once

#include "platform/platform.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstdint>
#include <optional>

namespace app {

// The game's picture-in-picture window (UI script 0x49010000): a frame round a small second view of
// the lot, with a handle that moves it and a close button. It stays in the bottom right corner of
// the screen, above the open part of the live panel, until the player moves it.
class PictureWindow {
public:
    enum class Click { None, Close, View };

    // False when the script is missing.
    bool open(ts2::ui::Screen& screen);
    // Takes the window off the screen for good and forgets where the player moved it.
    void close();
    bool isOpen() const { return root_ >= 0; }
    void show(bool shown);
    bool shown() const { return isOpen() && screen_->visible(root_); }

    // Puts the window in its corner of a `width` x `height` screen, or keeps it on the screen once the
    // player has moved it. `panel` is the live panel's right edge and the top of its open part.
    void place(int width, int height, const std::optional<std::array<int, 2>>& panel);
    Click clicked(int window) const;
    bool isView(int window) const { return isOpen() && window >= 0 && window == view_; }
    bool isHandle(int window) const { return isOpen() && window >= 0 && window == handle_; }
    // The mouse at (x, y) in UI pixels: the window follows it while the handle is held.
    void mouse(const ts2::platform::Event& e, int x, int y);
    bool moving() const { return grab_.has_value(); }
    // The view's side in UI pixels.
    int side() const;

private:
    ts2::ui::Screen* screen_ = nullptr;
    int root_ = -1, picture_ = -1, view_ = -1, handle_ = -1, close_ = -1;
    std::array<int, 2> corner_{};  // how far from the screen's bottom right corner its own place is
    std::optional<std::array<int, 2>> grab_;  // where in the window the handle was taken
    bool moved_ = false;
};

} // namespace app
