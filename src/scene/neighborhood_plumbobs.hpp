#pragma once

#include "formats/effects.hpp"
#include "scene/builder.hpp"
#include "scene/scene.hpp"

#include <array>
#include <cstddef>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace ts2::scene {

// The plumbobs the game shows over lots in the neighborhood view: one visual effect per lot (the
// green plumbob over a lived-in house), whose metaparticle plays a bundle of particle systems (the
// spinning shape, its glows and shines), some of them in an effect inside the bundle. Only what
// those bundles use is played: systems that keep one particle alive or emit one at a time, with a
// fixed life and spawn point. Others are left out.

// The name the plumbobs' instances are placed under.
inline constexpr const char* kNeighborhoodPlumbobName = "neighborhood plumbob";

class NeighborhoodPlumbobs {
public:
    // Adds effect `effect` of `file` at each of `anchors` (where the game starts the effect). Returns
    // how many particle systems each one plays, 0 when the effect is missing or plays none.
    std::size_t add(SceneBuilder& builder, const effects::File& file, const std::string& effect,
                    const std::vector<std::array<float, 3>>& anchors);

    // Where each part is drawn `seconds` after the neighborhood opened, for a camera whose right
    // and up directions (unit, in the world) are given: sprites face the camera.
    void place(double seconds, const std::array<float, 3>& right, const std::array<float, 3>& up,
               std::vector<std::pair<std::size_t, Transform>>& out) const;

    // Moves the effects started at `from` to start at `to` (a lot that was moved).
    void move(const std::array<float, 3>& from, const std::array<float, 3>& to);

    // Shows each effect for which `shown` (given where it starts and its name) is true, and hides
    // the others. Every effect added shows until this is called.
    void show(const std::function<bool(const std::array<float, 3>& anchor, const std::string& effect)>& shown);

    // Takes in `more`'s effects, whose instances start at `instanceOffset` in the scene.
    void append(NeighborhoodPlumbobs&& more, std::size_t instanceOffset);

    bool empty() const { return parts_.empty(); }

private:
    struct Part {
        std::size_t instance = 0;
        std::size_t block = 0;      // in blocks_
        std::array<float, 3> at{};  // where its particle is
        float scale = 1;            // the metaparticle's size
        // Added to `at` in a frame turned to the camera (towards it, its right, its up), for a part of an
        // effect inside the bundle that faces the camera.
        std::array<float, 3> facing{};
        std::array<float, 3> anchor{};  // where its effect starts
        std::size_t effect = 0;         // in effects_
        bool shown = true;
    };
    std::vector<effects::ParticleBlock> blocks_;
    std::vector<Part> parts_;
    std::vector<std::string> effects_;  // the effects' names
};

} // namespace ts2::scene
