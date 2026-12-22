#include "ini_numbers.hpp"

#include "parse_float.hpp"

#include <cmath>
#include <optional>

namespace ts2::content {

namespace {

std::string_view trim(std::string_view s) {
    const auto first = s.find_first_not_of(" \t\r");
    return first == std::string_view::npos ? std::string_view{} : s.substr(first, s.find_last_not_of(" \t\r") - first + 1);
}

} // namespace

void readIniNumbers(std::string_view ini, std::span<const std::pair<std::string_view, float*>> keys) {
    while (!ini.empty()) {
        const std::size_t end = ini.find('\n');
        const std::string_view line = ini.substr(0, end);
        ini = end == std::string_view::npos ? std::string_view{} : ini.substr(end + 1);
        const std::size_t equals = line.find('=');
        if (equals == std::string_view::npos || trim(line).starts_with(';')) {
            continue;
        }
        const std::string_view name = trim(line.substr(0, equals)), number = trim(line.substr(equals + 1));
        for (const auto& [key, value] : keys) {
            if (const auto read = name == key ? parseFloat(number) : std::nullopt; read && std::isfinite(*read)) {
                *value = *read;
            }
        }
    }
}

} // namespace ts2::content
