#pragma once

#include "formats/tga.hpp"

#include <cstdint>
#include <vector>

namespace ts2::image {

// The picture as a PNG file of 8-bit RGBA. Throws std::invalid_argument for an empty picture or
// pixels that don't fill it.
[[nodiscard]] std::vector<std::uint8_t> encodePng(const tga::Pixels& image);

} // namespace ts2::image
