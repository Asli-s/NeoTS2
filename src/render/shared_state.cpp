#include "render/shared_state.hpp"

#include "render/frame_plan.hpp"

#include <algorithm>
#include <utility>

namespace ts2::render {

void RendererState::show(std::vector<std::uint8_t> visible) {
    visible_ = std::move(visible);
}

bool RendererState::posedInView(std::size_t instance, const Camera& camera, unsigned width, unsigned height) const {
    if (!drawScene_ || instance >= instances_.size() || instances_[instance].mesh < 0 || instance >= jointBase_.size() ||
        jointBase_[instance] < 0 || (instance < visible_.size() && !visible_[instance])) {
        return false;
    }
    return instance >= skinBoxes_.size() || !skinBoxes_[instance].valid ||
           !boxOutside(FrameView::make(camera, width, height).viewProjection, skinBoxes_[instance].low, skinBoxes_[instance].high);
}

void RendererState::showSprites(std::vector<Sprite>& sprites, bool scene) {
    sprites_.swap(sprites);
    drawScene_ = scene;
}

void RendererState::setJoints(std::size_t instance, const std::vector<scene::Transform>& joints) {
    if (instance >= jointBase_.size() || joints.empty()) {
        return;
    }
    // An instance keeps its place in the buffer while its joints fit there, so the buffer only grows
    // when an instance needs more of them than before.
    if (jointBase_[instance] < 0 || jointCount_[instance] < static_cast<int>(joints.size())) {
        jointBase_[instance] = static_cast<int>(jointData_.size() / 12);
        jointCount_[instance] = static_cast<int>(joints.size());
        jointData_.resize(jointData_.size() + joints.size() * 12);
    }
    float* out = &jointData_[static_cast<std::size_t>(jointBase_[instance]) * 12];
    for (const auto& j : joints) {
        std::copy(j.m.begin(), j.m.end(), out);
        out += 12;
    }
    jointsChanged_ = true;
    // Its box is of the old pose until the next frame makes the boxes again, so a picture drawn before
    // then (a portrait) must not cull by it.
    if (instance < skinBoxes_.size()) {
        skinBoxes_[instance].valid = false;
    }
}

void RendererState::setMorphWeights(std::size_t instance, const std::vector<float>& weights) {
    if (instance >= morphBase_.size() || weights.empty()) {
        return;
    }
    // Room for them in whole matrices' worth of floats, kept while they fit, as for joints.
    const int room = static_cast<int>((weights.size() + 11) / 12 * 12);
    if (morphBase_[instance] < 0 || morphRoom_[instance] < room) {
        morphBase_[instance] = static_cast<int>(jointData_.size() / 12);
        morphRoom_[instance] = room;
        jointData_.resize(jointData_.size() + static_cast<std::size_t>(room));
    }
    float* out = &jointData_[static_cast<std::size_t>(morphBase_[instance]) * 12];
    std::fill_n(out, morphRoom_[instance], 0.0f);
    std::copy(weights.begin(), weights.end(), out);
    jointsChanged_ = true;
}

void RendererState::setEyes(std::size_t instance, const std::array<float, 4>& eyes) {
    if (instance >= instances_.size()) {
        return;
    }
    if (eyes_.size() <= instance) {
        eyes_.resize(instance + 1, std::array<float, 4>{});
    }
    eyes_[instance] = eyes;
}

std::array<float, 4> RendererState::eyesOf(std::size_t instance) const {
    return instance < eyes_.size() ? eyes_[instance] : std::array<float, 4>{};
}

std::uint32_t RendererState::morphRow(std::size_t instance) const {
    return instance < morphBase_.size() && morphBase_[instance] >= 0 ? static_cast<std::uint32_t>(morphBase_[instance]) * 3 : kNoMorphWeights;
}

void RendererState::setPlace(std::size_t instance, const scene::Transform& transform) {
    if (instance < instances_.size()) {
        instances_[instance].transform = transform;
        instanceChanged(instance);
    }
}

void RendererState::setMaterials(std::size_t instance, std::vector<int> materials) {
    if (instance >= instances_.size()) {
        return;
    }
    if (instanceMaterials_.size() <= instance) {
        instanceMaterials_.resize(instance + 1);
    }
    instanceMaterials_[instance] = std::move(materials);
}

void RendererState::changeMaterials(const scene::Scene& scene, const std::vector<int>& indexes) {
    for (const int index : indexes) {
        const auto at = static_cast<std::size_t>(index);
        if (index >= 0 && at < materials_.size() && at < scene.materials.size()) {
            materials_[at] = scene.materials[at];
        }
    }
}

void RendererState::setInstance(const scene::Scene& scene, std::size_t index) {
    if (index >= scene.instances.size()) {
        return;
    }
    const scene::Instance& instance = scene.instances[index];
    addLightSets(scene);
    if (index < instances_.size()) {
        instances_[index] = instance;
    }
    // A Sim's new parts can come before instances made just before them. Those are taken from the
    // scene as it is now.
    while (instances_.size() <= index) {
        const std::size_t at = instances_.size();
        instances_.push_back(scene.instances[at]);
        jointBase_.push_back(-1);
        jointCount_.push_back(0);
        morphBase_.push_back(-1);
        morphRoom_.push_back(0);
        instanceChanged(at);
    }
    instanceChanged(index);
    if (index < instanceMaterials_.size()) {
        instanceMaterials_[index].clear();
    }
}

void RendererState::setLights(const scene::Scene& scene, std::size_t index) {
    if (index >= instances_.size() || index >= scene.instances.size()) {
        return;
    }
    addLightSets(scene);
    instances_[index].lightSet = scene.instances[index].lightSet;
    instances_[index].partLightSets = scene.instances[index].partLightSets;
    instances_[index].sun = scene.instances[index].sun;
    instances_[index].sunBefore = scene.instances[index].sunBefore;
    instances_[index].skirtScale = scene.instances[index].skirtScale;
    instances_[index].seaNight = scene.instances[index].seaNight;
    if (scene.instances[index].skirtSand != 0) {
        instances_[index].shapeColor = scene.instances[index].shapeColor;
    }
}

void RendererState::replaceLightSets(const scene::Scene& scene) {
    lightSets_ = scene.lightSets;
    for (std::size_t i = 0; i < instances_.size() && i < scene.instances.size(); ++i) {
        instances_[i].lightSet = scene.instances[i].lightSet;
        instances_[i].partLightSets = scene.instances[i].partLightSets;
    }
}

void RendererState::addLightSets(const scene::Scene& scene) {
    if (scene.lightSets.size() > lightSets_.size()) {
        lightSets_.insert(lightSets_.end(), scene.lightSets.begin() + static_cast<std::ptrdiff_t>(lightSets_.size()), scene.lightSets.end());
    }
}

void RendererState::copyScene(PreparedBase& to, const scene::Scene& scene) {
    to.materials = scene.materials;
    to.instances = scene.instances;
    to.objectLighting = scene.objectLighting;
    to.lightSets = scene.lightSets;
}

void RendererState::lendScene(PreparedBase& prepared, InstanceState& kept) {
    std::swap(materials_, prepared.materials);
    std::swap(instances_, prepared.instances);
    std::swap(instanceBlocks_, kept.instanceBlocks);
    std::swap(skinBoxes_, kept.skinBoxes);
    std::swap(blockMeshes_, kept.blockMeshes);
    std::swap(blockMeshCount_, kept.blockMeshCount);
    std::swap(objectLighting_, prepared.objectLighting);
    std::swap(lightSets_, prepared.lightSets);
    std::swap(visible_, kept.visible);
    std::swap(instanceMaterials_, kept.instanceMaterials);
    std::swap(jointBase_, kept.jointBase);
    std::swap(jointCount_, kept.jointCount);
    std::swap(morphBase_, kept.morphBase);
    std::swap(morphRoom_, kept.morphRoom);
    std::swap(eyes_, kept.eyes);
    std::swap(jointData_, kept.jointData);
    std::swap(shadows_, kept.shadows);
    // A scene lent for the first time starts with no pose. Either scene's poses go to the GPU again,
    // as the other's were there.
    if (jointBase_.size() != instances_.size()) {
        jointBase_.assign(instances_.size(), -1);
        jointCount_.assign(instances_.size(), 0);
        morphBase_.assign(instances_.size(), -1);
        morphRoom_.assign(instances_.size(), 0);
    }
    jointsChanged_ = true;
}

void RendererState::swapScene(PreparedBase& prepared) {
    std::swap(materials_, prepared.materials);
    std::swap(instances_, prepared.instances);
    instanceBlocks_.clear();
    skinBoxes_.clear();
    instanceMaterials_.clear();
    std::swap(objectLighting_, prepared.objectLighting);
    std::swap(lightSets_, prepared.lightSets);
    visible_.clear();
    jointBase_.assign(instances_.size(), -1);
    jointCount_.assign(instances_.size(), 0);
    morphBase_.assign(instances_.size(), -1);
    morphRoom_.assign(instances_.size(), 0);
    jointData_.clear();
    eyes_.clear();
    shadows_ = {};
    censorBoxes_.clear();
}

} // namespace ts2::render
