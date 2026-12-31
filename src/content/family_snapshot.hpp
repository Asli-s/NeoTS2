#pragma once

#include "formats/tga.hpp"

#include <cstdint>
#include <optional>

namespace ts2::content {

// A new household's first album picture, 4:3 and `height` pixels high. `family` can be null, and its colours
// are already multiplied by its alpha. Empty when a picture is broken or `height` is 0 or over 4096.
[[nodiscard]] std::optional<tga::Pixels> familySnapshot(const tga::Pixels& background, const tga::Pixels* family, std::uint32_t height);

} // namespace ts2::content
