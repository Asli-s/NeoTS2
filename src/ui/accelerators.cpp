#include "ui/accelerators.hpp"

#include <array>
#include <cctype>
#include <string>
#include <utility>
#include <vector>

namespace ts2::ui {
namespace {

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

std::string_view trimmed(std::string_view s) {
    const auto first = s.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) {
        return {};
    }
    return s.substr(first, s.find_last_not_of(" \t\r\n") - first + 1);
}

std::vector<std::string_view> words(std::string_view s) {
    std::vector<std::string_view> out;
    std::size_t at = 0;
    while (at <= s.size()) {
        const std::size_t end = std::min(s.find(' ', at), s.size());
        if (const auto word = trimmed(s.substr(at, end - at)); !word.empty()) {
            out.push_back(word);
        }
        at = end + 1;
    }
    return out;
}

// A whole word read as a C number with its base from its prefix (0x hex, 0 octal), signed or not.
std::optional<std::int64_t> number(std::string_view s) {
    bool negative = false;
    if (!s.empty() && (s[0] == '-' || s[0] == '+')) {
        negative = s[0] == '-';
        s.remove_prefix(1);
    }
    int base = 10;
    if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        base = 16;
        s.remove_prefix(2);
    } else if (s.size() > 1 && s[0] == '0') {
        base = 8;
        s.remove_prefix(1);
    }
    if (s.empty()) {
        return std::nullopt;
    }
    std::uint64_t value = 0;
    for (const char c : s) {
        const int digit = std::isdigit(static_cast<unsigned char>(c)) ? c - '0'
                          : std::isxdigit(static_cast<unsigned char>(c))
                              ? std::tolower(static_cast<unsigned char>(c)) - 'a' + 10
                              : base;
        if (digit >= base) {
            return std::nullopt;
        }
        // The numbers are 32-bit in the game. Longer ones keep their low bits, as its conversion does.
        value = (value * static_cast<std::uint64_t>(base) + static_cast<std::uint64_t>(digit)) & 0xFFFFFFFFull;
    }
    const auto v = static_cast<std::int64_t>(value);
    return negative ? -v : v;
}

bool digitsOnly(std::string_view s) {
    return !s.empty() && s.find_first_not_of("0123456789") == std::string_view::npos;
}

// The low bits of a number of decimal digits, as the game reads one.
std::uint32_t decimal(std::string_view s) {
    std::uint32_t v = 0;
    for (const char c : s) {
        if (!std::isdigit(static_cast<unsigned char>(c))) {
            break;
        }
        v = v * 10 + static_cast<std::uint32_t>(c - '0');
    }
    return v;
}

// Names found anywhere in the word, tried in this order, so "PageUp" is Page Up and not Up.
constexpr std::array<std::pair<std::string_view, std::uint32_t>, 24> kNamed{{
    {"numlock", 0x90},  {"capslock", 0x14}, {"scrolllock", 0x91}, {"back", 0x08},     {"tab", 0x09},         {"return", 0x0D},
    {"enter", 0x0D},    {"pause", 0x13},    {"break", 0x03},      {"cancel", 0x03},   {"esc", 0x1B},         {"space", 0x20},
    {"pageup", 0x21},   {"pagedown", 0x22}, {"end", 0x23},        {"home", 0x24},     {"left", 0x25},        {"up", 0x26},
    {"right", 0x27},    {"down", 0x28},     {"printscreen", 0x2C}, {"insert", 0x2D},  {"delete", 0x2E},      {"help", 0x2F},
}};

// Punctuation keys by the characters a word starts with, either the key's own or its shifted one.
constexpr std::array<std::pair<std::string_view, std::uint32_t>, 23> kPunctuation{{
    {"`", 0xC0}, {"~", 0xC0}, {"-", 0xBD}, {"_", 0xBD}, {"=", 0xBB}, {"+", 0xBB}, {"[", 0xDB}, {"{", 0xDB},
    {"]", 0xDD}, {"}", 0xDD}, {"\\", 0xDC}, {"|", 0xDC}, {";", 0xBA}, {":", 0xBA}, {"semicolon", 0xBA}, {"'", 0xDE},
    {"\"", 0xDE}, {",", 0xBC}, {"<", 0xBC}, {".", 0xBE}, {">", 0xBE}, {"/", 0xBF}, {"?", 0xBF},
}};

}  // namespace

std::optional<std::uint32_t> virtualKeyOf(std::string_view word) {
    const std::string w = lower(word);
    if (w.size() == 1 && std::isalnum(static_cast<unsigned char>(w[0]))) {
        return static_cast<std::uint32_t>(std::toupper(static_cast<unsigned char>(w[0])));
    }
    if (w.starts_with("0x")) {
        const auto v = number(w);
        return v ? std::optional<std::uint32_t>(static_cast<std::uint32_t>(*v)) : std::nullopt;
    }
    if (digitsOnly(w)) {
        return decimal(w);
    }
    for (const auto& [name, key] : kNamed) {
        if (w.find(name) != std::string::npos) {
            return key;
        }
    }
    for (const auto& [start, key] : kPunctuation) {
        if (w.starts_with(start)) {
            return key;
        }
    }
    if (w.size() >= 2 && w[0] == 'f' && std::isdigit(static_cast<unsigned char>(w[1]))) {
        return 0x6F + decimal(std::string_view(w).substr(1));  // F1 is 0x70
    }
    if (w.find("numpad") != std::string::npos) {
        // The game cuts the first six letters, wherever "numpad" was found.
        const std::string_view rest = std::string_view(w).substr(6);
        if (rest.empty()) {
            return std::nullopt;
        }
        if (std::isdigit(static_cast<unsigned char>(rest[0]))) {
            return 0x60 + decimal(rest);
        }
        for (const auto& [sign, key] : std::array<std::pair<std::string_view, std::uint32_t>, 5>{
                 {{"*", 0x6A}, {"+", 0x6B}, {"-", 0x6D}, {".", 0x6E}, {"/", 0x6F}}}) {
            if (rest.find(sign) != std::string_view::npos) {
                return key;
            }
        }
    }
    return std::nullopt;
}

void Accelerators::add(std::uint32_t code, Binding binding) {
    // A key bound twice keeps its first binding. The cap only guards against a broken file.
    constexpr std::size_t kMostBindings = 65536;
    if (bindings_.size() < kMostBindings) {
        bindings_.emplace(code, binding);
    }
}

Accelerators Accelerators::parse(std::string_view text) {
    Accelerators out;
    std::size_t at = 0;
    while (at < text.size()) {
        const std::size_t end = std::min(text.find('\n', at), text.size());
        std::string_view line = trimmed(text.substr(at, end - at));
        at = end + 1;
        if (line.size() < 2 || line[0] == ';' || line.starts_with("//")) {
            continue;
        }
        const std::size_t firstNumber = line.find("0x");
        const std::size_t equals = line.find('=');
        if (firstNumber == std::string_view::npos || equals == std::string_view::npos) {
            continue;
        }
        // The key itself may be "=": then a second "=" before the command's number ends it.
        std::string_view keys, rest;
        if (const std::size_t second = line.find('=', equals + 1); second != std::string_view::npos && second < firstNumber) {
            keys = line.substr(0, second - 1);
            rest = line.substr(second + 1);
        } else {
            keys = line.substr(0, equals);
            rest = line.substr(equals + 1);
        }
        std::uint32_t key = 0;
        bool shift = false, control = false, alt = false, all = false, released = false;
        for (const std::string_view word : words(keys)) {
            const std::string w = lower(word);
            if (w == "down" && key != 0) {
                released = false;
            } else if (w == "up" && key != 0) {
                released = true;
            } else if (w == "control") {
                control = true;
            } else if (w == "shift") {
                shift = true;
            } else if (w == "alt") {
                alt = true;
            } else if (w == "all") {
                all = true;
            } else if (const auto k = virtualKeyOf(word)) {
                key = *k;
            }
        }
        // A modifier on its own is the key: Control first, then Shift, then Alt.
        if (key == 0) {
            if (control) {
                key = 0x11;
                control = false;
            } else if (shift) {
                key = 0x10;
                shift = false;
            } else if (alt) {
                key = 0x12;
                alt = false;
            } else {
                continue;
            }
        }
        // The command's name in quotes is left out. Of the numbers before it, the first is the
        // command and the second its parameter.
        rest = rest.substr(0, rest.find('"'));
        std::array<std::int64_t, 4> numbers{};
        std::size_t count = 0;
        for (const std::string_view word : words(rest)) {
            if (const auto v = ui::number(word); v && count < numbers.size()) {
                numbers[count++] = *v;
            }
        }
        const Binding binding{static_cast<std::uint32_t>(numbers[0]), static_cast<std::int32_t>(numbers[1])};
        const std::uint32_t code = key | (released ? kRelease : 0);
        if (all) {
            // "all" binds the key with every mix of modifiers.
            for (std::uint32_t mods = 0; mods < 8; ++mods) {
                out.add(code | (mods << 16), binding);
            }
        } else {
            out.add(code | (shift ? kShift : 0) | (control ? kControl : 0) | (alt ? kAlt : 0), binding);
        }
    }
    return out;
}

std::optional<Accelerators::Binding> Accelerators::find(std::uint16_t virtualKey, bool shift, bool control, bool alt, bool released) const {
    const std::uint32_t code =
        virtualKey | (shift ? kShift : 0) | (control ? kControl : 0) | (alt ? kAlt : 0) | (released ? kRelease : 0);
    const auto found = bindings_.find(code);
    return found != bindings_.end() ? std::optional<Binding>(found->second) : std::nullopt;
}

}  // namespace ts2::ui
