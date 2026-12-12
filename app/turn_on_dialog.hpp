#pragma once

#include "game_scroll_bar.hpp"
#include "platform/platform.hpp"
#include "ui/screen.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace app {

// Create a Sim's "Make a Selection" (UI script 0xCAFE7000) for a turn-on slot. The slot's own turn-on
// comes first, then the others, without those the other slots hold. It has no Cancel.
class TurnOnDialog {
public:
    // `current` is the slot's turn-on, 0 for none, and `used` is what all the slots hold.
    void open(ts2::ui::Screen& screen, int width, int height, int current, std::span<const int> used);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    std::optional<int> clicked(ts2::ui::Screen& screen, int window);
    // True when the page bar took the event.
    bool mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    void tick(ts2::ui::Screen& screen);

private:
    void showPage(ts2::ui::Screen& screen);
    void followBar(ts2::ui::Screen& screen);

    int root_ = -1, modalBefore_ = -1;
    std::vector<int> list_;
    std::size_t page_ = 0;
    std::size_t rows_ = 2, columns_ = 3;
    std::vector<int> items_;
    GameScrollBar bar_;
};

} // namespace app
