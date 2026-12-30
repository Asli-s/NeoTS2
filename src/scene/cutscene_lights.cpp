#include "scene/cutscene_lights.hpp"

#include "formats/scenegraph.hpp"
#include "scene/assets.hpp"
#include "scene/lot_light_objects.hpp"

#include <algorithm>
#include <cmath>
#include <exception>
#include <map>

namespace ts2::scene::cutscenelights {

std::uint32_t setOf(std::string_view name) {
    constexpr std::size_t kNumber = 2;
    if (name.size() < kNumber) {
        return 0;
    }
    switch (name[name.size() - kNumber]) {
    case '1': return 1;
    case '2': return 2;
    case '3': return 4;
    default: return 0;
    }
}

LightRig load(Assets& assets, const std::string& model) {
    constexpr std::uint32_t kResourceNode = 0xE519C933;
    LightRig out;
    const auto file = assets.byName(kResourceNode, model + "_cres");
    if (!file) {
        return out;
    }
    std::map<std::string, scenegraph::LightResource> lights;
    try {
        lights = lightResources(assets, scenegraph::parseResourceNode(*file));
    } catch (const std::exception&) {
        return out;
    }
    auto rig = std::make_shared<Rig>(loadRig(assets, model, true));
    for (const auto& [name, light] : lights) {
        const int node = rig->find(name);
        const std::uint32_t set = setOf(name);
        if (node < 0 || set == 0) {
            continue;
        }
        objectlights::LampLight lamp;
        lamp.color = light.color;
        lamp.falloff = light.falloffRate;
        lamp.spot = light.kind == "cSpotLight";
        lamp.coneAngle = light.coneAngle;
        lamp.conePenumbra = light.conePenumbra;
        out.lights.push_back({name, node, set, lamp});
    }
    out.rig = std::move(rig);
    return out;
}

std::vector<objectlights::LampLight> shining(const LightRig& lights, const RigAnimation& clip, float ms, const Transform& place, std::int16_t room,
                                             std::uint32_t groups) {
    std::vector<objectlights::LampLight> out;
    if (!lights.rig || !clip.animation) {
        return out;
    }
    std::vector<Transform> posed;
    poseRig(*lights.rig, &clip, ms, posed);
    for (const auto& light : lights.lights) {
        // The clips also hold a colour for most lights, under a name the game's lights don't answer to,
        // so in the original they stay white.
        const anim::Channel* strength = (light.set & groups) != 0 ? clip.animation->otherChannel(light.name, "diffuseScale") : nullptr;
        if (strength == nullptr || strength->components.empty() || static_cast<std::size_t>(light.node) >= posed.size()) {
            continue;
        }
        const float scale = strength->components.front().sample(ms);
        if (!std::isfinite(scale) || scale <= 0) {
            continue;
        }
        objectlights::LampLight lamp = light.lamp;
        for (float& c : lamp.color) {
            c *= scale;
        }
        const Transform at = place * posed[static_cast<std::size_t>(light.node)];
        lamp.position = {at.m[3], at.m[7], at.m[11]};
        lamp.axis = {at.m[2], at.m[6], at.m[10]};
        lamp.room = room;
        out.push_back(lamp);
    }
    return out;
}

} // namespace ts2::scene::cutscenelights
