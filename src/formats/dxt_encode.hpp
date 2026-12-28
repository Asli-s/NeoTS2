#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace ts2::dxt {

// Compresses an 8-bit RGBA image (rows from the top) to DXT5, 16 bytes per 4 x 4 block, rows of
// blocks from the top. Sides that aren't whole blocks repeat their last row and column. Empty when
// the pixels don't fill the image.
std::vector<std::uint8_t> compressDxt5(std::span<const std::uint8_t> rgba, std::uint32_t width, std::uint32_t height);

// RGBA, rows from the top.
using Block = std::array<std::uint8_t, 64>;

// With `clearPixels`, a pixel of less than half alpha becomes transparent black, as in DXT1.
std::array<std::uint8_t, 8> compressColours(const Block& pixels, bool clearPixels);

std::array<std::uint8_t, 8> compressAlphaDxt3(const Block& pixels);
std::array<std::uint8_t, 8> compressAlphaDxt5(const Block& pixels);

} // namespace ts2::dxt
