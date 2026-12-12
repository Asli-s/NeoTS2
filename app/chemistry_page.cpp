#include "chemistry_page.hpp"

#include "content/turn_ons.hpp"
#include "content/ui_meters.hpp"

#include <algorithm>
#include <array>

namespace app {

namespace {

constexpr std::uint32_t kImages = 0x499DB772;

// The page's half that holds the slots: two turn-ons, then the turn-off. Each slot has its icon
// and a button whose tip names it.
constexpr std::uint32_t kHalf = 0x1000;
constexpr std::uint32_t kSlots[] = {0x1001, 0x1002, 0x1003};
constexpr std::uint32_t kIcon = 0x6, kTipButton = 0x5;
constexpr std::size_t kTurnOnSlots = 2;

constexpr std::uint32_t kUiText = 0x7FA7DC7C;

} // namespace

void ChemistryPage::attach(ts2::ui::Screen& screen, int page) {
    screen_ = &screen;
    page_ = page;
    for (std::size_t i = 0; i < std::size(kSlots); ++i) {
        showSlot(i, 0);
    }
}

void ChemistryPage::show(std::span<const std::int16_t> personData) {
    if (screen_ == nullptr) {
        return;
    }
    std::array<int, kTurnOnSlots> ons{};
    std::array<int, 1> off{};
    ts2::content::listTurnOns(personData, false, ons);
    ts2::content::listTurnOns(personData, true, off);
    for (std::size_t i = 0; i < kTurnOnSlots; ++i) {
        showSlot(i, ons[i]);
    }
    showSlot(kTurnOnSlots, off[0]);
}

void ChemistryPage::showSlot(std::size_t slot, int number) {
    if (shown_[slot] == number) {
        return;
    }
    shown_[slot] = number;
    auto& s = *screen_;
    const int window = s.find(s.find(page_, kHalf), kSlots[slot]);
    s.setVisible(window, number != 0);
    if (number == 0) {
        return;
    }
    s.setTip(s.find(window, kTipButton), s.data().text(kUiText, ts2::content::turnOnName(number)));
    // The icon keeps its own size, centred in its window. A missing icon leaves the window empty.
    const int icon = s.find(window, kIcon);
    auto picture = s.data().image(kImages, ts2::content::turnOnIcon(number));
    s.setVisible(icon, picture.has_value());
    if (picture) {
        const int w = s.width(icon), h = s.height(icon);
        s.setImage(icon, ts2::content::placed(*picture, static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h),
                                              (w - static_cast<int>(picture->width)) / 2, (h - static_cast<int>(picture->height)) / 2));
    }
}

} // namespace app
