#include "content/recolour_name.hpp"

#include "formats/oklab.hpp"

#include <algorithm>
#include <cctype>
#include <iterator>
#include <limits>

namespace ts2::content {

namespace {

struct Named {
    std::array<std::uint8_t, 3> rgb;
    std::string_view name;
};

constexpr std::array kNames{
    Named{{0xFF, 0xFF, 0xFF}, "White"},      Named{{0xD0, 0xCE, 0xC9}, "Light Gray"},  Named{{0x8E, 0x8D, 0x89}, "Gray"},
    Named{{0x4A, 0x49, 0x48}, "Dark Gray"},  Named{{0x10, 0x10, 0x10}, "Black"},       Named{{0xF8, 0xF0, 0xDC}, "Cream"},
    Named{{0xE4, 0xD2, 0xB6}, "Beige"},      Named{{0xCB, 0xA6, 0x80}, "Tan"},         Named{{0xA9, 0x70, 0x46}, "Light Brown"},
    Named{{0x7C, 0x4A, 0x2A}, "Brown"},      Named{{0x42, 0x28, 0x18}, "Dark Brown"},  Named{{0xF4, 0xC0, 0xBA}, "Light Pink"},
    Named{{0xF2, 0x9C, 0xBC}, "Pink"},       Named{{0xE0, 0x50, 0x88}, "Hot Pink"},    Named{{0xEE, 0x80, 0x70}, "Coral"},
    Named{{0xCC, 0x26, 0x28}, "Red"},        Named{{0x88, 0x1C, 0x22}, "Dark Red"},    Named{{0x5A, 0x14, 0x2C}, "Burgundy"},
    Named{{0xF8, 0xCC, 0xA0}, "Peach"},      Named{{0xE8, 0x80, 0x30}, "Orange"},      Named{{0xB4, 0x54, 0x1E}, "Dark Orange"},
    Named{{0xFA, 0xF0, 0xB0}, "Light Yellow"}, Named{{0xF2, 0xD4, 0x40}, "Yellow"},    Named{{0xC4, 0x98, 0x28}, "Gold"},
    Named{{0x78, 0x72, 0x2C}, "Olive"},      Named{{0xB4, 0xD0, 0x4C}, "Lime Green"},  Named{{0xBC, 0xE0, 0xB0}, "Light Green"},
    Named{{0x4C, 0x9A, 0x48}, "Green"},      Named{{0x22, 0x54, 0x2C}, "Dark Green"},  Named{{0xB4, 0xE6, 0xD8}, "Mint"},
    Named{{0x58, 0xC4, 0xBC}, "Turquoise"},  Named{{0x28, 0x84, 0x80}, "Teal"},        Named{{0x16, 0x48, 0x4A}, "Dark Teal"},
    Named{{0xBC, 0xDC, 0xF0}, "Light Blue"}, Named{{0x70, 0xB4, 0xE0}, "Sky Blue"},    Named{{0x34, 0x70, 0xC0}, "Blue"},
    Named{{0x20, 0x4C, 0x84}, "Dark Blue"},  Named{{0x16, 0x24, 0x50}, "Navy Blue"},   Named{{0x46, 0x42, 0xA0}, "Indigo"},
    Named{{0xCC, 0xC0, 0xEC}, "Lavender"},   Named{{0xB0, 0x80, 0xCC}, "Light Purple"}, Named{{0x80, 0x44, 0xA0}, "Purple"},
    Named{{0x42, 0x20, 0x58}, "Dark Purple"}, Named{{0xB8, 0x34, 0x98}, "Magenta"}};

std::array<float, 3> lab(const std::array<std::uint8_t, 3>& rgb) {
    const auto linear = [&](std::size_t i) { return oklab::linearFromSrgb(static_cast<float>(rgb[i]) / 255); };
    return oklab::fromLinear(linear(0), linear(1), linear(2));
}

// The plain letters of U+00C0 to U+017F, a space for a sign that is none.
constexpr std::string_view kPlainLetters =
    "AAAAAAACEEEEIIIIDNOOOOO OUUUUYTsaaaaaaaceeeeiiiidnooooo ouuuuyty"
    "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiIiJjKkkLlLlLlLlLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";
static_assert(kPlainLetters.size() == 0x180 - 0xC0);

std::string withoutAccents(std::string_view text) {
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const auto first = static_cast<unsigned char>(text[i]);
        if (first < 0x80) {
            out.push_back(text[i]);
        } else if (first >= 0xC3 && first <= 0xC5 && i + 1 < text.size() && (static_cast<unsigned char>(text[i + 1]) & 0xC0) == 0x80) {
            const unsigned letter = (first & 0x1Fu) << 6 | (static_cast<unsigned char>(text[++i]) & 0x3Fu);
            out.push_back(kPlainLetters[letter - 0xC0]);
            switch (letter) {
            case 0xDF: out.push_back('s'); break;
            case 0xC6: case 0xE6: case 0x152: case 0x153: out.push_back('e'); break;
            case 0xDE: case 0xFE: out.push_back('h'); break;
            default: break;
            }
        }
    }
    return out;
}

std::string lower(std::string_view text) {
    std::string out(text);
    std::ranges::transform(out, out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

bool isDeviceName(std::string_view name) {
    static constexpr std::string_view kDevices[] = {"con", "prn", "aux", "nul"};
    const std::string low = lower(name);
    const bool port = low.size() == 4 && (low.starts_with("com") || low.starts_with("lpt")) && std::isdigit(static_cast<unsigned char>(low[3])) != 0;
    return port || std::ranges::find(kDevices, low) != std::end(kDevices);
}

} // namespace

std::string_view colourName(const std::array<std::uint8_t, 3>& rgb) {
    const auto wanted = lab(rgb);
    std::string_view name;
    float nearest = std::numeric_limits<float>::max();
    for (const Named& named : kNames) {
        const auto had = lab(named.rgb);
        const float light = (wanted[0] - had[0]) * 0.6f, a = wanted[1] - had[1], b = wanted[2] - had[2];
        if (const float far = light * light + a * a + b * b; far < nearest) {
            nearest = far;
            name = named.name;
        }
    }
    return name;
}

std::string recolourFileName(std::string_view text) {
    constexpr std::size_t kLongest = 80;
    std::string out;
    for (const char c : withoutAccents(text)) {
        const auto u = static_cast<unsigned char>(c);
        const bool space = c == ' ' || c == '/' || c == '\\' || c == ':' || c == '\t';
        if (space && !out.empty() && out.back() != ' ') {
            out.push_back(' ');
        } else if (std::isalnum(u) != 0 || c == '-' || c == '_') {
            out.push_back(c);
        }
        if (out.size() == kLongest) {
            break;
        }
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '-')) {
        out.pop_back();
    }
    if (std::none_of(out.begin(), out.end(), [](unsigned char c) { return std::isalnum(c) != 0; })) {
        out.clear();
    }
    return isDeviceName(out) ? out + " Recolor" : out;
}

std::string suggestedRecolourName(std::string_view item, std::string_view colour) {
    constexpr std::size_t kLongest = 34;
    constexpr std::string_view kBetween = " - ";
    static constexpr std::string_view kLoose[] = {"a", "and", "of", "the"};
    std::string name = recolourFileName(item);
    const std::size_t room = kLongest - std::min(kLongest / 2, colour.size() + kBetween.size());
    if (name.size() > room) {
        name.resize(std::min({name.size(), name.find(" from "), name.find(" by ")}));
    }
    while (name.size() > room && name.find(' ') != std::string::npos) {
        do {
            name.erase(0, name.find(' ') + 1);
        } while (name.find(' ') != std::string::npos && std::ranges::find(kLoose, lower(name.substr(0, name.find(' ')))) != std::end(kLoose));
    }
    name.resize(std::min(name.size(), room));
    return recolourFileName((name.empty() ? "Recolor" : name) + std::string(kBetween) + std::string(colour));
}

} // namespace ts2::content
