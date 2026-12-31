// A laid rug takes no shape colour, so as in the original its own flat model is drawn over it in the
// sale colour.
#include "lot_life.hpp"

#include "formats/objd.hpp"
#include "sale_look.hpp"
#include "scene/lot_scene.hpp"

#include <cstddef>
#include <cstdint>
#include <set>
#include <utility>

namespace app {

bool LotLife::isLaidRug(const ts2::scene::Scene& scene, const ts2::scene::Instance& instance) {
    return instance.mesh >= 0 && static_cast<std::size_t>(instance.mesh) < scene.meshes.size() &&
           scene.meshes[static_cast<std::size_t>(instance.mesh)].name.ends_with(" rug");
}

std::int16_t LotLife::drawStyle(const ts2::sim::SimObject& object) const {
    constexpr std::size_t kDrawStyleField = 0x47;
    return saleStyle(object.data[kDrawStyleField], object.data[ts2::sim::shop::kFlagsField], buyOrBuild_, shopOpen_);
}

void LotLife::showSaleRugs(ts2::scene::Scene& scene) {
    if (!buyOrBuild_ && saleRugs_.empty()) {
        return;
    }
    std::set<std::uint32_t> shown;
    for (const auto& placed : scene.placedObjects) {
        if (buyOrBuild_ && showSaleRug(scene, placed)) {
            shown.insert(placed.object);
        }
    }
    for (auto& [object, rug] : saleRugs_) {
        if (rug.shown && !shown.contains(object)) {
            rug.shown = false;
            scene.instances[rug.instance].transform.m.fill(0.0f);
            changedInstances_.push_back(rug.instance);
        }
    }
}

bool LotLife::showSaleRug(ts2::scene::Scene& scene, const ts2::scene::PlacedObject& placed) {
    if (placed.object > static_cast<std::uint32_t>(INT16_MAX) || placed.instance >= scene.instances.size() || placed.model.empty() ||
        !isLaidRug(scene, scene.instances[placed.instance])) {
        return false;
    }
    const auto* object = sim_->world().find(static_cast<std::int16_t>(placed.object));
    if (object == nullptr || object->removed || handHeldParts_.contains(object->id) ||
        object->definition.field(ts2::objd::field::kType) != ts2::scene::kRugType) {
        return false;
    }
    const std::int16_t style = drawStyle(*object);
    const auto look = saleLook(style, true);
    const auto& laid = scene.instances[placed.instance];
    if (!look || laid.hidden || laid.refusedLook || (laid.shapeColor && (*laid.shapeColor)[3] == 0)) {
        return false;
    }
    const auto known = saleRugs_.find(placed.object);
    if (known != saleRugs_.end() && known->second.shown && known->second.style == style && known->second.materialVersion == object->materialVersion &&
        known->second.model == placed.model && known->second.level == laid.level && known->second.lightSet == laid.lightSet &&
        known->second.place.m == laid.transform.m) {
        return true;
    }
    ts2::scene::Instance rug = laid;
    const int mesh = objectMaterials_.model(placed.model, placed.overrides, scene);
    if (mesh < 0) {
        return false;
    }
    ts2::scene::liftRug(rug, mesh);
    // Clear of the laid rug, which has the shadow of both.
    rug.transform.m[11] += ts2::scene::kFloorLift;
    rug.shadowMesh = -1;
    rug.shapeColor = look->color;
    rug.shapeAdds = false;
    rug.refusedLook = look->adds;
    rug.whiteAmbient = look->whiteAmbient;
    rug.shapeSolid = look->solid;
    const std::size_t index = known != saleRugs_.end() ? known->second.instance : scene.instances.size();
    saleRugs_[placed.object] = {index, placed.model, object->materialVersion, style, laid.transform, rug.level, rug.lightSet, true};
    if (index < scene.instances.size()) {
        scene.instances[index] = std::move(rug);
    } else {
        scene.instances.push_back(std::move(rug));
    }
    changedInstances_.push_back(index);
    objectMaterials_.show(index, objectMaterials_.materialsOf(*object, scene.meshes[static_cast<std::size_t>(mesh)], placed.overrides, scene));
    return true;
}

} // namespace app
