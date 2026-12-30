#include "lot_life.hpp"

#include "diag/log.hpp"
#include "scene/builder.hpp"
#include "scene/model_detail.hpp"
#include "scene/parallel.hpp"
#include "scene/rig.hpp"

#include <algorithm>
#include <cstdint>
#include <exception>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace app {

// A mesh keeps its place in the scene, so everything that shows it shows the new one. Meshes from a worker
// that began before the change are found here too.
void LotLife::remakeForDetail(ts2::scene::Scene& scene) {
    const std::size_t first = std::exchange(meshesAtDetail_, scene.meshes.size());
    if (first >= scene.meshes.size()) {
        return;
    }
    const auto detail = ts2::scene::modelDetail();
    std::vector<std::size_t> outdated;
    for (std::size_t i = first; i < scene.meshes.size(); ++i) {
        if (const auto& recipe = scene.meshes[i].recipe; recipe && recipe->looksDifferent(detail)) {
            outdated.push_back(i);
        }
    }
    if (outdated.empty()) {
        return;
    }
    std::vector<std::optional<ts2::scene::Mesh>> made(outdated.size());
    ts2::scene::forEachIndex(outdated.size(), [&](std::size_t k) {
        const auto& old = scene.meshes[outdated[k]];
        try {
            made[k] = ts2::scene::SceneBuilder(assets_).remade(old, scene.materials);
        } catch (const std::exception& ex) {
            ts2::diag::warnOnce(std::format("{} keeps its level of detail: {}", old.name, ex.what()));
        }
    });
    std::vector<bool> remade(scene.meshes.size(), false);
    std::size_t count = 0;
    for (std::size_t k = 0; k < outdated.size(); ++k) {
        if (made[k]) {
            scene.meshes[outdated[k]] = std::move(*made[k]);
            remade[outdated[k]] = true;
            ++count;
            changedMeshes_.push_back(outdated[k]);
        }
    }
    const auto isRemade = [&](int mesh) { return mesh >= 0 && remade[static_cast<std::size_t>(mesh)]; };
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        if (isRemade(scene.instances[i].mesh) || isRemade(scene.instances[i].shadowMesh)) {
            changedInstances_.push_back(i);
        }
    }
    for (auto* actors : {&scene.actors, &scene.objectActors}) {
        for (auto& actor : *actors) {
            for (auto& s : actor.skinned) {
                if (actor.rig && isRemade(scene.instances[s.instance].mesh)) {
                    s.nodes = ts2::scene::skinNodes(scene.meshes[static_cast<std::size_t>(scene.instances[s.instance].mesh)], *actor.rig);
                }
            }
        }
    }
    for (const auto& placed : scene.placedObjects) {
        if (placed.instance < scene.instances.size() && placed.object <= static_cast<std::uint32_t>(INT16_MAX) && isRemade(scene.instances[placed.instance].mesh)) {
            objectMaterials_.showAgain(static_cast<std::int16_t>(placed.object));
        }
    }
    ts2::diag::info(std::format("Sim/Object Detail: {} of {} meshes built again", count, scene.meshes.size()));
}

} // namespace app
