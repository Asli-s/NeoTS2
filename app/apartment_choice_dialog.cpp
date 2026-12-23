#include "apartment_choice_dialog.hpp"

#include "dialog_fills.hpp"

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0xC11F0005;
constexpr std::uint32_t kTakeEmpty = 1, kJoinTenant = 2, kAccept = 0xA000, kCancel = 0xA001;

} // namespace

bool ApartmentChoiceDialog::open(ts2::ui::Screen& screen, int width, int height) {
    close(screen);
    window_ = screen.load(kScripts, kScript, 0, 0);
    if (window_ < 0) {
        return false;
    }
    modalBefore_ = screen.modal();
    paintFills(screen, window_, kScripts, kScript);
    screen.move(window_, (width - screen.width(window_)) / 2, (height - screen.height(window_)) / 2);
    choose(screen, Answer::None);
    screen.raise(window_);
    screen.setModal(window_);
    return true;
}

void ApartmentChoiceDialog::close(ts2::ui::Screen& screen) {
    if (window_ < 0) {
        return;
    }
    screen.remove(window_);
    screen.setModal(modalBefore_);
    window_ = modalBefore_ = -1;
    chosen_ = Answer::None;
}

void ApartmentChoiceDialog::choose(ts2::ui::Screen& screen, Answer choice) {
    chosen_ = choice;
    screen.setChecked(screen.find(window_, kTakeEmpty), choice == Answer::TakeEmpty);
    screen.setChecked(screen.find(window_, kJoinTenant), choice == Answer::JoinTenant);
    screen.setEnabled(screen.find(window_, kAccept), choice != Answer::None);
}

ApartmentChoiceDialog::Answer ApartmentChoiceDialog::finish(ts2::ui::Screen& screen, Answer answer) {
    close(screen);
    return answer;
}

ApartmentChoiceDialog::Answer ApartmentChoiceDialog::clicked(ts2::ui::Screen& screen, int window) {
    if (window_ < 0) {
        return Answer::None;
    }
    const std::uint32_t id = screen.id(window);
    if (id == kTakeEmpty || id == kJoinTenant) {
        // Clicking the chosen button lets go of it.
        const Answer choice = id == kTakeEmpty ? Answer::TakeEmpty : Answer::JoinTenant;
        choose(screen, chosen_ == choice ? Answer::None : choice);
    } else if (id == kAccept && chosen_ != Answer::None) {
        return finish(screen, chosen_);
    } else if (id == kCancel) {
        return finish(screen, Answer::Cancelled);
    }
    return Answer::None;
}

ApartmentChoiceDialog::Answer ApartmentChoiceDialog::key(ts2::ui::Screen& screen, ts2::platform::Key key) {
    if (window_ >= 0 && key == ts2::platform::Key::Return && chosen_ != Answer::None) {
        return finish(screen, chosen_);
    }
    return window_ >= 0 && key == ts2::platform::Key::Escape ? finish(screen, Answer::Cancelled) : Answer::None;
}

} // namespace app
