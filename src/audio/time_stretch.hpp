#pragma once

#include "audio/xa.hpp"

#include <array>
#include <cstddef>

namespace ts2::audio {

// Plays a sound faster than its pitch rises. Short pieces of it are taken from where the sound has got to
// and faded into each other, and each piece starts where its wave fits the one before.
class TimeStretch {
public:
    // Output frames from one piece's start to the next one's, 30 ms. A piece lasts twice as long.
    static constexpr std::size_t kHalfPiece = 1440;

    // The next output frame's first two channels, for a sound that has got to `position` in its frames.
    // A piece moves on `rate` sound frames per output frame. Without `stretched` the pieces lead back
    // to the plain sound, and active() is false once they have.
    std::array<float, 2> next(const Pcm& pcm, double position, double rate, bool stretched);
    [[nodiscard]] bool active() const { return active_; }

private:
    struct Piece {
        double at = 0;
        double rate = 0;
        bool plain = false;  // starts at the sound's own place, unfitted
    };
    static double fit(const Pcm& pcm, double position, double before, double rate);

    Piece old_, new_;
    std::size_t age_ = 0;
    bool active_ = false;
};

// The sound at `position` in its frames, between two neighbouring ones. Silence outside it.
std::array<float, 2> soundAt(const Pcm& pcm, double position);

} // namespace ts2::audio
