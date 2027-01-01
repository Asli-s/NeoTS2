#pragma once

#include "diag/log.hpp"
#include "formats/saved_camera.hpp"
#include "key_commands.hpp"
#include "orbit.hpp"
#include "render/irenderer.hpp"
#include "scene/lot_light_maps.hpp"
#include "scene/lot_parts.hpp"
#include "scene/lot_skirt.hpp"
#include "scene/neighborhood_plumbobs.hpp"
#include "scene/neighborhood_scene.hpp"
#include "scene/object_lights.hpp"
#include "scene/object_shadow_picture.hpp"
#include "scene/rig.hpp"
#include "scene/scene.hpp"
#include "scene/view.hpp"
#include "sim/world.hpp"
#include "ui/accelerators.hpp"

#include "platform/platform.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace app {

// How far the camera rises per storey.
constexpr float kStorey = 3.0f;

// Points the camera at the middle of everything placed in the scene, far enough to see it all.
inline void frameScene(const ts2::scene::Scene& scene, Orbit& orbit) {
    Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    for (const auto& instance : scene.instances) {
        if (instance.mesh < 0 || scene.meshes[static_cast<std::size_t>(instance.mesh)].name == "terrain") {
            continue;
        }
        const auto& t = instance.transform.m;
        const Vec3 at{t[3], t[7], t[11]};
        for (std::size_t k = 0; k < 3; ++k) {
            lo[k] = std::min(lo[k], at[k]);
            hi[k] = std::max(hi[k], at[k]);
        }
    }
    if (lo[0] > hi[0]) {
        return;
    }
    orbit.target = {(lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, (lo[2] + hi[2]) / 2};
    orbit.distance = std::max(10.0f, 1.2f * std::max(hi[0] - lo[0], hi[1] - lo[1]));
}

// Looking at a lot: which storey, how walls show, roofs on or off, and the key commands that change
// them.
struct LotView {
    ts2::scene::View view;
    int ground = 0, top = 0;  // the lowest storey the view goes down to (the ground), and the highest

    // Frames the lot and starts on its top storey with walls up.
    void start(const ts2::scene::Scene& scene, Orbit& orbit) {
        orbit = {};
        frameScene(scene, orbit);
        view = {};
        const int built = ts2::scene::topLevel(scene);
        ground = ts2::scene::groundLevel(scene);
        // As in the game, the view can go up to where the lot's saved bounds end, even past what is built.
        top = std::max({built, ground, scene.boundsTopLevel});
        view.level = built;
    }

    // Keeps the selected Sim's place for cutaway. While it is on another storey than the one looked
    // at, the place it was last seen at stays, as in the original game.
    void seeSim(const ts2::sim::SimObject& sim, const ts2::scene::Scene& scene, const std::array<float, 3>& eye) {
        if (sim.level > 0 && sim.x != ts2::sim::kOffLot && sim.y != ts2::sim::kOffLot && ground + sim.level - 1 == view.level) {
            // Positions are in 1/65536 tiles, and the lot's x and y are the position's y and x.
            const float x = static_cast<float>(sim.y) / 65536, y = static_cast<float>(sim.x) / 65536;
            view.sim = {view.level, {x, y, scene.floorHeight ? scene.floorHeight(sim.level, x, y) : 0.0f}, eye};
        } else if (view.sim) {
            view.sim->eye = eye;
        }
    }

    bool canGoUp() const { return view.level < top; }
    bool canGoDown() const { return view.level > ground; }

    void changeLevel(int delta, Orbit& orbit) {
        const int level = std::clamp(view.level + delta, ground, top);
        // A camera with a goal finds its height from the floors of the storey shown and eases there.
        if (!orbit.goal) {
            orbit.target[2] += static_cast<float>(level - view.level) * kStorey;
        }
        if (level != view.level) {
            ts2::diag::step(std::format("view: storey {}", level - ground + 1));
        }
        view.level = level;
    }

    // A storey change asked for by the player. It ends any tracking, as in the game.
    void stepLevel(int delta, Orbit& orbit) {
        const int before = view.level;
        changeLevel(delta, orbit);
        if (view.level != before) {
            orbit.subject = nullptr;
        }
    }

    // The game's wall modes: 0 walls down, 1 cutaway, 2 walls up, 3 walls up with the roofs.
    int wallMode() const {
        switch (view.walls) {
        case ts2::scene::WallView::Down: return 0;
        case ts2::scene::WallView::Cutaway: return 1;
        default: return view.roofs ? 3 : 2;
        }
    }
    void setWallMode(int mode) {
        static constexpr ts2::scene::WallView kWalls[] = {ts2::scene::WallView::Down, ts2::scene::WallView::Cutaway,
                                                          ts2::scene::WallView::Up, ts2::scene::WallView::Up};
        static constexpr const char* kNames[] = {"walls down", "walls cutaway", "walls up", "walls up with roofs"};
        mode = std::clamp(mode, 0, 3);
        if (mode != wallMode()) {
            ts2::diag::step(std::string("view: ") + kNames[mode]);
        }
        view.walls = kWalls[mode];
        view.roofs = mode == 3;
    }

    // The camera's turn commands from the game's key tables.
    static bool isTurn(std::uint32_t id) {
        return id == app::command::kStartRotateLeft || id == app::command::kStartRotateRight;
    }
    static bool isTurnOrZoom(std::uint32_t id) {
        return isTurn(id) || id == app::command::kZoomIn || id == app::command::kZoomOut || id == app::command::kStartZoomIn ||
               id == app::command::kStartZoomOut;
    }

    // Does a key command of the camera, the shown floor or the walls. False when it is none of them.
    // Sims 1 Style turns the other way.
    bool command(const ts2::ui::Accelerators::Binding& binding, Orbit& orbit, bool sims1Turn) {
        switch (binding.command) {
        case app::command::kStartRotateLeft:
        case app::command::kStartRotateRight:
            orbit.turnKey = (binding.command == app::command::kStartRotateLeft ? -1 : 1) * (sims1Turn ? -1 : 1);
            return true;
        case app::command::kStartZoomIn:
        case app::command::kStartZoomOut:
            orbit.zoomKey = binding.command == app::command::kStartZoomIn ? -1 : 1;
            return true;
        case app::command::kZoomIn:
        case app::command::kZoomOut:
            if (!orbit.levelKeys) {
                return false;
            }
            // Each press, and each repeat while held, is one zoom level.
            orbit.stepZoom(binding.command == app::command::kZoomIn);
            return true;
        case app::command::kNextFloor:
            stepLevel(std::clamp(binding.param, -1, 1), orbit);
            return true;
        case app::command::kNextWallMode:
            setWallMode(wallMode() + std::clamp(binding.param, -3, 3));
            return true;
        default:
            return false;
        }
    }
};

// Lights moved with a scene by `place`: they turn as its objects' normals do, and point lights move.
inline void placeLights(ts2::scene::ObjectLighting& lighting, const ts2::scene::Transform& place) {
    for (auto* list : {&lighting.lights, &lighting.simLights}) {
        for (auto& l : *list) {
            place.apply(l.direction.data(), false);
            const float len = std::sqrt(l.direction[0] * l.direction[0] + l.direction[1] * l.direction[1] + l.direction[2] * l.direction[2]);
            if (len > 0) {
                for (auto& c : l.direction) {
                    c /= len;
                }
            }
            if (l.point) {
                place.apply(l.position.data(), true);
            }
        }
    }
}

// Moves a scene's images, materials, meshes, instances, walls, light maps and object lighting into
// another, its instances moved by `place`. `imageAt`, when given, names for each of its images one
// already in `out` to use instead (-1 to move it in as well).
inline void appendScene(ts2::scene::Scene& out, ts2::scene::Scene add, const ts2::scene::Transform& place,
                        const std::vector<int>* imageAt = nullptr) {
    using namespace ts2::scene;
    const int materials = static_cast<int>(out.materials.size());
    const int meshes = static_cast<int>(out.meshes.size()), walls = static_cast<int>(out.walls.size());
    const std::size_t instances = out.instances.size();
    const int lightSets = static_cast<int>(out.lightSets.size());
    const int envCubes = static_cast<int>(out.envCubes.size());
    out.envCubes.insert(out.envCubes.end(), std::make_move_iterator(add.envCubes.begin()), std::make_move_iterator(add.envCubes.end()));
    std::vector<int> imageWhere(add.images.size());
    for (std::size_t i = 0; i < add.images.size(); ++i) {
        const int there = imageAt != nullptr && i < imageAt->size() ? (*imageAt)[i] : -1;
        if (there >= 0 && static_cast<std::size_t>(there) < out.images.size()) {
            imageWhere[i] = there;
        } else {
            imageWhere[i] = static_cast<int>(out.images.size());
            out.images.push_back(std::move(add.images[i]));
        }
    }
    // An image index of the added scene in `out` (-1 stays none).
    auto image = [&](int i) { return i >= 0 && static_cast<std::size_t>(i) < imageWhere.size() ? imageWhere[static_cast<std::size_t>(i)] : -1; };
    for (Material& m : add.materials) {
        m.eachImage([&](int& i) { i = image(i); });
        if (m.envCube >= 0) {
            m.envCube += envCubes;
        }
        out.materials.push_back(std::move(m));
    }
    for (Mesh& m : add.meshes) {
        for (auto& p : m.primitives) {
            if (p.material >= 0) {
                p.material += materials;
            }
        }
        out.meshes.push_back(std::move(m));
    }
    for (Instance& i : add.instances) {
        if (i.mesh >= 0) {
            i.mesh += meshes;
        }
        if (i.shadowMesh >= 0) {
            i.shadowMesh += meshes;
        }
        if (i.detailMesh >= 0) {
            i.detailMesh += meshes;
        }
        i.lightMap = image(i.lightMap);
        i.incidenceMap = image(i.incidenceMap);
        for (int& picture : i.snow.images) {
            picture = image(picture);
        }
        i.transform = place * i.transform;
        for (auto& w : i.walls) {
            w += walls;
        }
        if (i.lightSet >= 0) {
            i.lightSet += lightSets;
        }
        for (auto& set : i.partLightSets) {
            if (set >= 0) {
                set += lightSets;
            }
        }
        out.instances.push_back(std::move(i));
    }
    for (Actor& a : add.actors) {
        a.place = place * a.place;
        a.lotFrame = place * a.lotFrame;
        for (auto& s : a.skinned) {
            s.instance += instances;
        }
        for (auto& h : a.held) {
            h.instance += instances;
        }
        out.actors.push_back(std::move(a));
    }
    for (ts2::scene::PlacedObject& o : add.placedObjects) {
        o.instance += instances;
        o.lotFrame = place * o.lotFrame;
        out.placedObjects.push_back(std::move(o));
    }
    if (add.floorHeight && !out.floorHeight) {
        out.floorHeight = std::move(add.floorHeight);
        out.groundLevel = add.groundLevel;
    }
    if (add.objectHeight && !out.objectHeight) {
        out.objectHeight = std::move(add.objectHeight);
    }
    if (add.floorCorner && !out.floorCorner) {
        out.floorCorner = std::move(add.floorCorner);
    }
    if (add.hasFloor && !out.hasFloor) {
        out.hasFloor = std::move(add.hasFloor);
    }
    if (out.lotSize[0] <= 0) {
        out.lotSize = add.lotSize;
    }
    if (out.drawnGround.heights.empty()) {
        out.drawnGround = std::move(add.drawnGround);
    }
    if (add.lightMaps && !out.lightMaps) {
        auto& maps = out.lightMaps.emplace(std::move(*add.lightMaps));
        for (auto* list : {&maps.floors, &maps.floorIncidence}) {
            for (auto& f : *list) {
                f = image(f);
            }
        }
        for (auto* one : {&maps.walls, &maps.wallIncidence, &maps.skirtLamps}) {
            *one = image(*one);
        }
    }
    if (add.objectLighting && !out.objectLighting) {
        placeLights(out.objectLighting.emplace(std::move(*add.objectLighting)), place);
    }
    for (auto& set : add.lightSets) {
        placeLights(out.lightSets.emplace_back(std::move(set)), place);
    }
    if (add.thingSun && !out.thingSun) {
        out.thingSun = std::move(add.thingSun);
    }
    if (add.roomAt && !out.roomAt) {
        out.roomAt = std::move(add.roomAt);
    }
    if (add.shadowLook && !out.shadowLook) {
        auto& look = out.shadowLook.emplace(*add.shadowLook);
        place.apply(look.toSun.data(), false);
        // The objects' shadows again, laid where the lot now stands.
        if (add.objectShadows) {
            out.objectShadows = std::make_shared<const objectshadow::Layout>(objectshadow::layout(out, add.shadowLook->toSun, place));
        }
    }
    if (add.thingLights && !out.thingLights) {
        out.thingLights = [lights = std::move(add.thingLights), place](const Mesh& mesh, const Transform& inLot, int storey, LightGroup group,
                                                                              const objectlights::SceneLamps* more) {
            auto sets = lights(mesh, inLot, storey, group, more);
            for (auto& set : sets) {
                placeLights(set, place);
            }
            return sets;
        };
    }
    if (add.openingLights && !out.openingLights) {
        out.openingLights = [lights = std::move(add.openingLights), place](const Scene& in, const Instance& inLot, int storey) {
            auto sets = lights(in, inLot, storey);
            for (auto& set : sets) {
                if (set) {
                    placeLights(*set, place);
                }
            }
            return sets;
        };
    }
    for (WallInfo w : add.walls) {
        float a[3] = {w.x0, w.y0, 0}, b[3] = {w.x1, w.y1, 0};
        place.apply(a, true);
        place.apply(b, true);
        w.x0 = a[0];
        w.y0 = a[1];
        w.x1 = b[0];
        w.y1 = b[1];
        out.walls.push_back(w);
    }
    if (add.lotGround && !out.lotGround) {
        auto kept = std::make_shared<LotGround>(*add.lotGround);
        for (auto& m : kept->meshes) {
            m += meshes;
        }
        if (kept->grid >= 0) {
            kept->grid += meshes;
        }
        out.lotGround = std::move(kept);
    }
    if (add.lotWalls && !out.lotWalls) {
        auto kept = std::make_shared<LotWalls>(*add.lotWalls);
        for (auto& i : kept->instances) {
            i += instances;
        }
        kept->firstWall += walls;
        kept->place = place * kept->place;
        out.lotWalls = std::move(kept);
    }
}

// How many of each part a scene's instances draw with.
struct SceneParts {
    std::size_t images = 0, materials = 0, meshes = 0, envCubes = 0;
    bool operator==(const SceneParts&) const = default;
};

inline SceneParts partsOf(const ts2::scene::Scene& scene) {
    return {scene.images.size(), scene.materials.size(), scene.meshes.size(), scene.envCubes.size()};
}

// A margin around a lot in tiles, cut to the widest that still adds ground.
inline int marginWithin(const ts2::scene::PaintedTerrain& terrain, const ts2::scene::LotFootprint& where, int margin) {
    const auto lot = ts2::scene::lotSkirtArea(terrain, where, 0);
    const int tilesX = static_cast<int>(terrain.columns) - 1, tilesY = static_cast<int>(terrain.rows) - 1;
    return std::min(margin, std::max({1, lot.x0, lot.y0, tilesX - lot.x1, tilesY - lot.y1}));
}

// The ground of a skirt's area in the world: x0, y0, x1, y1.
inline std::array<float, 4> groundOf(const ts2::scene::SkirtArea& area, float tile) {
    return {static_cast<float>(area.x0) * tile, static_cast<float>(area.y0) * tile, static_cast<float>(area.x1) * tile, static_cast<float>(area.y1) * tile};
}

// Whether an imposter is the lot's own or, for an apartment, its building's, which stands where the
// apartment is.
inline bool ownImposter(const ts2::scene::LotFootprint& where, std::optional<std::uint32_t> lot) {
    return lot && (*lot == where.id || (where.building != 0 && *lot == where.building));
}

// The neighborhood's plants and decorations and other lots' imposter objects within the area, as lot
// view shows them. They name the meshes of `hood`.
inline std::vector<ts2::scene::Instance> propsAround(const ts2::scene::Scene& hood, const ts2::scene::LotFootprint& where,
                                                     const ts2::scene::SkirtArea& area) {
    using namespace ts2::scene;
    const auto [x0, y0, x1, y1] = groundOf(area, hood.terrain ? hood.terrain->tileSize : 10.0f);
    // They are lit as lot objects outdoors are, always in the sun: the lot's buildings shade nothing
    // beyond the lot. The beach sea mirrors them, as the game's sea reflection draws the
    // neighborhood's props. Other lots' imposter objects stand on their lots as their imposters do,
    // without the neighborhood view's lift.
    const float lift = hood.terrain ? hood.terrain->imposterLift : 0.0f;
    std::vector<Instance> out;
    for (const Instance& i : hood.instances) {
        // The plumbobs over lots belong to the neighborhood view only. Other lots' live ponds stay, as
        // their High imposters leave the ponds' water out. Their instances stand at the origin, so where
        // they stand isn't tested.
        const float x = i.transform.m[3], y = i.transform.m[7];
        const bool pond = i.name == kNeighborhoodPondsName;
        if ((!pond && (x < x0 || x > x1 || y < y0 || y > y1)) || i.name == kNeighborhoodPlumbobName || ownImposter(where, i.imposterLot) ||
            i.name == kNeighborhoodSeaName || i.name == kNeighborhoodSeaDepthName || i.neighborhoodOnly) {
            continue;
        }
        Instance& prop = out.emplace_back(i);
        prop.litOutdoors = true;
        prop.sunTest = SunTest::Never;
        if (prop.imposterLot) {
            prop.transform.m[11] -= lift;
        } else {
            prop.seaReflected = true;
        }
    }
    return out;
}

// The game darkens its partly underwater materials below the water only in the neighborhood view.
inline void leaveWaterDarkeningOut(std::vector<ts2::scene::Material>& materials) {
    for (auto& m : materials) {
        m.partlyUnderwater = false;
    }
}

// What propsAround gives, to add to a lot already shown. Unless the lot `shares` the neighborhood's
// parts, the scene brings its own copies of them.
inline ts2::scene::Scene propsToAdd(const ts2::scene::Scene& hood, const ts2::scene::LotFootprint& where, const ts2::scene::SkirtArea& area,
                                    bool shares) {
    ts2::scene::Scene out;
    out.instances = propsAround(hood, where, area);
    if (!shares) {
        out.images = hood.images;
        out.materials = hood.materials;
        out.meshes = hood.meshes;
        out.envCubes = hood.envCubes;
        leaveWaterDarkeningOut(out.materials);
    }
    return out;
}

inline void addProps(ts2::scene::Scene& lot, ts2::scene::Scene props, bool shares) {
    if (shares) {
        lot.instances.insert(lot.instances.end(), std::make_move_iterator(props.instances.begin()), std::make_move_iterator(props.instances.end()));
    } else {
        appendScene(lot, std::move(props), ts2::scene::Transform{});
    }
}

// Keeps other lots' imposters within the area. In lot view the game stands them on their lots, without
// the neighborhood view's lift.
inline void keepImpostersAround(std::vector<ts2::scene::PaintedTerrain::ImposterPart>& imposters, float lift, const ts2::scene::LotFootprint& where,
                                const std::array<float, 4>& ground) {
    std::erase_if(imposters, [&](const auto& p) {
        if (ownImposter(where, p.lot) || p.vertices.size() < 3) {
            return true;
        }
        const float x = p.vertices[0], y = p.vertices[1];
        return x < ground[0] || x > ground[2] || y < ground[1] || y > ground[3];
    });
    for (auto& p : imposters) {
        for (std::size_t i = 2; i < p.vertices.size(); i += 7) {
            p.vertices[i] -= lift;
        }
    }
}

// A sea drawn with the pools' caustics (not in the original game) is the skirt's only pool water.
inline bool hasPoolStyleSea(const ts2::scene::Scene& skirt) {
    return std::any_of(skirt.instances.begin(), skirt.instances.end(), [](const ts2::scene::Instance& i) { return i.poolWater; });
}

// A lot as the game's lot view shows it: the lot where its imposter stood and, within the skirt's area,
// the ground around it (`skirt`, world coordinates), other lots' imposters and the neighborhood's plants,
// but not the far-view ground, water and roads. The neighborhood's plants and decorations come first in
// the scene, then the skirt's, so the neighborhood's images, materials, meshes and environment cubes keep
// their numbers in it. `decorations` gets how many the first are, `surroundings` how many both
// are, and `lotFirstImage` where the lot's own images start.
inline ts2::scene::Scene lotInNeighborhood(const ts2::scene::Scene& hood, ts2::scene::Scene lot, ts2::scene::Scene skirt,
                                           const ts2::scene::LotFootprint& where, const ts2::scene::SkirtArea& area,
                                           std::size_t* decorations = nullptr, std::size_t* surroundings = nullptr,
                                           std::size_t* lotFirstImage = nullptr) {
    using namespace ts2::scene;
    Scene out;
    out.terrain = hood.terrain;
    out.skybox = std::move(lot.skybox);
    Scene plants = hood;
    plants.terrain.reset();
    plants.objectLighting.reset();  // the lot's lighting state lights everything in lot view
    plants.instances = propsAround(hood, where, area);
    leaveWaterDarkeningOut(plants.materials);
    if (decorations != nullptr) {
        *decorations = plants.instances.size();
    }
    appendScene(out, std::move(plants), Transform{});
    const bool poolStyleSea = hasPoolStyleSea(skirt);
    appendScene(out, std::move(skirt), Transform{});
    if (surroundings != nullptr) {
        *surroundings = out.instances.size();
    }
    if (lotFirstImage != nullptr) {
        *lotFirstImage = out.images.size();
    }
    appendScene(out, std::move(lot), where.place);
    ts2::scene::lotlightmaps::linkSkirtLamps(out, where.place);
    if (out.terrain) {
        auto& t = *out.terrain;
        // The neighborhood view's pool-style sea isn't drawn in lot view, where the skirt brings its own.
        t.poolStyleSea = false;
        t.seaHazesGround = poolStyleSea;
        keepImpostersAround(t.imposters, t.imposterLift, where, groundOf(area, t.tileSize));
        t.imposterLift = 0;
        t.hiddenTiles.assign(static_cast<std::size_t>(t.columns - 1) * (t.rows - 1), 1);
        t.roads.clear();
        t.roadTextures.clear();
    }
    return out;
}

inline std::array<float, 3> movedByClip(const ts2::scene::Scene& scene, const ts2::scene::ScenePose& pose, std::uint32_t object,
                                        const ts2::scene::Transform& at) {
    using namespace ts2::scene;
    const auto actor = std::ranges::find(scene.objectActors, object, &Actor::object);
    const auto posed = pose.objectNodes.find(object);
    if (actor == scene.objectActors.end() || !actor->rig || posed == pose.objectNodes.end()) {
        return {};
    }
    int root = actor->rig->find("root_rot");
    if (root < 0) {
        root = actor->rig->find("root_trans");
    }
    std::vector<Transform> rest;
    poseRig(*actor->rig, nullptr, 0, rest);
    const auto node = static_cast<std::size_t>(root);
    if (root < 0 || node >= posed->second.size() || node >= rest.size()) {
        return {};
    }
    std::array<float, 3> moved{};
    for (std::size_t row = 0; row < 3; ++row) {
        for (std::size_t k = 0; k < 3; ++k) {
            moved[row] += at.m[row * 4 + k] * (posed->second[node].m[k * 4 + 3] - rest[node].m[k * 4 + 3]);
        }
    }
    return moved;
}

inline void addLiveShadows(const ts2::scene::Scene& scene, const ts2::scene::ScenePose& pose, ts2::render::Shadows& out) {
    using namespace ts2::scene;
    for (const auto& placed : scene.placedObjects) {
        if (placed.instance >= scene.instances.size()) {
            continue;
        }
        const auto& instance = scene.instances[placed.instance];
        const int mesh = instance.shadowMesh >= 0 ? instance.shadowMesh : instance.mesh;
        if (instance.shadow != objectshadow::Kind::Live || instance.hidden || mesh < 0 || static_cast<std::size_t>(mesh) >= scene.meshes.size()) {
            continue;
        }
        const auto posed = std::find_if(pose.places.rbegin(), pose.places.rend(), [&](const auto& p) { return p.first == placed.instance; });
        const Transform at = posed != pose.places.rend() ? posed->second : instance.transform;
        const Transform inLot = placed.lotFrame.rigidInverse() * at;
        const int storey = objectlights::lightStorey(scene.floorHeight, inLot, instance.level - scene.groundLevel);
        if (scene.roomAt(storey, inLot.m[3], inLot.m[7]) != 0) {
            continue;
        }
        const bool follows = instance.mesh >= 0 && static_cast<std::size_t>(instance.mesh) < scene.meshes.size() &&
                             scene.meshes[static_cast<std::size_t>(instance.mesh)].followsHolder;
        const auto joints = follows ? std::ranges::find(pose.joints, placed.instance, [](const auto& j) { return j.first; }) : pose.joints.end();
        const bool posedJoints = joints != pose.joints.end();
        const auto moved = posedJoints ? std::array<float, 3>{} : movedByClip(scene, pose, placed.object, at);
        const auto& cast = scene.meshes[static_cast<std::size_t>(posedJoints ? instance.mesh : mesh)];
        if (const auto camera = objectshadow::liveCamera(cast, at, moved, inLot.m[11], scene.shadowLook->toSun, posedJoints ? &joints->second : nullptr)) {
            auto& caster = out.casters.emplace_back();
            caster.instances.push_back(placed.instance);
            caster.level = storey + scene.groundLevel;
            caster.objectCamera = camera;
        }
    }
}

// The projected shadows of a lot's Sims as just posed, centred on their root joint: outdoors cast
// along the sun, indoors straight down onto a quad under them. Objects with a Live shadow cast theirs
// outdoors too. None without the lot's shadow look.
inline ts2::render::Shadows simShadows(const ts2::scene::Scene& scene, const ts2::scene::ScenePose& pose) {
    using namespace ts2::scene;
    ts2::render::Shadows out;
    if (!scene.shadowLook || !scene.roomAt) {
        return out;
    }
    out.toSun = scene.shadowLook->toSun;
    out.shade = scene.shadowLook->shade;
    out.groundLevel = scene.groundLevel;
    out.sunLight = scene.shadowLook->sunLight;
    out.ceilings = scene.shadowLook->ceilings;
    out.ceilingPlace = scene.shadowLook->place;
    out.lamps = scene.shadowLook->lamps;
    out.objects = scene.objectShadows;
    out.litGround = scene.litGround;
    if (ts2::scene::litground::on()) {
        ts2::scene::litground::simBalls(scene, pose, out.simBalls);
    }
    for (const auto& [index, nodes] : pose.nodes) {
        if (index >= scene.actors.size()) {
            continue;
        }
        const Actor& actor = scene.actors[index];
        if (!actor.rig || actor.skinned.empty() || actor.skinned[0].instance >= scene.instances.size()) {
            continue;
        }
        const int root = actor.rig->find("root_trans");
        if (root < 0 || static_cast<std::size_t>(root) >= nodes.size()) {
            continue;
        }
        const Transform inLot = actor.lotFrame.rigidInverse() * actor.place;
        const int storey = objectlights::lightStorey(scene.floorHeight, inLot, scene.instances[actor.skinned[0].instance].level - scene.groundLevel);
        auto& caster = out.casters.emplace_back();
        for (const auto& s : actor.skinned) {
            caster.instances.push_back(s.instance);
        }
        const Transform at = actor.place * nodes[static_cast<std::size_t>(root)];
        caster.root = {at.m[3], at.m[7], at.m[11]};
        caster.level = storey + scene.groundLevel;
        // Indoors the shadow lies under the root joint at the height the Sim stands at.
        if (scene.roomAt(storey, inLot.m[3], inLot.m[7]) != 0) {
            caster.indoor = true;
            caster.root[2] = actor.place.m[11];
            caster.forward = {actor.place.m[1], actor.place.m[5], actor.place.m[9]};
        }
    }
    addLiveShadows(scene, pose, out);
    return out;
}

// Poses a scene's actors (its Sims) `seconds` after they started and hands their joints, the
// places of what they hold and their shadows to the renderer, with the same time for its animated
// textures.
inline void animateActors(const ts2::scene::Scene& scene, double seconds, ts2::render::IRenderer& renderer,
                          ts2::scene::ScenePose& pose) {
    renderer.setLotTime(seconds);
    ts2::scene::poseActors(scene, seconds, pose);
    for (const auto& [instance, joints] : pose.joints) {
        renderer.setJoints(instance, joints);
    }
    for (const auto& [instance, weights] : pose.morphs) {
        renderer.setMorphWeights(instance, weights);
    }
    for (const auto& [instance, eyes] : pose.eyes) {
        renderer.setEyes(instance, eyes);
    }
    for (const auto& [instance, place] : pose.places) {
        renderer.setPlace(instance, place);
    }
    renderer.setCensorBoxes(ts2::scene::censorBoxes(scene, pose));
    if (renderer.capabilities().projectedShadows) {
        renderer.setShadows(simShadows(scene, pose));
    }
}

// Moves a camera set up in a lot's own coordinates to where the lot is in its neighborhood.
inline void placeCamera(Orbit& orbit, const ts2::scene::LotFootprint& where) {
    float t[3] = {orbit.target[0], orbit.target[1], orbit.target[2]};
    where.place.apply(t, true);
    orbit.target = {t[0], t[1], t[2]};
    const float turn = std::atan2(where.place.m[4], where.place.m[0]);
    orbit.yaw += turn;
    orbit.yawGoal += turn;
}

// Puts the lot camera where a saved view left it, in the lot scene's own coordinates, as loading
// the lot does in the game. The storey and wall mode come back only when neither is negative, so a
// view left on a basement keeps the lot's starting storey. What the game does with a storey past the
// lot's highest is not known yet, and here it keeps the starting storey too.
inline void restoreView(Orbit& orbit, LotView& view, const ts2::savedcamera::ViewState& saved) {
    orbit.target = {saved.target[0], saved.target[1], saved.target[2]};
    orbit.yaw = orbit.yawGoal = saved.yaw;
    orbit.pitchBlend = orbit.pitchBlendGoal = saved.pitchBlend;
    orbit.zoomTo(saved.zoomingTo);
    orbit.distanceGoal = orbit.distance;
    if (saved.storey >= 0 && saved.wallMode >= 0) {
        if (saved.storey <= view.top - view.ground) {
            view.view.level = view.ground + saved.storey;
        }
        if (saved.wallMode <= 3) {
            view.setWallMode(saved.wallMode);
        }
    }
}

} // namespace app
