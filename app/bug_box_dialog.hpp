#pragma once

#include "ui/screen.hpp"

#include <array>
#include <cstdint>
#include <string>

namespace app {

// A Sim's bug collection: beetles, butterflies and spiders, ten to a page. A bug not caught yet shows
// as an outline.
class BugBoxDialog {
public:
    static constexpr int kBugs = 30;

    // The bugs a Sim caught (person data 0xE2 and 0xE3).
    struct Caught {
        std::int16_t butterfliesAndSpiders = 0;  // spiders 1 to 10 in bits 0 to 9, butterflies 1 to 5 in bits 10 to 14
        std::int16_t beetlesAndButterflies = 0;  // butterflies 6 to 10 in bits 0 to 4, beetles 1 to 10 in bits 5 to 14
    };
    // Whether bug `bug` is caught, counted from 0 over the pages.
    static bool isCaught(const Caught& caught, int bug);

    // Shows it in the middle of a `width` x `height` screen. False when the UI script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, const std::string& title, const Caught& caught);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    // True when the click closes the window.
    bool clicked(ts2::ui::Screen& screen, int window);

private:
    void showPage(ts2::ui::Screen& screen);

    int root_ = -1, modalBefore_ = -1;
    std::array<int, 3> pages_{-1, -1, -1};
    int page_ = 0;
};

} // namespace app
