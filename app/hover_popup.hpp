#pragma once

#include "popup_fade.hpp"
#include "ui/screen.hpp"

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>

namespace app {

// A live panel popup that shows once the mouse has rested 0.5 s on a window of the panel and hides
// when the mouse leaves it, as the game's meter popups do (aspiration, mood, influence, lifetime
// aspiration). Its content stacks from the top, and the popup stands on an anchor window of the
// panel with its pointer under it. It fades in and out.
class HoverPopup {
public:
    // `script` is the popup's UI script. `last` is the window its content ends with in the script,
    // whose distance to the popup's bottom the layout keeps.
    void attach(ts2::ui::Screen& screen, int panel, std::uint32_t script, std::uint32_t last);
    // The panel's window the mouse rests on and the anchor the popup stands on, both ids in the panel.
    void setPlace(std::uint32_t hover, std::uint32_t anchor);
    // The pointer grows by the wants pop-out's raise while the pop-out shows as the mouse comes.
    void growWithPopout(bool grow) { growsWithPopout_ = grow; }
    // The mouse is at (x, y) in screen pixels.
    void mouseAt(int x, int y);
    // Moves the popup on. Once the mouse has stayed on its window, `fill` lays out the content of
    // the loaded popup (its root window) and returns the bottom of its last part, and the popup shows.
    // It isn't filled again while it shows.
    void update(const std::function<int(int popup)>& fill);
    void hide();
    // Moves the fade on. Call it every frame.
    void tick() { fade_.tick(); }

private:
    bool overHover(int x, int y) const;
    void place(int contentBottom);

    ts2::ui::Screen* screen_ = nullptr;
    int panel_ = -1, popup_ = -1;
    std::uint32_t script_ = 0, last_ = 0, hover_ = 0, anchor_ = 0;
    // From the script: the pointer's height, how far the background reaches into it, its distance
    // from the popup's right edge, its margin beside the anchor, and the popup's room under the
    // last part.
    struct Measures {
        int pointerHeight = 0, overlap = 0, right = 0, side = 0, bottom = 0;
    } measures_;
    bool growsWithPopout_ = false;
    bool over_ = false, filled_ = false;
    int mouseX_ = 0, mouseY_ = 0;
    std::chrono::steady_clock::time_point since_;
    // How far the wants pop-out raised the wants tile as the mouse came, none when it was closed.
    std::optional<int> popoutRaise_;
    PopupFade fade_;
};

} // namespace app
