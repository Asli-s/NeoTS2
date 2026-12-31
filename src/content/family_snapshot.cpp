#include "content/family_snapshot.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

namespace ts2::content {

namespace {

constexpr std::size_t kChannels = 4;

bool whole(const tga::Pixels& picture) {
    return picture.width != 0 && picture.height != 0 && picture.rgba.size() == std::size_t{picture.width} * picture.height * kChannels;
}

struct Between {
    std::size_t first = 0, second = 0;
    float share = 0;
};

Between between(std::uint32_t at, std::uint32_t shown, std::uint32_t size) {
    const float place = (static_cast<float>(at) + 0.5f) * static_cast<float>(size) / static_cast<float>(shown) - 0.5f;
    const float inside = std::clamp(place, 0.0f, static_cast<float>(size - 1));
    const auto first = static_cast<std::size_t>(inside);
    return {first, std::min<std::size_t>(first + 1, size - 1), inside - static_cast<float>(first)};
}

std::array<float, kChannels> smoothPixel(const tga::Pixels& picture, const Between& x, const Between& y) {
    const auto channel = [&](std::size_t column, std::size_t row, std::size_t c) {
        return static_cast<float>(picture.rgba[(row * picture.width + column) * kChannels + c]);
    };
    std::array<float, kChannels> out{};
    for (std::size_t c = 0; c < kChannels; ++c) {
        const float upper = std::lerp(channel(x.first, y.first, c), channel(x.second, y.first, c), x.share);
        const float lower = std::lerp(channel(x.first, y.second, c), channel(x.second, y.second, c), x.share);
        out[c] = std::lerp(upper, lower, y.share);
    }
    return out;
}

void drawOver(tga::Pixels& canvas, const tga::Pixels& picture, std::uint32_t left, std::uint32_t width) {
    for (std::uint32_t y = 0; y < canvas.height; ++y) {
        const Between row = between(y, canvas.height, picture.height);
        for (std::uint32_t x = 0; x < width; ++x) {
            const auto over = smoothPixel(picture, between(x, width, picture.width), row);
            const float seenThrough = 1.0f - over[3] / 255.0f;
            const std::size_t to = (std::size_t{y} * canvas.width + left + x) * kChannels;
            for (std::size_t c = 0; c < 3; ++c) {
                const float mixed = over[c] + static_cast<float>(canvas.rgba[to + c]) * seenThrough;
                canvas.rgba[to + c] = static_cast<std::uint8_t>(std::lround(std::min(mixed, 255.0f)));
            }
        }
    }
}

} // namespace

std::optional<tga::Pixels> familySnapshot(const tga::Pixels& background, const tga::Pixels* family, std::uint32_t height) {
    constexpr std::uint32_t kMostHeight = 4096;
    if (!whole(background) || (family != nullptr && !whole(*family)) || height == 0 || height > kMostHeight) {
        return std::nullopt;
    }
    const std::uint32_t width = height * 4 / 3;
    tga::Pixels canvas{width, height, std::vector<std::uint8_t>(std::size_t{width} * height * kChannels, 255)};
    tga::Pixels opaque = background;
    for (std::size_t alpha = 3; alpha < opaque.rgba.size(); alpha += kChannels) {
        opaque.rgba[alpha] = 255;
    }
    drawOver(canvas, opaque, 0, width);
    if (family != nullptr) {
        drawOver(canvas, *family, (width - height) / 2, height);
    }
    return canvas;
}

} // namespace ts2::content
