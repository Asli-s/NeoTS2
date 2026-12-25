#include "scene/season_dress.hpp"

#include "scene/builder.hpp"
#include "scene/tree_detail.hpp"

#include <array>

namespace ts2::scene {

namespace {

enum class Kind { Plant, LotTree, Object };

Kind kindOf(const Instance& instance) {
    return instance.ground ? Kind::Plant : instance.imposterLot ? Kind::LotTree : Kind::Object;
}

std::string keyOf(const Instance& instance) {
    std::string key = std::to_string(static_cast<int>(kindOf(instance))) + (instance.seasonal->sheltered ? "|" : ":") + lower(withoutSeason(instance.name));
    for (const auto& colour : instance.seasonal->colours) {
        key += '\n' + lower(colour.group) + '=' + lower(colour.material);
    }
    return key;
}

} // namespace

std::vector<Instance> undressedFor(const Scene& scene, const SeasonLook& look, const SeasonDresses& known) {
    std::map<std::string, Instance> wanted;
    for (const Instance& instance : scene.instances) {
        if (!instance.seasonal || instance.seasonWorn == seasonNumber(look)) {
            continue;
        }
        if (auto key = keyOf(instance); !known.contains(key)) {
            wanted.try_emplace(std::move(key), instance);
        }
    }
    std::vector<Instance> out;
    out.reserve(wanted.size());
    for (auto& [key, instance] : wanted) {
        out.push_back(std::move(instance));
    }
    return out;
}

SeasonDresses makeDresses(SceneBuilder& builder, const std::vector<Instance>& wanted) {
    SeasonDresses out;
    std::map<int, int> softened;
    for (const Instance& instance : wanted) {
        if (!instance.seasonal) {
            continue;
        }
        const bool sheltered = instance.seasonal->sheltered;
        const auto colours = builder.seasonMaterials(instance.seasonal->colours, sheltered);
        SeasonDress dress;
        dress.model = builder.seasonModel(instance.name, sheltered);
        dress.mesh = builder.model(dress.model, colours);
        switch (kindOf(instance)) {
        case Kind::Plant:
            dress.details = plantLooks(builder, dress.model, dress.mesh, detailedPlant(builder, dress.model, dress.mesh), softened);
            break;
        case Kind::LotTree:
            dress.details = {detailedLotTree(builder, dress.model, dress.mesh, colours)};
            break;
        case Kind::Object:
            dress.mesh = builder.withSnowModel(dress.model, dress.mesh, sheltered);
            break;
        }
        out.insert_or_assign(keyOf(instance), std::move(dress));
    }
    return out;
}

void renumber(SeasonDresses& dresses, std::size_t meshes) {
    const int add = static_cast<int>(meshes);
    for (auto& [key, dress] : dresses) {
        dress.mesh += dress.mesh >= 0 ? add : 0;
        for (int& detail : dress.details) {
            detail += detail >= 0 ? add : 0;
        }
    }
}

std::vector<std::size_t> dressForSeason(Scene& scene, const SeasonLook& look, const SeasonDresses& dresses) {
    std::vector<std::size_t> changed;
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        Instance& instance = scene.instances[i];
        if (!instance.seasonal || instance.seasonWorn == seasonNumber(look)) {
            continue;
        }
        const auto dress = dresses.find(keyOf(instance));
        if (dress == dresses.end()) {
            continue;
        }
        instance.seasonWorn = seasonNumber(look);
        if (dress->second.mesh < 0) {
            continue;
        }
        instance.name = dress->second.model;
        instance.mesh = dress->second.mesh;
        const auto& details = dress->second.details;
        const auto& at = instance.transform.m;
        instance.detailMesh = details.empty() ? -1 : details[plantLookAt({at[3], at[7], at[11]}, details.size())];
        changed.push_back(i);
    }
    return changed;
}

} // namespace ts2::scene
