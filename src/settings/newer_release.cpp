#include "settings/newer_release.hpp"

#include <array>
#include <charconv>
#include <cstddef>

namespace ts2::settings {

namespace {

using Number = std::array<unsigned, 3>;

// Takes a number such as "0.4.4" off the front of `text`.
std::optional<Number> takeNumber(std::string_view& text) {
    constexpr unsigned kMostPart = 65535;  // what a build can be given
    Number number{};
    for (std::size_t i = 0; i < number.size(); ++i) {
        if (i > 0) {
            if (text.empty() || text.front() != '.') {
                return std::nullopt;
            }
            text.remove_prefix(1);
        }
        const auto read = std::from_chars(text.data(), text.data() + text.size(), number[i]);
        if (read.ec != std::errc{} || number[i] > kMostPart) {
            return std::nullopt;
        }
        text.remove_prefix(static_cast<std::size_t>(read.ptr - text.data()));
    }
    return number;
}

} // namespace

std::optional<std::string> newerRelease(std::string_view link, std::string_view current) {
    constexpr std::string_view kPage = "https://github.com/Asli-s/NeoTS2/releases/tag/v";
    if (!link.starts_with(kPage)) {
        return std::nullopt;
    }
    link.remove_prefix(kPage.size());
    const auto release = takeNumber(link);
    const auto own = takeNumber(current);
    if (!release || !link.empty() || !own) {
        return std::nullopt;
    }
    const bool onTheWay = current.starts_with("-dev");
    if (*release < *own || (*release == *own && !onTheWay)) {
        return std::nullopt;
    }
    return std::to_string((*release)[0]) + "." + std::to_string((*release)[1]) + "." + std::to_string((*release)[2]);
}

} // namespace ts2::settings
