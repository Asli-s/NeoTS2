#include "sim/cutscene.hpp"

#include "content/animation_lists.hpp"
#include "sim/world.hpp"

#include <algorithm>
#include <string_view>

namespace ts2::sim {

namespace {

// A scene plays its actors' animations on this layer, one above a high priority Animate Sim.
constexpr int kActorLayer = 5;
constexpr std::uint8_t kActorOverlayPriority = 2;  // the same layer, as Animate Overlay counts them

std::string withoutSuffix(const std::string& name) {
    constexpr std::string_view kSuffix = "_anim";
    return name.ends_with(kSuffix) ? name.substr(0, name.size() - kSuffix.size()) : name;
}

// The scene's animations cut from one to the next without fading.
void startClip(SimObject& object, const std::string& name, double startMs, float lengthMs, bool flipped) {
    if (object.isPerson()) {
        PlayingOverlay clip;
        clip.name = name;
        clip.startMs = startMs;
        clip.lengthMs = lengthMs;
        clip.flipped = flipped;
        clip.priority = kActorOverlayPriority;
        clip.blendsIn = clip.blendsOut = false;
        clip.blendInMs = clip.blendOutMs = 0.0f;
        clip.category = content::animation_category::kNormal;
        object.overlays.push_back(std::move(clip));
        return;
    }
    PlayingAnimation clip;
    clip.name = name;
    clip.startMs = startMs;
    clip.lengthMs = lengthMs;
    clip.flipped = flipped;
    clip.layer = kActorLayer;
    clip.fades = true;
    clip.blendsIn = clip.blendsOut = false;
    clip.category = content::animation_category::kNormal;
    if (object.animation) {
        object.ending = std::move(object.animation);
    }
    object.animation = std::move(clip);
}

// An object's clip of a scene is over once it has played. The object keeps its last pose until another
// clip moves it, and a clip it was playing before the scene goes on.
void dropPlayedClips(World& world, double nowMs) {
    std::erase_if(world.cutsceneClips(), [&](std::int16_t id) {
        SimObject* object = world.find(id);
        if (object == nullptr || object->isPerson() || !object->animation || object->animation->layer != kActorLayer) {
            return true;
        }
        if (!object->animation->finished(nowMs)) {
            return false;
        }
        if (object->ending && !object->ending->finished(nowMs)) {
            object->loseClip(object->animation);
            object->animation = std::move(object->ending);
            object->ending.reset();
        } else {
            object->loseClip(object->ending);
            object->loseClip(object->animation);
        }
        return true;
    });
}

} // namespace

bool Cutscene::has(std::int16_t object) const {
    return object != 0 && std::any_of(actors.begin(), actors.end(), [&](const Actor& a) { return a.object == object; });
}

bool Cutscene::shows(std::int16_t object) const {
    return has(object) || std::find(carried.begin(), carried.end(), object) != carried.end();
}

bool Cutscene::hides(const SimObject& object) const {
    constexpr std::uint32_t kPlumbBob = 0xF37E5AE0, kOverheadMeter = 0x0CBBE10E;
    const std::uint32_t type = object.definition.guid();
    return playing && !solidObjects && (type == kPlumbBob || type == kOverheadMeter) && !shows(object.id);
}

void stepCutscene(World& world, double nowMs) {
    if (!world.cutscene()) {
        dropPlayedClips(world, nowMs);
        return;
    }
    Cutscene& cutscene = *world.cutscene();
    if (!cutscene.playing) {
        // Dialogs wait for a loaded scene. One whose Sims are all gone would never start, and hold
        // them up for good.
        const bool anyLeft = std::any_of(cutscene.actors.begin(), cutscene.actors.end(),
                                         [&](const Cutscene::Actor& a) { return !a.created && world.find(a.object) != nullptr; });
        if (!anyLeft) {
            endCutscene(world);
        }
        return;
    }
    if (cutscene.camera.empty() || nowMs >= cutscene.camera.back().endMs) {
        endCutscene(world);
        return;
    }
    for (std::size_t i = 0; i < cutscene.actors.size(); ++i) {
        auto& actor = cutscene.actors[i];
        const auto& clips = cutscene.scene->actors[i].animations;
        while (actor.clipsStarted < clips.size() && actor.nextClipMs <= nowMs) {
            const std::string name = withoutSuffix(clips[actor.clipsStarted++]);
            const auto length = world.animationLengths() ? world.animationLengths()(name) : std::nullopt;
            SimObject* object = world.find(actor.object);
            if (!length || object == nullptr) {
                continue;
            }
            startClip(*object, name, actor.nextClipMs, *length, cutscene.flipped);
            actor.nextClipMs += *length;
        }
    }
}

void endCutscene(World& world) {
    if (!world.cutscene()) {
        return;
    }
    const std::vector<Cutscene::Actor> actors = std::move(world.cutscene()->actors);
    world.cutscene().reset();
    for (const auto& actor : actors) {
        if (!actor.created) {
            world.cutsceneClips().push_back(actor.object);
        }
        SimObject* prop = actor.created ? world.find(actor.object) : nullptr;
        // A freed id may have gone to another object.
        if (prop != nullptr && prop->definition.guid() == kCutsceneProp) {
            world.remove(*prop);
        }
    }
    dropPlayedClips(world, world.clockMs());
}

} // namespace ts2::sim
