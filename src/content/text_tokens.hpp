#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace ts2::content {

std::string lowered(std::string_view text);

// Reads a token's ":n" at `at`, moving past it. A colon without a number is passed too, as in the
// game. -1 when there is no number.
int readTokenNumber(std::string_view text, std::size_t& at);

std::string replaceToken(std::string text, std::string_view token, std::string_view value);

std::string putConstants(std::string text, const std::function<std::optional<std::int16_t>(int id, int index)>& constant);

} // namespace ts2::content
