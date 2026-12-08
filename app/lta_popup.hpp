#pragma once

#include "hover_popup.hpp"
#include "ui/screen.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace app {

// The Lifetime Aspiration Meter popup (UI script 0x0BB4001D): the Sim's lifetime aspiration level
// and what it means, its secondary aspiration and its benefit points. It shows once the mouse has
// rested 0.5 s on the meter's button and hides when the mouse leaves it.
class LtaPopup {
public:
    struct Content {
        std::string level;        // "Current Level: <name>"
        std::string description;  // the level's description
        std::string secondary;    // "Secondary Aspiration: <name>", or the line for none
        std::string secondaryDescription;
        std::string points;       // "Aspiration Benefit Points: <n>"
        // With Free Time the secondary aspiration and the tip use their own windows. Without it,
        // the script's lines asking to install it show instead.
        bool freeTime = false;
    };

    static constexpr std::uint32_t kButton = 0xAA0001;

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
        int secondaryLine = 0, points = 0, tip = 0;
    };
    std::optional<Gaps> gaps_;
};

} // namespace app
