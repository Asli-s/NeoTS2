#pragma once

#include "hover_popup.hpp"
#include "ui/screen.hpp"

namespace app {

// The live panel's roommate satisfaction (UI script 0xC11F0009).
class RoommatePanel {
public:
    void attach(ts2::ui::Screen& screen, int content);
    // -100 to 100. No needle shows outside that.
    void show(int satisfaction);
    void setMaximized(bool maximized);
    void mouseAt(int x, int y) { popup_.mouseAt(x, y); }
    void tick();

private:
    ts2::ui::Screen* screen_ = nullptr;
    int content_ = -1;
    int needle_ = -1;  // the needle shown, 0 for none
    HoverPopup popup_;
};

} // namespace app
