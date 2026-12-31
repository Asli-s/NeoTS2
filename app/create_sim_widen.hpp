#pragma once

#include "ui/screen.hpp"

#include <map>
#include <set>
#include <string>
#include <vector>

namespace app {

// Widens Create a Sim's pages to fill a wide screen. Not in the original game, which lays its pages
// out for 1024 x 768.
class PageWidening {
public:
    // Widens a page by `by` pixels and gives its grids the columns that fit, by changing their
    // "...Columns" and "...PerPage" constants. So a page is widened before its grids read them.
    // Children of the page in `kept` are left as they are.
    void widenPage(ts2::ui::Screen& screen, int page, int by, const std::set<int>& kept = {});
    void grow(ts2::ui::Screen& screen, int window, int by);
    void undo(ts2::ui::Screen& screen);

private:
    struct Change {
        int window;
        int x, y, w, h;
        std::string caption;
        enum class Kind { Size, Place, Text } kind;
    };

    void shift(ts2::ui::Screen& screen, int window, int by);
    void setText(ts2::ui::Screen& screen, int window, const std::string& text);
    void centreHairColors(ts2::ui::Screen& screen, int window);
    // `room` is how much of the window's width is on its page.
    void widen(ts2::ui::Screen& screen, int window, int by, int room, std::set<int>& widened);
    void addColumns(ts2::ui::Screen& screen, int window, int by, const std::set<int>& widened);

    std::vector<Change> changes_;
    std::map<int, int> gridWidths_;  // each grid's width once widened
};

} // namespace app
