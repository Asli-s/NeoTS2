#pragma once

#include "ui/screen.hpp"

#include <cstdint>

namespace app {

// The window a lot's script puts up while it works (nUI.OpenProgressDialog), one at a time: any of the
// game's own windows by its UI script id, in the middle of the screen. The other windows still take
// clicks.
class ScriptWindow {
public:
    // False when a window is already open, or the game has no such window.
    bool open(ts2::ui::Screen& screen, std::uint32_t script, int width, int height) {
        if (isOpen()) {
            return false;
        }
        root_ = screen.load(kScripts, script, 0, 0);
        if (root_ < 0) {
            return false;
        }
        screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
        screen.raise(root_);
        return true;
    }

    // Shows or hides one window inside it. False when it has none with that id.
    bool showControl(ts2::ui::Screen& screen, std::uint32_t id, bool shown) {
        const int window = screen.find(root_, id);
        if (window < 0) {
            return false;
        }
        screen.setVisible(window, shown);
        return true;
    }

    void close(ts2::ui::Screen& screen) {
        if (isOpen()) {
            screen.remove(root_);
            root_ = -1;
        }
    }

    bool isOpen() const { return root_ >= 0; }

private:
    static constexpr std::uint32_t kScripts = 0xA99D8A11;
    int root_ = -1;
};

} // namespace app
