#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>

namespace ts2::paths {

// The folder doesn't have to exist yet. Empty when the system doesn't tell.
[[nodiscard]] std::optional<std::uintmax_t> freeBytes(const std::filesystem::path& folder);

// Under 2,000,000,000 bytes, as in the original. The original also warns when the space can't be read.
// NeoTS2 doesn't, as nothing says the drive is full then.
[[nodiscard]] bool nearlyFull(const std::optional<std::uintmax_t>& bytes);

} // namespace ts2::paths
