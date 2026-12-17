#pragma once

#include "benefit_popup.hpp"
#include "formats/tga.hpp"
#include "sim/business_perks.hpp"
#include "ui/screen.hpp"

#include <functional>
#include <string>
#include <vector>

namespace app {

// Open for Business's "Pick a Business Perk" dialog (UI script 0xABBA4020), opened from the star on
// the business panel: five tracks of five perks (cells from script 0xABBA4023, level 5 at the top), the
// points left and Accept and Cancel. Clicks choose or take back perks by the rules in
// sim::business_perks.
class BusinessPerksDialog {
public:
    // The pictures and "title|body" texts of the perks by number.
    struct Looks {
        std::function<const ts2::tga::Pixels*(int perk)> picture;
        std::function<std::string(int perk)> text;
    };
    // Shows the dialog over everything, in the middle of a `width` x `height` screen, for the owner
    // called `name`. False when the script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, ts2::sim::business_perks::State state,
              ts2::sim::business_perks::Tables tables, const std::string& name, Looks looks);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    // A released button. True when the dialog is answered: then `accepted` says whether it was Accept.
    bool clicked(ts2::ui::Screen& screen, int window, bool& accepted);
    // The mouse at (x, y) in screen pixels: a perk's popup shows while the mouse is on its button.
    void mouseAt(ts2::ui::Screen& screen, int x, int y);
    // Moves the popup's fade on. Call it every frame.
    void tick() { popup_.tick(); }
    const ts2::sim::business_perks::State& state() const { return state_; }
    const ts2::sim::business_perks::Tables& tables() const { return tables_; }

private:
    void refresh(ts2::ui::Screen& screen);

    struct Cell {
        int window = -1;
        std::size_t track = 0;
        int level = 0;
    };
    int root_ = -1;
    int modalBefore_ = -1;
    ts2::sim::business_perks::State state_;
    ts2::sim::business_perks::Tables tables_;
    std::vector<Cell> cells_;
    Looks looks_;
    ts2::tga::Pixels shape_;  // the perk pictures' shape
    BenefitPopup popup_;
};

} // namespace app
