#include "lot_daylight.hpp"

#include "content/lighting_state.hpp"
#include "diag/log.hpp"
#include "lot_life.hpp"
#include "scene/object_lights.hpp"
#include "sim/clock.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <exception>
#include <format>
#include <map>

namespace app {

namespace {

constexpr std::size_t kMostLightSets = 4096;

// A lamp's fade as it is switched, in seconds, 0.5 when the light files don't set it. Kept within 0 .. 10 against a broken file.
double lampFadeSeconds(const ts2::content::Lighting& lighting) {
    return std::clamp(static_cast<double>(lighting.number("objectLightTransitionTime", 0.5f)), 0.0, 10.0);
}

// A light map part way along a fade from `from` to `to` (0 .. 1), as drawn, to the nearest step.
ts2::scene::Image between(const ts2::scene::Image& from, const ts2::scene::Image& to, float t) {
    ts2::scene::Image out = to;
    const auto w = static_cast<std::uint32_t>(std::clamp(t, 0.0f, 1.0f) * 256.0f + 0.5f);
    const std::uint8_t* a = from.rgba.data();
    const std::uint8_t* b = to.rgba.data();
    std::uint8_t* o = out.rgba.data();
    for (std::size_t i = 0, n = out.rgba.size(); i < n; ++i) {
        o[i] = static_cast<std::uint8_t>((a[i] * (256 - w) + b[i] * w + 128) >> 8);
    }
    return out;
}

} // namespace

LotDaylight::LotDaylight(std::shared_ptr<LotLightBase> base, std::string state, const std::array<float, 3>& environment,
                         const ts2::scene::Transform& place, bool followsClock)
    : base_(std::move(base)), state_(std::move(state)), place_(place), followsClock_(followsClock), environmentFrom_(environment), environment_(environment) {}

LotDaylight::~LotDaylight() {
    if (working_.valid()) {
        working_.wait();
    }
}

std::vector<ts2::scene::lotlightobjects::LiveObject> LotDaylight::liveObjects(ts2::scene::Assets& assets, const ts2::scene::Scene& scene,
                                                                              LotLife& life) {
    constexpr std::size_t kDirectionField = 1;
    std::vector<ts2::scene::lotlightobjects::LiveObject> out;
    const auto& world = life.simulation().world();
    for (const auto& placed : scene.placedObjects) {
        if (placed.object > 0x7FFF || placed.instance >= scene.instances.size() || placed.model.empty()) {
            continue;
        }
        const auto* object = world.find(static_cast<std::int16_t>(placed.object));
        if (object == nullptr || object->removed || object->isPerson() || object->x == ts2::sim::kOffLot || object->y == ts2::sim::kOffLot) {
            continue;
        }
        auto known = lightModels_.find(placed.model);
        if (known == lightModels_.end()) {
            known = lightModels_.emplace(placed.model, ts2::scene::lotlightobjects::hasLights(assets, placed.model)).first;
        }
        if (!known->second) {
            continue;
        }
        // An instance not placed yet, or hidden, has an empty transform.
        const auto& m = scene.instances[placed.instance].transform.m;
        if (std::all_of(m.begin(), m.begin() + 11, [](float v) { return v == 0.0f; })) {
            continue;
        }
        ts2::scene::lotlightobjects::LiveObject live;
        live.id = placed.object;
        live.guid = object->definition.guid();
        live.kind = object->definition.field(ts2::objd::field::kType);
        live.level = object->level;
        live.facing = object->data[kDirectionField];
        live.x = static_cast<float>(object->y) / 65536.0f;  // the lot's x and y are the position's y and x
        live.y = static_cast<float>(object->x) / 65536.0f;
        (placed.lotFrame.rigidInverse() * scene.instances[placed.instance].transform).apply(live.position.data(), true);
        live.model = placed.model;
        out.push_back(std::move(live));
    }
    return out;
}

void LotDaylight::update(double seconds, std::span<const std::int16_t> globals, ts2::scene::Assets& assets, ts2::scene::Scene& scene,
                         ts2::render::IRenderer& renderer, LotLife& life) {
    if (!base_) {
        return;
    }
    takeObjectBounce(scene);
    if (objectBounceAgain_ && fade_ >= 1) {
        startObjectBounce(scene);
    }
    if (fade_ < 1) {
        fade_ = fadeSeconds_ > 0 ? std::min(1.0, fade_ + seconds / fadeSeconds_) : 1.0;
        scene.objectLighting = fade_ < 1 ? ts2::scene::objectlights::between(from_, to_, static_cast<float>(fade_)) : to_;
        renderer.setObjectLighting(scene.objectLighting);
        renderer.setLightMapFade(static_cast<float>(fade_));
        renderer.setImposterLight(environmentNow());
        if (fade_ >= 1) {
            fadeFrom_.clear();
            endThingFade(scene, renderer, life);
        } else {
            thingFade_->t = static_cast<float>(fade_);
            fadeWhatMoved(scene);
            if (!scene.lightSetFades.empty()) {
                ts2::scene::objectlights::fadeTo(scene, thingFade_->t);
                renderer.replaceLightSets(scene);
            }
        }
    }
    if (working_.valid()) {
        if (working_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
            return;
        }
        try {
            if (auto light = working_.get()) {
                put(*light, scene, renderer, life);
            }
        } catch (const std::exception& ex) {
            ts2::diag::error(std::format("lot light: lighting the lot again failed: {}", ex.what()));
        }
    }
    const auto& world = life.simulation().world();
    // A saved lamp shines only while the object with its id is still of its type. The id of one
    // gone, or never loaded, goes to the next object created, such as a social interaction's.
    // Its scripts set how strongly, where the lighting state listens to them (Create a Sim's doesn't).
    const ts2::content::Lighting& lighting = base_ ? lotLighting(*base_) : assets.lighting();
    const auto scriptsSetLamps = [&lighting](const std::string& name) {
        const auto* state = ts2::content::findState(lighting, name);
        return !state || state->scriptsSetLamps;
    };
    auto strengthOf = [&world, listens = scriptsSetLamps(state_)](std::uint32_t id, std::uint32_t guid) {
        const auto* object = id <= 0x7FFF ? world.find(static_cast<std::int16_t>(id)) : nullptr;
        return object && object->definition.guid() == guid ? (listens ? object->lightStrength : 1.0f) : 0.0f;
    };
    bool liveChanged = false;
    if (!liveFor_ || *liveFor_ != world.objectsVersion() || !life.movedObjects().empty()) {
        liveFor_ = world.objectsVersion();
        auto live = liveObjects(assets, scene, life);
        using Live = ts2::scene::lotlightobjects::LiveObject;
        const bool same = std::equal(live.begin(), live.end(), live_.begin(), live_.end(), [](const Live& a, const Live& b) {
            return a.id == b.id && a.guid == b.guid && a.level == b.level && a.facing == b.facing && a.x == b.x && a.y == b.y && a.model == b.model;
        });
        liveChanged = lampsRead_ && !same;
        live_ = std::move(live);
    }
    const bool strengthChanged = std::any_of(lamps_.begin(), lamps_.end(), [&](const auto& lamp) {
        return strengthOf(lamp.object, lamp.guid) != lamp.strength;
    });
    const bool lampSwitched = liveChanged || (lampsRead_ && strengthChanged);
    const bool lampsChanged = !lampsRead_ || strengthChanged;
    std::string wanted = heldFrom_.empty() ? state_ : heldFrom_;
    constexpr std::size_t kNeighborhoodTypeGlobal = 0x36;
    constexpr std::uint32_t kSeasonsPack = 0x80;
    auto conditions =
        ts2::content::lightingConditions(world.weather(), (life.simulation().installedPacks() & kSeasonsPack) != 0,
                                         globals.size() > kNeighborhoodTypeGlobal ? globals[kNeighborhoodTypeGlobal] : 0);
    conditions.portalLighting = portalLighting();
    conditions_.portalLighting = conditions.portalLighting;
    if (followsClock_ && globals.size() > ts2::sim::global::kTimeOfDay &&
        (globals[ts2::sim::global::kTimeOfDay] != timeOfDay_ || conditions != conditions_)) {
        timeOfDay_ = globals[ts2::sim::global::kTimeOfDay];
        conditions_ = conditions;
        if (auto byClock = ts2::content::lotLightingState(lighting, timeOfDay_, conditions); !byClock.empty()) {
            wanted = std::move(byClock);
        }
    }
    if (!held_.empty()) {
        wanted = held_;
    }
    // A script set a room's light percent.
    const bool roomsChanged = world.roomLightsVersion() != roomLightsVersion_;
    roomLightsVersion_ = world.roomLightsVersion();
    if (wanted == state_ && !lampsChanged && !liveChanged && !roomsChanged && !again_) {
        return;
    }
    const bool changedLot = std::exchange(again_, false);
    // The lot's lamps and windows are read here, where the game's files are. The rest runs beside.
    std::shared_ptr<LotLight> light;
    lamps_.clear();
    lampsRead_ = true;
    try {
        light = gatherLotLight(assets, base_, wanted, [&](std::uint32_t id, std::uint32_t guid) {
            const float strength = strengthOf(id, guid);
            lamps_.push_back({id, guid, strength});
            return strength;
        }, [&world](std::int16_t room) { return world.roomLightPercent(room); }, skyShown_, wornMaterials(scene), &live_);
    } catch (const std::exception& ex) {
        ts2::diag::error(std::format("lot light: reading the lot's lights for {} failed: {}", wanted, ex.what()));
    }
    if (!light) {
        state_ = wanted;  // not tried again until the state changes
        return;
    }
    state_ = lotLightState(*light);
    // A fade still running keeps its length, unless a switched lamp or a change to the lot needs
    // a longer one.
    const auto* state = ts2::content::findState(lighting, state_);
    const double stateFade = state ? ts2::content::fadeInSeconds(*state) : 0.0;
    workingFade_ = fade_ < 1 ? fadeSeconds_ : 0.0;
    if (lampSwitched) {
        workingFade_ = std::max(workingFade_, lampFadeSeconds(lighting));
    }
    if (changedLot) {
        workingFade_ = std::max(workingFade_, stateFade);
    }
    if (workingFade_ <= 0) {
        workingFade_ = stateFade;
    }
    working_ = std::async(std::launch::async, [light = std::move(light)] {
        workOutLotLight(*light);
        return light;
    });
}

void LotDaylight::lotChanged(ts2::scene::Assets& assets, const ts2::scene::Scene& scene, const ts2::content::Lot& lot) {
    if (!base_) {
        return;
    }
    if (auto base = lotLightChanged(assets, *base_, scene, lot)) {
        base_ = std::move(base);
    }
    again_ = true;
}

void LotDaylight::settle(ts2::scene::Scene& scene, ts2::render::IRenderer& renderer, LotLife& life) {
    if (working_.valid()) {
        working_.wait();
        try {
            if (auto light = working_.get()) {
                put(*light, scene, renderer, life);
            }
        } catch (const std::exception& ex) {
            ts2::diag::error(std::format("lot light: lighting the lot again failed: {}", ex.what()));
        }
    }
    if (objectBounce_.valid()) {
        objectBounce_.wait();
        takeObjectBounce(scene);
    }
    if (fade_ < 1) {
        fade_ = 1;
        scene.objectLighting = to_;
        renderer.setObjectLighting(scene.objectLighting);
        renderer.setLightMapFade(1);
        renderer.setImposterLight(environment_);
        endThingFade(scene, renderer, life);
    }
}

void LotDaylight::hold(const std::string& state, std::span<const std::int16_t> globals, ts2::scene::Assets& assets, ts2::scene::Scene& scene,
                       ts2::render::IRenderer& renderer, LotLife& life) {
    settle(scene, renderer, life);
    heldFrom_ = state_;
    held_ = state;
    update(0, globals, assets, scene, renderer, life);
    settle(scene, renderer, life);
}

void LotDaylight::letGo(std::span<const std::int16_t> globals, ts2::scene::Assets& assets, ts2::scene::Scene& scene, ts2::render::IRenderer& renderer,
                        LotLife& life) {
    held_.clear();
    timeOfDay_ = -1;
    update(0, globals, assets, scene, renderer, life);
    settle(scene, renderer, life);
    heldFrom_.clear();
}

void LotDaylight::startObjectBounce(const ts2::scene::Scene& scene) {
    namespace litground = ts2::scene::litground;
    if (!litground::on() || !scene.litGround) {
        return;
    }
    if (objectBounce_.valid()) {
        objectBounceAgain_ = true;
        return;
    }
    objectBounceAgain_ = false;
    const auto gathering = std::chrono::steady_clock::now();
    auto objects = std::make_shared<const litground::ObjectSamples>(litground::gatherObjects(scene, place_.rigidInverse()));
    const double gathered = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - gathering).count();
    objectBounce_ = std::async(std::launch::async, [lit = scene.litGround, objects, gathered] {
        const auto start = std::chrono::steady_clock::now();
        auto grid = litground::fillGrid(*lit, *objects);
        ts2::diag::info(std::format("lot light: objects' bounce light gathered in {:.1f} ms, filled in {:.1f} ms beside the game", gathered,
                                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count()));
        return grid;
    });
}

void LotDaylight::takeObjectBounce(ts2::scene::Scene& scene) {
    if (!objectBounce_.valid() || objectBounce_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        return;
    }
    try {
        auto grid = objectBounce_.get();
        if (scene.litGround) {
            auto lit = std::make_shared<ts2::scene::LitGround>(*scene.litGround);
            lit->grid = std::move(grid);
            scene.litGround = std::move(lit);
        }
    } catch (const std::exception& ex) {
        ts2::diag::error(std::format("lot light: filling the objects' bounce light failed: {}", ex.what()));
    }
}

ts2::scene::ObjectLighting LotDaylight::ThingFade::light(const ts2::scene::ObjectLighting* before, const ts2::scene::ObjectLighting* now, bool sim,
                                                         const std::array<float, 3>& at) {
    const auto lightOr = [sim](const ts2::scene::ObjectLighting* own, const ts2::scene::ObjectLighting& daylight) {
        return own != nullptr ? *own : sim ? ts2::scene::withSimLights(daylight) : daylight;
    };
    Lit one{{}, {-1, lightOr(before, from), lightOr(now, to), now == nullptr, at}};
    if (now != nullptr && one.fade.from == one.fade.to) {
        return *now;
    }
    one.shown = ts2::scene::objectlights::between(one.fade.from, one.fade.to, t, at);
    if (!newest) {
        return std::move(one.shown);
    }
    return lit.emplace_back(std::move(one)).shown;
}

void LotDaylight::fadeThingLights(ts2::scene::Scene& scene, const ts2::scene::ThingLights& before, const ts2::scene::OpeningLights& openingsBefore) {
    using namespace ts2::scene;
    thingFade_ = std::make_shared<ThingFade>();
    thingFade_->from = from_;
    thingFade_->to = to_;
    thingFade_->known = scene.lightSets.size();
    const auto standsAt = [place = place_](const Transform& inLot) {
        const auto m = (place * inLot).m;
        return std::array<float, 3>{m[3], m[7], m[11]};
    };
    if (before && scene.thingLights) {
        thingLights_ = scene.thingLights;
        scene.thingLights = [fade = thingFade_, before, now = thingLights_, standsAt](const Mesh& mesh, const Transform& inLot, int storey, LightGroup group,
                                                                                     const objectlights::SceneLamps* more) {
            auto sets = now(mesh, inLot, storey, group, more);
            if (more != nullptr) {
                return sets;
            }
            const auto old = before(mesh, inLot, storey, group, nullptr);
            std::vector<ObjectLighting> out;
            for (std::size_t i = 0; i < std::max(sets.size(), old.size()); ++i) {
                out.push_back(fade->light(i < old.size() ? &old[i] : nullptr, i < sets.size() ? &sets[i] : nullptr, group == LightGroup::Sims, standsAt(inLot)));
            }
            return out;
        };
    }
    if (openingsBefore && scene.openingLights) {
        openingLights_ = scene.openingLights;
        scene.openingLights = [fade = thingFade_, before = openingsBefore, now = openingLights_, standsAt](const Scene& in, const Instance& inLot, int storey) {
            const auto sets = now(in, inLot, storey), old = before(in, inLot, storey);
            std::vector<std::optional<ObjectLighting>> out(std::max(sets.size(), old.size()));
            for (std::size_t i = 0; i < out.size(); ++i) {
                const auto* was = i < old.size() && old[i] ? &*old[i] : nullptr;
                const auto* is = i < sets.size() && sets[i] ? &*sets[i] : nullptr;
                if (was != nullptr || is != nullptr) {
                    out[i] = fade->light(was, is, false, standsAt(inLot.transform));
                }
            }
            return out;
        };
    }
}

void LotDaylight::fadeWhatMoved(ts2::scene::Scene& scene) {
    for (auto& [shown, fade] : std::exchange(thingFade_->lit, {})) {
        const auto found = std::find(scene.lightSets.begin(), scene.lightSets.end(), shown);
        fade.set = static_cast<int>(found - scene.lightSets.begin());
        const auto running = std::ranges::find(scene.lightSetFades, fade.set, &ts2::scene::LightSetFade::set);
        if (running != scene.lightSetFades.end()) {
            thingFade_->missed = thingFade_->missed || running->from != fade.from || running->to != fade.to || running->toDaylight != fade.toDaylight;
        } else if (found == scene.lightSets.end() || static_cast<std::size_t>(fade.set) < thingFade_->known) {
            thingFade_->missed = true;
        } else {
            scene.lightSetFades.push_back(std::move(fade));
        }
    }
    // A walking Sim adds sets each frame.
    constexpr std::size_t kManyLightSets = 1024;
    if (scene.lightSets.size() > kManyLightSets) {
        ts2::scene::objectlights::dropUnusedLightSets(scene);
    }
    thingFade_->known = scene.lightSets.size();
}

void LotDaylight::endThingFade(ts2::scene::Scene& scene, ts2::render::IRenderer& renderer, LotLife& life) {
    fadeWhatMoved(scene);
    ts2::scene::objectlights::fadeTo(scene, 1);
    if (thingLights_) {
        scene.thingLights = std::exchange(thingLights_, nullptr);
    }
    if (openingLights_) {
        scene.openingLights = std::exchange(openingLights_, nullptr);
    }
    scene.thingSunBefore = nullptr;
    if (std::exchange(thingFade_, nullptr)->missed) {
        life.relightAll(scene);
        for (const std::size_t instance : life.relitInstances()) {
            renderer.setLights(scene, instance);
        }
    }
    ts2::scene::objectlights::dropUnusedLightSets(scene);
    renderer.replaceLightSets(scene);
}

std::array<float, 3> LotDaylight::environmentNow() const {
    std::array<float, 3> now;
    for (std::size_t i = 0; i < 3; ++i) {
        now[i] = std::lerp(environmentFrom_[i], environment_[i], static_cast<float>(fade_));
    }
    return now;
}

void LotDaylight::put(LotLight& light, ts2::scene::Scene& scene, ts2::render::IRenderer& renderer, LotLife& life) {
    const auto before = ts2::scene::objectlights::lightsNow(scene);
    ts2::scene::objectlights::fadeTo(scene, 1);
    const auto daylightBefore = scene.objectLighting.value_or(ts2::scene::ObjectLighting{});
    // Each fade begun while one runs keeps the one before, so only a few are kept.
    constexpr int kMostFadesKept = 3;
    const int kept = thingFade_ && thingFade_->kept < kMostFadesKept ? thingFade_->kept + 1 : 0;
    const auto thingsBefore = thingLights_ && kept == 0 ? thingLights_ : scene.thingLights;
    const auto openingsBefore = openingLights_ && kept == 0 ? openingLights_ : scene.openingLights;
    thingLights_ = nullptr;
    openingLights_ = nullptr;
    if (thingFade_) {
        thingFade_->newest = false;
        thingFade_->lit.clear();
    }
    std::vector<std::vector<float>> sunSeen(scene.instances.size());
    for (std::size_t i = 0; i < sunSeen.size(); ++i) {
        for (std::size_t part = 0; part < scene.instances[i].sun.size(); ++part) {
            sunSeen[i].push_back(scene.instances[i].sunOn(part, static_cast<float>(fade_)));
        }
    }
    auto sunBefore = scene.thingSun;
    // Only light maps whose light changed are put in, each kept as it was.
    std::map<int, ts2::scene::Image> replaced;
    const auto put = putLotLight(scene, light, place_, &replaced);
    renderer.setImages(scene, put.images, true);
    // A fade begun while one runs fades from the light seen then, part way between that one's ends:
    // the light maps it still fades and those put in now.
    if (fade_ < 1) {
        std::map<int, ts2::scene::Image> seen;
        for (auto& [i, from] : fadeFrom_) {
            const auto old = replaced.find(i);
            const auto& now = old != replaced.end() ? old->second : scene.images[static_cast<std::size_t>(i)];
            if (from.width == now.width && from.height == now.height && from.rgba.size() == now.rgba.size()) {
                seen.emplace(i, between(from, now, static_cast<float>(fade_)));
            }
        }
        renderer.setLightMapFadeFrom(seen);
        for (auto& [i, image] : seen) {
            replaced.insert_or_assign(i, std::move(image));
        }
    }
    fadeFrom_ = std::move(replaced);
    renderer.setLightMapFade(0);
    if (put.sky) {
        renderer.setSkybox(scene.skybox);
        skyShown_ = lotLightSky(light);
    }
    for (const std::size_t instance : put.instances) {
        renderer.setLights(scene, instance);
    }
    life.relightAll(scene);
    // The lot's pictures are drawn before the frame's changes are sent.
    for (const std::size_t instance : life.relitInstances()) {
        renderer.setLights(scene, instance);
    }
    scene.thingSunBefore = std::move(sunBefore);
    for (std::size_t i = 0; i < std::min(sunSeen.size(), scene.instances.size()); ++i) {
        if (auto& instance = scene.instances[i]; !instance.sun.empty()) {
            if (sunSeen[i].empty()) {
                sunSeen[i].assign(instance.sun.size(), 1.0f);
            }
            instance.sunBefore = std::move(sunSeen[i]);
            renderer.setLights(scene, i);
        }
    }
    startObjectBounce(scene);
    from_ = daylightBefore;
    to_ = outdoorLotLight(light, place_);
    ts2::scene::objectlights::startFades(scene, before, from_, to_, kMostLightSets);
    // The old light sets are unused once everything is lit again.
    ts2::scene::objectlights::dropUnusedLightSets(scene);
    renderer.replaceLightSets(scene);
    fadeThingLights(scene, thingsBefore, openingsBefore);
    thingFade_->kept = kept;
    fadeSeconds_ = workingFade_;
    environmentFrom_ = environmentNow();
    environment_ = lotLightEnvironment(light);
    fade_ = 0;
}

} // namespace app
