#include "content/custom_picture.hpp"

#include "formats/image.hpp"
#include "paths/names.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace ts2::content {

namespace {

namespace fs = std::filesystem;

std::string lowered(std::string text) {
    std::ranges::transform(text, text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

// Whether the game keeps the file's alpha. It drops a palette's, a PNG's see-through colour and most bitmaps'.
bool keepsAlpha(const std::vector<std::uint8_t>& data) {
    const auto at = [&](std::size_t i) { return i < data.size() ? data[i] : std::uint8_t{0}; };
    if (at(0) == 0x89 && at(1) == 'P') {
        return at(25) == 4 || at(25) == 6;
    }
    if (at(0) == 0xFF && at(1) == 0xD8) {
        return false;
    }
    if (at(0) == 'B' && at(1) == 'M') {
        return at(14) == 108 && at(28) == 32 && (at(66) != 0 || at(67) != 0 || at(68) != 0 || at(69) != 0);
    }
    return at(16) == 32;
}

// The original doesn't list files without one. A JPEG's or PNG's size can lie behind much other data.
bool hasPictureHeader(const fs::path& file) {
    constexpr std::size_t kStart = 1 << 12, kMost = 1 << 24;
    std::ifstream in(file, std::ios::binary);
    std::vector<std::uint8_t> data;
    for (std::size_t size = kStart; size <= kMost; size *= 16) {
        const std::size_t had = data.size();
        data.resize(size);
        in.read(reinterpret_cast<char*>(data.data() + had), static_cast<std::streamsize>(size - had));
        data.resize(had + static_cast<std::size_t>(in.gcount()));
        if (image::sizeOf(data)) {
            return true;
        }
        const bool sizeCanFollow = data.size() == size && ((data[0] == 0xFF && data[1] == 0xD8) || (data[0] == 0x89 && data[1] == 'P'));
        if (!sizeCanFollow) {
            return false;
        }
    }
    return false;
}

// Steps in 1/65536 pixels from half a step on, as in the original, which decides which of two pixels shows.
std::uint32_t nearest(std::uint32_t at, std::uint32_t from, std::uint32_t to) {
    const std::uint64_t step = (std::uint64_t{from} << 16) / to;
    return std::min(static_cast<std::uint32_t>((step / 2 + at * step) >> 16), from - 1);
}

} // namespace

PicturePlace placePicture(std::uint32_t width, std::uint32_t height, std::uint32_t canvasWidth, std::uint32_t canvasHeight, PictureFormat format) {
    PicturePlace place{{0, 0, width, height}, {0, 0, canvasWidth, canvasHeight}};
    if (format == PictureFormat::Fill || width == 0 || height == 0) {
        return place;
    }
    if (format == PictureFormat::Fit && (width > canvasWidth || height > canvasHeight)) {
        const std::uint64_t across = std::uint64_t{canvasHeight} * width, up = std::uint64_t{canvasWidth} * height;
        if (across < up) {
            place.to[2] = static_cast<std::uint32_t>(across / height);
            place.to[0] = (canvasWidth - place.to[2]) / 2;
        } else {
            place.to[3] = static_cast<std::uint32_t>(up / width);
            place.to[1] = (canvasHeight - place.to[3]) / 2;
        }
        return place;
    }
    if (format == PictureFormat::Crop && width > canvasWidth && height > canvasHeight) {
        const std::uint64_t across = std::uint64_t{canvasWidth} * height, up = std::uint64_t{canvasHeight} * width;
        if (across < up) {
            place.from[2] = static_cast<std::uint32_t>(across / canvasHeight);
            place.from[0] = (width - place.from[2]) / 2;
        } else {
            place.from[3] = static_cast<std::uint32_t>(up / canvasWidth);
            place.from[1] = (height - place.from[3]) / 2;
        }
        return place;
    }
    const auto centre = [&](std::size_t axis, std::uint32_t size, std::uint32_t canvas) {
        const std::uint32_t shown = std::min(size, canvas);
        place.from[axis] = (size - shown) / 2;
        place.to[axis] = (canvas - shown) / 2;
        place.from[axis + 2] = place.to[axis + 2] = shown;
    };
    centre(0, width, canvasWidth);
    centre(1, height, canvasHeight);
    return place;
}

tga::Pixels pictureOnCanvas(const tga::Pixels& picture, std::uint32_t width, std::uint32_t height, PictureFormat format, std::uint32_t background) {
    tga::Pixels out{width, height, {}};
    const std::array<std::uint8_t, 4> paper{static_cast<std::uint8_t>(background >> 16), static_cast<std::uint8_t>(background >> 8),
                                            static_cast<std::uint8_t>(background), static_cast<std::uint8_t>(background >> 24)};
    out.rgba.reserve(std::size_t{width} * height * 4);
    for (std::size_t i = 0; i < std::size_t{width} * height; ++i) {
        out.rgba.insert(out.rgba.end(), paper.begin(), paper.end());
    }
    const auto place = placePicture(picture.width, picture.height, width, height, format);
    if (picture.width == 0 || picture.height == 0 || picture.rgba.size() != std::size_t{picture.width} * picture.height * 4 || place.to[2] == 0 ||
        place.to[3] == 0) {
        return out;
    }
    for (std::uint32_t y = 0; y < place.to[3]; ++y) {
        const std::size_t row = place.from[1] + nearest(y, place.from[3], place.to[3]);
        for (std::uint32_t x = 0; x < place.to[2]; ++x) {
            const std::size_t from = (row * picture.width + place.from[0] + nearest(x, place.from[2], place.to[2])) * 4;
            const std::size_t to = (std::size_t{place.to[1] + y} * width + place.to[0] + x) * 4;
            for (std::size_t c = 0; c < 4; ++c) {
                out.rgba[to + c] = picture.rgba[from + c];
            }
        }
    }
    return out;
}

std::vector<fs::path> pictureFiles(const fs::path& folder) {
    static constexpr std::array<std::string_view, 5> kEndings{".jpg", ".jpeg", ".png", ".bmp", ".tga"};
    // The folder is the player's and can hold anything.
    constexpr std::size_t kMostFiles = 4096;
    std::vector<std::pair<std::string, fs::path>> found;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end && found.size() < kMostFiles; it.increment(ec)) {
        std::error_code kind;
        if (it->is_regular_file(kind) && !it->is_symlink(kind) &&
            std::ranges::find(kEndings, lowered(paths::utf8Text(it->path().extension()))) != kEndings.end() && hasPictureHeader(it->path())) {
            found.emplace_back(lowered(paths::utf8Text(it->path().filename())), it->path());
        }
    }
    std::ranges::sort(found, {}, &std::pair<std::string, fs::path>::first);
    std::vector<fs::path> files;
    for (auto& file : found) {
        files.push_back(std::move(file.second));
    }
    return files;
}

PictureFile readPictureFile(const fs::path& file, const PictureLimits& limits, bool likeGame) {
    PictureFile out;
    std::error_code ec;
    const auto size = fs::file_size(file, ec);
    if (ec) {
        return out;
    }
    if (size > limits.bytes) {
        out.tooLarge = true;
        return out;
    }
    std::ifstream in(file, std::ios::binary);
    const std::vector<std::uint8_t> data(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>{});
    const auto sides = image::sizeOf(data);
    out.tooLarge = sides && ((*sides)[0] > limits.width || (*sides)[1] > limits.height);
    if (!out.tooLarge) {
        out.picture = image::decode(data, std::max(limits.width, limits.height), likeGame).value_or(tga::Pixels{});
        if (!keepsAlpha(data)) {
            for (std::size_t i = 3; i < out.picture.rgba.size(); i += 4) {
                out.picture.rgba[i] = 255;
            }
        }
    }
    return out;
}

} // namespace ts2::content
