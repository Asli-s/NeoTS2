#include "neighborhood.hpp"

#include "content/cameras.hpp"
#include "content/install.hpp"
#include "content/lighting.hpp"
#include "content/lighting_state.hpp"
#include "content/material_scripts.hpp"
#include "content/neighborhood.hpp"
#include "content/nhood_catalog.hpp"
#include "diag/log.hpp"
#include "formats/dbpf.hpp"
#include "formats/fami.hpp"
#include "formats/neighborhood_id.hpp"
#include "formats/nhood_paint_rules.hpp"
#include "formats/propset.hpp"
#include "orbit.hpp"
#include "formats/str.hpp"
#include "paths/languages.hpp"
#include "paths/names.hpp"
#include "scene/car_routes.hpp"
#include "scene/lot_scene.hpp"
#include "scene/lot_skirt.hpp"
#include "scene/neighborhood_decals.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>

namespace app {

namespace {

// The effect the game plays when a neighborhood opens: its sky and weather.
constexpr std::string_view kSkyEffect = "neighborhoodfxdaynight";
constexpr int kMostSkyNesting = 8;
constexpr int kMostSkyParts = 20000;
constexpr std::uint8_t kSkyboxMode = 5;

// Whether the neighborhood was saved at night (its Neighborhood ID). Day when it can't be read.
bool savedAtNight(const std::filesystem::path& hoodPackage) {
    try {
        ts2::dbpf::Package package{hoodPackage};
        for (const auto& e : package.entries()) {
            if (e.key.type == ts2::nhoodid::kType) {
                return ts2::nhoodid::parse(package.read(e)).night != 0;
            }
        }
    } catch (const std::exception& ex) {
        ts2::diag::warnOnce(std::string("neighborhood: its identity can't be read, it shows by day: ") + ex.what());
    }
    return false;
}

std::optional<ts2::nhoodid::NeighborhoodId> neighborhoodIdentity(const std::filesystem::path& hoodPackage) {
    try {
        ts2::dbpf::Package package{hoodPackage};
        for (const auto& e : package.entries()) {
            if (e.key.type == ts2::nhoodid::kType) {
                return ts2::nhoodid::parse(package.read(e));
            }
        }
    } catch (const std::exception& ex) {
        ts2::diag::warnOnce(std::string("neighborhood: its identity can't be read: ") + ex.what());
    }
    return std::nullopt;
}

// A main neighborhood's type when it can't be read.
std::int32_t neighborhoodType(const std::filesystem::path& hoodPackage) {
    const auto identity = neighborhoodIdentity(hoodPackage);
    return identity ? identity->type : 1;
}

} // namespace

std::optional<std::int32_t> neighborhoodId(const std::filesystem::path& hoodPackage) {
    try {
        const auto identity = ts2::content::neighborhoodIdentity(hoodPackage);
        return identity ? std::optional(identity->id) : std::nullopt;
    } catch (const std::exception& ex) {
        ts2::diag::warnOnce(std::string("neighborhood: its identity can't be read: ") + ex.what());
        return std::nullopt;
    }
}

std::set<std::uint32_t> choosersWithoutPlus(const std::filesystem::path& folder) {
    constexpr std::int32_t kUniversity = 2, kDowntown = 3, kSuburb = 4, kAsia = 5, kTropics = 7;
    constexpr std::int32_t kOpenForBusiness = 3;
    std::set<std::uint32_t> out;
    const std::string hood = ts2::paths::utf8Text(folder.filename());
    std::error_code ec;
    for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->path().extension() != ".package" || !ts2::paths::utf8Text(it->path().filename()).starts_with(hood + "_")) {
            continue;
        }
        try {
            ts2::dbpf::Package package{it->path()};
            for (const auto& e : package.entries()) {
                if (e.key.type != ts2::nhoodid::kType) {
                    continue;
                }
                const auto id = ts2::nhoodid::parse(package.read(e));
                if (!id.isSub()) {
                    continue;
                }
                if (id.type == kUniversity) {
                    out.insert(kUniversityChooser);
                } else if (id.type == kDowntown) {
                    out.insert(kDowntownChooser);
                } else if (id.type == kSuburb && id.pack == kOpenForBusiness) {
                    out.insert(kShoppingChooser);
                } else if (id.type >= kAsia && id.type <= kTropics) {
                    out.insert(kVacationChooser);
                }
            }
        } catch (const std::exception& ex) {
            ts2::diag::warnOnce(std::string("neighborhood: a sub-neighborhood's identity can't be read: ") + ex.what());
        }
    }
    return out;
}

namespace {

// The look a lighting state gives the neighborhood, none when the state or its light map image is
// missing. `base` holds the terrain settings that don't depend on the state.
std::optional<NeighborhoodTime> neighborhoodTime(const ts2::content::Lighting& lighting, const std::vector<ts2::content::Product>& products,
                                                 const std::string& name, const ts2::scene::NeighborhoodLight& base) {
    const auto state = lighting.states.find(name);
    if (state == lighting.states.end() || !state->second.lightMap) {
        return std::nullopt;
    }
    NeighborhoodTime time;
    time.terrain = base;
    if (const auto sun = state->second.lights.find("sun"); sun != state->second.lights.end()) {
        const auto& d = sun->second.direction;
        const double len = std::sqrt(double(d[0]) * d[0] + double(d[1]) * d[1] + double(d[2]) * d[2]);
        if (std::isfinite(len) && len > 0) {
            time.terrain.sun = {float(d[0] / len), float(d[1] / len), float(d[2] / len)};
        }
    }
    time.terrain.tint = state->second.lightMapTint;
    auto image = ts2::content::lightingImage(products, *state->second.lightMap);
    if (!image) {
        return std::nullopt;
    }
    if (ts2::content::realisticNights() && ts2::content::stateTime(name) == ts2::content::StateTime::Night) {
        // The terrain and roads take their night colour from this image, so it is changed as the lights are.
        for (std::size_t i = 0; i + 3 < image->rgba.size(); i += 4) {
            const auto c = ts2::content::realisticNightColor({image->rgba[i] / 255.0f, image->rgba[i + 1] / 255.0f, image->rgba[i + 2] / 255.0f});
            for (std::size_t k = 0; k < 3; ++k) {
                image->rgba[i + k] = static_cast<std::uint8_t>(std::lround(std::clamp(c[k], 0.0f, 1.0f) * 255.0f));
            }
        }
    }
    time.terrain.lookup = {image->width, image->height, std::move(image->rgba)};
    time.imposters = state->second.environment;
    // The game lights the neighborhood's objects with the state's "NoPortals" copy where there is
    // one, as outdoor objects on a lot are lit.
    const auto* objects = ts2::content::findState(lighting, name + "NoPortals");
    if (objects == nullptr) {
        objects = ts2::content::findState(lighting, name);
    }
    if (objects != nullptr) {
        time.objects = ts2::scene::outdoorLighting(*objects);
        // Unlit materials, such as the trees', take the named state's environment.
        // That is white by day and a dim blue at night.
        time.objects->textureLight = state->second.environment;
    }
    return time;
}

// The texture of the first skybox screen layer `name` plays in `state`, or empty.
std::string skyboxTexture(const ts2::effects::File& file, std::string_view name, std::uint32_t state, int nesting, int& partsLeft) {
    const ts2::effects::VisualEffect* effect = nesting < kMostSkyNesting ? file.find(std::string(name)) : nullptr;
    if (effect == nullptr) {
        return {};
    }
    for (const auto& c : effect->components) {
        if (--partsLeft < 0) {
            break;
        }
        if ((state & c.stateMask) != c.state) {
            continue;
        }
        if (c.type == 0) {
            if (auto texture = skyboxTexture(file, c.name, state, nesting + 1, partsLeft); !texture.empty()) {
                return texture;
            }
        } else if (c.type == static_cast<std::uint8_t>(ts2::effects::BlockType::Screen) && c.index >= 0 &&
                   static_cast<std::size_t>(c.index) < file.screens.size()) {
            const auto& screen = file.screens[static_cast<std::size_t>(c.index)];
            if (screen.mode == kSkyboxMode && !screen.texture.empty()) {
                return screen.texture;
            }
        }
    }
    return {};
}

// The sky cube's faces the neighborhood's sky effect shows by day or at night, or none.
std::vector<ts2::scene::Image> neighborhoodSky(ts2::scene::SceneBuilder& builder, ts2::content::EffectsFiles& effects, bool night) {
    const ts2::effects::File* file = effects.with(kSkyEffect);
    if (file == nullptr) {
        return {};
    }
    int partsLeft = kMostSkyParts;
    const std::string texture = skyboxTexture(*file, kSkyEffect, neighborhoodEffectState(night), 0, partsLeft);
    return texture.empty() ? std::vector<ts2::scene::Image>{} : builder.assets().textureFaces(texture);
}

} // namespace

std::uint32_t neighborhoodEffectState(bool night, const ts2::weather::Weather& weather) {
    constexpr std::uint32_t kOutside = 0x800;
    return kOutside | (night ? 0u : 0x1u) | ts2::scene::weatherEffectState(weather, true);
}

int lotSkirtMargin(const std::filesystem::path& install) {
    const auto file = ts2::content::newestDataFile(ts2::content::findProducts(install), "Res/Config/globalProps.xml");
    if (!file) {
        return 9;
    }
    std::ifstream in(*file, std::ios::binary);
    const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    const auto props = ts2::propset::parse(bytes);
    const auto it = props.find("lotSkirtSizeIncrease");
    return it == props.end() ? 9 : std::max(1, std::atoi(it->second.c_str()));
}

namespace {

using Families = std::map<std::uint32_t, ts2::fami::Family>;

Families familiesOf(const std::filesystem::path& folder) {
    try {
        ts2::dbpf::Package package{ts2::content::neighborhoodPackage(folder)};
        return ts2::content::loadFamilies(package);
    } catch (const std::exception& ex) {
        ts2::diag::warnOnce(std::string("neighborhood: the families can't be read, no lot shows as lived in: ") + ex.what());
        return {};
    }
}

std::vector<std::uint32_t> livedInLots(const Families& families) {
    std::vector<std::uint32_t> out;
    for (const auto& [id, family] : families) {
        if (id < ts2::fami::kFirstGameFamily && family.lot > 0 && !family.members.empty()) {
            out.push_back(static_cast<std::uint32_t>(family.lot));
        }
    }
    return out;
}

// Each family's current lot by the lot it lives on, the first family for a lot as the game finds
// it. A family away from home (on vacation) is on another lot.
std::map<std::uint32_t, std::uint32_t> currentLotsByHome(const Families& families) {
    std::map<std::uint32_t, std::uint32_t> out;
    std::map<std::uint32_t, std::uint32_t> first;  // the family taken for each lot
    for (const auto& [id, family] : families) {
        if (family.lot < 1) {
            continue;
        }
        const auto lot = static_cast<std::uint32_t>(family.lot);
        const auto taken = first.find(lot);
        if (taken == first.end() || ts2::fami::comesBefore(family, id, families.at(taken->second), taken->second)) {
            first[lot] = id;
            out[lot] = static_cast<std::uint32_t>(family.currentLot);
        }
    }
    return out;
}

} // namespace

std::vector<std::uint32_t> livedInLots(const std::filesystem::path& folder) { return livedInLots(familiesOf(folder)); }

namespace {

constexpr const char* kPlumbob = "fxNeighborhoodPlumbob";
constexpr const char* kDarkPlumbob = "EP3_NhoodPlumbobNoGlow";
constexpr const char* kApartmentIcon = "EP8_NhoodApartment";
constexpr const char* kDarkApartmentIcon = "EP8_NhoodApartmentNoGlow";

void addLotEffect(ts2::scene::SceneBuilder& builder, ts2::content::EffectsFiles& effects, ts2::scene::NeighborhoodPlumbobs& plumbobs,
                  const char* name, const std::vector<std::array<float, 3>>& anchors) {
    if (anchors.empty()) {
        return;
    }
    const auto* file = effects.with(name);
    if (file == nullptr) {
        ts2::diag::warnOnce(std::string("neighborhood: no effects file has ") + name + ", lots show none");
        return;
    }
    if (plumbobs.add(builder, *file, name, anchors) == 0) {
        ts2::diag::warnOnce(std::string("neighborhood: ") + name + " plays nothing that can be shown yet");
    }
}

} // namespace

void addPlumbobs(ts2::scene::SceneBuilder& builder, ts2::content::EffectsFiles& effects, const std::filesystem::path& folder,
                 const ts2::scene::NeighborhoodSceneStats& stats, ts2::scene::NeighborhoodPlumbobs& plumbobs) {
    // Every lot with an imposter gets both of its kind's effects, so that a move-in or a family
    // leaving only changes which one shows (see showPlumbobs).
    std::vector<std::array<float, 3>> houses, buildings;
    for (const auto& lot : stats.lotFootprints) {
        if (lot.hasImposter) {
            (lot.apartments ? buildings : houses).push_back(lot.effectAnchor);
        }
    }
    addLotEffect(builder, effects, plumbobs, kPlumbob, houses);
    addLotEffect(builder, effects, plumbobs, kDarkPlumbob, houses);
    addLotEffect(builder, effects, plumbobs, kApartmentIcon, buildings);
    addLotEffect(builder, effects, plumbobs, kDarkApartmentIcon, buildings);
    showPlumbobs(folder, stats, plumbobs);
}

void addLotPlumbobs(ts2::scene::SceneBuilder& builder, ts2::content::EffectsFiles& effects, const ts2::scene::LotFootprint& lot,
                    ts2::scene::NeighborhoodPlumbobs& plumbobs) {
    if (!lot.hasImposter) {
        return;
    }
    const std::vector<std::array<float, 3>> at{lot.effectAnchor};
    addLotEffect(builder, effects, plumbobs, lot.apartments ? kApartmentIcon : kPlumbob, at);
    addLotEffect(builder, effects, plumbobs, lot.apartments ? kDarkApartmentIcon : kDarkPlumbob, at);
}

void showPlumbobs(const std::filesystem::path& folder, const ts2::scene::NeighborhoodSceneStats& stats, ts2::scene::NeighborhoodPlumbobs& plumbobs) {
    const Families families = familiesOf(folder);
    const auto lived = livedInLots(families);
    const auto currentLots = currentLotsByHome(families);
    std::map<std::array<float, 3>, const char*> shown;
    for (const auto& lot : stats.lotFootprints) {
        if (!lot.hasImposter) {
            continue;
        }
        if (lot.apartments) {
            // An apartment building's icon glows while a family is at home in one of its apartments, and
            // is dark when none are lived in or every family there is away.
            const bool home = std::any_of(lot.apartments->begin(), lot.apartments->end(), [&](std::uint32_t apartment) {
                const auto family = currentLots.find(apartment);
                return family != currentLots.end() && family->second == apartment;
            });
            shown[lot.effectAnchor] = home ? kApartmentIcon : kDarkApartmentIcon;
        } else if (std::find(lived.begin(), lived.end(), lot.id) != lived.end()) {
            // The plumbob is dark while the family is away from home.
            const auto family = currentLots.find(lot.id);
            const bool away = family != currentLots.end() && family->second != lot.id;
            shown[lot.effectAnchor] = away ? kDarkPlumbob : kPlumbob;
        }
    }
    plumbobs.show([&](const std::array<float, 3>& anchor, const std::string& effect) {
        const auto found = shown.find(anchor);
        return found != shown.end() && effect == found->second;
    });
}

namespace {

// The effects of the decorations from the catalog's effects section, as each one's model names them at its
// slots, with their ground decals as the time and weather have them (flower beds and fields lie under snow).
void addDecorationEffects(ts2::scene::SceneBuilder& builder, ts2::content::EffectsFiles& effects, ts2::scene::NeighborhoodSceneStats& stats,
                          bool night, std::optional<std::uint32_t> seed) {
    if (!builder.scene().terrain) {
        return;
    }
    const std::uint32_t state = neighborhoodEffectState(night, stats.weather);
    std::map<std::string, std::vector<ts2::scene::EffectSlot>> slots;
    std::mt19937 random{seed ? *seed : std::random_device{}()};
    for (auto& decoration : stats.effectDecorations) {
        auto known = slots.find(decoration.model);
        if (known == slots.end()) {
            known = slots.emplace(decoration.model, ts2::scene::effectSlots(builder.assets(), decoration.model)).first;
        }
        decoration.slots = known->second;
        for (const auto& slot : decoration.slots) {
            const auto* file = effects.with(slot.effect);
            if (file == nullptr) {
                ts2::diag::warnOnce("neighborhood: no effects file has " + slot.effect);
                continue;
            }
            ts2::scene::addGroundDecals(builder, *builder.scene().terrain, *file, slot.effect, slot.offset, decoration.pose, state, random,
                                        decoration.decals);
            stats.effectModels.reserve(builder, *file, slot.effect);
        }
    }
}

// Whether cars drive on the right, as the game's language sets it. They drive on the left in
// Japanese and Thai.
bool carsOnRight(const std::vector<ts2::content::Product>& products) {
    const std::string language(ts2::paths::languageName(ts2::str::textLanguage()));
    if (language.empty()) {
        return true;
    }
    const auto file = ts2::content::newestDataFile(products, std::filesystem::path("Res/Locale") / language / "Config" / "globalProps.xml");
    if (!file) {
        return true;
    }
    try {
        std::ifstream in(*file, std::ios::binary);
        const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        const auto props = ts2::propset::parse(bytes);
        const auto it = props.find("carsOnRight");
        return it == props.end() || it->second != "false";
    } catch (const std::exception& ex) {
        ts2::diag::warnOnce(std::string("neighborhood: the side cars drive on can't be read: ") + ex.what());
        return true;
    }
}

// The effects that drive cars along the neighborhood's roads, one a route, with instances for every car
// each may show. `ini` is Neighborhood.ini's text.
void addCars(ts2::scene::SceneBuilder& builder, ts2::content::EffectsFiles& effects, const std::filesystem::path& hoodPackage,
             const std::vector<ts2::content::Product>& products, const std::string& ini, ts2::scene::NeighborhoodSceneStats& stats,
             std::optional<std::uint32_t> seed) {
    const auto routes = ts2::scene::carRoutes(stats.roads, seed ? *seed : std::random_device{}());
    if (routes.empty()) {
        return;
    }
    const auto tracks = ts2::scene::parseCarTracks(ini);
    const std::string effect = ts2::scene::carEffect(neighborhoodType(hoodPackage));
    const auto* file = effects.with(effect);
    if (!tracks.complete() || file == nullptr || stats.cornerHeights.empty()) {
        ts2::diag::warnOnce("neighborhood: no cars, their lines, effect or ground are missing");
        return;
    }
    const bool onRight = carsOnRight(products);
    const ts2::scene::CornerHeights ground{stats.cornerHeights, stats.width + 1};
    for (const auto& route : routes) {
        stats.carEffects.push_back({effect, ts2::scene::carPath(route, tracks, onRight, ground)});
        stats.effectModels.reserve(builder, *file, effect);
    }
    ts2::diag::info("neighborhood: " + std::to_string(routes.size()) + " cars on its roads");
}

} // namespace

ts2::scene::NeighborhoodSceneStats buildNeighborhood(ts2::scene::SceneBuilder& builder, const std::filesystem::path& install,
                                                     const std::filesystem::path& hoodPackage, ts2::content::EffectsFiles& effects,
                                                     std::optional<std::uint32_t> variantSeed, NeighborhoodTimes* times,
                                                     const ts2::scene::ImposterFolders& imposters) {
    // The paint rules, from the newest product's NeighborhoodTerrain.ini.
    const auto ini = ts2::content::newestDataFile(ts2::content::findProducts(install), "Sys/NeighborhoodTerrain.ini");
    if (!ini) {
        throw std::runtime_error("NeighborhoodTerrain.ini was not found");
    }
    std::ifstream in(*ini, std::ios::binary);
    const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    // The light map's settings: the "neighbourhood" lighting state and the height map shadow tunables.
    const auto products = ts2::content::findProducts(install);
    const auto lighting = ts2::content::readLighting(products);
    ts2::scene::NeighborhoodLight light;
    light.shadowStrength = lighting.number("hmNHoodShadowStrength", light.shadowStrength);
    light.boxWidening = lighting.number("hmBlobWidthModifier", light.boxWidening);
    light.boxHeightScale = lighting.number("hmBlobHeightModifier", light.boxHeightScale);
    auto day = neighborhoodTime(lighting, products, "neighbourhood", light);
    if (!day || day->terrain.lookup.width == 0) {
        throw std::runtime_error("the neighborhood light map image was not found");
    }
    NeighborhoodTimes looks{std::move(*day), neighborhoodTime(lighting, products, "neighborhoodnight", light), savedAtNight(hoodPackage)};
    if (looks.night && looks.night->objects) {
        looks.night->objects->night = true;
    }
    if (looks.atNight && !looks.night) {
        ts2::diag::warnOnce("neighborhood: the lighting has no usable neighborhoodnight state, it shows by day");
    }
    light = looks.now().terrain;
    // How far lot imposters are lifted above the terrain, from the newest Neighborhood.ini.
    float imposterZOffset = 0;
    std::string neighborhoodIni;
    if (const auto tunables = ts2::content::newestDataFile(products, "Sys/Neighborhood.ini")) {
        std::ifstream file(*tunables);
        for (std::string line; std::getline(file, line);) {
            neighborhoodIni += line + '\n';
            constexpr std::string_view kKey = "ImposterZOffset=";
            if (line.starts_with(kKey)) {
                imposterZOffset = std::stof(line.substr(kKey.size()));
            }
        }
    }
    auto stats = ts2::scene::addNeighborhood(builder, hoodPackage, ts2::nhood::parsePaintRules(text), light,
                                            ts2::content::neighborhoodRoadTextures(products), imposterZOffset,
                                            ts2::content::neighborhoodObjectTypes(products), variantSeed, imposters);
    addDecorationEffects(builder, effects, stats, looks.atNight, variantSeed);
    addCars(builder, effects, hoodPackage, products, neighborhoodIni, stats, variantSeed);
    looks.day.sky = neighborhoodSky(builder, effects, false);
    if (looks.night) {
        looks.night->sky = neighborhoodSky(builder, effects, true);
    }
    if (auto& terrain = builder.scene().terrain; terrain && looks.now().sky.size() == 6) {
        terrain->sky = looks.now().sky;
    }
    builder.scene().objectLighting = looks.now().objects;
    // A pool-style sea (not in the original game) takes the water sheet's place. The underwater
    // gradient still darkens what is under it, as the game's does.
    if (auto& terrain = builder.scene().terrain; terrain && builder.poolStyleSea() && ts2::scene::addNeighborhoodSea(builder, *terrain, looks.atNight)) {
        terrain->poolStyleSea = true;
        terrain->seaLight = seaLight(looks);
        // With pool-style ponds too, the lots' ponds are drawn live as the sea is, over their imposters.
        if (builder.poolStylePonds()) {
            ts2::scene::addNeighborhoodPonds(builder, *terrain, stats.lotFootprints, hoodPackage.parent_path(), looks.atNight, !imposters.high.empty());
        }
    }
    if (times != nullptr) {
        *times = std::move(looks);
    }
    return stats;
}

float seaLight(const NeighborhoodTimes& times) {
    const auto day = ts2::scene::flatGroundLight(times.day.terrain);
    const auto now = ts2::scene::flatGroundLight(times.now().terrain);
    auto brightness = [](const std::array<float, 3>& c) { return 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2]; };
    return brightness(day) > 0 ? std::clamp(brightness(now) / brightness(day), 0.0f, 1.0f) : 1.0f;
}

void neighborhoodCamera(Orbit& orbit, const std::filesystem::path& install, const ts2::scene::NeighborhoodSceneStats& stats,
                        const std::filesystem::path& user) {
    orbit.rig = ts2::content::findCamera(install, "Neighborhood", user);
    if (!orbit.rig || orbit.rig->levels.empty()) {
        throw std::runtime_error("the game's Neighborhood camera was not found");
    }
    const auto& levels = orbit.rig->levels;
    orbit.maxDistance = levels.front().distance;
    orbit.minDistance = levels.back().distance;
    if (stats.camera) {
        const auto& saved = *stats.camera;
        orbit.target = {saved.target[0], saved.target[1], saved.target[2]};
        orbit.yaw = orbit.yawGoal = saved.yaw;
        orbit.pitchBlend = orbit.pitchBlendGoal = std::clamp(saved.pitchBlend, 0.0f, 1.0f);
        orbit.zoomTo(saved.distance);
    } else {
        orbit.target = {static_cast<float>(stats.width) * 5, static_cast<float>(stats.height) * 5, stats.seaLevel};
        orbit.zoomTo(levels[static_cast<std::size_t>(std::clamp(orbit.rig->defaultZoom, 0, static_cast<int>(levels.size()) - 1))].distance);
    }
    orbit.useRigEasing();
    orbit.levelKeys = true;
    orbit.goal = orbit.target;
    orbit.distanceGoal = orbit.distance;
    if (const auto margins = orbit.rig->constrain) {
        // Tiles are 10 units, so a 128-tile neighborhood is 1280 across.
        const float width = static_cast<float>(stats.width) * 10, height = static_cast<float>(stats.height) * 10;
        orbit.limitGoal = [=](Vec3& goal) {
            goal[0] = std::clamp(goal[0], (*margins)[0] * width, std::max((*margins)[0] * width, (1 - (*margins)[2]) * width));
            goal[1] = std::clamp(goal[1], (*margins)[1] * height, std::max((*margins)[1] * height, (1 - (*margins)[3]) * height));
        };
        orbit.limitGoal(*orbit.goal);
        orbit.target = *orbit.goal;
    }
    // Tests the point the near clip reaches from the zoom level, looking at the goal with the turn and
    // tilt the camera is heading to.
    auto corners = std::make_shared<const std::vector<float>>(stats.cornerHeights);
    orbit.tooNearGround = [corners, width = stats.width, height = stats.height](const Orbit& o, const Vec3& goal, std::size_t zoom) {
        if (!o.rig || zoom >= o.rig->levels.size()) {
            return false;
        }
        const auto& level = o.rig->levels[zoom];
        const float pitch = ts2::camera::pitchAt(*o.rig, level.distance, o.pitchBlendGoal) * kPi / 180, turn = o.yawGoal + o.yawOffset;
        const float reach = level.distance - level.nearClip;
        return ts2::scene::tooNearHoodGround(*corners, width, height, {goal[0] + reach * std::cos(pitch) * std::cos(turn), goal[1] + reach * std::cos(pitch) * std::sin(turn),
                                                     goal[2] + o.pivotHeight + reach * std::sin(pitch)});
    };
    orbit.zoomTo(std::max(orbit.distance, closestZoom(orbit)));
}

} // namespace app
