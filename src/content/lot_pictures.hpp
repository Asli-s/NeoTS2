#pragma once

#include "formats/tga.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ts2::content {

// A picture made on a lot, such as a painting or a photo: a material (TXMT) and the texture (TXTR) it
// shows. The lot's package holds both.
struct LotPicture {
    std::string name;  // "painting_0123abcd"
    std::vector<std::uint8_t> material, texture;
};

// The picture a material name stands for: what follows the '!' in "#0x6f......!painting_0123abcd".
// The group is the number the game gave the lot's file in the session that saved it, which it replaces
// with the file's new one on load, so only the name counts. Empty for any other material.
[[nodiscard]] std::string_view lotPictureName(std::string_view material);

// The material name objects show the picture by.
[[nodiscard]] std::string lotPictureMaterial(std::string_view name);

[[nodiscard]] std::string paintingName(std::uint32_t number);
[[nodiscard]] std::string customPictureName(std::uint32_t number, bool draft);

// The picture showing `image`: a copy of the material `base` drawing the new texture. Throws
// std::runtime_error when `base` isn't one material or the image has no pixels.
[[nodiscard]] LotPicture makeLotPicture(std::string name, std::span<const std::uint8_t> base, const tga::Pixels& image);

} // namespace ts2::content
