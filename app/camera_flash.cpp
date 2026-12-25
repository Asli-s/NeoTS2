#include "camera_flash.hpp"

#include <format>
#include <iterator>

namespace app {
namespace {

// The flash's opacity every kStepMs, 1 all white.
constexpr float kWhite[] = {1.0f, 0.94f, 0.81f, 0.66f, 0.51f, 0.36f, 0.23f, 0.19f, 0.15f, 0.11f, 0.07f, 0.04f, 0.0f};
constexpr float kStepMs = 60;

} // namespace

int addFlash(ts2::ui::Screen& screen, int width, int height) {
    ts2::ui::Window white;
    white.attributes = {{"iid", "IGZWinGen"}, {"area", std::format("(0,0,{},{})", width, height)}, {"winflag_visible", "yes"}, {"paint", "yes"}};
    const int flash = screen.addWindows({white}, 0, 0);
    screen.setImage(flash, ts2::tga::Pixels{1, 1, {255, 255, 255, 255}});
    screen.setPassive(flash);
    return flash;
}

bool stepFlash(ts2::ui::Screen& screen, int flash, std::chrono::steady_clock::time_point start) {
    const float at = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count() / kStepMs;
    if (at >= static_cast<float>(std::size(kWhite) - 1)) {
        screen.remove(flash);
        return false;
    }
    const auto i = static_cast<std::size_t>(at);
    screen.setOpacity(flash, kWhite[i] + (kWhite[i + 1] - kWhite[i]) * (at - static_cast<float>(i)));
    return true;
}

} // namespace app
