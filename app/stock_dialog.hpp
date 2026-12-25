#pragma once

#include "formats/tga.hpp"
#include "game_scroll_bar.hpp"
#include "platform/platform.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstddef>
#include <functional>
#include <optional>
#include <vector>

namespace app {

// "Stock Food": two grids of goods with arrows that move the chosen one across. The left grid is the
// Sim's inventory and the right one the fridge (UI script 0xFEEDEABF) or the juicer (0xDAFEAA01).
class StockDialog {
public:
    enum class Kind { Fridge, Juicer, TakeOut };
    struct Answer {
        bool accepted = false;
        std::vector<std::size_t> moved;  // in the order they were moved
    };
    // `goods` start on the left, or on the right to take them out. A juicer takes `room` more. False
    // when the UI script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, Kind kind, std::size_t goods, std::size_t room);
    // Gives the pages' goods the pictures they don't have yet. `pictureOf` gives one's, null while it loads.
    void updatePictures(ts2::ui::Screen& screen, const std::function<const ts2::tga::Pixels*(std::size_t)>& pictureOf);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    std::optional<Answer> clicked(ts2::ui::Screen& screen, int window);
    // True when a scroll bar took the event.
    bool mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    void tick(ts2::ui::Screen& screen);

private:
    struct Cell {
        int window = -1;
        bool pictured = false;
    };
    struct Grid {
        int window = -1;
        std::vector<std::size_t> goods;
        std::vector<Cell> cells;  // of the page shown
        std::optional<std::size_t> chosen;
        std::size_t page = 0, rows = 4, columns = 2;
        GameScrollBar bar;  // a step a page

        std::size_t pageSize() const { return rows * columns; }
    };
    void showGrid(ts2::ui::Screen& screen, Grid& grid);
    void enableButtons(ts2::ui::Screen& screen);
    void move(ts2::ui::Screen& screen, Grid& from, Grid& to);

    int root_ = -1, modalBefore_ = -1;
    Kind kind_ = Kind::Fridge;
    std::size_t room_ = 0;
    Grid left_, right_;
};

} // namespace app
