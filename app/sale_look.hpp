#pragma once

#include "sim/shop_prices.hpp"

#include <array>
#include <cstdint>
#include <optional>

namespace app {

// Draw styles, as object data 0x47 holds them. Buy and Build mode set the last three, scripts don't.
constexpr std::int16_t kGhostStyle = 3, kFadingStyle = 4;
constexpr std::int16_t kForSaleStyle = 10, kSoldOutStyle = 11, kNotForSaleStyle = 12;

// `flags` is object data 0x6A. A sold out object shows in all of Buy and Build mode, the others only
// while the business's build tools page (`shop`) is open.
constexpr std::int16_t saleStyle(std::int16_t style, std::int16_t flags, bool buyOrBuild, bool shop) {
    if (!buyOrBuild || style == kFadingStyle) {
        return style;
    }
    if ((flags & ts2::sim::shop::kOutOfStock) != 0) {
        return kSoldOutStyle;
    }
    if (!shop) {
        return style;
    }
    if (flags == 0) {
        return kNotForSaleStyle;
    }
    return (flags & ts2::sim::shop::kForSale) != 0 ? kForSaleStyle : style;
}

struct SaleLook {
    std::array<float, 4> color{1, 1, 1, 1};
    bool whiteAmbient = false;
    bool adds = false;   // added to what is behind
    bool solid = false;  // the materials keep their own blending
};

// Rugs have their own looks, as theirs lies over the rug on the floor.
constexpr std::optional<SaleLook> saleLook(std::int16_t style, bool rug) {
    switch (style) {
    case kForSaleStyle: return SaleLook{{1, 1, 0, 1}, true, rug, !rug};
    case kSoldOutStyle: return SaleLook{{1, 1, 0, rug ? 0.55f : 0.3f}, true, false, false};
    case kNotForSaleStyle: return rug ? SaleLook{{1, 1, 1, 1}, true, false, true} : SaleLook{{0.3f, 0.3f, 0.3f, 1}, false, false, true};
    default: return std::nullopt;
    }
}

} // namespace app
