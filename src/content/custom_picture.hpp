#pragma once

#include "formats/tga.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <vector>

namespace ts2::content {

// How a picture of the player's goes on a canvas. Fill stretches it over all of it. Crop cuts off what
// sticks out, after a picture larger both ways is made just small enough to cover the canvas. Fit shows it
// whole, made smaller when it is larger than the canvas.
enum class PictureFormat : std::uint8_t { Fill, Crop, Fit };

// x, y, width and height.
struct PicturePlace {
    std::array<std::uint32_t, 4> from{}, to{};
};
[[nodiscard]] PicturePlace placePicture(std::uint32_t width, std::uint32_t height, std::uint32_t canvasWidth, std::uint32_t canvasHeight, PictureFormat format);

// The nearest pixel shows and keeps its alpha, as in the original. `background` is 0xAARRGGBB.
[[nodiscard]] tga::Pixels pictureOnCanvas(const tga::Pixels& picture, std::uint32_t width, std::uint32_t height, PictureFormat format, std::uint32_t background);

[[nodiscard]] std::vector<std::filesystem::path> pictureFiles(const std::filesystem::path& folder);

struct PictureLimits {
    std::uint64_t bytes = 0;
    std::uint32_t width = 0, height = 0;
};
struct PictureFile {
    bool tooLarge = false;
    tga::Pixels picture;  // empty when it is too large or can't be read
};
// `likeGame` as in image::decode.
[[nodiscard]] PictureFile readPictureFile(const std::filesystem::path& file, const PictureLimits& limits, bool likeGame = true);

} // namespace ts2::content
