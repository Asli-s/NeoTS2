#pragma once

#include "hover_popup.hpp"
#include "ui/screen.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace app {

// The Influence Meter popup (UI script 0x49065030): the Sim's influence level by name, its influence
// points and how many more friends the next level needs. It shows once the mouse has rested 0.5 s on
// the meter's button and hides when the mouse leaves it.
class InfluencePopup {
public:
    struct Content {
        std::string levelLine;  // "<name>'s Influence Level is:"
        std::string level;      // the level's name
        std::string points;     // "Current Influence: <n>"
        std::string friends;    // the friends still needed, or the line for the top level
    };

    // The meter's button in the live panel. A click on it opens and closes the wants.
    static constexpr std::uint32_t kButton = 0xCC0001;

    void attach(ts2::ui::Screen& screen, int panel);
    void mouseAt(int x, int y) { popup_.mouseAt(x, y); }
    // Moves the popup on: `make` gives its content when the popup is about to show.
    void update(const std::function<Content()>& make);
    void hide() { popup_.hide(); }
    void tick() { popup_.tick(); }

private:
    int fill(int popup, const Content& content);

    ts2::ui::Screen* screen_ = nullptr;
    HoverPopup popup_;
    // The script's gaps between the parts that stack, read before the first layout moves them.
    struct Gaps {
        int text = 0, icon = 0, levelLine = 0, points = 0, friends = 0, tip = 0;
    };
    std::optional<Gaps> gaps_;
};

} // namespace app
