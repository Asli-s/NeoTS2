#include "sims_in_view.hpp"

#include <cmath>

namespace app {

const std::vector<std::int16_t>& simsInView(const ts2::scene::Scene& scene, const ts2::render::Camera& c, int width, int height) {
    using ts2::render::Vec3;
    thread_local std::vector<std::int16_t> seen;
    seen.clear();
    if (width <= 0 || height <= 0) {
        return seen;
    }
    const float aspect = static_cast<float>(width) / static_cast<float>(height);
    const float tx = c.fovX > 0 ? std::tan(c.fovX / 2) : std::tan(c.fovY / 2) * aspect;
    const float ty = tx / aspect;
    const Vec3 f = ts2::render::normalize(ts2::render::sub(c.target, c.eye));
    const Vec3 s = ts2::render::normalize(ts2::render::cross(f, {0, 0, 1}));
    const Vec3 u = ts2::render::cross(s, f);
    constexpr float kMiddleHeight = 0.8f;
    for (const auto& actor : scene.actors) {
        const Vec3 p = ts2::render::sub({actor.place.m[3], actor.place.m[7], actor.place.m[11] + kMiddleHeight}, c.eye);
        const float z = ts2::render::dot(p, f);
        if (actor.object != 0 && z > 0 && std::abs(ts2::render::dot(p, s)) <= z * tx && std::abs(ts2::render::dot(p, u)) <= z * ty) {
            seen.push_back(static_cast<std::int16_t>(actor.object));
        }
    }
    return seen;
}

} // namespace app
