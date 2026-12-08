#pragma once

#include "formats/tga.hpp"
#include "popup_fade.hpp"
#include "ui/screen.hpp"

#include <string>

namespace app {

// The popup Free Time shows while the mouse is on a lifetime benefit's button, in the benefits
// dialog and in the secondary aspiration chooser (UI script 0xABBA4022): the benefit's picture,
// its title and its description. It shows at once when the mouse comes to the button and fades.
class BenefitPopup {
public:
    // Loads the popup, hidden. Nothing shows when the script is missing.
    void attach(ts2::ui::Screen& screen);
    void remove(ts2::ui::Screen& screen);
    // Shows it for `button`. `line` is the benefit's "title|body" line of STR# 0x95. `picture` may be
    // null, and is cut to `shape` when the shape is set.
    void show(ts2::ui::Screen& screen, int button, const std::string& line, const ts2::tga::Pixels* picture, const ts2::tga::Pixels& shape);
    void hide();
    // The button it shows for, -1 for none.
    int button() const { return button_; }
    // Moves the fade on. Call it every frame.
    void tick() { fade_.tick(); }

private:
    ts2::ui::Screen* screen_ = nullptr;
    int popup_ = -1, button_ = -1;
    int height_ = 0, bodyBottom_ = 0;  // the popup's height and its body's bottom in the script
    PopupFade fade_;
};

} // namespace app
