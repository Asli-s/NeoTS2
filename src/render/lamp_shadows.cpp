#include "render/lamp_shadows.hpp"

#include "render/frame_plan.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace ts2::render {

namespace {

// How much a lamp's shadows matter now: its brightness and range by how near it is to where the camera looks, or
// to the nearer half of the way there. Any in view matters more than those out of it.
float scoreOf(const ShadowLamp& lamp, bool inView, const Vec3& eye, const Vec3& ahead) {
    const Vec3& p = lamp.position;
    if (!(lamp.brightness > 0) || !(lamp.range > kLampNear)) {
        return 0;
    }
    constexpr float kFarthest = 40;
    const float down = p[2] - 1 - eye[2];
    const float along = ahead[2] < -0.05f && down < 0 ? std::min(down / ahead[2], kFarthest) : kFarthest / 4;
    const float nearest = std::clamp(dot(sub(p, eye), ahead), along / 2, along);
    float apart = 0;
    for (std::size_t k = 0; k < 3; ++k) {
        const float d = p[k] - (eye[k] + ahead[k] * nearest);
        apart += d * d;
    }
    constexpr float kOutOfView = 1e-4f;
    const float score = lamp.brightness * lamp.range / (4 + apart) * (inView ? 1 : kOutOfView);
    return std::isfinite(score) ? score : 0;
}

bool lampInView(const ShadowLamp& lamp, const Mat4& viewProjection) {
    const Vec3& p = lamp.position;
    return !boxOutside(viewProjection, {p[0] - kLampReach, p[1] - kLampReach, p[2] - kLampReach},
                       {p[0] + kLampReach, p[1] + kLampReach, p[2] + kLampReach});
}

unsigned blockWidth(unsigned tile) { return static_cast<unsigned>(static_cast<float>(tile) * LampLayout::kAcross); }

} // namespace

LampLayout lampLayout(std::size_t lamps) {
    // Within 8192 texels a side, the most some graphics cards take.
    constexpr std::size_t kFew = 16, kStep = 4;
    const auto rowsFor = [](std::size_t count) { return static_cast<unsigned>((std::max<std::size_t>(count, 1) + kStep - 1) / kStep * kStep); };
    if (lamps <= kFew) {
        return {448, rowsFor(lamps), 1};
    }
    return {300, rowsFor((std::min(lamps, kShadowLamps) + 1) / 2), 2};
}

unsigned LampLayout::width() const { return std::max(blockWidth(tile) * blocks, kSimColumns * kSimTile); }

LampLayout::Place LampLayout::simPlace(std::size_t view) const {
    const auto v = static_cast<unsigned>(view);
    return {v % kSimColumns * kSimTile, tile * rows + v / kSimColumns * kSimTile, kSimTile};
}

void ShadowSims::update(std::span<const Sim> sims) {
    for (Sim& place : places_) {
        const auto now = std::find_if(sims.begin(), sims.end(), [&](const Sim& s) { return s.key == place.key; });
        place = place.key != 0 && now != sims.end() ? *now : Sim{};
    }
    for (const Sim& sim : sims) {
        if (sim.key == 0 || placeOf(sim.key) >= 0) {
            continue;
        }
        auto open = std::find_if(places_.begin(), places_.end(), [](const Sim& s) { return s.key == 0; });
        if (open == places_.end() && sim.inView) {
            open = std::find_if(places_.begin(), places_.end(), [](const Sim& s) { return !s.inView; });
        }
        if (open != places_.end()) {
            *open = sim;
        }
    }
}

int ShadowSims::placeOf(std::uint32_t key) const {
    const auto at = std::find_if(places_.begin(), places_.end(), [&](const Sim& s) { return s.key == key; });
    return key != 0 && at != places_.end() ? static_cast<int>(at - places_.begin()) : -1;
}

std::optional<CloseView> closeView(const ShadowLamp& lamp, const Vec3& low, const Vec3& high) {
    const Vec3 middle = scale(add(low, high), 0.5f), to = sub(middle, lamp.position), half = scale(sub(high, low), 0.5f);
    const float apart = std::sqrt(dot(to, to)), around = std::sqrt(dot(half, half)) * 1.05f;
    if (!(around > 0) || !(apart > around * 1.1f) || !(lamp.range > kLampNear * 2)) {
        return std::nullopt;
    }
    const Vec3 ahead = scale(to, 1 / apart);
    const Vec3 right = normalize(cross(ahead, std::fabs(ahead[2]) > 0.95f ? Vec3{1, 0, 0} : Vec3{0, 0, 1})), up = cross(right, ahead);
    const float zoom = std::sqrt(apart * apart - around * around) / around, a = lamp.range / (lamp.range - kLampNear);
    CloseView view;
    view.rows = {scale(right, zoom), scale(up, zoom), ahead};
    const std::array<Vec3, 4> rows{view.rows[0], view.rows[1], scale(ahead, a), ahead};
    for (std::size_t row = 0; row < 4; ++row) {
        std::copy(rows[row].begin(), rows[row].end(), view.clip.m.begin() + static_cast<std::ptrdiff_t>(row * 4));
        view.clip.m[row * 4 + 3] = -dot(rows[row], lamp.position);
    }
    view.clip.m[11] -= a * kLampNear;
    return view;
}

LampLayout::Place LampLayout::place(std::size_t lamp, std::size_t view) const {
    const auto block = static_cast<unsigned>(lamp / rows), row = static_cast<unsigned>(lamp % rows), v = static_cast<unsigned>(view);
    const unsigned left = block * blockWidth(tile), top = row * tile;
    if (v < 12) {
        return {left + v * tile, top, tile};
    }
    const unsigned half = tile / 2;
    return {left + 12 * tile + (v - 12) % 3 * half, top + (v - 12) / 3 * half, half};
}

void LampPicks::update(std::span<const ShadowLamp> lamps, const Mat4& viewProjection, const Vec3& eye, const Vec3& ahead, float seconds) {
    const bool first = !any();
    const auto slotOf = [&](std::uint64_t key) {
        return std::find_if(slots_.begin(), slots_.end(), [&](const Slot& s) { return s.used && s.lamp.key == key; });
    };
    struct Ranked {
        const ShadowLamp* lamp;
        float score;
        bool inView;
    };
    std::vector<Ranked> ranked;
    for (const auto& lamp : lamps) {
        const bool inView = lampInView(lamp, viewProjection);
        float score = scoreOf(lamp, inView, eye, ahead);
        if (score > 0) {
            // One that casts already is kept until another matters clearly more.
            constexpr float kKept = 1.5f;
            score *= slotOf(lamp.key) != slots_.end() ? kKept : 1;
            ranked.push_back({&lamp, score, inView});
        }
    }
    const std::size_t count = std::min(ranked.size(), kShadowLamps);
    std::partial_sort(ranked.begin(), ranked.begin() + static_cast<std::ptrdiff_t>(count), ranked.end(),
                      [](const Ranked& a, const Ranked& b) { return a.score != b.score ? a.score > b.score : a.lamp->key < b.lamp->key; });
    ranked.resize(count);

    constexpr float kFadeSeconds = 0.4f;
    const float step = std::clamp(seconds / kFadeSeconds, 0.0f, 1.0f);
    for (auto& slot : slots_) {
        const auto wanted = std::find_if(ranked.begin(), ranked.end(), [&](const Ranked& r) { return slot.used && r.lamp->key == slot.lamp.key; });
        if (wanted != ranked.end()) {
            constexpr std::ptrdiff_t kClose = 6;
            slot.lamp = *wanted->lamp;
            slot.inView = wanted->inView;
            slot.close = wanted - ranked.begin() < kClose;
            slot.weight = slot.ready ? std::min(slot.weight + step, 1.0f) : slot.weight;
        } else if (slot.used) {
            slot.weight -= step;
            slot.used = slot.weight > 0;
        }
    }
    for (const auto& r : ranked) {
        const auto open = std::find_if(slots_.begin(), slots_.end(), [](const Slot& s) { return !s.used; });
        if (open == slots_.end()) {
            break;
        }
        if (slotOf(r.lamp->key) == slots_.end()) {
            *open = {.lamp = *r.lamp, .weight = first && r.inView ? 1.0f : 0.0f, .used = true, .ready = false, .inView = r.inView, .close = false};
        }
    }
}

void LampPicks::setReady(std::size_t slot) {
    Slot& s = slots_.at(slot);
    s.ready = true;
    s.weight = s.inView ? s.weight : 1;
}

bool LampPicks::any() const {
    return std::any_of(slots_.begin(), slots_.end(), [](const Slot& s) { return s.used; });
}

std::size_t LampPicks::slotsNeeded() const {
    std::size_t needed = slots_.size();
    while (needed > 0 && !slots_[needed - 1].used) {
        --needed;
    }
    return needed;
}

bool lampFaces(const ShadowLamp& lamp, int face, const Vec3& low, const Vec3& high) {
    const auto axis = static_cast<std::size_t>(face / 2);
    const Vec3& p = lamp.position;
    const float farthest = face % 2 == 0 ? p[axis] - low[axis] : high[axis] - p[axis];
    if (farthest <= kLampNear) {
        return false;
    }
    const float across = farthest / kLampViewScale;
    for (std::size_t k = 0; k < 3; ++k) {
        if (k != axis && (low[k] - p[k] > across || p[k] - high[k] > across)) {
            return false;
        }
    }
    return true;
}

std::uint32_t windowsInView(std::uint32_t part, const ShadowLamp& lamp, int face, const Vec3& low, const Vec3& high) {
    const auto axis = static_cast<std::size_t>(face / 2);
    float left = 1, top = 1, right = 0, bottom = 0;
    for (int corner = 0; corner < 8; ++corner) {
        Vec3 d{};
        for (std::size_t k = 0; k < 3; ++k) {
            d[k] = (corner >> k & 1 ? high[k] : low[k]) - lamp.position[k];
        }
        const float ahead = face % 2 ? d[axis] : -d[axis];
        if (!(ahead > kLampNear)) {
            return 0xFFFF0000U;
        }
        const float u = 0.5f + 0.5f * kLampViewScale * d[(axis + 1) % 3] / ahead, v = 0.5f - 0.5f * kLampViewScale * d[(axis + 2) % 3] / ahead;
        left = std::min(left, u);
        right = std::max(right, u);
        top = std::min(top, v);
        bottom = std::max(bottom, v);
    }
    const auto edge = [](float at, float round) { return static_cast<std::uint32_t>(std::clamp(at * 255 + round, 0.0f, 255.0f)); };
    std::uint32_t l = edge(left, -8), t = edge(top, -8), r = edge(right, 9), b = edge(bottom, 9);
    if (part != 0) {
        l = std::min(l, part & 255U);
        t = std::min(t, part >> 8 & 255U);
        r = std::max(r, part >> 16 & 255U);
        b = std::max(b, part >> 24);
    }
    return l | t << 8 | r << 16 | b << 24;
}

Mat4 lampView(const ShadowLamp& lamp, int face) {
    const auto axis = static_cast<std::size_t>(face / 2);
    const float sign = face % 2 == 0 ? -1.0f : 1.0f;
    const float far = std::max(lamp.range, kLampNear * 2);
    const float a = far / (far - kLampNear);
    Mat4 m;
    m.m = {};
    m.m[(axis + 1) % 3] = kLampViewScale;
    m.m[4 + (axis + 2) % 3] = kLampViewScale;
    m.m[8 + axis] = a * sign;
    m.m[12 + axis] = sign;
    m.m[3] = -kLampViewScale * lamp.position[(axis + 1) % 3];
    m.m[7] = -kLampViewScale * lamp.position[(axis + 2) % 3];
    m.m[11] = -a * sign * lamp.position[axis] - a * kLampNear;
    m.m[15] = -sign * lamp.position[axis];
    return m;
}

} // namespace ts2::render
