#pragma once

#include "content/gift_codes.hpp"
#include "description_box.hpp"
#include "dialog_box.hpp"
#include "platform/platform.hpp"
#include "ui/screen.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace app {

// Pets' Unlocked Sims Gift Codes window (UI script 0xFEED3200): each reward the player's pets earned with its
// code, a button that puts a name on the code, and one that takes a code from another player.
class GiftCodesDialog {
public:
    // `rewards` must outlive the open window. False when the script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, ts2::content::GiftRewards& rewards);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return list_ >= 0; }
    // The mouse and keys, the mouse at (x, y) in UI pixels. True when an open window took the event.
    bool event(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    void clicked(ts2::ui::Screen& screen, int window);
    // Called each frame, `ms` in milliseconds.
    void tick(ts2::ui::Screen& screen, std::uint64_t ms);

private:
    void showPage(ts2::ui::Screen& screen);
    void openEntry(ts2::ui::Screen& screen, std::uint32_t script, std::size_t mostCharacters);
    void closeEntry(ts2::ui::Screen& screen);
    void acceptEntry(ts2::ui::Screen& screen);

    ts2::content::GiftRewards* rewards_ = nullptr;
    int width_ = 0, height_ = 0;
    int list_ = -1, modalBefore_ = -1;
    std::size_t rows_ = 6, page_ = 0;
    std::vector<int> cells_, shown_;  // the page's cells and each one's reward id
    // The window over the list that takes a code, or a name for reward `named_`.
    int entry_ = -1;
    int named_ = -1;
    DescriptionBox text_;
    DialogBox message_;
};

} // namespace app
