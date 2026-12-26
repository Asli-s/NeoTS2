#include "content/story_album.hpp"

#include "content/neighborhood.hpp"
#include "diag/log.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <format>
#include <fstream>
#include <map>
#include <optional>
#include <system_error>

namespace ts2::content {

namespace {

// Larger than an album with the most entries and the longest texts, which keeps a broken file from
// taking much memory.
constexpr std::uintmax_t kMaxBytes = 1 << 26;

constexpr std::string_view kCdataOpen = "<![CDATA[", kCdataClose = "]]>";

std::size_t findMark(std::string_view xml, std::string_view mark, std::size_t from) {
    std::size_t at = xml.find('<', from);
    while (at != std::string_view::npos) {
        const std::string_view rest = xml.substr(at);
        if (rest.starts_with(mark)) {
            return at;
        }
        std::size_t next = at + 1;
        if (rest.starts_with(kCdataOpen)) {
            const std::size_t end = xml.find(kCdataClose, at + kCdataOpen.size());
            if (end == std::string_view::npos) {
                return end;
            }
            next = end + kCdataClose.size();
        }
        at = xml.find('<', next);
    }
    return at;
}

std::pair<std::string_view, std::size_t> element(std::string_view xml, std::string_view tag, std::size_t from, std::size_t until) {
    xml = xml.substr(0, until);
    const std::string open = "<" + std::string(tag) + ">", close = "</" + std::string(tag) + ">";
    const std::size_t start = findMark(xml, open, from);
    if (start == std::string_view::npos) {
        return {{}, std::string_view::npos};
    }
    const std::size_t end = findMark(xml, close, start);
    if (end == std::string_view::npos) {
        return {{}, std::string_view::npos};
    }
    return {xml.substr(start + open.size(), end - start - open.size()), end + close.size()};
}

std::string plainText(std::string_view inside) {
    static constexpr std::pair<std::string_view, char> kEntities[] = {{"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}, {"&apos;", '\''}};
    std::string out;
    while (!inside.empty()) {
        if (inside.starts_with(kCdataOpen)) {
            inside.remove_prefix(kCdataOpen.size());
            const std::size_t end = std::min(inside.find(kCdataClose), inside.size());
            out += inside.substr(0, end);
            inside.remove_prefix(std::min(end + kCdataClose.size(), inside.size()));
            continue;
        }
        const auto entity = std::ranges::find_if(kEntities, [&](const auto& e) { return inside.starts_with(e.first); });
        out += entity != std::end(kEntities) ? entity->second : inside.front();
        inside.remove_prefix(entity != std::end(kEntities) ? entity->first.size() : 1);
    }
    return out;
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

std::string escaped(std::string_view text) {
    std::string out;
    for (const char c : text) {
        out += c == '&' ? "&amp;" : c == '<' ? "&lt;" : c == '>' ? "&gt;" : std::string(1, c);
    }
    return out;
}

// Whether a name from a file can be made a path. Text that isn't UTF-8 can't on Windows.
bool isPathText(std::string_view name) {
    try {
        return !std::filesystem::path(std::u8string(name.begin(), name.end())).empty();
    } catch (const std::system_error&) {
        return false;
    }
}

bool plainFileName(std::string_view name) {
    return !name.empty() && name.size() < 128 && name.find_first_of("/\\:") == std::string_view::npos &&
           name.find('\0') == std::string_view::npos && name != "." && name != ".." && isPathText(name);
}

std::uint32_t hexNumber(std::string_view text) {
    if (text.starts_with("0x") || text.starts_with("0X")) {
        text.remove_prefix(2);
    }
    std::uint32_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value, 16);
    return error == std::errc{} && end == text.data() + text.size() ? value : 0;
}

std::uint32_t decimalNumber(std::string_view text) {
    std::uint32_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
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

bool replaceFile(const std::filesystem::path& file, const std::string& text) {
    std::filesystem::path written = file;
    written += ".new";
    std::ofstream to(written, std::ios::binary | std::ios::trunc);
    to.write(text.data(), static_cast<std::streamsize>(text.size()));
    to.close();
    std::error_code error;
    if (!to.fail()) {
        std::filesystem::rename(written, file, error);
    }
    if (to.fail() || error) {
        std::filesystem::remove(written, error);
        return false;
    }
    return true;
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
    if (!replaceFile(entry, out)) {
        diag::warning("a story album's entry file can't be written: " + diag::utf8(entry.filename()));
        return false;
    }
    return true;
}

std::filesystem::path entryFile(const std::filesystem::path& storytelling, std::uint32_t number) {
    const std::string name = std::format("webentry_{:08x}.xml", number);
    std::error_code error;
    for (std::filesystem::directory_iterator it(storytelling, error), end; !error && it != end; it.increment(error)) {
        if (lowerName(it->path()) == name) {
            return it->path();
        }
    }
    return storytelling / name;
}

std::vector<StoryPage> pagesOf(const StoryAlbum& album, const std::filesystem::path& folder) {
    std::vector<StoryPage> pages;
    for (const StoryEntry& entry : album.entries) {
        pages.push_back({folder / std::filesystem::path(std::u8string(entry.snapshot.begin(), entry.snapshot.end())), entry.text, entry.textResource});
    }
    return pages;
}

} // namespace

StoryAlbum parseAlbum(std::string_view xml) {
    StoryAlbum album;
    const std::size_t entries = std::min(findMark(xml, "<Entry>", 0), xml.size());
    const auto field = [&](std::string_view tag) { return element(xml, tag, 0, entries).first; };
    album.clientEnvironment = field("ClientEnvironment");
    album.number = hexNumber(field("ID"));
    album.familyName = plainText(field("FamilyName"));
    album.family = decimalNumber(field("FamilyId"));
    album.linkName = plainText(field("LinkName"));
    album.neighborhoodName = plainText(field("NeighborhoodName"));
    album.lot = hexNumber(field("LotID"));
    album.lotName = plainText(field("LotName"));
    album.title = plainText(field("Title"));
    album.blog = field("Style") == "Blog";
    std::size_t at = entries < xml.size() ? entries : 0;
    while (true) {
        const std::size_t start = findMark(xml, "<Entry>", at);
        if (start == std::string_view::npos) {
            break;
        }
        const std::size_t end = findMark(xml, "</Entry>", start);
        if (end == std::string_view::npos || album.entries.size() >= kMostAlbumEntries) {
            album.whole = false;
            break;
        }
        at = end;
        const auto part = [&](std::string_view tag) { return element(xml, tag, start, end).first; };
        StoryEntry entry;
        entry.snapshot = plainText(part("Snapshot"));
        if (!plainFileName(entry.snapshot)) {
            album.whole = false;
            continue;
        }
        entry.thumbnail = plainText(part("ThumbnailFilename"));
        if (!plainFileName(entry.thumbnail)) {
            entry.thumbnail.clear();
        }
        entry.title = plainText(part("Title"));
        entry.text = plainText(part("Text"));
        entry.textResource = hexNumber(part("TextResourceId"));
        entry.timeStamp = plainText(part("TimeStamp"));
        album.entries.push_back(std::move(entry));
    }
    while (album.keywords.size() < kMostAlbumEntries) {
        const auto [keyword, end] = element(xml, "Keyword", at, xml.size());
        if (end == std::string_view::npos) {
            break;
        }
        album.keywords.push_back(plainText(keyword));
        at = end;
    }
    album.uploadDescription = plainText(element(xml, "UploadDescription", at, xml.size()).first);
    album.whole = album.whole && findMark(xml, "</Album>", at) != std::string_view::npos;
    return album;
}

std::vector<StoryPage> parseStoryAlbum(std::string_view xml, const std::filesystem::path& folder) {
    return pagesOf(parseAlbum(xml), folder);
}

std::string albumTimeStamp() {
    const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    return std::format("{}/{}/{} {}:{}:{}", local.tm_mon + 1, local.tm_mday, local.tm_year + 1900, local.tm_hour, local.tm_min, local.tm_sec);
}

bool writeAlbum(const std::filesystem::path& storytelling, const StoryAlbum& album) {
    std::string out = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\r\n<StoryCreator>\r\n";
    const auto line = [&out](int depth, std::string_view tag, const std::string& value) {
        out += std::format("{:{}}<{}>{}</{}>\r\n", "", depth, tag, value, tag);
    };
    if (!album.clientEnvironment.empty()) {
        line(2, "ClientEnvironment", album.clientEnvironment);
    }
    out += "  <ExchangeMetadata>\r\n    <Album>\r\n";
    line(6, "ID", std::format("0x{:08x}", album.number));
    line(6, "FamilyName", verbatim(album.familyName));
    line(6, "FamilyId", std::to_string(album.family));
    line(6, "LinkName", album.linkName.empty() ? std::string() : verbatim(album.linkName));
    line(6, "NeighborhoodName", verbatim(album.neighborhoodName));
    line(6, "LotID", std::format("0x{:08x}", album.lot));
    line(6, "LotName", verbatim(album.lotName));
    line(6, "Title", verbatim(album.title));
    line(6, "Style", album.blog ? "Blog" : "Album");
    for (const StoryEntry& entry : album.entries) {
        out += "      <Entry>\r\n";
        line(8, "Title", verbatim(entry.title));
        line(8, "ThumbnailFilename", escaped(entry.thumbnail));
        line(8, "Snapshot", escaped(entry.snapshot));
        line(8, "Text", verbatim(entry.text));
        line(8, "TextResourceId", std::format("0x{:08x}", entry.textResource));
        line(8, "TimeStamp", escaped(entry.timeStamp));
        out += "      </Entry>\r\n";
    }
    if (album.keywords.empty()) {
        out += "      <KeywordList/>\r\n";
    } else {
        out += "      <KeywordList>\r\n";
        for (const std::string& keyword : album.keywords) {
            line(8, "Keyword", verbatim(keyword));
        }
        out += "      </KeywordList>\r\n";
    }
    line(6, "UploadDescription", verbatim(album.uploadDescription));
    out += "    </Album>\r\n  </ExchangeMetadata>\r\n</StoryCreator>";

    std::error_code error;
    std::filesystem::create_directories(storytelling, error);
    const auto file = entryFile(storytelling, album.number);
    if (!replaceFile(file, out)) {
        diag::warning("an album can't be written: " + diag::utf8(file.filename()));
        return false;
    }
    return true;
}

bool keepAlbumCopy(const std::filesystem::path& storytelling, std::uint32_t number) {
    const auto file = entryFile(storytelling, number);
    std::filesystem::path copy = file;
    copy += ".bak";
    std::error_code error;
    std::filesystem::copy_file(file, copy, std::filesystem::copy_options::skip_existing, error);
    return !error;
}

bool hasAlbum(const std::filesystem::path& storytelling, std::uint32_t number) {
    std::error_code error;
    return std::filesystem::exists(entryFile(storytelling, number), error);
}

std::optional<StoryAlbum> readAlbum(const std::filesystem::path& storytelling, std::uint32_t number) {
    const std::filesystem::path file = entryFile(storytelling, number);
    std::error_code error;
    const std::uintmax_t size = std::filesystem::file_size(file, error);
    if (error || size > kMaxBytes) {
        return std::nullopt;
    }
    std::ifstream in(file, std::ios::binary);
    std::string text(static_cast<std::size_t>(size), '\0');
    if (!in.read(text.data(), static_cast<std::streamsize>(text.size())) || findMark(text, "<Album>", 0) == std::string::npos) {
        return std::nullopt;
    }
    StoryAlbum album = parseAlbum(text);
    album.number = number;
    return album;
}

std::vector<StoryPage> readStoryAlbum(const std::filesystem::path& neighborhoodFolder, std::int32_t neighborhood) {
    const std::filesystem::path folder = neighborhoodFolder / "Storytelling";
    const auto album = readAlbum(folder, static_cast<std::uint32_t>(neighborhood));
    return album ? pagesOf(*album, folder) : std::vector<StoryPage>{};
}

std::vector<std::filesystem::path> storyAlbumFiles(const std::filesystem::path& folder, const std::vector<std::uint32_t>& albums) {
    std::vector<std::filesystem::path> files;
    std::error_code error;
    for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
        const std::string name = lowerName(it->path());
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
