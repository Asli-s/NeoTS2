#include "colour_wheel.hpp"

#include "formats/oklab.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace app::wheel {

namespace {

constexpr float kTurn = 2 * std::numbers::pi_v<float>;
constexpr float kRadius = 0.978f;
constexpr std::uint32_t kMostSide = 4096;

struct Ink {
    std::array<float, 3> colour{};
    float alpha = 0;
};

constexpr std::array<float, 3> kDark{5, 6, 113}, kRimBlue{20, 30, 130}, kPale{206, 214, 250}, kWhite{255, 255, 255};

std::uint32_t kept(std::uint32_t pixels) {
    return std::clamp(pixels, 1u, kMostSide);
}

float halfOf(std::uint32_t side) {
    return static_cast<float>(kept(side)) / 2;
}

std::uint8_t byteOf(float v) {
    return static_cast<std::uint8_t>(std::clamp(v, 0.0f, 255.0f) + 0.5f);
}

float inside(float outside) {
    return std::clamp(0.5f - outside, 0.0f, 1.0f);
}

float ring(float from, float outer, float inner) {
    return inside(from - outer) - inside(from - inner);
}

Ink over(const Ink& below, const std::array<float, 3>& colour, float alpha) {
    Ink out;
    out.alpha = alpha + below.alpha * (1 - alpha);
    if (out.alpha > 0) {
        for (std::size_t i = 0; i < 3; ++i) {
            out.colour[i] = (colour[i] * alpha + below.colour[i] * below.alpha * (1 - alpha)) / out.alpha;
        }
    }
    return out;
}

template <class InkAt>
ts2::tga::Pixels draw(std::uint32_t width, std::uint32_t height, InkAt inkAt) {
    ts2::tga::Pixels out;
    out.width = kept(width);
    out.height = kept(height);
    out.rgba.reserve(static_cast<std::size_t>(out.width) * out.height * 4);
    const float midX = static_cast<float>(out.width) / 2, midY = static_cast<float>(out.height) / 2;
    for (std::uint32_t y = 0; y < out.height; ++y) {
        for (std::uint32_t x = 0; x < out.width; ++x) {
            const Ink ink = inkAt(static_cast<float>(x) + 0.5f - midX, static_cast<float>(y) + 0.5f - midY);
            for (const float part : ink.colour) {
                out.rgba.push_back(byteOf(part));
            }
            out.rgba.push_back(byteOf(ink.alpha * 255));
        }
    }
    return out;
}

float outsideBar(float x, float y, std::uint32_t width, std::uint32_t height) {
    const float round = halfOf(height), straight = std::max(0.0f, halfOf(width) - round);
    return std::hypot(x - std::clamp(x, -straight, straight), y) - round;
}

Ink shineAt(float gloss, float mirror, float down, float off) {
    constexpr std::array<float, 3> kShade{20, 24, 40};
    const float width = 0.55f - 0.3f * gloss, spot = 0.9f * gloss * std::exp(-off * off / (width * width));
    const float up = (down + 0.45f) / 0.33f;
    const float bright = down < 0.05f ? 0.9f * std::exp(-up * up) : 0.75f * std::max(0.0f, (down - 0.35f) / 0.65f);
    const float horizon = 0.8f * std::max(0.0f, 1 - std::abs(down - 0.12f) / 0.42f), edge = 0.35f * std::max(0.0f, (-down - 0.72f) / 0.28f);
    const float dark = std::max(mirror * (horizon + edge), 0.12f * (1 - mirror) * std::max(down, 0.0f));
    return over(over(Ink{kShade, dark}, kWhite, mirror * bright), kWhite, spot);
}

template <typename LightOf>
ts2::tga::Pixels litBar(std::uint32_t width, std::uint32_t height, LightOf lightOf) {
    return draw(width, height, [&](float x, float y) {
        Ink ink = lightOf(0.5f + x / halfOf(width) / 2, y / halfOf(height));
        ink.alpha *= inside(outsideBar(x, y, width, height) + halfOf(height) / 12.5f);
        return ink;
    });
}

int digitOf(char c) {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

} // namespace

Hsv toHsv(const Rgb& colour, const Hsv& last) {
    const float r = colour[0], g = colour[1], b = colour[2];
    const float most = std::max({r, g, b}), spread = most - std::min({r, g, b});
    Hsv out{last.hue, last.saturation, most / 255};
    if (most > 0) {
        out.saturation = spread / most;
    }
    if (spread > 0) {
        const float sixth = most == r ? (g - b) / spread : most == g ? 2 + (b - r) / spread : 4 + (r - g) / spread;
        out.hue = sixth < 0 ? sixth / 6 + 1 : sixth / 6;
    }
    return out;
}

Rgb toRgb(const Hsv& colour) {
    const float sixths = (colour.hue - std::floor(colour.hue)) * 6;
    constexpr std::array<float, 3> kShift{0, 4, 2};
    Rgb out{};
    for (std::size_t i = 0; i < 3; ++i) {
        const float part = std::clamp(std::abs(std::fmod(sixths + kShift[i], 6.0f) - 3) - 1, 0.0f, 1.0f);
        out[i] = byteOf(255 * colour.value * (1 - colour.saturation * (1 - part)));
    }
    return out;
}

float lightOf(const Rgb& colour) {
    const auto linear = [&](std::size_t i) { return ts2::oklab::linearFromSrgb(static_cast<float>(colour[i]) / 255); };
    return std::clamp(ts2::oklab::fromLinear(linear(0), linear(1), linear(2))[0], 0.0f, 1.0f);
}

Hsv ofLight(float hue, float saturation, float light) {
    const auto at = [&](float along) { return Hsv{hue, saturation * std::min(1.0f, 2 - 2 * along), std::min(1.0f, 2 * along)}; };
    constexpr int kHalvings = 12;
    float low = 0, high = 1;
    for (int i = 0; i < kHalvings; ++i) {
        const float middle = (low + high) / 2;
        (lightOf(toRgb(at(middle))) < light ? low : high) = middle;
    }
    return at(high);
}

float lightAlong(float own, float picked, float now) {
    if (own <= picked) {
        return picked > 0 ? now * own / picked : now;
    }
    return now + (1 - now) * (own - picked) / (1 - picked);
}

std::string toHex(const Rgb& colour) {
    constexpr std::string_view kDigits = "0123456789ABCDEF";
    std::string out = "#";
    for (const std::uint8_t part : colour) {
        out += kDigits[part >> 4];
        out += kDigits[part & 15];
    }
    return out;
}

std::optional<Rgb> fromHex(std::string_view text) {
    if (text.starts_with('#')) {
        text.remove_prefix(1);
    }
    if ((text.size() != 3 && text.size() != 6) || std::ranges::any_of(text, [](char c) { return digitOf(c) < 0; })) {
        return std::nullopt;
    }
    const std::size_t each = text.size() / 3;
    Rgb out{};
    for (std::size_t i = 0; i < 3; ++i) {
        out[i] = static_cast<std::uint8_t>(digitOf(text[i * each]) * 16 + digitOf(text[i * each + each - 1]));
    }
    return out;
}

std::string hexOnly(std::string_view typed) {
    std::string out;
    for (const char c : typed) {
        if (c == '#' || digitOf(c) >= 0) {
            out += c >= 'a' ? static_cast<char>(c - 'a' + 'A') : c;
        }
    }
    return out;
}

Place placeOf(const Hsv& colour) {
    const float from = colour.saturation * kRadius;
    return {std::cos(colour.hue * kTurn) * from, std::sin(colour.hue * kTurn) * from};
}

bool onWheel(const Place& at) {
    return std::hypot(at.x, at.y) <= 1;
}

Hsv pickOnWheel(const Hsv& from, const Place& at) {
    Hsv out = from;
    out.saturation = std::min(1.0f, std::hypot(at.x, at.y) / kRadius);
    if (out.saturation > 0) {
        const float hue = std::atan2(at.y, at.x) / kTurn;
        out.hue = hue < 0 ? hue + 1 : hue;
    }
    return out;
}

float handleCentre(float value, float width, float handle) {
    return handle / 2 + (1 - value) * std::max(0.0f, width - handle);
}

float valueAt(float across, float width, float handle) {
    return 1 - std::clamp((across - handle / 2) / std::max(1.0f, width - handle), 0.0f, 1.0f);
}

ts2::tga::Pixels wheelDisc(std::uint32_t side) {
    const float half = halfOf(side);
    return draw(side, side, [&](float x, float y) {
        const Rgb at = toRgb(pickOnWheel({0, 0, 1}, {x / half, y / half}));
        return Ink{{static_cast<float>(at[0]), static_cast<float>(at[1]), static_cast<float>(at[2])}, inside(std::hypot(x, y) - half * kRadius)};
    });
}

ts2::tga::Pixels wheelRim(std::uint32_t side) {
    const float half = halfOf(side);
    return draw(side, side, [&](float x, float y) { return Ink{kRimBlue, ring(std::hypot(x, y), half * 0.986f, half * 0.959f)}; });
}

ts2::tga::Pixels wheelMarker(std::uint32_t side) {
    const float half = halfOf(side);
    return draw(side, side, [&](float x, float y) {
        const float from = std::hypot(x, y);
        return over({kRimBlue, ring(from, half * 0.97f, half * 0.72f)}, kWhite, ring(from, half * 0.78f, half * 0.39f));
    });
}

ts2::tga::Pixels handleRings(std::uint32_t side) {
    const float unit = halfOf(side) / 14;
    return draw(side, side, [&](float x, float y) {
        const float from = std::hypot(x, y);
        return over({kDark, ring(from, 14 * unit, 8.5f * unit)}, kPale, ring(from, 12 * unit, 9.5f * unit));
    });
}

ts2::tga::Pixels handleFill(std::uint32_t side) {
    const float unit = halfOf(side) / 14;
    return draw(side, side, [&](float x, float y) { return Ink{kWhite, inside(std::hypot(x, y) - 9 * unit)}; });
}

ts2::tga::Pixels barRamp(std::uint32_t width, std::uint32_t height) {
    return draw(width, height, [&](float x, float y) {
        const float shade = 255 * (0.5f - x / halfOf(width) / 2);
        return Ink{{shade, shade, shade}, inside(outsideBar(x, y, width, height) + halfOf(height) / 12.5f)};
    });
}

ts2::tga::Pixels barRim(std::uint32_t width, std::uint32_t height) {
    const float line = halfOf(height) / 6;
    return draw(width, height, [&](float x, float y) { return Ink{kDark, ring(outsideBar(x, y, width, height), 0, -line)}; });
}

ts2::tga::Pixels barFill(std::uint32_t width, std::uint32_t height) {
    return draw(width, height, [&](float x, float y) { return Ink{kWhite, inside(outsideBar(x, y, width, height) + halfOf(height) / 12.5f)}; });
}

ts2::tga::Pixels barGloss(std::uint32_t width, std::uint32_t height) {
    return litBar(width, height, [](float along, float down) { return shineAt(along, 0, down, down + 0.35f); });
}

ts2::tga::Pixels barMirror(std::uint32_t width, std::uint32_t height) {
    return litBar(width, height, [](float along, float down) { return shineAt(0, along, down, down + 0.35f); });
}

ts2::tga::Pixels handleShine(std::uint32_t side, float gloss, float mirror) {
    const float radius = 9 * halfOf(side) / 14;
    return draw(side, side, [&](float x, float y) {
        Ink ink = shineAt(gloss, mirror, y / radius, std::hypot(x / radius + 0.3f, y / radius + 0.35f));
        ink.alpha *= inside(std::hypot(x, y) - radius);
        return ink;
    });
}

ts2::tga::Pixels padlock(std::uint32_t width, std::uint32_t height, bool open) {
    constexpr std::array<float, 3> kUsual{174, 189, 255}, kPressed{120, 255, 90}, kUnder{210, 218, 255};
    constexpr float kLines = 26;
    const float unit = static_cast<float>(kept(height)) / kLines, wide = static_cast<float>(kept(width));
    const float rise = open ? 1.2f : 0.0f;
    return draw(kept(width) * 4, height, [&](float x, float y) {
        const int state = std::clamp(static_cast<int>((x + 2 * wide) / wide), 0, 3);
        const float u = (x + 2 * wide - (static_cast<float>(state) + 0.5f) * wide) / unit, v = y / unit;
        const auto cover = [&](float outside) { return inside(outside * unit); };
        const float across = std::abs(u) - 6.5f, down = std::abs(v - 6.5f) - 3.5f;
        const float body = std::hypot(std::max(across, 0.0f), std::max(down, 0.0f)) + std::min(std::max(across, down), 0.0f) - 2;
        const float top = -4.6f - rise, end = open && u > 0 ? top + 1 : 1.0f;
        const float bow = v < top ? std::abs(std::hypot(u, v - top) - 4.7f) : std::hypot(std::abs(u) - 4.7f, std::max(v - end, 0.0f));
        const float hole = std::min(std::hypot(u, v - 5.5f) - 1.5f, std::max(std::abs(u) - 0.7f, std::abs(v - 7.5f) - 1.7f));
        if (state == 0) {
            return over(over(Ink{}, kDark, 0.6f * cover(std::abs(bow - 1.9f) - 0.4f) * (1 - cover(body))), kDark, 0.6f * cover(std::abs(body) - 0.4f));
        }
        const auto& fill = state == 1 ? kUsual : state == 2 ? kPressed : kUnder;
        Ink ink = over(over(Ink{}, kDark, cover(bow - 2.4f)), fill, cover(bow - 0.9f));
        ink = over(over(ink, kDark, cover(body - 0.6f)), fill, cover(body + 1));
        return over(ink, kDark, cover(hole));
    });
}

} // namespace app::wheel
