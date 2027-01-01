#include "formats/image.hpp"

#include "formats/jpeg.hpp"

#include <algorithm>
#include <limits>
#include <string_view>
#include <utility>
#include <vector>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#define STBI_NO_STDIO
#define STBI_MAX_DIMENSIONS 16384  // tga::kMaxSide
// Zeroed: stb leaves what a broken JPEG doesn't reach as it found it, which would show old memory.
#define STBI_MALLOC(size) calloc(1, size)
#define STBI_REALLOC(block, size) realloc(block, size)
#define STBI_FREE(block) free(block)
#include "stb_image.h"

namespace ts2::image {

namespace {

// What the first segment of a JPEG with this marker and beginning holds after them. Empty when there is none.
std::span<const std::uint8_t> jpegSegment(std::span<const std::uint8_t> data, std::uint8_t marker, std::string_view beginning) {
    std::size_t i = 2;
    while (i + 4 <= data.size() && data[i] == 0xFF && data[i + 1] != 0xDA) {
        const std::size_t length = static_cast<std::size_t>(data[i + 2]) << 8 | data[i + 3];
        if (length < 2 || i + 2 + length > data.size()) {
            break;
        }
        const auto segment = data.subspan(i + 4, length - 2);
        if (data[i + 1] == marker && segment.size() >= beginning.size() && std::equal(beginning.begin(), beginning.end(), segment.begin())) {
            return segment.subspan(beginning.size());
        }
        i += 2 + length;
    }
    return {};
}

// How a camera says its picture is turned or mirrored: the Exif orientation, 1 (upright) to 8.
int jpegOrientation(std::span<const std::uint8_t> data) {
    using namespace std::string_view_literals;
    const auto exif = jpegSegment(data, 0xE1, "Exif\0\0"sv);
    const bool little = !exif.empty() && exif[0] == 'I';
    const auto read = [&](std::size_t at, std::size_t size) {
        std::size_t value = 0;
        for (std::size_t k = 0; k < size && at + size <= exif.size(); ++k) {
            value = value << 8 | exif[at + (little ? size - 1 - k : k)];
        }
        return value;
    };
    const std::size_t entries = read(4, 4);
    const std::size_t count = read(entries, 2);
    for (std::size_t k = 0; k < count && entries + 2 + (k + 1) * 12 <= exif.size(); ++k) {
        const std::size_t entry = entries + 2 + k * 12;
        if (read(entry, 2) == 0x0112) {
            const std::size_t value = read(entry + 8, 2);
            return value >= 1 && value <= 8 ? static_cast<int>(value) : 1;
        }
    }
    return 1;
}

tga::Pixels upright(tga::Pixels picture, int orientation) {
    if (orientation == 1) {
        return picture;
    }
    const bool swapped = orientation >= 5;
    const bool flipX = orientation == 2 || orientation == 3 || orientation == 7 || orientation == 8;
    const bool flipY = orientation == 3 || orientation == 4 || orientation == 6 || orientation == 7;
    const std::size_t w = picture.width, h = picture.height;
    tga::Pixels out{swapped ? picture.height : picture.width, swapped ? picture.width : picture.height, std::vector<std::uint8_t>(picture.rgba.size())};
    for (std::size_t y = 0; y < out.height; ++y) {
        for (std::size_t x = 0; x < out.width; ++x) {
            const std::size_t u = swapped ? y : x, v = swapped ? x : y;
            const std::size_t from = ((flipY ? h - 1 - v : v) * w + (flipX ? w - 1 - u : u)) * 4;
            std::copy_n(picture.rgba.begin() + static_cast<std::ptrdiff_t>(from), 4,
                        out.rgba.begin() + static_cast<std::ptrdiff_t>((y * out.width + x) * 4));
        }
    }
    return out;
}

// The alpha the game keeps beside a JPEG's picture: an APP0 segment named "ALFA" holding one byte
// per pixel, rows from the top, run-length coded. A byte below 0x80 is followed by that many plus
// one bytes as they are. A byte from 0x80 is followed by one byte repeated 257 minus it times.
// Empty when there is none or it doesn't fill the picture.
std::vector<std::uint8_t> jpegAlpha(std::span<const std::uint8_t> data, std::size_t pixels) {
    const auto runs = jpegSegment(data, 0xE0, "ALFA");
    std::vector<std::uint8_t> alpha;
    if (runs.empty()) {
        return alpha;
    }
    alpha.reserve(pixels);
    for (std::size_t k = 0; k < runs.size() && alpha.size() < pixels;) {
        const std::uint8_t c = runs[k++];
        if (c < 0x80) {
            const std::size_t n = std::min<std::size_t>(c + 1u, runs.size() - k);
            alpha.insert(alpha.end(), runs.begin() + static_cast<std::ptrdiff_t>(k), runs.begin() + static_cast<std::ptrdiff_t>(k + n));
            k += n;
        } else if (k < runs.size()) {
            alpha.insert(alpha.end(), 257u - c, runs[k++]);
        }
    }
    return alpha.size() == pixels ? alpha : std::vector<std::uint8_t>();
}

// The bytes a PNG's pixels unpack to (each row with its filter byte), from its header, or 0 when
// the header is broken.
std::size_t pngRawBytes(std::span<const std::uint8_t> data) {
    if (data.size() < 26) {
        return 0;
    }
    auto u32 = [&](std::size_t at) {
        return static_cast<std::size_t>(data[at]) << 24 | static_cast<std::size_t>(data[at + 1]) << 16 |
               static_cast<std::size_t>(data[at + 2]) << 8 | data[at + 3];
    };
    const std::size_t width = u32(16), height = u32(20), depth = data[24];
    const std::size_t channels = data[25] == 2 ? 3 : data[25] == 4 ? 2 : data[25] == 6 ? 4 : 1;
    return height * (1 + (width * channels * depth + 7) / 8);
}

} // namespace

std::optional<std::array<std::uint32_t, 2>> sizeOf(std::span<const std::uint8_t> data) {
    constexpr std::size_t kTargaHeader = 18;
    int width = 0, height = 0, channels = 0;
    if (data.size() <= static_cast<std::size_t>(std::numeric_limits<int>::max()) &&
        stbi_info_from_memory(data.data(), static_cast<int>(data.size()), &width, &height, &channels)) {
        return width > 0 && height > 0 ? std::optional(std::array{static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)}) : std::nullopt;
    }
    const int kind = data.size() >= kTargaHeader ? data[2] & ~8 : 0;
    if (kind < 1 || kind > 3) {
        return std::nullopt;
    }
    return std::array{static_cast<std::uint32_t>(data[12] | data[13] << 8), static_cast<std::uint32_t>(data[14] | data[15] << 8)};
}

namespace {

bool isPngJpegOrBmp(std::span<const std::uint8_t> data) {
    return data.size() >= 4 && ((data[0] == 0x89 && data[1] == 'P') || (data[0] == 0xFF && data[1] == 0xD8) || (data[0] == 'B' && data[1] == 'M'));
}

} // namespace

std::optional<tga::Pixels> decode(std::span<const std::uint8_t> data, std::uint32_t maxSide, bool likeGame) {
    if (!isPngJpegOrBmp(data)) {
        return tga::decode(data, maxSide);
    }
    if (data.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        return std::nullopt;
    }
    // JPEGs decode as the game's JPEG library decodes them when it can read them, and with stb, which is
    // several times faster, otherwise.
    tga::Pixels out;
    if (auto exact = likeGame && data[0] == 0xFF ? jpeg::decode(data, maxSide) : std::nullopt) {
        out = std::move(*exact);
    } else {
        int w = 0, h = 0, n = 0;
        if (!stbi_info_from_memory(data.data(), static_cast<int>(data.size()), &w, &h, &n) || static_cast<std::uint32_t>(w) > maxSide ||
            static_cast<std::uint32_t>(h) > maxSide || static_cast<std::uint64_t>(w) * static_cast<std::uint64_t>(h) > tga::kMaxPixels) {
            return std::nullopt;
        }
        // stb allocates the whole picture from its header and fills what the data lacks with zeros:
        // a BMP (RLE packs at most 255 pixels in 2 bytes) or JPEG (at least 2 bits per 8 x 8 block)
        // too short for its size is refused first. A PNG can't unpack to more than 1032 times its
        // compressed size (deflate's limit), so one whose header asks for more is refused too.
        const std::size_t pixelCount = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
        const std::size_t pixelsPerByte = data[0] == 'B' ? 128 : data[0] == 0xFF ? 256 : 0;
        if (pixelsPerByte != 0 && pixelCount / pixelsPerByte > data.size()) {
            return std::nullopt;
        }
        constexpr std::size_t kDeflateMostRatio = 1032;
        if (data[0] == 0x89 && pngRawBytes(data) / kDeflateMostRatio > data.size()) {
            return std::nullopt;
        }
        stbi_uc* pixels = stbi_load_from_memory(data.data(), static_cast<int>(data.size()), &w, &h, &n, 4);
        if (pixels == nullptr) {
            return std::nullopt;
        }
        out.width = static_cast<std::uint32_t>(w);
        out.height = static_cast<std::uint32_t>(h);
        out.rgba.assign(pixels, pixels + static_cast<std::size_t>(w) * h * 4);
        stbi_image_free(pixels);
    }
    const int w = static_cast<int>(out.width), h = static_cast<int>(out.height);
    if (data[0] == 0xFF) {
        const auto alpha = jpegAlpha(data, static_cast<std::size_t>(w) * h);
        for (std::size_t k = 0; k < alpha.size(); ++k) {
            out.rgba[k * 4 + 3] = alpha[k];
        }
    }
    return out;
}

std::vector<std::uint8_t> pictureAlone(std::span<const std::uint8_t> data) {
    constexpr int kQuality = 90;
    auto picture = isPngJpegOrBmp(data) ? decode(data, tga::kMaxSide, false) : std::nullopt;
    if (!picture) {
        return {};
    }
    return jpeg::encode(upright(std::move(*picture), data[0] == 0xFF ? jpegOrientation(data) : 1), kQuality);
}

std::vector<std::uint8_t> packAlpha(std::span<const std::uint8_t> alpha) {
    std::vector<std::uint8_t> out;
    std::size_t literalStart = 0;
    const auto flushLiterals = [&](std::size_t end) {
        while (literalStart < end) {
            const std::size_t n = std::min<std::size_t>(end - literalStart, 128);
            out.push_back(static_cast<std::uint8_t>(n - 1));
            out.insert(out.end(), alpha.begin() + static_cast<std::ptrdiff_t>(literalStart),
                       alpha.begin() + static_cast<std::ptrdiff_t>(literalStart + n));
            literalStart += n;
        }
    };
    std::size_t i = 0;
    while (i < alpha.size()) {
        std::size_t run = 1;
        while (i + run < alpha.size() && run < 129 && alpha[i + run] == alpha[i]) {
            ++run;
        }
        if (run >= 2) {
            flushLiterals(i);
            out.push_back(static_cast<std::uint8_t>(257 - run));
            out.push_back(alpha[i]);
            i += run;
            literalStart = i;
        } else {
            ++i;
        }
    }
    flushLiterals(alpha.size());
    return out;
}

std::vector<std::uint8_t> encodeJpegWithAlpha(const tga::Pixels& image) {
    const std::size_t pixels = static_cast<std::size_t>(image.width) * image.height;
    if (image.rgba.size() < pixels * 4) {
        return {};
    }
    std::vector<std::uint8_t> alpha(pixels);
    for (std::size_t i = 0; i < pixels; ++i) {
        alpha[i] = image.rgba[i * 4 + 3];
    }
    std::vector<std::uint8_t> segment{'A', 'L', 'F', 'A'};
    const std::vector<std::uint8_t> packed = packAlpha(alpha);
    segment.insert(segment.end(), packed.begin(), packed.end());
    // A segment's length is 16 bits and counts itself.
    if (segment.size() > 0xFFFD) {
        return {};
    }
    constexpr int kQuality = 75;
    return jpeg::encode(image, kQuality, segment);
}

} // namespace ts2::image
