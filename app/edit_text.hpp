#pragma once

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

// The game's text box rules for moving through UTF-8 text and for words, shared by the boxes that
// take typing. Places are byte indexes between characters.
namespace app::edit_text {

inline bool continuation(char c) {
    return (static_cast<unsigned char>(c) & 0xC0) == 0x80;
}

// Only spaces and line breaks end a word, so punctuation is part of one.
inline bool endsWord(char c) {
    return c == ' ' || c == '\n';
}

// The bytes of the UTF-8 character at `at`, 0 for a byte that doesn't start a whole one.
inline std::size_t characterBytes(const std::string& text, std::size_t at) {
    const auto lead = static_cast<unsigned char>(text[at]);
    const std::size_t bytes = lead < 0x80 ? 1 : (lead & 0xE0) == 0xC0 ? 2 : (lead & 0xF0) == 0xE0 ? 3 : (lead & 0xF8) == 0xF0 ? 4 : 0;
    if (bytes == 0 || bytes > text.size() - at) {
        return 0;
    }
    for (std::size_t i = 1; i < bytes; ++i) {
        if (!continuation(text[at + i])) {
            return 0;
        }
    }
    return bytes;
}

inline std::size_t characters(const std::string& text) {
    return static_cast<std::size_t>(std::count_if(text.begin(), text.end(), [](char c) { return !continuation(c); }));
}

inline std::size_t roomFor(const std::string& text, std::size_t begin, std::size_t end, std::size_t most) {
    const std::size_t kept = characters(text) - characters(text.substr(begin, end - begin));
    return most - std::min(kept, most);
}

inline std::string typedPart(const std::string& typed, std::size_t most) {
    std::string out;
    for (std::size_t at = 0; at < typed.size() && most > 0;) {
        const std::size_t bytes = characterBytes(typed, at);
        if (bytes == 0) {
            ++at;
            continue;
        }
        out.append(typed, at, bytes);
        at += bytes;
        --most;
    }
    return out;
}

inline std::size_t previous(const std::string& text, std::size_t at) {
    while (at > 0 && continuation(text[--at])) {
    }
    return at;
}

inline std::size_t next(const std::string& text, std::size_t at) {
    if (at >= text.size()) {
        return text.size();
    }
    while (++at < text.size() && continuation(text[at])) {
    }
    return at;
}

inline std::size_t wordStart(const std::string& text, std::size_t at) {
    while (at > 0 && !endsWord(text[at - 1])) {
        --at;
    }
    return at;
}

inline std::size_t wordEnd(const std::string& text, std::size_t at) {
    while (at < text.size() && !endsWord(text[at])) {
        ++at;
    }
    return at;
}

inline std::size_t wordLeft(const std::string& text, std::size_t at) {
    while (at > 0 && endsWord(text[at - 1])) {
        --at;
    }
    return wordStart(text, at);
}

inline std::size_t wordRight(const std::string& text, std::size_t at) {
    at = wordEnd(text, at);
    while (at < text.size() && endsWord(text[at])) {
        ++at;
    }
    return at;
}

enum class LineKey { Up, Down, PageUp, PageDown };

inline std::optional<std::size_t> lineAfter(LineKey key, std::size_t line, std::size_t lines, std::size_t visible) {
    const bool up = key == LineKey::Up || key == LineKey::PageUp;
    if (up ? line == 0 : line + 1 >= lines) {
        return std::nullopt;
    }
    const std::size_t step = key == LineKey::PageUp || key == LineKey::PageDown ? visible : 1;
    return up ? line - std::min(line, step) : std::min(line + step, lines - 1);
}

inline std::size_t lineOf(const std::vector<std::size_t>& starts, std::size_t at) {
    const auto after = std::upper_bound(starts.begin(), starts.end(), at);
    return after == starts.begin() ? 0 : static_cast<std::size_t>(after - starts.begin()) - 1;
}

// Before the character whose end reaches `x` pixels, or at the line's end. A line that isn't the last ends
// before its break or space, as the place after that is on the next line.
template <class Width>
std::size_t placeOnLine(const std::string& text, const std::vector<std::size_t>& starts, std::size_t line, int x, Width width) {
    if (line >= starts.size()) {
        return text.size();
    }
    const std::size_t begin = std::min(starts[line], text.size());
    const std::size_t end = line + 1 < starts.size() ? std::max(begin, previous(text, std::min(starts[line + 1], text.size()))) : text.size();
    std::size_t at = begin;
    while (at < end) {
        const std::size_t after = next(text, at);
        if (width(text.substr(begin, after - begin)) >= x) {
            break;
        }
        at = after;
    }
    return at;
}

// A double click at `caret`: the word there, from `anchor` to `caret`. On a space just after a word,
// that word. On other spaces, or in empty text, nothing changes.
inline void selectWord(const std::string& text, std::size_t& anchor, std::size_t& caret) {
    const std::size_t at = caret;
    if (at >= text.size() || endsWord(text[at])) {
        if (at == 0 || endsWord(text[at - 1])) {
            return;
        }
        anchor = wordStart(text, at);
        return;
    }
    anchor = wordStart(text, at);
    caret = wordEnd(text, at);
}

} // namespace app::edit_text
