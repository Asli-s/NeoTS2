#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <vector>

// The game's own texture reading and writing in floats, used when it shrinks a texture to a new
// size (a composite layer with no mip level of the composite's size). It differs from drawing a
// texture: DXT colours expand as 5 and 6 bit fractions (31 steps, not 255), DXT3 and DXT5 colour
// blocks keep the three-colour mode of DXT1, and the result is stored again in the texture's own
// format, so DXT is compressed again.
namespace ts2::texfloat {

// The 16 pixels of a 4 x 4 block, rows from the top, each red, green, blue and alpha from 0 to 1.
using FloatBlock = std::array<std::array<float, 4>, 16>;

// Texture formats by their scenegraph number: 32-bit (blue, green, red, alpha), 24-bit (blue,
// green, red, in two numbers), alpha only, and DXT.
inline constexpr std::uint32_t kRaw32 = 1, kRaw24 = 2, kAlpha8 = 3, kDxt1 = 4, kDxt3 = 5, kDxt5 = 8, kRaw24Too = 9;

// One block of `format` (8 bytes for DXT1, 16 otherwise) read as the game reads it.
[[nodiscard]] FloatBlock readBlock(std::uint32_t format, std::span<const std::uint8_t> block);
// One block compressed as the game compresses it, without dithering. Values outside 0..1 are
// not expected (the game keeps them inside before it compresses).
[[nodiscard]] std::vector<std::uint8_t> writeBlock(std::uint32_t format, const FloatBlock& pixels);

// Whether readImage and writeImage take this format.
[[nodiscard]] bool readsFormat(std::uint32_t format);

// A whole level read to red, green, blue and alpha floats per pixel, rows from the top. A format
// without alpha reads it as 1, alpha only reads black. Empty for other formats or when the data
// is short.
[[nodiscard]] std::vector<float> readImage(std::span<const std::uint8_t> data, std::uint32_t width,
                                           std::uint32_t height, std::uint32_t format);
// A whole image stored in `format` as the game stores it, without dithering: each 8-bit value is
// value * 255 + 0.5 rounded down, and DXT is compressed. A DXT side shorter than a block fills the
// block's other pixels as the game does (a side of 3 repeats its second pixel, not its third).
// Empty for other formats or when the pixels don't fill the image.
[[nodiscard]] std::vector<std::uint8_t> writeImage(std::span<const float> rgba, std::uint32_t width,
                                                   std::uint32_t height, std::uint32_t format);

} // namespace ts2::texfloat
