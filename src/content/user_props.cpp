#include "content/user_props.hpp"

#include "content/install.hpp"
#include "diag/log.hpp"
#include "parse_float.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <climits>
#include <cmath>
#include <fstream>
#include <iterator>
#include <system_error>

namespace ts2::content {

namespace {

// The most buttons a settings group has in the game's panels is 5. More than this is a broken caption.
constexpr std::size_t kMaxOptionValues = 16;

using namespace settings::props;
using settings::savePropsFile;

bool sameWord(std::string_view a, std::string_view b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](char x, char y) {
        return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
    });
}

std::optional<long long> number(std::string_view text) {
    long long value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size()) {
        return std::nullopt;
    }
    return value;
}

} // namespace

std::string OptionControl::savedKey() const { return kind == Kind::RadioOption ? "option" + key : key; }

std::string OptionControl::savedValue(std::size_t button) const {
    if (button < 1 || button > values.size()) {
        return {};
    }
    const std::string& value = values[button - 1];
    if (kind == Kind::Radio && isBool) {
        return value == "0" ? "false" : "true";
    }
    return value;
}

std::optional<std::size_t> OptionControl::buttonFor(std::string_view saved) const {
    for (std::size_t button = 1; button <= values.size(); ++button) {
        if (kind == Kind::Radio && isBool) {
            if (saved == savedValue(button)) {
                return button;
            }
        } else if (const auto a = number(saved), b = number(values[button - 1]); a && b && *a == *b) {
            return button;
        }
    }
    return std::nullopt;
}

std::optional<OptionControl> parseOptionCaption(std::string_view caption) {
    std::vector<std::string_view> parts;
    while (parts.size() <= kMaxOptionValues + 3) {
        const std::size_t colon = caption.find(':');
        parts.push_back(caption.substr(0, colon));
        if (colon == std::string_view::npos) {
            break;
        }
        caption.remove_prefix(colon + 1);
    }
    if (parts.size() < 4 || parts.size() > kMaxOptionValues + 3) {
        return std::nullopt;
    }
    OptionControl control;
    // The game compares the kind and type without minding case. The panels write "radioOption".
    if (sameWord(parts[0], "radio")) {
        control.kind = OptionControl::Kind::Radio;
    } else if (sameWord(parts[0], "radiooption")) {
        control.kind = OptionControl::Kind::RadioOption;
    } else if (sameWord(parts[0], "slider")) {
        control.kind = OptionControl::Kind::Slider;
    } else {
        return std::nullopt;
    }
    if (sameWord(parts[2], "bool")) {
        control.isBool = true;
    } else if (!sameWord(parts[2], "int")) {
        return std::nullopt;
    }
    if (!plainWord(parts[1])) {
        return std::nullopt;
    }
    control.key = parts[1];
    for (std::size_t i = 3; i < parts.size(); ++i) {
        if (!plainWord(parts[i]) || !number(parts[i])) {
            return std::nullopt;
        }
        control.values.emplace_back(parts[i]);
    }
    return control;
}

namespace {

constexpr std::string_view kSetElement = "AnyStringSet", kSetType = "0xad9a861e";

bool plainName(std::string_view text) {
    return !text.empty() && text.size() <= kMaxText &&
           std::all_of(text.begin(), text.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; });
}

// Where a list's opening tag lies: from its '<' to past its '>'.
std::optional<std::pair<std::size_t, std::size_t>> findSetTag(std::string_view xml, std::string_view key) {
    const std::string open = "<" + std::string(kSetElement) + " key=\"" + std::string(key) + "\"";
    const std::size_t at = xml.find(open);
    if (at == std::string_view::npos) {
        return std::nullopt;
    }
    const std::size_t end = xml.find('>', at);
    if (end == std::string_view::npos) {
        return std::nullopt;
    }
    return std::pair{at, end + 1};
}

} // namespace

std::vector<std::string> stringSet(std::string_view xml, std::string_view key) {
    std::vector<std::string> names;
    const auto tag = findSetTag(xml, key);
    if (!tag || xml[tag->second - 2] == '/') {
        return names;
    }
    const std::size_t close = xml.find("</" + std::string(kSetElement) + ">", tag->second);
    if (close == std::string_view::npos) {
        return names;
    }
    constexpr std::string_view kOpen = "<Element>", kClose = "</Element>";
    for (std::size_t at = xml.find(kOpen, tag->second); at < close && names.size() < kMaxSettings; at = xml.find(kOpen, at)) {
        const std::size_t start = at + kOpen.size();
        const std::size_t end = xml.find(kClose, start);
        if (end == std::string_view::npos || end > close || end - start > kMaxText) {
            break;
        }
        names.emplace_back(xml.substr(start, end - start));
        at = end;
    }
    return names;
}

bool addToStringSet(std::string& xml, std::string_view key, std::string_view name) {
    if (!plainWord(key) || !plainName(name)) {
        return false;
    }
    const std::string lineEnd = xml.find("\r\n") != std::string::npos ? "\r\n" : "\n";
    const std::string element = "    <Element>" + std::string(name) + "</Element>" + lineEnd;
    const std::string setClose = "  </" + std::string(kSetElement) + ">";
    const auto tag = findSetTag(xml, key);
    if (!tag) {
        const std::size_t close = xml.rfind(kClosingTag);
        if (close == std::string::npos) {
            return false;
        }
        xml.insert(close, "  <" + std::string(kSetElement) + " key=\"" + std::string(key) + "\" type=\"" + std::string(kSetType) + "\">" +
                              lineEnd + element + setClose + lineEnd);
        return true;
    }
    if (xml[tag->second - 2] == '/') {
        // An empty list is written as one tag ending "/>".
        xml.replace(tag->second - 2, 2, ">" + lineEnd + element + setClose);
        return true;
    }
    const std::size_t close = xml.find("</" + std::string(kSetElement) + ">", tag->second);
    if (close == std::string::npos) {
        return false;
    }
    const std::size_t lineStart = xml.rfind('\n', close);
    xml.insert(lineStart == std::string::npos || lineStart < tag->second ? close : lineStart + 1, element);
    return true;
}

void removeFromStringSet(std::string& xml, std::string_view key, std::string_view name) {
    const auto tag = findSetTag(xml, key);
    if (!tag || xml[tag->second - 2] == '/') {
        return;
    }
    const std::string element = "<Element>" + std::string(name) + "</Element>", close = "</" + std::string(kSetElement) + ">";
    const std::size_t at = xml.find(element, tag->second);
    std::size_t end = xml.find(close, tag->second);
    if (at == std::string::npos || end == std::string::npos || at > end) {
        return;
    }
    const std::size_t from = xml.find_last_not_of(" \t\r\n", at - 1) + 1;
    xml.erase(from, at + element.size() - from);
    if (stringSet(xml, key).empty()) {
        // An empty list is written as one tag ending "/>".
        end = xml.find(close, tag->second);
        xml.replace(tag->second - 1, end + close.size() - (tag->second - 1), "/>");
    }
}

std::vector<std::string> readUserStringSet(const std::filesystem::path& userFolder, std::string_view key) {
    const std::filesystem::path file = userFolder / "Config" / "userProps.xml";
    std::error_code error;
    const std::uintmax_t size = std::filesystem::file_size(file, error);
    if (error || size > kMaxBytes) {
        return {};
    }
    std::ifstream in(file, std::ios::binary);
    std::string text(static_cast<std::size_t>(size), '\0');
    if (!in.read(text.data(), static_cast<std::streamsize>(text.size()))) {
        return {};
    }
    return stringSet(text, key);
}

bool saveToUserStringSet(const std::filesystem::path& userFolder, std::string_view key, std::string_view name) {
    return savePropsFile(userFolder, "userProps.xml", [&](std::string& text) { return addToStringSet(text, key, name); });
}

bool forgetVisitedNeighborhoods(const std::filesystem::path& userFolder, const std::vector<std::string>& names) {
    std::error_code error;
    if (!std::filesystem::exists(userFolder / "Config" / "userProps.xml", error)) {
        return true;
    }
    const std::string base = "visitedNeighborhoods";
    std::vector<std::string> lists{base, base + "NoCollege", base + "NoDowntown"};
    constexpr int kLastPack = 31;
    for (int pack = 1; pack <= kLastPack; ++pack) {
        lists.push_back(base + "NoNeighborhoodForEP" + std::to_string(pack));
    }
    return savePropsFile(userFolder, "userProps.xml", [&](std::string& text) {
        for (const auto& list : lists) {
            for (const auto& name : names) {
                removeFromStringSet(text, list, name);
            }
        }
        return true;
    });
}

PagodaTuning pagodaTuning(const UserProps& props) {
    auto number = [&](const char* key) -> std::optional<float> {
        const auto it = props.values.find(key);
        if (it == props.values.end()) {
            return std::nullopt;
        }
        const auto v = parseFloat(it->second);
        constexpr float kMost = 64;
        if (!v || !(std::abs(*v) <= kMost)) {
            return std::nullopt;
        }
        return v;
    };
    PagodaTuning t;
    t.slopeControlY = number("pagodaSlopeControlY").value_or(t.slopeControlY);
    t.eaveX = number("pagodaEaveX");
    t.eaveY = number("pagodaEaveY");
    t.diagonalEaveX = number("diagonalPagodaEaveX");
    t.diagonalEaveY = number("diagonalPagodaEaveY");
    return t;
}

float tvVolume(const std::filesystem::path& install) {
    const auto file = newestDataFile(findProducts(install), "Res/Config/globalProps.xml");
    if (!file) {
        return 1;
    }
    const UserProps props = readPropsFile(*file);
    const auto it = props.values.find("tvVolume");
    const auto value = it != props.values.end() ? parseFloat(it->second) : std::nullopt;
    return value && std::isfinite(*value) ? std::clamp(*value, 0.0f, 1.0f) : 1.0f;
}

namespace {

// A Graphics Rules line's words, split at spaces and tabs. Text after # is a comment.
std::vector<std::string_view> words(std::string_view line) {
    if (const std::size_t hash = line.find('#'); hash != std::string_view::npos) {
        line = line.substr(0, hash);
    }
    std::vector<std::string_view> out;
    std::size_t at = 0;
    while (at < line.size() && out.size() < 8) {
        const std::size_t start = line.find_first_not_of(" \t\r", at);
        if (start == std::string_view::npos) {
            break;
        }
        const std::size_t end = line.find_first_of(" \t\r", start);
        out.push_back(line.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start));
        at = end == std::string_view::npos ? line.size() : end;
    }
    return out;
}

} // namespace

std::map<std::string, std::string> graphicsOptionProps(std::string_view rules, std::string_view option, int setting) {
    std::map<std::string, std::string> variables;
    std::map<std::string, std::string> props;
    bool inOption = false, inSetting = false;
    std::size_t at = 0;
    while (at < rules.size()) {
        const std::size_t end = rules.find('\n', at);
        const auto w = words(rules.substr(at, end == std::string_view::npos ? std::string_view::npos : end - at));
        at = end == std::string_view::npos ? rules.size() : end + 1;
        if (w.size() >= 3 && w[0] == "seti") {
            variables.insert_or_assign(std::string(w[1]), std::string(w[2]));
        } else if (w.size() >= 2 && w[0] == "option") {
            inOption = w[1] == option;
            inSetting = false;
        } else if (!w.empty() && w[0] == "end") {
            if (inOption) {
                break;
            }
        } else if (inOption && w.size() >= 2 && w[0] == "setting") {
            std::string_view name = w[1];
            std::string value(name);
            if (name.starts_with('$')) {
                const auto it = variables.find(std::string(name.substr(1)));
                value = it == variables.end() ? std::string() : it->second;
            }
            inSetting = number(value) == setting;
        } else if (inOption && inSetting && w.size() >= 3 && w[0].ends_with("Prop")) {
            props.insert_or_assign(std::string(w[1]), std::string(w[2]));
        }
    }
    return props;
}

std::string readGraphicsRules(const std::filesystem::path& install) {
    const auto file = newestDataFile(findProducts(install), "Res/Config/Graphics Rules.sgr");
    std::error_code error;
    if (!file || std::filesystem::file_size(*file, error) > kMaxBytes || error) {
        return {};
    }
    std::ifstream in(*file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

std::optional<std::string> savedOptionProp(const UserProps& saved, std::string_view rules, std::string_view option, std::string_view prop) {
    const auto it = saved.values.find("option" + std::string(option));
    if (it == saved.values.end()) {
        return std::nullopt;
    }
    const auto setting = number(it->second);
    if (!setting || *setting < INT_MIN || *setting > INT_MAX) {
        return std::nullopt;
    }
    const auto props = graphicsOptionProps(rules, option, static_cast<int>(*setting));
    const auto value = props.find(std::string(prop));
    return value == props.end() ? std::nullopt : std::optional(value->second);
}

} // namespace ts2::content
