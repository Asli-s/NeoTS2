#include "neighbor_snow.hpp"

#include "lot_snow_places.hpp"
#include "scene/lot_parts.hpp"
#include "scene/lot_scene.hpp"
#include "scene/lot_snow.hpp"
#include "scene/roof_snow.hpp"
#include "sim/lot_world.hpp"
#include "sim/object_snow.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <utility>

namespace app {

namespace {

using ts2::scene::Instance;
using ts2::scene::NeighborSnow;

// The neighbor's objects as they were saved, with only what the snow's rules look at.
ts2::sim::World savedObjects(const ts2::content::Lot& lot, ts2::scene::Assets& assets, std::optional<std::uint8_t> beachSide) {
    ts2::sim::World world;
    world.setLotShape({beachSide});
    if (auto locked = ts2::sim::lockedTiles(lot)) {
        world.setLockedTile(std::move(locked));
    }
    for (const auto& saved : lot.objects) {
        const auto* definition = saved.type ? assets.objectDefinition(saved.type->guid) : nullptr;
        const auto id = static_cast<std::int16_t>(saved.id);
        const auto& at = saved.state.header.location;
        // A tile's number is a byte, which also keeps broken places out.
        constexpr float kMostTiles = 256, kFixed = 65536;
        const bool onLot = at[0] >= 0 && at[0] < kMostTiles && at[1] >= 0 && at[1] < kMostTiles && saved.state.header.value1 >= 0 &&
                           saved.state.header.value1 <= std::numeric_limits<std::uint8_t>::max();
        if (definition == nullptr || !onLot || saved.state.person || saved.id == 0 ||
            saved.id > static_cast<std::uint32_t>(std::numeric_limits<std::int16_t>::max()) || world.findIncludingRemoved(id) != nullptr) {
            continue;
        }
        auto& object = world.restore(id, assets.objectGroup(saved.type->guid).value_or(0), *definition);
        std::copy_n(saved.state.data.begin(), std::min(saved.state.data.size(), object.data.size()), object.data.begin());
        object.x = static_cast<std::int32_t>(at[0] * kFixed);
        object.y = static_cast<std::int32_t>(at[1] * kFixed);
        object.level = saved.state.header.value1;
        object.tile = ts2::sim::Tile{static_cast<std::uint8_t>(at[0]), static_cast<std::uint8_t>(at[1]), static_cast<std::uint8_t>(object.level)};
    }
    return world;
}

} // namespace

NeighborSnowPieces markNeighborSnow(ts2::scene::Scene& scene, const std::shared_ptr<const ts2::content::Lot>& lot, ts2::scene::Assets& assets,
                                    const NeighborGround& ground, bool poolStylePonds) {
    NeighborSnowPieces pieces;
    const auto add = [&](ts2::scene::Primitive surface, Instance on, NeighborSnow kind, const char* material) {
        ts2::scene::Material m;
        m.name = material;
        if (kind == NeighborSnow::Thin) {
            m.alpha = ts2::scene::AlphaMode::Blend;
            m.layer = ts2::scene::kThinSnowLayer;
        } else if (kind == NeighborSnow::DeepRoof) {
            m.unlit = true;  // its shade has a light of its own
            m.doubleSided = true;
        }
        const auto known = std::ranges::find(scene.materials, m.name, &ts2::scene::Material::name);
        surface.material = static_cast<int>(known - scene.materials.begin());
        if (known == scene.materials.end()) {
            scene.materials.push_back(std::move(m));
        }
        on.name = material;
        on.part = ts2::scene::Part::Other;
        on.object = 0;
        on.neighborHouse = true;
        on.neighborSnow = kind;
        on.hidden = true;
        pieces.surfaces.push_back(std::move(surface));
        pieces.instances.push_back(std::move(on));
    };

    const auto world = savedObjects(*lot, assets, ground.beachSide);
    const ts2::sim::SnowReach reach(*lot, world);
    std::map<std::uint32_t, bool> lies;  // by object
    for (Instance& instance : scene.instances) {
        if (instance.part == ts2::scene::Part::Roof && instance.name == "roof") {
            instance.neighborSnow = NeighborSnow::Roof;
        } else if (const auto fence = fencePlace(instance)) {
            if (reach.open(instance.level - scene.groundLevel, (*fence)[0], (*fence)[1])) {
                instance.neighborSnow = NeighborSnow::Object;
            }
        } else if (instance.object != 0 && instance.object <= static_cast<std::uint32_t>(std::numeric_limits<std::int16_t>::max())) {
            const auto [it, added] = lies.try_emplace(instance.object, false);
            if (added) {
                const auto* object = world.find(static_cast<std::int16_t>(instance.object));
                if (object != nullptr && instance.objectType == ts2::scene::kRugType) {
                    // The thin layer lies over rugs, but not on the street.
                    it->second = object->tile && world.lockedTile() && world.lockedTile()(object->level - 1, object->tile->y, object->tile->x).value_or(false);
                } else {
                    it->second = object != nullptr && reach.liesOn(world, *object);
                }
            }
            if (it->second) {
                instance.neighborSnow = NeighborSnow::Object;
            }
        }
    }

    auto places = lotSnowPlaces(lot, world, poolStylePonds);
    if (places.width > 0) {
        places.locked = [locked = std::move(places.locked), &ground](std::int32_t storey, std::int32_t x, std::int32_t y) {
            return locked(storey, x, y) || (ground.leftOut && ground.leftOut(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f));
        };
        places.floorHeight = [height = std::move(places.floorHeight), &ground](float x, float y) {
            return height(x, y) + (ground.lift ? ground.lift(x, y) : 0.0f);
        };
        places.landNormal = ground.landNormal;
        for (auto& thin : ts2::scene::thinSnow(scene, places)) {
            Instance on = scene.instances[thin.on];
            if (on.name == "terrain") {
                for (std::size_t v = 2; v < thin.surface.positions.size(); v += 3) {
                    thin.surface.positions[v] += ground.paintLift;
                }
            }
            on.incidenceMap = -1;
            add(std::move(thin.surface), std::move(on), NeighborSnow::Thin, "neighbor snow");
        }
        const auto terrain = std::ranges::find(scene.instances, "terrain", &Instance::name);
        if (auto deep = ts2::scene::deepSnow(places); !deep.indices.empty() && terrain != scene.instances.end()) {
            Instance on = *terrain;
            on.transform = {};
            add(std::move(deep), std::move(on), NeighborSnow::Deep, "neighbor deep snow");
        }
    }
    const ts2::scene::RoofHeights roofs(*lot, assets.pagodaTuning());
    for (auto& snow : ts2::scene::deepRoofSnow(roofs, lot->roomGraph ? lot->roomGraph->firstLevel : 0)) {
        add(std::move(snow.surface), {}, NeighborSnow::DeepRoof, "neighbor roof snow");
    }
    return pieces;
}

void addNeighborSnow(ts2::scene::Scene& scene, NeighborSnowPieces pieces) {
    for (std::size_t i = 0; i < pieces.surfaces.size() && i < pieces.instances.size(); ++i) {
        ts2::scene::Mesh mesh;
        mesh.name = pieces.instances[i].name;
        mesh.primitives.push_back(std::move(pieces.surfaces[i]));
        pieces.instances[i].mesh = static_cast<int>(scene.meshes.size());
        scene.meshes.push_back(std::move(mesh));
        scene.instances.push_back(std::move(pieces.instances[i]));
    }
}

} // namespace app
