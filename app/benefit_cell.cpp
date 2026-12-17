#include "benefit_cell.hpp"

#include "ui/edge_upscale.hpp"

namespace app {

namespace {

// The connections to the level below, the pictures for a level to choose and one bought, the overlay
// of a level that can't be chosen and the checkmarks of a chosen and a bought level.
constexpr std::uint32_t kSolidLink = 0xAA01, kDottedLink = 0xAA02;
constexpr std::uint32_t kChoicePicture = 0xAA0C, kBoughtPicture = 0xAA0D;
constexpr std::uint32_t kDisabled = 0xAA0B, kChosenMark = 0xAA10, kBoughtMark = 0xAA11;
constexpr std::uint32_t kImages = 0x499DB772, kShapeImage = 0xABBA5140;

} // namespace

ts2::tga::Pixels benefitShape(ts2::ui::Screen& screen) { return screen.data().image(kImages, kShapeImage).value_or(ts2::tga::Pixels{}); }

void showBenefitCell(ts2::ui::Screen& screen, int window, const BenefitCell& cell, const ts2::tga::Pixels& shape) {
    const auto part = [&](std::uint32_t id) { return screen.find(window, id); };
    screen.setVisible(part(BenefitCell::kChoiceButton), !cell.bought);
    screen.setVisible(part(BenefitCell::kBoughtButton), cell.bought);
    const int button = part(cell.bought ? BenefitCell::kBoughtButton : BenefitCell::kChoiceButton);
    screen.setChecked(button, cell.chosen);
    screen.setEnabled(button, cell.canChoose);
    const int shown = part(cell.bought ? kBoughtPicture : kChoicePicture);
    screen.setVisible(part(cell.bought ? kChoicePicture : kBoughtPicture), false);
    screen.setVisible(shown, cell.picture != nullptr);
    if (cell.picture != nullptr) {
        screen.setImage(shown, shape.width != 0 ? ts2::ui::cutToShape(*cell.picture, shape, screen.uiSize()) : *cell.picture);
    }
    screen.setVisible(part(kChosenMark), cell.chosen && !cell.bought);
    screen.setVisible(part(kBoughtMark), cell.bought);
    screen.setVisible(part(kDisabled), !cell.canChoose && !cell.bought);
    screen.setVisible(part(kSolidLink), (cell.canChoose || cell.chosen) && !cell.bottom);
    screen.setVisible(part(kDottedLink), !(cell.canChoose || cell.chosen) && !cell.bottom);
}

int benefitButtonAt(ts2::ui::Screen& screen, int window, int x, int y) {
    for (const std::uint32_t id : {BenefitCell::kChoiceButton, BenefitCell::kBoughtButton}) {
        const int button = screen.find(window, id);
        if (button < 0 || !screen.visible(button)) {
            continue;
        }
        const auto [left, top] = screen.position(button);
        if (x >= left && y >= top && x < left + screen.width(button) && y < top + screen.height(button)) {
            return button;
        }
    }
    return -1;
}

} // namespace app
