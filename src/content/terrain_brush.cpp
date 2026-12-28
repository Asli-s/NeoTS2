#include "content/terrain_brush.hpp"

#include "content/install.hpp"
#include "content/resource_index.hpp"
#include "formats/resource_types.hpp"
#include "formats/tga.hpp"
#include "paths/any_case.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>

namespace ts2::content {

std::optional<BrushImage> BrushImage::fromTga(std::span<const std::uint8_t> data) {
    // The shipped profiles are 32 pixels square. Anything far larger is not a brush.
    constexpr std::uint32_t kMaxSide = 256;
    const auto decoded = tga::decode(data, kMaxSide);
    if (!decoded || decoded->width == 0 || decoded->height == 0) {
        return std::nullopt;
    }
    BrushImage image;
    image.width = static_cast<int>(decoded->width);
    image.height = static_cast<int>(decoded->height);
    image.pixels.resize(static_cast<std::size_t>(image.width) * static_cast<std::size_t>(image.height));
    for (std::size_t i = 0; i < image.pixels.size(); ++i) {
        image.pixels[i] = decoded->rgba[i * 4];
    }
    return image;
}

std::optional<BrushImage> loadBrushProfile(const std::vector<Product>& products, std::uint32_t instance) {
    constexpr std::uint32_t kProfileGroup = 0x4B72DA28;
    std::vector<std::filesystem::path> packages;
    for (const auto& objects : objectLoadOrder(products)) {
        auto terrain = paths::anyCase(objects.parent_path().parent_path() / "Terrain" / "terrain.package");
        if (std::find(packages.begin(), packages.end(), terrain) == packages.end()) {
            packages.push_back(std::move(terrain));
        }
    }
    for (auto it = packages.rbegin(); it != packages.rend(); ++it) {
        std::error_code error;
        if (!std::filesystem::exists(*it, error)) {
            continue;
        }
        ResourceIndex index;
        index.addPackage(*it);
        if (const auto* r = index.find({types::kImage, kProfileGroup, instance, 0})) {
            if (auto image = BrushImage::fromTga(index.read(*r))) {
                return image;
            }
        }
    }
    return std::nullopt;
}

void stampBrush(const BrushImage& image, float radius, std::int32_t cx, std::int32_t cy, const BrushWindow& window,
                const std::function<void(std::int32_t, std::int32_t, std::uint8_t)>& cell) {
    if (image.width <= 0 || image.height <= 0 || !(radius > 0)) {
        return;
    }
    const auto w = static_cast<float>(image.width), h = static_cast<float>(image.height);
    // Image pixels to a corner, and the image's middle, both kept in single precision as the game keeps
    // them. A pixel is the sum truncated toward zero, so a little under 0 still counts as 0.
    const auto step = static_cast<float>(1.0 / (static_cast<double>(radius) / static_cast<double>(w)));
    const float halfW = w * 0.5f, halfH = h * 0.5f;
    // The square's rows and each row's corners, cut to the window. A row runs one corner past the
    // square's right side.
    const auto low = [](double v) { return static_cast<std::int32_t>(std::trunc(v)); };
    const std::int32_t y0 = std::max(low(static_cast<double>(cy) - radius), window.minY);
    const std::int32_t y1 = std::min(low(static_cast<double>(cy) + radius), window.maxY);
    const std::int32_t x0 = std::max(low(static_cast<double>(cx) - radius), window.minX);
    const std::int32_t x1 = std::min(low(static_cast<double>(cx) + radius) + 1, window.maxX);
    for (std::int32_t y = y0; y <= y1; ++y) {
        const auto v = static_cast<float>(static_cast<double>(y - cy) * step);
        const auto py = static_cast<std::int64_t>(std::trunc(v + halfH));
        // The column is worked out once per row and then summed along it.
        auto u = static_cast<float>(static_cast<double>(x0 - cx) * step + halfW);
        for (std::int32_t x = x0; x <= x1; ++x, u += step) {
            const auto px = static_cast<std::int64_t>(std::trunc(u));
            if (px >= 0 && px < image.width && py >= 0 && py < image.height) {
                cell(x, y, image.pixels[static_cast<std::size_t>(py * image.width + px)]);
            }
        }
    }
}

std::optional<float> raisedHeight(float h, std::uint8_t pixel, float strength, float step) {
    if (pixel == 0) {
        return std::nullopt;
    }
    const auto target = static_cast<float>(std::ceil((static_cast<double>(h) + pixel * static_cast<double>(strength)) / step) * step);
    return target != h ? std::optional(target) : std::nullopt;
}

std::optional<float> loweredHeight(float h, std::uint8_t pixel, float strength, float step) {
    if (pixel == 0) {
        return std::nullopt;
    }
    const auto target = static_cast<float>(std::floor((static_cast<double>(h) - pixel * static_cast<double>(strength)) / step) * step);
    return target != h ? std::optional(target) : std::nullopt;
}

std::optional<float> smoothedHeight(std::int32_t x, std::int32_t y, float radius, float step,
                                    const std::function<float(std::int32_t, std::int32_t)>& around) {
    constexpr double kSmoothFactor = 0.2;
    const std::int32_t reach = radius > 2.0f ? 3 : 1;
    double sum = 0;
    for (std::int32_t dy = -reach; dy <= reach; ++dy) {
        for (std::int32_t dx = -reach; dx <= reach; ++dx) {
            sum += around(x + dx, y + dy);
        }
    }
    const double side = 2.0 * reach + 1.0;
    const float h = around(x, y);
    const double average = sum / (side * side);
    const auto target = static_cast<float>(std::nearbyint((h + (average - h) * kSmoothFactor) / step) * step);
    // The new height counts only when it is more than 31 single-precision steps from the old, the
    // floats compared as ordered integers.
    const auto ordered = [](float f) {
        const auto bits = std::bit_cast<std::int32_t>(f);
        return bits >= 0 ? static_cast<std::int64_t>(bits) : static_cast<std::int64_t>(INT32_MIN) - bits;
    };
    return std::llabs(ordered(target) - ordered(h)) >> 5 != 0 ? std::optional(target) : std::nullopt;
}

} // namespace ts2::content
