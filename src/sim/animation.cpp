#include "sim/animation.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace ts2::sim {

AnimateOperands animateOperands(std::span<const std::uint8_t> o) {
    AnimateOperands a;
    if (o.size() < 14) {
        return a;
    }
    a.entry = static_cast<std::uint16_t>(o[0] | o[1] << 8);
    a.flipped = (o[2] & 0x01) != 0;
    a.speedFromTemp = (o[2] & 0x02) != 0;
    a.entryFromParam = (o[2] & 0x04) != 0;
    a.speed = static_cast<std::int8_t>(o[3]);
    a.eventTree = static_cast<std::uint16_t>(o[4] | o[5] << 8);
    a.list = o[6];
    a.eventTreeScope = o[7];
    a.flipFromTemp = (o[8] & 0x01) != 0;
    a.ikOwner = o[9];
    a.ikData = static_cast<std::uint16_t>(o[10] | o[11] << 8);
    a.priority = std::min<std::uint8_t>(o[12], 3);
    if (const auto hundredths = static_cast<std::int8_t>(o[13]); hundredths > 0 && hundredths <= 100) {
        a.weight = static_cast<float>(hundredths) / 100.0f;
    }
    return a;
}

std::optional<float> hurriedRate(std::int16_t hurrySpeed) {
    const float share = static_cast<float>(hurrySpeed) * 0.01f;
    if (hurrySpeed == 0) {
        return std::nullopt;
    }
    return hurrySpeed > 0 ? 1 + share : 1 / (1 - share);
}

double msToReach(double atMs, double lengthMs, float speed) {
    return speed != 0 ? std::max(0.0, speed < 0 ? lengthMs - atMs : atMs) / std::abs(speed) : 0.0;
}

namespace {
template <typename Clip>
void hurry(Clip& clip, float rate, double nowMs, float fadeInMs, float fadeOutMs) {
    constexpr double kTie = 1e-6;
    const double elapsed = std::max(0.0, nowMs - clip.startMs);
    if (clip.pace.hurryRate <= 0 || rate <= 0 || rate == clip.pace.hurryRate || elapsed >= clip.lengthMs) {
        return;
    }
    const double ratio = static_cast<double>(rate) / clip.pace.hurryRate;
    if (nowMs > clip.startMs) {
        clip.pace.fromMs = nowMs - (nowMs - clip.clipStartMs()) / ratio;
    }
    clip.speed *= static_cast<float>(ratio);
    clip.pace.hurryRate = rate;
    if (!std::isfinite(clip.lengthMs)) {
        return;
    }
    const double left = clip.lengthMs - clip.pace.fadesPast * fadeOutMs - elapsed;
    const double whole = elapsed + left / ratio;
    const double fades = static_cast<double>(fadeInMs) + fadeOutMs;
    if (clip.pace.fadesPast < 0.5f && whole + kTie < fades) {
        clip.pace.fadesPast = 0.5f;
    }
    if (clip.pace.fadesPast == 0.5f && whole + kTie < fades / 2) {
        clip.pace.fadesPast = 1;
    }
    clip.lengthMs = static_cast<float>(std::max(0.0, whole + clip.pace.fadesPast * fadeOutMs));
}
} // namespace

void hurryClip(PlayingAnimation& clip, float rate, double nowMs) {
    hurry(clip, rate, nowMs, clip.fadeInMs, clip.fadeOutMs);
}

void hurryClip(PlayingOverlay& clip, float rate, double nowMs) {
    // One played until stopped has no end to move.
    if (clip.plays < 0) {
        const float length = std::exchange(clip.lengthMs, std::numeric_limits<float>::infinity());
        hurry(clip, rate, nowMs, 0, 0);
        clip.lengthMs = length;
        return;
    }
    hurry(clip, rate, nowMs, clip.blendsIn ? clip.blendInMs.value_or(kOverlayBlendMs) : 0.0f,
          clip.blendsOut ? clip.blendOutMs.value_or(kOverlayBlendMs) : 0.0f);
}

AnimateFades animateFades(float lengthMs, bool fadesIn, bool fadesOut) {
    AnimateFades f{fadesIn ? kAnimateFadeMs : 0.0f, fadesOut ? kAnimateFadeMs : 0.0f};
    const float both = f.inMs + f.outMs;
    const float length = std::max(lengthMs, 0.0f);
    if (both > length + 1e-6f) {
        // Just under the length, so the clip still holds its full weight for an instant.
        const float scale = length / both * 0.9999f;
        f.inMs *= scale;
        f.outMs *= scale;
    }
    // A fade of a millisecond or less is none.
    if (f.inMs <= 1) {
        f.inMs = 0;
    }
    if (f.outMs <= 1) {
        f.outMs = 0;
    }
    return f;
}

} // namespace ts2::sim
