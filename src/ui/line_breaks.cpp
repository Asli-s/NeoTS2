#include "ui/line_breaks.hpp"

#include <algorithm>
#include <array>

namespace ts2::ui {

namespace {

// Characters that may not start a line, in rising order.
constexpr std::array<char16_t, 197> kNoStart{
    0x0021, 0x0025, 0x0029, 0x002C, 0x002E, 0x003A, 0x003B, 0x003F, 0x005D, 0x007D, 0x00A8, 0x00B0,
    0x00B1, 0x00B7, 0x00F7, 0x02C7, 0x02C9, 0x02CD, 0x0394, 0x039B, 0x2015, 0x2016, 0x2019, 0x201D,
    0x2025, 0x2026, 0x2027, 0x2030, 0x2032, 0x2033, 0x203B, 0x2103, 0x2190, 0x2191, 0x2192, 0x2196,
    0x2197, 0x2198, 0x2199, 0x221F, 0x2220, 0x2225, 0x222B, 0x2234, 0x2235, 0x2236, 0x2252, 0x2266,
    0x2267, 0x2295, 0x2299, 0x22BF, 0x2502, 0x250C, 0x2514, 0x2518, 0x2524, 0x252C, 0x253C, 0x2551,
    0x2552, 0x2553, 0x2554, 0x2558, 0x2559, 0x255A, 0x255B, 0x255C, 0x255D, 0x2561, 0x2562, 0x2563,
    0x2565, 0x2566, 0x256A, 0x256B, 0x256C, 0x256D, 0x256F, 0x2570, 0x2595, 0x25CB, 0x25CF, 0x25E2,
    0x25E3, 0x25E4, 0x25E5, 0x2606, 0x2640, 0x2642, 0x3001, 0x3002, 0x3003, 0x3005, 0x3008, 0x3009,
    0x300A, 0x300B, 0x300D, 0x300F, 0x3011, 0x3015, 0x3017, 0x301D, 0x3041, 0x3043, 0x3045, 0x3047,
    0x3049, 0x3063, 0x3083, 0x3085, 0x3087, 0x308E, 0x309B, 0x309C, 0x309D, 0x309E, 0x30A1, 0x30A3,
    0x30A5, 0x30A7, 0x30A9, 0x30C3, 0x30E3, 0x30E5, 0x30E7, 0x30EE, 0x30F5, 0x30F6, 0x30FB, 0x30FC,
    0x30FD, 0x30FE, 0x311D, 0x3121, 0x3124, 0xFE31, 0xFE33, 0xFE34, 0xFE35, 0xFE36, 0xFE37, 0xFE38,
    0xFE3D, 0xFE3E, 0xFE3F, 0xFE40, 0xFE4B, 0xFE50, 0xFE51, 0xFE52, 0xFE54, 0xFE56, 0xFE59, 0xFE5A,
    0xFE5B, 0xFE5C, 0xFE5F, 0xFE60, 0xFE62, 0xFE64, 0xFE65, 0xFE69, 0xFE6A, 0xFE6B, 0xFF01, 0xFF02,
    0xFF05, 0xFF07, 0xFF09, 0xFF0C, 0xFF0E, 0xFF1A, 0xFF1B, 0xFF1F, 0xFF3D, 0xFF40, 0xFF5C, 0xFF5D,
    0xFF61, 0xFF63, 0xFF64, 0xFF65, 0xFF67, 0xFF68, 0xFF69, 0xFF6A, 0xFF6B, 0xFF6C, 0xFF6D, 0xFF6E,
    0xFF6F, 0xFF70, 0xFF9E, 0xFF9F, 0xFFE0,
};

// Characters that may not end a line, in rising order.
constexpr std::array<char16_t, 28> kNoEnd{
    0x0024, 0x0028, 0x005B, 0x005C, 0x007B, 0x00A3, 0x00A5, 0x2018, 0x201C, 0x2035, 0x3008, 0x300A,
    0x300C, 0x300E, 0x3010, 0x3014, 0x3016, 0x301D, 0xFE5B, 0xFE5D, 0xFF04, 0xFF08, 0xFF3A, 0xFF3B,
    0xFF5B, 0xFF62, 0xFFE1, 0xFFE5,
};

template <std::size_t N>
bool among(const std::array<char16_t, N>& set, char32_t c) {
    return c <= 0xFFFF && std::binary_search(set.begin(), set.end(), static_cast<char16_t>(c));
}

bool isNewLine(char32_t c) { return c == 0x0A || c == 0x0D || c == 0x85 || c == 0x2028 || c == 0x2029; }

// Chinese and Japanese characters, which a line may break before or after. Hangul is left out.
bool isIdeographic(char32_t c) {
    if ((c >= 0x3130 && c <= 0x318F) || (c >= 0xAC00 && c <= 0xD7A3)) {
        return false;
    }
    return (c >= 0x2E80 && c <= 0xE000) || (c >= 0xF900 && c <= 0xFAFF) || (c >= 0xFE30 && c <= 0xFE4F) || (c >= 0xFF10 && c <= 0xFFEE);
}

// Spaces, hyphens and control characters other than line breaks: a line breaks after a run of them.
bool isBreakAfter(char32_t c) {
    if (c < 0x20) {
        return c != 0x0A && c != 0x0D;
    }
    if (c >= 0x2002 && c <= 0x200B) {
        return true;
    }
    switch (c) {
        case 0x20: case 0x2D: case 0x82: case 0x2010: case 0x2012: case 0x2013: case 0x2014: case 0x2015:
        case 0x203E: case 0x3000: case 0x301C: case 0xFE31: case 0xFE32: case 0xFE58:
            return true;
        default:
            return false;
    }
}

} // namespace

char32_t firstCodePoint(std::string_view text, std::size_t& length) {
    const auto byte = [&](std::size_t i) { return static_cast<unsigned char>(text[i]); };
    length = 1;
    if (text.empty()) {
        return 0xFFFD;
    }
    const unsigned char lead = byte(0);
    if (lead < 0x80) {
        return lead;
    }
    const std::size_t extra = lead >= 0xC2 && lead < 0xE0 ? 1 : lead >= 0xE0 && lead < 0xF0 ? 2 : lead >= 0xF0 && lead < 0xF5 ? 3 : 0;
    if (extra == 0 || text.size() <= extra) {
        return 0xFFFD;
    }
    char32_t c = lead & (0x3F >> extra);
    for (std::size_t i = 1; i <= extra; ++i) {
        if ((byte(i) & 0xC0) != 0x80) {
            return 0xFFFD;
        }
        c = c << 6 | (byte(i) & 0x3F);
    }
    length = extra + 1;
    return c;
}

bool isLineSpace(char32_t c) { return c == 0x20 || (c >= 0x2002 && c <= 0x200B); }

std::string_view withoutTrailingSpaces(std::string_view text) {
    // U+2002 to U+200B are E2 80 82 to E2 80 8B in UTF-8.
    while (!text.empty()) {
        const auto last = static_cast<unsigned char>(text.back());
        if (last == 0x20) {
            text.remove_suffix(1);
        } else if (text.size() >= 3 && last >= 0x82 && last <= 0x8B && static_cast<unsigned char>(text[text.size() - 3]) == 0xE2 &&
                   static_cast<unsigned char>(text[text.size() - 2]) == 0x80) {
            text.remove_suffix(3);
        } else {
            break;
        }
    }
    return text;
}

std::vector<std::size_t> lineBreaks(std::string_view text) {
    std::vector<std::size_t> out;
    std::size_t length = 0;
    char32_t before = firstCodePoint(text, length);
    for (std::size_t at = length; at < text.size(); at += length) {
        const char32_t c = firstCodePoint(text.substr(at), length);
        bool breaks = false;
        if (before == 0x0E46 || isNewLine(c)) {
            breaks = true;
        } else if (among(kNoStart, c) || among(kNoEnd, before)) {
            breaks = false;
        } else if (isIdeographic(before) || isIdeographic(c)) {
            breaks = true;
        } else {
            breaks = isBreakAfter(before) && !isBreakAfter(c);
        }
        if (breaks) {
            out.push_back(at);
        }
        before = c;
    }
    return out;
}

} // namespace ts2::ui
