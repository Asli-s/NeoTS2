// The visual effects the game plays on the lot and on the neighborhood's decorations.
#include "game.hpp"

#include "diag/log.hpp"
#include "scene/builder.hpp"
#include "scene/effect_terrain.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace app {

// Starts the effects the neighborhood's decorations name at their slots, grown by their prewarm, and the
// cars on its roads.
// Their ground decals are already in the scene.
void Game::startHoodEffects() {
    hoodEffectPlayer_.reset();
    hoodEffectImages_.clear();
    const ts2::effects::File* file = hood_.effects ? hood_.effects->all() : nullptr;
    if (!file) {
        return;
    }
    hoodEffectPlayer_ = std::make_unique<ts2::scene::EffectPlayer>(*file, static_cast<std::uint32_t>(lastFrame_) | 1);
    hoodEffectPlayer_->setSoundOutput(&effectSounds_);
    if (hood_.scene.terrain) {
        hoodEffectTerrain_ = ts2::scene::effectTerrain(*hood_.scene.terrain);
        // A terrain that failed its checks has no height, and effects then play as if there were none.
        if (hoodEffectTerrain_.height) {
            ts2::scene::EffectConditions conditions = hoodEffectPlayer_->conditions();
            conditions.terrain = &hoodEffectTerrain_;
            hoodEffectPlayer_->setConditions(conditions);
        }
    }
    applyEffectOptions();
    updateHoodEffectState();
    hoodEffectPlayer_->update(0, 0);  // takes the state at once, so the effects are built for it
    // Its rain, hail and snow. The sky that belongs to the same effect of the game's is drawn apart.
    if (hoodWeatherEffect_ = hoodEffectPlayer_->create("nhood_weather_effects_holder"); hoodWeatherEffect_) {
        hoodWeatherEffect_->start(false);
    }
    playHoodDecorations();
    for (const auto& car : hood_.stats.carEffects) {
        if (auto effect = hoodEffectPlayer_->create(car.effect)) {
            effect->setPath(car.path);
            effect->start(false);
        }
    }
}

// The level of detail by the camera's zoom, 1 in the free camera as it has no zoom levels, and the state
// bits the effects ask for, which follow the Day/Night Toggle.
void Game::updateHoodEffectState() {
    if (hoodEffectPlayer_) {
        hoodEffectPlayer_->setDetail(!freeCam_ && orbit_.rig ? ts2::camera::effectDetailAt(*orbit_.rig, orbit_.distance) : 1.0f);
        hoodEffectPlayer_->setState(app::neighborhoodEffectState(hood_.times.atNight, hood_.stats.weather));
    }
}

// The decorations' effects play on in real time and hand their particles to the renderer.
void Game::updateHoodEffects(float realSeconds) {
    if (!hoodEffectPlayer_) {
        return;
    }
    const bool left = std::exchange(pointerInside_, ts2::platform::mouseFocus() != nullptr) && !pointerInside_;
    if (hoodFlight_ && (left || !hoodFlight_->running())) {
        endHoodFlight();
    }
    const auto camera = viewCamera();
    const auto ahead = ts2::render::normalize(ts2::render::sub(camera.target, camera.eye));
    const auto beside = ts2::render::normalize(ts2::render::cross(ahead, camera.up));
    const auto over = ts2::render::cross(beside, ahead);
    hoodEffectPlayer_->setCamera({camera.eye[0], camera.eye[1], camera.eye[2]}, {ahead[0], ahead[1], ahead[2]}, {over[0], over[1], over[2]});
    updateHoodEffectState();
    followHoodDecorations();
    hoodEffectPlayer_->update(realSeconds, realSeconds);
    showHoodFlight();

    const auto view = ts2::render::FrameView::make(camera, width_, height_);
    ts2::scene::ParticleView sprites;
    sprites.forward = {ahead[0], ahead[1], ahead[2]};
    sprites.right = {beside[0], beside[1], beside[2]};
    sprites.up = {over[0], over[1], over[2]};
    std::copy(view.viewProjection.m.begin(), view.viewProjection.m.end(), sprites.clip.begin());
    effectVertices_.clear();
    effectBatches_.clear();
    bool newImages = false;
    const bool sceneFree = !hoodSceneInUse();
    ts2::scene::appendEffectSprites(*hoodEffectPlayer_, sprites, [&](const std::string& name) {
        if (!sceneFree) {
            const auto known = hoodEffectImages_.find(name);
            return known != hoodEffectImages_.end() ? known->second : -1;
        }
        const auto [known, isNew] = hoodEffectImages_.try_emplace(name, -1);
        if (isNew) {
            if (const auto image = assets_.get()->texture(name)) {
                known->second = static_cast<int>(hood_.scene.images.size());
                hood_.scene.images.push_back(*image);
                newImages = true;
            }
        }
        return known->second;
    }, {}, effectVertices_, effectBatches_);
    if (newImages) {
        renderer_.addMaterials(hood_.scene);
    }
    renderer_.showParticles(effectVertices_, effectBatches_);
    placeEffectModels();
}

// The decorations' effects' models where they are now. Instances no model takes are hidden, and so
// are the lot highlights not shown.
void Game::placeEffectModels() {
    const auto& models = hood_.stats.effectModels;
    if (models.empty()) {
        return;
    }
    models.place(hoodEffectPlayer_.get(), effectModelPlaces_);
    std::vector<std::uint8_t> shown = hoodShown();
    for (const auto& p : effectModelPlaces_) {
        if (p.instance >= shown.size()) {
            continue;
        }
        shown[p.instance] = p.shown ? 1 : 0;
        if (p.shown) {
            renderer_.setPlace(p.instance, p.transform);
            renderer_.setShapeColor(p.instance, p.shapeColor);
        }
    }
    renderer_.show(std::move(shown));
}

std::vector<std::uint8_t> Game::hoodShown() {
    std::vector<std::uint8_t> shown(hood_.scene.instances.size(), 1);
    for (const auto& lot : hood_.stats.lotFootprints) {
        if (lot.highlight >= 0 && static_cast<std::size_t>(lot.highlight) < shown.size()) {
            shown[static_cast<std::size_t>(lot.highlight)] = highlightedLot_ != 0 && lot.id == highlightedLot_ ? 1 : 0;
        }
    }
    for (const HoodOverlay* overlay : {&friendArcs_.overlay, &moveInOutlines_.overlay, &refusedLot_.overlay, &pickedGround_}) {
        if (hoodOverlayMade(*overlay) && static_cast<std::size_t>(overlay->instance) < shown.size()) {
            shown[static_cast<std::size_t>(overlay->instance)] = overlay->visible ? 1 : 0;
        }
    }
    // The Move or Rotate Lot tool's ghost shows while it carries a lot, and the placing's while it carries a new one.
    if (moveLot_.instance >= 0 && static_cast<std::size_t>(moveLot_.instance) < shown.size() &&
        hood_.scene.instances[static_cast<std::size_t>(moveLot_.instance)].name == "lot move ghost") {
        shown[static_cast<std::size_t>(moveLot_.instance)] = moveLot_.lot != 0 || placeLot_.carrying() ? 1 : 0;
    }
    // Plants and decorations a placed lot took away.
    for (std::size_t i = 0; i < shown.size() && i < hood_.scene.instances.size(); ++i) {
        if (hood_.scene.instances[i].hidden) {
            shown[i] = 0;
        }
    }
    // A bulldozed lot's imposter objects go with its imposter.
    if (bulldozedLot_ != 0) {
        for (std::size_t i = 0; i < shown.size() && i < hood_.scene.instances.size(); ++i) {
            if (hood_.scene.instances[i].imposterLot == bulldozedLot_) {
                shown[i] = 0;
            }
        }
    }
    if (hoodUi_.decorationsBinOpen()) {
        hood_.stats.effectCubes.show(shown);
    }
    return shown;
}

void Game::showHoodInstances() {
    if (!inNeighborhood_) {
        return;
    }
    if (hood_.stats.effectModels.empty()) {
        renderer_.show(hoodShown());
    } else {
        placeEffectModels();
    }
}

void Game::highlightLot(std::uint32_t lot) {
    if (lot == highlightedLot_) {
        return;
    }
    highlightedLot_ = lot;
    showHoodInstances();
}

ts2::scene::ObjectEffects::PlaceOf Game::effectPlaces() {
    // Objects count levels from 1 at the ground storey.
    return [this](std::int16_t object, const std::string& bone) { return lotLife_->effectPlace(lot_, lotPose_, object, bone, lotView_.view.level - lotView_.ground + 1); };
}

// Scripts start effects from the simulation's first tick on.
void Game::startLotEffects() {
    if (!effectsFiles_) {
        effectsFiles_ = std::make_unique<ts2::content::EffectsFiles>(install_);
    }
    const ts2::effects::File* file = effectsFiles_->all();
    if (!file) {
        return;
    }
    lotEffectPlayer_ = std::make_unique<ts2::scene::EffectPlayer>(*file, static_cast<std::uint32_t>(lastFrame_) | 1);
    lotEffectPlayer_->setSoundOutput(&effectSounds_);
    lotEffects_ = std::make_unique<ts2::scene::ObjectEffects>(*lotEffectPlayer_);
    modelParticles_.clear();
    applyEffectOptions();
    if (!createSim_) {
        lotEffectSurfaces_ = ts2::scene::effectSurfaces(lot_);
        landingSpots_.reset();
        cameraShelter_.reset();
        lotEffectSurfaces_.nextTop = [this] { return landingSpots().top(lotView_.view.level - lotView_.ground, lotView_.view.roofs); };
        lotEffectSurfaces_.nextPool = [this] { return landingSpots().pool(); };
        ts2::scene::EffectConditions conditions = lotEffectPlayer_->conditions();
        conditions.surfaces = &lotEffectSurfaces_;
        const auto& m = lotPlace_.m;
        lotEffectTerrain_ = ts2::scene::effectTerrain(lot_, {{m[0], m[1], m[2], m[4], m[5], m[6], m[8], m[9], m[10]}, 1, {m[3], m[7], m[11]}});
        conditions.terrain = lotEffectTerrain_.height ? &lotEffectTerrain_ : nullptr;
        lotEffectPlayer_->setConditions(conditions);
    }
    // The sea's look is chosen as a lot opens, so a change waits for the next lot.
    renderer_.setSeaReflections(lotUi_.graphicsOptions().propOn("EffectsQuality", "enableOceanReflection"));
    lotEffectsSeconds_ = lotLife_->seconds();
    updateLotEffectConditions();
    lotEffectPlayer_->update(0, 0);  // takes the state at once, so the first effects are built for it
    startLotSky();
    auto& world = lotLife_->simulation().world();
    world.setEffectCommands([this](const ts2::sim::EffectCommand& c) { doEffectCommand(c); });
    // The effects objects were playing when the lot was saved start again, hard, at their bones, as
    // the game starts them once an object's model is loaded: the selected Sim's plumbob glows.
    for (std::int16_t id = 1; id > 0 && id <= world.highestId(); ++id) {
        auto* object = world.find(id);
        if (object == nullptr) {
            continue;
        }
        for (const auto& e : object->savedEffects) {
            lotEffects_->restore(id, {e.name, e.bone, e.number, static_cast<ts2::scene::ObjectEffects::Kind>(e.kind), e.keep}, effectPlaces());
        }
        object->savedEffects.clear();
    }
}

// The game plays the effect "lotfx" as a lot opens, at the lot's corner and turned with the lot. Its
// day group (state bit 0 set, by day and in the evening) shows the sun with its two coronas, and its
// night group (at night and in the morning) the moon, the stars and a comet. Its weather parts are the rain,
// hail and snow in front of the camera, the splashes and the steam of the pools. The game's skirt boundary
// walls hide most of the sky, and this engine has none (see addSkirtGround). Create a Sim has an effect of
// its own instead. With the neighborhood's sun on it is not turned, so the sun stands where the light
// comes from.
void Game::startLotSky() {
    constexpr std::string_view kLotSky = "lotfx", kCreateSimSky = "CASfx";
    lotSkyEffect_ = lotEffectPlayer_->create(createSim_ ? kCreateSimSky : kLotSky);
    if (!lotSkyEffect_) {
        return;
    }
    const auto& m = lotPlace_.m;
    ts2::scene::EmitterPlace place;
    if (!app::neighborhoodSun()) {
        place.rotation = {m[0], m[1], m[2], m[4], m[5], m[6], m[8], m[9], m[10]};
    }
    place.position = {m[3], m[7], m[11]};
    lotSkyEffect_->place(place);
    lotSkyEffect_->start(false);
}

void Game::doEffectCommand(const ts2::sim::EffectCommand& c) {
    using Do = ts2::sim::EffectCommand::Do;
    if (createSim_ && createSimEffect(c)) {
        return;
    }
    const auto kind = static_cast<ts2::scene::ObjectEffects::Kind>(c.kind);
    switch (c.what) {
    case Do::Start: {
        std::string picture;
        if (c.pictureNumber) {
            picture = makeEffectScore(*c.pictureNumber);
        } else if (c.pictureWant) {
            picture = makeEffectWant(*c.pictureWant);
        } else if (!c.picture.empty() && (c.pictureGuid == 0 || makeEffectPicture(c))) {
            picture = c.picture;
        }
        if (c.queued) {
            const auto now = static_cast<std::int64_t>(lotLife_->simulation().world().ticks());
            const std::int64_t expires = std::max<std::int64_t>(now + c.queueWait, 0);
            lotEffects_->startQueued(c.object, c.name, c.bone, c.number, c.keep, c.hard, c.queuePriority, static_cast<std::uint64_t>(expires), picture, c.firstFrame, effectPlaces());
            break;
        }
        lotEffects_->start(c.object, c.name, c.bone, c.number, kind, c.keep, c.hard, effectPlaces());
        if (!picture.empty()) {
            lotEffects_->setPicture(c.object, c.name, c.bone, c.number, picture, c.firstFrame);
        }
        break;
    }
    case Do::StartOnce: lotEffects_->startOnce(c.object, c.name, c.bone, effectPlaces()); break;
    case Do::Stop: lotEffects_->stop(c.object, c.name, c.bone, c.number, c.hard); break;
    case Do::StopAll:
        lotEffects_->stopAll(c.object, kind, c.hard);
        if (c.clearsQueue) {
            lotEffects_->clearQueue(c.object);
        }
        break;
    case Do::SetState: lotEffects_->setState(c.object, c.state); break;
    }
}

// A score's picture is made the first time that score is shown, and kept under its text. Gives the picture's name.
std::string Game::makeEffectScore(int score) {
    constexpr const char* kFont = "HeadlineEffectTextureText";
    const std::string text = (score < 0 ? "-" : "+") + ts2::content::groupedNumber(std::abs(score));
    std::string name = "HeadlineEffectTextTexture_" + text;
    if (!effectImages_.contains(name)) {
        auto& fonts = screen_.fonts();
        const auto& style = fonts.style(kFont);
        auto picture = ts2::content::headlineTextPicture(fonts.draw(style, text).pixels, fonts.lineHeight(style));
        effectImages_[name] = static_cast<int>(lot_.images.size());
        lot_.images.push_back({picture.width, picture.height, std::move(picture.rgba)});
        renderer_.addMaterials(lot_);
    }
    return name;
}

// A want's picture is made the first time it is shown and kept under its name, as an object's is. A Sim's portrait
// comes later. Gives the picture's name, empty when the want shows nothing.
std::string Game::makeEffectWant(const ts2::swaf::Want& want) {
    auto shown = lotUi_.balloonWant(*lotLife_, want);
    if (shown.name.empty() || effectImages_.contains(shown.name)) {
        return shown.name;
    }
    if (shown.neighbor != 0) {
        effectPortraits_[shown.name] = {shown.neighbor, std::move(shown.badge)};
        return shown.name;
    }
    auto picture = ts2::content::wantBalloonPicture(shown.picture, shown.badge, app::LotUi::kBalloonPictureSide);
    effectImages_[shown.name] = static_cast<int>(lot_.images.size());
    lot_.images.push_back({picture.width, picture.height, std::move(picture.rgba)});
    renderer_.addMaterials(lot_);
    return shown.name;
}

// A picture of an object or a Sim gets its image the first time it is asked for, and keeps it under its name. A Sim's
// portrait comes later, once its character file is read. False when there is no picture, so the effect keeps its own.
bool Game::makeEffectPicture(const ts2::sim::EffectCommand& c) {
    const auto known = effectImages_.find(c.picture);
    if (known != effectImages_.end()) {
        return known->second >= 0 || effectPortraits_.contains(c.picture);
    }
    if (c.pictureNeighbor != 0) {
        effectPortraits_[c.picture] = {c.pictureNeighbor, {}};
        return true;
    }
    int& image = effectImages_[c.picture];
    image = -1;
    if (auto picture = c.pictureIsMemory ? lotUi_.balloonMemoryPicture(*lotLife_, c.pictureGuid) : lotUi_.balloonObjectPicture(*lotLife_, c.pictureGuid, c.pictureIndex)) {
        image = static_cast<int>(lot_.images.size());
        lot_.images.push_back({picture->width, picture->height, std::move(picture->rgba)});
        renderer_.addMaterials(lot_);
    }
    return image >= 0;
}

ts2::render::Camera Game::shakenCamera() const {
    ts2::render::Camera camera = viewCamera();
    if (inLot_ && !createSim_ && !cutsceneCamera_ && lotEffectPlayer_ && width_ > 0 && height_ > 0) {
        const auto& pixels = lotEffectPlayer_->viewShift();
        camera.shiftX += 2 * pixels[0] / static_cast<float>(width_);
        camera.shiftY -= 2 * pixels[1] / static_cast<float>(height_);
    }
    return camera;
}

void Game::stopLotEffects() {
    effectPortraits_.clear();
    effectVertices_.clear();
    effectBatches_.clear();
    renderer_.showParticles(effectVertices_, effectBatches_);
    poolRipples_.reset();
    lotEffects_.reset();
    lotSkyEffect_.reset();
    lotEffectPlayer_.reset();
    effectImages_.clear();
    effectMaterials_.clear();
}

// The level of detail goes with the camera's zoom, and the state bits say the time of day (bits 0 and 1). Bit 11 is
// the camera being outside, under no roof or floor. The others say the season and the weather.
void Game::updateLotEffectConditions() {
    lotEffectPlayer_->setDetail(!freeCam_ && orbit_.rig ? ts2::camera::effectDetailAt(*orbit_.rig, orbit_.distance) : 1.0f);
    constexpr std::uint32_t kOutside = 0x800, kSeasonsPack = 0x80;
    std::uint32_t time = 0x1;
    if (lotDaylight_) {
        using ts2::content::StateTime;
        switch (ts2::content::stateTime(lotDaylight_->state())) {
        case StateTime::Morning: time = 0x2; break;
        case StateTime::Day: time = 0x1; break;
        case StateTime::Evening: time = 0x3; break;
        case StateTime::Night: time = 0; break;
        }
    }
    auto& simulation = lotLife_->simulation();
    lotEffectPlayer_->setState(time | (cameraOutside() ? kOutside : 0) |
                               ts2::scene::weatherEffectState(simulation.world().weather(), (simulation.installedPacks() & kSeasonsPack) != 0));
    lotEffectSurfaces_.highestLevel = std::max({lot_.boundsTopLevel, lot_.groundLevel, lotView_.top});
    const auto& m = lotPlace_.m;
    lotEffectSurfaces_.place.rotation = {m[0], m[1], m[2], m[4], m[5], m[6], m[8], m[9], m[10]};
    lotEffectSurfaces_.place.position = {m[3], m[7], m[11]};
}

bool Game::cameraOutside() {
    if (createSim_ || !lotContent_ || !lotLife_) {
        return true;
    }
    const auto camera = viewCamera();
    std::array<float, 3> at{camera.eye[0], camera.eye[1], camera.eye[2]};
    lotPlace_.rigidInverse().apply(at.data(), true);
    if (!cameraShelter_ || cameraShelter_->eye != at) {
        cameraShelter_ = {at, ts2::sim::cameraOutside(*lotContent_, lotLife_->simulation().world().outside(), at)};
    }
    return cameraShelter_->outside;
}

ts2::sim::LandingSpots& Game::landingSpots() {
    if (!landingSpots_) {
        ts2::scene::EffectTerrain land;
        if (skirtSource_ && skirtSource_->hood && skirtSource_->hood->terrain) {
            land = ts2::scene::effectTerrain(*skirtSource_->hood->terrain);
        }
        const auto around = [&](float x, float y) {
            const auto& m = lotPlace_.m;
            return land.height ? land.height(m[0] * x + m[1] * y + m[3], m[4] * x + m[5] * y + m[7]) - m[11] : 0.0f;
        };
        landingSpots_ = lotContent_ ? ts2::sim::landingSpots(*lotContent_, around, static_cast<std::uint32_t>(lastFrame_) | 1) : ts2::sim::LandingSpots{};
    }
    return *landingSpots_;
}

// The models effects show are drawn by lot instances, a model's first built when it is first shown.
void Game::placeModelParticles() {
    if (!assets_.valid()) {
        return;
    }
    std::vector<std::size_t> added;
    bool built = false;
    modelParticles_.place(*lotEffectPlayer_, lot_, [&](const std::string& shape) -> std::optional<ts2::scene::Instance> {
        ts2::scene::SceneBuilder builder(*assets_.get());
        const int mesh = builder.model(ts2::scene::modelName(shape), {});
        if (builder.place(mesh, "effect " + shape, ts2::scene::Transform{}) == nullptr) {
            return std::nullopt;
        }
        builder.scene().instances.resize(1);
        const std::size_t first = lot_.instances.size();
        app::appendScene(lot_, std::move(builder.scene()), ts2::scene::Transform{});
        ts2::scene::Instance look = lot_.instances[first];
        lot_.instances.pop_back();
        built = true;
        return look;
    }, modelParticlePlaces_, added);
    if (built) {
        renderer_.addMaterials(lot_);
        renderer_.addMeshes(lot_);
    }
    for (const std::size_t instance : added) {
        renderer_.setInstance(lot_, instance);
    }
    for (const auto& p : modelParticlePlaces_) {
        if (lot_.instances[p.instance].transform.m != p.transform.m) {
            lot_.instances[p.instance].transform = p.transform;
            renderer_.setPlace(p.instance, p.transform);
        }
        if (lot_.instances[p.instance].shapeColor != p.shapeColor) {
            lot_.instances[p.instance].shapeColor = p.shapeColor;
            renderer_.setShapeColor(p.instance, p.shapeColor);
        }
    }
}

// Divers' splashes ripple the lot's pools. The ripples run on real seconds and wait while the lot is paused.
void Game::updatePoolRipples(float seconds) {
    const auto& splashes = lotEffectPlayer_->splashes();
    if (splashes.empty() && !(poolRipples_ && poolRipples_->ripples.moving())) {
        return;
    }
    const auto pool = std::find_if(lot_.instances.begin(), lot_.instances.end(), [](const auto& i) { return i.poolWater && !i.neighborHouse && i.name == "pool water"; });
    if (pool == lot_.instances.end() || pool->mesh < 0 || static_cast<std::size_t>(pool->mesh) >= lot_.meshes.size()) {
        return;
    }
    const auto mesh = static_cast<std::size_t>(pool->mesh);
    // The surface comes before the sheets under it.
    if (lot_.meshes[mesh].primitives.empty()) {
        return;
    }
    auto& surface = lot_.meshes[mesh].primitives.front();
    if (!poolRipples_ || poolRipples_->mesh != mesh) {
        poolRipples_.emplace(PoolRipplesShown{ts2::scene::PoolRipples(surface.positions), mesh});
    }
    const auto& m = pool->transform.m;
    for (const auto& s : splashes) {
        // Back from the world to the lot's own coordinates. A lot is only turned and moved into place.
        const float x = s.x - m[3], y = s.y - m[7];
        poolRipples_->ripples.splash(m[0] * x + m[4] * y, m[1] * x + m[5] * y, s.strength, s.size);
    }
    if (poolRipples_->ripples.update(seconds)) {
        writePoolRipples();
    }
}

void Game::writePoolRipples() {
    auto& surface = lot_.meshes[poolRipples_->mesh].primitives.front();
    poolRipples_->ripples.apply(surface.positions, surface.normals);
    renderer_.updateMeshVertices(lot_, poolRipples_->mesh, {{0, static_cast<std::uint32_t>(poolRipples_->ripples.vertexCount())}});
}

// Gives the pool its resting surface back before the ripples are let go.
void Game::endPoolRipples() {
    if (poolRipples_ && poolRipples_->mesh < lot_.meshes.size() && !lot_.meshes[poolRipples_->mesh].primitives.empty()) {
        poolRipples_->ripples.settle();
        if (poolRipples_->ripples.update(0)) {
            writePoolRipples();
        }
    }
    poolRipples_.reset();
}

// Effects follow their objects, play on and hand their sprites to the renderer.
void Game::updateLotEffects(float realSeconds) {
    if (!lotEffectPlayer_ || !lotLife_) {
        return;
    }
    updateLotEffectConditions();
    {
        const auto camera = viewCamera();
        const auto ahead = ts2::render::normalize(ts2::render::sub(camera.target, camera.eye));
        const auto beside = ts2::render::normalize(ts2::render::cross(ahead, camera.up));
        const auto over = ts2::render::cross(beside, ahead);
        lotEffectPlayer_->setCamera({camera.eye[0], camera.eye[1], camera.eye[2]}, {ahead[0], ahead[1], ahead[2]}, {over[0], over[1], over[2]});
    }
    lotLife_->clipEffects(lot_, effectPlaces(), [this](const ts2::sim::EffectCommand& c) { doEffectCommand(c); });
    if (!lotLife_->paused()) {
        lotEffects_->advanceQueues(lotLife_->simulation().world().ticks(), effectPlaces());
    }
    lotEffects_->follow(effectPlaces());
    const double seconds = lotLife_->seconds();
    lotEffectPlayer_->update(static_cast<float>(std::clamp(seconds - lotEffectsSeconds_, 0.0, 1.0)), realSeconds);
    lotEffectsSeconds_ = seconds;
    placeModelParticles();
    updatePoolRipples(lotLife_->paused() ? 0 : realSeconds);

    const auto camera = viewCamera();
    const auto view = ts2::render::FrameView::make(camera, width_, height_);
    ts2::scene::ParticleView sprites;
    const auto towards = ts2::render::normalize(ts2::render::sub(camera.target, camera.eye));
    const auto side = ts2::render::normalize(ts2::render::cross(towards, camera.up));
    sprites.forward = {towards[0], towards[1], towards[2]};
    sprites.right = {side[0], side[1], side[2]};
    const auto top = ts2::render::cross(side, towards);
    sprites.up = {top[0], top[1], top[2]};
    std::copy(view.viewProjection.m.begin(), view.viewProjection.m.end(), sprites.clip.begin());

    effectVertices_.clear();
    effectBatches_.clear();
    bool newImages = false;
    const auto imageOf = [&](const std::string& name) {
        const auto [known, isNew] = effectImages_.try_emplace(name, -1);
        const auto portrait = effectPortraits_.find(name);
        if (portrait != effectPortraits_.end()) {
            if (auto picture = lotUi_.balloonPortrait(*lotLife_, portrait->second.neighbor)) {
                if (portrait->second.badge.width > 0) {
                    *picture = ts2::content::wantBalloonPicture(*picture, portrait->second.badge, app::LotUi::kBalloonPictureSide);
                }
                known->second = static_cast<int>(lot_.images.size());
                lot_.images.push_back({picture->width, picture->height, std::move(picture->rgba)});
                newImages = true;
                effectPortraits_.erase(portrait);
            }
        } else if (isNew) {
            if (const auto image = assets_.get()->texture(name)) {
                known->second = static_cast<int>(lot_.images.size());
                lot_.images.push_back(*image);
                newImages = true;
            }
        }
        return known->second;
    };
    const auto materialOf = [&](const std::string& name) {
        const auto [known, isNew] = effectMaterials_.try_emplace(name);
        if (isNew) {
            ts2::scene::SceneBuilder builder(*assets_.get());
            known->second = ts2::scene::spriteMaterial(builder, name, [&](ts2::scene::Image image) {
                lot_.images.push_back(std::move(image));
                newImages = true;
                return static_cast<int>(lot_.images.size()) - 1;
            });
        }
        return known->second;
    };
    ts2::scene::appendEffectSprites(*lotEffectPlayer_, sprites, imageOf, materialOf, effectVertices_, effectBatches_);
    ts2::scene::appendGroundDecals(*lotEffectPlayer_, lot_, imageOf, effectVertices_, effectBatches_);
    if (newImages) {
        renderer_.addMaterials(lot_);
    }
    renderer_.showParticles(effectVertices_, effectBatches_);
}

} // namespace app
