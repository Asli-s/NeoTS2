#pragma once

#include "scene/rig.hpp"
#include "scene/scene.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace ts2::scene {

// The bits of a Sim's person data 0x1E, the censorship flags: which parts of its body are covered with
// coarse blocks. Scripts set them in the shower, on the toilet, as it changes clothes or feeds a baby.
enum CensorFlag : std::uint16_t {
    kCensorPelvis = 0x01,
    kCensorChest = 0x02,  // only a female Sim's
    kCensorHead = 0x04,
    kCensorLeftHand = 0x08,
    kCensorRightHand = 0x10,
    kCensorLeftFoot = 0x20,
    kCensorRightFoot = 0x40,
    kCensorWhole = 0x80,  // all of these parts, in one box
};

// A box in the world whose place on the screen is covered.
struct CensorBox {
    std::array<float, 3> low{}, high{};
    std::size_t instance = 0;  // one of the Sim's, whose being shown decides for the box
};

// The boxes of one Sim as posed, from its Actor::censor flags. The hips and the chest share one box, and
// the head, the hands and the feet have one each.
void censorBoxes(const Scene& scene, const Actor& actor, const ScenePose& pose, std::vector<CensorBox>& out);

// The boxes of all the scene's Sims.
[[nodiscard]] std::vector<CensorBox> censorBoxes(const Scene& scene, const ScenePose& pose);

} // namespace ts2::scene
