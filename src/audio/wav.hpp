#pragma once

#include "audio/xa.hpp"

#include <cstdint>
#include <span>

namespace ts2::audio {

// A WAV file's sound, as players and modders add them: uncompressed, 8 or 16 bits, mono or stereo.
// Throws std::runtime_error on any other kind and on bad data.
Pcm decodeWav(std::span<const std::uint8_t> data);

} // namespace ts2::audio
