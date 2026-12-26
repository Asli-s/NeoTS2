#include "audio/time_stretch.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace ts2::audio {

namespace {

// How far from its place a piece may start to fit the one before.
constexpr double kFitSeconds = 0.012;
// The most places tried and the most frames compared at each, so a fit costs the same for any sound.
constexpr std::int64_t kMaxPlaces = 600, kMaxCompared = 330;

} // namespace

std::array<float, 2> soundAt(const Pcm& pcm, double position) {
    const std::size_t channels = pcm.channels;
    const std::size_t length = channels != 0 ? pcm.samples.size() / channels : 0;
    if (!(position >= 0) || position >= static_cast<double>(length)) {
        return {};
    }
    const auto a = static_cast<std::size_t>(position);
    const std::size_t b = std::min(a + 1, length - 1);
    const auto t = static_cast<float>(position - static_cast<double>(a));
    std::array<float, 2> out{};
    for (std::size_t c = 0; c < std::min<std::size_t>(channels, 2); ++c) {
        const auto from = static_cast<float>(pcm.samples[a * channels + c]);
        const auto to = static_cast<float>(pcm.samples[b * channels + c]);
        out[c] = from + (to - from) * t;
    }
    return out;
}

// The place near `position` whose sound is most like the one at `before`, where the last piece goes on.
double TimeStretch::fit(const Pcm& pcm, double position, double before, double rate) {
    const std::size_t channels = pcm.channels;
    const auto length = static_cast<std::int64_t>(channels != 0 ? pcm.samples.size() / channels : 0);
    const double span = static_cast<double>(kHalfPiece) * rate;
    if (!(position >= 0 && before >= 0 && span >= 1) || before + span >= static_cast<double>(length)) {
        return position;
    }
    const auto compared = static_cast<std::int64_t>(span);
    const auto centre = static_cast<std::int64_t>(position);
    const auto reach = static_cast<std::int64_t>(kFitSeconds * pcm.sampleRate);
    const std::int64_t first = std::max<std::int64_t>(centre - reach, 0);
    const std::int64_t last = std::min(centre + reach, length - 1 - compared);
    const std::int64_t placeStep = (last - first) / kMaxPlaces + 1;
    const std::int64_t frameStep = compared / kMaxCompared + 1;
    const auto level = [&](std::int64_t frame) {
        const auto* at = &pcm.samples[static_cast<std::size_t>(frame) * channels];
        return static_cast<float>(at[0]) + (channels > 1 ? static_cast<float>(at[1]) : 0.0f);
    };
    const auto start = static_cast<std::int64_t>(before);
    double best = position;
    float bestLikeness = 0;
    for (std::int64_t place = first; place <= last; place += placeStep) {
        float product = 0, energy = 1;
        for (std::int64_t i = 0; i < compared; i += frameStep) {
            const float there = level(place + i);
            product += there * level(start + i);
            energy += there * there;
        }
        const float likeness = product / std::sqrt(energy);
        if (likeness > bestLikeness) {
            bestLikeness = likeness;
            best = static_cast<double>(place);
        }
    }
    return best;
}

std::array<float, 2> TimeStretch::next(const Pcm& pcm, double position, double rate, bool stretched) {
    const auto piece = [&](double before) {
        return Piece{stretched ? fit(pcm, position, before, rate) : position, rate, !stretched};
    };
    if (!active_) {
        active_ = true;
        old_ = {position, rate, true};
        new_ = piece(position);
        age_ = 0;
    } else if (age_ == kHalfPiece) {
        if (new_.plain && !stretched) {
            active_ = false;
            return soundAt(pcm, position);
        }
        old_ = new_;
        new_ = piece(old_.at);
        age_ = 0;
    }
    const float in = 0.5f - 0.5f * std::cos(std::numbers::pi_v<float> * static_cast<float>(age_) / static_cast<float>(kHalfPiece));
    const auto from = soundAt(pcm, old_.at);
    const auto to = soundAt(pcm, new_.at);
    old_.at += old_.rate;
    new_.at += new_.rate;
    ++age_;
    return {from[0] + (to[0] - from[0]) * in, from[1] + (to[1] - from[1]) * in};
}

} // namespace ts2::audio
