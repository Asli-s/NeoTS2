#include "zodiac_wheel.hpp"

#include <string>

namespace app {

namespace {

constexpr std::uint32_t kSignButton = 0xACDC0000, kSignPicture = 0x4CDC0000, kSignName = 0x2BE35D53;
constexpr std::uint32_t kSignTexts = 0x7F549C7F, kSignNames = 0x8A;
constexpr std::uint32_t kSignCount = 12;

} // namespace

void showZodiacWheel(ts2::ui::Screen& screen, int page, std::int16_t sign) {
    const auto shown = static_cast<std::uint32_t>(sign);
    for (std::uint32_t i = 1; i <= kSignCount; ++i) {
        screen.setChecked(screen.find(page, kSignButton + i), i == shown);
        screen.setVisible(screen.find(page, kSignPicture + i), i == shown);
    }
    const bool known = shown >= 1 && shown <= kSignCount;
    screen.setText(screen.find(page, kSignName), known ? screen.data().text(kSignTexts, kSignNames << 16 | shown) : std::string());
}

std::optional<std::int16_t> zodiacWheelSign(std::uint32_t id) {
    return id > kSignButton && id <= kSignButton + kSignCount ? std::optional(static_cast<std::int16_t>(id - kSignButton)) : std::nullopt;
}

} // namespace app
