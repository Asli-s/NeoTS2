#pragma once

#include "formats/str.hpp"

#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>

namespace ts2::content {

// How the game writes numbers, money and times. Each follows the language's own rules, hard-coded
// in the game for the string tables' language numbers (1 US English, 5 Italian and so on).
// Languages without rules of their own write money as "1,234 §" and use a 24-hour clock.

// Money: the simoleon sign and the amount with its digits in groups of three. US English writes
// "§1,234" and "-§1,234", Italian "§ 1.234", French "1 234 §". The spaces are no-break spaces.
std::string moneyText(std::int64_t amount, std::uint8_t language = str::textLanguage());

// A whole number with its digits in groups of three: "1,234" and "-5,000" in US English.
std::string groupedNumber(std::int64_t value, std::uint8_t language = str::textLanguage());

// A time of day. The hour wraps past 23 and the minute past 59. With no minute (-1) the time is on
// the whole hour. US English writes "3:22 pm" and "9 am", Italian "15:22" and "09:00".
std::string timeText(int hour, int minute = -1, std::uint8_t language = str::textLanguage());

// An hour of the day on the whole hour, wrapping both ways: "12 am", "9 am", "12 pm", "1 pm".
std::string hourText(int hour, std::uint8_t language = str::textLanguage());

// True for both Englishes and Thai. Other languages start on Monday.
bool weekStartsOnSunday(std::uint8_t language = str::textLanguage());

// A Sim's first name and surname as the language writes them: "Bella Goth" in most, the surname
// first in Japanese, Korean and both Chinese, with a middle dot between them in Simplified Chinese
// and nothing in Traditional Chinese. Whichever name is there when the other is empty.
std::string fullName(const std::string& first, const std::string& last, std::uint8_t language = str::textLanguage());

// A game string with each "%s" (and "%d") replaced in turn by the given texts. A mark with no text
// left is dropped, and "%%" becomes "%".
std::string formatted(std::string_view pattern, std::initializer_list<std::string_view> values);

} // namespace ts2::content
