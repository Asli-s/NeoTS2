#include "scene/create_sim_camera.hpp"

#include <algorithm>
#include <cmath>

namespace ts2::scene {

namespace {

constexpr float kMaxValue = 1e6f;

bool usable(float v) { return std::isfinite(v) && std::abs(v) <= kMaxValue; }

bool isRotation(const std::array<float, 9>& m) {
    for (std::size_t r = 0; r < m.size(); r += 3) {
        if (!(m[r] * m[r] + m[r + 1] * m[r + 1] + m[r + 2] * m[r + 2] > 1e-6f)) {
            return false;
        }
    }
    return true;
}

std::array<float, 4> quaternion(const std::array<float, 9>& m) {
    const float trace = m[0] + m[4] + m[8];
    std::array<float, 4> q{};
    if (trace > 0) {
        q = {m[7] - m[5], m[2] - m[6], m[3] - m[1], trace + 1};
    } else if (m[0] >= m[4] && m[0] >= m[8]) {
        q = {1 + m[0] - m[4] - m[8], m[1] + m[3], m[2] + m[6], m[7] - m[5]};
    } else if (m[4] >= m[8]) {
        q = {m[1] + m[3], 1 - m[0] + m[4] - m[8], m[5] + m[7], m[2] - m[6]};
    } else {
        q = {m[2] + m[6], m[5] + m[7], 1 - m[0] - m[4] + m[8], m[3] - m[1]};
    }
    return q;
}

// False when `q` is too short to have a direction.
bool normalize(std::array<float, 4>& q) {
    const float length = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (!(length > 1e-6f)) {
        return false;
    }
    for (float& v : q) {
        v /= length;
    }
    return true;
}

float eased(float t) { return (3 - 2 * t) * t * t; }

float mix(float a, float b, float t) { return a + (b - a) * t; }

} // namespace

std::string effectCameraName(const effects::File& file, std::string_view effect) {
    const effects::VisualEffect* visual = file.find(effect);
    if (visual == nullptr) {
        return {};
    }
    for (const auto& c : visual->components) {
        if (c.type == static_cast<std::uint8_t>(effects::BlockType::Camera) && c.index >= 0 && static_cast<std::size_t>(c.index) < file.cameras.size()) {
            return file.cameras[static_cast<std::size_t>(c.index)].name;
        }
    }
    return {};
}

std::array<float, 3> CreateSimCamera::View::forward() const {
    const auto [x, y, z, w] = turn;
    return {2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w)};
}

std::array<float, 3> CreateSimCamera::View::up() const {
    const auto [x, y, z, w] = turn;
    return {2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)};
}

CreateSimCamera::Place CreateSimCamera::at(float blend) const {
    if (blend >= 1) {
        return *to_;
    }
    const float t = eased(blend);
    Place place{{}, mix(from_.zoom, to_->zoom, t), mix(from_.heading, to_->heading, t), mix(from_.elevation, to_->elevation, t)};
    const View &from = from_.view, &to = to_->view;
    View& v = place.view;
    for (std::size_t k = 0; k < v.eye.size(); ++k) {
        v.eye[k] = mix(from.eye[k], to.eye[k], t);
    }
    // The shorter way round.
    float dot = 0;
    for (std::size_t k = 0; k < v.turn.size(); ++k) {
        dot += from.turn[k] * to.turn[k];
    }
    const float side = dot < 0 ? -1.0f : 1.0f;
    for (std::size_t k = 0; k < v.turn.size(); ++k) {
        v.turn[k] = mix(from.turn[k] * side, to.turn[k], t);
    }
    if (!normalize(v.turn)) {
        v.turn = to.turn;
    }
    v.fov = mix(from.fov, to.fov, t);
    v.nearClip = to.nearClip;
    v.farClip = to.farClip;
    return place;
}

bool CreateSimCamera::go(const camera::Config& config, const std::array<float, 3>& eye, const std::array<float, 9>& rotation) {
    if (to_ && config.name == name_) {
        return true;
    }
    View next;
    next.eye = eye;
    if (!std::all_of(eye.begin(), eye.end(), usable) || !std::all_of(rotation.begin(), rotation.end(), usable) ||
        !isRotation(rotation) || !config.fov || !config.clip) {
        return false;
    }
    next.turn = quaternion(rotation);
    next.fov = *config.fov;
    next.nearClip = (*config.clip)[0];
    next.farClip = (*config.clip)[1];
    const float speedTo = config.param("interpolatespeedto", 0.1f), speedFrom = config.param("interpolatespeedfrom", 0.1f);
    if (!normalize(next.turn) || !(next.fov > 0 && next.fov < 180) || !(next.nearClip > 0 && next.farClip > next.nearClip)) {
        return false;
    }
    constexpr float kRadians = 3.14159265f / 180, kDefaultZoomSpeed = 0.05f;
    const float heading = config.param("zoomheading", 0) * kRadians, elevation = -config.param("zoomelevation", 0) * kRadians;
    const float minZoom = config.param("minzoom", 0), maxZoom = config.param("maxzoom", 0);
    const float zoomSpeed = config.param("keyboardzoomspeed", kDefaultZoomSpeed);
    const float wheelSensitivity = config.param("mousewheelsensitivity", 1);
    if (!usable(heading) || !usable(elevation) || !usable(minZoom) || !usable(maxZoom) || !usable(zoomSpeed) || !usable(wheelSensitivity)) {
        return false;
    }
    const bool cut = !to_ || speedFrom_ == 0 || speedTo == 0;
    if (!cut) {
        from_ = at(blend_);
        startSpeed_ = speedFrom_;
        float squared = 0;
        for (std::size_t k = 0; k < eye.size(); ++k) {
            squared += (eye[k] - from_.view.eye[k]) * (eye[k] - from_.view.eye[k]);
        }
        length_ = std::sqrt(squared);
        if (length_ < 0.001f) {
            length_ = 1;
        }
    }
    name_ = config.name;
    to_ = Place{next, 0, heading, elevation};
    minZoom_ = std::min(minZoom, maxZoom);
    maxZoom_ = maxZoom;
    zoomSpeed_ = zoomSpeed;
    wheelSensitivity_ = wheelSensitivity;
    zoomGoal_ = 0;
    speedTo_ = speedTo;
    speedFrom_ = speedFrom;
    blend_ = cut ? 1.0f : 0.0f;
    return true;
}

void CreateSimCamera::wheel(float notches) {
    if (to_ && usable(notches)) {
        // BUGFIX: the game moves the zoom by the sensitivity alone, 0.05 a notch, so crossing a body
        // view's range takes over 40 notches. A notch here also covers at least an eighth of the range.
        constexpr float kNotchesAcross = 8;
        const float step = std::max(wheelSensitivity_, (maxZoom_ - minZoom_) / kNotchesAcross);
        zoomGoal_ = std::clamp(zoomGoal_ + notches * step, minZoom_, maxZoom_);
    }
}

void CreateSimCamera::step(float milliseconds) {
    if (!to_ || !(milliseconds > 0)) {
        return;
    }
    if (!moving()) {
        // BUGFIX: the game zooms by a step that grows as frames get shorter, so a fast screen zooms at
        // once. This is the speed its step gives at 60 frames a second.
        constexpr float kZoomPerMillisecond = 0.18f;
        if (zooming_ != 0) {
            to_->zoom = std::clamp(to_->zoom + static_cast<float>(zooming_) * zoomSpeed_ * kZoomPerMillisecond * milliseconds, minZoom_, maxZoom_);
            zoomGoal_ = to_->zoom;
        }
        // BUGFIX: the game's wheel zoom moves slowly and in steps. The view glides to the wheel's
        // goal instead, most of the way in a tenth of a second whatever the frame rate.
        constexpr float kGlideMilliseconds = 40;
        to_->zoom += (zoomGoal_ - to_->zoom) * (1 - std::exp(-milliseconds / kGlideMilliseconds));
        return;
    }
    constexpr float kPerMillisecond = 0.02f;
    const float rate = std::max(0.001f, mix(startSpeed_, speedTo_, blend_) / length_);
    blend_ = std::min(1.0f, blend_ + milliseconds * kPerMillisecond * rate);
}

std::optional<CreateSimCamera::View> CreateSimCamera::view() const {
    if (!to_) {
        return std::nullopt;
    }
    const Place place = at(blend_);
    View v = place.view;
    if (place.zoom != 0) {
        const auto ahead = v.forward(), up = v.up();
        const std::array<float, 3> right{ahead[1] * up[2] - ahead[2] * up[1], ahead[2] * up[0] - ahead[0] * up[2], ahead[0] * up[1] - ahead[1] * up[0]};
        const float aside = -std::sin(place.heading), along = std::cos(place.heading) * std::cos(place.elevation),
                    rise = std::cos(place.heading) * std::sin(place.elevation);
        for (std::size_t k = 0; k < v.eye.size(); ++k) {
            v.eye[k] += place.zoom * (right[k] * aside + ahead[k] * along + up[k] * rise);
        }
    }
    return v;
}

} // namespace ts2::scene
