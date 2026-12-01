#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace ts2::content {

struct Product;

// A terrain sculpt brush's profile: an 8-bit grey image, rows from the top.
struct BrushImage {
    int width = 0, height = 0;
    std::vector<std::uint8_t> pixels;
    // From the profile's Targa data. Empty for anything else or a profile larger than 256 pixels a side.
    static std::optional<BrushImage> fromTga(std::span<const std::uint8_t> data);
};
// A brush profile by its IMG instance, from the products' Res/Terrain/terrain.package (group
// 0x4B72DA28), the latest product's first. Empty when no product has it.
std::optional<BrushImage> loadBrushProfile(const std::vector<Product>& products, std::uint32_t instance);

// The corners a dab of the brush covers, in the terrain grid's x and y, as the game lays the image over
// them: a square `radius` corners from the corner `cx`, `cy` on each side, cut to the window from `min`
// to `max` (both included), each corner getting the image pixel under it. `cell` is called row by row.
// The pixels are picked the game's way, single-precision sums along each row included, which decide
// the pixel for some corners.
struct BrushWindow {
    std::int32_t minX = 0, minY = 0, maxX = 0, maxY = 0;
};
void stampBrush(const BrushImage& image, float radius, std::int32_t cx, std::int32_t cy, const BrushWindow& window,
                const std::function<void(std::int32_t x, std::int32_t y, std::uint8_t pixel)>& cell);

// The game's height brushes, the heights in the world's units snapped to terrain steps of `step`.
// Raise and lower move a corner under a pixel above 0 up or down by the pixel times `strength`,
// rounded up or down to a step. None when the corner keeps its height.
std::optional<float> raisedHeight(float h, std::uint8_t pixel, float strength, float step);
std::optional<float> loweredHeight(float h, std::uint8_t pixel, float strength, float step);
// Smooth moves a corner a fifth of the way to the average of the 7 x 7 corners round it (3 x 3 for a
// brush of radius 2 or less), rounded to a step, a half to the even step. None when the change is too
// small to count. `around` gives any corner's height.
std::optional<float> smoothedHeight(std::int32_t x, std::int32_t y, float radius, float step,
                                    const std::function<float(std::int32_t, std::int32_t)>& around);

} // namespace ts2::content
