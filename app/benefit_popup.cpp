#include "benefit_popup.hpp"

#include "ui/edge_upscale.hpp"

#include <algorithm>
#include <array>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0xABBA4022;
constexpr std::uint32_t kBackground = 1, kPicture = 0x1001, kTitle = 0x2001, kBody = 0x2003;

} // namespace

void BenefitPopup::attach(ts2::ui::Screen& screen) {
    remove(screen);
    screen_ = &screen;
    popup_ = screen.load(kScripts, kScript, 0, 0);
    if (popup_ < 0) {
        return;
    }
    const int body = screen.find(popup_, kBody);
    height_ = screen.height(popup_);
    bodyBottom_ = body >= 0 ? screen.y(body) + screen.height(body) : height_;
    fade_.attach(screen, popup_);
}

void BenefitPopup::remove(ts2::ui::Screen& screen) {
    if (popup_ >= 0) {
        screen.remove(popup_);
    }
    popup_ = -1;
    button_ = -1;
    fade_ = PopupFade{};
}

void BenefitPopup::hide() {
    button_ = -1;
    fade_.show(false);
}

void BenefitPopup::show(ts2::ui::Screen& screen, int button, const std::string& line, const ts2::tga::Pixels* picture,
                        const ts2::tga::Pixels& shape) {
    if (popup_ < 0) {
        return;
    }
    button_ = button;
    const auto bar = line.find('|');
    std::string body = bar == std::string::npos ? "" : line.substr(bar + 1);
    if (const auto end = body.find('|'); end != std::string::npos) {
        body.erase(end);
    }
    // A title too long for its line goes on to a second one, as the game shows it, although the
    // script asks for one line.
    const int titleWindow = screen.find(popup_, kTitle);
    screen.setWrapped(titleWindow, true);
    screen.setText(titleWindow, line.substr(0, bar));
    const int pictureWindow = screen.find(popup_, kPicture);
    screen.setVisible(pictureWindow, picture != nullptr);
    if (picture != nullptr) {
        screen.setImage(pictureWindow, shape.width != 0 ? ts2::ui::cutToShape(*picture, shape, screen.uiSize()) : *picture);
    }
    // The popup grows or shrinks with its body's text and keeps its room under the body.
    const int bodyWindow = screen.find(popup_, kBody);
    screen.setWrapped(bodyWindow, true);
    screen.setText(bodyWindow, body);
    screen.fitHeightToText(bodyWindow);
    const int height = screen.y(bodyWindow) + screen.height(bodyWindow) + height_ - bodyBottom_;
    const int width = screen.width(popup_);
    screen.resize(popup_, width, height);
    // The background shares its id with the popup itself, so it is looked for among its children.
    for (const int child : screen.children(popup_)) {
        if (screen.id(child) == kBackground) {
            screen.resize(child, screen.width(child), height);
        }
    }
    // Above the button and right of it, kept on the screen. When that would cover the button, it
    // goes to the button's left.
    const auto [left, top] = screen.position(button);
    const int right = left + screen.width(button), bottom = top + screen.height(button);
    const auto [screenWidth, screenHeight] = screen.size();
    const auto inside = [&](int x, int y) {
        return std::array<int, 2>{screenWidth > 0 ? std::clamp(x, 0, std::max(0, screenWidth - width)) : x,
                                  screenHeight > 0 ? std::clamp(y, 0, std::max(0, screenHeight - height)) : y};
    };
    auto [x, y] = inside(right, top - height);
    if (x < right && left < x + width && y < bottom && top < y + height) {
        x = inside(left - width, y)[0];
    }
    screen.move(popup_, x, y);
    screen.raise(popup_);
    fade_.show(true);
}

} // namespace app
