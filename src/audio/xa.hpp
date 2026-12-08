#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace ts2::audio {

// Decoded 16-bit samples, interleaved when there are two channels.
struct Pcm {
    std::uint32_t sampleRate = 0;
    std::uint16_t channels = 0;
    std::vector<std::int16_t> samples;
    // A long MP3 is kept as its file and decoded as it plays (Mp3Reader), with no samples here.
    std::shared_ptr<const std::vector<std::uint8_t>> mp3;
    std::uint64_t mp3Frames = 0;

    // Its length in sample frames.
    std::uint64_t frames() const {
        return mp3 ? mp3Frames : channels != 0 ? samples.size() / channels : 0;
    }
    // The bytes it keeps in memory.
    std::size_t bytes() const {
        return mp3 ? mp3->size() : samples.size() * sizeof(std::int16_t);
    }
    double seconds() const {
        return sampleRate != 0 && channels != 0 ? static_cast<double>(frames()) / sampleRate : 0;
    }
};

// The game's XA ADPCM, as the sound packages store it. Throws std::runtime_error on bad data.
Pcm decodeXa(std::span<const std::uint8_t> data);

} // namespace ts2::audio
