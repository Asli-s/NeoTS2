#pragma once

#include <span>
#include <string_view>
#include <utility>

namespace ts2::content {

// Reads the numbers of these keys from the text of a settings file. A missing or broken number leaves
// its value as it was.
void readIniNumbers(std::string_view ini, std::span<const std::pair<std::string_view, float*>> keys);

} // namespace ts2::content
