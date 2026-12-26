#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace ts2::sim {

std::optional<std::vector<std::uint8_t>> withYoungAdultParts(std::span<const std::uint8_t> characterFile, std::uint32_t gender);

} // namespace ts2::sim
