#pragma once

// The game's rules for how loud a sound is and which ear it is in, as pure functions.

#include <array>
#include <cstdint>

namespace ts2::audio {

using Vec3 = std::array<float, 3>;

// The distance drop: 1 up to `minDistance`, 0 past `maxDistance`, else
// 1 / ((d / min - 1) * rolloff + 1). A rolloff of 0 means no drop.
float distanceGain(float distance, float minDistance, float maxDistance, float rolloff);

// Where the listener hears from. Rows of the frame are its side (screen right), forward and up.
struct Listener {
    Vec3 position{};   // the attenuation point
    Vec3 ears{};       // where the direction to a sound is taken from
    Vec3 side{1, 0, 0};
    Vec3 forward{0, 1, 0};
    Vec3 up{0, 0, 1};
};

Vec3 listenerPlace(const Vec3& eye, const Vec3& target, float height, float toCameraOffset);

// The ears stand `positionsScalar` of the way from the eye to `at`.
Listener cameraListener(const Vec3& eye, const Vec3& target, const Vec3& up, const Vec3& at, float positionsScalar);

// The drop each listener axis gives, multiplied: each axis takes the distance curve on its own
// part of the offset, with rolloff `rolloff` times (scale, scale, scale * aspectRatio).
float axisGain(const Listener& listener, const Vec3& source, float minDistance, float maxDistance, float rolloff,
               float scale, float aspectRatio);

// The direction of a sound in radians from straight ahead, positive to the right.
float azimuth(const Listener& listener, const Vec3& source);

// Equal power between the ears: right sqrt((1 + sin a) / 2), left sqrt((1 - sin a) / 2).
struct EarGains {
    float left = 0;
    float right = 0;
};
EarGains panGains(float azimuthRadians);

// The left and right gains of each channel of a source at `azimuthRadians`. A stereo source's
// channels sit a quarter turn to each side of it (left at -90 degrees), so it never pans.
std::array<EarGains, 2> channelGains(float azimuthRadians, int channels);

// A voice's priority as the steal rule weighs it: its track priority times its distance gain,
// cut down over its last 250 ms.
float effectivePriority(float priority, float gain, double msLeft);

// The game's play chance roll from a draw of 0 to 32767: 0 to 100.
int chanceRoll(int draw);
// Whether a track with that chance (in percent) plays for a roll. A chance of 0 always plays.
bool chancePlays(std::uint32_t chance, int roll);

// A second-order Butterworth filter, one per channel of a voice. A cutoff of 0 or past the Nyquist
// frequency leaves the sound as it is.
struct Biquad {
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    float z1 = 0, z2 = 0;
    static Biquad lowpass(float hz, float sampleRate);
    static Biquad highpass(float hz, float sampleRate);
    // Takes another filter's shape and goes on with its own sound.
    void reshape(const Biquad& to) {
        const float kept1 = z1, kept2 = z2;
        *this = to;
        z1 = kept1;
        z2 = kept2;
    }
    // Takes `x` as what it has played so far, so a filter that comes on during a sound doesn't click.
    void settle(float x) {
        z2 = (b2 - a2) * x;
        z1 = (b1 - a1) * x + z2;
    }
    float process(float x) {
        const float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
};

// The random draws the play chance and sample choice take: 0 to 32767, the same series for the
// same seed. NeoTS2's own, as the game's seed is not known.
class AudioRandom {
public:
    explicit AudioRandom(std::uint32_t seed = 1) : state_(seed) {}
    int next();

private:
    std::uint32_t state_;
};

} // namespace ts2::audio
