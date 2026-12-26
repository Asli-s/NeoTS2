#pragma once

#include "ui/screen.hpp"

#include <cstdint>
#include <optional>

namespace app {

void showZodiacWheel(ts2::ui::Screen& screen, int page, std::int16_t sign);

std::optional<std::int16_t> zodiacWheelSign(std::uint32_t id);

} // namespace app
