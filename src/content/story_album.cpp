#include "content/story_album.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdio>
#include <fstream>
#include <system_error>

namespace ts2::content {

namespace {

// The game's albums are a few KB with a handful of pages. These limits keep a broken file from
// taking much memory.
constexpr std::uintmax_t kMaxBytes = 1 << 20;
constexpr std::size_t kMaxPages = 256;

// The text between <tag> and </tag> from `from`, without a CDATA wrapper, and where it ends.
std::pair<std::string_view, std::size_t> element(std::string_view xml, std::string_view tag, std::size_t from, std::size_t until) {
    const std::string open = "<" + std::string(tag) + ">", close = "</" + std::string(tag) + ">";
    const std::size_t start = xml.find(open, from);
    if (start == std::string_view::npos || start >= until) {
        return {{}, std::string_view::npos};
    }
    const std::size_t end = xml.find(close, start);
    if (end == std::string_view::npos || end > until) {
        return {{}, std::string_view::npos};
    }
    std::string_view text = xml.substr(start + open.size(), end - start - open.size());
    constexpr std::string_view kCdataOpen = "<![CDATA[", kCdataClose = "]]>";
    if (text.starts_with(kCdataOpen) && text.ends_with(kCdataClose)) {
        text = text.substr(kCdataOpen.size(), text.size() - kCdataOpen.size() - kCdataClose.size());
    }
    return {text, end + close.size()};
}

bool plainFileName(std::string_view name) {
    return !name.empty() && name.size() < 128 && name.find_first_of("/\\:") == std::string_view::npos &&
           name.find('\0') == std::string_view::npos && name != "." && name != "..";
}

std::uint32_t hexNumber(std::string_view text) {
    if (text.starts_with("0x") || text.starts_with("0X")) {
        text.remove_prefix(2);
    }
    std::uint32_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value, 16);
    return error == std::errc{} && end == text.data() + text.size() ? value : 0;
}

} // namespace

std::vector<StoryPage> parseStoryAlbum(std::string_view xml, const std::filesystem::path& folder) {
    std::vector<StoryPage> pages;
    std::size_t at = 0;
    while (pages.size() < kMaxPages) {
        const std::size_t start = xml.find("<Entry>", at);
        if (start == std::string_view::npos) {
            break;
        }
        const std::size_t end = xml.find("</Entry>", start);
        if (end == std::string_view::npos) {
            break;
        }
        at = end;
        const auto snapshot = element(xml, "Snapshot", start, end).first;
        if (!plainFileName(snapshot)) {
            continue;
        }
        StoryPage page;
        page.picture = folder / std::filesystem::path(std::u8string(snapshot.begin(), snapshot.end()));
        page.text = std::string(element(xml, "Text", start, end).first);
        page.textResource = hexNumber(element(xml, "TextResourceId", start, end).first);
        pages.push_back(std::move(page));
    }
    return pages;
}

std::vector<StoryPage> readStoryAlbum(const std::filesystem::path& neighborhoodFolder, std::int32_t neighborhood) {
    char name[32];
    std::snprintf(name, sizeof name, "webentry_%08x.xml", static_cast<unsigned>(neighborhood));
    const std::filesystem::path folder = neighborhoodFolder / "Storytelling";
    // Found by name with case ignored, as Windows finds it.
    std::error_code error;
    std::filesystem::path file;
    for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
        const std::u8string u8 = it->path().filename().u8string();
        std::string found(u8.begin(), u8.end());
        std::transform(found.begin(), found.end(), found.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (found == name) {
            file = it->path();
            break;
        }
    }
    if (file.empty()) {
        return {};
    }
    const std::uintmax_t size = std::filesystem::file_size(file, error);
    if (error || size > kMaxBytes) {
        return {};
    }
    std::ifstream in(file, std::ios::binary);
    std::string text(static_cast<std::size_t>(size), '\0');
    if (!in.read(text.data(), static_cast<std::streamsize>(text.size()))) {
        return {};
    }
    return parseStoryAlbum(text, folder);
}

std::vector<std::filesystem::path> storyAlbumFiles(const std::filesystem::path& folder, const std::vector<std::uint32_t>& albums) {
    std::vector<std::filesystem::path> files;
    std::error_code error;
    for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
        const std::u8string u8 = it->path().filename().u8string();
        std::string name(u8.begin(), u8.end());
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        for (const std::uint32_t album : albums) {
            if (album == 0) {
                continue;
            }
            char entry[32], snapshot[32], thumbnail[32];
            std::snprintf(entry, sizeof entry, "webentry_%08x.xml", album);
            std::snprintf(snapshot, sizeof snapshot, "snapshot_%08x_", album);
            std::snprintf(thumbnail, sizeof thumbnail, "thumbnail_%08x_", album);
            const bool picture = (name.starts_with(snapshot) || name.starts_with(thumbnail)) && name.ends_with(".jpg");
            if (name == entry || picture) {
                files.push_back(it->path());
                break;
            }
        }
    }
    std::sort(files.begin(), files.end());
    return files;
}

} // namespace ts2::content
