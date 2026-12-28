#include "create_sim_options.hpp"

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kMenuScript = 0xCB980F00;
constexpr std::uint32_t kAnchor = 0x2D051E30, kMarker = 0xAAAA, kQuit = 0xA220, kButtons = 0xA200;

} // namespace

void CreateSimOptions::load(int root, int puck) {
    remove();
    const int anchor = screen_.find(root, kAnchor);
    window_ = anchor >= 0 ? screen_.load(kScripts, kMenuScript, 0, 0, root) : -1;
    if (window_ < 0) {
        return;
    }
    if (const int marker = screen_.find(window_, kMarker); marker >= 0) {
        const auto from = screen_.position(marker), to = screen_.position(anchor);
        screen_.move(window_, screen_.x(window_) + to[0] - from[0],
                     screen_.y(window_) + to[1] + screen_.height(anchor) - from[1] - screen_.height(marker));
    }
    // The script's area stops short of the buttons, which all take the mouse in the game.
    if (const int buttons = screen_.find(window_, kButtons); buttons >= 0) {
        screen_.resize(window_, screen_.x(buttons) + screen_.width(buttons), screen_.height(window_));
    }
    screen_.placeUnder(window_, puck);
    screen_.setVisible(window_, false);
    menu_.setMenu(window_);
    // Create a Sim shows the Game Options panel's greyed House-Specific frame, like a neighborhood.
    game_.load(GameOptionsPanel::Place::Neighborhood);
    graphics_.load(GraphicsOptionsPanel::Place::CreateSim);
    audio_.load();
    camera_.load();
    tips_.load();
    credits_.load();
}

void CreateSimOptions::remove() {
    if (window_ < 0) {
        return;
    }
    game_.remove();
    graphics_.remove();
    audio_.remove();
    camera_.remove();
    tips_.remove();
    credits_.remove();
    menu_.setMenu(-1);
    screen_.remove(window_);
    window_ = -1;
}

void CreateSimOptions::toggle() {
    if (window_ < 0) {
        return;
    }
    if (screen_.visible(window_)) {
        hide();
    } else {
        screen_.setVisible(window_, true);
    }
}

void CreateSimOptions::hide() {
    if (window_ < 0) {
        return;
    }
    menu_.close();
    screen_.setVisible(window_, false);
}

CreateSimOptions::Result CreateSimOptions::clicked(int window, bool& handled) {
    handled = true;
    if (window_ < 0) {
        handled = false;
        return Result::None;
    }
    if (menu_.backClicked(window)) {
        return Result::None;
    }
    if (graphics_.clicked(window)) {
        return graphics_.takeChanged() ? Result::GraphicsChanged : Result::None;
    }
    if (audio_.clicked(window)) {
        return audio_.takeChanged() ? Result::AudioChanged : Result::None;
    }
    if (credits_.clicked(window) || tips_.clicked(window)) {
        return Result::None;
    }
    if (camera_.clicked(window)) {
        return camera_.takeChanged() ? Result::CameraChanged : Result::None;
    }
    if (game_.clicked(window)) {
        return game_.takeChanged() ? Result::GameChanged : Result::None;
    }
    if (window == screen_.find(window_, kQuit)) {
        return Result::Quit;
    }
    handled = false;
    return Result::None;
}

bool CreateSimOptions::mouseEvent(const ts2::platform::Event& e, int x, int y) {
    using Type = ts2::platform::Event::Type;
    if (window_ < 0) {
        return false;
    }
    if (credits_.mouseEvent(e, x, y, ts2::platform::ticksNs() / 1'000'000)) {
        return true;
    }
    if (e.type == Type::MouseMotion) {
        const bool held = graphics_.holdsMouse() || audio_.holdsMouse();
        graphics_.mouseMove(x, y);
        audio_.mouseMove(x, y);
        return held;
    }
    if (e.type == Type::MouseUp && audio_.holdsMouse()) {
        audio_.mouseUp(x, y);
        return true;
    }
    if (e.type == Type::MouseUp && graphics_.holdsMouse()) {
        graphics_.mouseUp(x, y);
        return true;
    }
    if (e.type == Type::MouseDown && e.button == ts2::platform::MouseButton::Left) {
        return audio_.mouseDown(x, y) || graphics_.mouseDown(x, y);
    }
    if (e.type == Type::MouseWheel && e.wheel != 0) {
        const int way = e.wheel < 0 ? -1 : 1;
        return graphics_.wheel(x, y, way) || audio_.wheel(x, y, way);
    }
    return false;
}

CreateSimOptions::Result CreateSimOptions::tick(std::uint64_t ms) {
    graphics_.tick(ms);
    audio_.tick(ms);
    credits_.tick(ms);
    return graphics_.takeChanged() ? Result::GraphicsChanged : Result::None;
}

void CreateSimOptions::fit(int width, int height, int uiWidth, int uiHeight) {
    if (const std::array<int, 4> size{width, height, uiWidth, uiHeight}; size != size_) {
        size_ = size;
    } else {
        return;
    }
    graphics_.setWindowSize(width, height);
    graphics_.centreBox();
}

} // namespace app
