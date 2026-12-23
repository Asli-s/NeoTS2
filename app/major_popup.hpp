#pragma once

#include "formats/tga.hpp"
#include "hover_popup.hpp"
#include "ui/screen.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace app {

// The name of a focused skill flag, empty for none.
std::string focusedSkillName(ts2::ui::Screen& screen, int flag);

// The college page's major popup: once the mouse has rested 0.5 s on the major's title it shows the
// major's name and description, its ideal careers' icons and its focused skills. It stands on the
// page's major popup anchor and hides when the mouse leaves the title.
class MajorPopup {
public:
    // `content` is the skills and career script's root window.
    void attach(ts2::ui::Screen& screen, int content);

    // What the popup shows for the selected Sim's major.
    struct Career {
        std::optional<ts2::tga::Pixels> icon;  // the career object's picture 1
        std::string name;                       // the career's catalog name, the icon's tip
    };
    struct Content {
        std::string title, description;
        std::vector<Career> careers;
        std::vector<int> skills;  // focused skill flags (1 cooking to 0x40 cleaning) in the game's order
    };

    void mouseAt(int x, int y) { popup_.mouseAt(x, y); }
    // Moves the popup on. `make` gives what it shows when it is about to show.
    void update(const std::function<Content()>& make);
    void tick() { popup_.tick(); }

private:
    int fill(int popup, const Content& content);

    ts2::ui::Screen* screen_ = nullptr;
    HoverPopup popup_;
    // The popup keeps its windows as the last fill left them, so these hold where the script put them.
    std::map<std::uint32_t, int> placed_;    // the top of each window below the description
    std::optional<int> descriptionHeight_;
};

} // namespace app
