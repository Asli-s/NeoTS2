#include "audio/wav.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <span>

// Decodes any bytes as a WAV file. One that decodes must hold whole frames and no more sound than its bytes.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    try {
        const ts2::audio::Pcm pcm = ts2::audio::decodeWav(std::span<const std::uint8_t>(data, size));
        if (pcm.channels == 0 || pcm.samples.size() % pcm.channels != 0 || pcm.samples.size() > size) {
            std::abort();
        }
    } catch (const std::exception&) {
    }
    return 0;
}
