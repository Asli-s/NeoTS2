#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace ts2::content {

[[nodiscard]] std::string_view colourName(const std::array<std::uint8_t, 3>& rgb);

// Plain letters, digits, spaces, - and _ only, as the game takes a name up to its first dot for the file's own
// group. Empty when nothing usable is left.
[[nodiscard]] std::string recolourFileName(std::string_view text);

[[nodiscard]] std::string suggestedRecolourName(std::string_view item, std::string_view colour);

} // namespace ts2::content
