#include "audio/mp3.hpp"

#define MINIMP3_IMPLEMENTATION
#include <minimp3_ex.h>

#include <stdexcept>

namespace ts2::audio {

namespace {
// Cap on the decoded size so a bad file can't ask for all the memory. Checked before decoding.
constexpr std::uint64_t kMaxDecodedBytes = 256u << 20;

// An MP3 decoding to more than this is kept as its file: a song, where sound effects stay whole.
constexpr std::uint64_t kKeptFromBytes = 4u << 20;

struct Decoder {
    mp3dec_ex_t dec{};
    ~Decoder() { mp3dec_ex_close(&dec); }
};
} // namespace

Pcm decodeMp3(std::span<const std::uint8_t> data) {
    Decoder decoder;
    if (mp3dec_ex_open_buf(&decoder.dec, data.data(), data.size(), MP3D_SEEK_TO_SAMPLE) != 0 || decoder.dec.samples == 0) {
        throw std::runtime_error("MP3: not a decodable stream");
    }
    const mp3dec_ex_t& dec = decoder.dec;
    if (dec.samples * sizeof(mp3d_sample_t) > kMaxDecodedBytes || dec.info.channels <= 0 || dec.info.hz <= 0) {
        throw std::runtime_error("MP3: unusable stream");
    }
    Pcm pcm;
    pcm.sampleRate = static_cast<std::uint32_t>(dec.info.hz);
    pcm.channels = static_cast<std::uint16_t>(dec.info.channels);
    pcm.samples.resize(static_cast<std::size_t>(dec.samples));
    pcm.samples.resize(mp3dec_ex_read(&decoder.dec, pcm.samples.data(), pcm.samples.size()));
    if (pcm.samples.empty()) {
        throw std::runtime_error("MP3: not a decodable stream");
    }
    return pcm;
}

Pcm openMp3(std::vector<std::uint8_t> data) {
    Decoder decoder;
    if (mp3dec_ex_open_buf(&decoder.dec, data.data(), data.size(), MP3D_SEEK_TO_SAMPLE) != 0 || decoder.dec.samples == 0) {
        throw std::runtime_error("MP3: not a decodable stream");
    }
    const mp3dec_ex_t& dec = decoder.dec;
    if (dec.samples * sizeof(mp3d_sample_t) > kMaxDecodedBytes || dec.info.channels <= 0 || dec.info.hz <= 0) {
        throw std::runtime_error("MP3: unusable stream");
    }
    if (dec.samples * sizeof(mp3d_sample_t) <= kKeptFromBytes) {
        return decodeMp3(data);
    }
    Pcm pcm;
    pcm.sampleRate = static_cast<std::uint32_t>(dec.info.hz);
    pcm.channels = static_cast<std::uint16_t>(dec.info.channels);
    pcm.mp3Frames = dec.samples / static_cast<std::uint64_t>(dec.info.channels);
    pcm.mp3 = std::make_shared<const std::vector<std::uint8_t>>(std::move(data));
    return pcm;
}

struct Mp3Reader::Impl {
    std::shared_ptr<const std::vector<std::uint8_t>> file;
    Decoder decoder;
};

Mp3Reader::Mp3Reader(std::shared_ptr<const std::vector<std::uint8_t>> file) : impl_(std::make_unique<Impl>()) {
    impl_->file = std::move(file);
    if (!impl_->file || mp3dec_ex_open_buf(&impl_->decoder.dec, impl_->file->data(), impl_->file->size(), MP3D_SEEK_TO_SAMPLE) != 0 ||
        impl_->decoder.dec.info.channels <= 0) {
        throw std::runtime_error("MP3: not a decodable stream");
    }
}

Mp3Reader::~Mp3Reader() = default;

std::size_t Mp3Reader::read(std::int16_t* out, std::size_t frames) {
    const auto ch = static_cast<std::size_t>(impl_->decoder.dec.info.channels);
    return mp3dec_ex_read(&impl_->decoder.dec, out, frames * ch) / ch;
}

bool Mp3Reader::seek(std::uint64_t frame) {
    return mp3dec_ex_seek(&impl_->decoder.dec, frame * static_cast<std::uint64_t>(impl_->decoder.dec.info.channels)) == 0;
}

std::uint16_t Mp3Reader::channels() const {
    return static_cast<std::uint16_t>(impl_->decoder.dec.info.channels);
}

} // namespace ts2::audio
