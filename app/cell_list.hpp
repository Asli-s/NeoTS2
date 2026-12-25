#pragma once

#include "ui/screen.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace app {

// A list shown as a page of equal cells, each made from a UI script, with a button each side that
// turns the page. The page's window holds the cells' place, the buttons and a table of constants.
class CellList {
public:
    enum class Place { TopLeft, Centred };
    void attach(ts2::ui::Screen& screen, int page, std::uint32_t cellScript, Place place);
    // The margins between the cells and the rows of a page without a table of constants. With 0
    // columns it gets as many as fit. The cells are centred.
    struct Grid {
        int marginX = 0, marginY = 0, rows = 1, columns = 0;
    };
    void attach(ts2::ui::Screen& screen, int page, std::uint32_t cellScript, const Grid& grid);
    // Fills a cell's window with item `index`.
    using Fill = std::function<void(int cell, std::size_t index)>;
    // Shows a list of `count` items from the page it is on.
    void show(std::size_t count, const Fill& fill);
    void toFirstPage() { first_ = 0; }
    // The page shown, the number of pages, and a turn to a page. `showItem` turns to an item's page.
    std::size_t page() const { return cells_.empty() ? 0 : first_ / cells_.size(); }
    std::size_t pages() const { return cells_.empty() ? 0 : (count_ + cells_.size() - 1) / cells_.size(); }
    void toPage(std::size_t page);
    void showItem(std::size_t index) { toPage(cells_.empty() ? 0 : index / cells_.size()); }
    // The item whose cell holds `window`, if any.
    std::optional<std::size_t> itemAt(int window) const;
    // Whether the page has turned since the list was last shown.
    bool turned() const { return turned_; }
    // Turns the page when `window` is one of the list's buttons. Returns whether it was one.
    bool clicked(int window);

private:
    void addCells(std::uint32_t cellScript, Grid grid, bool centred);

    ts2::ui::Screen* screen_ = nullptr;
    int page_ = -1;
    std::vector<int> cells_;
    std::size_t first_ = 0, count_ = 0;  // the first item shown and the number of items
    bool turned_ = true;
};

} // namespace app
