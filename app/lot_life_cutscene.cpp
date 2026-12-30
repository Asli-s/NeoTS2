#include "lot_life.hpp"

#include "formats/cinematic_scene.hpp"
#include "object_materials.hpp"
#include "scene/cutscene_lights.hpp"
#include "scene/object_fade.hpp"
#include "scene/object_lights.hpp"

#include <algorithm>
#include <cstdint>
#include <utility>

namespace app {

namespace {

constexpr std::size_t kContainerField = 2;

} // namespace

std::uint32_t LotLife::cutsceneGroups(std::int16_t id) const {
    const auto& cutscene = sim_->world().cutscene();
    if (!cutscene || !cutscene->shows(id)) {
        return 0;
    }
    const auto carrying = [&](std::int16_t held) {
        return std::find_if(cutscene->actors.begin(), cutscene->actors.end(), [&](const auto& actor) { return actor.object == held; });
    };
    constexpr int kMostHolders = 8;  // a broken lot could hold things in a circle
    for (int holders = 0; holders < kMostHolders && id > 0; ++holders) {
        if (const auto actor = carrying(id); actor != cutscene->actors.end()) {
            return cutscene->scene->actors[static_cast<std::size_t>(actor - cutscene->actors.begin())].renderGroups;
        }
        const auto* object = sim_->world().find(id);
        id = object != nullptr ? object->data[kContainerField] : std::int16_t{0};
    }
    return 0;
}

bool LotLife::lightCutscene(ts2::scene::Scene& scene, const ts2::scene::ScenePose& pose, const ts2::scene::Transform& origin) {
    namespace lights = ts2::scene::cutscenelights;
    const auto& cutscene = sim_->world().cutscene();
    if (!cutscene || !cutscene->playing || !scene.thingLights || !scene.roomAt) {
        return endCutsceneLights(scene);
    }
    const ts2::sim::SimObject* prop = nullptr;
    for (std::size_t i = 0; i < cutscene->actors.size(); ++i) {
        if (cutscene->actors[i].created && cutscene->scene->actors[i].model == lights::kModel) {
            prop = sim_->world().find(cutscene->actors[i].object);
        }
    }
    if (prop == nullptr || !prop->animation) {
        return endCutsceneLights(scene);
    }
    if (!cutsceneRig_) {
        cutsceneRig_ = std::make_unique<lights::LightRig>(lights::load(assets_, std::string(lights::kModel)));
    }
    const auto clip = cutsceneRig_->rig ? animations_.bound(cutsceneRig_->rig, prop->animation->name, prop->animation->flipped) : nullptr;
    if (!clip) {
        return endCutsceneLights(scene);
    }
    const float ms = clipMs(*prop->animation, clip->animation->duration, drawnMs());
    const auto toLot = lotFrame_.rigidInverse();
    const auto place = toLot * origin;
    // The lights stay lights of the room the rig was put in, however far the clip moves them.
    const std::int16_t room = scene.roomAt(prop->level - 1, place.m[3], place.m[7]);

    std::map<std::size_t, CutsceneLit> lit;
    const auto take = [&](std::size_t instance, const ts2::scene::Transform& inLot, int storey, std::uint32_t groups) {
        if (groups != 0 && instance < scene.instances.size()) {
            lit.insert_or_assign(instance, CutsceneLit{inLot, storey, groups});
        }
    };
    for (const auto& placed : scene.placedObjects) {
        if (placed.instance < scene.instances.size() && placed.object <= static_cast<std::uint32_t>(INT16_MAX)) {
            const auto& instance = scene.instances[placed.instance];
            take(placed.instance, toLot * instance.transform, instance.level - scene.groundLevel, cutsceneGroups(static_cast<std::int16_t>(placed.object)));
        }
    }
    for (const auto& actor : scene.actors) {
        const auto* sim = actor.object != 0 && actor.object <= static_cast<std::uint32_t>(INT16_MAX) ? sim_->world().find(static_cast<std::int16_t>(actor.object)) : nullptr;
        if (sim == nullptr) {
            continue;
        }
        const auto inLot = toLot * actor.place;
        const std::uint32_t groups = cutsceneGroups(sim->id);
        for (const auto& skinned : actor.skinned) {
            take(skinned.instance, inLot, sim->level - 1, groups);
        }
        for (const auto& held : actor.held) {
            if (const auto known = lit.find(held.instance); known != lit.end()) {
                known->second.inLot = inLot;
                known->second.storey = sim->level - 1;
            }
        }
    }
    for (const auto& [instance, was] : std::exchange(cutsceneLit_, {})) {
        if (!lit.contains(instance)) {
            relight(scene, instance, was.inLot, was.storey);
        }
    }
    ts2::scene::objectlights::SceneLamps lamps;
    std::uint32_t lampsOf = 0;
    for (const auto& [instance, at] : lit) {
        if (at.groups != lampsOf) {
            lamps.lamps = lights::shining(*cutsceneRig_, *clip, ms, place, room, at.groups);
            lampsOf = at.groups;
        }
        const auto box = ts2::scene::objectfade::drawnBox(scene, pose, instance);
        if (!box) {
            continue;
        }
        for (std::size_t c = 0; c < lamps.corners.size(); ++c) {
            auto& corner = lamps.corners[c];
            for (std::size_t k = 0; k < corner.size(); ++k) {
                corner[k] = (c >> k & 1) != 0 ? box->high[k] : box->low[k];
            }
            toLot.apply(corner.data(), true);
        }
        giveLights(scene, instance, at.inLot, at.storey, &lamps);
    }
    cutsceneLit_ = std::move(lit);
    // Each frame of moving lights adds sets.
    constexpr std::size_t kManyLightSets = 1024;
    return scene.lightSets.size() > kManyLightSets && ts2::scene::objectlights::dropUnusedLightSets(scene);
}

bool LotLife::endCutsceneLights(ts2::scene::Scene& scene) {
    for (const auto& [instance, was] : std::exchange(cutsceneLit_, {})) {
        relight(scene, instance, was.inLot, was.storey);
    }
    return false;
}

} // namespace app
