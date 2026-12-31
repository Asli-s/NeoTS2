#pragma once

#include "ui/screen.hpp"

namespace app {

// Create a Sim's pages and their tabs, moved right from the bar with the Sim's name. Not in the original
// game.
class CreateSimSides {
public:
    void attach(ts2::ui::Screen& screen, int root, int controls, bool widensWindow = true);
    // `shift` is from where the game has them.
    void move(ts2::ui::Screen& screen, int shift);
    int gameLeft(const ts2::ui::Screen& screen) const { return tabs_ >= 0 ? screen.position(tabs_)[0] - shift_ : 0; }

private:
    void showJoint(ts2::ui::Screen& screen, bool joined);

    int root_ = -1, controls_ = -1, pane_ = -1, pages_ = -1, tabs_ = -1, turnArea_ = -1;
    int bar_ = -1, column_ = -1;  // the pictures behind the name and behind the tabs
    int cancel_ = -1, barWidth_ = 0;
    int shift_ = 0;
    bool small_ = false;  // opened in the layout for small screens, which stays as the window grows
};

} // namespace app
