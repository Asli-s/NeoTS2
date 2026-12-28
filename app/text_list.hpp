#pragma once

#include "list_box_rows.hpp"
#include "ui/screen.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace app {

// The list box of the radio station windows.
class TextList {
public:
    void attach(ts2::ui::Screen& screen, int list);
    void setRows(ts2::ui::Screen& screen, const std::vector<std::string>& texts);
    void addRow(ts2::ui::Screen& screen, const std::string& text);
    void pick(ts2::ui::Screen& screen, int row);
    int picked() const { return picked_; }
    bool clicked(ts2::ui::Screen& screen, int window);
    ListBoxRows& box() { return box_; }

private:
    int makeRow(ts2::ui::Screen& screen, const std::string& text, std::size_t place);

    int list_ = -1;
    ListBoxRows box_;
    std::vector<int> rows_;
    int picked_ = -1;
};

} // namespace app
