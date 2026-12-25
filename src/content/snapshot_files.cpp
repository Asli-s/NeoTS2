#include "content/snapshot_files.hpp"

#include "content/photo_album.hpp"
#include "diag/log.hpp"
#include "formats/jpeg.hpp"

#include <algorithm>
#include <cctype>
#include <format>
#include <fstream>
#include <iterator>
#include <system_error>
#include <vector>

namespace ts2::content {
namespace {

constexpr unsigned kThumbnailWidth = 128, kThumbnailHeight = 96;
constexpr int kThumbnailQuality = 90;
constexpr std::uintmax_t kMaxHistoryBytes = 1 << 20;

// The picture made smaller, each pixel the average of those it covers.
tga::Pixels shrunk(const tga::Pixels& from, unsigned width, unsigned height) {
    tga::Pixels out{width, height, std::vector<std::uint8_t>(std::size_t{width} * height * 4, 255)};
    const auto span = [](unsigned at, unsigned side, unsigned sideFrom) {
        const auto first = static_cast<unsigned>(std::uint64_t{at} * sideFrom / side);
        const auto end = static_cast<unsigned>(std::uint64_t{at + 1} * sideFrom / side);
        return std::array{first, std::max(end, first + 1)};
    };
    for (unsigned y = 0; y < height; ++y) {
        const auto rows = span(y, height, from.height);
        for (unsigned x = 0; x < width; ++x) {
            const auto columns = span(x, width, from.width);
            std::array<std::uint64_t, 3> sum{};
            for (unsigned fy = rows[0]; fy < rows[1]; ++fy) {
                for (unsigned fx = columns[0]; fx < columns[1]; ++fx) {
                    for (std::size_t c = 0; c < 3; ++c) {
                        sum[c] += from.rgba[(std::size_t{fy} * from.width + fx) * 4 + c];
                    }
                }
            }
            const std::uint64_t count = std::uint64_t{rows[1] - rows[0]} * (columns[1] - columns[0]);
            for (std::size_t c = 0; c < 3; ++c) {
                out.rgba[(std::size_t{y} * width + x) * 4 + c] = static_cast<std::uint8_t>((sum[c] + count / 2) / count);
            }
        }
    }
    return out;
}

bool writeNew(const std::filesystem::path& file, const std::vector<std::uint8_t>& bytes) {
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    out.close();
    return !out.fail();
}

std::filesystem::path historyFile(const std::filesystem::path& userFolder) {
    return userFolder / "Storytelling" / "AlbumHelpHistory.inf";
}

} // namespace

std::array<unsigned, 2> snapshotSize(int option) {
    switch (option) {
    case 1: return {200, 150};
    case 2: return {400, 300};
    default: return {600, 450};
    }
}

int snapshotQuality(int option) {
    switch (option) {
    case 1: return 20;
    case 2: return 50;
    default: return 90;
    }
}

bool storeSnapshot(const std::filesystem::path& storytelling, std::uint32_t album, std::uint32_t number,
                   const tga::Pixels& picture, int quality, char place) {
    if (picture.width == 0 || picture.height == 0 ||
        picture.rgba.size() < std::size_t{picture.width} * picture.height * 4) {
        return false;
    }
    const auto large = jpeg::encode(picture, quality);
    const auto small = jpeg::encode(shrunk(picture, kThumbnailWidth, kThumbnailHeight), kThumbnailQuality);
    if (large.empty() || small.empty()) {
        return false;
    }
    std::error_code error;
    std::filesystem::create_directories(storytelling, error);
    const AlbumPhoto photo{place, album, number};
    const auto pictureFile = photoPicture(storytelling, photo), thumbnailFile = photoThumbnail(storytelling, photo);
    for (const auto& file : {pictureFile, thumbnailFile}) {
        if (std::filesystem::exists(file, error) || error) {
            diag::warning("snapshot: can't be stored, the file is there already: " + diag::utf8(file.filename()));
            return false;
        }
    }
    if (writeNew(thumbnailFile, small) && writeNew(pictureFile, large)) {
        return true;
    }
    diag::warning("snapshot: can't be written into the Storytelling folder");
    std::filesystem::remove(thumbnailFile, error);
    std::filesystem::remove(pictureFile, error);
    return false;
}

bool snapshotHelpShown(const std::filesystem::path& userFolder, std::uint32_t album) {
    std::error_code error;
    const auto file = historyFile(userFolder);
    const auto size = std::filesystem::file_size(file, error);
    if (error || size > kMaxHistoryBytes) {
        return false;
    }
    std::ifstream in(file, std::ios::binary);
    std::string text{std::istreambuf_iterator<char>(in), {}};
    std::ranges::transform(text, text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text.find(std::format("[{:08x}]", album)) != std::string::npos;
}

void rememberSnapshotHelp(const std::filesystem::path& userFolder, std::uint32_t album) {
    if (snapshotHelpShown(userFolder, album)) {
        return;
    }
    const auto file = historyFile(userFolder);
    std::error_code error;
    std::filesystem::create_directories(file.parent_path(), error);
    const bool fresh = !std::filesystem::exists(file, error);
    std::ofstream out(file, std::ios::binary | std::ios::app);
    out << (fresh ? "\r\n" : "") << std::format("\r\n[{:08x}]\r\nHelpHistory=1\r\n", album);
}

} // namespace ts2::content
