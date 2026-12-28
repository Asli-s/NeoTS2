#pragma once

#include "formats/tga.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace app::wheel {

using Rgb = std::array<std::uint8_t, 3>;

struct Hsv {
    float hue = 0;  // 0 to 1, red at 0
    float saturation = 0, value = 0;
};

Hsv toHsv(const Rgb& colour, const Hsv& last = {});
Rgb toRgb(const Hsv& colour);

float lightOf(const Rgb& colour);
Hsv ofLight(float hue, float saturation, float light);
float lightAlong(float own, float picked, float now);

std::string toHex(const Rgb& colour);
std::optional<Rgb> fromHex(std::string_view text);
std::string hexOnly(std::string_view typed);

// An offset from the middle, where 1 is half the picture's side.
struct Place {
    float x = 0, y = 0;
};
Place placeOf(const Hsv& colour);
bool onWheel(const Place& at);
Hsv pickOnWheel(const Hsv& from, const Place& at);

float handleCentre(float value, float width, float handle);
float valueAt(float across, float width, float handle);

ts2::tga::Pixels wheelDisc(std::uint32_t side);
ts2::tga::Pixels wheelRim(std::uint32_t side);
ts2::tga::Pixels wheelMarker(std::uint32_t side);
ts2::tga::Pixels handleRings(std::uint32_t side);
ts2::tga::Pixels handleFill(std::uint32_t side);
ts2::tga::Pixels barRamp(std::uint32_t width, std::uint32_t height);
ts2::tga::Pixels barRim(std::uint32_t width, std::uint32_t height);
ts2::tga::Pixels barFill(std::uint32_t width, std::uint32_t height);
ts2::tga::Pixels barGloss(std::uint32_t width, std::uint32_t height);
ts2::tga::Pixels barMirror(std::uint32_t width, std::uint32_t height);
ts2::tga::Pixels handleShine(std::uint32_t side, float gloss, float mirror);
ts2::tga::Pixels padlock(std::uint32_t width, std::uint32_t height, bool open);

} // namespace app::wheel
