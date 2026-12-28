#include "formats/texture_writer.hpp"

#include "formats/binary_reader.hpp"
#include "formats/binary_writer.hpp"
#include "formats/dxt_encode.hpp"
#include "formats/scenegraph.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <string>
#include <utility>

namespace ts2::texture {

namespace {

constexpr std::uint32_t kTexture = 0x1C4A276C;
constexpr std::uint32_t kRaw32 = 1, kRaw24 = 2, kDxt1 = 4, kDxt3 = 5, kDxt5 = 8;
// kMostSide down to 1 x 1.
constexpr std::size_t kMostLevels = 12;

[[noreturn]] void fail(const char* problem) {
    throw std::runtime_error(std::string("a texture ") + problem);
}

void checkSides(std::uint32_t width, std::uint32_t height) {
    if (width == 0 || height == 0 || width > kMostSide || height > kMostSide) {
        fail("has no pixels or is too large");
    }
}

bool isDxt(std::uint32_t format) {
    return format == kDxt1 || format == kDxt3 || format == kDxt5;
}

std::vector<std::uint8_t> levelBytes(const scenegraph::MipLevel& level, const LargeLevels& large) {
    if (level.largeMipName.empty()) {
        return level.data;
    }
    const auto found = large ? large(level.largeMipName) : std::nullopt;
    return found ? scenegraph::parseLevelInfo(*found).data : std::vector<std::uint8_t>{};
}

struct Sides {
    std::uint32_t width, height;
    std::size_t pixels() const { return std::size_t{width} * height; }
};

Sides sidesOf(const Levels& texture, std::size_t level) {
    return {levelSide(texture.width, level), levelSide(texture.height, level)};
}

dxt::Block blockAt(std::span<const std::uint8_t> rgba, const Sides& sides, std::uint32_t bx, std::uint32_t by) {
    dxt::Block block;
    for (std::uint32_t y = 0; y < 4; ++y) {
        const std::size_t row = std::size_t{std::min(by * 4 + y, sides.height - 1)} * sides.width;
        for (std::uint32_t x = 0; x < 4; ++x) {
            const std::size_t at = row + std::min(bx * 4 + x, sides.width - 1);
            std::copy_n(rgba.begin() + static_cast<std::ptrdiff_t>(at * 4), 4, block.begin() + (y * 4 + x) * 4);
        }
    }
    return block;
}

bool sameAlpha(const dxt::Block& a, const dxt::Block& b) {
    for (std::size_t i = 3; i < a.size(); i += 4) {
        if (a[i] != b[i]) {
            return false;
        }
    }
    return true;
}

void replaceBlocks(std::vector<std::uint8_t>& stored, std::uint32_t format, const Sides& sides, std::span<const std::uint8_t> before,
                   std::span<const std::uint8_t> after) {
    const std::uint32_t across = (sides.width + 3) / 4, down = (sides.height + 3) / 4;
    const std::size_t blockBytes = format == kDxt1 ? 8 : 16;
    for (std::uint32_t by = 0; by < down; ++by) {
        for (std::uint32_t bx = 0; bx < across; ++bx) {
            const dxt::Block had = blockAt(before, sides, bx, by), now = blockAt(after, sides, bx, by);
            if (had == now) {
                continue;
            }
            auto out = std::span(stored).subspan((std::size_t{by} * across + bx) * blockBytes, blockBytes);
            if (format != kDxt1) {
                if (!sameAlpha(had, now)) {
                    std::ranges::copy(format == kDxt3 ? dxt::compressAlphaDxt3(now) : dxt::compressAlphaDxt5(now), out.begin());
                }
                out = out.subspan(8);
            }
            std::ranges::copy(dxt::compressColours(now, format == kDxt1), out.begin());
        }
    }
}

void replaceRaw(std::vector<std::uint8_t>& stored, std::size_t pixelBytes, std::span<const std::uint8_t> before, std::span<const std::uint8_t> after) {
    for (std::size_t i = 0; i * pixelBytes < stored.size(); ++i) {
        const auto had = before.subspan(i * 4, 4), now = after.subspan(i * 4, 4);
        if (std::ranges::equal(had, now)) {
            continue;
        }
        const std::array<std::uint8_t, 4> pixel{now[2], now[1], now[0], now[3]};
        std::copy_n(pixel.begin(), pixelBytes, stored.begin() + static_cast<std::ptrdiff_t>(i * pixelBytes));
    }
}

struct Picture {
    Sides sides;
    std::vector<std::uint8_t> rgba;
    std::vector<std::uint8_t> changed;
    std::vector<std::uint8_t> empty;    // 1 for a clear pixel of DXT1, which has no colour
};

Picture halved(const Picture& from) {
    const Sides sides{levelSide(from.sides.width, 1), levelSide(from.sides.height, 1)};
    Picture out{sides, std::vector<std::uint8_t>(sides.pixels() * 4), std::vector<std::uint8_t>(sides.pixels()), std::vector<std::uint8_t>(sides.pixels())};
    for (std::uint32_t y = 0; y < sides.height; ++y) {
        for (std::uint32_t x = 0; x < sides.width; ++x) {
            const std::size_t to = std::size_t{y} * sides.width + x;
            std::array<std::uint32_t, 3> sum{};
            std::uint32_t count = 0;
            for (std::uint32_t k = 0; k < 4; ++k) {
                const std::uint32_t fx = std::min(x * 2 + k % 2, from.sides.width - 1), fy = std::min(y * 2 + k / 2, from.sides.height - 1);
                const std::size_t at = std::size_t{fy} * from.sides.width + fx;
                if (from.empty[at] != 0) {
                    continue;
                }
                out.changed[to] |= from.changed[at];
                ++count;
                for (std::size_t c = 0; c < 3; ++c) {
                    sum[c] += from.rgba[at * 4 + c];
                }
            }
            out.empty[to] = count == 0 ? 1 : 0;
            for (std::size_t c = 0; c < 3 && count > 0; ++c) {
                out.rgba[to * 4 + c] = static_cast<std::uint8_t>((sum[c] + count / 2) / count);
            }
        }
    }
    return out;
}

Picture changedPicture(const Levels& texture, std::span<const std::uint8_t> stored, std::span<const std::uint8_t> after) {
    const Sides sides = sidesOf(texture, 0);
    Picture out{sides, {after.begin(), after.end()}, std::vector<std::uint8_t>(sides.pixels()), std::vector<std::uint8_t>(sides.pixels())};
    for (std::size_t i = 0; i < sides.pixels(); ++i) {
        const bool empty = texture.format == kDxt1 && stored[i * 4 + 3] == 0;
        out.empty[i] = empty ? 1 : 0;
        out.changed[i] = !empty && !std::ranges::equal(after.subspan(i * 4, 3), stored.subspan(i * 4, 3)) ? 1 : 0;
    }
    return out;
}

} // namespace

std::uint32_t levelSide(std::uint32_t side, std::size_t level) {
    return level >= 32 ? 1 : std::max(1u, side >> level);
}

bool storesColours(std::uint32_t format) {
    return format == kRaw32 || format == kRaw24 || isDxt(format);
}

Levels readLevels(std::span<const std::uint8_t> txtr, const LargeLevels& large) {
    const scenegraph::Image image = scenegraph::parseImage(txtr);
    checkSides(image.width, image.height);
    if (image.faces.size() != 1 || image.mips.size() > kMostLevels) {
        fail("isn't a single picture");
    }
    Levels out;
    out.format = image.format;
    for (auto level = image.mips.rbegin(); level != image.mips.rend(); ++level) {
        const auto step = static_cast<std::size_t>(level - image.mips.rbegin());
        const Sides sides{levelSide(image.width, step), levelSide(image.height, step)};
        std::vector<std::uint8_t> bytes = levelBytes(*level, large);
        const std::size_t size = scenegraph::textureBytes(sides.width, sides.height, image.format);
        if (bytes.size() < size) {
            if (out.levels.empty()) {
                continue;
            }
            break;
        }
        if (out.levels.empty()) {
            out.width = sides.width;
            out.height = sides.height;
        }
        bytes.resize(size);
        out.levels.push_back(std::move(bytes));
    }
    if (out.levels.empty()) {
        fail("has no pixels");
    }
    if (image.version >= 8) {
        out.word = image.colour;
        out.bumpHeight = image.bumpAmplitude.value_or(out.bumpHeight);
    }
    return out;
}

std::vector<std::uint8_t> write(std::string_view name, const Levels& texture, std::string_view secondName) {
    checkSides(texture.width, texture.height);
    if (texture.levels.empty() || texture.levels.size() > kMostLevels) {
        fail("has no pixels or too many levels");
    }
    for (std::size_t level = 0; level < texture.levels.size(); ++level) {
        const Sides sides = sidesOf(texture, level);
        if (texture.levels[level].size() != scenegraph::textureBytes(sides.width, sides.height, texture.format)) {
            fail("has a level that doesn't fit its size");
        }
    }
    constexpr std::uint32_t kHeader = 0xFFFF0001, kVersion = 9, kNameVersion = 2;
    BinaryWriter out;
    out.u32(kHeader);
    out.u32(0);
    out.u32(1);
    out.u32(kTexture);
    out.text("cImageData");
    out.u32(kTexture);
    out.u32(kVersion);
    out.text("cSGResource");
    out.u32(0);
    out.u32(kNameVersion);
    out.text(name);
    out.u32(texture.width);
    out.u32(texture.height);
    out.u32(texture.format);
    out.count(texture.levels.size());
    out.f32(1.0f);
    out.u32(1);
    out.u32(0);
    out.text(secondName);
    out.count(texture.levels.size());
    for (auto level = texture.levels.rbegin(); level != texture.levels.rend(); ++level) {
        out.u8(0);
        out.count(level->size());
        out.bytes(*level);
    }
    out.u32(texture.word);
    out.f32(texture.bumpHeight);
    return out.take();
}

std::vector<std::uint8_t> levelPixels(const Levels& texture, std::size_t level) {
    const Sides sides = sidesOf(texture, level);
    return scenegraph::decodeRgba(texture.levels.at(level), sides.width, sides.height, texture.format);
}

void replaceLevel(Levels& texture, std::size_t level, std::span<const std::uint8_t> before, std::span<const std::uint8_t> after) {
    checkSides(texture.width, texture.height);
    std::vector<std::uint8_t>& stored = texture.levels.at(level);
    const Sides sides = sidesOf(texture, level);
    if (!storesColours(texture.format) || stored.size() != scenegraph::textureBytes(sides.width, sides.height, texture.format) ||
        before.size() != sides.pixels() * 4 || after.size() != before.size()) {
        fail("can't take these pixels");
    }
    if (isDxt(texture.format)) {
        replaceBlocks(stored, texture.format, sides, before, after);
    } else {
        replaceRaw(stored, texture.format == kRaw32 ? 4 : 3, before, after);
    }
}

void replaceColours(Levels& texture, std::span<const std::uint8_t> after) {
    std::vector<std::uint8_t> stored = levelPixels(texture, 0);
    if (after.size() != stored.size()) {
        fail("can't take these pixels");
    }
    Picture picture = changedPicture(texture, stored, after);
    for (std::size_t level = 0; level < texture.levels.size(); ++level) {
        if (level > 0) {
            picture = halved(picture);
            stored = levelPixels(texture, level);
        }
        std::vector<std::uint8_t> now = stored;
        for (std::size_t i = 0; i < picture.changed.size(); ++i) {
            if (picture.changed[i] != 0) {
                std::copy_n(picture.rgba.begin() + static_cast<std::ptrdiff_t>(i * 4), 3, now.begin() + static_cast<std::ptrdiff_t>(i * 4));
            }
        }
        replaceLevel(texture, level, stored, now);
    }
}

} // namespace ts2::texture
