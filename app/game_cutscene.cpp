// The game's cutscenes as they play: the view, speed and sound. The scene's actors and props are in
// sim/cutscene.hpp.
#include "game.hpp"

#include "diag/log.hpp"
#include "formats/anim.hpp"
#include "formats/cinematic_scene.hpp"
#include "platform/platform.hpp"
#include "scene/rig.hpp"

#include <algorithm>
#include <cmath>
#include <exception>
#include <format>
#include <string_view>
#include <utility>

namespace app {

namespace {

// See LotView::wallMode.
constexpr int kCutaway = 1, kWholeHouse = 3;

// A scene's camera is animated as the one bone of this name. It looks along its own y, with z up.
std::shared_ptr<const ts2::scene::Rig> cameraRig() {
    auto rig = std::make_shared<ts2::scene::Rig>();
    ts2::scene::Rig::Node node;
    node.name = "cinecam";
    rig->nodes.push_back(std::move(node));
    return rig;
}

// Value `component` of a channel the camera's animation sets beside the camera's place, `fallback` when
// the animation has none.
float valueAt(const ts2::anim::Animation& clip, std::string_view target, std::string_view name, float ms, float fallback, std::size_t component = 0) {
    const ts2::anim::Channel* channel = clip.otherChannel(target, name);
    const float value = channel != nullptr && component < channel->components.size() ? channel->components[component].sample(ms) : fallback;
    return std::isfinite(value) ? value : fallback;
}

// The film effects an animation asks for at this time, each from 0 to 1 as the filming cheats take them.
ts2::render::FilmEffects filmAt(const ts2::anim::Animation& clip, float ms) {
    ts2::render::FilmEffects film;
    const auto value = [&](std::string_view name, float fallback, std::size_t component) {
        return std::clamp(valueAt(clip, "postprocessingmaterial", name, ms, fallback, component), 0.0f, 1.0f);
    };
    film.letterBox = value("cameraletterbox", film.letterBox, 0);
    film.grain = value("camerafilmgrain", film.grain, 0);
    for (std::size_t k = 0; k < film.vignette.size(); ++k) {
        film.vignette[k] = value("cameraVignette", film.vignette[k], k);
    }
    for (std::size_t k = 0; k < film.bloom.size(); ++k) {
        film.bloom[k] = value("cameraBloom", film.bloom[k], k);
    }
    return film;
}

} // namespace

void Game::giveCutscenes() {
    lotLife_->simulation().globals()[ts2::sim::global::kEventCameras] = lotUi_.cameraOptions().flag(CameraOptionsPanel::kEventCameras, true) ? 1 : 0;
    lotLife_->simulation().world().setCutsceneScenes([this](const std::string& name) -> std::shared_ptr<const ts2::cinematic::Scene> {
        const auto [known, isNew] = cutsceneScenes_.try_emplace(name);
        if (isNew) {
            if (const auto bytes = assets_.get()->byName(ts2::cinematic::kType, name)) {
                try {
                    known->second = std::make_shared<const ts2::cinematic::Scene>(ts2::cinematic::parse(*bytes));
                } catch (const std::exception& ex) {
                    ts2::diag::warning(std::format("cutscene {}: {}", name, ex.what()));
                }
            }
        }
        return known->second;
    });
}

void Game::followCutscene(float realSeconds) {
    showCrossFade(realSeconds);
    const auto& world = lotLife_->simulation().world();
    const auto& cutscene = world.cutscene();
    if (cutsceneView_ && (!cutscene || !cutscene->playing || cutsceneView_->number != cutscene->number)) {
        // Moving in fades back a few milliseconds before the end, and the world's clock is ahead of the one
        // drawn by.
        startCrossFades(world.clockMs());
        endCutsceneView();
        lotLife_->fadeObjects(lot_, lotPose_, objectFade());
    }
    if (!cutscene || !cutscene->playing) {
        return;
    }
    if (!cutsceneView_ && !startCutsceneView(*cutscene)) {
        return;
    }
    if (const bool open = dialogOpen(); open != cutsceneView_->pointerShown) {
        cutsceneView_->pointerShown = open;
        if (open) {
            ts2::platform::showCursor();
        } else {
            ts2::platform::hideCursor();
        }
    }
    const double nowMs = lotLife_->seconds() * 1000;
    const auto next = std::find_if(cutscene->camera.begin(), cutscene->camera.end(), [&](const auto& clip) { return nowMs < clip.startMs; });
    const auto& clip = next == cutscene->camera.begin() ? *next : *(next - 1);
    startCrossFades(nowMs);
    const auto bound = lotLife_->animations().bound(cutsceneRig_, clip.name, cutscene->flipped);
    if (!bound) {
        return;
    }
    const float clipMs = static_cast<float>(std::clamp(nowMs, clip.startMs, clip.endMs) - clip.startMs);
    std::vector<ts2::scene::Transform> posed;
    ts2::scene::poseRig(*cutsceneRig_, bound.get(), clipMs, posed);
    const ts2::scene::Transform at = cutsceneView_->origin * posed.front();
    ts2::render::Camera camera = playerCamera();
    for (std::size_t k = 0; k < 3; ++k) {
        camera.eye[k] = at.m[4 * k + 3];
        camera.target[k] = camera.eye[k] + at.m[4 * k + 1];
        camera.up[k] = at.m[4 * k + 2];
    }
    camera.shiftX = 0;
    if (const auto animation = lotLife_->animations().find(clip.name)) {
        // The view's width, in radians across the screen.
        constexpr float kNarrowest = 0.01f, kWidest = 3.0f;
        camera.fovX = std::clamp(valueAt(*animation, "viewersGroup", "fov", clipMs, camera.fovX > 0 ? camera.fovX : camera.fovY), kNarrowest, kWidest);
        constexpr float kNearest = 0.001f, kFarthest = 1000.0f;
        camera.nearPlane = std::clamp(valueAt(*animation, "viewersGroup", "nearFarClip", clipMs, camera.nearPlane), kNearest, 1.0f);
        camera.farPlane = std::clamp(valueAt(*animation, "viewersGroup", "nearFarClip", clipMs, camera.farPlane, 1), 10.0f, kFarthest);
        cutsceneFilm_ = filmAt(*animation, clipMs);
        cutsceneFilm_->covers = cutsceneCovers(*animation, clipMs);
    }
    cutsceneCamera_ = camera;
    playCameraEffects(*cutscene, nowMs);
    seeCutsceneRooms(*cutscene);
    if (lotLife_->lightCutscene(lot_, lotPose_, cutsceneView_->origin)) {
        renderer_.replaceLightSets(lot_);
    }
    lotLife_->fadeObjects(lot_, lotPose_, cutsceneFade(*cutscene));
}

std::vector<ts2::render::FilmCover> Game::cutsceneCovers(const ts2::anim::Animation& clip, float ms) {
    using Block = ts2::effects::ScreenBlock;
    static_assert(static_cast<int>(ts2::render::FilmCover::Mode::Added) == Block::kAdded && static_cast<int>(ts2::render::FilmCover::Mode::Blended) == Block::kBlended &&
                  static_cast<int>(ts2::render::FilmCover::Mode::Tinted) == Block::kTinted && static_cast<int>(ts2::render::FilmCover::Mode::Brightened) == Block::kBrightened);
    std::vector<ts2::render::FilmCover> covers;
    const ts2::effects::File* effects = effectsFiles_ ? effectsFiles_->all() : nullptr;
    if (effects == nullptr) {
        return covers;
    }
    std::map<std::string, float> started;
    for (const auto& event : clip.events) {
        const auto named = event.timeMs <= ms ? ts2::anim::effectEvent(event) : std::nullopt;
        if (named && (named->op == "softStart" || named->op == "hardStart")) {
            started[named->effect] = event.timeMs;
        } else if (named) {
            started.erase(named->effect);
        }
    }
    for (const auto& [effect, startMs] : started) {
        for (const Block& block : effects->screenCovers(effect)) {
            const auto color = block.at(static_cast<double>(ms - startMs) / 1000);
            if (!color) {
                continue;
            }
            ts2::render::FilmCover cover{static_cast<ts2::render::FilmCover::Mode>(block.mode), *color, nullptr};
            if (!block.texture.empty()) {
                auto [known, isNew] = cutscenePictures_.try_emplace(block.texture);
                if (isNew) {
                    if (auto image = assets_.get()->texture(block.texture)) {
                        known->second = std::make_shared<const ts2::tga::Pixels>(ts2::tga::Pixels{image->width, image->height, std::move(image->rgba)});
                    }
                }
                if (!known->second) {
                    continue;
                }
                cover.picture = known->second;
            }
            covers.push_back(std::move(cover));
        }
    }
    return covers;
}

void Game::playCameraEffects(const ts2::sim::Cutscene& cutscene, double nowMs) {
    const ts2::effects::File* effects = effectsFiles_ ? effectsFiles_->all() : nullptr;
    if (effects == nullptr || !lotEffectPlayer_) {
        return;
    }
    const double from = std::exchange(cutsceneView_->effectsMs, nowMs);
    for (const auto& clip : cutscene.camera) {
        const auto animation = lotLife_->animations().find(clip.name);
        if (!animation) {
            continue;
        }
        for (const auto& event : animation->events) {
            const double at = clip.startMs + event.timeMs;
            const auto named = at > from && at <= nowMs ? ts2::anim::effectEvent(event) : std::nullopt;
            if (!named) {
                continue;
            }
            auto& playing = cutsceneView_->effects;
            if (const auto known = playing.find(named->effect); known != playing.end()) {
                known->second->stop(named->op == "hardStop");
                playing.erase(known);
            }
            const auto* record = effects->find(named->effect, ts2::effects::kHighestLevel);
            if ((named->op != "softStart" && named->op != "hardStart") || record == nullptr ||
                (record->flags & ts2::effects::VisualEffect::kCameraAttached) == 0) {
                continue;
            }
            if (auto effect = lotEffectPlayer_->create(named->effect)) {
                effect->start(named->op == "hardStart");
                playing.emplace(named->effect, std::move(effect));
            }
        }
    }
}

// The fades the scene's camera animations ask for, by the world's clock, earliest first.
std::vector<Game::CutsceneView::Fade> Game::crossFadesOf(const ts2::sim::Cutscene& cutscene) {
    std::vector<CutsceneView::Fade> fades;
    const ts2::effects::File* effects = effectsFiles_ ? effectsFiles_->all() : nullptr;
    for (const auto& clip : cutscene.camera) {
        const auto animation = lotLife_->animations().find(clip.name);
        if (effects == nullptr || !animation) {
            continue;
        }
        for (const auto& event : animation->events) {
            const auto named = ts2::anim::effectEvent(event);
            const float msLeft = static_cast<float>(clip.endMs - clip.startMs) - static_cast<float>(event.timeMs);
            if (auto fade = named && ts2::effects::crossFadeStarts(named->effect, msLeft) ? effects->crossFade(named->effect) : std::nullopt) {
                fades.push_back({clip.startMs + event.timeMs, std::move(*fade)});
            }
        }
    }
    std::stable_sort(fades.begin(), fades.end(), [](const auto& a, const auto& b) { return a.atMs < b.atMs; });
    return fades;
}

// Starts the latest fade due by now, from the view as it was last drawn.
void Game::startCrossFades(double nowMs) {
    auto& fades = cutsceneView_->fades;
    const auto later = std::find_if(fades.begin(), fades.end(), [&](const auto& fade) { return fade.atMs > nowMs; });
    if (later == fades.begin()) {
        return;
    }
    if (renderer_.holdView(viewCamera())) {
        crossFade_ = std::move((later - 1)->fade);
        crossFadeSeconds_ = 0;
        renderer_.setHeldView(crossFade_->at(0));
    }
    fades.erase(fades.begin(), later);
}

void Game::showCrossFade(float realSeconds) {
    const double now = lotLife_->seconds();
    const double gameSeconds = std::max(0.0, now - crossFadeClock_);
    crossFadeClock_ = now;
    if (!crossFade_) {
        return;
    }
    crossFadeSeconds_ += crossFade_->realTime ? static_cast<double>(realSeconds) : gameSeconds;
    if (crossFade_->over(crossFadeSeconds_)) {
        dropCrossFade();
    } else {
        renderer_.setHeldView(crossFade_->at(crossFadeSeconds_));
    }
}

void Game::dropCrossFade() {
    crossFade_.reset();
    renderer_.dropHeldView();
}

bool Game::startCutsceneView(const ts2::sim::Cutscene& cutscene) {
    const auto& world = lotLife_->simulation().world();
    const std::int16_t origin = cutscene.originObject();
    const auto* object = world.find(origin);
    std::optional<ts2::scene::Transform> place;
    for (const auto& actor : lot_.actors) {
        if (actor.object == static_cast<std::uint32_t>(origin)) {
            place = actor.place;
        }
    }
    for (const auto& placed : lot_.placedObjects) {
        if (!place && placed.object == static_cast<std::uint32_t>(origin) && placed.instance < lot_.instances.size()) {
            place = lot_.instances[placed.instance].transform;
        }
    }
    if (!place || object == nullptr) {
        return false;  // not drawn yet
    }
    if (!cutsceneRig_) {
        cutsceneRig_ = cameraRig();
    }
    ts2::diag::step("cutscene: " + cutscene.scene->name);
    cutsceneView_ = CutsceneView{cutscene.number, *place, lotView_.view.level, lotView_.wallMode(), lotLife_->speed(),
                                  lotLife_->simulation().globals()[ts2::sim::global::kHeldSpeed], lotLife_->paused(), crossFadesOf(cutscene)};
    lotView_.view.level = std::clamp(cutscene.wholeHouse ? lotView_.top : lotView_.ground + object->level - 1, lotView_.ground, lotView_.top);
    lotView_.setWallMode(cutscene.wholeHouse ? kWholeHouse : kCutaway);
    lotLife_->setSpeed(ts2::sim::Speed::Normal);
    orbit_.letGoOfKeys();
    endCameraDrag();
    down_ = false;
    pieMenu_.close();
    ts2::platform::hideCursor();
    if (audio_) {
        audio_->setDipping(true);
    }
    return true;
}

// How the lot's objects fade for the scene's camera. One told to leave them solid still fades the
// objects that fade near any camera, by the distance and falloff of the cutscenes' camera file.
ts2::scene::objectfade::View Game::cutsceneFade(const ts2::sim::Cutscene& cutscene) const {
    namespace objectfade = ts2::scene::objectfade;
    objectfade::View view;
    view.distance = 1;
    view.falloff = 2;
    for (std::size_t k = 0; k < 3; ++k) {
        view.eye[k] = cutsceneCamera_->eye[k];
        view.ahead[k] = cutsceneCamera_->target[k] - cutsceneCamera_->eye[k];  // of length 1 already
    }
    if (cutscene.solidObjects) {
        return view;
    }
    objectfade::SubjectBox box;
    for (const auto& actor : lot_.actors) {
        if (cutscene.has(static_cast<std::int16_t>(actor.object))) {
            if (const auto drawn = objectfade::drawnBox(lot_, lotPose_, actor)) {
                box.add(*drawn, true);
            }
        }
    }
    for (const auto& placed : lot_.placedObjects) {
        if (cutscene.has(static_cast<std::int16_t>(placed.object))) {
            if (const auto drawn = objectfade::drawnBox(lot_, lotPose_, placed.instance)) {
                box.add(*drawn, false);
            }
        }
    }
    view.subject = box.seenFrom(view, cutsceneCamera_->fovX > 0 ? cutsceneCamera_->fovX : cutsceneCamera_->fovY);
    return view;
}

// While a scene plays, cutaway cuts the walls of the rooms its actors are in, not those around the
// selected Sim.
void Game::seeCutsceneRooms(const ts2::sim::Cutscene& cutscene) {
    const auto& world = lotLife_->simulation().world();
    std::vector<std::int32_t> rooms;
    for (const auto& actor : cutscene.actors) {
        const auto* object = world.find(actor.object);
        if (object == nullptr || object->x == ts2::sim::kOffLot || object->y == ts2::sim::kOffLot ||
            lotView_.ground + object->level - 1 != lotView_.view.level) {
            continue;
        }
        constexpr float kFixed = 65536.0f;
        rooms.push_back(world.rooms().roomAtPosition(object->level - 1, static_cast<float>(object->x) / kFixed, static_cast<float>(object->y) / kFixed));
    }
    lotView_.view.rooms = ts2::scene::cutawayRooms(lot_, rooms);
}

// Puts back what the scene changed, also when the lot is left during one.
void Game::endCutsceneView() {
    if (!cutsceneView_) {
        return;
    }
    const CutsceneView before = *cutsceneView_;
    for (const auto& [name, effect] : before.effects) {
        effect->stop(true);
    }
    cutsceneView_.reset();
    if (!freeCam_) {
        ts2::platform::showCursor();
    }
    cutsceneCamera_.reset();
    cutsceneFilm_.reset();
    cutscenePictures_.clear();
    lotView_.view.rooms.reset();
    lotView_.view.level = std::clamp(before.level, lotView_.ground, lotView_.top);
    lotView_.setWallMode(before.wallMode);
    if (lotLife_) {
        lotLife_->endCutsceneLights(lot_);
        lotLife_->setSpeed(before.speed);
        // BUGFIX: in the original a scene that starts while everyone sleeps leaves the game at ultra speed,
        // as setting the speed again also replaces the one to go back to.
        lotLife_->simulation().globals()[ts2::sim::global::kHeldSpeed] = before.heldSpeed;
        lotLife_->setPaused(before.paused);
    }
    if (audio_) {
        audio_->setDipping(false);
    }
}

} // namespace app
