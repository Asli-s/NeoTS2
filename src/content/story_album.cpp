#include "content/story_album.hpp"

#include "content/neighborhood.hpp"
#include "diag/log.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdio>
#include <format>
#include <fstream>
#include <map>
#include <optional>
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

std::string lowerName(const std::filesystem::path& path) {
    const std::u8string u8 = path.filename().u8string();
    std::string name(u8.begin(), u8.end());
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return name;
}

std::optional<std::uint32_t> hexField(std::string_view name, std::size_t at) {
    if (name.size() < at + 8) {
        return std::nullopt;
    }
    std::uint32_t value = 0;
    const char* first = name.data() + at;
    const auto [end, error] = std::from_chars(first, first + 8, value, 16);
    return error == std::errc{} && end == first + 8 ? std::optional(value) : std::nullopt;
}

// A story picture's album and picture numbers from its name, snapshot_<album>_<picture>.jpg or
// thumbnail_<album>_<picture>.jpg in lower case.
std::optional<std::pair<std::uint32_t, std::uint32_t>> pictureNumbers(std::string_view name, std::string_view kind) {
    if (name.size() != kind.size() + 21 || !name.starts_with(kind) || name[kind.size() + 8] != '_' || !name.ends_with(".jpg")) {
        return std::nullopt;
    }
    const auto album = hexField(name, kind.size());
    const auto picture = hexField(name, kind.size() + 9);
    return album && picture ? std::optional(std::pair(*album, *picture)) : std::nullopt;
}

bool importAlbum(const std::filesystem::path& folder, std::uint32_t to) {
    std::error_code error;
    // The game takes only the first album it finds.
    std::filesystem::path shipped;
    std::uint32_t from = 0;
    for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
        const std::string name = lowerName(it->path());
        if (name.size() == 23 && name.starts_with("webentry_") && name.ends_with(".album")) {
            if (const auto n = hexField(name, 9)) {
                shipped = it->path();
                from = *n;
                break;
            }
        }
    }
    if (shipped.empty()) {
        return false;
    }
    const std::uintmax_t size = std::filesystem::file_size(shipped, error);
    if (error || size > kMaxBytes) {
        diag::warning("a shipped story album is too large to take: " + diag::utf8(shipped.filename()));
        return false;
    }
    char entryName[32];
    std::snprintf(entryName, sizeof entryName, "webentry_%08x.xml", to);
    const std::filesystem::path entry = folder / entryName;
    if (std::filesystem::exists(entry, error)) {
        diag::warning("a shipped story album is left as it is, as its new name is taken: " + diag::utf8(entry.filename()));
        return false;
    }
    std::ifstream in(shipped, std::ios::binary);
    std::string text(static_cast<std::size_t>(size), '\0');
    if (!in.read(text.data(), static_cast<std::streamsize>(text.size()))) {
        return false;
    }
    in.close();
    std::filesystem::rename(shipped, entry, error);
    if (error) {
        diag::warning("a shipped story album can't be renamed: " + error.message());
        return false;
    }
    std::vector<std::pair<std::filesystem::path, std::string>> pictures;
    for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
        const std::string name = lowerName(it->path());
        for (const std::string_view kind : {std::string_view("snapshot_"), std::string_view("thumbnail_")}) {
            if (const auto numbers = pictureNumbers(name, kind); numbers && numbers->first == from) {
                char newName[48];
                std::snprintf(newName, sizeof newName, "%.*s%08x_%08x.jpg", static_cast<int>(kind.size()), kind.data(), to, numbers->second);
                pictures.emplace_back(it->path(), newName);
            }
        }
    }
    std::map<std::string, std::string> renamed;
    for (const auto& [path, newName] : pictures) {
        std::error_code renameError;
        std::filesystem::rename(path, folder / newName, renameError);
        if (renameError) {
            diag::warning("a story picture can't be renamed: " + diag::utf8(path.filename()));
            continue;
        }
        renamed.emplace(diag::utf8(path.filename()), newName);
    }
    // The game writes the entry file again line by line, each line ending in CR LF.
    const std::string oldId = std::format("<ID>0x{:08x}</ID>", from), newId = std::format("<ID>0x{:08x}</ID>", to);
    std::string out;
    out.reserve(text.size() + 2);
    for (std::size_t at = 0; at < text.size();) {
        std::size_t end = text.find('\n', at);
        end = end == std::string::npos ? text.size() : end;
        std::string line = text.substr(at, end - at);
        at = end + 1;
        if (line.ends_with('\r')) {
            line.pop_back();
        }
        for (const auto& [before, after] : renamed) {
            for (std::size_t found = line.find(before); found != std::string::npos; found = line.find(before, found + after.size())) {
                line.replace(found, before.size(), after);
            }
        }
        if (const std::size_t found = line.find(oldId); found != std::string::npos) {
            line.replace(found, oldId.size(), newId);
        }
        out += line;
        out += "\r\n";
    }
    // Written beside the entry file and then put in its place, so a full disk can't lose the album.
    std::filesystem::path written = entry;
    written += ".new";
    std::ofstream file(written, std::ios::binary | std::ios::trunc);
    file.write(out.data(), static_cast<std::streamsize>(out.size()));
    file.close();
    if (file) {
        std::filesystem::rename(written, entry, error);
    }
    if (!file || error) {
        diag::warning("a story album's entry file can't be written: " + diag::utf8(entry.filename()));
        std::filesystem::remove(written, error);
        return false;
    }
    return true;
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

int importShippedStoryAlbums(const std::filesystem::path& neighborhoods) {
    constexpr std::int32_t kPrimary = 1;
    int imported = 0;
    for (const auto& record : neighborhoodRecords(neighborhoods)) {
        if (record.type != kPrimary || record.prefix == "Tutorial" || !plainFileName(record.prefix)) {
            continue;
        }
        try {
            if (importAlbum(neighborhoods / std::filesystem::path(std::u8string(record.prefix.begin(), record.prefix.end())) / "Storytelling",
                            static_cast<std::uint32_t>(record.id))) {
                ++imported;
            }
        } catch (const std::exception& ex) {
            diag::warning("a shipped story album can't be taken: " + std::string(ex.what()));
        }
    }
    return imported;
}

} // namespace ts2::content
