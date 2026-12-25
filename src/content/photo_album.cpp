#include "content/photo_album.hpp"

#include "diag/log.hpp"
#include "formats/image.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <chrono>
#include <ctime>
#include <format>
#include <fstream>
#include <iterator>
#include <string_view>
#include <system_error>
#include <utility>

namespace ts2::content {
namespace {

// The game's albums are a few KB. The limits keep a broken file or folder from taking much memory.
constexpr std::uintmax_t kMaxAlbumBytes = 1 << 20;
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

// The photo a file name of this kind names, with case ignored.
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

std::filesystem::path entryFile(const std::filesystem::path& storytelling, std::uint32_t album) {
    return storytelling / std::format("webentry_{:08x}.xml", album);
}

// Text kept as it is. The end mark of such a part can't stand inside it, so it is split over two.
std::string verbatim(std::string_view text) {
    std::string out = "<![CDATA[";
    for (std::size_t at = 0; at < text.size();) {
        const std::size_t end = text.find("]]>", at);
        out += text.substr(at, end == std::string_view::npos ? end : end + 2 - at);
        if (end == std::string_view::npos) {
            break;
        }
        out += "]]><![CDATA[";
        at = end + 2;
    }
    return out + "]]>";
}

// The local date and time, its numbers without leading zeros.
std::string timeStamp() {
    const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    return std::format("{}/{}/{} {}:{}:{}", local.tm_mon + 1, local.tm_mday, local.tm_year + 1900, local.tm_hour, local.tm_min, local.tm_sec);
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

std::optional<tga::Pixels> readPhoto(const std::filesystem::path& file) {
    constexpr std::uintmax_t kMaxBytes = 1 << 24;
    std::error_code error;
    const std::uintmax_t size = std::filesystem::file_size(file, error);
    if (error || size == 0 || size > kMaxBytes) {
        return std::nullopt;
    }
    std::ifstream in(file, std::ios::binary);
    const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    return image::decode(bytes);
}

std::vector<AlbumPhoto> cameraPhotos(const std::filesystem::path& storytelling, std::uint32_t album) {
    std::vector<std::pair<std::filesystem::file_time_type, AlbumPhoto>> found;
    std::error_code error;
    for (std::filesystem::directory_iterator it(storytelling, error), end; !error && it != end && found.size() < kMaxPhotos; it.increment(error)) {
        const std::u8string name = it->path().filename().u8string();
        const auto photo = photoNamed(std::string(name.begin(), name.end()), kThumbnail);
        if (photo && photo->place != 0 && photo->album == album) {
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

bool writePhotoAlbum(const std::filesystem::path& storytelling, const PhotoAlbum& album) {
    std::string out = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\r\n<StoryCreator>\r\n  <ExchangeMetadata>\r\n    <Album>\r\n";
    const auto line = [&out](int depth, std::string_view tag, const std::string& value) {
        out += std::format("{:{}}<{}>{}</{}>\r\n", "", depth, tag, value, tag);
    };
    line(6, "ID", std::format("0x{:08x}", album.number));
    line(6, "FamilyName", verbatim(album.familyName));
    line(6, "FamilyId", std::to_string(album.family));
    line(6, "LinkName", "");
    line(6, "NeighborhoodName", verbatim(album.neighborhoodName));
    line(6, "LotID", std::format("0x{:08x}", album.lot));
    line(6, "LotName", verbatim(album.lotName));
    line(6, "Title", verbatim(album.title));
    line(6, "Style", "Album");
    const std::string now = timeStamp();
    for (const AlbumPhoto& photo : album.photos) {
        out += "      <Entry>\r\n";
        line(8, "Title", verbatim({}));
        line(8, "ThumbnailFilename", fileName(photo, kThumbnail));
        line(8, "Snapshot", fileName(photo, kPicture));
        line(8, "Text", verbatim({}));
        line(8, "TextResourceId", "0x00000000");  // no text, leakcheck: ok
        line(8, "TimeStamp", now);
        out += "      </Entry>\r\n";
    }
    out += "      <KeywordList/>\r\n";
    line(6, "UploadDescription", verbatim({}));
    out += "    </Album>\r\n  </ExchangeMetadata>\r\n</StoryCreator>";

    std::error_code error;
    std::filesystem::create_directories(storytelling, error);
    const auto file = entryFile(storytelling, album.number);
    std::ofstream to(file, std::ios::binary | std::ios::trunc);
    to.write(out.data(), static_cast<std::streamsize>(out.size()));
    to.close();
    if (!to.fail()) {
        return true;
    }
    diag::warning("photo album: can't be written: " + diag::utf8(file.filename()));
    std::filesystem::remove(file, error);
    return false;
}

std::vector<AlbumPhoto> readPhotoAlbum(const std::filesystem::path& storytelling, std::uint32_t album) {
    const auto file = entryFile(storytelling, album);
    std::error_code error;
    const std::uintmax_t size = std::filesystem::file_size(file, error);
    if (error || size == 0 || size > kMaxAlbumBytes) {
        return {};
    }
    std::string xml(static_cast<std::size_t>(size), '\0');
    if (!std::ifstream(file, std::ios::binary).read(xml.data(), static_cast<std::streamsize>(xml.size()))) {
        return {};
    }
    std::vector<AlbumPhoto> photos;
    constexpr std::string_view kOpen = "<Snapshot>", kClose = "</Snapshot>";
    for (std::size_t at = xml.find(kOpen); at != std::string::npos && photos.size() < kMaxPhotos; at = xml.find(kOpen, at)) {
        at += kOpen.size();
        const std::size_t end = xml.find(kClose, at);
        if (end == std::string::npos) {
            break;
        }
        if (const auto photo = photoNamed(xml.substr(at, end - at), kPicture)) {
            photos.push_back(*photo);
        }
    }
    return photos;
}

} // namespace ts2::content
