#pragma once

#include <cstdint>
#include <span>
#include <vector>

// The game's own way of making the mip levels of a DXT texture whose file stops before 1 x 1 (custom
// content often stores one level). The texture stays compressed. The game keeps only the largest
// level and makes every smaller one again, even ones the file stores: the largest level is decoded
// to 8-bit pixels, each next level is shrunk from the one above it and compressed again as the game
// compresses it.
namespace ts2::dxtmips {

// Pixels as 32-bit values with blue in the low byte, then green, red and alpha.
using Pixels = std::vector<std::uint32_t>;

// A DXT level (scenegraph format 4, 5 or 8) decoded as the game's mip maker decodes it, whole
// blocks, so the result is a multiple of 4 on each side. DXT3 and DXT5 colours always use four
// colours. Empty when the data is short or the format isn't DXT.
[[nodiscard]] Pixels decode(std::span<const std::uint8_t> blocks, std::uint32_t width, std::uint32_t height,
                            std::uint32_t format);

// The next smaller level of `pixels` (width x height in rows of `pitch` pixels), each side halved
// and rounded up. Each new pixel weighs the four source pixels around it 1, 3, 3, 1 along each
// side, mirrored at the edges, in byte averages that round up. A side of 2 that becomes 1 is a
// plain average of the two.
[[nodiscard]] Pixels halve(std::span<const std::uint32_t> pixels, std::uint32_t width, std::uint32_t height,
                           std::uint32_t pitch);

// Every level below the largest (width x height), down to 1 x 1, as compressed blocks in the
// texture's format. Both sides must be powers of two (the game makes other textures' levels
// another way). Empty when the sides or the data don't fit.
[[nodiscard]] std::vector<std::vector<std::uint8_t>> smallerLevels(std::span<const std::uint8_t> largest,
                                                                   std::uint32_t width, std::uint32_t height,
                                                                   std::uint32_t format);

} // namespace ts2::dxtmips
