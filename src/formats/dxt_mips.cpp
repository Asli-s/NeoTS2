#include "formats/dxt_mips.hpp"

#include "formats/texture_float.hpp"

#include <algorithm>
#include <array>
#include <cstddef>

namespace ts2::dxtmips {

namespace {

constexpr std::uint32_t kDxt1 = 4, kDxt3 = 5, kDxt5 = 8;
// Larger sides are refused, as no texture the game draws comes near it and the pixel buffers
// stay well inside memory.
constexpr std::uint32_t kMaxSide = 8192;

// The average of each byte of two pixels, rounded up.
std::uint32_t average(std::uint32_t a, std::uint32_t b) {
    return (a | b) - (((a ^ b) >> 1) & 0x7F7F7F7Fu);
}

// Four neighbouring pixels weighed 1, 3, 3, 1, in the game's order of averages.
std::uint32_t taps(std::uint32_t a, std::uint32_t b, std::uint32_t c, std::uint32_t d) {
    const std::uint32_t inner = average(b, c);
    return average(average(inner, average(a, d)), inner);
}

// A 565 colour as 8-bit blue, green and red with alpha 0.
std::uint32_t expand(std::uint32_t c) {
    const std::uint32_t r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
    return ((r << 3 | r >> 2) << 16) | ((g << 2 | g >> 4) << 8) | (b << 3 | b >> 2);
}

// Two thirds of `a` and one third of `b` in each byte: (171 a + 85 b + 128) / 256.
std::uint32_t third(std::uint32_t a, std::uint32_t b) {
    std::uint32_t out = 0;
    for (int shift = 0; shift < 32; shift += 8) {
        const std::uint32_t x = (a >> shift) & 0xFF, y = (b >> shift) & 0xFF;
        out |= ((171 * x + 85 * y + 128) >> 8) << shift;
    }
    return out;
}

std::uint32_t u16(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(p[0]) | static_cast<std::uint32_t>(p[1]) << 8;
}

// The four colours of a colour block. DXT1 switches to three colours and transparent black when
// the first colour isn't the larger, DXT3 and DXT5 never do.
std::array<std::uint32_t, 4> colours(const std::uint8_t* block, bool dxt1) {
    const std::uint32_t c0 = u16(block), c1 = u16(block + 2);
    const std::uint32_t alpha = dxt1 ? 0xFF000000u : 0;
    const std::uint32_t e0 = expand(c0) | alpha, e1 = expand(c1) | alpha;
    if (dxt1 && c0 <= c1) {
        return {e0, e1, average(e0, e1), 0};
    }
    return {e0, e1, third(e0, e1), third(e1, e0)};
}

// The eight alphas of a DXT5 block, each in the top byte. The game steps from the first alpha in
// equal parts of the difference, both shifted to the top byte with half a step added.
std::array<std::uint32_t, 8> alphas(const std::uint8_t* block) {
    std::uint32_t a0 = (static_cast<std::uint32_t>(block[0]) << 24) + 0x800000u;
    const std::uint32_t a1 = (static_cast<std::uint32_t>(block[1]) << 24) + 0x800000u;
    std::array<std::uint32_t, 8> out{a0 & 0xFF000000u, a1 & 0xFF000000u};
    if (a0 > a1) {
        const std::uint32_t step = (a0 - a1) / 7;
        for (int i = 2; i < 8; ++i) {
            a0 -= step;
            out[i] = a0 & 0xFF000000u;
        }
    } else {
        const std::uint32_t step = (a1 - a0) / 5;
        for (int i = 2; i < 6; ++i) {
            a0 += step;
            out[i] = a0 & 0xFF000000u;
        }
        out[6] = 0;
        out[7] = 0xFF000000u;
    }
    return out;
}

// One block's 16 pixels into `out`, rows of `pitch` pixels.
void decodeBlock(const std::uint8_t* block, std::uint32_t format, std::uint32_t* out, std::size_t pitch) {
    const std::uint8_t* colour = format == kDxt1 ? block : block + 8;
    const auto palette = colours(colour, format == kDxt1);
    const auto alpha5 = format == kDxt5 ? alphas(block) : std::array<std::uint32_t, 8>{};
    std::uint64_t alphaBits = 0;
    for (int i = 0; i < 6; ++i) {
        alphaBits |= static_cast<std::uint64_t>(block[2 + i]) << (8 * i);
    }
    for (int y = 0; y < 4; ++y) {
        const std::uint32_t indices = colour[4 + y];
        for (int x = 0; x < 4; ++x) {
            std::uint32_t p = palette[(indices >> (2 * x)) & 3];
            if (format == kDxt3) {
                const std::uint32_t nibble = (block[2 * y + x / 2] >> (4 * (x % 2))) & 15;
                p |= (nibble * 17) << 24;
            } else if (format == kDxt5) {
                p |= alpha5[(alphaBits >> (3 * (4 * y + x))) & 7];
            }
            out[y * pitch + x] = p;
        }
    }
}

std::size_t blockBytes(std::uint32_t format) {
    return format == kDxt1 ? 8 : 16;
}

bool powerOfTwo(std::uint32_t n) {
    return n != 0 && (n & (n - 1)) == 0;
}

// The pixels as bytes, blue first, for the game's 32-bit reading.
std::vector<std::uint8_t> bytesOf(std::span<const std::uint32_t> pixels) {
    std::vector<std::uint8_t> out(pixels.size() * 4);
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        for (int c = 0; c < 4; ++c) {
            out[i * 4 + c] = static_cast<std::uint8_t>(pixels[i] >> (8 * c));
        }
    }
    return out;
}

} // namespace

Pixels decode(std::span<const std::uint8_t> blocks, std::uint32_t width, std::uint32_t height, std::uint32_t format) {
    if ((format != kDxt1 && format != kDxt3 && format != kDxt5) || width == 0 || height == 0 || width > kMaxSide ||
        height > kMaxSide) {
        return {};
    }
    const std::size_t across = (width + 3) / 4, down = (height + 3) / 4, size = blockBytes(format);
    if (blocks.size() < across * down * size) {
        return {};
    }
    const std::size_t pitch = across * 4;
    Pixels out(pitch * down * 4);
    for (std::size_t by = 0; by < down; ++by) {
        for (std::size_t bx = 0; bx < across; ++bx) {
            decodeBlock(blocks.data() + (by * across + bx) * size, format, out.data() + by * 4 * pitch + bx * 4, pitch);
        }
    }
    return out;
}

Pixels halve(std::span<const std::uint32_t> pixels, std::uint32_t width, std::uint32_t height, std::uint32_t pitch) {
    if (width == 0 || height == 0 || pitch < width || pixels.size() < static_cast<std::size_t>(pitch) * height) {
        return {};
    }
    const std::uint32_t w = (width + 1) / 2, h = (height + 1) / 2;
    // A row index past an edge, mirrored back without repeating the edge row.
    const auto mirror = [height](std::int64_t i) {
        if (height == 1) {
            return std::size_t{0};
        }
        for (;;) {
            if (i < 0) {
                i = -i;
            } else if (i >= height) {
                i = 2 * static_cast<std::int64_t>(height) - i - 2;
            } else {
                return static_cast<std::size_t>(i);
            }
        }
    };
    // One source row shrunk along its width.
    const auto across = [&](std::size_t row, std::uint32_t* out) {
        const std::uint32_t* s = pixels.data() + row * pitch;
        if (width == 1) {
            out[0] = s[0];
        } else if (w == 1) {
            out[0] = average(s[0], s[1]);
        } else {
            out[0] = taps(s[1], s[0], s[1], s[2]);
            for (std::uint32_t x = 1; x + 1 < w; ++x) {
                out[x] = taps(s[2 * x - 1], s[2 * x], s[2 * x + 1], s[2 * x + 2]);
            }
            const std::size_t last = 2 * static_cast<std::size_t>(w) - 2;
            // An odd row has no pixel after its last pair.
            out[w - 1] = taps(s[last - 1], s[last], s[std::min<std::size_t>(last + 1, width - 1)], s[last]);
        }
    };
    std::array<std::vector<std::uint32_t>, 4> rows;
    for (auto& r : rows) {
        r.resize(w);
    }
    Pixels out(static_cast<std::size_t>(w) * h);
    for (std::uint32_t y = 0; y < h; ++y) {
        for (int k = 0; k < 4; ++k) {
            across(mirror(2 * static_cast<std::int64_t>(y) - 1 + k), rows[k].data());
        }
        for (std::uint32_t x = 0; x < w; ++x) {
            out[static_cast<std::size_t>(y) * w + x] = taps(rows[0][x], rows[1][x], rows[2][x], rows[3][x]);
        }
    }
    return out;
}

std::vector<std::vector<std::uint8_t>> smallerLevels(std::span<const std::uint8_t> largest, std::uint32_t width,
                                                     std::uint32_t height, std::uint32_t format) {
    if (!powerOfTwo(width) || !powerOfTwo(height)) {
        return {};
    }
    Pixels pixels = decode(largest, width, height, format);
    if (pixels.empty()) {
        return {};
    }
    std::uint32_t pitch = std::max(width, 4u);
    std::vector<std::vector<std::uint8_t>> out;
    while (width > 1 || height > 1) {
        pixels = halve(pixels, width, height, pitch);
        width = (width + 1) / 2;
        height = (height + 1) / 2;
        pitch = width;
        const auto bytes = bytesOf(pixels);
        auto blocks = texfloat::writeImage(texfloat::readImage(bytes, width, height, texfloat::kRaw32), width, height, format);
        if (blocks.empty()) {
            return {};
        }
        out.push_back(std::move(blocks));
    }
    return out;
}

} // namespace ts2::dxtmips
