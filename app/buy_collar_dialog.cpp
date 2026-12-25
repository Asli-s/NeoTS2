#include "buy_collar_dialog.hpp"

#include "plan_outfit_dialog.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kScript = 0xFEEDA009, kCollarItem = 0xFEEDA011;
constexpr std::uint32_t kBigPicture = 0xD002;
constexpr std::uint32_t kImages = 0x499DB772, kBigShape = 0xFEEE9305;

struct Species {
    std::uint32_t button, flag;
};
constexpr std::array<Species, 3> kSpecies{{{0xECC70000, 2}, {0xECC70001, 4}, {0xECC70002, 8}}};

} // namespace

bool BuyCollarDialog::open(ts2::ui::Screen& screen, int width, int height, Source source) {
    if (!openWindow(screen, width, height, kScript, std::move(source.goods))) {
        return false;
    }
    source_ = std::move(source);
    species_ = kSpecies[0].button;
    fillRack();
    showAll(screen);
    return true;
}

const ShopDialog::Controls& BuyCollarDialog::controls() const {
    static constexpr Controls kControls{
        .ok = 0x11111111,
        .cancel = 0x22222222,
        .simView = std::nullopt,
        .rackPage = 0x0CCD0000,
        .cartPage = 0x0CCD0001,
        .cartList = 0x100000A4,
        .constants = 0x3000,
        .ownConstants = true,
        .itemButton = 0x3,
        .itemPicture = 0x2,
    };
    return kControls;
}

ShopDialog::Layout BuyCollarDialog::rackLayout() const {
    return {"kCollapsedRows", "kCollapsedColumns", kCollarItem, kSquareShape, "kCollapsedThumbMarginX", "kCollapsedThumbMarginY"};
}

void BuyCollarDialog::fillRack() {
    offered_.clear();
    const auto species = std::ranges::find(kSpecies, species_, &Species::button);
    for (const auto& collar : source_.collars) {
        if (species != kSpecies.end() && (collar.species & species->flag) != 0) {
            offered_.push_back(collar.piece);
        }
    }
}

// With several collars marked in the cart the picture is of the first of them.
void BuyCollarDialog::showRackButtons(ts2::ui::Screen& screen) {
    for (const auto& species : kSpecies) {
        if (const int window = screen.find(root_, species.button); window >= 0) {
            screen.setChecked(window, species.button == species_);
        }
    }
    const int window = screen.find(root_, kBigPicture);
    const auto marked = firstMarked();
    if (window < 0) {
        return;
    }
    if (marked && marked != pictured_) {
        const auto picture = source_.bigPicture ? source_.bigPicture(*marked, static_cast<unsigned>(screen.width(window))) : std::nullopt;
        const auto shape = screen.data().image(kImages, kBigShape);
        if (picture) {
            screen.setImage(window, shape ? framedClothingPicture(*picture, *shape) : *picture);
        }
        pictured_ = picture ? marked : std::nullopt;
    }
    screen.setVisible(window, marked && marked == pictured_);
}

bool BuyCollarDialog::rackButton(ts2::ui::Screen& screen, std::uint32_t id) {
    if (std::ranges::find(kSpecies, id, &Species::button) == kSpecies.end()) {
        return false;
    }
    species_ = id;
    fillRack();
    openList(screen);
    return true;
}

} // namespace app
