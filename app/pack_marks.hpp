#pragma once

#include "ui/screen.hpp"

#include <cstdint>

namespace app {

constexpr std::uint32_t kNoPackMark = 0xFFFF;

inline void showPackLogo(ts2::ui::Screen& screen, int item, std::uint32_t product) {
    constexpr std::uint32_t kLogo = 0x102, kImages = 0x499DB772, kLogos = 0xABBB0000, kBaseGame = 1;
    if (const int logo = screen.find(item, kLogo); logo >= 0) {
        screen.setVisible(logo, product > kBaseGame && product != kNoPackMark && screen.setImage(logo, kImages, kLogos + product - 1));
    }
}

inline void showPackMarks(ts2::ui::Screen& screen, int item, std::uint32_t product) {
    constexpr std::uint32_t kStar = 0x100;
    if (const int star = screen.find(item, kStar); star >= 0) {
        screen.setVisible(star, product == 0);
    }
    showPackLogo(screen, item, product);
}

} // namespace app
