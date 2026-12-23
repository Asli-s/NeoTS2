#pragma once

#include "formats/tga.hpp"
#include "ui/screen.hpp"

#include <cstddef>
#include <functional>
#include <optional>
#include <vector>

namespace app {

// "Get Leftovers" (UI script 0xDAFE6502): a page of pictures of the food in the fridge, one of which can
// be chosen. A single dish is chosen from the start.
class LeftoversDialog {
public:
    // The answer to the window: the chosen dish's place in the list, empty when none is chosen.
    struct Answer {
        bool accepted = false;
        std::optional<std::size_t> dish;
    };
    // Shows `dishes` of them in the middle of a `width` x `height` screen. False when the UI script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, std::size_t dishes);
    // Gives the page's dishes the pictures they don't have yet. `pictureOf` gives a dish's, null while it loads.
    void updatePictures(ts2::ui::Screen& screen, const std::function<const ts2::tga::Pixels*(std::size_t)>& pictureOf);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    std::optional<Answer> clicked(ts2::ui::Screen& screen, int window);

private:
    void showPage(ts2::ui::Screen& screen);

    int root_ = -1, modalBefore_ = -1;
    struct Cell {
        int window = -1;
        bool pictured = false;
    };
    std::size_t dishes_ = 0;
    std::vector<Cell> cells_;
    std::optional<std::size_t> chosen_;
    std::size_t page_ = 0, rows_ = 2, columns_ = 3;
};

} // namespace app
