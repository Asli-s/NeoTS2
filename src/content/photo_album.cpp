#include "content/photo_album.hpp"

#include "content/story_album.hpp"
#include "diag/log.hpp"
#include "formats/image.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <format>
#include <fstream>
#include <iterator>
#include <string_view>
#include <system_error>
#include <utility>

namespace ts2::content {
namespace {

// The limit keeps a full folder from taking much memory.
constexpr std::size_t kMaxPhotos = 4096;

constexpr std::string_view kPicture = "snapshot_", kThumbnail = "thumbnail_", kPlaces = "tmfn";

std::string fileName(const AlbumPhoto& photo, std::string_view kind) {
    return std::format("{}{}{:08x}_{:08x}.jpg", photo.place == 0 ? std::string() : std::string(1, photo.place), kind, photo.album, photo.number);
}

std::optional<std::uint32_t> hexNumber(std::string_view text) {
    std::uint32_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value, 16);
    return error == std::errc{} && end == text.data() + text.size() ? std::optional(value) : std::nullopt;
}

std::optional<AlbumPhoto> photoNamed(std::string name, std::string_view kind) {
    std::ranges::transform(name, name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::string_view rest = name;
    AlbumPhoto photo;
    if (rest.size() == kind.size() + 22 && kPlaces.find(rest.front()) != std::string_view::npos) {
        photo.place = rest.front();
        rest.remove_prefix(1);
    }
    if (rest.size() != kind.size() + 21 || !rest.starts_with(kind) || !rest.ends_with(".jpg") || rest[kind.size() + 8] != '_') {
        return std::nullopt;
    }
    const auto album = hexNumber(rest.substr(kind.size(), 8)), number = hexNumber(rest.substr(kind.size() + 9, 8));
    if (!album || !number) {
        return std::nullopt;
    }
    photo.album = *album;
    photo.number = *number;
    return photo;
}

bool copyDatedNow(const std::filesystem::path& from, const std::filesystem::path& to) {
    std::error_code error;
    if (std::filesystem::exists(to, error)) {
        return true;
    }
    if (!std::filesystem::copy_file(from, to, error)) {
        diag::warning("photo album: a photo can't be copied: " + diag::utf8(from.filename()));
        return false;
    }
    std::filesystem::last_write_time(to, std::filesystem::file_time_type::clock::now(), error);
    return true;
}

} // namespace

char photoPlace(int neighborhoodType) {
    switch (neighborhoodType) {
    case 5: return 'f';
    case 6: return 'm';
    case 7: return 't';
    default: return 'n';
    }
}

std::filesystem::path photoPicture(const std::filesystem::path& storytelling, const AlbumPhoto& photo) {
    return storytelling / fileName(photo, kPicture);
}

std::filesystem::path photoThumbnail(const std::filesystem::path& storytelling, const AlbumPhoto& photo) {
    return storytelling / fileName(photo, kThumbnail);
}

tga::Pixels albumPart(tga::Pixels picture) {
    const std::uint32_t width = static_cast<std::uint32_t>(std::uint64_t{picture.height} * 4 / 3);
    const std::size_t row = std::size_t{picture.width} * 4, partRow = std::size_t{width} * 4;
    if (width == 0 || width >= picture.width || picture.rgba.size() < row * picture.height) {
        return picture;
    }
    tga::Pixels part{width, picture.height, {}};
    part.rgba.reserve(partRow * picture.height);
    const std::size_t left = std::size_t{(picture.width - width) / 2} * 4;
    for (std::size_t y = 0; y < picture.height; ++y) {
        const auto from = picture.rgba.begin() + static_cast<std::ptrdiff_t>(y * row + left);
        part.rgba.insert(part.rgba.end(), from, from + static_cast<std::ptrdiff_t>(partRow));
    }
    return part;
}

std::optional<tga::Pixels> readPhoto(const std::filesystem::path& file, bool likeGame) {
    constexpr std::uintmax_t kMaxBytes = 1 << 24;
    constexpr std::uint32_t kMaxSide = 8192;
    std::error_code error;
    const std::uintmax_t size = std::filesystem::file_size(file, error);
    if (error || size == 0 || size > kMaxBytes) {
        return std::nullopt;
    }
    std::ifstream in(file, std::ios::binary);
    const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    auto picture = image::decode(bytes, kMaxSide, likeGame);
    return picture ? std::optional(albumPart(std::move(*picture))) : std::nullopt;
}

namespace {

std::vector<AlbumPhoto> photosTaken(const std::filesystem::path& storytelling, std::uint32_t album, bool bySims) {
    std::vector<std::pair<std::filesystem::file_time_type, AlbumPhoto>> found;
    std::error_code error;
    for (std::filesystem::directory_iterator it(storytelling, error), end; !error && it != end && found.size() < kMaxPhotos; it.increment(error)) {
        const std::u8string name = it->path().filename().u8string();
        const auto photo = photoNamed(std::string(name.begin(), name.end()), kThumbnail);
        if (photo && (photo->place != 0) == bySims && photo->album == album) {
            std::error_code timeError;
            found.emplace_back(it->last_write_time(timeError), *photo);
        }
    }
    std::ranges::stable_sort(found, [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<AlbumPhoto> photos;
    photos.reserve(found.size());
    for (const auto& [time, photo] : found) {
        photos.push_back(photo);
    }
    return photos;
}

} // namespace

std::vector<AlbumPhoto> cameraPhotos(const std::filesystem::path& storytelling, std::uint32_t album) {
    return photosTaken(storytelling, album, true);
}

std::vector<AlbumPhoto> playerSnapshots(const std::filesystem::path& storytelling, std::uint32_t album) {
    return photosTaken(storytelling, album, false);
}

StoryEntry entryFor(const AlbumPhoto& photo) {
    StoryEntry entry;
    entry.thumbnail = fileName(photo, kThumbnail);
    entry.snapshot = fileName(photo, kPicture);
    entry.timeStamp = albumTimeStamp();
    return entry;
}

std::optional<AlbumPhoto> photoOf(const StoryEntry& entry) {
    return photoNamed(entry.snapshot, kPicture);
}

bool isPhotoCopy(const std::filesystem::path& storytelling, const AlbumPhoto& photo) {
    std::error_code error;
    const auto taken = std::filesystem::last_write_time(photoPicture(storytelling, photo), error);
    if (error) {
        return false;
    }
    for (std::filesystem::directory_iterator it(storytelling, error), end; !error && it != end; it.increment(error)) {
        const std::u8string name = it->path().filename().u8string();
        const auto other = photoNamed(std::string(name.begin(), name.end()), kPicture);
        std::error_code unknown;
        if (other && other->number == photo.number && it->last_write_time(unknown) < taken && !unknown) {
            return true;
        }
    }
    return false;
}

std::optional<AlbumPhoto> copyPhoto(const std::filesystem::path& storytelling, const AlbumPhoto& photo, std::uint32_t album) {
    AlbumPhoto copy = photo;
    copy.album = album;
    if (!copyDatedNow(photoPicture(storytelling, photo), photoPicture(storytelling, copy)) ||
        !copyDatedNow(photoThumbnail(storytelling, photo), photoThumbnail(storytelling, copy))) {
        return std::nullopt;
    }
    return copy;
}

void removePhoto(const std::filesystem::path& storytelling, const AlbumPhoto& photo) {
    std::error_code error;
    std::filesystem::remove(photoPicture(storytelling, photo), error);
    std::filesystem::remove(photoThumbnail(storytelling, photo), error);
}

bool writePhotoAlbum(const std::filesystem::path& storytelling, const PhotoAlbum& photos) {
    StoryAlbum album;
    album.number = photos.number;
    album.family = photos.family;
    album.lot = photos.lot;
    album.familyName = photos.familyName;
    album.neighborhoodName = photos.neighborhoodName;
    album.lotName = photos.lotName;
    album.title = photos.title;
    for (const AlbumPhoto& photo : photos.photos) {
        album.entries.push_back(entryFor(photo));
    }
    return writeAlbum(storytelling, album);
}

std::vector<AlbumPhoto> readPhotoAlbum(const std::filesystem::path& storytelling, std::uint32_t album) {
    std::vector<AlbumPhoto> photos;
    if (const auto read = readAlbum(storytelling, album)) {
        for (const StoryEntry& entry : read->entries) {
            if (const auto photo = photoOf(entry)) {
                photos.push_back(*photo);
            }
        }
    }
    return photos;
}

} // namespace ts2::content
