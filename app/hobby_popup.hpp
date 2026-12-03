#pragma once

#include "hover_popup.hpp"
#include "ui/screen.hpp"

#include <cstdint>
#include <functional>
#include <string>

namespace app {

// Simology's hobby popup: once the mouse has rested 0.5 s on a hobby it shows the hobby's name and
// description, the Sim's title in it, what its enthusiasm unlocks (greyed until reached) and its
// Hobby Club. It stands on the hobbies page's anchor and hides when the mouse leaves the hobby.
class HobbyPopup {
public:
    // `page` is the Simology script's hobbies window.
    void attach(ts2::ui::Screen& screen, int page);

    // What the popup shows for the hobby under the mouse.
    struct Content {
        int hobby = 0;          // 0 (Cuisine) to 9 (Music & Dance)
        int enthusiasm = 0;     // the Sim's person data for the hobby
        bool member = false;    // whether the Sim has found the hobby's Secret Lot
        std::string firstName;  // the Sim's first name
    };

    // The hobby item the mouse is on (its window), or -1 for none, and where the mouse is.
    void mouseAt(int item, int x, int y);
    // Moves the popup on. `make` gives what it shows when it is about to show.
    void update(const std::function<Content()>& make);
    void tick() { popup_.tick(); }

private:
    int fill(int popup, const Content& content);

    ts2::ui::Screen* screen_ = nullptr;
    HoverPopup popup_;
};

} // namespace app
