#include "scene/effect_shake.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace ts2::scene {

namespace {

constexpr std::size_t kPoints = 64;
constexpr float kFurthest = 10;
using Moves = std::array<std::array<float, 2>, kPoints>;

const Moves& randomMoves() {
    static const Moves moves = [] {
        Moves out{};
        std::uint32_t state = 0x2545F491;
        for (auto& move : out) {
            for (float& v : move) {
                state ^= state << 13;
                state ^= state >> 17;
                state ^= state << 5;
                v = kFurthest * (2 * static_cast<float>(state) / 4294967296.0f - 1);
            }
        }
        return out;
    }();
    return moves;
}

const Moves& sineMoves() {
    static const Moves moves = [] {
        Moves out{};
        for (std::size_t i = 0; i < kPoints; ++i) {
            out[i][1] = kFurthest * std::sin(static_cast<float>(i) * 6.28318530717958647692f / static_cast<float>(kPoints));
        }
        return out;
    }();
    return moves;
}

bool finite(const effects::Curve& curve) {
    return std::all_of(curve.values.begin(), curve.values.end(), [](float v) { return std::isfinite(v); });
}

} // namespace

bool EffectShake::shakes(const effects::CameraBlock& block) {
    const effects::Curve &amount = block.curves[0], &frequency = block.curves[1];
    const bool still = amount.values.empty() || (!amount.packed && amount.values.size() == 1 && amount.values[0] == 0);
    return !still && !frequency.values.empty() && block.length > 0 && block.shakeAspect != 0 && std::isfinite(block.shakeAspect) && finite(amount) &&
           finite(frequency) && block.shake != effects::CameraBlock::Shake::Unknown;
}

void EffectShake::start() {
    if (running_) {
        return;
    }
    running_ = true;
    share_ = place_ = 0;
    shift_ = {};
}

void EffectShake::update(float seconds) {
    if (!running_ || !(seconds > 0)) {
        return;
    }
    share_ = std::min(share_ + seconds / block_.length, 1.0f);
    // The place moves on by a step for each update, however long it was, as in the original.
    const float step = block_.curves[1].at(share_) * share_;
    constexpr float kTable = static_cast<float>(kPoints);
    place_ = std::isfinite(step) ? std::fmod(place_ + std::fmod(step, kTable), kTable) : 0.0f;
    const float turn = place_ / kTable;
    const float at = (turn - std::floor(turn)) * static_cast<float>(kPoints - 1);
    const std::size_t i = std::min(static_cast<std::size_t>(at), kPoints - 2);
    const float part = at - static_cast<float>(i);
    const Moves& moves = block_.shake == effects::CameraBlock::Shake::Sine ? sineMoves() : randomMoves();
    const float amount = block_.curves[0].at(share_);
    const std::array<float, 2> stretch{amount / block_.shakeAspect, amount * block_.shakeAspect};
    for (std::size_t k = 0; k < 2; ++k) {
        // The game's one shake moves 2.5 pixels at most. The limit guards against broken files.
        constexpr float kMostPixels = 1000;
        const float pixels = (moves[i][k] + (moves[i + 1][k] - moves[i][k]) * part) * stretch[k];
        shift_[k] = std::isfinite(pixels) ? std::clamp(pixels, -kMostPixels, kMostPixels) : 0.0f;
    }
    if (share_ >= 1 && !(block_.flags & effects::CameraBlock::kNoStop)) {
        stop();
    }
}

} // namespace ts2::scene
