#pragma once

#include "list_box_rows.hpp"
#include "ui/screen.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace app {

// The game's "Where would you like to go?" (Dialog type 0x1E, UI script 0xCAFE0090), shown as a
// taxi or car arrives for a trip: a line from the script, a list of other neighborhoods and a list
// of the lots to visit, the picked lot's name and description, then OK and Cancel. OK can be pressed
// only with a lot picked.
class DestinationDialog {
public:
    struct Lot {
        std::int32_t id = 0;
        std::string name, description;
    };

    // Shows the dialog over everything, in the middle of a `width` x `height` screen. False when
    // the script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, const std::string& message, std::vector<Lot> lots);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    // A released button or a click on a row. True when the dialog is answered: then `answer` is the
    // lot picked, or nothing for Cancel.
    bool clicked(ts2::ui::Screen& screen, int window, std::optional<std::int32_t>& answer);
    // The mouse and the wheel on the lot list's scroll bar and rows (see ListBoxRows).
    ListBoxRows& list() { return list_; }

private:
    void showPicked(ts2::ui::Screen& screen);

    int root_ = -1;
    int modalBefore_ = -1;
    std::vector<Lot> lots_;  // in the order shown
    std::vector<int> rows_;  // one per lot
    ListBoxRows list_;
    std::optional<std::size_t> picked_;
};

} // namespace app
