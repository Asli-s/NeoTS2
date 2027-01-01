#include "audio/wav.hpp"

#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <string>

namespace ts2::audio {

namespace {

constexpr std::size_t kRiffHeader = 12;
constexpr std::size_t kChunkHeader = 8;
constexpr std::size_t kFormatBytes = 16;
constexpr std::uint16_t kUncompressed = 1;

std::uint16_t le16(const std::uint8_t* p) {
    return static_cast<std::uint16_t>(p[0] | p[1] << 8);
}

std::uint32_t le32(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(le16(p)) | static_cast<std::uint32_t>(le16(p + 2)) << 16;
}

[[noreturn]] void fail(const std::string& message) {
    throw std::runtime_error("WAV: " + message);
}

// The bytes of the first chunk of this name. A chunk running past the end of the file is cut there, and
// a data chunk of size 0 reaches to the end, as in files whose writer never filled in the size.
std::span<const std::uint8_t> chunk(std::span<const std::uint8_t> data, const char* name) {
    std::size_t at = kRiffHeader;
    while (at <= data.size() && data.size() - at >= kChunkHeader) {
        const auto body = data.subspan(at + kChunkHeader);
        const std::size_t size = le32(data.data() + at + 4);
        if (std::memcmp(data.data() + at, name, 4) == 0) {
            return body.first(size == 0 ? body.size() : std::min(size, body.size()));
        }
        if (size >= body.size()) {
            break;
        }
        at += kChunkHeader + size + (size & 1);  // chunks start at even places
    }
    fail(std::string("no ") + name + " chunk");
}

} // namespace

Pcm decodeWav(std::span<const std::uint8_t> data) {
    if (data.size() < kRiffHeader || std::memcmp(data.data(), "RIFF", 4) != 0 || std::memcmp(data.data() + 8, "WAVE", 4) != 0) {
        fail("not a WAV file");
    }
    const auto format = chunk(data, "fmt ");
    if (format.size() < kFormatBytes) {
        fail("format cut short");
    }
    Pcm pcm;
    pcm.channels = le16(format.data() + 2);
    pcm.sampleRate = le32(format.data() + 4);
    const std::uint16_t bits = le16(format.data() + 14);
    if (le16(format.data()) != kUncompressed || (bits != 8 && bits != 16)) {
        fail("only uncompressed 8 and 16 bit files are played");
    }
    if (pcm.channels == 0 || pcm.channels > 2 || pcm.sampleRate == 0) {
        fail("unusable format");
    }
    const auto sound = chunk(data, "data");
    const std::size_t sampleBytes = bits / 8u;
    const std::size_t frames = sound.size() / (sampleBytes * pcm.channels);
    if (frames == 0) {
        fail("no sound");
    }
    pcm.samples.resize(frames * pcm.channels);
    for (std::size_t i = 0; i < pcm.samples.size(); ++i) {
        // 8 bit files count from 0 with silence in the middle.
        pcm.samples[i] = bits == 16 ? static_cast<std::int16_t>(le16(sound.data() + 2 * i))
                                    : static_cast<std::int16_t>((sound[i] - 128) * 256);
    }
    return pcm;
}

} // namespace ts2::audio
