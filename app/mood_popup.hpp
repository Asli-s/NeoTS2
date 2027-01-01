#pragma once

#include "hover_popup.hpp"
#include "ui/screen.hpp"

#include <cstdint>

namespace app {

// The Mood Meter popup: what the mood meter means, in the script's own words (UI script 0x49064908
// for Sims, 0xFEEDCAC2 for pets). It shows once the mouse has rested 0.5 s on the mood meter and
// hides when the mouse leaves it.
class MoodPopup {
public:
    static constexpr std::uint32_t kSimScript = 0x49064908, kPetScript = 0xFEEDCAC2;

    // `panel` is the live panel's root window, which holds the meter and the popup's anchor.
    void attach(ts2::ui::Screen& screen, int panel, std::uint32_t script);
    // Whether the button is a mood meter. A click on one opens and closes the needs.
    static bool isMeter(std::uint32_t button);
    // The Sims' panel has a mood meter and an anchor for each state of the wants.
    void setWantsOpen(bool open);
    void mouseAt(int x, int y) { popup_.mouseAt(x, y); }
    // Moves the popup on. Call it every frame.
    void update();
    void hide() { popup_.hide(); }
    void tick() { popup_.tick(); }

private:
    // Lays out the loaded popup and returns the bottom of its last part.
    int fill(int popup);

    ts2::ui::Screen* screen_ = nullptr;
    HoverPopup popup_;
};

} // namespace app
