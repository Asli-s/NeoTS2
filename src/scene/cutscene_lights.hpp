#pragma once

#include "formats/anim.hpp"
#include "scene/object_lights.hpp"
#include "scene/rig.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace ts2::scene {

class Assets;

// Some cutscenes bring twelve lights in three sets. A set lights only the actors that ask for it and what
// they carry, on top of the room's lights.
namespace cutscenelights {

constexpr std::string_view kModel = "cineLightRig-template";

struct LightRig {
    std::shared_ptr<const Rig> rig;
    struct Light {
        std::string name;
        int node = -1;
        std::uint32_t set = 0;  // its bit in cinematic::Actor::renderGroups
        objectlights::LampLight lamp;
    };
    std::vector<Light> lights;
};

LightRig load(Assets& assets, const std::string& model);

// "spot2a" is of the second set. 0 for any other name.
std::uint32_t setOf(std::string_view name);

// A light the clip gives no strength stays off.
std::vector<objectlights::LampLight> shining(const LightRig& lights, const RigAnimation& clip, float ms, const Transform& place, std::int16_t room,
                                             std::uint32_t groups);

} // namespace cutscenelights

} // namespace ts2::scene
