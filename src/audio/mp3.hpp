#pragma once

#include "audio/xa.hpp"

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace ts2::audio {

// The game's MP3 music, as the sound packages store it (MPEG layer III, with or without an ID3 tag in front). Throws
// std::runtime_error on bad data.
Pcm decodeMp3(std::span<const std::uint8_t> data);

// The same, but an MP3 that decodes to more than 4 MB (a song) is kept as its file, to decode as it plays.
Pcm openMp3(std::vector<std::uint8_t> data);

// Reads a kept MP3's samples in order. Decoding in pieces gives the same samples as decoding whole.
class Mp3Reader {
public:
    // Throws std::runtime_error when the file can't be decoded.
    explicit Mp3Reader(std::shared_ptr<const std::vector<std::uint8_t>> file);
    ~Mp3Reader();
    Mp3Reader(const Mp3Reader&) = delete;
    Mp3Reader& operator=(const Mp3Reader&) = delete;

    // Reads up to `frames` sample frames on from where it is. Returns the frames read, fewer at the end.
    std::size_t read(std::int16_t* out, std::size_t frames);
    // Goes to sample frame `frame`. False when it can't.
    bool seek(std::uint64_t frame);
    std::uint16_t channels() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace ts2::audio
