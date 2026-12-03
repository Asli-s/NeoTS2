#include "popup_layout.hpp"

namespace app {

namespace {

constexpr std::uint32_t kBackground = 0x1, kPointer = 0x2, kPointerMarker = 0x1;

} // namespace

PopupMeasures measurePopup(ts2::ui::Screen& s, int popup, std::uint32_t last) {
    PopupMeasures m;
    const int pointer = s.find(popup, kPointer), background = s.find(popup, kBackground), end = s.find(popup, last);
    if (pointer < 0 || background < 0 || end < 0) {
        return m;
    }
    m.pointerHeight = s.height(pointer);
    m.overlap = s.y(background) + s.height(background) - s.y(pointer);
    m.right = s.width(popup) - s.x(pointer) - s.width(pointer);
    m.side = s.x(s.find(pointer, kPointerMarker));
    m.bottom = s.height(popup) - s.y(end) - s.height(end);
    return m;
}

void placePopup(ts2::ui::Screen& s, int popup, const PopupMeasures& m, int height, int pointerHeight, int anchorX, int anchorBottom,
                int anchorWidth) {
    const int background = s.find(popup, kBackground), pointer = s.find(popup, kPointer);
    if (background < 0 || pointer < 0) {
        return;
    }
    const int width = s.width(popup);
    s.resize(popup, width, height);
    s.resize(background, width, height - pointerHeight + m.overlap - s.y(background));
    // The popups' scripts don't let the pointer blend inside the popup's buffer, so it takes the
    // place of the background's bottom edge it overlaps rather than showing it through.
    s.setCovers(pointer, true);
    // The game compares the room unsigned: a pointer near the left edge leaves none, which counts as
    // plenty.
    const int widest = width - 2 * m.right, room = widest - 2 * m.side;
    int left = anchorX;
    if (room >= 0 && room < anchorWidth) {
        // The anchor is wider than the pointer can be: the pointer spans the popup less its margins,
        // centred under the anchor.
        left = anchorX + (2 * m.side - widest + anchorWidth) / 2;
        s.resize(pointer, widest, pointerHeight);
        s.move(pointer, m.right, height - pointerHeight);
    } else {
        const int pointerWidth = anchorWidth + 2 * m.side;
        s.resize(pointer, pointerWidth, pointerHeight);
        s.move(pointer, width - m.right - pointerWidth, height - pointerHeight);
    }
    s.move(popup, left - m.side - s.x(pointer), anchorBottom - height);
}

} // namespace app
