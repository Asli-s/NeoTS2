#include "aspiration_dialog.hpp"

#include "content/turn_ons.hpp"
#include "content/ui_meters.hpp"

#include <algorithm>
#include <iterator>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0xCC16A49E, kTurnOnsScript = 0xCAFE0045;
constexpr std::uint32_t kImages = 0x499DB772, kUiText = 0x7FA7DC7C;
constexpr std::uint32_t kQuestion = 0x2D9B8E78, kAccept = 0xA000;
constexpr std::uint32_t kSlotButtons[] = {0x8002, 0x9002, 0xA002}, kSlotPictures[] = {0x8003, 0x9003, 0xA003};
constexpr int kGrowUp = 0x40, kGrilledCheese = 0x100;

} // namespace

bool AspirationDialog::open(ts2::ui::Screen& screen, int width, int height, Inputs inputs) {
    close(screen);
    root_ = screen.load(kScripts, inputs.turnOnsOnly ? kTurnOnsScript : kScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    modalBefore_ = screen.modal();
    width_ = width;
    height_ = height;
    turnOnsOnly_ = inputs.turnOnsOnly;
    aspiration_ = inputs.aspiration;
    turnOns_ = inputs.turnOns;
    if (!turnOnsOnly_) {
        screen.setText(screen.find(root_, kQuestion), inputs.question);
        showAspirationPortrait(screen, root_, inputs.portrait);
        checkAspiration(screen, root_, aspiration_);
        panel_.attach(screen, root_, std::move(inputs.lists));
        if (aspiration_ != 0) {
            panel_.fill(screen, aspiration_);
        }
    }
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    for (std::size_t slot = 0; slot < turnOns_.size(); ++slot) {
        showSlot(screen, slot);
    }
    showAccept(screen);
    return true;
}

void AspirationDialog::close(ts2::ui::Screen& screen) {
    chooser_.close(screen);
    if (root_ < 0) {
        return;
    }
    panel_.detach();
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = modalBefore_ = -1;
}

void AspirationDialog::showSlot(ts2::ui::Screen& screen, std::size_t slot) {
    const int number = turnOns_[slot];
    const int picture = screen.find(root_, kSlotPictures[slot]);
    screen.setTip(screen.find(root_, kSlotButtons[slot]), number != 0 ? screen.data().text(kUiText, ts2::content::turnOnName(number)) : std::string());
    const auto icon = number != 0 ? screen.data().image(kImages, ts2::content::turnOnIcon(number)) : std::nullopt;
    screen.setVisible(picture, icon.has_value());
    if (icon && picture >= 0) {
        screen.setImage(picture, ts2::content::scaled(*icon, static_cast<std::uint32_t>(screen.width(picture)),
                                                      static_cast<std::uint32_t>(screen.height(picture))));
    }
}

// Grow Up and Grilled Cheese can't be picked here.
void AspirationDialog::showAccept(ts2::ui::Screen& screen) {
    const bool aspires = turnOnsOnly_ || (aspiration_ != 0 && aspiration_ != kGrowUp && aspiration_ != kGrilledCheese);
    screen.setEnabled(screen.find(root_, kAccept), aspires && std::ranges::find(turnOns_, 0) == turnOns_.end());
}

bool AspirationDialog::clicked(ts2::ui::Screen& screen, int window) {
    if (root_ < 0) {
        return false;
    }
    if (chooser_.isOpen()) {
        if (const auto number = chooser_.clicked(screen, window)) {
            chooser_.close(screen);
            if (*number != 0) {
                turnOns_[slot_] = *number;
            }
            showSlot(screen, slot_);
            showAccept(screen);
        }
        return false;
    }
    if (window == screen.find(root_, kAccept)) {
        return true;
    }
    const auto button = std::ranges::find(kSlotButtons, screen.id(window));
    if (button != std::end(kSlotButtons)) {
        slot_ = static_cast<std::size_t>(button - std::begin(kSlotButtons));
        chooser_.open(screen, width_, height_, turnOns_[slot_], turnOns_);
        return false;
    }
    // Clicking the picked aspiration again slides its panel in or out.
    if (const int flag = aspirationOfButton(screen, window); flag != 0 && !turnOnsOnly_) {
        if (flag == aspiration_) {
            panel_.toggle();
        } else {
            aspiration_ = flag;
            panel_.show(flag);
        }
        checkAspiration(screen, root_, flag);
        showAccept(screen);
    }
    return false;
}

void AspirationDialog::tick(ts2::ui::Screen& screen) {
    chooser_.tick(screen);
    if (root_ >= 0 && !turnOnsOnly_ && aspiration_ != 0) {
        panel_.tick(screen);
    }
}

} // namespace app
