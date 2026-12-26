#include "package_breed_dialog.hpp"

#include "diag/log.hpp"

#include <cmath>
#include <cstdint>
#include <tuple>

namespace app {

namespace pf = ts2::platform;

namespace {

constexpr std::uint32_t kScript = 0xFEED2050;
constexpr std::uint32_t kFileTitle = 0xAA, kSiteTitle = 0xBB, kSiteName = 0x101BB;
constexpr std::uint32_t kName = 0x101AA, kDescription = 0x10200, kOk = 0x11111111, kCancel = 0x22222222;
constexpr std::size_t kNameLetters = 36, kDescriptionLetters = 1000;
constexpr DescriptionBox::BarPictures kBar{0x0DDD0150, 0x0DDD0155};

std::uint64_t now() { return pf::ticksNs() / 1'000'000; }

} // namespace

bool PackageBreedDialog::open(ts2::ui::Screen& screen) {
    close();
    if (!openScript(screen, kScript)) {
        ts2::diag::warnOnce("Create a Pet: the window that packages a breed is missing");
        return false;
    }
    screen.setVisible(screen.find(root_, kFileTitle), true);
    screen.setVisible(screen.find(root_, kSiteTitle), false);
    screen.setVisible(own(kSiteName), false);
    name_.attach(screen, own(kName), kNameLetters, true);
    description_.attach(screen, own(kDescription), kDescriptionLetters, false, kBar);
    description_.takeLineBreaks(true);
    description_.setText(screen, {});
    name_.setText(screen, {});
    name_.focus(screen);
    return true;
}

void PackageBreedDialog::close() {
    if (isOpen()) {
        name_.unfocus(*screen_);
        description_.unfocus(*screen_);
        name_ = {};
        description_ = {};
        closeScript();
    }
}

PackageBreedDialog::Answer PackageBreedDialog::clicked(int window) const {
    const std::uint32_t id = isOpen() ? ownId(window) : 0;
    return id == kOk ? Answer::Ok : id == kCancel ? Answer::Cancel : Answer::None;
}

bool PackageBreedDialog::under(int box, int x, int y) const {
    int w = screen_->mouseWindow(x, y);
    while (w >= 0 && w != box) {
        w = screen_->parent(w);
    }
    return w >= 0;
}

PackageBreedDialog::Answer PackageBreedDialog::event(const pf::Event& e, int x, int y) {
    using Type = pf::Event::Type;
    if (!isOpen()) {
        return Answer::None;
    }
    auto& s = *screen_;
    const bool left = e.button == pf::MouseButton::Left;
    if (e.type == Type::MouseDown && left) {
        for (auto [box, id, other] : {std::tuple{&name_, kName, &description_}, std::tuple{&description_, kDescription, &name_}}) {
            if (under(own(id), x, y)) {
                other->unfocus(s);
                box->mouseDown(s, x, y, now(), e.shift);
            }
        }
    } else if (e.type == Type::MouseUp && left) {
        name_.mouseUp(s, x, y);
        description_.mouseUp(s, x, y);
    } else if (e.type == Type::MouseMotion) {
        name_.mouseMove(s, x, y);
        description_.mouseMove(s, x, y);
    } else if (e.type == Type::MouseWheel) {
        description_.wheel(s, x, y, static_cast<int>(std::lround(e.wheel * 120)));
    } else if (e.type == Type::Text) {
        for (DescriptionBox* box : {&name_, &description_}) {
            if (box->focused()) {
                box->type(s, e.text);
            }
        }
    } else if (e.type == Type::KeyDown) {
        if (e.key == pf::Key::Escape && !e.repeat) {
            return Answer::Cancel;
        }
        if (e.key == pf::Key::Return && !description_.focused()) {
            return e.repeat ? Answer::None : Answer::Ok;
        }
        for (DescriptionBox* box : {&name_, &description_}) {
            if (box->focused()) {
                box->key(s, e.key, e.shift, e.ctrl);
            }
        }
    }
    return Answer::None;
}

void PackageBreedDialog::tick() {
    if (isOpen()) {
        description_.tick(*screen_, now());
    }
}

} // namespace app
