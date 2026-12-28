#pragma once

#include <array>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>

namespace ts2::paths {

// A path as UTF-8, for messages and settings. Windows allows names with no UTF-8 form, which give
// a placeholder instead of an exception.
inline std::string utf8Text(const std::filesystem::path& path) {
    try {
        const std::u8string text = path.u8string();
        return std::string(text.begin(), text.end());
    } catch (const std::exception&) {
        return "(a name that can't be shown)";
    }
}

// A path from UTF-8 text. Nullopt for text that isn't valid UTF-8.
inline std::optional<std::filesystem::path> pathFromUtf8(std::string_view text) {
    try {
        return std::filesystem::path(std::u8string(text.begin(), text.end()));
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

// A name as Windows compares it: any letter case, without trailing dots and spaces. A name with no
// UTF-8 form gives an empty string, which matches no real name.
inline std::string foldedName(const std::filesystem::path& name) {
    std::string out;
    try {
        const std::u8string text = name.u8string();
        out.assign(text.begin(), text.end());
    } catch (const std::exception&) {
        return {};
    }
    while (!out.empty() && (out.back() == '.' || out.back() == ' ')) {
        out.pop_back();
    }
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

// As Windows orders file names, for Latin, Greek and Cyrillic letters.
constexpr char16_t windowsCapital(char16_t c) {
    struct Letters {
        char16_t first, last;
        std::uint8_t step;  // 2 where capitals and small letters take turns
        std::int16_t toCapital;
    };
    constexpr std::array<Letters, 28> kLetters{{
        {0x61, 0x7A, 1, -32},    {0xE0, 0xF6, 1, -32},     {0xF8, 0xFE, 1, -32},   {0xFF, 0xFF, 1, 121},
        {0x101, 0x12F, 2, -1},   {0x133, 0x137, 2, -1},    {0x13A, 0x148, 2, -1},  {0x14B, 0x177, 2, -1},
        {0x17A, 0x17E, 2, -1},   {0x1CE, 0x1DC, 2, -1},    {0x1DF, 0x1EF, 2, -1},  {0x1F9, 0x21F, 2, -1},
        {0x223, 0x233, 2, -1},   {0x3AC, 0x3AC, 1, -38},   {0x3AD, 0x3AF, 1, -37}, {0x3B1, 0x3C1, 1, -32},
        {0x3C3, 0x3CB, 1, -32},  {0x3CC, 0x3CC, 1, -64},   {0x3CD, 0x3CE, 1, -63}, {0x430, 0x44F, 1, -32},
        {0x450, 0x45F, 1, -80},  {0x461, 0x481, 2, -1},    {0x48B, 0x4BF, 2, -1},  {0x4C2, 0x4CE, 2, -1},
        {0x4D1, 0x523, 2, -1},   {0x1E01, 0x1E95, 2, -1},  {0x1EA1, 0x1EFF, 2, -1}, {0xFF41, 0xFF5A, 1, -32},
    }};
    for (const Letters& l : kLetters) {
        if (c >= l.first && c <= l.last && (c - l.first) % l.step == 0) {
            return static_cast<char16_t>(c + l.toCapital);
        }
    }
    return c;
}

// Sorts names as Windows lists a folder, so "a_b" comes after "abc". The game opens files in that order.
inline std::u16string listingKey(const std::filesystem::path& name) {
    std::u16string key;
    try {
        key = name.u16string();
    } catch (const std::exception&) {
        // Other systems allow names that aren't valid text.
        for (const auto c : name.native()) {
            key.push_back(static_cast<char16_t>(static_cast<std::make_unsigned_t<std::filesystem::path::value_type>>(c)));
        }
    }
    for (char16_t& c : key) {
        c = windowsCapital(c);
    }
    return key;
}

// True when `inner` is `outer` or lies inside it, as spelled, comparing names as Windows does.
inline bool spelledWithin(const std::filesystem::path& inner, const std::filesystem::path& outer) {
    auto a = inner.begin();
    for (const auto& part : outer) {
        if (part.empty()) {
            continue;  // a trailing separator
        }
        if (a == inner.end() || foldedName(*a) != foldedName(part)) {
            return false;
        }
        ++a;
    }
    return true;
}

} // namespace ts2::paths
