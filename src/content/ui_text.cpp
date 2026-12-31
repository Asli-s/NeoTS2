#include "content/ui_text.hpp"

#include <algorithm>
#include <format>

namespace ts2::content {

namespace {

constexpr std::string_view kNoBreakSpace = "\xC2\xA0";
constexpr std::string_view kSimoleon = "\xC2\xA7";

bool among(std::uint8_t language, std::initializer_list<std::uint8_t> languages) {
    return std::find(languages.begin(), languages.end(), language) != languages.end();
}

// What goes between groups of three digits: "." for German, Italian, Spanish, Dutch, Danish and
// both Portugueses, a no-break space for French, Swedish, Norwegian, Finnish, Russian, Polish and
// Czech, else ",".
std::string_view groupSeparator(std::uint8_t language) {
    if (among(language, {4, 5, 6, 7, 8, 14, 35})) {
        return ".";
    }
    if (among(language, {3, 9, 10, 11, 13, 16, 26})) {
        return kNoBreakSpace;
    }
    return ",";
}

std::string groupedDigits(std::uint64_t magnitude, std::uint8_t language) {
    const std::string digits = std::to_string(magnitude);
    const std::string_view separator = groupSeparator(language);
    std::string out;
    for (std::size_t i = 0; i < digits.size(); ++i) {
        if (i > 0 && (digits.size() - i) % 3 == 0) {
            out += separator;
        }
        out += digits[i];
    }
    return out;
}

// Through unsigned, so the most negative value has a magnitude too.
std::uint64_t magnitude(std::int64_t value) { return value < 0 ? 0 - static_cast<std::uint64_t>(value) : static_cast<std::uint64_t>(value); }

} // namespace

std::string groupedNumber(std::int64_t value, std::uint8_t language) {
    return std::string(value < 0 ? "-" : "") + groupedDigits(magnitude(value), language);
}

std::string moneyText(std::int64_t amount, std::uint8_t language) {
    const std::string number = groupedDigits(magnitude(amount), language);
    // Danish and Hebrew put the minus sign after the simoleon sign and a space, and Norwegian puts
    // the sign after the number with no space before it.
    if (amount < 0 && among(language, {8, 12})) {
        return std::string(kSimoleon).append(kNoBreakSpace).append("-").append(number);
    }
    if (amount < 0 && language == 10) {
        return "-" + number + std::string(kSimoleon);
    }
    const bool signFirst = among(language, {1, 2, 5, 7, 8, 12, 14, 15, 17, 18, 19, 20, 34, 35});
    const std::string_view space = among(language, {1, 2, 12, 15, 17, 18, 19, 20}) ? "" : kNoBreakSpace;
    std::string text = signFirst ? std::string(kSimoleon).append(space).append(number) : std::string(number).append(space).append(kSimoleon);
    return amount < 0 ? "-" + text : text;
}

std::string timeText(int hour, int minute, std::uint8_t language) {
    hour = ((hour % 24) + 24) % 24;
    const bool whole = minute < 0;
    minute %= 60;
    // US English and Mexican Spanish use a 12-hour clock, with "12 am" for midnight.
    if (language == 1 || language == 42) {
        const int twelve = hour % 12 == 0 ? 12 : hour % 12;
        const char* half = hour < 12 ? "am" : "pm";
        return whole ? std::format("{} {}", twelve, half) : std::format("{}:{:02} {}", twelve, minute, half);
    }
    // Every other language uses a 24-hour clock. Some write the hour with two digits and some
    // split hours from minutes with a full stop.
    const bool twoDigits = among(language, {2, 3, 4, 5, 8, 16, 29, 36, 39, 40});
    const char* stop = among(language, {8, 11, 26, 28, 36, 39, 40}) ? "." : ":";
    const std::string hours = twoDigits ? std::format("{:02}", hour) : std::to_string(hour);
    return whole ? hours + stop + "00" : std::format("{}{}{:02}", hours, stop, minute);
}

std::string hourText(int hour, std::uint8_t language) { return timeText(hour, -1, language); }

bool weekStartsOnSunday(std::uint8_t language) { return among(language, {1, 2, 19}); }

std::string fullName(const std::string& first, const std::string& last, std::uint8_t language) {
    if (first.empty() || last.empty()) {
        return last.empty() ? first : last;
    }
    const std::string_view between = language == 17 ? "\xC2\xB7" : language == 18 ? "" : " ";
    const bool surnameFirst = among(language, {15, 17, 18, 20});
    return surnameFirst ? last + std::string(between) + first : first + std::string(between) + last;
}

std::string formatted(std::string_view pattern, std::initializer_list<std::string_view> values) {
    std::string out;
    auto next = values.begin();
    for (std::size_t i = 0; i < pattern.size(); ++i) {
        if (pattern[i] == '%' && i + 1 < pattern.size() && (pattern[i + 1] == 's' || pattern[i + 1] == 'd' || pattern[i + 1] == 'u')) {
            if (next != values.end()) {
                out += *next++;
            }
            ++i;
        } else {
            out += pattern[i];
            if (pattern[i] == '%' && i + 1 < pattern.size() && pattern[i + 1] == '%') {
                ++i;
            }
        }
    }
    return out;
}

} // namespace ts2::content
