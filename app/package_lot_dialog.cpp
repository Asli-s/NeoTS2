#include "package_lot_dialog.hpp"

namespace app {

namespace {

constexpr std::uint32_t kScriptGroup = 0xA99D8A11, kScript = 0xEFFF4500;
constexpr std::uint32_t kToSite = 0x1, kToFile = 0x2, kOk = 0xA000, kCancel = 0xA001;
// The script's two choices stand at 50 and 70. The one left goes between them.
constexpr int kChoiceX = 22, kChoiceY = 60;

} // namespace

bool PackageLotDialog::open(ts2::ui::Screen& screen, int width, int height) {
    close(screen);
    root_ = screen.load(kScriptGroup, kScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    modalBefore_ = screen.modal();
    screen.setVisible(screen.find(root_, kToSite), false);
    screen.move(screen.find(root_, kToFile), kChoiceX, kChoiceY);
    screen.setChecked(screen.find(root_, kToFile), true);
    screen.setEnabled(screen.find(root_, kOk), true);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    return true;
}

void PackageLotDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = -1;
    modalBefore_ = -1;
}

PackageLotDialog::Answer PackageLotDialog::clicked(const ts2::ui::Screen& screen, int window) const {
    bool inside = false;
    for (int w = window; root_ >= 0 && w >= 0 && !inside; w = screen.parent(w)) {
        inside = w == root_;
    }
    if (!inside) {
        return Answer::None;
    }
    return screen.id(window) == kOk ? Answer::Ok : screen.id(window) == kCancel ? Answer::Cancel : Answer::None;
}

PackageLotDialog::Answer PackageLotDialog::key(const ts2::platform::Event& e) {
    using ts2::platform::Key;
    return e.key == Key::Return ? Answer::Ok : e.key == Key::Escape ? Answer::Cancel : Answer::None;
}

} // namespace app
