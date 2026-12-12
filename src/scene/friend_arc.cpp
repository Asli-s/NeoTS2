#include "scene/friend_arc.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace ts2::scene {

namespace {

using Vec3 = std::array<float, 3>;

constexpr float kRadius = 1;
constexpr std::uint32_t kAround = 8;  // the last point on the first
constexpr std::uint32_t kAlong = 32;
constexpr float kAngle = 45.0f * std::numbers::pi_v<float> / 180;

Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

Vec3 unit(const Vec3& v) {
    const float length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    return length > 0 ? Vec3{v[0] / length, v[1] / length, v[2] / length} : v;
}

} // namespace

Primitive friendArc(const Vec3& from, const Vec3& to, int material) {
    Primitive p;
    p.material = material;
    const float dx = to[0] - from[0], dy = to[1] - from[1];
    const float distance = std::hypot(dx, dy);
    if (!(distance > 0) || !std::isfinite(distance)) {
        return p;
    }
    const float top = std::max(from[2], to[2]) + std::tan(kAngle) * distance * 0.25f;
    const Vec3 a{from[0] + dx * 0.25f, from[1] + dy * 0.25f, top}, b{from[0] + dx * 0.75f, from[1] + dy * 0.75f, top};
    for (std::uint32_t ring = 0; ring < kAlong; ++ring) {
        const float t = static_cast<float>(ring) / (kAlong - 1), s = 1 - t;
        Vec3 at{}, along{}, bend{};
        for (std::size_t k = 0; k < 3; ++k) {
            at[k] = s * s * s * from[k] + 3 * s * s * t * a[k] + 3 * s * t * t * b[k] + t * t * t * to[k];
            along[k] = 3 * s * s * (a[k] - from[k]) + 6 * s * t * (b[k] - a[k]) + 3 * t * t * (to[k] - b[k]);
            bend[k] = 6 * s * (b[k] - 2 * a[k] + from[k]) + 6 * t * (to[k] - 2 * b[k] + a[k]);
        }
        along = unit(along);
        const Vec3 inward = unit(cross(along, cross(bend, along))), side = cross(along, inward);
        for (std::uint32_t k = 0; k < kAround; ++k) {
            const float angle = 2 * std::numbers::pi_v<float> * static_cast<float>(k) / (kAround - 1);
            const float c = std::cos(angle), d = std::sin(angle);
            for (std::size_t axis = 0; axis < 3; ++axis) {
                const float out = inward[axis] * c + side[axis] * d;
                p.positions.push_back(at[axis] + out * kRadius);
                p.normals.push_back(out);
            }
            p.uvs.insert(p.uvs.end(), {0, 0});
        }
    }
    for (const bool outer : {false, true}) {
        for (std::uint32_t ring = 0; ring + 1 < kAlong; ++ring) {
            for (std::uint32_t k = 0; k + 1 < kAround; ++k) {
                const std::uint32_t here = ring * kAround + k, next = here + kAround;
                if (outer) {
                    p.indices.insert(p.indices.end(), {here, here + 1, next + 1, here, next + 1, next});
                } else {
                    p.indices.insert(p.indices.end(), {next, next + 1, here + 1, next, here + 1, here});
                }
            }
        }
    }
    return p;
}

} // namespace ts2::scene
