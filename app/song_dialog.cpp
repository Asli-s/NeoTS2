#include "song_dialog.hpp"

#include "dialog_fills.hpp"
#include "place_lot_dialog.hpp"

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0x0BB4001E;
constexpr std::uint32_t kPanel = 0xCDC2CAA4, kName = 1, kAccept = 0x11111111, kCancel = 0x22222222;
constexpr std::size_t kMostName = 18;  // the box's maxtext

} // namespace

bool SongDialog::open(ts2::ui::Screen& screen, int width, int height) {
    close(screen);
    root_ = screen.load(kScripts, kScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    modalBefore_ = screen.modal();
    paintFills(screen, root_, kScripts, kScript);
    screen.setVisible(screen.find(root_, kPanel), true);
    const int box = screen.find(root_, kName);
    const std::string start = screen.text(box);
    name_.attach(screen, box, kMostName, true);
    name_.setText(screen, start);
    name_.selectAll(screen);
    updateAccept(screen);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    return true;
}

void SongDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    name_.unfocus(screen);
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = modalBefore_ = -1;
}

void SongDialog::updateAccept(ts2::ui::Screen& screen) {
    accepts_ = name_.text().find_first_not_of(' ') != std::string::npos && lotTypeNameAllowed(name_.text());
    screen.setEnabled(screen.find(root_, kAccept), accepts_);
}

bool SongDialog::clicked(ts2::ui::Screen& screen, int window, std::optional<std::string>& answer) {
    const std::uint32_t id = root_ >= 0 && window >= 0 ? screen.id(window) : 0;
    if (id == kAccept && accepts_) {
        answer = name_.text();
        return true;
    }
    return id == kCancel;
}

bool SongDialog::event(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) {
    using Type = ts2::platform::Event::Type;
    if (root_ < 0) {
        return false;
    }
    switch (e.type) {
    case Type::MouseDown: return name_.mouseDown(screen, x, y, ts2::platform::ticksNs() / 1'000'000, e.shift);
    case Type::MouseMotion: name_.mouseMove(screen, x, y); return name_.holdsMouse();
    case Type::MouseUp: {
        const bool held = name_.holdsMouse();
        name_.mouseUp(screen, x, y);
        return held;
    }
    case Type::Text:
        name_.type(screen, e.text);
        updateAccept(screen);
        return true;
    case Type::KeyDown:
        name_.key(screen, e.key, e.shift, e.ctrl);
        updateAccept(screen);
        return true;
    default: return false;
    }
}

} // namespace app
