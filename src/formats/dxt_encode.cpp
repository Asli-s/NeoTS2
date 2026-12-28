#include "formats/dxt_encode.hpp"

#include <algorithm>
#include <climits>
#include <cstddef>
#include <cstring>  // stb_dxt calls memcpy without including it
#include <utility>

#define STB_DXT_IMPLEMENTATION
#define STB_DXT_STATIC
#include "stb_dxt.h"

namespace ts2::dxt {

std::vector<std::uint8_t> compressDxt5(std::span<const std::uint8_t> rgba, std::uint32_t width, std::uint32_t height) {
    constexpr std::size_t kBlockBytes = 16;
    if (width == 0 || height == 0 || rgba.size() < std::size_t{width} * height * 4) {
        return {};
    }
    const std::uint32_t blocksX = (width + 3) / 4, blocksY = (height + 3) / 4;
    std::vector<std::uint8_t> out(std::size_t{blocksX} * blocksY * kBlockBytes);
    unsigned char block[16 * 4];
    for (std::uint32_t by = 0; by < blocksY; ++by) {
        for (std::uint32_t bx = 0; bx < blocksX; ++bx) {
            for (std::uint32_t y = 0; y < 4; ++y) {
                const std::uint32_t sy = std::min(by * 4 + y, height - 1);
                for (std::uint32_t x = 0; x < 4; ++x) {
                    const std::uint32_t sx = std::min(bx * 4 + x, width - 1);
                    std::copy_n(rgba.data() + (std::size_t{sy} * width + sx) * 4, 4, block + (y * 4 + x) * 4);
                }
            }
            stb_compress_dxt_block(out.data() + (std::size_t{by} * blocksX + bx) * kBlockBytes, block, 1, STB_DXT_HIGHQUAL);
        }
    }
    return out;
}

namespace {

std::uint16_t word(const std::array<std::uint8_t, 8>& block, std::size_t at) {
    return static_cast<std::uint16_t>(block[at] | block[at + 1] << 8);
}

std::array<int, 3> colour565(std::uint16_t c) {
    const int r = c >> 11, g = (c >> 5) & 0x3F, b = c & 0x1F;
    return {(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)};
}

} // namespace

std::array<std::uint8_t, 8> compressColours(const Block& pixels, bool clearPixels) {
    constexpr std::uint8_t kHalf = 128;
    const auto clear = [&](std::size_t i) { return clearPixels && pixels[i * 4 + 3] < kHalf; };
    std::size_t solid = 0;
    while (solid < 16 && clear(solid)) {
        ++solid;
    }
    if (solid == 16) {
        return {0, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    }
    Block filled = pixels;
    bool anyClear = false;
    for (std::size_t i = 0; i < 16; ++i) {
        if (clear(i)) {
            anyClear = true;
            std::copy_n(pixels.data() + solid * 4, 4, filled.data() + i * 4);
        }
    }
    std::array<std::uint8_t, 8> out{};
    stb_compress_dxt_block(out.data(), filled.data(), 0, STB_DXT_HIGHQUAL);
    if (!anyClear) {
        return out;
    }
    // The smaller colour first makes a block of three colours.
    std::uint16_t first = word(out, 0), second = word(out, 2);
    if (first > second) {
        std::swap(first, second);
        std::swap(out[0], out[2]);
        std::swap(out[1], out[3]);
    }
    const auto a = colour565(first), b = colour565(second);
    std::uint32_t picks = 0;
    for (std::size_t i = 0; i < 16; ++i) {
        std::uint32_t pick = 3;
        if (!clear(i)) {
            int least = INT_MAX;
            for (std::uint32_t k = 0; k < 3; ++k) {
                int distance = 0;
                for (std::size_t c = 0; c < 3; ++c) {
                    const int value = k == 0 ? a[c] : k == 1 ? b[c] : (a[c] + b[c]) / 2;
                    distance += (value - pixels[i * 4 + c]) * (value - pixels[i * 4 + c]);
                }
                if (distance < least) {
                    least = distance;
                    pick = k;
                }
            }
        }
        picks |= pick << (2 * i);
    }
    for (std::size_t i = 0; i < 4; ++i) {
        out[4 + i] = static_cast<std::uint8_t>(picks >> (8 * i));
    }
    return out;
}

std::array<std::uint8_t, 8> compressAlphaDxt3(const Block& pixels) {
    std::array<std::uint8_t, 8> out{};
    for (std::size_t i = 0; i < 16; ++i) {
        const int nibble = (pixels[i * 4 + 3] * 15 + 127) / 255;
        out[i / 2] = static_cast<std::uint8_t>(out[i / 2] | nibble << (i % 2 * 4));
    }
    return out;
}

std::array<std::uint8_t, 8> compressAlphaDxt5(const Block& pixels) {
    std::array<std::uint8_t, 16> block{};
    stb_compress_dxt_block(block.data(), pixels.data(), 1, STB_DXT_HIGHQUAL);
    std::array<std::uint8_t, 8> out{};
    std::copy_n(block.begin(), out.size(), out.begin());
    return out;
}

} // namespace ts2::dxt
