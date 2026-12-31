#include "scene/sim_builder.hpp"

#include "scene/hair_swing.hpp"
#include "scene/newborn_face_shape.hpp"
#include "scene/object_lights.hpp"

#include <algorithm>

namespace ts2::scene {

std::shared_ptr<const Rig> RigLibrary::rig(const std::string& skeleton, float stretch, bool teenArms) {
    if (skeleton.empty()) {
        return nullptr;
    }
    auto& r = rigs_[{skeleton, stretch, teenArms}];
    if (!r) {
        Rig base = loadRig(assets_, skeleton);
        if (teenArms) {
            stretchTeenArms(base);
        }
        auto loaded = std::make_shared<Rig>(stretched(std::move(base), stretch));
        if (!loaded->nodes.empty()) {
            r = std::move(loaded);
        }
    }
    return r;
}

std::shared_ptr<const RigAnimation> RigLibrary::animation(const std::string& skeleton, float stretch, const std::string& name,
                                                          bool teenArms) {
    const auto r = rig(skeleton, stretch, teenArms);
    if (!r || name.empty()) {
        return nullptr;
    }
    auto& a = animations_[{skeleton, stretch, teenArms, name}];
    if (!a) {
        if (auto loaded = loadAnimation(assets_, name)) {
            a = std::make_shared<RigAnimation>(bindAnimation(*r, std::make_shared<anim::Animation>(std::move(*loaded))));
        }
    }
    return a;
}

void wearPartJoints(Rig& rig, const SimLook& look) {
    std::vector<const SimPart*> order;
    for (const auto& part : look.parts) {
        order.push_back(&part);
    }
    std::stable_sort(order.begin(), order.end(), [](const SimPart* a, const SimPart* b) { return a->part < b->part; });
    for (const auto* part : order) {
        adjustJoints(rig, part->jointAdjusts);
        wearTargetMorphs(rig, part->part, part->targetMorphs);
    }
    std::vector<HairJoint> hair;
    for (const auto* part : order) {
        hair.insert(hair.end(), part->hairJoints.begin(), part->hairJoints.end());
    }
    wearHair(rig, look.skeleton, hair);
}

namespace {

constexpr int kAdultYears = 19, kHeavyBody = 1;

}

std::vector<cobject::SavedBlend> bodyShapes(int age, int bodyFlags) {
    constexpr int kPregnant = 2, kHalfPregnant = 4;
    constexpr int kToddler = 2, kOldestAdult = 50;
    std::vector<cobject::SavedBlend> shapes;
    if (age <= kToddler) {
        return shapes;
    }
    const float heavy = bodyFlags & kHeavyBody ? 1.0f : 0.0f;
    shapes = {{"topmorphs", "fattop", heavy}, {"botmorphs", "fatbot", heavy}};
    if (age >= kAdultYears && age <= kOldestAdult) {
        const float weight = bodyFlags & kPregnant ? 1.0f : bodyFlags & kHalfPregnant ? 0.5f : 0.0f;
        shapes.push_back({"topmorphs", "pregtop", weight});
        shapes.push_back({"botmorphs", "pregbot", weight});
    }
    return shapes;
}

void shapeActor(Actor& actor, std::vector<cobject::SavedBlend> shapes) {
    actor.heldMorphs = std::move(shapes);
    if (!actor.rig || actor.rig->targetMorphs.empty() || actor.heldMorphs.empty()) {
        return;
    }
    auto shaped = std::make_shared<Rig>(*actor.rig);
    moveTargets(*shaped, actor.heldMorphs);
    const auto sameRest = [](const Rig::Node& a, const Rig::Node& b) { return a.translation == b.translation && a.rotation == b.rotation; };
    if (!std::ranges::equal(shaped->nodes, actor.rig->nodes, sameRest)) {
        actor.rig = std::move(shaped);
    }
}

Actor buildSim(SceneBuilder& builder, RigLibrary& rigs, const SimLook& look, const Transform& at, int level,
               const std::string& name, const std::string& animation, std::vector<Transform>& world) {
    Actor actor;
    actor.place = at;
    actor.age = look.age;
    actor.gender = look.gender;
    actor.species = look.species;
    for (const std::uint32_t kind : {kBottomPart, kBodyPart}) {
        for (const SimPart& part : look.parts) {
            if (actor.shoe == 0 && part.part == kind) {
                actor.shoe = part.shoe;
            }
        }
    }
    // The game gives teen humans' upper arms the body stretch (age 4, species 1).
    const bool teenArms = look.age == kTeenAge && look.species == 1;
    actor.rig = rigs.rig(look.skeleton, look.stretch, teenArms);
    actor.animation = rigs.animation(look.skeleton, look.stretch, animation, teenArms);
    if (actor.rig && std::any_of(look.parts.begin(), look.parts.end(), [](const SimPart& p) { return !p.jointAdjusts.empty() || !p.hairJoints.empty() || !p.targetMorphs.empty(); })) {
        auto own = std::make_shared<Rig>(*actor.rig);
        wearPartJoints(*own, look);
        actor.rig = std::move(own);
    }
    if (look.fat) {
        shapeActor(actor, bodyShapes(kAdultYears, kHeavyBody));
    }
    if (actor.rig) {
        poseRig(*actor.rig, actor.animation.get(), 0, world);
    }
    Assets& assets = builder.assets();
    // Clothes are drawn over the Sim's skin (its uncovered arms, hands, neck).
    const auto composites = clothesComposites(builder, assets, look);
    struct StandInGuard {
        SceneBuilder& builder;
        ~StandInGuard() { builder.setFaceStandIn({}); }
    } const guard{builder};
    for (std::size_t index = 0; index < look.parts.size(); ++index) {
        const SimPart& part = look.parts[index];
        builder.setFaceStandIn(part.part == kFacePart ? [&] { return standInFaceTexture(assets, look.age, look.gender, look.species); }
                                                      : std::function<std::string()>());
        auto overrides = part.overrides;
        if (part.part == kHairPart) {
            // A hair's scalp (its SimSkin materials) is drawn over the Sim's bald head.
            for (auto& o : overrides) {
                if (o.material != look.skinHair) {
                    o.material = hairOverScalp(builder, assets, look, o.material);
                }
            }
        } else if (part.part == kFacePart) {
            for (auto& o : overrides) {
                o.material = faceWithOverlays(builder, look, o.material);
            }
        } else {
            for (std::size_t j = 0; j < overrides.size(); ++j) {
                if (const auto it = composites.find({index, j}); it != composites.end()) {
                    overrides[j].material = it->second;
                }
            }
        }
        const scenegraph::Link* modelKey = part.modelKey ? &*part.modelKey : nullptr;
        const bool hair = part.part == kHairPart;
        const int mesh = actor.rig ? builder.skinnedModel(part.model, overrides, part.meshEdit.get(), modelKey, hair)
                                   : builder.model(part.model, overrides, part.meshEdit.get(), modelKey, hair);
        const std::size_t instance = builder.scene().instances.size();
        auto* placed = builder.place(mesh, name + " " + part.model, at, Part::Object, level);
        if (placed) {
            // Whether the game tests Sims against the buildings' shadow is not known yet, so they keep
            // all of the sun unless lights follow their type.
            placed->sunTest = objectlights::lightsByType() ? SunTest::Standing : SunTest::Never;
            placed->lightGroup = LightGroup::Sims;
            placed->alienSkin = alienSkin(look.skinTone);
        }
        if (placed && actor.rig && !builder.scene().meshes[static_cast<std::size_t>(mesh)].skin.empty()) {
            actor.skinned.push_back({instance, skinNodes(builder.scene().meshes[static_cast<std::size_t>(mesh)], *actor.rig), part.part});
        }
    }
    return actor;
}

} // namespace ts2::scene
