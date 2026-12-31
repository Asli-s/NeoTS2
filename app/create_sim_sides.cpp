#include "create_sim_sides.hpp"

#include "formats/tga.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kPages = 0xCCB7BD6A, kTabs = 0x4C6B1D69, kPane = 0xACB7BA47, kTurnArea = 0x4D097B6D;
constexpr std::uint32_t kCancel = 0xED012A1C;
constexpr std::uint32_t kImages = 0x499DB772, kBarPicture = 0xCA2B0200, kColumnPicture = 0xCA2B0155, kSmallColumnPicture = 0xCB002180;
constexpr int kPastCancel = 17;   // from the cancel button to the bar's end
constexpr int kBarEnd = 40;       // the bar's rounded end, in its picture
constexpr int kWidestBar = 2048;

using Pixels = ts2::tga::Pixels;
constexpr std::size_t kChannels = 4;

// The places in withoutLinks only fit these sizes, so a mod's picture of another size stays whole.
constexpr std::uint32_t kColumnWidth = 94, kColumnHeight = 269, kSmallColumnHeight = 272;

bool whole(const std::optional<Pixels>& picture) {
    return picture && picture->rgba.size() == std::size_t{picture->width} * picture->height * kChannels;
}

void copyPixel(const Pixels& from, std::uint32_t fromX, std::uint32_t fromY, Pixels& to, std::uint32_t x, std::uint32_t y) {
    const auto source = from.rgba.begin() + static_cast<std::ptrdiff_t>((std::size_t{fromY} * from.width + fromX) * kChannels);
    std::copy_n(source, kChannels, to.rgba.begin() + static_cast<std::ptrdiff_t>((std::size_t{y} * to.width + x) * kChannels));
}

// The tabs' picture ends in the links to the bar and the cancel button's round seat. This gives it the
// straight edge from above the links, and its rounded top left corner upside down at the bottom.
Pixels withoutLinks(const Pixels& column) {
    const std::uint32_t lower = column.height - kColumnHeight;
    const std::uint32_t plainRow = 205 + lower, cornerTop = 6 + lower;
    constexpr std::uint32_t kCornerRows = 17;
    // Left of kEdgeEnd no row has a button's seat, and up to kCornerEnd the corner's outer rows have none.
    constexpr std::uint32_t kEdgeEnd = 62, kCornerEnd = 75, kOuterRows = 9;
    Pixels out = column;
    for (std::uint32_t y = plainRow + 1; y < column.height; ++y) {
        const std::uint32_t up = column.height - 1 - y;
        const std::uint32_t from = up < kCornerRows ? cornerTop + up : plainRow;
        for (std::uint32_t x = 0; x < (up < kOuterRows ? kCornerEnd : kEdgeEnd); ++x) {
            copyPixel(column, x, from, out, x, y);
        }
    }
    return out;
}

// The bar's picture made `width` pixels wide in its plain middle, so that its rounded end stays.
Pixels withWidth(const Pixels& bar, int width) {
    Pixels out;
    out.width = static_cast<std::uint32_t>(width);
    out.height = bar.height;
    out.rgba.resize(std::size_t{out.width} * out.height * kChannels);
    const int end = static_cast<int>(bar.width) - kBarEnd;
    for (std::uint32_t y = 0; y < out.height; ++y) {
        for (int x = 0; x < width; ++x) {
            const int fromEnd = width - x;
            const int from = fromEnd <= kBarEnd ? static_cast<int>(bar.width) - fromEnd : std::min(x, end - 1);
            copyPixel(bar, static_cast<std::uint32_t>(from), y, out, static_cast<std::uint32_t>(x), y);
        }
    }
    // The original's picture ends in a stray pink pixel, which the tabs' picture usually covers.
    out.rgba.back() = 0;
    return out;
}

// Copies the cancel button's round seat from the tabs' picture. The places are the button's middle in
// each picture.
void addSeat(Pixels& bar, std::array<int, 2> to, const Pixels& column, std::array<int, 2> from) {
    constexpr int kReach = 17;
    constexpr float kRadius = 16.5f, kPixelMiddle = 0.5f;
    const auto inside = [](const Pixels& p, int x, int y) {
        return x >= 0 && y >= 0 && x < static_cast<int>(p.width) && y < static_cast<int>(p.height);
    };
    for (int dy = -kReach; dy <= kReach; ++dy) {
        for (int dx = -kReach; dx <= kReach; ++dx) {
            const float mx = static_cast<float>(dx) - kPixelMiddle, my = static_cast<float>(dy) - kPixelMiddle;
            if (mx * mx + my * my <= kRadius * kRadius && inside(column, from[0] + dx, from[1] + dy) && inside(bar, to[0] + dx, to[1] + dy)) {
                copyPixel(column, static_cast<std::uint32_t>(from[0] + dx), static_cast<std::uint32_t>(from[1] + dy), bar,
                          static_cast<std::uint32_t>(to[0] + dx), static_cast<std::uint32_t>(to[1] + dy));
            }
        }
    }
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
    cancel_ = screen.find(controls, kCancel);
    barWidth_ = screen.width(bar_);
    small_ = screen.data().smallLayouts();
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
    const std::uint32_t columnPicture = small_ ? kSmallColumnPicture : kColumnPicture;
    const int barHeight = screen.height(bar_);
    if (joined) {
        screen.resize(bar_, barWidth_, barHeight);
        screen.setImage(bar_, kImages, kBarPicture);
        screen.setImage(column_, kImages, columnPicture);
        // The small layout shows only the start of the bar's picture.
        screen.setImagePart(bar_, small_ ? std::array{0, 0, barWidth_, barHeight} : std::array<int, 4>{});
        return;
    }
    const auto bar = screen.data().image(kImages, kBarPicture), column = screen.data().image(kImages, columnPicture);
    if (!whole(column) || column->width != kColumnWidth || (column->height != kColumnHeight && column->height != kSmallColumnHeight)) {
        return;
    }
    const auto barAt = screen.position(bar_), columnAt = screen.position(column_), cancelAt = screen.position(cancel_);
    const std::array<int, 2> cancel{cancelAt[0] + screen.width(cancel_) / 2, cancelAt[1] + screen.height(cancel_) / 2};
    screen.setImage(column_, withoutLinks(*column));
    const int width = cancelAt[0] + screen.width(cancel_) + kPastCancel - barAt[0];
    if (cancel_ < 0 || !whole(bar) || static_cast<int>(bar->height) != barHeight || static_cast<int>(bar->width) <= 2 * kBarEnd ||
        width <= 2 * kBarEnd || width > kWidestBar) {
        return;
    }
    Pixels longer = withWidth(*bar, width);
    addSeat(longer, {cancel[0] - barAt[0], cancel[1] - barAt[1]}, *column, {cancel[0] - columnAt[0], cancel[1] - columnAt[1]});
    screen.setImagePart(bar_, {});
    screen.resize(bar_, width, barHeight);
    screen.setImage(bar_, std::move(longer));
}

} // namespace app
