#pragma once

#include "ui/screen.hpp"

#include <cstdint>

namespace app {

// The game's popups share one frame: a background (window 1) and a pointer (window 2) under it whose
// marker child (window 1) gives the pointer's margin beside what it points at.
struct PopupMeasures {
    int pointerHeight = 0;  // the pointer's height in the script
    int overlap = 0;        // how far the background reaches into the pointer
    int right = 0;          // the pointer's distance from the popup's right edge
    int side = 0;           // the pointer's margin beside the anchor
    int bottom = 0;         // the popup's room under `last`
};

// The measures of a loaded popup as its script has them. `last` is the window its content ends with.
PopupMeasures measurePopup(ts2::ui::Screen& screen, int popup, std::uint32_t last);

// Makes the popup `height` high and stands it on an anchor of the screen (its left, bottom and width
// in screen pixels), as the game lays its popups out. The pointer is `pointerHeight` high and runs up
// from the popup's bottom into the background. Under a narrow anchor it is the anchor's width and its
// margin each side and keeps its right edge. Under an anchor too wide for that it spans the popup less
// its margin each side and the popup is centred over the anchor.
void placePopup(ts2::ui::Screen& screen, int popup, const PopupMeasures& m, int height, int pointerHeight, int anchorX, int anchorBottom,
                int anchorWidth);

} // namespace app
