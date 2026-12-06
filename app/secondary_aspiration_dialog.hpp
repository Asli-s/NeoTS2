#pragma once

#include "benefit_popup.hpp"
#include "formats/tga.hpp"
#include "ui/screen.hpp"

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace app {

// Free Time's "Select a Secondary Aspiration" dialog (UI script 0x0BB40007), opened from the
// benefits dialog's secondary track. The aspirations stand round the Sim's portrait, and a click
// picks one: its button glows, the three benefits it opens show below, and a panel with its
// description and its lifetime wants slides out on the right. Clicking the picked one again slides
// the panel in or out. Accept needs a pick.
class SecondaryAspirationDialog {
public:
    struct Inputs {
        std::string question;  // "Select a Secondary Aspiration for <name>."
        int primary = 0;       // the primary aspiration's flag (person data 0x2E without the secondary)
        int secondary = -1;    // the secondary aspiration's flag, -1 for none
        // Romance and Family can't be picked when person data 0x54 has bit 0x200, nor Pleasure, which
        // also needs Nightlife.
        bool romanceFamilyBlocked = false, pleasureAvailable = true;
        std::optional<ts2::tga::Pixels> portrait;
        // A lifetime want as the panel shows it: its icon and badge (UI pictures, group 0x499DB772, 0
        // for none), and whether it is a fear and a Power want.
        struct Want {
            std::uint32_t icon = 0, badge = 0;
            bool fear = false, power = false;
        };
        // By aspiration flag: the panel's title and description, and the lifetime wants.
        std::map<int, std::pair<std::string, std::string>> descriptions;
        std::map<int, std::vector<Want>> wants;
        // BCON 0x1019 "Reward Track Translation" and STR# 0x95's lines.
        std::vector<std::int16_t> translation;
        std::vector<std::string> benefits;
    };
    // Shows the dialog over everything, in the middle of a `width` x `height` screen. `pictureOf`
    // gives a benefit's picture by its index. False when the script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, Inputs inputs, const std::function<const ts2::tga::Pixels*(int)>& pictureOf);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    // A released button. True when the dialog is answered: then `accepted` says whether it was Accept.
    bool clicked(ts2::ui::Screen& screen, int window, bool& accepted);
    // The picked aspiration's flag, -1 for none.
    int secondary() const { return inputs_.secondary; }
    // The mouse at (x, y) in screen pixels: a benefit's popup shows while the mouse is on it.
    void mouseAt(ts2::ui::Screen& screen, int x, int y);
    // Moves the panel's slide and the popup's fade on. Call it every frame.
    void tick(ts2::ui::Screen& screen);

private:
    // The panel: in, out, or out after it is filled for a new pick.
    enum class Panel { Fill, In, Out };
    void showPick(ts2::ui::Screen& screen);
    void fillPanel(ts2::ui::Screen& screen);
    int benefitIndex(int n) const;

    int root_ = -1, modalBefore_ = -1;
    Inputs inputs_;
    std::function<const ts2::tga::Pixels*(int)> pictureOf_;
    ts2::tga::Pixels shape_;  // the benefit pictures' shape
    Panel panel_ = Panel::In;
    float panelX_ = 0, panelTarget_ = 0;
    int rootWidth_ = 0;
    std::chrono::steady_clock::time_point lastTick_;
    std::vector<int> wantItems_;  // the lifetime wants' items made in the panel
    BenefitPopup popup_;
};

} // namespace app
