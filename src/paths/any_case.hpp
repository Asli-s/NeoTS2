#pragma once

#include <filesystem>

namespace ts2::paths {

// The path as the disk spells it, for systems that tell capitals from small letters. Unchanged when it
// isn't there in any case.
[[nodiscard]] std::filesystem::path anyCase(const std::filesystem::path& path);

} // namespace ts2::paths
