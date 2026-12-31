#pragma once

#include "edit_history.hpp"
#include "platform/platform.hpp"
#include "sim/naming_rules.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace app {

// The game's "Set Baby Name" dialog, which also names litters, servos and adopted pets and renames older
// Sims.
class BabyNameDialog {
public:
    struct Sim {
        bool female = false;
        std::string firstName;
    };
    struct Naming {
        ts2::sim::NamingPanel panel;
        std::string surname;
        std::array<std::optional<Sim>, 4> sims;  // by the dialog's places
    };

    // Shows the dialog over everything, its panel in the middle of a `width` x `height` screen (half the
    // room left, rounded down), as the game places it. False when the script or its panel is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, const Naming& naming);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }

    // True for OK, false for Cancel.
    std::optional<bool> clicked(const ts2::ui::Screen& screen, int window) const;
    bool takesNames() const;
    // The left button going down on a name box gives it the keyboard and puts its caret there.
    // Moving with the button held selects up to the mouse.
    void mouseDown(ts2::ui::Screen& screen, int x, int y);
    void mouseMoved(ts2::ui::Screen& screen, int x, int y);
    void mouseUp() { dragging_ = false; }
    // Typing into the box that has the keyboard.
    void text(ts2::ui::Screen& screen, const std::string& typed);
    void key(ts2::ui::Screen& screen, ts2::platform::Key key, bool ctrl = false);

    // By the dialog's places, up to the last one with a box.
    std::vector<std::string> names() const;

private:
    struct Box {
        int window = -1;  // -1 without a box
        std::string name;
        std::size_t caret = 0;     // in bytes, between characters
        std::size_t anchor = 0;    // the selection runs from here to the caret
        edit_text::History edits;
        bool overwrite = false;

        void replace(std::size_t begin, std::size_t end, const std::string& inserted) { edits.replace(name, caret, anchor, begin, end, inserted); }
    };

    void focus(ts2::ui::Screen& screen, std::size_t box);
    void show(ts2::ui::Screen& screen, std::size_t box);
    void showEdited(ts2::ui::Screen& screen, std::size_t box, const std::string& before);
    // Takes out the focused box's selection. False when there is none.
    bool eraseSelection();

    int root_ = -1;
    int ok_ = -1;
    int modalBefore_ = -1;
    std::vector<Box> boxes_;
    std::size_t focus_ = 0;
    bool dragging_ = false;
};

} // namespace app
