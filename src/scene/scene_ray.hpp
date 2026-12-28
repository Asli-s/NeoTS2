#pragma once

#include "scene/rig.hpp"
#include "scene/scene.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace ts2::scene {

// Rays through a lot's scene as it is drawn, for the RayTrace primitive: what they meet among the
// shown objects, Sims (as posed), walls (the version shown: cut walls are low) and floors. Objects and
// Sims are met where the mouse would pick them. Rays pass through water.
class SceneRays {
public:
    explicit SceneRays(const Scene& scene) : scene_(scene) {}

    // A point on a lot object or Sim (by game object id): `kind` 0 three quarters up the middle of
    // its model's bounds (which always hold the model's origin), 1 a Sim's targeting slot `slot` (see
    // locate), 3 its containment slot `slot`.
    struct Point {
        std::uint32_t object = 0;
        int kind = 0;
        std::size_t slot = 0;
        // A place in an object's model, used in place of `kind` and `slot` when set.
        std::optional<Transform> local;
    };
    struct Hit {
        enum class Kind : std::uint8_t { Object, Floor, Wall };
        Kind kind = Kind::Object;
        std::uint32_t object = 0;
        float t = 0;  // along the ray, 0 to 1
        int level = 0;  // of a floor
        std::array<float, 3> point{};
    };
    struct Result {
        std::vector<Hit> hits;  // nearest first
        bool slotMissing = false;
        bool objectMissing = false;  // a point's object isn't drawn
    };
    // Where a point is in the world, and the transform it faces by. Sets `slotMissing` when the
    // object has no such slot and `objectMissing` when the object isn't drawn (nullopt then). The
    // caller finds an object's targeting and routing slots (kinds 1 and 2) and passes them in as
    // `local`. Without it they count as missing.
    std::optional<Transform> locate(const Point& point, const ScenePose& pose, bool& slotMissing, bool& objectMissing);
    // From one point to another, or (no `to`) 128 tiles ahead of `from` (its facing's +y).
    // `visible` says which instances are shown (all when empty). `pose` places the Sims.
    Result trace(const Point& from, const std::optional<Point>& to, const ScenePose& pose,
                 const std::vector<std::uint8_t>& visible);

private:
    struct Box {
        std::array<float, 3> low{}, high{};
    };
    const Box& primitiveBox(std::size_t mesh, std::size_t primitive, bool drawn);

    const Scene& scene_;
    std::vector<std::vector<std::optional<Box>>> boxes_, drawnBoxes_;  // per mesh and primitive
};

} // namespace ts2::scene
