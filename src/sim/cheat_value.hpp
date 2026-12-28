#pragma once

#include <functional>
#include <optional>
#include <string_view>

namespace ts2::sim {

// `function` is boolProp, intProp, uintProp, sintProp, floatProp or varExists.
using CheatNames = std::function<std::optional<float>(std::string_view function, std::string_view name)>;

// The start of a name stands for the first name that begins with it, so "tr" is true.
std::optional<float> cheatNumber(std::string_view word, const CheatNames& names = {});

// A half goes to the even number.
std::optional<int> cheatWholeNumber(std::string_view word, const CheatNames& names = {});

std::optional<bool> cheatSwitch(std::string_view word, const CheatNames& names = {});

} // namespace ts2::sim
