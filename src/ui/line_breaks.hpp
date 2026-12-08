#pragma once

#include <cstddef>
#include <string_view>
#include <vector>

namespace ts2::ui {

// The byte offsets in UTF-8 `text` where a new line may start, as the game's text engine breaks
// lines, in rising order and without 0. The rule is the same in every language:
// - a line break character always starts a new line, and so does the character after Thai's
//   repeat mark (U+0E46),
// - never before a character that may not start a line (closing brackets, the ideographic full
//   stop, small kana and the like) or after one that may not end a line (opening brackets,
//   currency signs),
// - otherwise before or after any Chinese or Japanese character (Korean Hangul breaks only at
//   spaces),
// - otherwise where a run of spaces or hyphens ends, so they stay with the word before them.
// Thai has no dictionary breaking. Its words are split by zero-width spaces (U+200B) in the text.
std::vector<std::size_t> lineBreaks(std::string_view text);

// True for the spaces that may hang past a line's end: the space, U+2002 to U+200B.
bool isLineSpace(char32_t c);

// `text` without the spaces at its end (isLineSpace).
std::string_view withoutTrailingSpaces(std::string_view text);

// The first code point of UTF-8 `text` and its length in bytes. A broken sequence reads as
// U+FFFD, one byte long.
char32_t firstCodePoint(std::string_view text, std::size_t& length);

} // namespace ts2::ui
