#include "cage_pet_dialog.hpp"

#include "dialog_fills.hpp"

#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0xFEEDBAAF, kCellScript = 0xFEEDEABC;
constexpr std::uint32_t kLooks = 0x1001, kName = 0x2002, kOk = 0x11111111, kCancel = 0x22222222;
constexpr std::uint32_t kCellPicture = 0x2, kCellButton = 0x3;
constexpr std::size_t kMaxName = 18;
// The list shows as many columns as its width holds.
constexpr CellList::Grid kGrid{.rows = 2};

} // namespace

bool CagePetDialog::open(ts2::ui::Screen& screen, int width, int height, SwatchStrip::Choices looks) {
    close(screen);
    root_ = screen.load(kScripts, kScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    modalBefore_ = screen.modal();
    paintFills(screen, root_, kScripts, kScript);
    looks_ = std::move(looks.pictures);
    chosen_ = 0;
    cells_.attach(screen, screen.find(root_, kLooks), kCellScript, kGrid);
    showLooks(screen);
    const int name = screen.find(root_, kName);
    name_ = NameBox();
    name_.attach(screen, name, name, kMaxName);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    tick(screen, 0);
    return true;
}

void CagePetDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    name_.unfocus(screen);
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = modalBefore_ = -1;
    looks_.clear();
}

void CagePetDialog::showLooks(ts2::ui::Screen& screen) {
    cells_.show(looks_.size(), [&](int cell, std::size_t index) {
        const int picture = screen.find(cell, kCellPicture);
        screen.setVisible(picture, looks_[index] != nullptr);
        if (looks_[index] != nullptr) {
            screen.setImage(picture, *looks_[index]);
        }
        screen.setChecked(screen.find(cell, kCellButton), index == chosen_);
    });
}

void CagePetDialog::showPictures(ts2::ui::Screen& screen, const SwatchStrip::Choices& looks) {
    if (root_ >= 0 && looks.pictures.size() == looks_.size()) {
        looks_ = looks.pictures;
        showLooks(screen);
    }
}

CagePetDialog::Click CagePetDialog::clicked(ts2::ui::Screen& screen, int window) {
    if (root_ < 0 || window < 0) {
        return Click::None;
    }
    if (const auto look = cells_.itemAt(window)) {
        chosen_ = *look;
        showLooks(screen);
        return Click::None;
    }
    if (cells_.clicked(window)) {
        showLooks(screen);
        return Click::None;
    }
    const std::uint32_t id = screen.id(window);
    return id == kOk ? Click::Ok : id == kCancel ? Click::Cancel : Click::None;
}

bool CagePetDialog::event(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) {
    using Type = ts2::platform::Event::Type;
    const bool left = e.button == ts2::platform::MouseButton::Left;
    switch (e.type) {
    case Type::MouseDown:
        if (left && name_.under(screen, x, y)) {
            name_.mouseDown(screen, x, y, ts2::platform::ticksNs() / 1'000'000, e.shift);
            return true;
        }
        if (left) {
            name_.unfocus(screen);
        }
        return false;
    case Type::MouseMotion:
        name_.mouseMove(screen, x, y);
        return name_.holdsMouse();
    case Type::MouseUp: {
        const bool held = left && name_.holdsMouse();
        if (held) {
            name_.mouseUp(screen, x, y);
        }
        return held;
    }
    case Type::Text:
        if (name_.focused()) {
            name_.type(screen, e.text);
        }
        return name_.focused();
    case Type::KeyDown:
        if (name_.focused()) {
            name_.key(screen, e.key, e.shift, e.ctrl);
        }
        return name_.focused();
    default:
        return false;
    }
}

void CagePetDialog::tick(ts2::ui::Screen& screen, std::uint64_t ms) {
    if (root_ >= 0) {
        name_.tick(screen, ms);
        screen.setEnabled(screen.find(root_, kOk), !name_.name().empty());
    }
}

} // namespace app
