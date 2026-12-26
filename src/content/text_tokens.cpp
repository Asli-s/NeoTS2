#include "content/text_tokens.hpp"

#include <algorithm>
#include <cctype>

namespace ts2::content {

namespace {

bool digit(char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; }

} // namespace

std::string lowered(std::string_view text) {
    std::string out(text);
    std::ranges::transform(out, out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

int readTokenNumber(std::string_view text, std::size_t& at) {
    if (at >= text.size() || text[at] != ':') {
        return -1;
    }
    ++at;
    if (at >= text.size() || !digit(text[at])) {
        return -1;
    }
    constexpr int kMost = 99999;
    int value = 0;
    for (; at < text.size() && digit(text[at]); ++at) {
        value = std::min(value * 10 + (text[at] - '0'), kMost);
    }
    return value;
}

std::string replaceToken(std::string text, std::string_view token, std::string_view value) {
    const std::string name = lowered(token);
    if (name.empty()) {
        return text;
    }
    const std::string search = lowered(text);
    std::string out;
    std::size_t from = 0;
    for (std::size_t at = search.find(name); at != std::string::npos; at = search.find(name, from)) {
        out.append(text, from, at - from);
        out += value;
        from = at + name.size();
    }
    out.append(text, from);
    return out;
}

std::string putConstants(std::string text, const std::function<std::optional<std::int16_t>(int id, int index)>& constant) {
    constexpr std::string_view kName = "$constant";
    const std::string search = lowered(text);
    std::string out;
    std::size_t from = 0;
    for (std::size_t at = search.find(kName); at != std::string::npos; at = search.find(kName, at + 1)) {
        std::size_t end = at + kName.size();
        const int id = readTokenNumber(text, end);
        const int index = readTokenNumber(text, end);
        if (const auto value = constant(id, index)) {
            out.append(text, from, at - from);
            out += std::to_string(*value);
            from = end;
        }
    }
    out.append(text, from);
    return out;
}

} // namespace ts2::content
