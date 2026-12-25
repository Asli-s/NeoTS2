#pragma once

#include "list_box_rows.hpp"
#include "ui/screen.hpp"

#include <string>
#include <vector>

namespace app {

// The list of the commands a pet has learned, with a text in its place while there are none.
class CommandList {
public:
    struct Look {
        int rowHeight = 16;
        const char* font = "OptionsText";
    };

    // `list` is the list window and `emptyText` the text, whose %s is the pet's first name.
    void attach(ts2::ui::Screen& screen, int list, int emptyText, Look look);
    void show(const std::vector<std::string>& names, const std::string& petName);
    // The mouse and the wheel on the list (see ListBoxRows).
    ListBoxRows& list() { return rowsList_; }

private:
    ts2::ui::Screen* screen_ = nullptr;
    int list_ = -1, emptyText_ = -1;
    Look look_;
    std::string emptyFormat_;
    ListBoxRows rowsList_;
    std::vector<int> rows_;
    std::vector<std::string> names_;
};

} // namespace app
