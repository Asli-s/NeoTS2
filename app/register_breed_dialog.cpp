#include "register_breed_dialog.hpp"

#include "content/ui_text.hpp"
#include "dialog_fills.hpp"

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0xFEEDA013;
constexpr std::uint32_t kPrice = 0x555500AA, kName = 0x000101AA, kOk = 0x11111111, kCancel = 0x22222222;  // window ids, leakcheck: ok
constexpr std::size_t kMaxName = 36;

} // namespace

bool RegisterBreedDialog::open(ts2::ui::Screen& screen, int width, int height, int price) {
    close(screen);
    root_ = screen.load(kScripts, kScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    modalBefore_ = screen.modal();
    paintFills(screen, root_, kScripts, kScript);
    if (const int text = screen.find(root_, kPrice); text >= 0) {
        screen.setText(text, ts2::content::formatted(screen.text(text), {ts2::content::moneyText(price)}));
    }
    const int name = screen.find(root_, kName);
    name_ = NameBox();
    name_.attach(screen, name, name, kMaxName);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    tick(screen, 0);
    return true;
}

void RegisterBreedDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    name_.unfocus(screen);
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = modalBefore_ = -1;
}

RegisterBreedDialog::Click RegisterBreedDialog::clicked(const ts2::ui::Screen& screen, int window) const {
    const std::uint32_t id = root_ >= 0 && window >= 0 ? screen.id(window) : 0;
    return id == kOk ? Click::Ok : id == kCancel ? Click::Cancel : Click::None;
}

bool RegisterBreedDialog::event(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) {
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

void RegisterBreedDialog::tick(ts2::ui::Screen& screen, std::uint64_t ms) {
    if (root_ >= 0) {
        name_.tick(screen, ms);
        screen.setEnabled(screen.find(root_, kOk), !name_.name().empty());
    }
}

} // namespace app
