// What shows around the lot: the neighbors' lots, as imposters or real houses, the ground and the
// neighborhood's decorations, at each View Distance.
#include "game.hpp"
#include "house_light_key.hpp"
#include "neighbor_snow.hpp"

#include "diag/log.hpp"
#include "diag/timing.hpp"
#include "render/gpu_report.hpp"
#include "scene/instance_merge.hpp"
#include "scene/lit_ground.hpp"
#include "scene/lot_light_maps.hpp"
#include "scene/lot_scene.hpp"
#include "scene/object_lights.hpp"
#include "scene/pool_water.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <functional>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <tuple>

namespace {

// A neighbor's house is built in two parts. The interior, the objects standing inside, is built only
// once the camera comes near.
enum class HousePart { Shell, Interior };

// For each of `count` images by their keys (see SceneBuilder::imageKeys), the shared image it can use
// instead, -1 for none.
std::vector<int> sharedImageIndexes(const std::vector<std::string>& keys, const std::map<std::string, int>& shared, std::size_t count) {
    std::vector<int> at(count, -1);
    for (std::size_t i = 0; i < count && i < keys.size(); ++i) {
        if (const auto known = shared.find(keys[i]); known != shared.end()) {
            at[i] = known->second;
        }
    }
    return at;
}

bool imagesMissing(const ts2::scene::Scene& scene, const std::vector<int>& imageAt) {
    for (std::size_t i = 0; i < scene.images.size() && i < imageAt.size(); ++i) {
        const auto& image = scene.images[i];
        if (imageAt[i] < 0 && image.width > 0 && image.rgba.empty() && image.blockLevels.empty()) {
            return true;
        }
    }
    return false;
}

// Which way the neighborhood's ground faces at a point (world units), as the lot skirt shades it.
std::array<float, 3> skirtNormal(const ts2::scene::PaintedTerrain& hood, float wx, float wy) {
    if (hood.columns < 2 || hood.rows < 2 || hood.tileSize <= 0 || hood.normals.size() < static_cast<std::size_t>(hood.columns) * hood.rows * 3) {
        return {0, 0, 1};
    }
    const float gx = std::clamp(wx / hood.tileSize, 0.0f, static_cast<float>(hood.columns - 1));
    const float gy = std::clamp(wy / hood.tileSize, 0.0f, static_cast<float>(hood.rows - 1));
    const auto x = std::min(static_cast<std::size_t>(gx), static_cast<std::size_t>(hood.columns) - 2);
    const auto y = std::min(static_cast<std::size_t>(gy), static_cast<std::size_t>(hood.rows) - 2);
    const float fx = gx - static_cast<float>(x), fy = gy - static_cast<float>(y);
    std::array<float, 3> n{};
    for (std::size_t k = 0; k < 3; ++k) {
        const auto at = [&](std::size_t cx, std::size_t cy) { return hood.normals[(cy * hood.columns + cx) * 3 + k]; };
        n[k] = std::lerp(std::lerp(at(x, y), at(x + 1, y), fx), std::lerp(at(x, y + 1), at(x + 1, y + 1), fx), fy);
    }
    return n;
}

// The neighborhood's ground at a point (world units) as the lot skirt draws it: two triangles a
// tile, split from each tile's low corner to its high one.
float skirtHeight(const ts2::scene::PaintedTerrain& hood, float wx, float wy) {
    if (hood.columns < 2 || hood.rows < 2 || hood.tileSize <= 0 || hood.heights.size() < static_cast<std::size_t>(hood.columns) * hood.rows) {
        return 0;
    }
    const float gx = wx / hood.tileSize, gy = wy / hood.tileSize;
    const int x = std::clamp(static_cast<int>(std::floor(gx)), 0, static_cast<int>(hood.columns) - 2);
    const int y = std::clamp(static_cast<int>(std::floor(gy)), 0, static_cast<int>(hood.rows) - 2);
    const float fx = std::clamp(gx - static_cast<float>(x), 0.0f, 1.0f), fy = std::clamp(gy - static_cast<float>(y), 0.0f, 1.0f);
    const auto at = [&](int cx, int cy) { return hood.heights[static_cast<std::size_t>(cy) * hood.columns + static_cast<std::size_t>(cx)]; };
    const float a = at(x, y), b = at(x + 1, y), c = at(x + 1, y + 1), d = at(x, y + 1);
    return fx >= fy ? a + fx * (b - a) + fy * (c - b) : a + fy * (d - a) + fx * (c - d);
}

// Not in the original game, which shows no neighbor's house in lot view: a strip of the house's ground
// standing along the edge of `own` (x0, y0, x1, y1 in the world), its lot less its road rows, from its
// own ground there to the ground beside it. The skirt leaves that box out, and where the two grounds
// differ in height this closes the side of the hole. It is drawn both ways round, as it may be seen
// from either side. `place` puts the lot in the world and `beside` gives the ground's height beside it
// at a world point.
void closeGroundEdge(ts2::scene::Scene& scene, const std::function<float(float, float)>& beside, const ts2::scene::Transform& place,
                     const std::array<float, 4>& own) {
    using namespace ts2::scene;
    const auto terrain = std::find_if(scene.instances.begin(), scene.instances.end(), [](const Instance& i) { return i.name == "terrain"; });
    if (terrain == scene.instances.end() || terrain->mesh < 0 || static_cast<std::size_t>(terrain->mesh) >= scene.meshes.size()) {
        return;
    }
    const auto& mesh = scene.meshes[static_cast<std::size_t>(terrain->mesh)];
    const float width = scene.lotSize[0], height = scene.lotSize[1];
    if (mesh.primitives.empty() || width <= 0 || height <= 0) {
        return;
    }
    const Primitive& canvas = mesh.primitives.front();
    const Transform toWorld = place * terrain->transform;
    float low[3] = {own[0], own[1], 0}, high[3] = {own[2], own[3], 0};
    const Transform toLot = toWorld.rigidInverse();
    toLot.apply(low, true);
    toLot.apply(high, true);
    // The box lies on whole tiles, which turning it may miss by a rounding error.
    const float x0 = std::round(std::min(low[0], high[0])), x1 = std::round(std::max(low[0], high[0]));
    const float y0 = std::round(std::min(low[1], high[1])), y1 = std::round(std::max(low[1], high[1]));
    // The four edges' points, each edge's in order along it.
    std::array<std::map<float, float>, 4> edges;  // by position along the edge: the ground's height
    for (std::size_t v = 0; v + 2 < canvas.positions.size(); v += 3) {
        const float x = canvas.positions[v], y = canvas.positions[v + 1], z = canvas.positions[v + 2];
        if (x < x0 || x > x1 || y < y0 || y > y1) {
            continue;
        }
        if (y == y0) edges[0][x] = z;
        if (x == x1) edges[1][y] = z;
        if (y == y1) edges[2][x] = z;
        if (x == x0) edges[3][y] = z;
    }
    Primitive strip;
    strip.material = canvas.material;
    const auto add = [&](float x, float y, float z) {
        strip.positions.insert(strip.positions.end(), {x, y, z});
        strip.normals.insert(strip.normals.end(), {0, 0, 1});
        strip.uvs.insert(strip.uvs.end(), {x / 20, y / 20});  // the canvas repeats every 20 tiles
        strip.lightUvs.insert(strip.lightUvs.end(), {x / width, y / height});
    };
    // The skirt's height at a point of the lot, as a height in the lot (the lot only turns about the
    // vertical, so a height carries over as it is). The skirt is drawn as far down as the lot's ground.
    const auto skirt = [&](float x, float y) {
        float p[3] = {x, y, 0};
        toWorld.apply(p, true);
        return beside(p[0], p[1]) - kGroundDrop - p[2];
    };
    for (std::size_t e = 0; e < 4; ++e) {
        const float fixed = e == 0 ? y0 : e == 1 ? x1 : e == 2 ? y1 : x0;
        const auto point = [&](float along) { return e == 0 || e == 2 ? std::array<float, 2>{along, fixed} : std::array<float, 2>{fixed, along}; };
        for (auto it = edges[e].begin(); it != edges[e].end() && std::next(it) != edges[e].end(); ++it) {
            const auto next = std::next(it);
            const auto a = point(it->first), b = point(next->first);
            const auto base = static_cast<std::uint32_t>(strip.positions.size() / 3);
            add(a[0], a[1], it->second);
            add(b[0], b[1], next->second);
            add(b[0], b[1], skirt(b[0], b[1]));
            add(a[0], a[1], skirt(a[0], a[1]));
            strip.indices.insert(strip.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3, base, base + 2, base + 1, base, base + 3, base + 2});
        }
    }
    if (!strip.indices.empty()) {
        Mesh edge;
        edge.name = "ground edge";
        edge.primitives.push_back(std::move(strip));
        Instance on = *terrain;
        on.name = edge.name;
        on.neighborSnow = NeighborSnow::Ground;
        on.mesh = static_cast<int>(scene.meshes.size());
        scene.meshes.push_back(std::move(edge));
        scene.instances.push_back(std::move(on));
    }
}

// Whether a point lies in a box (x0, y0, x1, y1), its edges left out.
bool within(const float (&at)[3], const std::array<float, 4>& box) { return at[0] > box[0] && at[0] < box[2] && at[1] > box[1] && at[1] < box[3]; }

// Not in the original game, which shows no neighbor in lot view: a neighbor's ground and the floors on
// it keep inside `own`, its lot less its road rows, as the neighborhood draws the road there. They also
// keep out of the boxes in `taken`: some saved lots overlap by a tile or two, and two grounds at the
// same height would show through each other. All boxes are x0, y0, x1, y1 in the world.
void keepGroundOff(ts2::scene::Scene& scene, const ts2::scene::Transform& place, int groundLevel, const std::array<float, 4>& own,
                   const std::vector<std::array<float, 4>>& taken) {
    using namespace ts2::scene;
    for (const Instance& instance : scene.instances) {
        const bool onGround = instance.name == "terrain" || (instance.part == Part::Floor && instance.level == groundLevel);
        if (!onGround || instance.mesh < 0 || static_cast<std::size_t>(instance.mesh) >= scene.meshes.size()) {
            continue;
        }
        const Transform toWorld = place * instance.transform;
        for (Primitive& p : scene.meshes[static_cast<std::size_t>(instance.mesh)].primitives) {
            const std::size_t points = p.positions.size() / 3;
            std::vector<std::uint32_t> kept;
            kept.reserve(p.indices.size());
            for (std::size_t t = 0; t + 2 < p.indices.size(); t += 3) {
                float mid[3] = {0, 0, 0};
                bool valid = true;
                for (std::size_t k = 0; k < 3; ++k) {
                    const std::uint32_t v = p.indices[t + k];
                    valid = valid && v < points;
                    for (std::size_t c = 0; valid && c < 3; ++c) {
                        mid[c] += p.positions[3 * static_cast<std::size_t>(v) + c] / 3;
                    }
                }
                if (!valid) {
                    continue;
                }
                toWorld.apply(mid, true);
                if (within(mid, own) && std::none_of(taken.begin(), taken.end(), [&](const auto& box) { return within(mid, box); })) {
                    kept.insert(kept.end(), {p.indices[t], p.indices[t + 1], p.indices[t + 2]});
                }
            }
            p.indices = std::move(kept);
            // A paint also copies all the ground's points but covers only part. Points left without
            // triangles would be drawn as triangles themselves by what reads them later.
            dropUnusedPoints(p);
        }
    }
}

// Whether a lot object stands in a room other than the outside (region 0 of the first room layer).
// Doors and windows stand in walls and belong to the shell.
bool inside(const ts2::scene::Scene& scene, const ts2::scene::Instance& instance, int groundLevel) {
    using namespace ts2::scene;
    if (instance.part != Part::Object || instance.lightGroup != LightGroup::Props || !scene.roomAt) {
        return false;
    }
    const int storey = objectlights::lightStorey(scene.floorHeight, instance.transform, instance.level - groundLevel);
    return scene.roomAt(storey, instance.transform.m[3], instance.transform.m[7]) != 0;
}

// Empties the images and keys nothing in the scene draws with, so they are never uploaded or shared.
void leaveOutUnusedImages(ts2::scene::Scene& scene, std::vector<std::string>& imageKeys) {
    const std::vector<bool> used = ts2::scene::imagesUsed(scene);
    for (std::size_t i = 0; i < used.size(); ++i) {
        if (!used[i]) {
            scene.images[i] = ts2::scene::Image{};
            if (i < imageKeys.size()) {
                imageKeys[i].clear();
            }
        }
    }
}

// How far a point of a neighbor's ground (in the world) moves onto the skirt's: by the skirt's offset
// from the lot's own ground at the corners of `hood`'s tile around it (`skirtCorner` in world units),
// eased across the tile as the skirt splits it. Empty when nothing can be moved. It reads its arguments
// for as long as it is used.
std::function<float(const float (&p)[3])> hoodGroundLift(const ts2::content::Lot& lot, const ts2::scene::PaintedTerrain& hood,
                                                         const std::function<float(int, int)>& skirtCorner, const ts2::scene::Transform& place) {
    using namespace ts2::scene;
    const Heights heights(lot);
    if (heights.grid() == nullptr || hood.columns < 2 || hood.rows < 2 || hood.tileSize <= 0 ||
        hood.heights.size() < static_cast<std::size_t>(hood.columns) * hood.rows) {
        return {};
    }
    const Transform toLot = place.rigidInverse();
    // Worked out once for each corner.
    const auto deltas = std::make_shared<std::map<std::pair<int, int>, float>>();
    return [&hood, &skirtCorner, place, toLot, heights, deltas, level = ts2::content::groundGridLevel(lot)](const float (&p)[3]) {
        const float tile = hood.tileSize;
        const auto delta = [&](int x, int y) {
            const auto [at, added] = deltas->try_emplace({x, y}, 0.0f);
            if (added) {
                float own[3] = {static_cast<float>(x) * tile, static_cast<float>(y) * tile, 0};
                toLot.apply(own, true);
                own[2] = heights.corner(level, own[0], own[1]);
                place.apply(own, true);
                at->second = skirtCorner(x, y) - own[2];
            }
            return at->second;
        };
        const float gx = p[0] / tile, gy = p[1] / tile;
        const int x = std::clamp(static_cast<int>(std::floor(gx)), 0, static_cast<int>(hood.columns) - 2);
        const int y = std::clamp(static_cast<int>(std::floor(gy)), 0, static_cast<int>(hood.rows) - 2);
        const float fx = std::clamp(gx - static_cast<float>(x), 0.0f, 1.0f), fy = std::clamp(gy - static_cast<float>(y), 0.0f, 1.0f);
        const float a = delta(x, y), b = delta(x + 1, y), c = delta(x + 1, y + 1), d = delta(x, y + 1);
        return fx >= fy ? a + fx * (b - a) + fy * (c - b) : a + fy * (d - a) + fx * (c - d);
    };
}

// `lift` (see hoodGroundLift), and over the last tiles before the edge of `own` the ground comes down or
// up to the land `beside` it, so that no step shows between them. Both boxes and points are in the world.
std::function<float(const float (&p)[3])> meetLandAtEdge(const ts2::content::Lot& lot, std::function<float(const float (&p)[3])> lift,
                                                         const std::function<float(float, float)>& beside, const ts2::scene::Transform& place,
                                                         const std::array<float, 4>& own) {
    return [lift = std::move(lift), &beside, place, toLot = place.rigidInverse(), own, heights = ts2::scene::Heights(lot),
            level = ts2::content::groundGridLevel(lot)](const float (&p)[3]) {
        constexpr float kTiles = 2;
        const float moved = lift(p);
        const float in = std::min({p[0] - own[0], own[2] - p[0], p[1] - own[1], own[3] - p[1]});
        if (in >= kTiles) {
            return moved;
        }
        float ground[3] = {p[0], p[1], 0};
        toLot.apply(ground, true);
        ground[2] = heights.blended(level, ground[0], ground[1]);
        place.apply(ground, true);
        return std::lerp(beside(p[0], p[1]) - ground[2], moved, std::max(in, 0.0f) / kTiles);
    };
}

// Not in the original game: moves a neighbor's ground, and the floors lying on it, by `lift`.
void followHoodGround(ts2::scene::Scene& scene, const ts2::content::Lot& lot, const std::function<float(const float (&p)[3])>& lift,
                      const ts2::scene::Transform& place) {
    using namespace ts2::scene;
    const Heights heights(lot);
    const auto terrain = std::find_if(scene.instances.begin(), scene.instances.end(), [](const Instance& i) { return i.name == "terrain"; });
    if (terrain == scene.instances.end() || terrain->mesh < 0 || static_cast<std::size_t>(terrain->mesh) >= scene.meshes.size()) {
        return;
    }
    const int level = ts2::content::groundGridLevel(lot);
    const Transform toWorld = place * terrain->transform;
    // The lot only turns about the vertical, so a height change carries over as it is.
    for (Primitive& prim : scene.meshes[static_cast<std::size_t>(terrain->mesh)].primitives) {
        for (std::size_t v = 0; v + 2 < prim.positions.size(); v += 3) {
            float p[3] = {prim.positions[v], prim.positions[v + 1], prim.positions[v + 2]};
            toWorld.apply(p, true);
            prim.positions[v + 2] += lift(p);
        }
    }
    constexpr float kOnGround = 0.05f;
    std::set<int> moved{terrain->mesh};
    for (const Instance& floor : scene.instances) {
        if (floor.part != Part::Floor || floor.mesh < 0 || static_cast<std::size_t>(floor.mesh) >= scene.meshes.size() ||
            !moved.insert(floor.mesh).second) {
            continue;
        }
        for (Primitive& prim : scene.meshes[static_cast<std::size_t>(floor.mesh)].primitives) {
            for (std::size_t v = 0; v + 2 < prim.positions.size(); v += 3) {
                float p[3] = {prim.positions[v], prim.positions[v + 1], prim.positions[v + 2]};
                floor.transform.apply(p, true);
                if (std::abs(p[2] - heights.blended(level, p[0], p[1])) > kOnGround) {
                    continue;
                }
                place.apply(p, true);
                prim.positions[v + 2] += lift(p);
            }
        }
    }
}

// The objects Sims carry, in their slots or in those of something they carry (the plumbob over the Sim
// last selected, for one).
std::set<std::uint32_t> carriedBySims(const ts2::content::Lot& lot) {
    constexpr std::size_t kContainerData = 2;  // object data, 0 for none
    std::map<std::uint32_t, std::uint32_t> in;  // what stands in what
    std::set<std::uint32_t> carried;
    for (const auto& object : lot.objects) {
        if (object.state.person) {
            carried.insert(object.id);
        } else if (object.state.data.size() > kContainerData && object.state.data[kContainerData] > 0) {
            in[object.id] = static_cast<std::uint32_t>(object.state.data[kContainerData]);
        }
    }
    // Each pass goes one container deeper. A broken lot could chain thousands.
    constexpr int kDeepest = 16;
    bool more = true;
    for (int depth = 0; more && depth < kDeepest; ++depth) {
        more = false;
        for (const auto& [object, container] : in) {
            more = (carried.contains(container) && carried.insert(object).second) || more;
        }
    }
    return carried;
}

// Leaves out the circles showing what ground a garden sprinkler waters. Its Start Live Mode function
// hides them, but a neighbor's house runs no scripts.
void leaveOutSprinklerCircles(ts2::scene::Scene& scene) {
    for (auto& mesh : scene.meshes) {
        std::erase_if(mesh.primitives, [](const ts2::scene::Primitive& p) { return p.group == "rangemarker"; });
    }
}

// Builds a neighbor's lot as seen from outside, lit as the played lot is: light maps in lighting state
// `state` with lamps off, objects and roofs by the played lot's outdoor lights. It keeps what shows with
// walls up and roofs on. `standing` is the house's lot in the neighborhood and `band` takes its shadow
// around it (see lightLot). Ponds are drawn like pools with `poolStylePonds`. Its ground lies on
// the skirt's, keeps inside `own` and off `taken` (see keepGroundOff). `part` picks the shell or the
// interior. On a beach lot, `beachSide` is its beach's.
ts2::scene::Scene neighborHouse(ts2::scene::Assets& assets, const std::filesystem::path& file, const std::string& state,
                                std::vector<std::string>& imageKeys, bool poolStylePonds, const ts2::scene::PaintedTerrain* hood,
                                const std::function<float(int, int)>& skirtCorner, const std::function<float(float, float)>& beside,
                                const ts2::scene::Transform& place, const std::array<float, 4>& own, const std::vector<std::array<float, 4>>& taken, HousePart part,
                                std::optional<std::uint8_t> beachSide,
                                const app::LotStanding& standing, app::LotShadowBand* band, const ts2::scene::SeasonLook& season,
                                ts2::scene::SceneBuilder::DrawnImages drawn, bool keepPixels) {
    using namespace ts2::scene;
    SceneBuilder builder(assets);
    builder.setPoolStylePonds(poolStylePonds);
    builder.setPlaceSims(false);
    builder.setDrawnImages(std::move(drawn));
    builder.setKeepPixels(keepPixels);
    builder.setSeason(season);
    const auto read = [&] {
        ts2::diag::Timer timer("house: read lot");
        auto loaded = std::make_shared<ts2::content::Lot>(ts2::content::loadLot(file));
        useFallbackTypes(*loaded, assets);
        return std::shared_ptr<const ts2::content::Lot>(std::move(loaded));
    }();
    const ts2::content::Lot& lot = *read;
    {
        ts2::diag::Timer timer("house: build");
        addLot(builder, lot, file);
    }
    {
        ts2::diag::Timer timer("house: light");
        app::lightLot(assets, builder.scene(), lot, file, state, false, &standing, band);
    }
    imageKeys = builder.imageKeys();
    Scene scene = std::move(builder.scene());
    leaveOutSprinklerCircles(scene);
    auto lift = hood != nullptr ? hoodGroundLift(lot, *hood, skirtCorner, place) : nullptr;
    if (lift && beside) {
        lift = meetLandAtEdge(lot, std::move(lift), beside, place, own);
    }
    if (lift) {
        followHoodGround(scene, lot, lift, place);
    }
    // Terrain paints lie a little above the ground, or the moved ground shows through them in patches.
    constexpr float kPaintAbove = 0.005f;
    for (const auto& instance : scene.instances) {
        if (instance.name == "terrain" && instance.mesh >= 0 && static_cast<std::size_t>(instance.mesh) < scene.meshes.size()) {
            auto& primitives = scene.meshes[static_cast<std::size_t>(instance.mesh)].primitives;
            for (std::size_t n = 1; n < primitives.size(); ++n) {
                for (std::size_t v = 2; v < primitives[n].positions.size(); v += 3) {
                    primitives[n].positions[v] += kPaintAbove;
                }
            }
        }
    }
    if (beside) {
        closeGroundEdge(scene, beside, place, own);
    }
    keepGroundOff(scene, place, ts2::content::groundGridLevel(lot), own, taken);
    app::NeighborSnowPieces snow;
    if (part == HousePart::Shell) {
        ts2::diag::Timer timer("house: snow");
        app::NeighborGround ground{beachSide, {}, {}, {}, kPaintAbove};
        ground.leftOut = [&](float x, float y) {
            float p[3] = {x, y, 0};
            place.apply(p, true);
            return !within(p, own) || std::any_of(taken.begin(), taken.end(), [&](const auto& box) { return within(p, box); });
        };
        if (lift) {
            ground.lift = [&](float x, float y) {
                float p[3] = {x, y, 0};
                place.apply(p, true);
                return lift(p);
            };
        }
        if (hood != nullptr) {
            ground.landNormal = [hood, &place, toLot = place.rigidInverse()](float x, float y) {
                float p[3] = {x, y, 0};
                place.apply(p, true);
                auto n = skirtNormal(*hood, p[0], p[1]);
                toLot.apply(n.data(), false);
                return n;
            };
        }
        snow = app::markNeighborSnow(scene, read, assets, ground, poolStylePonds);
    }
    View view;
    view.level = everyLevel(scene);
    view.walls = WallView::Up;
    const auto visible = visibleInstances(scene, view);
    const int groundLevel = ts2::content::groundGridLevel(lot);
    const auto water = std::ranges::find_if(scene.instances, [](const Instance& i) { return i.poolWater && i.poolBox[3] > i.poolBox[0]; });
    const auto besidePool = [&, box = water != scene.instances.end() ? water->poolBox : std::array<float, 6>{}](const Instance& i) {
        constexpr float kTiles = 10;  // a low sun's shadows reach this far
        const float x = i.transform.m[3], y = i.transform.m[7];
        return box[3] > box[0] && x > box[0] - kTiles && x < box[3] + kTiles && y > box[1] - kTiles && y < box[4] + kTiles;
    };
    for (const auto& placed : scene.placedObjects) {
        if (placed.instance < scene.instances.size() && placed.savedJoints.empty() && !placed.model.empty()) {
            Instance& instance = scene.instances[placed.instance];
            instance.name = placed.model;
            builder.markSeasonal(instance, placed.overrides, instance.neighborSnow != NeighborSnow::Object);
        }
    }
    // Its Sims aren't drawn, so what they carry would hang in the air.
    const auto carried = carriedBySims(lot);
    std::vector<Instance> kept;
    kept.reserve(scene.instances.size());
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        if (visible[i] && !carried.contains(scene.instances[i].object) && inside(scene, scene.instances[i], groundLevel) == (part == HousePart::Interior)) {
            Instance& instance = scene.instances[i];
            // Seen from outside, its objects and roofs are lit as outdoors, not by their rooms.
            if (instance.part == Part::Object || instance.part == Part::Roof || instance.litOutdoors) {
                instance.litOutdoors = true;
                instance.lightSet = -1;
                instance.partLightSets.clear();
            }
            instance.shadesPool = instance.part == Part::Object && besidePool(instance);
            instance.part = Part::Other;
            instance.underside = Instance{}.underside;
            instance.walls.clear();
            instance.neighborHouse = true;
            // Objects' pictures from the sun fall on the played lot alone.
            instance.shadowMesh = -1;
            kept.push_back(std::move(instance));
        }
    }
    scene.instances = std::move(kept);
    scene.walls.clear();
    scene.actors.clear();
    scene.placedObjects.clear();
    // Seen only from outside, so whatever is drawn alike is drawn together, in squares of 16 tiles
    // so that what is out of view is still left out.
    constexpr float kMergeCell = 16;
    ts2::diag::Timer timer("house: merge");
    mergeAlike(scene, kMergeCell);
    app::addNeighborSnow(scene, std::move(snow));
    leaveOutUnusedImages(scene, imageKeys);
    return scene;
}

// How many of its largest texture levels a neighbor's house leaves out, by its distance in tiles from
// the played lot.
int houseLevelsLeftOut(const ts2::scene::LotFootprint& played, const ts2::scene::LotFootprint& house) {
    constexpr float kAllLevelsTiles = 8, kOneLevelLessTiles = 24;
    const float dx = std::max({0.0f, house.x0 - played.x1, played.x0 - house.x1});
    const float dy = std::max({0.0f, house.y0 - played.y1, played.y0 - house.y1});
    const float gap = std::sqrt(dx * dx + dy * dy);
    return gap < kAllLevelsTiles ? 0 : gap < kOneLevelLessTiles ? 1 : 2;
}

// DXT textures take little video memory, so they keep all their levels. An image that lost levels gets
// its own key, so it is shared only with houses that lost as many.
void leaveOutHouseLevels(ts2::scene::Scene& scene, std::vector<std::string>& imageKeys, const std::map<std::string, int>& shared, int levels) {
    std::set<int> lightMaps;
    for (const auto& instance : scene.instances) {
        lightMaps.insert(instance.lightMap);
        lightMaps.insert(instance.incidenceMap);
    }
    for (std::size_t i = 0; i < scene.images.size() && i < imageKeys.size(); ++i) {
        if (imageKeys[i].empty() || shared.contains(imageKeys[i]) || lightMaps.contains(static_cast<int>(i)) ||
            !scene.images[i].blockLevels.empty()) {
            continue;
        }
        if (const int lost = ts2::scene::leaveOutLargestLevels(scene.images[i], levels); lost > 0) {
            imageKeys[i] += std::format("#less{}", lost);
        }
    }
}

// Compresses a house's incidence maps to DXT5 with all their levels, a quarter of the video memory of
// plain pixels. Its light maps stay plain, as DXT5 rounds dark colours so much that shadows get pink
// edges at night.
void compressIncidenceMaps(ts2::scene::Scene& scene) {
    std::set<int> maps;
    for (const auto& instance : scene.instances) {
        maps.insert(instance.incidenceMap);
    }
    for (const int i : maps) {
        if (i >= 0 && static_cast<std::size_t>(i) < scene.images.size()) {
            ts2::scene::compressWithLevels(scene.images[static_cast<std::size_t>(i)]);
        }
    }
}

ts2::scene::HouseLight lightOf(const ts2::scene::Scene& house, const app::LotShadowBand& band) {
    ts2::scene::HouseLight light;
    for (const int image : ts2::scene::houseLightImages(house)) {
        light.maps.push_back(house.images[static_cast<std::size_t>(image)]);
    }
    light.margin = band.margin;
    light.width = band.width;
    light.height = band.height;
    light.sun = band.sun;
    return light;
}

// The distance along the ground from a point to the nearest point of a box, 0 inside it.
float distanceToBox(const std::array<float, 2>& p, const ts2::scene::propfade::Box& box) {
    float sum = 0;
    for (std::size_t c = 0; c < 2; ++c) {
        const float gap = std::max({0.0f, box.low[c] - p[c], p[c] - box.high[c]});
        sum += gap * gap;
    }
    return std::sqrt(sum);
}

} // namespace

namespace app {

std::pair<ts2::scene::Scene, ts2::scene::SkirtArea> Game::makeSkirt(const SkirtSource& s, int margin) {
    const auto area = ts2::scene::lotSkirtArea(*s.hood->terrain, s.footprint, margin);
    ts2::scene::SceneBuilder builder(*s.assets);
    builder.setPoolStyleSea(s.poolStyleSea);
    builder.setSmoothLotSkirts(s.smoothLotSkirts);
    ts2::scene::addLotSkirt(builder, *s.hood->terrain, s.footprint, margin, s.terrainType, s.roadTextures, s.lotHeights.get(), s.groundLevel,
                            s.worldBounds ? &*s.worldBounds : nullptr, &s.groundLook);
    return {std::move(builder.scene()), area};
}

std::vector<std::uint8_t> Game::lotShown() const { return lotShown(lotView_.view); }

std::vector<std::uint8_t> Game::sunCasters() const {
    ts2::scene::View whole;
    whole.level = ts2::scene::everyLevel(lot_);
    auto casters = lotShown(whole);
    // What is mostly see-through casts none, unless it only fades because the camera is near it, as
    // everything around the lot does, or is sold out in Buy or Build mode.
    std::vector<std::uint8_t> nearCamera(casters.size());
    const auto mark = [&](std::size_t first, std::size_t count) {
        for (std::size_t i = first; i < first + count && i < nearCamera.size(); ++i) {
            nearCamera[i] = 1;
        }
    };
    for (const auto& [margin, around] : surroundings_) {
        mark(around.first, around.count);
    }
    for (const NeighborHouse& house : neighborHouses_) {
        mark(house.first, house.count);
        mark(house.interiorPlace.first, house.interiorPlace.count);
    }
    if (lotLife_) {
        for (const std::size_t instance : lotLife_->fadedNearCamera()) {
            mark(instance, 1);
        }
    }
    for (std::size_t i = 0; i < casters.size() && i < lot_.instances.size(); ++i) {
        const auto& instance = lot_.instances[i];
        const auto& color = instance.shapeColor;
        if (color && (*color)[3] < 0.5f && !nearCamera[i] && !instance.whiteAmbient) {
            casters[i] = 0;
        }
        if (instance.whiteAmbient && instance.shadowFacts.type == ts2::scene::kRugType) {
            casters[i] = 0;
        }
    }
    return casters;
}

std::vector<std::uint8_t> Game::lotShown(const ts2::scene::View& view) const {
    auto shown = ts2::scene::visibleInstances(lot_, view);
    const auto hide = [&](std::size_t first, std::size_t count) {
        for (std::size_t i = first; i < first + count && i < shown.size(); ++i) {
            shown[i] = 0;
        }
    };
    for (const auto& [margin, around] : surroundings_) {
        if (margin != margin_) {
            hide(around.first, around.count);
        } else if (!lotViewOptions_.decorations) {
            hide(around.first, around.decorations);
        }
    }
    for (const NeighborHouse& house : neighborHouses_) {
        const bool shows = housesShown_.contains(house.id);
        if (!shows || house.interior != NeighborHouse::Interior::Shown) {
            hide(house.interiorPlace.first, house.interiorPlace.count);
        }
        if (!shows) {
            hide(house.first, house.count);
            continue;
        }
        // Buy and Build modes lay their grid over the lot being played only.
        for (std::size_t i = house.first; i < house.first + house.count && i < shown.size(); ++i) {
            const auto part = lot_.instances[i].part;
            if (part == ts2::scene::Part::Grid || part == ts2::scene::Part::UpperGrid || part == ts2::scene::Part::ActiveGrid) {
                shown[i] = 0;
            }
        }
    }
    // The neighbors' imposter objects hide with their imposters: all with Neighbors off, and a lot's
    // while its real house shows.
    const auto around = surroundings_.find(margin_);
    if (around != surroundings_.end()) {
        for (std::size_t i = around->second.first; i < around->second.first + around->second.decorations && i < shown.size(); ++i) {
            const auto& lot = lot_.instances[i].imposterLot;
            if (lot && (!lotViewOptions_.neighbors || housesShown_.contains(*lot))) {
                shown[i] = 0;
            }
        }
    }
    return shown;
}

// The folder a neighborhood's High lot imposter pictures are kept in, out of its saves. Those drawn
// with the ponds drawn like pools are kept apart, so that switching Water back finds the others
// still there.
std::filesystem::path Game::imposterCache(const std::filesystem::path& hood, bool poolStylePonds) const {
    const auto folder = options_.user / "NeoTS2Cache" / "Imposters" / hood.filename();
    return poolStylePonds ? folder / "RealisticWater" : folder;
}

std::filesystem::path Game::houseLightFolder() const {
    return options_.user / "NeoTS2Cache" / "Houses" / openFolder_.filename();
}

// For lots saved with changes while the High option is off.
std::filesystem::path Game::redrawnImposters(const std::filesystem::path& hood) const {
    return imposterCache(hood, false) / "Redrawn";
}

// The lot being played was just saved. When it `changed`, or was never drawn, its imposter is drawn from
// it once the neighborhood shows again.
void Game::noteLotImposter(bool changed) {
    const auto folder = redrawnImposters(openFolder_);
    if (changed) {
        ts2::scene::noteImposterOutdated(folder, lotFile_);
    }
    const auto& lots = hood_.stats.imposterLots;
    const auto at = std::find_if(lots.begin(), lots.end(), [&](const auto& lot) { return lot.lot.id == enteredLot_; });
    if (at == lots.end() || (!changed && at->redraw) || !ts2::scene::imposterOutdated(folder, lotFile_)) {
        return;
    }
    auto& lot = hood_.stats.imposterLots[static_cast<std::size_t>(at - lots.begin())];
    lot.redraw = true;
    lot.drawn = false;
    imposterToRedraw_ = true;
}

// Lets the imposters' baker go on a thread of its own, as it waits for its work in flight and its asset
// reader takes a while to let go. Bakers let go earlier that are done are forgotten.
void Game::freeImposterBaker() {
    std::erase_if(imposterBakersFreeing_, [](const std::future<void>& f) { return f.wait_for(std::chrono::seconds(0)) == std::future_status::ready; });
    if (imposterBaker_) {
        imposterBakersFreeing_.push_back(std::async(std::launch::async, [baker = std::move(imposterBaker_)]() mutable { baker.reset(); }));
    }
    renderer_.releasePictureTargets();
}

// Starts drawing the open neighborhood's High lot imposters (or putting the game's own pictures back)
// for the lots whose imposters aren't so yet, and those of lots changed since they were drawn. Makes
// `high` what they are becoming.
void Game::startImposterBaker(bool high) {
    freeImposterBaker();
    highImposters_ = high;
    imposterToRedraw_ = false;
    std::vector<app::ImposterBaker::Lot> lots;
    for (const auto& lot : hood_.stats.imposterLots) {
        if (lot.redraw ? !lot.drawn || lot.high != high : !lot.empty && lot.high != high) {
            lots.push_back({lot.lot, lot.file, lot.redraw});
        }
    }
    if (!lots.empty()) {
        // As the neighborhood shown was built, which a change of Water builds again.
        const bool ponds = liveHoodPonds(hoodSea_, hoodPonds_);
        imposterBaker_ = std::make_unique<app::ImposterBaker>(install_, renderer_, ts2::scene::ImposterFolders{imposterCache(openFolder_, ponds), redrawnImposters(openFolder_)},
                                                              std::move(lots), hood_.stats.imposterZOffset, high, ponds, hood_.stats.season);
    }
}

void Game::showRedrawnLot(app::ImposterBaker::Baked& baked) {
    auto& scene = hood_.scene;
    const auto footprint = std::find_if(hood_.stats.lotFootprints.begin(), hood_.stats.lotFootprints.end(), [&](const auto& f) { return f.id == baked.lot; });
    if (footprint == hood_.stats.lotFootprints.end() || !scene.terrain) {
        return;
    }
    for (auto& instance : scene.instances) {
        if (instance.imposterLot == baked.lot && instance.name != ts2::scene::kNeighborhoodPondsName) {
            instance.hidden = true;
        }
    }
    if (footprint->placeholder >= 0 && static_cast<std::size_t>(footprint->placeholder) < scene.instances.size()) {
        scene.instances[static_cast<std::size_t>(footprint->placeholder)].hidden = true;
        footprint->placeholder = -1;
    }
    const std::size_t first = scene.instances.size();
    app::appendScene(scene, std::move(*baked.objects), ts2::scene::Transform{});
    const auto before = footprint->effectAnchor;
    footprint->top = baked.top;
    footprint->effectAnchor[2] = baked.topWithObjects + ts2::scene::kEffectAboveLot;
    if (footprint->hasImposter) {
        hood_.plumbobs.move(before, footprint->effectAnchor);
    } else {
        footprint->hasImposter = true;
        ++hood_.stats.imposters;
        if (hood_.effects) {
            ts2::scene::SceneBuilder builder(*assets_.get());
            ts2::scene::NeighborhoodPlumbobs plumbobs;
            app::addLotPlumbobs(builder, *hood_.effects, *footprint, plumbobs);
            const std::size_t at = scene.instances.size();
            app::appendScene(scene, std::move(builder.scene()), ts2::scene::Transform{});
            hood_.plumbobs.append(std::move(plumbobs), at);
        }
        app::showPlumbobs(openFolder_, hood_.stats, hood_.plumbobs);
    }
    renderer_.addMaterials(scene);
    renderer_.addMeshes(scene);
    for (std::size_t i = first; i < scene.instances.size(); ++i) {
        renderer_.setInstance(scene, i);
    }
    if (footprint->highlight >= 0 && static_cast<std::size_t>(footprint->highlight) < scene.instances.size()) {
        const auto mesh = static_cast<std::size_t>(scene.instances[static_cast<std::size_t>(footprint->highlight)].mesh);
        if (mesh < scene.meshes.size() && !scene.meshes[mesh].primitives.empty()) {
            auto highlight = ts2::scene::lotHighlightMesh(*scene.terrain, *footprint, scene.meshes[mesh].primitives.front().material, false);
            if (!highlight.primitives.empty()) {
                scene.meshes[mesh] = std::move(highlight);
                renderer_.replaceMeshes(scene, {mesh});
            }
        }
    }
    showHoodInstances();
}

// Moves the imposters' baking on between neighborhood frames, showing each lot as it is done. It
// waits while a worker reads the neighborhood's scene, and while the Move or Rotate Lot tool carries
// or places a lot, whose imposter it has moved.
void Game::stepImposterBaker() {
    if (!imposterBaker_ || !hood_.scene.terrain || hoodSceneInUse() || moveLot_.lot != 0 || moveLot_.placing != 0 || placeLot_.hood || placeLot_.placing != 0) {
        return;
    }
    auto baked = imposterBaker_->step(app::ImposterBaker::kStepBudget);
    for (auto& done : baked) {
        // A lot's textures come uploaded ahead, so only its parts go up here.
        ts2::scene::replaceImposter(*hood_.scene.terrain, done.lot, std::move(done.imposter));
        renderer_.addImposters(hood_.scene, std::move(done.textures));
        if (done.objects) {
            showRedrawnLot(done);
        }
        for (auto& lot : hood_.stats.imposterLots) {
            if (lot.lot.id == done.lot) {
                lot.high = highImposters_;
                lot.drawn = lot.redraw;
            }
        }
    }
    if (imposterBaker_->done()) {
        freeImposterBaker();
    }
}

void Game::applyLotViewOptions() {
    lotViewOptions_ = lotView(lotUi_.gameOptions());
    renderer_.setImpostersShown(lotViewOptions_.neighbors);
    if (skirtSource_) {
        showMargin(lotViewOptions_.skirtMargin.value_or(skirtSource_->defaultMargin));
    }
}

// With Real Houses, the neighbors within the View Distance start to build, the nearest first and one at
// a time. Their imposters show until each is ready. Each costs about 30 MB of video memory and 65 MB of
// memory. A house already built stays, ready to show again.
void Game::startNeighborHouses() {
    // No more than the renderer can leave out of the ground around the lot.
    constexpr std::size_t kMostHouses = ts2::render::kMaxNeighborGrounds;
    neighborsToBuild_.clear();
    if (!surroundings_.contains(margin_) || !lotViewOptions_.realHouses) {
        return;
    }
    const float x = lotPlace_.m[3], y = lotPlace_.m[7];
    const std::set<std::uint32_t> ids = lotsAround();
    for (const auto& footprint : hood_.stats.lotFootprints) {
        const bool built = std::any_of(neighborHouses_.begin(), neighborHouses_.end(), [&](const NeighborHouse& house) { return house.id == footprint.id; });
        if (ids.contains(footprint.id) && !built) {
            neighborsToBuild_.push_back(footprint);
        }
    }
    const auto away = [&](const ts2::scene::LotFootprint& f) {
        const float dx = (f.x0 + f.x1) / 2 - x, dy = (f.y0 + f.y1) / 2 - y;
        return dx * dx + dy * dy;
    };
    std::sort(neighborsToBuild_.begin(), neighborsToBuild_.end(), [&](const auto& a, const auto& b) { return away(a) < away(b); });
    const std::size_t room = kMostHouses - std::min(kMostHouses, neighborHouses_.size());
    if (neighborsToBuild_.size() > room) {
        neighborsToBuild_.resize(room);
    }
    std::reverse(neighborsToBuild_.begin(), neighborsToBuild_.end());
    ts2::diag::info(std::format("lot view: {} neighbors to build as real houses", neighborsToBuild_.size()));
}

// The neighbors' imposters of a View Distance, less those with a real house showing.
// Real Houses in force: any left to build start, and what is built shows.
void Game::applyNeighborHouses() {
    showNeighborHouses();
    startNeighborHouses();
}

// The houses or their imposters show, and the ground around the lot makes room for the houses.
// The built houses in place of their imposters, with Real Houses on. The imposters stay uploaded.
// Where lots overlap, the played lot keeps the shared tiles, and between neighbors the lower lot id,
// less its road rows, which no neighbor draws.
std::vector<std::array<float, 4>> Game::tilesTakenFrom(const ts2::scene::LotFootprint& house) const {
    std::vector<std::array<float, 4>> taken;
    const auto overlaps = [&](const ts2::scene::LotFootprint& f) {
        return f.x0 < house.x1 && house.x0 < f.x1 && f.y0 < house.y1 && house.y0 < f.y1;
    };
    if (skirtSource_ && overlaps(skirtSource_->footprint)) {
        const auto& f = skirtSource_->footprint;
        taken.push_back({f.x0, f.y0, f.x1, f.y1});
    }
    for (const auto& f : hood_.stats.lotFootprints) {
        if (f.id < house.id && overlaps(f)) {
            taken.push_back(ts2::scene::groundBesideRoads(f));
        }
    }
    return taken;
}

std::set<std::uint32_t> Game::lotsAround() const {
    std::set<std::uint32_t> ids;
    if (const auto around = surroundings_.find(margin_); around != surroundings_.end()) {
        for (const auto& part : around->second.imposters) {
            ids.insert(part.lot);
        }
    }
    return ids;
}

void Game::showNeighborHouses() {
    const auto around = lotViewOptions_.realHouses ? lotsAround() : std::set<std::uint32_t>{};
    std::set<std::uint32_t> shown;
    neighborGrounds_.clear();
    for (const NeighborHouse& house : neighborHouses_) {
        if (around.contains(house.id)) {
            shown.insert(house.id);
            neighborGrounds_.push_back(house.ground);
        }
    }
    renderer_.setImpostersLeftOut(shown);
    renderer_.setNeighborGrounds(neighborGrounds_);
    if (shown != housesShown_) {
        housesShown_ = std::move(shown);
        redrawStreetShadow();
    }
}

// The house nearest the camera whose interior is wanted and not built yet, when one is near enough.
Game::NeighborHouse* Game::interiorToBuild(const std::function<bool(std::uint32_t)>& building) {
    if (!houseFocus_) {
        return nullptr;
    }
    NeighborHouse* nearest = nullptr;
    float nearestDistance = kInteriorReach;
    for (NeighborHouse& house : neighborHouses_) {
        const auto state = house.interior;
        if ((state != NeighborHouse::Interior::None && state != NeighborHouse::Interior::Freed) || !housesShown_.contains(house.id) || building(house.id)) {
            continue;
        }
        if (const float d = distanceToBox(*houseFocus_, house.box); d < nearestDistance) {
            nearest = &house;
            nearestDistance = d;
        }
    }
    return nearest;
}

// Called once a frame. One waiting house part is added each frame.
void Game::buildNextNeighborHouse() {
    houseAddedThisFrame_ = false;
    if (!inLot_) {
        housesWaiting_.clear();
    } else if (!housesWaiting_.empty()) {
        NeighborBuilt next = std::move(housesWaiting_.front());
        housesWaiting_.pop_front();
        addNeighborHouse(std::move(next));
    }
    for (std::size_t w = 0; w < houseWorkers_.size(); ++w) {
        buildNextNeighborHouse(w);
    }
}

// The nearest house not being built yet, on worker `w` when it is free. With none left, a house lit for
// another lighting state than the lot's now is built again for its light maps.
void Game::buildNextNeighborHouse(std::size_t w) {
    HouseWorker& worker = houseWorkers_[w];
    if (!inLot_ || worker.building.valid()) {
        return;
    }
    if (worker.opening.valid()) {
        if (loading(worker.opening)) {
            return;
        }
        try {
            worker.assets = worker.opening.get();
        } catch (const std::exception& ex) {
            // The house opens its own below.
            ts2::diag::error(std::format("couldn't open the game's packages for the neighbors' houses: {}", ex.what()));
        }
    }
    const auto building = [&](std::uint32_t lot) {
        return std::any_of(houseWorkers_.begin(), houseWorkers_.end(), [&](const HouseWorker& other) { return other.building.valid() && other.lot == lot; }) ||
               std::any_of(housesWaiting_.begin(), housesWaiting_.end(), [&](const NeighborBuilt& b) { return b.id == lot; });
    };
    const std::string state = lotDaylight_ ? lotDaylight_->state() : std::string("day");
    const ts2::scene::LotFootprint* next = nullptr;
    bool relight = false, interior = false, readKept = true;
    std::optional<std::vector<int>> imageAtBefore;
    ts2::scene::SeasonLook season = lotSeason();
    if (const auto first = std::find_if_not(neighborsToBuild_.rbegin(), neighborsToBuild_.rend(), [&](const auto& f) { return building(f.id); });
        first != neighborsToBuild_.rend()) {
        next = &*first;
    } else {
        for (const NeighborHouse& house : neighborHouses_) {
            if (house.state != state && !building(house.id)) {
                next = &house.footprint;
                season = house.season;
                relight = true;
                readKept = house.keptLightFits;
                break;
            }
        }
    }
    if (next == nullptr) {
        if (NeighborHouse* house = interiorToBuild(building)) {
            if (house->interior == NeighborHouse::Interior::Freed) {
                imageAtBefore = house->interiorPlace.imageAt;
                season = house->interiorSeason;
            }
            house->interior = NeighborHouse::Interior::Building;
            next = &house->footprint;
            interior = true;
        }
    }
    if (next == nullptr) {
        return;
    }
    const std::uint32_t id = next->id;
    worker.lot = id;
    const auto file = openFolder_ / "Lots" / (openFolder_.filename().u8string() + u8"_Lot" + std::u8string(reinterpret_cast<const char8_t*>(std::to_string(id).c_str())) + u8".package");
    // Houses are built one at a time and the shared images change only as one is added, so they stay
    // as they are now until this one is added.
    const ts2::render::IRenderer* uploader = renderer_.capabilities().threadedPrepare && !relight ? &renderer_ : nullptr;
    // Bounce light looks at the images' pixels, and an interior built again must bring the images it brought before.
    ts2::scene::SceneBuilder::DrawnImages drawn;
    if (!imageAtBefore && !ts2::scene::litground::on()) {
        for (const auto& [key, at] : sharedImages_) {
            if (at >= 0 && static_cast<std::size_t>(at) < lot_.images.size() && lot_.images[static_cast<std::size_t>(at)].width > 0) {
                const auto& image = lot_.images[static_cast<std::size_t>(at)];
                drawn.emplace(key, std::array{image.width, image.height});
            }
        }
    }
    worker.building = std::async(std::launch::async, [install = install_, assets = worker.assets, file, id, w, shared = sharedImages_, uploader,
                                                   drawn = std::move(drawn), keepPixels = !renderer_.capabilities().blockTextures,
                                                   poolStylePonds = realisticPonds_, hood = skirtSource_ && skirtSource_->hood && skirtSource_->hood->terrain ? &*skirtSource_->hood->terrain : nullptr, place = next->place,
                                                   own = ts2::scene::groundBesideRoads(*next), beachSide = next->beachSide, taken = tilesTakenFrom(*next), state, relight, interior, readKept, season, imageAtBefore, casters = lotCasters_, lightFolder = houseLightFolder(),
                                                   levelsLeftOut = skirtSource_ ? houseLevelsLeftOut(skirtSource_->footprint, *next) : 0,
                                                   // Keeps the terrain `hood` points into while a lot left meanwhile frees its own.
                                                   keepHood = skirtSource_]() mutable {
        NeighborBuilt built;
        built.id = id;
        built.worker = w;
        built.state = state;
        built.relight = relight;
        built.interior = interior;
        built.season = season;
        try {
            const app::LotStanding standing{id, place, casters};
            const std::string lightKey = interior ? std::string() : app::houseLightKey(install, file, standing, state, season, poolStylePonds, beachSide, own, taken);
            const auto lightFile = ts2::scene::houseLightFile(lightFolder, file, state, ts2::scene::seasonNumber(season));
            if (relight && readKept && !lightKey.empty()) {
                ts2::diag::Timer timer("house: read kept light");
                if (auto kept = ts2::scene::loadHouseLight(lightFile, lightKey)) {
                    built.light = std::move(*kept);
                    built.lightKept = true;
                    built.assets = std::move(assets);
                    return built;
                }
            }
            ts2::diag::Timer whole("house: whole");
            if (!assets) {
                ts2::diag::Timer timer("house: open assets");
                assets = std::make_shared<ts2::scene::Assets>(install);
            }
            built.assets = std::move(assets);
            std::function<float(float, float)> beside;
            std::function<float(int, int)> skirtCorner;
            if (hood != nullptr) {
                // On and inside the played lot's edge the skirt takes the played lot's own heights.
                // The shared edge of two lots is on both, so the test reaches a little past it.
                const auto played = keepHood.get();
                const auto toPlayed = played->footprint.place.rigidInverse();
                const auto playedGround = [played, toPlayed](float wx, float wy, bool atCorner) -> std::optional<float> {
                    const auto& f = played->footprint;
                    constexpr float kOnEdge = 0.01f;
                    if (!played->lotHeights || wx < f.x0 - kOnEdge || wx > f.x1 + kOnEdge || wy < f.y0 - kOnEdge || wy > f.y1 + kOnEdge) {
                        return std::nullopt;
                    }
                    float p[3] = {wx, wy, 0};
                    toPlayed.apply(p, true);
                    p[2] = atCorner ? played->lotHeights->corner(played->groundLevel, p[0], p[1]) : played->lotHeights->blended(played->groundLevel, p[0], p[1]);
                    f.place.apply(p, true);
                    return p[2];
                };
                skirtCorner = [hood, playedGround](int x, int y) {
                    return playedGround(static_cast<float>(x) * hood->tileSize, static_cast<float>(y) * hood->tileSize, true)
                        .value_or(hood->heights[static_cast<std::size_t>(y) * hood->columns + static_cast<std::size_t>(x)]);
                };
                beside = [hood, playedGround](float wx, float wy) { return playedGround(wx, wy, false).value_or(skirtHeight(*hood, wx, wy)); };
            }
            built.scene = neighborHouse(*built.assets, file, state, built.imageKeys, poolStylePonds, hood, skirtCorner, beside, place, own, taken,
                                        interior ? HousePart::Interior : HousePart::Shell, beachSide, standing, interior ? nullptr : &built.band, season,
                                        std::move(drawn), keepPixels);
            compressIncidenceMaps(built.scene);
            if (!lightKey.empty() && (relight || !ts2::scene::houseLightKept(lightFile, lightKey))) {
                ts2::diag::Timer timer("house: keep light");
                if (!ts2::scene::saveHouseLight(lightFile, lightOf(built.scene, built.band), lightKey)) {
                    ts2::diag::warnOnce("lot view: a neighbor's light can't be kept in the cache folder, so it is worked out each time");
                }
            }
            if (relight) {
                built.light = lightOf(built.scene, built.band);
                built.scene = {};
                return built;
            }
            if (uploader != nullptr) {
                ts2::diag::Timer timer("house: make texture levels");
                ts2::scene::makeBlockLevels(built.scene);
                if (levelsLeftOut > 0) {
                    leaveOutHouseLevels(built.scene, built.imageKeys, shared, levelsLeftOut);
                }
            }
            built.imageAt = imageAtBefore ? *imageAtBefore : sharedImageIndexes(built.imageKeys, shared, built.scene.images.size());
            built.imageAtBefore = imageAtBefore;
            if (uploader != nullptr && built.imageAt.size() == built.scene.images.size()) {
                ts2::diag::Timer timer("house: prepare upload");
                built.gpu = uploader->prepareAddition(built.scene, built.imageAt, interior);
            }
        } catch (const std::exception& ex) {
            ts2::diag::error(std::format("couldn't build neighbor's house, lot {}: {}", id, ex.what()));
            built.failed = true;
        }
        return built;
    });
}

// Adds a built house part to the lot's scene, uploaded, and returns where it went. With `shareImages`
// (a shell) its images can serve houses built after it. An interior's never do, so it can be freed
// alone.
Game::HousePartPlace Game::appendHousePart(NeighborBuilt& built, const ts2::scene::Transform& place, bool shareImages,
                                           std::vector<std::pair<std::size_t, std::size_t>>* lightMaps) {
    HousePartPlace at;
    at.first = lot_.instances.size();
    at.count = built.scene.instances.size();
    // Anything the lot gained before goes up first, so the house's prepared upload lines up.
    renderer_.addMaterials(lot_);
    renderer_.addMeshes(lot_);
    const std::size_t firstImage = lot_.images.size(), firstMesh = lot_.meshes.size();
    at.firstMesh = firstMesh;
    at.meshes = built.scene.meshes.size();
    at.firstMaterial = lot_.materials.size();
    at.materials = built.scene.materials.size();
    at.firstCube = lot_.envCubes.size();
    at.cubes = built.scene.envCubes.size();
    // A house built beside another uploaded its own copies of the images the other added meanwhile.
    // Those copies are freed and the house shares the other's.
    const std::vector<int> imageAt = sharedImageIndexes(built.imageKeys, sharedImages_, built.scene.images.size());
    if (built.gpu && built.imageAt.size() == imageAt.size()) {
        std::vector<std::size_t> nowShared;
        for (std::size_t i = 0, uploaded = 0; i < imageAt.size(); ++i) {
            if (built.imageAt[i] < 0) {
                if (imageAt[i] >= 0) {
                    nowShared.push_back(uploaded);
                }
                ++uploaded;
            }
        }
        renderer_.leaveOutPrepared(built.gpu, nowShared);
    }
    at.imageAt = imageAt;
    const std::vector<int> lightImages = ts2::scene::houseLightImages(built.scene);
    // The images moved in keep their order, so the ones not shared are numbered from firstImage on.
    for (std::size_t i = 0, next = firstImage; i < imageAt.size(); ++i) {
        if (imageAt[i] < 0) {
            const auto light = std::ranges::lower_bound(lightImages, static_cast<int>(i));
            if (lightMaps != nullptr && light != lightImages.end() && *light == static_cast<int>(i)) {
                lightMaps->emplace_back(static_cast<std::size_t>(light - lightImages.begin()), next);
            }
            if (shareImages && i < built.imageKeys.size() && !built.imageKeys[i].empty()) {
                sharedImages_.emplace(built.imageKeys[i], static_cast<int>(next));
            }
            at.ownImages.push_back(static_cast<int>(next));
            ++next;
        }
    }
    app::appendScene(lot_, std::move(built.scene), place, &imageAt);
    renderer_.addPrepared(lot_, std::move(built.gpu));
    for (std::size_t i = at.first; i < at.first + at.count; ++i) {
        renderer_.setInstance(lot_, i);
    }
    // The pictures and meshes now on the GPU are never read again, unlike the lot's own light maps and
    // objects. Each primitive stays, empty, so the instances' lists by primitive still line up.
    for (std::size_t i = firstImage; i < lot_.images.size(); ++i) {
        lot_.images[i].rgba = {};
        lot_.images[i].smallerLevels = {};
        lot_.images[i].blockLevels = {};
    }
    for (std::size_t i = firstMesh; i < lot_.meshes.size(); ++i) {
        for (auto& p : lot_.meshes[i].primitives) {
            ts2::scene::Primitive empty;
            empty.material = p.material;
            empty.group = std::move(p.group);
            empty.alphaSort = p.alphaSort;
            empty.origin = p.origin;
            p = std::move(empty);
        }
    }
    return at;
}

void Game::addNeighborHouse(NeighborBuilt built) {
    if (built.worker < houseWorkers_.size() && built.assets) {
        houseWorkers_[built.worker].assets = std::move(built.assets);
    }
    // A house part takes a few milliseconds to add, a large one over ten, so only one goes in a frame.
    if (houseAddedThisFrame_) {
        housesWaiting_.push_back(std::move(built));
        return;
    }
    houseAddedThisFrame_ = true;
    if (built.relight) {
        relightNeighborHouse(std::move(built));
        return;
    }
    if (inLot_ && !built.failed && imagesMissing(built.scene, sharedImageIndexes(built.imageKeys, sharedImages_, built.scene.images.size()))) {
        ts2::diag::warnOnce("lot view: a neighbor's house was built for images the lot no longer has, so it is left out");
        built.failed = true;
    }
    if (built.interior) {
        addHouseInterior(std::move(built));
        return;
    }
    const auto where = std::find_if(neighborsToBuild_.begin(), neighborsToBuild_.end(), [&](const ts2::scene::LotFootprint& f) { return f.id == built.id; });
    if (!inLot_ || where == neighborsToBuild_.end()) {
        return;
    }
    const ts2::scene::LotFootprint footprint = *where;
    neighborsToBuild_.erase(where);
    if (built.failed) {
        return;
    }
    NeighborHouse house;
    house.id = footprint.id;
    const HousePartPlace at = appendHousePart(built, footprint.place, true, &house.lightMaps);
    house.first = at.first;
    house.count = at.count;
    const auto shared = std::count_if(at.imageAt.begin(), at.imageAt.end(), [](int i) { return i >= 0; });
    house.footprint = footprint;
    house.state = built.state;
    house.season = built.season;
    house.band = std::move(built.band);
    const auto ground = ts2::scene::groundBesideRoads(footprint);
    house.ground = {ground[0], ground[2], ground[1], ground[3]};
    const ts2::scene::Transform toLot = lotPlace_.rigidInverse();
    float low[3] = {footprint.x0, footprint.y0, footprint.z}, high[3] = {footprint.x1, footprint.y1, footprint.top};
    toLot.apply(low, true);
    toLot.apply(high, true);
    for (std::size_t c = 0; c < 3; ++c) {
        house.box.low[c] = std::min(low[c], high[c]);
        house.box.high[c] = std::max(low[c], high[c]);
    }
    neighborHouses_.push_back(house);
    showNeighborHouses();
    renderer_.show(lotShown());
    const std::string memory = ts2::render::videoMemoryText();
    ts2::diag::info(std::format("lot view: lot {} shows as a real house ({} instances, {} images shared{})", footprint.id, house.count, shared,
                                memory.empty() ? "" : ", video memory: " + memory));
}

void Game::redrawStreetShadow() {
    if (streetShadow_ < 0 || static_cast<std::size_t>(streetShadow_) >= lot_.images.size() || !streetArea_.valid()) {
        return;
    }
    ts2::scene::Image picture = app::emptyStreetShadow(streetArea_);
    for (const NeighborHouse& house : neighborHouses_) {
        if (housesShown_.contains(house.id)) {
            app::stampStreetShadow(picture, streetArea_, house.band, house.footprint.place);
        }
    }
    lot_.images[static_cast<std::size_t>(streetShadow_)] = std::move(picture);
    renderer_.setImages(lot_, {streetShadow_});
    // The renderer keeps it now.
    lot_.images[static_cast<std::size_t>(streetShadow_)].rgba = {};
}

// A house built again in the lot's lighting state now: its new light maps take the place of the old ones,
// fading with the lot's if they are still fading.
void Game::relightNeighborHouse(NeighborBuilt built) {
    const auto house = std::find_if(neighborHouses_.begin(), neighborHouses_.end(), [&](const NeighborHouse& h) { return h.id == built.id; });
    if (!inLot_ || house == neighborHouses_.end()) {
        return;
    }
    const bool fits = std::ranges::all_of(house->lightMaps, [&](const auto& at) {
        return at.first < built.light.maps.size() && at.second < lot_.images.size() && built.light.maps[at.first].width == lot_.images[at.second].width &&
               built.light.maps[at.first].height == lot_.images[at.second].height;
    });
    if (built.lightKept && !fits) {
        house->keptLightFits = false;
        return;
    }
    // A failed build isn't tried again for this state.
    house->state = built.state;
    if (built.failed) {
        return;
    }
    house->keptLightFits = true;
    house->band = {built.light.margin, built.light.width, built.light.height, std::move(built.light.sun)};
    redrawStreetShadow();
    std::vector<int> changed;
    for (const auto& [own, inLot] : house->lightMaps) {
        if (own >= built.light.maps.size() || inLot >= lot_.images.size()) {
            continue;
        }
        const auto& fresh = built.light.maps[own];
        if (fresh.width != lot_.images[inLot].width || fresh.height != lot_.images[inLot].height) {
            ts2::diag::warning(std::format("lot view: lot {} came out differently and keeps some of its old light", house->id));
            break;
        }
        lot_.images[inLot] = std::move(built.light.maps[own]);
        changed.push_back(static_cast<int>(inLot));
    }
    renderer_.setImages(lot_, changed, true);
    for (const int i : changed) {
        auto& image = lot_.images[static_cast<std::size_t>(i)];
        image.rgba = {};
        image.smallerLevels = {};
        image.blockLevels = {};
    }
}

// A house between the camera and the lot fades as its imposter would. An interior just added fades in.
void Game::fadeNeighborHouses(const std::array<float, 3>& eye) {
    namespace propfade = ts2::scene::propfade;
    // Interiors go by the point the camera looks at, which zooming leaves where it is.
    float focus[3] = {orbit_.target[0], orbit_.target[1], orbit_.target[2]};
    lotPlace_.rigidInverse().apply(focus, true);
    houseFocus_ = std::array<float, 2>{focus[0], focus[1]};
    const float fade = lotViewOptions_.fadeSquared;
    const auto reach = fade > 0 ? propfade::reach(eye, lot_.lotSize) : std::nullopt;
    const std::uint64_t now = ts2::platform::ticksNs();
    const auto colorOf = [](float alpha) { return alpha == 1.0f ? std::nullopt : std::optional(std::array<float, 4>{1, 1, 1, alpha}); };
    const auto setColor = [&](std::size_t first, std::size_t count, float alpha) {
        for (std::size_t i = first; i < first + count && i < lot_.instances.size(); ++i) {
            lot_.instances[i].shapeColor = colorOf(alpha);
            renderer_.setShapeColor(i, colorOf(alpha));
        }
    };
    constexpr double kInteriorFadeNs = 0.5e9;
    for (NeighborHouse& house : neighborHouses_) {
        const float alpha = reach ? propfade::imposterAlpha(house.box, eye, *reach, fade) : 1.0f;
        const bool interior = house.interior == NeighborHouse::Interior::Shown;
        const float shown = !interior ? 1.0f : static_cast<float>(std::min(1.0, static_cast<double>(now - house.interiorAddedNs) / kInteriorFadeNs));
        const bool changed = alpha != house.alpha;
        if (changed) {
            house.alpha = alpha;
            setColor(house.first, house.count, alpha);
        }
        if (interior && (changed || shown != house.interiorShown)) {
            house.interiorShown = shown;
            setColor(house.interiorPlace.first, house.interiorPlace.count, alpha * shown);
        }
    }
    freeFarInteriors();
}

// Adds a house's interior, or puts it back where it was freed.
void Game::addHouseInterior(NeighborBuilt built) {
    using Interior = NeighborHouse::Interior;
    const auto house = std::find_if(neighborHouses_.begin(), neighborHouses_.end(), [&](const NeighborHouse& h) { return h.id == built.id; });
    if (!inLot_ || house == neighborHouses_.end()) {
        return;
    }
    if (built.failed || built.scene.instances.empty()) {
        house->interior = Interior::Failed;
        return;
    }
    if (house->interiorPlace.count > 0) {
        refillHouseInterior(*house, std::move(built));
    } else {
        house->interiorSeason = built.season;
        house->interiorPlace = appendHousePart(built, house->footprint.place, false, nullptr);
    }
    if (house->interior == Interior::Failed) {
        return;
    }
    house->interior = Interior::Shown;
    house->interiorShown = 0;
    house->interiorAddedNs = ts2::platform::ticksNs();
    const HousePartPlace& at = house->interiorPlace;
    for (std::size_t i = at.first; i < at.first + at.count && i < lot_.instances.size(); ++i) {
        lot_.instances[i].shapeColor = std::array<float, 4>{1, 1, 1, 0};
        renderer_.setShapeColor(i, lot_.instances[i].shapeColor);
    }
    renderer_.show(lotShown());
    const std::string memory = ts2::render::videoMemoryText();
    ts2::diag::info(std::format("lot view: lot {}'s interior added ({} instances{})", built.id, at.count,
                                memory.empty() ? "" : ", video memory: " + memory));
}

// Puts an interior built again into the places its first one left. It must come out as the first did,
// or it is left out for good.
void Game::refillHouseInterior(NeighborHouse& house, NeighborBuilt built) {
    const HousePartPlace& at = house.interiorPlace;
    const bool same = built.scene.instances.size() == at.count && built.scene.meshes.size() == at.meshes &&
                      built.scene.materials.size() == at.materials && built.scene.envCubes.size() == at.cubes && built.gpu;
    if (!same || !renderer_.refillPrepared(std::move(built.gpu), at.firstMesh, at.firstMaterial, at.ownImages, at.firstCube)) {
        ts2::diag::warning(std::format("lot view: lot {}'s interior came out differently and stays left out", house.id));
        house.interior = NeighborHouse::Interior::Failed;
    }
}

void Game::freeFarInteriors() {
    if (!houseFocus_ || !renderer_.capabilities().refill) {
        return;
    }
    bool freed = false;
    for (NeighborHouse& house : neighborHouses_) {
        if (house.interior != NeighborHouse::Interior::Shown || distanceToBox(*houseFocus_, house.box) <= kInteriorLeave) {
            continue;
        }
        const HousePartPlace& at = house.interiorPlace;
        std::vector<std::size_t> meshes(at.meshes);
        std::iota(meshes.begin(), meshes.end(), at.firstMesh);
        std::vector<int> cubes(at.cubes);
        std::iota(cubes.begin(), cubes.end(), static_cast<int>(at.firstCube));
        if (renderer_.releaseUploaded(meshes, at.ownImages, cubes)) {
            house.interior = NeighborHouse::Interior::Freed;
            freed = true;
            const std::string memory = ts2::render::videoMemoryText();
            ts2::diag::info(std::format("lot view: lot {}'s interior freed{}", house.id, memory.empty() ? "" : ", video memory: " + memory));
        }
    }
    if (freed) {
        renderer_.show(lotShown());
    }
}

void Game::showMargin(int margin) {
    if (!skirtSource_) {
        return;
    }
    margin = app::marginWithin(*skirtSource_->hood->terrain, skirtSource_->footprint, margin);
    const int key = surroundingsKey(margin, skirtSource_->poolStyleSea);
    if (key == margin_) {
        return;
    }
    const auto built = surroundings_.find(key);
    if (built == surroundings_.end()) {
        // One build at a time. The one that finishes looks for the margin wanted then.
        if (!surroundingsBuilding_.valid()) {
            surroundingsBuilding_ = std::async(std::launch::async, [source = skirtSource_, margin, key] {
                const auto& hood = *source->hood;
                SurroundingsBuilt out;
                out.margin = key;
                ts2::scene::SkirtArea area;
                std::tie(out.skirt, area) = makeSkirt(*source, margin);
                out.sharesParts = app::partsOf(hood) == source->hoodParts;
                out.decorations = app::propsToAdd(hood, source->footprint, area, out.sharesParts);
                out.imposters = hood.terrain->imposters;
                app::keepImpostersAround(out.imposters, hood.terrain->imposterLift, source->footprint, app::groundOf(area, hood.terrain->tileSize));
                return out;
            });
        }
        return;
    }
    margin_ = key;
    if (lot_.terrain) {
        lot_.terrain->imposters = built->second.imposters;
        lot_.terrain->seaHazesGround = built->second.seaHazesGround;
    }
    renderer_.setSurroundings(lot_);
    applyNeighborHouses();
}

void Game::addSurroundings(SurroundingsBuilt built) {
    if (!inLot_ || !skirtSource_ || surroundings_.contains(built.margin)) {
        return;
    }
    Surroundings around;
    around.first = lot_.instances.size();
    around.decorations = built.decorations.instances.size();
    around.count = around.decorations + built.skirt.instances.size();
    around.imposters = std::move(built.imposters);
    around.seaHazesGround = app::hasPoolStyleSea(built.skirt);
    app::addProps(lot_, std::move(built.decorations), built.sharesParts);
    app::appendScene(lot_, std::move(built.skirt), ts2::scene::Transform{});
    ts2::scene::lotlightmaps::linkSkirtLamps(lot_, lotPlace_);
    // Lit for the time of day the lot is lit for now, as the rest of its skirt.
    const bool day = !lotDaylight_ || ts2::content::stateTime(lotDaylight_->state()) != ts2::content::StateTime::Night;
    ts2::scene::lightLotSkirt(lot_, lotDaylight_ ? lotDaylight_->state() : std::string("day"));
    ts2::scene::poolwater::lightPoolWater(lot_, day);
    renderer_.addMaterials(lot_);
    renderer_.addMeshes(lot_);
    for (std::size_t i = around.first; i < around.first + around.count; ++i) {
        renderer_.setInstance(lot_, i);
        lotPicker_.update(lot_, i);
    }
    // Without the new ground the camera sinks far below the lot.
    cameraHeight_.surfacesChanged();
    ts2::diag::info(std::format("lot view: the ground {} tiles around the lot built ({} instances)", built.margin / 2, around.count));
    surroundings_.emplace(built.margin, std::move(around));
    showMargin(lotViewOptions_.skirtMargin.value_or(skirtSource_->defaultMargin));
}

void Game::fadeProps(const std::array<float, 3>& eye) {
    namespace propfade = ts2::scene::propfade;
    fadeNeighborHouses(eye);
    const auto around = surroundings_.find(margin_);
    if (around == surroundings_.end()) {
        return;
    }
    Surroundings& shown = around->second;
    if (shown.propBoxes.size() != shown.decorations) {
        const ts2::scene::Transform toLot = lotPlace_.rigidInverse();
        // The lot's tiles in the neighborhood. Its record places it on whole tiles.
        std::array<int, 4> lotTiles{};
        if (skirtSource_) {
            const auto& f = skirtSource_->footprint;
            lotTiles = {static_cast<int>(std::lround(f.x0 / 10)), static_cast<int>(std::lround(f.y0 / 10)), static_cast<int>(std::lround(f.x1 / 10)),
                        static_cast<int>(std::lround(f.y1 / 10))};
        }
        // Only the plants and decorations the game puts on its fade list get a box (see
        // fadesInLotView), and the rest are drawn as they are. Whether the game fades bridges is not
        // known yet, so they don't fade.
        shown.propBoxes.clear();
        for (std::size_t i = shown.first; i < shown.first + shown.decorations; ++i) {
            const auto* instance = i < lot_.instances.size() ? &lot_.instances[i] : nullptr;
            std::optional<propfade::Box> box;
            if (skirtSource_ && instance && instance->ground && instance->mesh >= 0 && static_cast<std::size_t>(instance->mesh) < lot_.meshes.size()) {
                box = propfade::placedBox(lot_.meshes[static_cast<std::size_t>(instance->mesh)], toLot * instance->transform);
                if (box && !propfade::fadesInLotView(*box, propfade::groundTiles(*instance->ground), lotTiles)) {
                    box.reset();
                }
            }
            shown.propBoxes.push_back(box);
        }
    }
    // With the Fade Distance off, or the camera over the lot, every prop is drawn as it is.
    const float fade = lotViewOptions_.fadeSquared;
    const auto reach = fade > 0 ? propfade::reach(eye, lot_.lotSize) : std::nullopt;
    for (std::size_t k = 0; k < shown.propBoxes.size(); ++k) {
        std::optional<float> alpha = 1.0f;
        if (reach && shown.propBoxes[k]) {
            alpha = propfade::alpha(*shown.propBoxes[k], eye, *reach, fade);
        }
        if (!alpha) {
            continue;
        }
        const std::optional<std::array<float, 4>> color =
            *alpha == 1.0f ? std::nullopt : std::optional(std::array<float, 4>{1, 1, 1, *alpha});
        const std::size_t i = shown.first + k;
        if (i < lot_.instances.size() && lot_.instances[i].shapeColor != color) {
            lot_.instances[i].shapeColor = color;
            renderer_.setShapeColor(i, color);
        }
    }

    // The neighbors' imposters: each a box around all of its parts, its ground among them.
    if (!shown.imposterBoxes) {
        const ts2::scene::Transform toLot = lotPlace_.rigidInverse();
        constexpr std::size_t kVertexFloats = 7;  // x, y, z, u, v, then the second set's u, v
        auto& boxes = shown.imposterBoxes.emplace();
        for (const auto& part : shown.imposters) {
            for (std::size_t v = 0; v + 2 < part.vertices.size(); v += kVertexFloats) {
                float at[3] = {part.vertices[v], part.vertices[v + 1], part.vertices[v + 2]};
                if (!std::isfinite(at[0]) || !std::isfinite(at[1]) || !std::isfinite(at[2])) {
                    continue;
                }
                toLot.apply(at, true);
                const auto [it, added] = boxes.try_emplace(part.lot, propfade::Box{{at[0], at[1], at[2]}, {at[0], at[1], at[2]}});
                for (std::size_t c = 0; c < 3 && !added; ++c) {
                    it->second.low[c] = std::min(it->second.low[c], at[c]);
                    it->second.high[c] = std::max(it->second.high[c], at[c]);
                }
            }
        }
    }
    std::map<std::uint32_t, float> alphas;
    if (reach) {
        for (const auto& [lot, box] : *shown.imposterBoxes) {
            if (const float a = propfade::imposterAlpha(box, eye, *reach, fade); a != 1.0f) {
                alphas.emplace(lot, a);
            }
        }
    }
    for (const auto& [lot, a] : imposterAlphas_) {
        if (!alphas.contains(lot)) {
            renderer_.setImposterAlpha(lot, 1);
        }
    }
    for (const auto& [lot, a] : alphas) {
        const auto was = imposterAlphas_.find(lot);
        if (was == imposterAlphas_.end() || was->second != a) {
            renderer_.setImposterAlpha(lot, a);
        }
    }
    imposterAlphas_ = std::move(alphas);
}

void Game::unfadeImposters() {
    for (const auto& [lot, a] : imposterAlphas_) {
        renderer_.setImposterAlpha(lot, 1);
    }
    imposterAlphas_.clear();
}

} // namespace app
