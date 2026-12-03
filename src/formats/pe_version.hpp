#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace ts2::pe {

// The file version a Windows program keeps in its version resource (VS_FIXEDFILEINFO): four
// numbers, most significant first. Nothing for a file that is not a PE image or has no such
// resource that can be read.
std::optional<std::array<std::uint16_t, 4>> fileVersion(std::span<const std::uint8_t> file);

// "1.17.0.66", as the game writes its version.
std::string versionText(const std::array<std::uint16_t, 4>& version);

} // namespace ts2::pe
