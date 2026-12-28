#include "scene/effect_camera.hpp"

#include <algorithm>
#include <cmath>

namespace ts2::scene {

namespace {

using Block = effects::CameraBlock;

constexpr float kFullTurn = 6.28318530717959f;

// An empty curve and a single 0 leave the view's own.
std::optional<float> setBy(const effects::Curve& curve, float share) {
    if (curve.values.empty() || (!curve.packed && curve.values.size() == 1 && curve.values[0] == 0)) {
        return std::nullopt;
    }
    return curve.at(share);
}

std::array<float, 3> turned(const std::array<float, 9>& m, const std::array<float, 3>& v) {
    return {m[0] * v[0] + m[1] * v[1] + m[2] * v[2], m[3] * v[0] + m[4] * v[1] + m[5] * v[2], m[6] * v[0] + m[7] * v[1] + m[8] * v[2]};
}

} // namespace

bool EffectCamera::playable(const Block& block) {
    return std::isfinite(block.length) && block.length > 0 && std::ranges::all_of(block.curves, [](const effects::Curve& curve) {
               return std::ranges::all_of(curve.values, [](float v) { return std::isfinite(v); });
           });
}

void EffectCamera::start() {
    if (running_) {
        return;
    }
    running_ = true;
    share_ = 0;
    if (block_.flags & Block::kHoldsView) {
        views_.held = views_.now;
    }
}

void EffectCamera::stop() {
    if (!running_) {
        return;
    }
    running_ = false;
    if (block_.flags & Block::kHoldsLastView) {
        setView();
        views_.held = views_.now;
    }
}

void EffectCamera::place(const EmitterPlace& world, const std::array<float, 9>& parentTurn) {
    world_ = world;
    parentTurn_ = parentTurn;
}

void EffectCamera::update(float seconds) {
    if (!running_ || !(seconds > 0)) {
        return;
    }
    share_ = std::min(share_ + seconds / block_.length, 1.0f);
    setView();
    if (share_ >= 1 && !(block_.flags & Block::kNoStop)) {
        stop();
    }
}

void EffectCamera::setView() {
    EffectView& view = views_.now;
    if (block_.flags & Block::kMoves) {
        view.eye = world_.position;
    }
    if (block_.flags & (Block::kOwnTurn | Block::kHeadingOnly | Block::kTurns)) {
        turnView();
    }
    if (block_.flags & Block::kLens) {
        if (const auto turns = setBy(block_.curves[6], share_)) {
            view.fov = *turns * kFullTurn;
        }
        if (const auto nearPlane = setBy(block_.curves[7], share_)) {
            view.nearPlane = nearPlane;
        }
        if (const auto farPlane = setBy(block_.curves[8], share_)) {
            view.farPlane = farPlane;
        }
    }
}

// Unless the block asks for its own turn, only its parent's counts. Its curves turn the view about x first,
// then y, then z. Without any turn it looks along x with z up.
void EffectCamera::turnView() {
    std::array<float, 9> base = parentTurn_;
    if (block_.flags & Block::kOwnTurn) {
        base = world_.rotation;
        if (block_.flags & Block::kHeadingOnly) {
            const float heading = std::atan2(base[3], base[0]);
            const float c = std::cos(heading), s = std::sin(heading);
            base = {c, -s, 0, s, c, 0, 0, 0, 1};
        }
    }
    std::array<float, 3> forward{1, 0, 0}, up{0, 0, 1};
    if (block_.flags & Block::kTurns) {
        const float z = block_.curves[2].at(share_) * kFullTurn, y = block_.curves[3].at(share_) * kFullTurn, x = block_.curves[4].at(share_) * kFullTurn;
        const float cz = std::cos(z), sz = std::sin(z), cy = std::cos(y), sy = std::sin(y), cx = std::cos(x), sx = std::sin(x);
        forward = {cy * cz, cy * sz, -sy};
        up = {cz * sy * cx + sz * sx, sz * sy * cx - cz * sx, cy * cx};
    }
    views_.now.forward = turned(base, forward);
    views_.now.up = turned(base, up);
}

} // namespace ts2::scene
