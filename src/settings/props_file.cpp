#include "settings/props_file.hpp"

#include "diag/log.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <system_error>

namespace ts2::settings {

using namespace props;

namespace {

// The element names and type ids the game writes for true or false settings and for numbers.
constexpr std::string_view kBoolElement = "AnyBoolean", kBoolType = "0xcba908e1";
constexpr std::string_view kNumberElement = "AnyUint32", kNumberType = "0xeb61e4f7";
constexpr std::string_view kStringElement = "AnyString", kStringType = "0x0b8bea18";

// Where a setting's value lies in the file's text: from past its opening tag to its closing tag.
std::optional<std::pair<std::size_t, std::size_t>> findSetting(std::string_view xml, std::string_view key) {
    const std::string needle = " key=\"" + std::string(key) + "\"";
    for (std::size_t at = xml.find(needle); at != std::string_view::npos; at = xml.find(needle, at + 1)) {
        const std::size_t open = xml.rfind('<', at);
        const std::size_t end = xml.find('>', at);
        if (open == std::string_view::npos || end == std::string_view::npos || xml.substr(open, 4) != "<Any" || xml[end - 1] == '/') {
            continue;
        }
        const std::size_t close = xml.find("</", end);
        if (close == std::string_view::npos) {
            return std::nullopt;
        }
        return std::pair{end + 1, close};
    }
    return std::nullopt;
}

// Written as the game writes its lines: two spaces in, ending as the file's other lines end. False
// for a file without a settings list.
bool insertSetting(std::string& xml, std::string_view element, std::string_view type, std::string_view key, std::string_view value) {
    const std::size_t close = xml.rfind(kClosingTag);
    if (close == std::string::npos) {
        return false;
    }
    const std::string name(element);
    const std::string lineEnd = xml.find("\r\n") != std::string::npos ? "\r\n" : "\n";
    xml.insert(close, "  <" + name + " key=\"" + std::string(key) + "\" type=\"" + std::string(type) + "\">" + std::string(value) + "</" + name + ">" + lineEnd);
    return true;
}

} // namespace

bool props::plainWord(std::string_view text) {
    return !text.empty() && text.size() <= kMaxText &&
           std::all_of(text.begin(), text.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0; });
}

bool setUserProp(std::string& xml, std::string_view key, std::string_view value, bool isBool) {
    if (!plainWord(key) || !plainWord(!isBool && value.starts_with('-') ? value.substr(1) : value)) {
        return false;
    }
    if (const auto place = findSetting(xml, key)) {
        xml.replace(place->first, place->second - place->first, value);
        return true;
    }
    return insertSetting(xml, isBool ? kBoolElement : kNumberElement, isBool ? kBoolType : kNumberType, key, value);
}

bool setUserString(std::string& xml, std::string_view key, std::string_view value) {
    const auto plainText = [](std::string_view text) {
        return !text.empty() && text.size() <= kMaxText &&
               std::all_of(text.begin(), text.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '.'; });
    };
    if (!plainWord(key) || !plainText(value)) {
        return false;
    }
    if (const auto place = findSetting(xml, key)) {
        const std::size_t open = xml.rfind('<', place->first - 1);
        if (std::string_view(xml).substr(open).starts_with("<" + std::string(kStringElement) + " ")) {
            xml.replace(place->first, place->second - place->first, value);
            return true;
        }
        // Older versions of NeoTS2 wrote the screen size as a number.
        const std::size_t end = xml.find('>', place->second);
        if (end == std::string::npos) {
            return false;
        }
        const std::size_t next = xml.find_first_not_of(" \r\n", end + 1);
        const std::size_t before = xml.find_last_not_of(' ', open == 0 ? 0 : open - 1);
        const std::size_t from = before == std::string::npos ? open : before + 1;
        xml.erase(from, (next == std::string::npos ? xml.size() : next) - from);
        if (next != std::string::npos && xml.compare(from, 2, "</") != 0) {
            xml.insert(from, "  ");
        }
    }
    return insertSetting(xml, kStringElement, kStringType, key, value);
}

bool savePropsFile(const std::filesystem::path& userFolder, const std::string& name, const std::function<bool(std::string&)>& edit) {
    const std::filesystem::path folder = userFolder / "Config";
    const std::filesystem::path file = folder / name;
    std::error_code error;
    std::string text;
    if (std::filesystem::exists(file, error)) {
        const std::uintmax_t size = std::filesystem::file_size(file, error);
        if (error || size > kMaxBytes) {
            diag::warnOnce("user options: userProps.xml can't be read, so the options are not saved");
            return false;
        }
        std::ifstream in(file, std::ios::binary);
        text.resize(static_cast<std::size_t>(size));
        if (!in.read(text.data(), static_cast<std::streamsize>(text.size()))) {
            return false;
        }
    } else {
        // A user folder the game hasn't started with yet gets the file's frame as the game writes it.
        std::filesystem::create_directories(folder, error);
        text = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\r\n<cGZPropertySetString>\r\n</cGZPropertySetString>\r\n";
    }
    if (!edit(text)) {
        diag::warnOnce("user options: userProps.xml has no settings list, so the options are not saved");
        return false;
    }
    const std::filesystem::path written = folder / (name + ".neots2-new");
    {
        std::ofstream out(written, std::ios::binary | std::ios::trunc);
        if (!out.write(text.data(), static_cast<std::streamsize>(text.size())) || !out.flush()) {
            return false;
        }
    }
    std::filesystem::rename(written, file, error);
    if (error) {
        std::filesystem::remove(written, error);
        diag::warnOnce("user options: userProps.xml can't be replaced, so the options are not saved");
        return false;
    }
    return true;
}

namespace {

bool setAll(std::string& text, const std::map<std::string, std::pair<std::string, bool>>& settings) {
    for (const auto& [key, setting] : settings) {
        if (!setUserProp(text, key, setting.first, setting.second)) {
            return false;
        }
    }
    return true;
}

} // namespace

bool saveUserProps(const std::filesystem::path& userFolder, const std::map<std::string, std::pair<std::string, bool>>& settings) {
    return savePropsFile(userFolder, "userProps.xml", [&](std::string& text) { return setAll(text, settings); });
}

bool saveUserString(const std::filesystem::path& userFolder, std::string_view key, std::string_view value) {
    return savePropsFile(userFolder, "userProps.xml", [&](std::string& text) { return setUserString(text, key, value); });
}

bool saveNeoProps(const std::filesystem::path& userFolder, const std::map<std::string, std::pair<std::string, bool>>& settings) {
    return savePropsFile(userFolder, "neots2Props.xml", [&](std::string& text) { return setAll(text, settings); });
}

bool saveNeoString(const std::filesystem::path& userFolder, std::string_view key, std::string_view value) {
    return savePropsFile(userFolder, "neots2Props.xml", [&](std::string& text) { return setUserString(text, key, value); });
}

std::optional<bool> UserProps::flag(std::string_view key) const {
    const auto it = values.find(std::string(key));
    if (it == values.end()) {
        return std::nullopt;
    }
    if (it->second == "true") {
        return true;
    }
    if (it->second == "false") {
        return false;
    }
    return std::nullopt;
}

UserProps parseUserProps(std::string_view xml) {
    // Each setting is one element, <AnyBoolean key="name" type="0x...">value</AnyBoolean>. Lists
    // hold <Element> children instead of a value and are skipped.
    constexpr std::string_view kKey = " key=\"";
    UserProps props;
    std::size_t at = 0;
    while (props.values.size() < kMaxSettings) {
        const std::size_t open = xml.find("<Any", at);
        if (open == std::string_view::npos) {
            break;
        }
        const std::size_t end = xml.find('>', open);
        if (end == std::string_view::npos) {
            break;
        }
        at = end + 1;
        const std::string_view tag = xml.substr(open, end - open);
        const std::size_t keyAt = tag.find(kKey);
        if (keyAt == std::string_view::npos || tag.back() == '/') {
            continue;
        }
        const std::size_t keyStart = keyAt + kKey.size();
        const std::size_t keyEnd = tag.find('"', keyStart);
        const std::size_t close = xml.find('<', at);
        if (keyEnd == std::string_view::npos || close == std::string_view::npos || xml.substr(close, 2) != "</") {
            continue;
        }
        const std::string_view key = tag.substr(keyStart, keyEnd - keyStart);
        const std::string_view value = xml.substr(at, close - at);
        if (!key.empty() && key.size() <= kMaxText && value.size() <= kMaxText) {
            props.values.insert_or_assign(std::string(key), std::string(value));
        }
        at = close;
    }
    return props;
}

UserProps readPropsFile(const std::filesystem::path& file) {
    std::error_code error;
    const std::uintmax_t size = std::filesystem::file_size(file, error);
    if (error) {
        return {};
    }
    if (size > kMaxBytes) {
        diag::warnOnce("user options: " + file.filename().string() + " is larger than 1 MB and is left out");
        return {};
    }
    std::ifstream in(file, std::ios::binary);
    std::string text(static_cast<std::size_t>(size), '\0');
    if (!in.read(text.data(), static_cast<std::streamsize>(text.size()))) {
        return {};
    }
    return parseUserProps(text);
}

UserProps readNeoProps(const std::filesystem::path& userFolder) {
    return readPropsFile(userFolder / "Config" / "neots2Props.xml");
}

UserProps readUserProps(const std::filesystem::path& userFolder) { return readPropsFile(userFolder / "Config" / "userProps.xml"); }

} // namespace ts2::settings
