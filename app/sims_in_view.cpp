#include "sims_in_view.hpp"

#include <algorithm>

namespace app {

const std::vector<std::int16_t>& simsInView(const ts2::scene::Scene& scene, const ts2::render::IRenderer& renderer,
                                            const ts2::render::Camera& c, int width, int height) {
    thread_local std::vector<std::int16_t> seen;
    seen.clear();
    if (width <= 0 || height <= 0) {
        return seen;
    }
    for (const auto& actor : scene.actors) {
        const auto part = std::ranges::find_if(actor.skinned, [&](const ts2::scene::Actor::Skinned& s) {
            return s.instance < scene.instances.size() && scene.instances[s.instance].mesh >= 0;
        });
        if (actor.object != 0 && part != actor.skinned.end() &&
            renderer.posedInView(part->instance, c, static_cast<unsigned>(width), static_cast<unsigned>(height))) {
            seen.push_back(static_cast<std::int16_t>(actor.object));
        }
    }
    return seen;
}

} // namespace app
