#pragma once

#include "ui/screen.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <string>

namespace app {

// "Vacation Mementos" (UI script 0xACDC6300), opened from Simology's memories page: the 45 mementos on
// two pages, those the Sim has in colour, with how many there are and a traveler's title for it.
class VacationMementosDialog {
public:
    // `mementos` has a bit for each memento. `text` gives an entry of the vacation texts, as
    // table << 16 | line. False when the script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, const std::array<std::uint32_t, 2>& mementos,
              const std::function<std::string(std::uint32_t)>& text);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    // A released button.
    void clicked(ts2::ui::Screen& screen, int window);

private:
    void showPage(ts2::ui::Screen& screen, bool second);

    int root_ = -1;
    int modalBefore_ = -1;
};

} // namespace app
