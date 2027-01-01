#include "lot_light.hpp"

#include "content/covering_colors.hpp"
#include "content/lighting_state.hpp"
#include "content/lot.hpp"
#include "content/neighborhood.hpp"
#include "diag/log.hpp"
#include "formats/dbpf.hpp"
#include "formats/lot_description.hpp"
#include "lot_view.hpp"
#include "scene/lit_ground.hpp"
#include "scene/lot_light_maps.hpp"
#include "scene/lot_light_objects.hpp"
#include "scene/lot_parts.hpp"
#include "scene/lot_scene.hpp"
#include "scene/lot_lighting.hpp"
#include "scene/lot_shadow.hpp"
#include "scene/lot_skirt.hpp"
#include "scene/object_lights.hpp"
#include "scene/object_shadow_picture.hpp"
#include "scene/object_sun.hpp"
#include "scene/pool_water.hpp"
#include "scene/sim_shadows.hpp"
#include "sim/clock.hpp"
#include "sim/rooms.hpp"

#include <atomic>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <vector>

namespace app {

namespace {

// The largest lot side (tiles) the per-tile caches below are kept for, as the shadow allows.
constexpr int kMaxCachedSide = 256;

// A scene's light-map images in the order putLotLight lays them out: floors, the floors'
// incidence maps, walls, the walls' incidence map, the lamps' light on the lot skirt.
std::vector<int> lightMapImages(const ts2::scene::LightMaps& maps) {
    std::vector<int> out(maps.floors.begin(), maps.floors.end());
    out.insert(out.end(), maps.floorIncidence.begin(), maps.floorIncidence.end());
    out.push_back(maps.walls);
    out.push_back(maps.wallIncidence);
    out.push_back(maps.skirtLamps);
    return out;
}

} // namespace

struct LotLightBase {
    std::shared_ptr<const ts2::content::Lighting> lighting;
    ts2::content::Lot lot;  // all of it: levels count from the ground storey, a pool's storey is -1
    // From the ground storey up, for the lamps, windows and doors (none stand below it).
    ts2::content::Lot fromGround;
    std::filesystem::path package;
    // The lamps, windows and doors in `fromGround`, read at the first gather.
    std::shared_ptr<const ts2::scene::lotlightobjects::Objects> lightObjects;
    std::shared_ptr<const ts2::sim::RoomMap> rooms;
    std::function<std::int16_t(int level, float x, float y)> roomAt;
    std::set<std::uint32_t> clearWalls;  // wall styles that let light through (see makeBase)
    std::set<std::uint32_t> halfWalls;   // the lot's wall coverings that are half walls
    // The lot's description in its neighborhood, for each room's saved light percent.
    ts2::nhood::LotDescription description;
    std::shared_ptr<ts2::content::CoveringColors> colors;
    ts2::scene::lotshadow::Inputs shadowIn;  // reads `lot`
    // Whether each ground tile is bare terrain, and the ground's normals: asked for every texel, so
    // worked out once.
    std::vector<std::uint8_t> bareTiles;
    // With bounce light on: the ground's colour, overall and per tile (rows of groundWidth), each
    // floor covering's by name and each wall covering's by its material.
    std::optional<std::array<float, 3>> groundColor;
    std::vector<std::array<float, 3>> groundColors;
    int groundWidth = 0;
    std::map<std::string, std::array<float, 3>> floorTextureColors;
    std::map<std::string, std::array<float, 3>> wallTextureColors;
    ts2::scene::lotlightmaps::GroundNormals groundNormals;
    bool played = false;  // the played lot, not an imposter or a neighbor
    std::shared_ptr<const std::vector<std::array<float, 3>>> ceilings;  // see lotshadow::ceilings
    // The lot scene's light maps before any light was put in them (fill keeps what it does not reach).
    ts2::scene::Scene maps;
    // With the neighborhood's sun on: from the neighborhood's directions to the lot's, and where the
    // lot stands.
    std::optional<ts2::scene::Transform> fromNeighborhood;
    LotStanding standing;
    ts2::content::PagodaTuning pagodas;
};

struct LotLight {
    std::shared_ptr<LotLightBase> base;
    std::string state;
    ts2::scene::lotlighting::Settings settings;
    ts2::scene::lotlightobjects::Found found;
    ts2::scene::ObjectLighting outdoor;
    std::vector<ts2::scene::Image> sky;  // the skybox's six faces, none when the scene shows it already
    std::string skyName;
    std::array<float, 3> environment{1, 1, 1};
    float zone = 1, rangeCutoff = 0.275f;
    // Worked out:
    ts2::scene::lotlighting::Result light;
    std::shared_ptr<const ts2::scene::lotshadow::Grid> shadow;
    ts2::scene::lotshadow::Grid shadowAround;  // the same past the lot's edge, for the lot skirt
    ts2::scene::Scene maps;  // the base's light maps with this light in them
    std::shared_ptr<const ts2::scene::LitGround> litGround;  // with bounce light on
    bool done = false;
    bool sunApart = false;  // the light maps keep the sun apart
    bool bandWanted = false;  // the shadow around the lot is wanted even without a skirt lamp map
};

namespace {

// Read beside the game's thread, where light is worked out.
std::atomic<bool> gSunShadow{true}, gPortals{true}, gNeighborhoodSun{false}, gLampsOn{false}, gSunApart{false}, gLampShadows{false};

ts2::content::Lighting::State turnedLights(ts2::content::Lighting::State state, const ts2::scene::Transform& turn) {
    for (auto& [name, light] : state.lights) {
        turn.apply(light.direction.data(), false);
    }
    return state;
}

// The state's projected shadows, their sun line turned by `place`.
ts2::scene::Scene::ShadowLook shadowLook(const LotLight& light, const ts2::scene::Transform& place) {
    ts2::scene::Scene::ShadowLook look;
    look.toSun = light.settings.day.sunDirection;
    place.apply(look.toSun.data(), false);
    look.shade = ts2::scene::simshadows::shade(light.settings.day, light.settings.projectiveShadowStrength);
    if (light.sunApart) {
        look.sunLight = ts2::scene::lotlightmaps::sunLight(light.settings.outdoor);
        look.ceilings = light.base->ceilings;
        look.place = place;
    }
    if (gLampShadows.load() && light.base->played) {
        const auto& s = light.settings;
        auto lamps = ts2::scene::objectlights::shadowLamps(light.found.lampLights, light.rangeCutoff, s.floorThreshold,
                                                           s.insideFloorAmbient * *std::ranges::max_element(s.insideColor),
                                                           s.dimOutside ? s.outsideFloorAmbient * *std::ranges::max_element(s.outsideColor) : 0.0f);
        for (auto& lamp : lamps) {
            place.apply(lamp.position.data(), true);
            place.apply(lamp.direction.data(), false);
        }
        look.lamps = std::make_shared<const std::vector<ts2::scene::ShadowLamp>>(std::move(lamps));
    }
    return look;
}

// How much sun reaches the ground on the lot and `margin` tiles around it, each texel the average of
// the shadow samples it covers.
LotShadowBand shadowBand(const ts2::scene::lotshadow::Grid& around, int margin, float zone) {
    using namespace ts2::scene;
    LotShadowBand band;
    constexpr int kStep = lotshadow::kSamplesPerTile / LotShadowBand::kTexels;
    const std::size_t samples = static_cast<std::size_t>(std::max(around.width, 0)) * static_cast<std::size_t>(std::max(around.height, 0));
    if (around.width < kStep || around.height < kStep || around.shadow.size() != samples || around.ground.size() != samples) {
        return band;
    }
    band.margin = margin;
    band.width = around.width / kStep;
    band.height = around.height / kStep;
    band.sun.reserve(static_cast<std::size_t>(band.width) * static_cast<std::size_t>(band.height));
    for (int y = 0; y < band.height; ++y) {
        for (int x = 0; x < band.width; ++x) {
            float sum = 0;
            for (int j = 0; j < kStep; ++j) {
                for (int i = 0; i < kStep; ++i) {
                    const std::size_t s = static_cast<std::size_t>(y * kStep + j) * static_cast<std::size_t>(around.width) + static_cast<std::size_t>(x * kStep + i);
                    sum += lotshadow::sunVisible(around.shadow[s] - around.ground[s], zone);
                }
            }
            band.sun.push_back(static_cast<std::uint8_t>(std::clamp(std::lround(255.0f * sum / (kStep * kStep)), 0L, 255L)));
        }
    }
    return band;
}

// Each lot object's shadow, now that the room it stands in is known.
void resolveObjectShadows(ts2::scene::Scene& scene, int groundLevel) {
    using namespace ts2::scene;
    for (auto& instance : scene.instances) {
        if (instance.object == 0) {
            continue;
        }
        const int storey = objectlights::lightStorey(scene.floorHeight, instance.transform, instance.level - groundLevel);
        const bool outdoors = scene.roomAt && scene.roomAt(storey, instance.transform.m[3], instance.transform.m[7]) == 0;
        instance.shadow = objectshadow::resolved(objectshadow::requested(instance.shadowFacts), outdoors, instance.shadowFacts);
    }
}

// Works the light out and fills the light maps of `target` (the lot scene, or a copy of its maps).
void workOut(LotLight& l, ts2::scene::Scene& target) {
    using namespace ts2::scene;
    const auto start = std::chrono::steady_clock::now();
    auto& base = *l.base;
    const auto& lot = base.lot;
    const auto& rooms = *base.rooms;
    lotlighting::Inputs in;
    in.lot = &lot;
    in.lamps = l.found.lamps;
    if (gPortals.load()) {
        in.portals = l.found.portals;
    }
    // Fences and wall styles that don't block light let it through.
    in.blocksLight = [&base](std::uint32_t covering) { return !ts2::walllayer::isFence(covering) && !base.clearWalls.contains(covering); };
    if (!base.halfWalls.empty()) {
        in.halfWall = [&base](std::uint32_t covering) { return base.halfWalls.contains(covering); };
    }
    in.roomAt = base.roomAt;
    in.quarterRoom = [&](int level, int x, int y, int bit) {
        // The room map's quarters run top (-y), right, bottom, left.
        // The lighting's quarters run west, north, east, south.
        const int quarter = bit == 3 ? 0 : bit == 2 ? 1 : bit == 1 ? 2 : 3;
        return static_cast<std::int16_t>(rooms.quarterRoom(level, x, y, quarter));
    };
    in.covering = [&](bool floor, const std::string& name) {
        return base.colors->color(floor ? ts2::content::CoveringKind::Floor : ts2::content::CoveringKind::Wall, name);
    };
    for (const auto& [id, info] : rooms.rooms()) {
        in.roomCount = std::max(in.roomCount, id + 1);
    }
    l.light = lotlighting::compute(in, l.settings);
    if (!l.light.complete) {
        ts2::diag::warning("lot light: a pass stopped at its safety limit");
    }
    // The buildings' sun shadow over the lot.
    const auto& shadowIn = base.shadowIn;
    const auto& sunDir = l.settings.outdoor.lights.empty() ? std::array<float, 3>{0, 0, 1} : l.settings.outdoor.lights.front().direction;
    const bool skirtShadow = gSunShadow.load() && ((target.lightMaps && target.lightMaps->skirtLamps >= 0) || l.bandWanted);
    const int aroundMargin = lotlighting::aroundMargin(shadowIn.width, shadowIn.height);
    // With the neighborhood's sun, nearby lots and this one shadow each other: the shadow is swept
    // over this lot and its surroundings with their heights laid in.
    std::array<float, 3> sunInHood = sunDir;
    base.standing.place.apply(sunInHood.data(), false);
    const auto& casters = base.standing.casters;
    constexpr int kMaxTiles = 256;
    const int wideMargin = std::max(aroundMargin, std::min(LotCasters::kReach, (kMaxTiles - std::max(shadowIn.width, shadowIn.height)) / 2));
    const auto nearby = casters && base.fromNeighborhood && gSunShadow.load() && wideMargin > 0
                          ? casters->nearLot(base.standing.id, sunInHood, base.pagodas)
                          : std::vector<lotshadow::Caster>();
    if (!nearby.empty()) {
        auto wide = lotshadow::heights(lotshadow::around(shadowIn, wideMargin), sunDir);
        lotshadow::addCasters(wide, wideMargin, nearby);
        lotshadow::sweep(wide, sunDir);
        l.shadow = std::make_shared<const lotshadow::Grid>(lotshadow::inner(wide, wideMargin, 0));
        if (skirtShadow) {
            l.shadowAround = lotshadow::inner(wide, wideMargin, aroundMargin);
        }
    } else {
        l.shadow = gSunShadow.load() ? std::make_shared<const lotshadow::Grid>(lotshadow::build(shadowIn, sunDir)) : std::make_shared<const lotshadow::Grid>();
        if (skirtShadow) {
            l.shadowAround = lotshadow::build(lotshadow::around(shadowIn, aroundMargin), sunDir);
        }
    }
    if (casters && base.fromNeighborhood && l.shadow->width > 0) {
        casters->keep(base.standing.id, sunInHood, l.shadow);
    }
    const auto floorGrid = lot.grids.find(ts2::content::kFloorGridInstance);
    const int ground = ts2::content::groundGridLevel(lot);
    auto bareGround = [&](int x, int y) {
        if (floorGrid == lot.grids.end()) return true;
        for (int q = 0; q < 4; ++q) {
            if (floorGrid->second.contains(ground, x, y) && floorGrid->second.i16(ground, x, y, q) != 0) return false;
        }
        return true;
    };
    lotlightmaps::Sunlight sunlight;
    sunlight.shadow = l.shadow.get();
    sunlight.around = &l.shadowAround;
    sunlight.lot = &shadowIn;
    sunlight.zone = l.zone;
    sunlight.terrain = [&](int x, int y) {
        if (base.bareTiles.empty() || x < 0 || y < 0 || x >= shadowIn.width || y >= shadowIn.height) return bareGround(x, y);
        return base.bareTiles[static_cast<std::size_t>(y) * static_cast<std::size_t>(shadowIn.width) + static_cast<std::size_t>(x)] != 0;
    };
    sunlight.terrainNormal = [&base](float x, float y) { return base.groundNormals.at(x, y); };
    l.sunApart = gSunApart.load() && base.played && l.shadow->width > 0;
    sunlight.apart = l.sunApart && !litground::on();
    lotlightmaps::fill(target, l.light, l.settings, l.shadow->width > 0 ? &sunlight : nullptr);
    // Bounce light (not in the original game): the light the ground and floors send back up.
    if (litground::on()) {
        const auto bounceStart = std::chrono::steady_clock::now();
        litground::Inputs b;
        // The shader sends half of the light that isn't the sun's, so ground in full sun, about half of it
        // the sun's, would send three quarters of its light. This gives it all back.
        b.strength = 1.3f;
        b.corner = [&shadowIn](int level, int x, int y) { return shadowIn.corner(x, y, level); };
        b.groundGridLevel = ground;
        b.roomSaturation = l.settings.samples.saturation;
        b.wallColor = [&base](const std::string& material) {
            const auto color = base.wallTextureColors.find(material);
            return std::optional<litground::Color>(color != base.wallTextureColors.end() ? color->second : litground::Color{0.5f, 0.5f, 0.5f});
        };
        b.outdoors = [&](int level, int x, int y, int quarter) { return in.quarterRoom(level, x, y, quarter) == 0; };
        b.room = [&](int level, int x, int y, int quarter) { return static_cast<int>(in.quarterRoom(level, x, y, quarter)); };
        // Full sun on flat ground: the outdoor light with the sun less the same without it.
        const auto withSun = lightmaptexels::outdoorAdd(l.settings.outdoor, {0, 0, 1}, 1);
        const auto without = lightmaptexels::outdoorAdd(l.settings.outdoor, {0, 0, 1}, 0);
        b.sunOnFlat = {(withSun.r - without.r) * 2 / 255.0f, (withSun.g - without.g) * 2 / 255.0f, (withSun.b - without.b) * 2 / 255.0f};
        b.floorColor = [&](int level, int x, int y, int quarter) -> std::optional<litground::Color> {
            // Bare ground outdoors on the ground storey takes the terrain's colour.
            const auto groundAt = [&]() -> std::optional<litground::Color> {
                if (level != 0 || !base.groundColor || in.quarterRoom(level, x, y, quarter) != 0) return std::nullopt;
                if (base.groundWidth > 0 && x >= 0 && y >= 0 && x < base.groundWidth &&
                    static_cast<std::size_t>(y) * static_cast<std::size_t>(base.groundWidth) + static_cast<std::size_t>(x) < base.groundColors.size()) {
                    return base.groundColors[static_cast<std::size_t>(y) * static_cast<std::size_t>(base.groundWidth) + static_cast<std::size_t>(x)];
                }
                return base.groundColor;
            };
            if (floorGrid == lot.grids.end() || !floorGrid->second.contains(level + ground, x, y)) return groundAt();
            const auto pattern = static_cast<std::uint16_t>(floorGrid->second.i16(level + ground, x, y, static_cast<std::size_t>(quarter)));
            const auto name = lot.floorPatterns.find(pattern);
            if (pattern == 0 || name == lot.floorPatterns.end()) return groundAt();
            if (const auto texture = base.floorTextureColors.find(name->second.name); texture != base.floorTextureColors.end()) return texture->second;
            return in.covering(true, name->second.name).value_or(litground::Color{0.5f, 0.5f, 0.5f});
        };
        l.litGround = std::make_shared<const LitGround>(litground::build(target, b));
        ts2::diag::info(std::format("lot light: bounce light in {:.1f} ms",
                                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - bounceStart).count()));
        // Bounce light is worked out from the light with its shadows in it.
        if (l.sunApart) {
            sunlight.apart = true;
            lotlightmaps::fill(target, l.light, l.settings, &sunlight);
        }
    }
    l.done = true;
    ts2::diag::info(std::format("lot light ({}): {} lamps, {} windows and doors, {} rooms in {:.1f} ms", l.state, l.found.lamps.size(),
                                l.found.portals.size(), l.light.rooms.size(),
                                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count()));
}

// What lighting the lot again needs, with the scene's light maps as they are before any light. For
// a lot changed while played, `was` is what it needed before: its description and colours are kept,
// and so are its light maps before any light wherever they keep their size.
std::shared_ptr<LotLightBase> makeBase(ts2::scene::Assets& assets, const ts2::scene::Scene& scene, const ts2::content::Lot& saved,
                                       const std::filesystem::path& lotPackage, const LotLightBase* was = nullptr) {
    using namespace ts2::scene;
    auto base = std::make_shared<LotLightBase>();
    base->lighting = assets.lightingFor(saved.lightingFile);
    base->lot = saved;
    base->fromGround = ts2::content::fromGroundStorey(saved);
    const auto& lot = base->lot;
    const auto layer = lot.layerGraphs.find(ts2::content::kLayerGraphInstances[0]);
    if (!scene.lightMaps || layer == lot.layerGraphs.end() || !lot.roomGraph) {
        return nullptr;
    }
    base->package = lotPackage;
    if (was) {
        base->description = was->description;
    } else if (const auto number = ts2::content::lotNumber(lotPackage)) {
        try {
            ts2::dbpf::Package hood{ts2::content::neighborhoodPackage(ts2::content::neighborhoodOfLot(lotPackage))};
            for (const auto& e : hood.entries()) {
                if (e.key.type == ts2::nhood::kLotDescriptionType && e.key.instance == static_cast<std::uint32_t>(*number)) {
                    base->description = ts2::nhood::parseLotDescription(hood.read(e));
                    break;
                }
            }
        } catch (const std::exception& ex) {
            ts2::diag::warning(std::format("lot light: the lot's description can't be read, every room is lit fully: {}", ex.what()));
        }
    }
    // Styles walls.txt marks blocksLight false, but the pool's edge (type 0x1D) blocks light anyway,
    // as the game's own wall test has it.
    constexpr std::uint32_t kPoolEdge = 0x1D;
    for (const auto& [id, style] : assets.buildScripts().wallStyles) {
        if (!style.blocksLight && id != kPoolEdge) {
            base->clearWalls.insert(id);
        }
    }
    for (const auto& c : base->lot.wallCoverings) {
        if (const auto* fence = assets.fence(c.type); fence != nullptr && fence->halfWall) {
            base->halfWalls.insert(c.type);
        }
    }
    base->rooms = std::make_shared<const ts2::sim::RoomMap>(layer->second);
    base->roomAt = [rooms = base->rooms](int level, float x, float y) {
        const auto r = rooms->roomAt(level, x, y);
        return static_cast<std::int16_t>(r < 0 ? 0 : r);
    };
    // The user folder's build-mode thumbnails give the coverings' colours (Neighborhoods/<hood>/Lots/<lot>).
    // They are read again when pictures were added since, as the catalog adds those it draws.
    const auto userFolder = lotPackage.parent_path().parent_path().parent_path().parent_path();
    base->colors = was && !was->colors->changedOnDisk()
                       ? was->colors
                       : std::make_shared<ts2::content::CoveringColors>(userFolder / "Thumbnails" / "BuildModeThumbnails.package");
    // For bounce light: a texture's average colour, from one of its smallest levels.
    auto averageOf = [&](const std::string& name) -> std::optional<std::array<float, 3>> {
        auto size = assets.textureSize(name);
        if (!size) return std::nullopt;
        auto [w, h] = *size;
        while (w > 8 && h > 8) {
            w /= 2;
            h /= 2;
        }
        const auto image = assets.texture(name, w, h);
        if (!image || image->rgba.empty()) return std::nullopt;
        std::array<double, 3> sum{0, 0, 0};
        for (std::size_t i = 0; i + 3 < image->rgba.size(); i += 4) {
            for (int k = 0; k < 3; ++k) sum[k] += image->rgba[i + static_cast<std::size_t>(k)] / 255.0;
        }
        const double count = static_cast<double>(image->rgba.size() / 4);
        return std::array<float, 3>{static_cast<float>(sum[0] / count), static_cast<float>(sum[1] / count), static_cast<float>(sum[2] / count)};
    };
    // A material's colour for bounce light: its texture's average times its diffuse.
    auto materialColor = [&](const std::string& material) -> std::optional<std::array<float, 3>> {
        constexpr std::uint32_t kTxmt = 0x49596978;  // material definitions
        const auto data = assets.byName(kTxmt, material + "_txmt");
        if (!data) return std::nullopt;
        try {
            const auto m = ts2::scenegraph::parseMaterial(*data);
            const auto texture = m.properties.find("stdMatBaseTextureName");
            if (texture == m.properties.end()) return std::nullopt;
            auto color = averageOf(texture->second);
            if (!color) return std::nullopt;
            if (const auto diffuse = m.properties.find("stdMatDiffCoef"); diffuse != m.properties.end()) {
                float d[3] = {1, 1, 1};
                const char* at = diffuse->second.c_str();
                int read = 0;
                for (; read < 3; ++read) {
                    char* end = nullptr;
                    d[read] = std::strtof(at, &end);
                    if (end == at) break;
                    at = *end == ',' ? end + 1 : end;
                }
                if (read == 3) {
                    for (int k = 0; k < 3; ++k) (*color)[k] *= std::clamp(d[k], 0.0f, 1.0f);
                }
            }
            return color;
        } catch (const std::exception&) {
            return std::nullopt;  // a material that can't be read gives no colour
        }
    };
    // Each covering's colour for bounce light, as the thumbnail colours are grey wherever the user
    // folder has none cached. Floors where it isn't known take the thumbnail's.
    if (was) {
        base->floorTextureColors = was->floorTextureColors;
        base->wallTextureColors = was->wallTextureColors;
    } else if (litground::on()) {
        for (const auto& [id, pattern] : lot.floorPatterns) {
            if (pattern.name.empty() || base->floorTextureColors.contains(pattern.name)) continue;
            if (const auto color = materialColor(assets.patternMaterial(pattern.name, false))) base->floorTextureColors[pattern.name] = *color;
        }
        for (const auto* patterns : {&lot.wallPatterns, &lot.stageWallPatterns}) {
            for (const auto& [id, pattern] : *patterns) {
                const auto material = pattern.name.empty() ? std::string() : assets.patternMaterial(pattern.name, true);
                if (material.empty() || base->wallTextureColors.contains(material)) continue;
                if (const auto color = materialColor(material)) base->wallTextureColors[material] = *color;
            }
        }
    }
    // The ground's colour per tile for bounce light: the terrain canvas's average colour with each
    // paint's laid over it by the paint's strength over the tile.
    if (was) {
        base->groundColor = was->groundColor;
        base->groundColors = was->groundColors;
        base->groundWidth = was->groundWidth;
    } else if (litground::on() && lot.terrainTextures && !lot.terrainTextures->canvas.empty()) {
        base->groundColor = averageOf(lot.terrainTextures->canvas);
        const auto floors = lot.grids.find(ts2::content::kFloorGridInstance);
        if (base->groundColor && floors != lot.grids.end()) {
            const int width = static_cast<int>(floors->second.width), height = static_cast<int>(floors->second.height);
            base->groundWidth = width;
            base->groundColors.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), *base->groundColor);
            for (std::size_t n = 0; n < lot.terrainTextures->paints.size(); ++n) {
                const auto map = lot.flatGrids.find(ts2::content::kFirstPaintMapInstance + static_cast<std::uint32_t>(n));
                const auto color = averageOf(lot.terrainTextures->paints[n]);
                if (map == lot.flatGrids.end() || !color) continue;
                const auto& strength = map->second;
                for (int y = 0; y < height; ++y) {
                    for (int x = 0; x < width; ++x) {
                        // The strength map has 4 points a tile each way, its edges shared.
                        int sum = 0;
                        for (int j = 0; j <= 4; ++j) {
                            for (int i = 0; i <= 4; ++i) sum += strength.byte(x * 4 + i, y * 4 + j);
                        }
                        const float a = static_cast<float>(sum) / (25 * 255.0f);
                        auto& c = base->groundColors[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)];
                        for (int k = 0; k < 3; ++k) c[k] += ((*color)[k] - c[k]) * a;
                    }
                }
            }
        }
    }
    // Each fence's height once: a lot asks for it on every segment.
    std::map<std::uint32_t, std::optional<float>> fenceHeights;
    base->shadowIn = lotshadow::fromLot(lot, [&](std::uint32_t covering) {
        const auto [it, added] = fenceHeights.try_emplace(covering);
        if (added) {
            if (const auto* fence = assets.fence(covering)) {
                it->second = fence->noShadow && !fence->halfWall ? 0.0f : lotshadow::fenceTop(scene, fence->post, fence->rail);
            }
        }
        return it->second;
    }, assets.pagodaTuning(), [&base](std::uint32_t covering) { return base->halfWalls.contains(covering); });
    // A ground drawn other than saved (smooth lot skirts) casts and takes the sun's shadow where it
    // is drawn.
    if (!scene.drawnGround.heights.empty()) {
        base->shadowIn.drawnGround = [drawn = std::make_shared<const ts2::scene::Scene::DrawnGround>(scene.drawnGround)](float x, float y) {
            return lotlightmaps::drawnHeight(*drawn, x, y);
        };
    }
    const auto& shadowIn = base->shadowIn;
    base->ceilings = std::make_shared<const std::vector<std::array<float, 3>>>(lotshadow::ceilings(shadowIn, base->roomAt, [&lot](int x, int y) {
        const float mx = static_cast<float>(x) + 0.5f, my = static_cast<float>(y) + 0.5f;
        return std::any_of(lot.roofs.begin(), lot.roofs.end(), [&](const ts2::roofs::Roof& roof) {
            return roof.type == kGreenhouseRoof && mx > std::min(roof.x0, roof.x1) && mx < std::max(roof.x0, roof.x1) &&
                   my > std::min(roof.y0, roof.y1) && my < std::max(roof.y0, roof.y1);
        });
    }));
    const bool small = shadowIn.width > 0 && shadowIn.height > 0 && shadowIn.width <= kMaxCachedSide && shadowIn.height <= kMaxCachedSide;
    const auto floorGrid = lot.grids.find(ts2::content::kFloorGridInstance);
    const int ground = ts2::content::groundGridLevel(lot);
    if (small) {
        base->bareTiles.reserve(static_cast<std::size_t>(shadowIn.width) * static_cast<std::size_t>(shadowIn.height));
        for (int y = 0; y < shadowIn.height; ++y) {
            for (int x = 0; x < shadowIn.width; ++x) {
                bool bare = true;
                for (int q = 0; q < 4 && bare && floorGrid != lot.grids.end(); ++q) {
                    bare = !(floorGrid->second.contains(ground, x, y) && floorGrid->second.i16(ground, x, y, q) != 0);
                }
                base->bareTiles.push_back(bare ? 1 : 0);
            }
        }
    }
    base->groundNormals = lotlightmaps::groundNormals(shadowIn);
    // A ground drawn other than saved (smooth lot skirts) is shaded by the slope it is drawn with.
    if (auto drawn = lotlightmaps::groundNormals(scene.drawnGround); drawn.width == shadowIn.width && drawn.height == shadowIn.height) {
        base->groundNormals = std::move(drawn);
    }
    // The light maps alone, numbered from 0 in the order lightMapImages gives.
    LightMaps maps = *scene.lightMaps;
    int next = 0;
    auto take = [&](int& index) {
        if (index < 0 || static_cast<std::size_t>(index) >= scene.images.size()) {
            index = -1;
            return;
        }
        const auto& now = scene.images[static_cast<std::size_t>(index)];
        const auto before = static_cast<std::size_t>(next);
        if (was && before < was->maps.images.size() && was->maps.images[before].width == now.width && was->maps.images[before].height == now.height) {
            base->maps.images.push_back(was->maps.images[before]);
        } else {
            base->maps.images.push_back(now);
        }
        index = next++;
    };
    for (auto& f : maps.floors) take(f);
    for (auto& f : maps.floorIncidence) take(f);
    take(maps.walls);
    take(maps.wallIncidence);
    take(maps.skirtLamps);
    base->maps.lightMaps = std::move(maps);
    base->maps.lotWalls = scene.lotWalls;  // where bounce light finds the walls
    return base;
}

} // namespace

std::string savedLightingState(const ts2::content::Lighting& lighting, const ts2::content::Lot& saved) {
    // A lot saved without a clock starts at 8 am, as the game's simulator does.
    const int hour = saved.globals.empty() ? 8 : saved.globals[ts2::sim::global::kHour];
    ts2::content::LightingConditions conditions;
    conditions.portalLighting = portalLighting();
    return ts2::content::lotLightingState(lighting, static_cast<int>(ts2::sim::timeOfDay(hour)), conditions);
}

bool portalLighting() { return gPortals; }

std::string lotLightOptionsText() { return std::format("{} {} {}", gSunShadow.load(), gPortals.load(), gLampsOn.load()); }

void setLotLightOptions(const LotLightOptions& options) {
    gSunShadow = options.sunShadow;
    gPortals = options.portals;
    gSunApart = options.sunApart;
    gLampShadows = options.lampShadows;
}

void setNeighborhoodSun(bool on) { gNeighborhoodSun = on; }

bool neighborhoodSun() { return gNeighborhoodSun; }

void setLampsOnWithoutPlay(bool on) { gLampsOn = on; }

std::function<std::vector<std::string>(std::uint32_t object)> wornMaterials(const ts2::scene::Scene& scene) {
    return [&scene](std::uint32_t object) {
        std::vector<std::string> names;
        for (const auto& instance : scene.instances) {
            if (instance.object != object || instance.mesh < 0 || static_cast<std::size_t>(instance.mesh) >= scene.meshes.size()) {
                continue;
            }
            for (const auto& primitive : scene.meshes[static_cast<std::size_t>(instance.mesh)].primitives) {
                if (primitive.material >= 0 && static_cast<std::size_t>(primitive.material) < scene.materials.size()) {
                    names.push_back(scene.materials[static_cast<std::size_t>(primitive.material)].name);
                }
            }
        }
        return names;
    };
}

std::shared_ptr<LotLight> gatherLotLight(ts2::scene::Assets& assets, std::shared_ptr<LotLightBase> base, const std::string& stateName,
                                         const std::function<float(std::uint32_t object, std::uint32_t guid)>& strength,
                                         const std::function<std::int16_t(std::int16_t room)>& roomPercent, const std::string& shownSky,
                                         const std::function<std::vector<std::string>(std::uint32_t object)>& lampMaterials,
                                         const std::vector<ts2::scene::lotlightobjects::LiveObject>* live) {
    using namespace ts2::scene;
    if (!base) {
        return nullptr;
    }
    const auto& lighting = *base->lighting;
    auto out = std::make_shared<LotLight>();
    const auto* state = ts2::content::findState(lighting, stateName, &out->state);
    if (state == nullptr) {
        return nullptr;
    }
    std::optional<ts2::content::Lighting::State> turned;
    if (base->fromNeighborhood) {
        state = &turned.emplace(turnedLights(*state, *base->fromNeighborhood));
    }
    out->settings = lotlighting::settingsFor(lighting, *state);
    lotlightobjects::Queries queries;
    queries.lighting = &lighting;
    queries.roomAt = base->roomAt;
    queries.beams = objectlights::lightsByType() && stateName != kCreateSimLighting;
    queries.materials = lampMaterials;
    queries.live = live;
    queries.strength = strength ? strength : [](std::uint32_t, std::uint32_t) { return gLampsOn ? 1.0f : 0.0f; };
    queries.roomLit = [description = &base->description, roomPercent](std::int16_t room) {
        return (roomPercent ? roomPercent(room) : description->roomLightPercent(room)) >= 100;
    };
    if (!base->lightObjects) {
        base->lightObjects = lotlightobjects::read(assets, base->fromGround, base->package);
    }
    out->found = lotlightobjects::gather(assets, base->fromGround, *base->lightObjects, *state, queries);
    out->outdoor = outdoorLighting(*state);
    out->outdoor.textureLight = state->environment;
    out->outdoor.moonlitWater = ts2::content::realisticNights() && ts2::content::stateTime(out->state) == ts2::content::StateTime::Night ? 1.0f : 0.0f;
    out->environment = state->environment;
    const auto sky = ts2::content::lotSkybox(ts2::content::stateTime(out->state));
    out->skyName = sky + (assets.realisticSky() ? " (realistic)" : "");
    if (out->skyName != shownSky) {
        out->sky = assets.textureFaces(sky);
    }
    out->zone = lighting.number("hmSunLightTransitionZone", 1);
    out->rangeCutoff = lighting.number("lightRangeCutoff", 0.275f);
    out->base = std::move(base);
    return out;
}

void workOutLotLight(LotLight& light) {
    light.maps = light.base->maps;
    workOut(light, light.maps);
}

namespace {

// Adds the light the lot's objects send, as they are lit now, to the scene's lit ground.
void withObjectBounce(ts2::scene::Scene& scene, const ts2::scene::Transform& toLot) {
    if (!scene.litGround) {
        return;
    }
    const auto start = std::chrono::steady_clock::now();
    auto lit = std::make_shared<ts2::scene::LitGround>(*scene.litGround);
    ts2::scene::litground::addObjects(*lit, scene, toLot);
    scene.litGround = std::move(lit);
    ts2::diag::info(std::format("lot light: objects' bounce light in {:.1f} ms",
                                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count()));
}

} // namespace

std::shared_ptr<LotLightBase> lightLot(ts2::scene::Assets& assets, ts2::scene::Scene& scene, const ts2::content::Lot& saved,
                                       const std::filesystem::path& lotPackage, const std::string& state, bool skirt,
                                       const LotStanding* standing, LotShadowBand* band) {
    using namespace ts2::scene;
    if (skirt) {
        lotlightmaps::addSkirtLamps(scene);
    }
    auto base = makeBase(assets, scene, saved, lotPackage);
    if (base) {
        base->played = skirt && state != kCreateSimLighting;
    }
    if (base && standing != nullptr && neighborhoodSun()) {
        base->fromNeighborhood = standing->place.rigidInverse();
        base->standing = *standing;
        base->pagodas = assets.pagodaTuning();
    }
    const auto light = gatherLotLight(assets, base, state, {}, {}, {}, wornMaterials(scene));
    if (!light) {
        return nullptr;
    }
    light->bandWanted = band != nullptr;
    workOut(*light, scene);
    if (band != nullptr) {
        *band = shadowBand(light->shadowAround, lotlighting::aroundMargin(base->shadowIn.width, base->shadowIn.height), light->zone);
    }
    scene.litGround = light->litGround;
    scene.objectLighting = light->outdoor;
    if (!light->sky.empty()) {
        scene.skybox = light->sky;
    }
    objectsun::shade(scene, *light->shadow, light->zone);
    objectlights::light(scene, light->light.rooms, light->outdoor, light->light.portals, light->found.lampLights, light->rangeCutoff, base->roomAt, ts2::content::groundGridLevel(saved), light->light.blockers);
    scene.thingSun = objectsun::thingSun(light->shadow, light->zone);
    scene.thingLights = objectlights::thingLights(light->light.rooms, light->outdoor, light->light.portals, light->found.lampLights, light->rangeCutoff, base->roomAt, light->light.blockers);
    scene.openingLights = objectlights::openingLights(light->light.rooms, light->outdoor, light->light.portals, light->found.lampLights, light->rangeCutoff, base->roomAt, light->light.blockers);
    scene.roomAt = base->roomAt;
    scene.shadowLook = shadowLook(*light, Transform{});
    resolveObjectShadows(scene, ts2::content::groundGridLevel(saved));
    scene.objectShadows = std::make_shared<const ts2::scene::objectshadow::Layout>(ts2::scene::objectshadow::layout(scene, scene.shadowLook->toSun));
    withObjectBounce(scene, Transform{});
    return base;
}

std::shared_ptr<LotLightBase> lotLightChanged(ts2::scene::Assets& assets, const LotLightBase& was, const ts2::scene::Scene& scene,
                                              const ts2::content::Lot& lot) {
    auto base = makeBase(assets, scene, lot, was.package, &was);
    if (base) {
        base->played = was.played;
        base->fromNeighborhood = was.fromNeighborhood;
        base->standing = was.standing;
        base->pagodas = was.pagodas;
        if (was.standing.casters) {
            was.standing.casters->noteChanged(was.standing.id);
        }
    }
    return base;
}

PutLight putLotLight(ts2::scene::Scene& scene, const LotLight& light, const ts2::scene::Transform& place, std::map<int, ts2::scene::Image>* replaced) {
    using namespace ts2::scene;
    PutLight out;
    if (!light.done || !scene.lightMaps || !light.maps.lightMaps) {
        return out;
    }
    const auto to = lightMapImages(*scene.lightMaps);
    const auto from = lightMapImages(*light.maps.lightMaps);
    for (std::size_t i = 0; i < to.size() && i < from.size(); ++i) {
        const int t = to[i], f = from[i];
        if (t < 0 || f < 0 || static_cast<std::size_t>(t) >= scene.images.size() || static_cast<std::size_t>(f) >= light.maps.images.size()) {
            continue;
        }
        auto& image = scene.images[static_cast<std::size_t>(t)];
        const auto& fresh = light.maps.images[static_cast<std::size_t>(f)];
        if (image.width == fresh.width && image.height == fresh.height) {
            if (replaced) {
                if (image.rgba == fresh.rgba) {
                    continue;
                }
                replaced->insert_or_assign(t, std::move(image));
            }
            image = fresh;
            out.images.push_back(t);
        }
    }
    if (!light.sky.empty()) {
        scene.skybox = light.sky;
        out.sky = true;
    }
    scene.thingSun = objectsun::thingSun(light.shadow, light.zone);
    scene.shadowLook = shadowLook(light, place);
    // The lit ground, turned by `place` as the objects' pictures are. It keeps the objects' grid it
    // had until a new one is filled for them as they are lit now.
    if (light.litGround) {
        auto lit = std::make_shared<LitGround>(*light.litGround);
        const auto toLot = place.rigidInverse();
        std::copy(toLot.m.begin(), toLot.m.begin() + 12, lit->toLot.begin());
        if (scene.litGround) {
            lit->grid = scene.litGround->grid;
        }
        scene.litGround = std::move(lit);
    } else {
        scene.litGround.reset();
    }
    // The objects' pictures follow the sun (only where the lot's own lighting made them).
    if (scene.objectShadows) {
        scene.objectShadows = std::make_shared<const objectshadow::Layout>(objectshadow::layout(scene, light.settings.day.sunDirection, place));
    }
    scene.thingLights = [lights = objectlights::thingLights(light.light.rooms, light.outdoor, light.light.portals, light.found.lampLights, light.rangeCutoff, light.base->roomAt, light.light.blockers),
                         place](const Mesh& mesh, const Transform& inLot, int storey, LightGroup group, const objectlights::SceneLamps* more) {
        auto sets = lights(mesh, inLot, storey, group, more);
        for (auto& set : sets) {
            placeLights(set, place);
        }
        return sets;
    };
    scene.openingLights = [lights = objectlights::openingLights(light.light.rooms, light.outdoor, light.light.portals, light.found.lampLights, light.rangeCutoff, light.base->roomAt, light.light.blockers),
                           place](const Scene& in, const Instance& inLot, int storey) {
        auto sets = lights(in, inLot, storey);
        for (auto& set : sets) {
            if (set) {
                placeLights(*set, place);
            }
        }
        return sets;
    };
    constexpr std::size_t kMaxLightSets = 4096;
    auto setOf = [&](ObjectLighting set) {
        placeLights(set, place);
        const auto same = std::find(scene.lightSets.begin(), scene.lightSets.end(), set);
        if (same != scene.lightSets.end()) {
            return std::optional<int>(static_cast<int>(same - scene.lightSets.begin()));
        }
        if (scene.lightSets.size() >= kMaxLightSets) {
            return std::optional<int>();
        }
        scene.lightSets.push_back(std::move(set));
        return std::optional<int>(static_cast<int>(scene.lightSets.size() - 1));
    };
    std::vector<std::uint8_t> scripted(scene.instances.size(), 0);
    for (const auto& placed : scene.placedObjects) {
        if (placed.instance < scripted.size()) {
            scripted[placed.instance] = 1;
        }
    }
    const auto toLot = place.rigidInverse();
    const auto points = objectlights::pointLights(light.light.portals, light.found.lampLights, light.rangeCutoff, light.light.blockers);
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        auto& instance = scene.instances[i];
        // A neighbor's real house keeps the light it was built with (see neighborHouse).
        if ((instance.part != Part::Object && !instance.litOutdoors) || instance.neighborHouse) {
            continue;
        }
        Instance inLot = instance;
        inLot.transform = toLot * instance.transform;
        const int storey = instance.level - scene.groundLevel;
        bool relit = false;
        if (!scripted[i] && scene.thingSun) {
            if (auto sun = scene.thingSun(scene, inLot); sun != instance.sun) {
                instance.sun = std::move(sun);
                relit = true;
            }
        }
        // Things no script places (fences) are lit again here. Sims and scripted things are lit
        // again by the simulation.
        if (!scripted[i] && instance.part == Part::Object && instance.lightGroup == LightGroup::Props) {
            std::vector<int> parts;
            bool full = false;
            for (auto& part : objectlights::propLights(scene, inLot, storey, light.light.rooms, light.outdoor, points, light.base->roomAt)) {
                const auto set = setOf(std::move(part));
                full = full || !set;
                parts.push_back(set.value_or(-1));
            }
            int whole = -1;
            if (!parts.empty() && std::all_of(parts.begin(), parts.end(), [&](int set) { return set == parts[0]; })) {
                whole = parts[0];
                parts.clear();
            }
            if (!full && (whole != instance.lightSet || parts != instance.partLightSets)) {
                instance.lightSet = whole;
                instance.partLightSets = std::move(parts);
                relit = true;
            }
        }
        if (relit) {
            out.instances.push_back(i);
        }
    }
    const bool day = ts2::content::stateTime(light.state) != ts2::content::StateTime::Night;
    for (const std::size_t i : lightLotSkirt(scene, light.state)) {
        out.instances.push_back(i);
    }
    for (const std::size_t i : ts2::scene::poolwater::lightPoolWater(scene, day)) {
        out.instances.push_back(i);
    }
    return out;
}

ts2::scene::ObjectLighting outdoorLotLight(const LotLight& light, const ts2::scene::Transform& place) {
    auto out = light.outdoor;
    placeLights(out, place);
    return out;
}

const ts2::content::Lighting& lotLighting(const LotLightBase& base) { return *base.lighting; }

const std::string& lotLightState(const LotLight& light) { return light.state; }

const std::string& lotLightSky(const LotLight& light) { return light.skyName; }

const std::array<float, 3>& lotLightEnvironment(const LotLight& light) { return light.environment; }

} // namespace app
