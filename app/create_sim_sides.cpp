#include "create_sim_sides.hpp"

#include "formats/tga.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace app {

namespace {

constexpr std::uint32_t kPages = 0xCCB7BD6A, kTabs = 0x4C6B1D69, kPane = 0xACB7BA47, kTurnArea = 0x4D097B6D;
constexpr std::uint32_t kImages = 0x499DB772, kBarPicture = 0xCA2B0200, kColumnPicture = 0xCA2B0155;

using Pixels = ts2::tga::Pixels;
constexpr std::size_t kChannels = 4;

// The places below only fit these sizes, so a mod's pictures of another size stay whole.
constexpr std::array<std::uint32_t, 2> kBarSize{455, 73}, kColumnSize{94, 269};

bool sized(const std::optional<Pixels>& picture, const std::array<std::uint32_t, 2>& size) {
    return picture && picture->width == size[0] && picture->height == size[1] &&
           picture->rgba.size() == std::size_t{size[0]} * size[1] * kChannels;
}

void copyPixel(const Pixels& from, std::uint32_t fromX, std::uint32_t fromY, Pixels& to, std::uint32_t x, std::uint32_t y) {
    const auto source = from.rgba.begin() + static_cast<std::ptrdiff_t>((std::size_t{fromY} * from.width + fromX) * kChannels);
    std::copy_n(source, kChannels, to.rgba.begin() + static_cast<std::ptrdiff_t>((std::size_t{y} * to.width + x) * kChannels));
}

// The tabs' picture ends in the links to the bar and the cancel button's round seat. This gives it the
// straight edge from above the links, and its rounded top left corner upside down at the bottom.
Pixels withoutLinks(const Pixels& column) {
    constexpr std::uint32_t kPlainRow = 205, kCornerTop = 6, kCornerRows = 17;
    // Left of kEdgeEnd no row has a button's seat, and up to kCornerEnd the corner's outer rows have none.
    constexpr std::uint32_t kEdgeEnd = 62, kCornerEnd = 75, kOuterRows = 9;
    Pixels out = column;
    for (std::uint32_t y = kPlainRow + 1; y < column.height; ++y) {
        const std::uint32_t up = column.height - 1 - y;
        const std::uint32_t from = up < kCornerRows ? kCornerTop + up : kPlainRow;
        for (std::uint32_t x = 0; x < (up < kOuterRows ? kCornerEnd : kEdgeEnd); ++x) {
            copyPixel(column, x, from, out, x, y);
        }
    }
    return out;
}

// The bar's picture with the cancel button's seat from the tabs' picture. The bar's last pixel is a
// stray pink one, which the tabs' picture usually covers.
Pixels withSeat(const Pixels& bar, const Pixels& column) {
    constexpr float kMiddleX = 27.5f, kMiddleY = 241.5f, kRadius = 16.5f;  // the seat
    constexpr std::uint32_t kLeft = 11, kTop = 225, kSide = 34;            // a square around it
    constexpr std::uint32_t kToBarX = 396, kToBarY = 196;                  // between the two pictures' corners
    Pixels out = bar;
    out.rgba.back() = 0;
    for (std::uint32_t y = kTop; y < kTop + kSide; ++y) {
        for (std::uint32_t x = kLeft; x < kLeft + kSide; ++x) {
            const float dx = static_cast<float>(x) - kMiddleX, dy = static_cast<float>(y) - kMiddleY;
            if (dx * dx + dy * dy <= kRadius * kRadius) {
                copyPixel(column, x, y, out, x + kToBarX, y - kToBarY);
            }
        }
    }
    return out;
}

void widen(ts2::ui::Screen& screen, int window, int by) {
    if (window >= 0) {
        screen.resize(window, screen.width(window) + by, screen.height(window));
    }
}

void shiftRight(ts2::ui::Screen& screen, int window, int by) {
    if (window >= 0) {
        screen.move(window, screen.x(window) + by, screen.y(window));
    }
}

} // namespace

void CreateSimSides::attach(ts2::ui::Screen& screen, int root, int controls, bool widensWindow) {
    *this = {};
    const int pane = controls >= 0 ? screen.find(controls, kPane) : -1;
    if (pane < 0 || screen.children(pane).size() < 2) {
        return;
    }
    root_ = widensWindow ? root : -1;
    controls_ = controls;
    pane_ = pane;
    pages_ = screen.find(controls, kPages);
    tabs_ = screen.find(controls, kTabs);
    turnArea_ = widensWindow ? screen.find(root, kTurnArea) : -1;
    bar_ = screen.children(pane)[0];
    column_ = screen.children(pane)[1];
}

void CreateSimSides::move(ts2::ui::Screen& screen, int shift) {
    if (controls_ < 0 || shift == shift_) {
        return;
    }
    if ((shift == 0) != (shift_ == 0)) {
        showJoint(screen, shift == 0);
    }
    const int by = shift - shift_;
    shift_ = shift;
    for (const int window : {pages_, tabs_, column_}) {
        shiftRight(screen, window, by);
    }
    // Windows only show and pass the mouse on to what is inside them.
    for (const int window : {root_, controls_, pane_, turnArea_}) {
        widen(screen, window, by);
    }
}

void CreateSimSides::showJoint(ts2::ui::Screen& screen, bool joined) {
    // Apart, the see-through left half of the tabs' picture can lie over the bar's end and would erase it.
    screen.setCovers(column_, joined);
    if (joined) {
        screen.setImage(bar_, kImages, kBarPicture);
        screen.setImage(column_, kImages, kColumnPicture);
        return;
    }
    const auto bar = screen.data().image(kImages, kBarPicture), column = screen.data().image(kImages, kColumnPicture);
    if (!sized(column, kColumnSize)) {
        return;
    }
    screen.setImage(column_, withoutLinks(*column));
    if (sized(bar, kBarSize)) {
        screen.setImage(bar_, withSeat(*bar, *column));
    }
}

} // namespace app
