#pragma once

#include "formats/tga.hpp"
#include "ui/screen.hpp"

#include <cstdint>

namespace app {

// One choice in the lifetime benefits and business perks dialogs, which share their cell's windows: a
// button, the picture on it, checkmarks and the line down to the level below.
struct BenefitCell {
    static constexpr std::uint32_t kChoiceButton = 0xAA03, kBoughtButton = 0xAA04;

    bool bought = false;     // saved before the dialog opened
    bool chosen = false;     // bought or chosen in the dialog
    bool canChoose = false;  // a click on it does something
    bool bottom = false;     // the lowest level, with no line below it
    const ts2::tga::Pixels* picture = nullptr;
};

// The picture every cell's picture is cut to.
ts2::tga::Pixels benefitShape(ts2::ui::Screen& screen);
void showBenefitCell(ts2::ui::Screen& screen, int window, const BenefitCell& cell, const ts2::tga::Pixels& shape);
// A cell's button when (x, y) is on it, else -1. A bought level's picture lies over its button, so the
// button's area counts, not the window under the mouse.
int benefitButtonAt(ts2::ui::Screen& screen, int window, int x, int y);

} // namespace app
