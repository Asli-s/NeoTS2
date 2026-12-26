#include "scene/composite_blocks.hpp"

#include "formats/scenegraph.hpp"
#include "formats/texture_float.hpp"

#include <atomic>
#include <bit>
#include <cstring>

namespace ts2::scene {

namespace {

std::atomic<bool> skinInCompositesOn{false};

constexpr std::uint32_t kArgb = texfloat::kRaw32, kRgb = texfloat::kRaw24;

std::uint16_t u16(const std::uint8_t* p) {
    return static_cast<std::uint16_t>(p[0] | p[1] << 8);
}

std::uint32_t u32(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(p[0]) | p[1] << 8 | p[2] << 16 | static_cast<std::uint32_t>(p[3]) << 24;
}

void put32(std::uint8_t* p, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) {
        p[i] = static_cast<std::uint8_t>(v >> (8 * i));
    }
}

std::uint32_t channel(std::uint32_t p, int c) {
    return (p >> (8 * c)) & 0xFF;
}

// A 565 colour with its bits repeated into 8, opaque.
std::uint32_t expand(std::uint16_t c) {
    const std::uint32_t r = c >> 11, g = (c >> 5) & 0x3F, b = c & 0x1F;
    return 0xFF000000u | ((r << 3) | (r >> 2)) << 16 | ((g << 2) | (g >> 4)) << 8 | ((b << 3) | (b >> 2));
}

// Two thirds of `near` and one of `far` on every channel, rounded to nearest.
std::uint32_t twoThirds(std::uint32_t near, std::uint32_t far) {
    std::uint32_t out = 0;
    for (int c = 0; c < 4; ++c) {
        out |= ((171 * channel(near, c) + 85 * channel(far, c) + 128) >> 8) << (8 * c);
    }
    return out;
}

// The middle of two colours on every channel, rounded up.
std::uint32_t halfway(std::uint32_t a, std::uint32_t b) {
    std::uint32_t out = 0;
    for (int c = 0; c < 4; ++c) {
        out |= ((channel(a, c) + channel(b, c) + 1) >> 1) << (8 * c);
    }
    return out;
}

using Pixels = std::array<std::uint32_t, 16>;

Pixels paint(const std::array<std::uint32_t, 4>& palette, std::uint32_t indices) {
    Pixels out{};
    for (std::size_t i = 0; i < 16; ++i) {
        out[i] = palette[(indices >> (2 * i)) & 3];
    }
    return out;
}

// A DXT1 block as the game's compositor reads it: three colours and transparent black unless the
// first colour is the larger.
Pixels readDxt1(const std::uint8_t* block) {
    const std::uint16_t c0 = u16(block), c1 = u16(block + 2);
    const std::uint32_t p0 = expand(c0), p1 = expand(c1);
    if (c0 > c1) {
        return paint({p0, p1, twoThirds(p0, p1), twoThirds(p1, p0)}, u32(block + 4));
    }
    return paint({p0, p1, halfway(p0, p1), 0}, u32(block + 4));
}

// The colour half of a DXT3 or DXT5 block, always four colours, opaque.
Pixels readColours(const std::uint8_t* half) {
    const std::uint32_t p0 = expand(u16(half)), p1 = expand(u16(half + 2));
    return paint({p0, p1, twoThirds(p0, p1), twoThirds(p1, p0)}, u32(half + 4));
}

// A DXT3 block, its 4-bit alphas widened to 8.
Pixels readDxt3(const std::uint8_t* block) {
    Pixels out = readColours(block + 8);
    for (std::size_t i = 0; i < 16; ++i) {
        const std::uint32_t n = (block[i / 2] >> (4 * (i % 2))) & 0xF;
        out[i] = (out[i] & 0x00FFFFFF) | (n * 0x11) << 24;  // leakcheck: ok
    }
    return out;
}

// d + (s - d) * w / 256 on every channel, rounded half up. `w` runs from 0 to 256.
std::uint32_t blend(std::uint32_t d, std::uint32_t s, int w) {
    std::uint32_t out = 0;
    for (int c = 0; c < 4; ++c) {
        const int dc = static_cast<int>(channel(d, c)), sc = static_cast<int>(channel(s, c));
        out |= static_cast<std::uint32_t>(dc + (((sc - dc) * w + 128) >> 8)) << (8 * c);
    }
    return out;
}

int alphaWeight(std::uint32_t pixel) {
    const int a = static_cast<int>(pixel >> 24);
    return a + (a >> 7);
}

int maskWeight(std::uint32_t maskPixel, std::uint8_t amount) {
    const int g = static_cast<int>(channel(maskPixel, 1));
    const int c = amount == 255 ? g : (g * amount) >> 8;
    return c + (c >> 7);
}

// A DXT3 or DXT5 colour half as a DXT1 block that shows the same four colours, which needs the
// larger colour first.
std::array<std::uint8_t, 8> asDxt1(const std::uint8_t* half) {
    std::array<std::uint8_t, 8> out{};
    const std::uint16_t c0 = u16(half), c1 = u16(half + 2);
    if (c0 > c1) {
        std::memcpy(out.data(), half, 8);
        return out;
    }
    out = {half[2], half[3], half[0], half[1]};
    // BUGFIX: the game inverts the indices here, which swaps each end colour with the far middle
    // colour. Swapping the two colours needs 0 with 1 and 2 with 3.
    put32(out.data() + 4, c0 == c1 ? 0 : u32(half + 4) ^ 0x55555555u);
    return out;
}

// The DXT5 alpha of each pixel as a blend weight from 0 to 256, in the game's 16.16 steps.
std::array<int, 16> dxt5Weights(const std::uint8_t* block) {
    const std::uint32_t a0 = block[0] * 0x10101u + 0x8000, a1 = block[1] * 0x10101u + 0x8000;
    std::array<std::uint32_t, 8> steps{a0, a1};
    if (a0 > a1) {
        const std::uint32_t step = (a0 - a1) / 7;
        for (std::uint32_t k = 2; k < 8; ++k) {
            steps[k] = a0 - (k - 1) * step;
        }
    } else {
        const std::uint32_t step = (a1 - a0) / 5;
        for (std::uint32_t k = 2; k < 6; ++k) {
            steps[k] = a0 + (k - 1) * step;
        }
        steps[6] = 0;
        steps[7] = 0x1000000;
    }
    const std::uint64_t bits = std::uint64_t{u32(block + 2)} | std::uint64_t{u16(block + 6)} << 32;
    std::array<int, 16> out{};
    for (std::size_t i = 0; i < 16; ++i) {
        out[i] = static_cast<int>(steps[(bits >> (3 * i)) & 7] >> 16);
    }
    return out;
}

bool startsFrom(std::uint32_t format) {
    return format == kArgb || format == kRgb || format == kDxt1 || format == kDxt3 || format == kDxt5;
}

} // namespace

void setSkinInComposites(bool on) {
    skinInCompositesOn = on;
}

bool skinInComposites() {
    return skinInCompositesOn;
}

bool BlockComposite::fits(const StoredLevel& level) const {
    return level.width == width() && level.height == height() && startsFrom(level.format) &&
           level.bytes.size() >= scenegraph::textureBytes(level.width, level.height, level.format);
}

void BlockComposite::open(std::size_t block) {
    if (!opened_[block]) {
        opened_[block] = 1;
        pixels_[block] = readDxt1(blocks_[block].data());
    }
}

bool BlockComposite::start(const StoredLevel& base) {
    if (base.width == 0 || base.height == 0 || base.width % 4 != 0 || base.height % 4 != 0 || base.width > 8192 ||
        base.height > 8192) {
        return false;
    }
    blocksX_ = base.width / 4;
    blocksY_ = base.height / 4;
    if (!fits(base)) {
        return false;
    }
    const std::size_t count = std::size_t{blocksX_} * blocksY_;
    blocks_.assign(count, {});
    pixels_.assign(count, {});
    opened_.assign(count, 0);
    const std::uint8_t* data = base.bytes.data();
    for (std::size_t b = 0; b < count; ++b) {
        if (base.format == kDxt1) {
            std::memcpy(blocks_[b].data(), data + b * 8, 8);
        } else if (base.format == kDxt3 || base.format == kDxt5) {
            blocks_[b] = asDxt1(data + b * 16 + 8);
        } else {
            opened_[b] = 1;
            fetch(base, b % blocksX_, b / blocksX_, pixels_[b]);
        }
    }
    return true;
}

bool BlockComposite::fetch(const StoredLevel& level, std::size_t bx, std::size_t by, Pixels& out) const {
    const std::uint8_t* data = level.bytes.data();
    const std::size_t block = by * blocksX_ + bx;
    switch (level.format) {
    case kArgb:
    case kRgb: {
        const std::size_t size = level.format == kArgb ? 4 : 3, pitch = std::size_t{level.width} * size;
        for (std::size_t i = 0; i < 16; ++i) {
            const std::uint8_t* p = data + (by * 4 + i / 4) * pitch + (bx * 4 + i % 4) * size;
            out[i] = size == 4 ? u32(p) : 0xFF000000u | std::uint32_t{p[2]} << 16 | std::uint32_t{p[1]} << 8 | p[0];
        }
        return true;
    }
    case kDxt1: out = readDxt1(data + block * 8); return true;
    case kDxt3: out = readDxt3(data + block * 16); return true;
    // The game reads no alpha from a DXT5 block here.
    case kDxt5: out = readColours(data + block * 16 + 8); return true;
    default: return false;
    }
}

void BlockComposite::draw(const StoredLevel& layer) {
    if (!fits(layer) || layer.format == kRgb) {
        return;
    }
    const std::uint8_t* data = layer.bytes.data();
    for (std::size_t b = 0; b < blocks_.size(); ++b) {
        if (layer.format == kDxt1) {
            // A four-colour block replaces the composite's, a three-colour one covers where it isn't
            // transparent.
            const std::uint8_t* block = data + b * 8;
            if (u16(block) > u16(block + 2)) {
                std::memcpy(blocks_[b].data(), block, 8);
                close(b);
            } else if (u32(block + 4) != 0xFFFFFFFFu) {
                open(b);
                const Pixels s = readDxt1(block);
                for (std::size_t i = 0; i < 16; ++i) {
                    if (s[i] != 0) {
                        pixels_[b][i] = s[i];
                    }
                }
            }
            continue;
        }
        if (layer.format == kDxt3) {
            const std::uint8_t* block = data + b * 16;
            const std::uint32_t a0 = u32(block), a1 = u32(block + 4);
            if ((a0 & a1) == 0xFFFFFFFFu) {
                blocks_[b] = asDxt1(block + 8);
                close(b);
            } else if ((a0 | a1) != 0) {
                open(b);
                const Pixels s = readDxt3(block);
                for (std::size_t i = 0; i < 16; ++i) {
                    const int v = static_cast<int>(s[i] >> 24);
                    pixels_[b][i] = blend(pixels_[b][i], s[i], v + (v >> 7));
                }
            }
            continue;
        }
        if (layer.format == kDxt5) {
            const std::uint8_t* block = data + b * 16;
            const auto w = dxt5Weights(block);
            int all = 0x100, any = 0;
            for (const int v : w) {
                all &= v;
                any |= v;
            }
            if (all == 0x100) {
                blocks_[b] = asDxt1(block + 8);
                close(b);
            } else if (any != 0) {
                open(b);
                const Pixels s = readColours(block + 8);
                for (std::size_t i = 0; i < 16; ++i) {
                    pixels_[b][i] = blend(pixels_[b][i], s[i], w[i]);
                }
            }
            continue;
        }
        // 32-bit: an opaque block replaces the composite's pixels, a clear one is skipped.
        Pixels s{};
        fetch(layer, b % blocksX_, b / blocksX_, s);
        std::uint32_t all = 0xFFFFFFFFu, any = 0;
        for (const std::uint32_t p : s) {
            all &= p;
            any |= p;
        }
        if (all >= 0xFF000000u) {
            opened_[b] = 1;
            pixels_[b] = s;
        } else if (any > 0x00FFFFFFu) {
            open(b);
            for (std::size_t i = 0; i < 16; ++i) {
                pixels_[b][i] = blend(pixels_[b][i], s[i], alphaWeight(s[i]));
            }
        }
    }
}

void BlockComposite::drawThroughDxt1Mask(const StoredLevel& layer, const StoredLevel& mask) {
    for (std::size_t b = 0; b < blocks_.size(); ++b) {
        const std::uint8_t* block = layer.bytes.data() + b * 8;
        const std::uint8_t* m = mask.bytes.data() + b * 8;
        const std::uint16_t c0 = u16(m), c1 = u16(m + 2);
        const std::uint32_t indices = u32(m + 4);
        // The game sorts mask blocks into black, white and the rest by their colours and indices
        // alone. Some of its tests read index 3 as the end colour where the block's mode makes it a
        // middle colour or transparent black.
        const bool black = (c0 <= 1 && c1 <= 1) || (c0 <= 1 && indices == 0) || (c0 > 1 && c1 <= 1 && indices == 0xFFFFFFFFu);
        if (black) {
            continue;
        }
        const bool white = (c0 == 0xFFFF && indices == 0) || (c1 == 0xFFFF && indices == 0xFFFFFFFFu) || (c0 == 0xFFFF && c1 == 0xFFFF);
        if (white) {
            if (u16(block) > u16(block + 2)) {
                std::memcpy(blocks_[b].data(), block, 8);
                close(b);
            } else if (u32(block + 4) != 0xFFFFFFFFu) {
                open(b);
                const Pixels s = readDxt1(block);
                for (std::size_t i = 0; i < 16; ++i) {
                    if (s[i] != 0) {
                        pixels_[b][i] = s[i];
                    }
                }
            }
            continue;
        }
        open(b);
        const Pixels s = readDxt1(block), weights = readDxt1(m);
        for (std::size_t i = 0; i < 16; ++i) {
            if (s[i] != 0) {
                pixels_[b][i] = blend(pixels_[b][i], s[i], maskWeight(weights[i], 255));
            }
        }
    }
}

void BlockComposite::drawThroughMask(const StoredLevel& layer, const StoredLevel& mask, std::uint8_t amount) {
    if (!fits(layer) || !fits(mask)) {
        return;
    }
    if (layer.format == kDxt1 && mask.format == kDxt1 && amount == 255) {
        drawThroughDxt1Mask(layer, mask);
        return;
    }
    // Every block is opened, even where the mask hides the layer.
    for (std::size_t b = 0; b < blocks_.size(); ++b) {
        open(b);
        Pixels s{}, weights{};
        fetch(layer, b % blocksX_, b / blocksX_, s);
        fetch(mask, b % blocksX_, b / blocksX_, weights);
        for (std::size_t i = 0; i < 16; ++i) {
            if (s[i] != 0) {
                pixels_[b][i] = blend(pixels_[b][i], s[i], maskWeight(weights[i], amount));
            }
        }
    }
}

void BlockComposite::cutByAlpha(const StoredLevel& mask) {
    if (!fits(mask)) {
        return;
    }
    for (std::size_t b = 0; b < blocks_.size(); ++b) {
        open(b);
        Pixels cut{};
        fetch(mask, b % blocksX_, b / blocksX_, cut);
        for (std::size_t i = 0; i < 16; ++i) {
            std::uint32_t& p = pixels_[b][i];
            const std::uint32_t alpha = ((p >> 24) * static_cast<std::uint32_t>(alphaWeight(cut[i])) + 0x80) >> 8;
            p = (p & 0x00FFFFFFu) | alpha << 24;
        }
    }
}

std::vector<std::uint8_t> BlockComposite::rgba() const {
    std::vector<std::uint8_t> out(blocks_.size() * 64);
    for (std::size_t b = 0; b < blocks_.size(); ++b) {
        const Pixels pixels = opened_[b] ? pixels_[b] : readDxt1(blocks_[b].data());
        const std::size_t x = b % blocksX_ * 4, y = b / blocksX_ * 4;
        for (std::size_t i = 0; i < 16; ++i) {
            const std::size_t at = ((y + i / 4) * width() + x + i % 4) * 4;
            for (int c = 0; c < 3; ++c) {
                out[at + static_cast<std::size_t>(c)] = static_cast<std::uint8_t>(channel(pixels[i], 2 - c));
            }
            out[at + 3] = static_cast<std::uint8_t>(pixels[i] >> 24);
        }
    }
    return out;
}

std::vector<std::uint8_t> BlockComposite::dxt1() const {
    constexpr float kOver255 = std::bit_cast<float>(0x3B808081u);
    std::vector<std::uint8_t> out(blocks_.size() * 8);
    for (std::size_t b = 0; b < blocks_.size(); ++b) {
        if (!opened_[b]) {
            std::memcpy(out.data() + b * 8, blocks_[b].data(), 8);
            continue;
        }
        texfloat::FloatBlock pixels{};
        for (std::size_t i = 0; i < 16; ++i) {
            const std::uint32_t p = pixels_[b][i];
            pixels[i] = {static_cast<float>(channel(p, 2)) * kOver255, static_cast<float>(channel(p, 1)) * kOver255,
                         static_cast<float>(channel(p, 0)) * kOver255, static_cast<float>(channel(p, 3)) * kOver255};
        }
        const auto block = texfloat::writeBlock(kDxt1, pixels);
        if (block.size() == 8) {
            std::memcpy(out.data() + b * 8, block.data(), 8);
        }
    }
    return out;
}

} // namespace ts2::scene
