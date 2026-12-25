#include "picture_window.hpp"

#include <algorithm>

namespace app {

namespace {

constexpr std::uint32_t kGroup = 0xA99D8A11, kScript = 0x49010000;
constexpr std::uint32_t kPicture = 0xA1, kHandle = 0xA2, kClose = 0xA3, kCorner = 0xA4, kView = 0xA5;

} // namespace

bool PictureWindow::open(ts2::ui::Screen& screen) {
    if (isOpen()) {
        screen.raise(root_);
        return true;
    }
    screen_ = &screen;
    root_ = screen.load(kGroup, kScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    picture_ = screen.find(root_, kPicture);
    view_ = screen.find(root_, kView);
    handle_ = screen.find(root_, kHandle);
    close_ = screen.find(root_, kClose);
    // An empty rectangle in the script marks how far from the corner the window goes.
    const int corner = screen.find(root_, kCorner);
    corner_ = corner >= 0 ? std::array<int, 2>{screen.x(corner), screen.y(corner)} : std::array<int, 2>{screen.width(root_), screen.height(root_)};
    if (picture_ >= 0) {
        screen.setSecondView(picture_, true);
    }
    screen.raise(root_);
    return true;
}

void PictureWindow::close() {
    if (isOpen()) {
        screen_->remove(root_);
    }
    *this = {};
}

void PictureWindow::show(bool shown) {
    if (!isOpen() || screen_->visible(root_) == shown) {
        return;
    }
    screen_->setVisible(root_, shown);
    if (!shown) {
        grab_.reset();
    }
}

void PictureWindow::place(int width, int height, const std::optional<std::array<int, 2>>& panel) {
    if (!isOpen()) {
        return;
    }
    int x = screen_->x(root_), y = screen_->y(root_);
    if (!moved_) {
        x = width - corner_[0];
        y = height - corner_[1];
        // On a narrow screen it goes above the live panel instead of over it.
        if (panel && x <= (*panel)[0]) {
            x = (*panel)[0] - corner_[0];
            y = (*panel)[1] - corner_[1];
        }
    }
    x = std::clamp(x, 0, std::max(0, width - screen_->width(root_)));
    y = std::clamp(y, 0, std::max(0, height - screen_->height(root_)));
    if (x != screen_->x(root_) || y != screen_->y(root_)) {
        screen_->move(root_, x, y);
    }
}

PictureWindow::Click PictureWindow::clicked(int window) const {
    if (!isOpen() || window < 0) {
        return Click::None;
    }
    return window == close_ ? Click::Close : window == view_ ? Click::View : Click::None;
}

void PictureWindow::mouse(const ts2::platform::Event& e, int x, int y) {
    using Type = ts2::platform::Event::Type;
    if (!shown()) {
        return;
    }
    if (e.type == Type::MouseDown && e.button == ts2::platform::MouseButton::Left && handle_ >= 0 && screen_->buttonAt(x, y) == handle_) {
        grab_ = {x - screen_->x(root_), y - screen_->y(root_)};
    } else if (e.type == Type::MouseUp && e.button == ts2::platform::MouseButton::Left) {
        grab_.reset();
    } else if (e.type == Type::MouseMotion && grab_) {
        const int toX = x - (*grab_)[0], toY = y - (*grab_)[1];
        if (toX != screen_->x(root_) || toY != screen_->y(root_)) {
            screen_->move(root_, toX, toY);
            moved_ = true;
        }
    }
}

int PictureWindow::side() const {
    return isOpen() && picture_ >= 0 ? screen_->width(picture_) : 0;
}

} // namespace app
