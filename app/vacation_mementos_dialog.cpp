#include "vacation_mementos_dialog.hpp"

#include "content/trip_booking.hpp"
#include "content/ui_meters.hpp"
#include "content/ui_text.hpp"
#include "content/vacation_mementos.hpp"
#include "dialog_fills.hpp"

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0xACDC6300, kImages = 0x499DB772;
constexpr std::uint32_t kPages[] = {0xA001, 0xA002}, kPrevious = 0x1004, kNext = 0x1005, kAccept = 0xAAAA;
constexpr std::uint32_t kTitle = 0x1000, kCount = 0x2000, kTraveler = 0x2001, kFirstSuitcase = 0x1501;
constexpr std::uint32_t kBar = 0x3000, kBarFill = 3, kBarFillPicture = 0x8E900155, kBarGradient = 0x8E900165;
constexpr std::uint32_t kTitleText = 0x02590002, kCountText = 0x02590001, kStepsText = 0x025A0001, kFirstTravelerText = 0x025A0002;

} // namespace

bool VacationMementosDialog::open(ts2::ui::Screen& screen, int width, int height, const std::array<std::uint32_t, 2>& mementos,
                                  const std::function<std::string(std::uint32_t)>& text) {
    using ts2::content::kVacationMementos;
    close(screen);
    root_ = screen.load(kScripts, kScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    modalBefore_ = screen.modal();
    paintFills(screen, root_, kScripts, kScript);
    // A memento has two buttons, in grey and in colour, numbered from 1.
    int owned = 0;
    for (std::uint32_t i = 0; i < kVacationMementos; ++i) {
        const bool has = (mementos[i / 32] >> (i % 32) & 1) != 0;
        owned += has ? 1 : 0;
        for (const std::uint32_t page : kPages) {
            const int window = screen.find(root_, page);
            screen.setVisible(screen.find(window, 2 * i + 1), !has);
            screen.setVisible(screen.find(window, 2 * i + 2), has);
        }
    }
    screen.setText(screen.find(root_, kTitle), text(kTitleText));
    screen.setText(screen.find(root_, kCount), ts2::content::formatted(text(kCountText), {std::to_string(owned), std::to_string(kVacationMementos)}));
    const std::size_t rank = ts2::content::travelerRank(ts2::content::numberList(text(kStepsText)), owned);
    screen.setText(screen.find(root_, kTraveler), text(kFirstTravelerText + static_cast<std::uint32_t>(rank)));
    const std::size_t suitcase = ts2::content::suitcaseFor(owned);
    for (std::uint32_t i = 0; i < ts2::content::kSuitcases; ++i) {
        screen.setVisible(screen.find(root_, kFirstSuitcase + i), i == suitcase);
    }
    const auto fill = screen.data().image(kImages, kBarFillPicture), gradient = screen.data().image(kImages, kBarGradient);
    if (const int bar = screen.find(screen.find(root_, kBar), kBarFill); bar >= 0 && fill && gradient) {
        const int row = ts2::content::meterRow(owned, 0, static_cast<int>(kVacationMementos), static_cast<int>(gradient->height));
        screen.setImage(bar, ts2::content::paintBar(*fill, *gradient, row));
    }
    showPage(screen, false);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    return true;
}

void VacationMementosDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = -1;
    modalBefore_ = -1;
}

void VacationMementosDialog::showPage(ts2::ui::Screen& screen, bool second) {
    screen.setVisible(screen.find(root_, kPages[0]), !second);
    screen.setVisible(screen.find(root_, kPages[1]), second);
    screen.setEnabled(screen.find(root_, kPrevious), second);
    screen.setEnabled(screen.find(root_, kNext), !second);
}

void VacationMementosDialog::clicked(ts2::ui::Screen& screen, int window) {
    if (root_ < 0 || window < 0) {
        return;
    }
    const std::uint32_t id = screen.id(window);
    if (id == kAccept) {
        close(screen);
    } else if (id == kPrevious || id == kNext) {
        showPage(screen, id == kNext);
    }
}

} // namespace app
