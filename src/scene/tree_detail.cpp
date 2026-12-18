#include "scene/tree_detail.hpp"

#include "scene/builder.hpp"
#include "scene/lighter_mesh.hpp"
#include "scene/object_shadow.hpp"
#include "scene/tree_shape.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

namespace ts2::scene {

namespace {

constexpr std::string_view kFar = "lod90";

// A far version's mesh group or material name as the object's own model has it: names are looked up
// in any case, and differ in "LOD90" alone.
std::string ownName(const std::string& far) {
    std::string name = lower(far);
    for (auto at = name.find(kFar); at != std::string::npos; at = name.find(kFar, at)) {
        name.erase(at, kFar.size());
    }
    return name;
}

float top(const Mesh& mesh) {
    float highest = 0;
    for (const auto& p : mesh.primitives) {
        for (std::size_t i = 2; i < p.positions.size(); i += 3) {
            highest = std::max(highest, p.positions[i]);
        }
    }
    return highest;
}

// The simple model's round shadow in place of the detailed one's own, which lies too low for the
// neighborhood's uneven ground.
void takeShadow(Mesh& detailed, const Mesh& simple) {
    std::erase_if(detailed.primitives, [](const Primitive& p) { return objectshadow::isShadowGroup(p.group); });
    for (const auto& p : simple.primitives) {
        if (p.group.ends_with("_shadows") || p.group == "neighborhood_roundshadow") {
            detailed.primitives.push_back(p);
        }
    }
}

// The neighborhood has seven birches, drawn with pictures of them. Only the single one has a detailed
// model. The other six ("treeBirch01" to "treeBirch06") get it too, shaped and tinted like each.
int detailedBirch(SceneBuilder& builder, int kind, int mesh) {
    const int own = builder.model("treeBirchSingle", {});
    auto& meshes = builder.scene().meshes;
    if (own < 0 || static_cast<std::size_t>(std::max(own, mesh)) >= meshes.size() || !meshes[static_cast<std::size_t>(own)].skin.empty()) {
        return -1;
    }
    const Mesh& simple = meshes[static_cast<std::size_t>(mesh)];
    Mesh shaped = shapedTree(builder.scene(), meshes[static_cast<std::size_t>(own)], simple, kind);
    if (shaped.primitives.empty()) {
        return -1;
    }
    makeLighter(shaped);
    takeShadow(shaped, simple);
    meshes.push_back(std::move(shaped));
    return static_cast<int>(meshes.size() - 1);
}

// The neighborhood's three pines ("treePine01" to "treePine03") are drawn with pictures of them. No lot
// plant goes by their names, so they get the lots' small Douglas fir, shaped and tinted like each.
int detailedPine(SceneBuilder& builder, int mesh) {
    const int own = builder.model("treeDouglasFirSmall", {});
    auto& meshes = builder.scene().meshes;
    if (own < 0 || static_cast<std::size_t>(std::max(own, mesh)) >= meshes.size() || !meshes[static_cast<std::size_t>(own)].skin.empty()) {
        return -1;
    }
    const Mesh& simple = meshes[static_cast<std::size_t>(mesh)];
    Mesh shaped = shapedPine(builder.scene(), meshes[static_cast<std::size_t>(own)], simple);
    if (shaped.primitives.empty()) {
        return -1;
    }
    makeLighter(shaped);
    takeShadow(shaped, simple);
    meshes.push_back(std::move(shaped));
    return static_cast<int>(meshes.size() - 1);
}

// The hedgerow, nine bushes drawn with pictures, gets the hibiscus tree's leaves. No lot plant of the game
// is a full hedgerow.
int detailedHedge(SceneBuilder& builder, int mesh) {
    const int own = builder.model("treeHibiscus", {});
    auto& meshes = builder.scene().meshes;
    if (own < 0 || static_cast<std::size_t>(std::max(own, mesh)) >= meshes.size() || !meshes[static_cast<std::size_t>(own)].skin.empty()) {
        return -1;
    }
    const Mesh& simple = meshes[static_cast<std::size_t>(mesh)];
    Mesh shaped = shapedHedge(builder.scene(), meshes[static_cast<std::size_t>(own)], simple);
    if (shaped.primitives.empty()) {
        return -1;
    }
    makeLighter(shaped);
    takeShadow(shaped, simple);
    meshes.push_back(std::move(shaped));
    return static_cast<int>(meshes.size() - 1);
}

// The two clumps of trees and the tree with a fence are drawn with the birches' pictures, so each of their
// trees gets the single birch's model.
int detailedClump(SceneBuilder& builder, int mesh) {
    const int own = builder.model("treeBirchSingle", {});
    auto& meshes = builder.scene().meshes;
    if (own < 0 || static_cast<std::size_t>(std::max(own, mesh)) >= meshes.size() || !meshes[static_cast<std::size_t>(own)].skin.empty()) {
        return -1;
    }
    const Mesh& simple = meshes[static_cast<std::size_t>(mesh)];
    Mesh shaped = shapedClump(builder.scene(), meshes[static_cast<std::size_t>(own)], simple);
    if (shaped.primitives.empty()) {
        return -1;
    }
    makeLighter(shaped);
    takeShadow(shaped, simple);
    meshes.push_back(std::move(shaped));
    return static_cast<int>(meshes.size() - 1);
}

int detailed(SceneBuilder& builder, const std::string& model, int mesh, const std::vector<scenegraph::MaterialOverride>& colours, bool fitHeight) {
    if (mesh < 0 || model.size() <= kFar.size() || !lower(model).ends_with(kFar)) {
        return -1;
    }
    const int own = builder.model(model.substr(0, model.size() - kFar.size()), colours);
    auto& meshes = builder.scene().meshes;
    if (own < 0 || static_cast<std::size_t>(std::max(own, mesh)) >= meshes.size()) {
        return -1;
    }
    Mesh fitted = meshes[static_cast<std::size_t>(own)];
    const float scale = top(meshes[static_cast<std::size_t>(mesh)]) / top(fitted);
    // A model more than twice as high or low is some other plant.
    if (!std::isfinite(scale) || scale < 0.5f || scale > 2 || !fitted.skin.empty()) {
        return -1;
    }
    if (fitHeight) {
        for (auto& p : fitted.primitives) {
            for (float& v : p.positions) {
                v *= scale;
            }
        }
    }
    makeLighter(fitted);
    takeShadow(fitted, meshes[static_cast<std::size_t>(mesh)]);
    meshes.push_back(std::move(fitted));
    return static_cast<int>(meshes.size() - 1);
}

} // namespace

int detailedPlant(SceneBuilder& builder, const std::string& model, int mesh) {
    constexpr std::string_view kBirch = "treebirch0";
    if (const std::string name = lower(model); mesh >= 0 && name.size() == kBirch.size() + 1 && name.starts_with(kBirch)) {
        return detailedBirch(builder, name.back() - '0', mesh);
    }
    constexpr std::string_view kPine = "treepine0";
    if (const std::string name = lower(model); mesh >= 0 && name.size() == kPine.size() + 1 && name.starts_with(kPine)) {
        return detailedPine(builder, mesh);
    }
    if (mesh >= 0 && lower(model) == "neighborhood_hedgerow") {
        return detailedHedge(builder, mesh);
    }
    if (const std::string name = lower(model);
        mesh >= 0 && (name == "neighborhoodtreeclump1" || name == "neighborhoodtreeclump2" || name == "neighborhoodtreebirchfenced")) {
        return detailedClump(builder, mesh);
    }
    return detailed(builder, model, mesh, {}, true);
}

std::vector<int> plantLooks(SceneBuilder& builder, const std::string& model, int mesh, int detail, std::map<int, int>& softened) {
    const std::string name = lower(model);
    auto& meshes = builder.scene().meshes;
    int shown = detail;
    if (detail < 0 && mesh >= 0 && static_cast<std::size_t>(mesh) < meshes.size() && (name.starts_with("tree") || name.starts_with("forest_"))) {
        Mesh soft = softerGreens(builder.scene(), meshes[static_cast<std::size_t>(mesh)], softened);
        meshes.push_back(std::move(soft));
        shown = static_cast<int>(meshes.size() - 1);
    }
    std::vector<int> looks{shown};
    // The models that start with "tree_" are rows of trees.
    if (!name.starts_with("tree") || name.starts_with("tree_") || shown < 0 || static_cast<std::size_t>(shown) >= meshes.size() ||
        !meshes[static_cast<std::size_t>(shown)].skin.empty()) {
        return looks;
    }
    for (std::size_t look = 1; look < kTreeLooks; ++look) {
        Mesh varied = variedTree(builder.scene(), meshes[static_cast<std::size_t>(shown)], look);
        meshes.push_back(std::move(varied));
        looks.push_back(static_cast<int>(meshes.size() - 1));
    }
    return looks;
}

std::size_t plantLookAt(const std::array<float, 3>& position, std::size_t count) {
    std::uint32_t mixed = 0x9E3779B9u;
    for (const float v : {position[0], position[1]}) {
        mixed = (mixed ^ std::bit_cast<std::uint32_t>(v)) * 0x85EBCA6Bu;
        mixed ^= mixed >> 15;
    }
    mixed *= 0xC2B2AE35u;
    mixed ^= mixed >> 16;
    return count > 0 ? mixed % count : 0;
}

int detailedLotTree(SceneBuilder& builder, const std::string& model, int mesh, const std::vector<scenegraph::MaterialOverride>& colours) {
    if (!lower(model).starts_with("tree")) {
        return -1;
    }
    std::vector<scenegraph::MaterialOverride> own;
    for (const auto& colour : colours) {
        own.push_back({ownName(colour.material), ownName(colour.group)});
        if (builder.material(own.back().material) < 0) {
            return -1;
        }
    }
    return detailed(builder, model, mesh, own, false);
}

}  // namespace ts2::scene
