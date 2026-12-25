#pragma once

#include <algorithm>
#include <cctype>
#include <optional>
#include <string_view>

namespace ts2::sim {

inline char lowerCase(char c) {
    return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
}

inline bool sameNoCase(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) { return lowerCase(x) == lowerCase(y); });
}

// A cheat's on/off word. The game's script parser names true and on 1, false and off 0. Other
// spellings, such as numbers, aren't known to work in the game yet.
inline std::optional<bool> boolValue(std::string_view word) {
    if (sameNoCase(word, "true") || sameNoCase(word, "on")) {
        return true;
    }
    if (sameNoCase(word, "false") || sameNoCase(word, "off")) {
        return false;
    }
    return std::nullopt;
}

} // namespace ts2::sim
