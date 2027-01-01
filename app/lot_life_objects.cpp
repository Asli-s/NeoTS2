// The lot's objects as scripts move, create, remove, animate and light them.
#include "lot_life.hpp"
#include "lot_life_clips.hpp"
#include "sale_look.hpp"

#include "diag/log.hpp"
#include "scene/clock_hands.hpp"
#include "scene/ground_holes.hpp"
#include "scene/limb_ik.hpp"
#include "scene/lot_parts.hpp"
#include "scene/lot_scene.hpp"
#include "scene/view.hpp"
#include "scene/object_lights.hpp"
#include "scene/object_shadow_picture.hpp"
#include "scene/object_sun.hpp"
#include "scene/portrait.hpp"
#include "sim/object_model.hpp"
#include "sim/recolour_rows.hpp"
#include "sim/stored_objects.hpp"

#include <algorithm>
#include <bit>
#include <climits>
#include <cmath>
#include <format>
#include <iterator>
#include <ranges>
#include <utility>

namespace app {

namespace {

// Whether a drawn clip, named by its resource ("<name>_anim"), is the clip `name` plays.
bool isClip(const ts2::scene::Actor::Clip& clip, const std::string& name) {
    if (!clip.animation || !clip.animation->animation) {
        return false;
    }
    const std::string drawn = ts2::scene::lower(clip.animation->animation->name), played = ts2::scene::lower(name);
    return drawn == played || drawn == played + "_anim";
}

// Object data 1, 2 and 3: an object's facing, the object it is held by and its slot there. 0x0D is
// its wall placement and 0x2A its placement flags.
constexpr std::size_t kDirectionField = 1, kContainerField = 2, kSlotField = 3, kWallPlacementField = 0x0D, kPlacementField = 0x2A;
constexpr std::size_t kShadowTypeField = 0x44;

// What the game reads from an object to choose its shadow (see objectshadow), as the lot scene reads
// it for the lot's own objects.
ts2::scene::objectshadow::Facts shadowFacts(const ts2::sim::SimObject& o, const std::string& model, int mesh,
                                            const ts2::scene::Scene& scene) {
    ts2::scene::objectshadow::Facts f;
    f.type = o.definition.field(ts2::objd::field::kType);
    f.data8 = o.data[8];
    f.data13 = o.data[0x0D];
    f.data68 = o.data[kShadowTypeField];
    f.data42 = o.data[0x2A];
    if (mesh >= 0 && static_cast<std::size_t>(mesh) < scene.meshes.size()) {
        const auto& primitives = scene.meshes[static_cast<std::size_t>(mesh)].primitives;
        f.drawable = !primitives.empty() && ts2::scene::lower(model) != "nullmodel";
        f.hasShadowGroups = std::ranges::any_of(primitives, [](const ts2::scene::Primitive& p) {
            return ts2::scene::objectshadow::isShadowGroup(p.group);
        });
    }
    return f;
}

// The model a created object is drawn with (see createdModelName). An extra tile of a multi-tile
// object draws none, as on a saved lot: its lead draws the whole model.
std::string modelName(ts2::scene::Assets& assets, const ts2::sim::SimObject& object) {
    constexpr std::uint32_t kModelNames = 0x85;
    const std::int16_t lead = object.data[ts2::sim::kLeadTileField];
    if (object.definition.field(ts2::objd::field::kMultiTileMasterId) != 0 && lead > 0 && lead != object.id) {
        return {};
    }
    return ts2::sim::createdModelName(object, [&](std::size_t row) { return assets.objectString(object.group, kModelNames, row); });
}

// The groups scripts last gave a material that shows (Change Material), as overrides by group name.
// A group whose last material is a Null one stays hidden. A model leaves out the groups its shape gives
// a Null material, as nothing would draw them, so these overrides build them into it: a skill meter's
// tube is all Null until its script sets the skill's materials. A material no file has shows no group.
std::vector<ts2::scenegraph::MaterialOverride> shownGroups(const ts2::sim::SimObject& o, ObjectMaterials& materials, ts2::scene::Scene& scene) {
    std::vector<ts2::scenegraph::MaterialOverride> out;
    for (const auto& change : o.materialChanges) {
        if (change.group.empty()) {
            continue;
        }
        const std::string group = ts2::scene::lower(change.group);
        std::erase_if(out, [&](const ts2::scenegraph::MaterialOverride& m) { return m.group == group; });
        if (!materials.drawsNothing(change.material) && materials.material(change.material, scene) >= 0) {
            out.push_back({change.material, group});
        }
    }
    return out;
}

// Whether a script showed a group `mesh` has no primitive for (see shownGroups).
bool lacksShownGroup(const ts2::sim::SimObject& o, ObjectMaterials& materials, ts2::scene::Scene& scene, int mesh) {
    const auto shown = shownGroups(o, materials, scene);
    if (shown.empty()) {
        return false;
    }
    if (mesh < 0 || static_cast<std::size_t>(mesh) >= scene.meshes.size()) {
        return true;
    }
    const auto& primitives = scene.meshes[static_cast<std::size_t>(mesh)].primitives;
    return std::ranges::any_of(shown, [&](const ts2::scenegraph::MaterialOverride& m) {
        return std::ranges::none_of(primitives, [&](const ts2::scene::Primitive& p) { return p.group == m.group; });
    });
}

// Lays the shape the last lost clip with one left under the object's other clips, as the game keeps a
// morph's last weight. Pastries served whole stay whole as a pose of their own lays the plate flat.
void keepLostShape(ts2::scene::Actor& actor, const ts2::sim::SimObject& object, ts2::scene::AnimationLibrary& animations) {
    // Under the layer of a clip kept for its morphs only, so any other clip's shape counts first.
    constexpr int kLostShapeLayer = -3;
    for (const auto& gone : std::views::reverse(object.goneClips)) {
        if (!std::isfinite(gone.lengthMs)) {
            continue;
        }
        auto bound = animations.bound(actor.rig, gone.name, gone.flipped);
        if (!bound || !bound->animation || bound->animation->morphTargets.empty()) {
            continue;
        }
        auto& kept = actor.clips.emplace_back();
        kept.animation = std::move(bound);
        kept.layer = kLostShapeLayer;
        kept.start = gone.startMs / 1000.0;
        kept.end = kept.start;
        kept.fadeIn = kept.fadeOut = false;
        kept.atMs = clipMs(gone, kept.animation->animation->duration, gone.startMs + gone.lengthMs);
        return;
    }
}

} // namespace

// An object a script moved goes where the simulation has it: into a Sim's hand (where the Sim's pose
// carries it), onto another object's slot, or onto its storey's floor, facing its direction. One a
// script removed is no longer drawn. Objects that haven't moved keep the place the lot gave them.
// An object in a slot hangs under its container, as the game attaches it, so it moves whenever the
// container does: a bowl taken off the counter takes its food along.
void LotLife::placeObjects(ts2::scene::Scene& scene) {
    // Containers nest (food in a bowl on a counter), so what is in an object placed in one pass is
    // placed again in the next, from where its container is now.
    constexpr int kMaxNesting = 8;
    std::set<std::uint32_t> movedContainers;
    for (int pass = 0; pass <= kMaxNesting; ++pass) {
        std::set<std::uint32_t> placedNow;
        placeObjectsOnce(scene, movedContainers, pass == 0, placedNow);
        if (placedNow.empty()) {
            break;
        }
        movedContainers = std::move(placedNow);
    }
}

void LotLife::placeObjectsOnce(ts2::scene::Scene& scene, const std::set<std::uint32_t>& movedContainers, bool firstPass,
                               std::set<std::uint32_t>& placedNow) {
    for (const auto& placed : scene.placedObjects) {
        if (placed.object > static_cast<std::uint32_t>(INT16_MAX) || placed.instance >= scene.instances.size()) {
            continue;
        }
        // An object the lot keeps until it unloads is still drawn, but not one Buy mode's hand sold or
        // one kept for an inventory's archive.
        const auto* object = sim_->world().findIncludingRemoved(static_cast<std::int16_t>(placed.object));
        ObjectPlace now;
        if (object == nullptr || object->isPerson() || (object->removed && (!object->keptUntilUnload || object->keptForArchive)) ||
            handSold_.contains(object->id)) {
            now.gone = true;
        } else {
            now = {object->x, object->y, object->level, object->data[kDirectionField], ts2::sim::slotHolder(sim_->world(), *object),
                   object->data[kSlotField], false, object->drawnOffset, object->hangHeight, object->elevation};
        }
        if (placed.object >= objectPlaces_.size()) {
            objectPlaces_.resize(std::size_t{placed.object} + 1);
        }
        KnownPlace& last = objectPlaces_[placed.object];
        const bool containerMoved = !now.gone && now.container > 0 && movedContainers.contains(static_cast<std::uint32_t>(now.container));
        const std::uint32_t materials = object != nullptr ? object->materialVersion : 0;
        const bool rugRecoloured = last.materials != materials && object != nullptr && object->definition.field(ts2::objd::field::kType) == ts2::scene::kRugType;
        const bool selfMoved = firstPass && last.known && (last.again || rugRecoloured || !(last.place == now));
        holesDue_ = holesDue_ || selfMoved || !last.known;
        if (!selfMoved && !containerMoved) {
            if (firstPass) {
                last = {now, true, false, materials};
            }
            continue;
        }
        last.place = now;
        last.again = false;
        last.materials = materials;
        placedNow.insert(placed.object);
        for (auto& actor : scene.actors) {
            std::erase_if(actor.held, [&](const ts2::scene::Actor::Held& h) { return h.instance == placed.instance; });
        }
        ts2::scene::Transform place;
        if (now.gone) {
            place.m.fill(0.0f);
        } else if (now.container > 0) {
            // An object in something a Sim holds hangs at the bone of the Sim's slot the outermost holder
            // is in, from there at each holder's slot: food sits in the bowl in the hand. A holder with
            // no model (the head slots holder the plumbob sits in) or a slot with no bone adds nothing.
            constexpr int kMaxDepth = 8;
            std::int16_t holderId = now.container, holderSlot = now.slot;
            ts2::scene::Transform offset = slotOffsetOf(now.offset);
            auto holder = scene.actors.end();
            for (int depth = 0; depth <= kMaxDepth; ++depth) {
                holder = std::find_if(scene.actors.begin(), scene.actors.end(),
                                      [&](const ts2::scene::Actor& a) { return a.object == static_cast<std::uint32_t>(holderId); });
                const auto* outer = sim_->world().find(holderId);
                if (holder != scene.actors.end() || outer == nullptr || outer->removed || outer->isPerson() || outer->data[kContainerField] <= 0) {
                    break;
                }
                const auto drawn = std::find_if(scene.placedObjects.begin(), scene.placedObjects.end(),
                                                [&](const ts2::scene::PlacedObject& p) { return p.object == static_cast<std::uint32_t>(holderId); });
                const auto at = static_cast<std::size_t>(holderSlot);
                if (drawn != scene.placedObjects.end() && holderSlot >= 0 && at < drawn->slots.size() && drawn->slots[at]) {
                    offset = *drawn->slots[at] * offset;
                }
                offset = slotOffsetOf(outer->drawnOffset) * offset;
                holderSlot = outer->data[kSlotField];
                holderId = outer->data[kContainerField];
            }
            if (holder != scene.actors.end()) {
                const auto at = static_cast<std::size_t>(holderSlot);
                holder->held.push_back({placed.instance, at < holder->slotNodes.size() ? holder->slotNodes[at] : -1, offset});
                // What a Sim holds takes the lights of the room the Sim stands in, as the Sim does.
                if (const auto* sim = sim_->world().find(static_cast<std::int16_t>(holder->object))) {
                    relight(scene, placed.instance, holder->lotFrame.rigidInverse() * holder->place, sim->level - 1);
                }
                continue;
            }
            const auto container = std::find_if(scene.placedObjects.begin(), scene.placedObjects.end(),
                                                [&](const ts2::scene::PlacedObject& c) { return c.object == static_cast<std::uint32_t>(now.container); });
            if (container != scene.placedObjects.end() && container->instance < scene.instances.size()) {
                auto inSlot = slotPlace(*container, static_cast<std::size_t>(now.slot), scene);
                if (!inSlot && now.slot >= 0) {
                    inSlot = partSlot(now.container, static_cast<std::size_t>(now.slot), scene);
                }
                place = inSlot.value_or(standingPlace(*container, scene)) * slotOffsetOf(now.offset);
            } else if (const auto onPart = now.slot >= 0 ? partSlot(now.container, static_cast<std::size_t>(now.slot), scene) : std::nullopt) {
                place = *onPart * slotOffsetOf(now.offset);
            } else {
                continue;
            }
        } else if (now.x == ts2::sim::kOffLot || now.y == ts2::sim::kOffLot) {
            // Out of the world (Find Location For mode 1): not drawn, as the game shows nothing of the
            // trash a Sim takes out of the hand as it changes into a trash bag.
            place.m.fill(0.0f);
        } else if (!scene.floorHeight) {
            continue;
        } else {
            const float x = static_cast<float>(now.y) / 65536.0f;  // the lot's x and y are the position's y and x
            const float y = static_cast<float>(now.x) / 65536.0f;
            const float post = sim_->fencePostLift(*object);
            const float z = object->staircase >= 0 ? object->stairHeight
                            : (scene.objectHeight ? scene.objectHeight(now.level, x, y, now.direction, object->data[kWallPlacementField], object->data[kPlacementField])
                                                  : scene.floorHeight(now.level, x, y)) +
                                  sim_->standingRise(*object, now.level, x, y) +
                                  (post > 0 ? post : now.elevation);
            const auto stands = ts2::scene::Transform::at(x, y, z, ts2::sim::compassHeading(now.direction));
            place = placed.lotFrame * ts2::scene::movedOnLot(stands, now.offset.x, now.offset.y, now.offset.height, now.offset.turn);
        }
        if (!now.gone) {
            // An object in a slot is on its container's storey, as the simulation keeps it.
            scene.instances[placed.instance].level = scene.groundLevel + now.level - 1;
        }
        scene.instances[placed.instance].transform = place;
        clipBases_.erase(placed.instance);
        moved_.emplace_back(placed.instance, place);
        relight(scene, placed.instance, placed.lotFrame.rigidInverse() * place, now.level - 1);
        if (!now.gone && now.container <= 0 && object != nullptr) {
            relayRug(scene, placed, *object, placed.lotFrame.rigidInverse() * place);
        }
        // In a container not placed yet (a tray made in the same step as its food), it has no place to
        // choose its shadow from, so it chooses once the container is placed.
        const bool hasPlace = std::any_of(place.m.begin(), place.m.begin() + 11, [](float v) { return v != 0.0f; });
        if (!now.gone && hasPlace) {
            shadePlaced(scene, placed.instance, placed.lotFrame.rigidInverse() * place, now.direction);
        }
        if (!now.gone && hasPlace) {
            layWallShadows(scene, placed.instance, placed.lotFrame.rigidInverse() * place);
        }
    }
}

const LotLife::HoleNames& LotLife::holeNames(const std::string& model) {
    constexpr std::uint32_t kResourceNode = 0xE519C933;
    auto [found, added] = holeNames_.try_emplace(model);
    if (!added) {
        return found->second;
    }
    try {
        if (const auto node = assets_.byName(kResourceNode, model + "_cres")) {
            for (const auto& list : ts2::scenegraph::parseDataLists(*node)) {
                // The value is the name of the list's first item.
                if (list.items.empty()) {
                    continue;
                }
                if (list.name == "objectCutout") {
                    found->second.mask = list.items.front().name;
                } else if (list.name == "cutoutSubset") {
                    found->second.group = list.items.front().name;
                }
            }
        }
    } catch (const std::exception&) {
        found->second = {};  // a broken model cuts nothing
    }
    return found->second;
}

void LotLife::cutHoles(ts2::scene::Scene& scene) {
    if (!std::exchange(holesDue_, false)) {
        return;
    }
    decltype(cutting_) cutting;
    for (const auto& placed : scene.placedObjects) {
        const auto* object = placed.object <= static_cast<std::uint32_t>(INT16_MAX) ? sim_->world().find(static_cast<std::int16_t>(placed.object)) : nullptr;
        if (object == nullptr || object->removed || object->isPerson() || handSold_.contains(object->id) || object->data[kContainerField] <= 0) {
            continue;
        }
        const std::string& mask = holeNames(placed.model).mask;
        const std::int16_t container = object->data[kContainerField];
        const auto in = mask.empty() ? scene.placedObjects.end()
                                     : std::ranges::find(scene.placedObjects, static_cast<std::uint32_t>(container), &ts2::scene::PlacedObject::object);
        if (in == scene.placedObjects.end()) {
            continue;
        }
        if (const std::string& group = holeNames(in->model).group; !group.empty()) {
            cutting[object->id] = {container, group};
            cutHole(scene, container, group, mask);
        }
    }
    for (const auto& [object, cut] : cutting_) {
        if (std::ranges::none_of(cutting, [&cut](const auto& now) { return now.second.first == cut.first; })) {
            cutHole(scene, cut.first, cut.second, "0");
        }
    }
    cutting_ = std::move(cutting);
}

void LotLife::cutHole(const ts2::scene::Scene& scene, std::int16_t container, const std::string& groupName, const std::string& mask) {
    using ts2::scene::lower;
    auto* object = sim_->world().find(container);
    const auto placed = std::ranges::find(scene.placedObjects, static_cast<std::uint32_t>(container), &ts2::scene::PlacedObject::object);
    if (object == nullptr || object->removed || placed == scene.placedObjects.end() || placed->instance >= scene.instances.size()) {
        return;
    }
    const std::string group = lower(groupName);
    const int mesh = scene.instances[placed->instance].mesh;
    if (mesh < 0 || static_cast<std::size_t>(mesh) >= scene.meshes.size()) {
        return;
    }
    std::string shown;
    for (const auto& p : scene.meshes[static_cast<std::size_t>(mesh)].primitives) {
        if (p.group == group && p.material >= 0 && static_cast<std::size_t>(p.material) < scene.materials.size()) {
            shown = scene.materials[static_cast<std::size_t>(p.material)].name;
            break;
        }
    }
    if (shown.empty()) {
        return;
    }
    const std::string ending = "-cutout-" + lower(mask);
    const auto cut = std::ranges::find_if(object->holes, [&](const auto& h) { return lower(h.group) == group; });
    if (lower(cut != object->holes.end() ? cut->material : shown).ends_with(ending)) {
        return;
    }
    for (const auto& change : object->materialChanges) {
        if ((change.group.empty() || lower(change.group) == group) && !objectMaterials().drawsNothing(change.material)) {
            shown = change.material;
        }
    }
    shown.resize(std::min(shown.size(), lower(shown).find("-cutout-")));
    ts2::sim::cutHole(*object, {groupName, shown + ending});
}

// Finds which of an object's wall shadow groups have a wall behind them where it stands now.
void LotLife::layWallShadows(ts2::scene::Scene& scene, std::size_t index, const ts2::scene::Transform& inLot) {
    auto& instance = scene.instances[index];
    if (!scene.lotWalls || instance.mesh < 0 || static_cast<std::size_t>(instance.mesh) >= scene.meshes.size()) {
        return;
    }
    instance.wallShadows = ts2::scene::wallShadowsAt(scene.meshes[static_cast<std::size_t>(instance.mesh)], inLot, instance.level, *scene.lotWalls);
}

// BUGFIX: a cutscene keeps its props far below its first Sim until their shots, such as the UFOs of an
// abduction. The ground hides them, but not when the Sim stands on a roof.
bool LotLife::waitsBelow(const ts2::sim::SimObject& object) {
    constexpr float kStorey = 3.0f;
    const auto clip = object.definition.guid() == ts2::sim::kCutsceneProp && object.animation ? animations_.find(object.animation->name) : nullptr;
    if (!clip) {
        return false;
    }
    const float ms = clipMs(*object.animation, clip->duration, drawnMs());
    return std::ranges::any_of(clip->channels, [&](const ts2::anim::Channel& c) {
        return c.kind() == ts2::anim::ChannelKind::Translation && c.components.size() == 3 && ts2::scene::lower(c.name) == "root_trans" &&
               c.components[2].sample(ms) < -kStorey;
    });
}

// Models go as scripts hide them and come back as scripts show them (see modelHidden). Whether what
// a hidden Sim holds goes with it is not known yet, so each object answers for its own model.
void LotLife::hideModels(ts2::scene::Scene& scene) {
    const auto& world = sim_->world();
    const auto hiddenId = [&](std::uint32_t id) {
        const auto* object = id <= static_cast<std::uint32_t>(INT16_MAX) ? world.find(static_cast<std::int16_t>(id)) : nullptr;
        return object != nullptr && (ts2::sim::modelHidden(*object) || ts2::sim::fadedOut(*object) || (world.cutscene() && world.cutscene()->hides(*object)) || waitsBelow(*object) ||
                                     (hidingUnder_ && ts2::sim::hiddenUnderCover(world, *object, *hidingUnder_)));
    };
    const auto hide = [&](std::size_t index, bool hidden) {
        if (index < scene.instances.size() && scene.instances[index].hidden != hidden) {
            scene.instances[index].hidden = hidden;
            shownChanged_ = true;
        }
    };
    for (const auto& placed : scene.placedObjects) {
        hide(placed.instance, hiddenId(placed.object));
    }
    // A Sim sold in Buy mode is kept for undo until the mode ends, and isn't drawn meanwhile.
    const auto sold = [&](std::uint32_t id) {
        const auto* object = id <= static_cast<std::uint32_t>(INT16_MAX) ? world.findIncludingRemoved(static_cast<std::int16_t>(id)) : nullptr;
        return object != nullptr && object->removed && object->keptUntilUnload;
    };
    for (const auto& actor : scene.actors) {
        const bool hidden = hiddenId(actor.object) || sold(actor.object);
        for (const auto& part : actor.skinned) {
            hide(part.instance, hidden);
        }
    }
}

// An object's shadow, chosen where it was just placed out of a Sim's hands, as a lot object's is
// where the lot has it: its shadow groups indoors or its sun picture outdoors, as it asks. `inLot`
// is its place in the lot's own frame, which the lot's rooms and floors are in.
void LotLife::shadePlaced(ts2::scene::Scene& scene, std::size_t index, const ts2::scene::Transform& inLot, std::int16_t direction) {
    using namespace ts2::scene;
    auto& instance = scene.instances[index];
    const auto asked = objectshadow::requested(instance.shadowFacts);
    const int storey = objectlights::lightStorey(scene.floorHeight, inLot, instance.level - scene.groundLevel);
    const bool outdoors = scene.roomAt && scene.roomAt(storey, inLot.m[3], inLot.m[7]) == 0;
    instance.shadow = objectshadow::resolved(asked, outdoors, instance.shadowFacts);
    if (asked == objectshadow::Kind::Sun || asked == objectshadow::Kind::Live) {
        if (instance.shadowMesh < 0) {
            // One a Sim just let go of may still be drawn skinned, and only a still mesh casts a picture.
            const auto worn = onHolders_.find(index);
            instance.shadowMesh = worn != onHolders_.end() && worn->second.first == instance.mesh ? worn->second.second : instance.mesh;
        }
        instance.shadowFacing = static_cast<std::uint8_t>((2 - direction) & 7);
    }
    // A shadow it had before a Sim took it gives way to this one.
    heldShadows_.erase(index);
    shaded_.push_back(index);
}

void LotLife::shadeChanged(ts2::scene::Scene& scene) {
    for (const auto& placed : scene.placedObjects) {
        if (placed.instance >= scene.instances.size() || placed.object > static_cast<std::uint32_t>(INT16_MAX) || heldNow_.contains(placed.instance)) {
            continue;
        }
        const auto* object = sim_->world().find(static_cast<std::int16_t>(placed.object));
        auto& instance = scene.instances[placed.instance];
        if (object == nullptr || object->removed || object->data[kShadowTypeField] == instance.shadowFacts.data68) {
            continue;
        }
        instance.shadowFacts.data68 = object->data[kShadowTypeField];
        shadePlaced(scene, placed.instance, placed.lotFrame.rigidInverse() * instance.transform, object->data[kDirectionField]);
    }
}

// Objects' sun pictures follow them as they move, show, hide or go, as in the original. A picture
// is shared by every object of a model and facing, so only one not seen before is drawn.
void LotLife::layObjectShadows(ts2::scene::Scene& scene) {
    using namespace ts2::scene::objectshadow;
    if (!scene.objectShadows) {
        return;
    }
    const auto casts = [&](std::size_t index) {
        return (index < scene.instances.size() && scene.instances[index].shadow == Kind::Sun) ||
               std::ranges::any_of(scene.objectShadows->places, [&](const Place& p) { return p.instance == index; });
    };
    if (shownChanged_ || std::ranges::any_of(moved_, [&](const auto& m) { return casts(m.first); }) ||
        std::ranges::any_of(shaded_, casts) || std::ranges::any_of(changedInstances_, casts)) {
        scene.objectShadows = std::make_shared<const Layout>(laidAgain(scene, *scene.objectShadows));
    }
}

// Lays a placed or moved rug again on the floor and in the light where it stands (see scene::layRug).
// The first laying adds a mesh of its own, later ones write over it. One in the hand isn't laid.
void LotLife::relayRug(ts2::scene::Scene& scene, const ts2::scene::PlacedObject& placed, const ts2::sim::SimObject& object,
                       const ts2::scene::Transform& inLot) {
    if (object.definition.field(ts2::objd::field::kType) != ts2::scene::kRugType || placed.model.empty() ||
        placed.instance >= scene.instances.size()) {
        return;
    }
    auto& parts = rugParts_[placed.instance];
    if (parts.object != placed.object || parts.model != placed.model) {
        parts = {placed.object, placed.model};
        parts.own = objectMaterials_.model(placed.model, placed.overrides, scene);
        parts.texinfo = objectMaterials_.model(placed.model + "texinfo", placed.overrides, scene);
    }
    if (parts.texinfo < 0) {
        return;
    }
    auto& instance = scene.instances[placed.instance];
    // A laid rug's own mesh is its texinfo model's name plus " rug". The own model's mesh is shared.
    if (instance.mesh >= 0 && static_cast<std::size_t>(instance.mesh) < scene.meshes.size() && instance.mesh != parts.own &&
        scene.meshes[static_cast<std::size_t>(instance.mesh)].name.ends_with(" rug")) {
        parts.laid = instance.mesh;
    }
    if (handHeldParts_.contains(object.id) && parts.own >= 0) {
        if (instance.mesh != parts.own) {
            ts2::scene::liftRug(instance, parts.own);
            objectMaterials_.showAgain(object.id);
            changedInstances_.push_back(placed.instance);
        }
        return;
    }
    const bool laid = parts.laid >= 0;
    if (laid) {
        instance.mesh = parts.laid;
    }
    const int texture = objectMaterials_.firstMaterial(object, parts.own, placed.overrides, scene);
    if (!ts2::scene::layRug(scene, instance, parts.texinfo, texture, parts.own, inLot, laid, ts2::scene::showsOwnColor(object.definition))) {
        return;
    }
    if (laid) {
        changedMeshes_.push_back(static_cast<std::size_t>(instance.mesh));
    }
    changedInstances_.push_back(placed.instance);
}

// Where container slot `slot` of a multi-tile part without a model of its own holds what is in it (a
// plate on the far end of a dining table, a chair at a card table): at the bone of the part's slot in
// its lead's model, as the lead draws the whole object. None for other objects, and when the lead's
// model has no such bone. A part bought since the lot opened is among the placed objects even so.
std::optional<ts2::scene::Transform> LotLife::partSlot(std::int16_t part, std::size_t slot, const ts2::scene::Scene& scene) {
    const auto* object = sim_->world().find(part);
    if (object == nullptr || object->data[ts2::sim::kLeadTileField] == part) {
        return std::nullopt;
    }
    const auto lead = std::find_if(scene.placedObjects.begin(), scene.placedObjects.end(), [&](const ts2::scene::PlacedObject& p) {
        return p.object == static_cast<std::uint32_t>(object->data[ts2::sim::kLeadTileField]);
    });
    if (lead == scene.placedObjects.end() || lead->model.empty() || lead->instance >= scene.instances.size()) {
        return std::nullopt;
    }
    const auto key = std::pair<std::int16_t, std::size_t>(part, slot);
    auto [it, first] = partSlots_.try_emplace(key);
    if (first) {
        const std::string bone = assets_.slotBone(object->definition.guid(), slot);
        const auto rig = bone.empty() ? nullptr : objectMaterials_.objectRig(lead->model, lead->savedJoints);
        const int node = rig ? rig->find(ts2::scene::lower(bone)) : -1;
        if (node >= 0) {
            std::vector<ts2::scene::Transform> rest;
            ts2::scene::poseRig(*rig, nullptr, 0, rest);
            it->second = rest[static_cast<std::size_t>(node)];
        }
    }
    if (!it->second) {
        return std::nullopt;
    }
    return standingPlace(*lead, scene) * *it->second;
}

// Where a lot object's container slot `slot` is in the world, none when its model has no such bone.
// A slot hangs under bones of the object's own, which its clip poses: a dining chair's getting-in
// clip holds the seat still as the chair slides out and back, and one that leaves the chair out
// takes the seat out with it.
std::optional<ts2::scene::Transform> LotLife::slotPlace(const ts2::scene::PlacedObject& placed, std::size_t slot, const ts2::scene::Scene& scene,
                                                        const ts2::scene::Transform* drawnBase) {
    if (slot >= placed.slots.size() || !placed.slots[slot]) {
        return std::nullopt;
    }
    const auto& base = drawnBase != nullptr ? *drawnBase : standingPlace(placed, scene);
    // An object playing a clip carries its slots with the bones they sit at: a carpool's passenger
    // seat drives off with the car.
    const auto* object = placed.object <= static_cast<std::uint32_t>(INT16_MAX) ? sim_->world().find(static_cast<std::int16_t>(placed.object))
                                                                               : nullptr;
    // A podium's slot stands in the middle of the platform, so it turns on the spot with it.
    const auto turned = [&](const ts2::scene::Transform& at) {
        const float turn = object != nullptr ? platformTurn(*object) : 0.0f;
        return turn != 0 ? at * ts2::scene::Transform::at(0, 0, 0, turn) : at;
    };
    if (object != nullptr && !object->removed && object->animation) {
        const std::string bone = ts2::scene::lower(assets_.slotBone(object->definition.guid(), slot));
        const double nowMs = drawnMs();
        // The joints its clip leaves alone are where the object was last drawn with them.
        const std::vector<ts2::scene::HeldJoint>* heldJoints = nullptr;
        if (pose_ != nullptr) {
            if (const auto held = pose_->held.find(static_cast<std::uint32_t>(object->id)); held != pose_->held.end()) {
                heldJoints = &held->second;
            }
        }
        if (const auto posed = bone.empty() ? std::nullopt
                                            : objectMaterials_.jointPose(*object, nowMs, animations_, placed.model, bone, nullptr, heldJoints)) {
            return turned(base * *posed);
        }
    }
    return turned(base * *placed.slots[slot]);
}

std::optional<ts2::scene::Transform> LotLife::simSlotPlace(std::int16_t sim, std::size_t slot, const ts2::scene::Scene& scene) const {
    const auto posed = posedSim(sim, scene);
    if (!posed || slot >= posed->actor->slotNodes.size() || posed->actor->slotNodes[slot] < 0) {
        return std::nullopt;
    }
    const auto node = static_cast<std::size_t>(posed->actor->slotNodes[slot]);
    const auto place = pose_->drawnAt.find(posed->actor->object);
    if (place == pose_->drawnAt.end() || node >= posed->nodes->size()) {
        return std::nullopt;
    }
    return place->second * (*posed->nodes)[node];
}

std::optional<ts2::sim::World::SlotBonePlace> LotLife::slotBonePlace(const ts2::sim::SimObject& container, std::int16_t slot,
                                                                     ts2::scene::Scene& scene) {
    if (slot < 0 || !scene.floorHeight) {
        return std::nullopt;
    }
    placeObjects(scene);
    const auto index = static_cast<std::size_t>(slot);
    const auto placed = std::find_if(scene.placedObjects.begin(), scene.placedObjects.end(), [&](const ts2::scene::PlacedObject& p) {
        return p.object == static_cast<std::uint32_t>(container.id);
    });
    const bool drawn = placed != scene.placedObjects.end() && placed->instance < scene.instances.size();
    std::optional<ts2::scene::Transform> bone;
    if (container.isPerson()) {
        bone = simSlotPlace(container.id, index, scene);
    } else if (drawn && heldNow_.contains(placed->instance)) {
        if (pose_ == nullptr) {
            return std::nullopt;
        }
        // The last place given is the one it is drawn at.
        const auto held = std::find_if(pose_->places.rbegin(), pose_->places.rend(), [&](const auto& p) { return p.first == placed->instance; });
        if (held == pose_->places.rend()) {
            return std::nullopt;
        }
        bone = slotPlace(*placed, index, scene, &held->second);
    } else if (drawn) {
        bone = slotPlace(*placed, index, scene);
    }
    if (!bone && !container.isPerson()) {
        bone = partSlot(container.id, index, scene);
    }
    // One out of the world is drawn with an empty place.
    if (!bone || std::all_of(bone->m.begin(), bone->m.begin() + 3, [](float v) { return v == 0.0f; })) {
        return std::nullopt;
    }
    const ts2::scene::Transform inLot = lotFrame_.rigidInverse() * *bone;
    const float x = inLot.m[3], y = inLot.m[7];
    if (!(x >= 0 && x <= 256 && y >= 0 && y <= 256 && std::isfinite(inLot.m[11]))) {
        return std::nullopt;
    }
    ts2::sim::World::SlotBonePlace place;
    place.x = y;  // the lot's x and y are the position's y and x
    place.y = x;
    place.height = inLot.m[11] - scene.floorHeight(container.level, x, y);
    place.tilt = ts2::scene::turnOf(inLot * ts2::scene::Transform::at(0, 0, 0, -std::atan2(inLot.m[4], inLot.m[0])));
    return place;
}

// In radians, 0 for any object but Create a Sim's podium.
float LotLife::platformTurn(const ts2::sim::SimObject& object) {
    const auto& clip = object.animation;
    const auto id = static_cast<std::uint32_t>(object.id);
    auto it = platformTurns_.find(id);
    if (it == platformTurns_.end()) {
        if (!clip || ts2::scene::platformTurnSpeed(clip->name) == 0) {
            return 0;
        }
        it = platformTurns_.try_emplace(id).first;
    }
    if (clip) {
        it->second.follow(clip->name, clip->startMs, clip->lengthMs, clip->speed, drawnMs());
    }
    return it->second.radians;
}

// Where a lot object stands without its clip, which moves its model from there (see followClips).
const ts2::scene::Transform& LotLife::standingPlace(const ts2::scene::PlacedObject& placed, const ts2::scene::Scene& scene) const {
    const auto base = clipBases_.find(placed.instance);
    return base != clipBases_.end() ? base->second : scene.instances[placed.instance].transform;
}

// An object playing a clip (Animate Object) whose whole drawn model hangs under one joint moves
// with that joint, from where it stands: a dining chair sliding in under its table or out again.
// It keeps the clip's last pose once the clip has played.
void LotLife::followClips(ts2::scene::Scene& scene) {
    const double nowMs = drawnMs();
    for (auto& placed : scene.placedObjects) {
        if (placed.followJoint.empty() || placed.object > static_cast<std::uint32_t>(INT16_MAX) ||
            placed.instance >= scene.instances.size() || heldNow_.contains(placed.instance)) {
            continue;
        }
        const auto* object = sim_->world().find(static_cast<std::int16_t>(placed.object));
        if (object == nullptr || object->removed || !object->animation) {
            continue;
        }
        // One drawn skinned for its morphs is posed by animateObjects instead.
        if (std::any_of(scene.objectActors.begin(), scene.objectActors.end(), [&](const ts2::scene::Actor& a) { return a.object == placed.object; })) {
            continue;
        }
        const auto joint = objectMaterials_.jointPose(*object, nowMs, animations_, placed.model, placed.followJoint, &placed.bones);
        if (!joint) {
            continue;
        }
        auto& instance = scene.instances[placed.instance];
        const auto base = clipBases_.try_emplace(placed.instance, instance.transform).first;
        for (auto& bone : placed.bones) {
            bone.second = base->second * bone.second;
        }
        const ts2::scene::Transform place = base->second * *joint * placed.followRest.rigidInverse();
        if (place.m != instance.transform.m) {
            instance.transform = place;
            moved_.emplace_back(placed.instance, place);
        }
    }
}

// Any other object whose clips move its model is drawn skinned to the model's joints from its first
// clip on, as a Sim is: its own clip (Animate Object) and the overlays laid on it. A bed's covers
// fold back as a Sim gets in and a fridge's doors swing open. One a Sim holds hangs from the Sim's
// hand (see poseActors) while its clip moves its joints: a snack bag tips as the Sim eats.
void LotLife::animateObjects(ts2::scene::Scene& scene) {
    const double nowMs = drawnMs();
    for (const auto& placed : scene.placedObjects) {
        if (placed.model.empty() || placed.object > static_cast<std::uint32_t>(INT16_MAX) || placed.instance >= scene.instances.size()) {
            continue;
        }
        const auto* object = sim_->world().find(static_cast<std::int16_t>(placed.object));
        auto actor = std::find_if(scene.objectActors.begin(), scene.objectActors.end(),
                                  [&](const ts2::scene::Actor& a) { return a.object == placed.object; });
        // Only a skinned model draws morphs, so one the lot saved with a morph weighed (an eaten cake
        // slice, a wilted flower) is drawn skinned from the start.
        const bool savedMorphs = std::any_of(placed.savedBlends.begin(), placed.savedBlends.end(),
                                             [](const ts2::cobject::SavedBlend& b) { return std::isfinite(b.weight) && b.weight != 0; });
        // A model that hangs under one joint moves whole with it (see followClips), unless it has
        // morphs, which only a skinned model draws: a living chair's cushions dent as a Sim sits.
        if (!placed.followJoint.empty() && !heldNow_.contains(placed.instance) && actor == scene.objectActors.end()) {
            const bool playing = object != nullptr && (object->animation || !object->overlays.empty() || savedMorphs);
            const int mesh = playing ? objectMaterials_.skinnedModel(placed.model, placed.overrides, scene) : -1;
            if (mesh < 0 || scene.meshes[static_cast<std::size_t>(mesh)].morphs.empty()) {
                continue;
            }
        }
        // One a script removed is no longer drawn (placeObjects gave its instance no place).
        if (object == nullptr || object->removed || object->isPerson()) {
            if (actor != scene.objectActors.end()) {
                actor->place = scene.instances[placed.instance].transform;
                actor->clips.clear();
            }
            continue;
        }
        if (actor == scene.objectActors.end()) {
            if ((!object->animation && object->overlays.empty() && !savedMorphs) || unskinned_.contains(placed.object)) {
                continue;
            }
            // A model that is only a skeleton (the juggling marker) draws nothing but still moves what
            // hangs in its slots.
            const bool skeletonOnly = scene.instances[placed.instance].mesh < 0 && !placed.model.empty();
            const int mesh = skeletonOnly ? -1
                                          : objectMaterials_.withSnow(placed.model, objectMaterials_.skinnedModel(placed.model, placed.overrides, scene),
                                                                      objectMaterials_.sheltered(*object), scene);
            auto rig = mesh >= 0 || skeletonOnly ? objectMaterials_.objectRig(placed.model, placed.savedJoints) : nullptr;
            if (!rig || rig->nodes.empty()) {
                unskinned_.insert(placed.object);
                continue;
            }
            ts2::scene::Actor added;
            added.object = placed.object;
            added.instance = placed.instance;
            if (mesh >= 0) {
                added.skinned.push_back({placed.instance, ts2::scene::skinNodes(scene.meshes[static_cast<std::size_t>(mesh)], *rig)});
            }
            added.rig = std::move(rig);
            added.startMorphs = placed.savedBlends;
            const std::size_t slots = skeletonOnly ? assets_.containerSlotCount(object->definition.guid()) : placed.slots.size();
            for (std::size_t slot = 0; slot < slots; ++slot) {
                const std::string bone = ts2::scene::lower(assets_.slotBone(object->definition.guid(), slot));
                added.slotNodes.push_back(!bone.empty() ? added.rig->find(bone) : -1);
            }
            if (!skeletonOnly) {
                scene.instances[placed.instance].mesh = mesh;
            }
            changedInstances_.push_back(placed.instance);
            objectMaterials_.showAgain(object->id);
            scene.objectActors.push_back(std::move(added));
            actor = scene.objectActors.end() - 1;
        }
        actor->place = standingPlace(placed, scene);
        actor->jointTurn = platformTurn(*object);
        actor->turnedNode = actor->jointTurn != 0 ? actor->rig->find(std::string(ts2::scene::kPlatformJoint)) : -1;
        // The clip its latest replaced plays on under it while the game keeps it: until the latest
        // has crossfaded it, else to its own end.
        const auto& latest = object->animation;
        const auto& replaced = object->ending;
        const bool under = latest && replaced && (crossfades(*replaced, *latest, animations_) || stillPlaying(*replaced, *latest));
        // The game drops a clip once it ends, and joints keep their last pose until a clip moves them.
        // So once a latest that ends first (a carry pose of no length) has ended, the clip it replaced
        // plays on as the object's own, over the latest's last pose: a book opened by its reading start
        // stays open after the shut carry pose that follows at once.
        const bool latestGone = under && std::isfinite(latest->lengthMs) &&
                                latest->startMs + latest->lengthMs < replaced->startMs + replaced->lengthMs &&
                                nowMs >= latest->startMs + latest->lengthMs;
        const auto& own = latestGone ? replaced : latest;
        playClips(*actor, *object, own, under && !latestGone ? replaced : std::nullopt, 0, animations_);
        // The clip playing on goes one clip layer up, so it alone poses each joint it moves, and the
        // latest's last pose below keeps the rest. Clips on one layer would share each joint.
        constexpr int kClipLayerStep = 2;
        const int ownLayer = own ? own->layer + (latestGone ? kClipLayerStep : 0) : 0;
        if (latestGone) {
            for (auto& clip : actor->clips) {
                if (clip.layer == replaced->layer && isClip(clip, replaced->name)) {
                    clip.layer = ownLayer;
                }
            }
            if (auto bound = animations_.bound(actor->rig, latest->name, latest->flipped); bound && bound->animation) {
                auto& left = actor->clips.emplace_back();
                left.animation = std::move(bound);
                left.layer = replaced->layer;
                left.start = latest->startMs / 1000.0;
                left.end = left.start;
                left.fadeIn = left.fadeOut = false;
                left.atMs = clipMs(*latest, left.animation->animation->duration, latest->startMs + latest->lengthMs);
            }
        }
        // A latest that doesn't move the object's root leaves it where the clip it replaced did: at
        // that clip's last frame once it has played out, however few of its frames were drawn (a bus's
        // drive clip, done between two frames at ultra speed, leaves the bus where it stopped before
        // its door opens). One that moves the root places the object itself.
        const auto movesRoot = [&](const ts2::sim::PlayingAnimation& a) {
            const auto bound = animations_.bound(actor->rig, a.name, a.flipped);
            const int root = actor->rig->find("root_trans");
            return bound && root >= 0 && static_cast<std::size_t>(root) < bound->translation.size() &&
                   bound->translation[static_cast<std::size_t>(root)] >= 0;
        };
        const bool replacedDone = !latestGone && own && replaced && !under && replaced->startMs + replaced->lengthMs <= own->startMs;
        const bool rootMoves = replacedDone && movesRoot(*own);
        if (rootMoves) {
            // Its morphs still stay as it left them, as the game keeps a morph's last weight: a cake
            // slice's eaten pose is followed at once by the plate pose, which moves only the root. Below
            // the starting layer its joints don't count once the object has a pose.
            constexpr int kMorphsOnlyLayer = -1;
            if (auto bound = animations_.bound(actor->rig, replaced->name, replaced->flipped);
                bound && bound->animation && !bound->animation->morphTargets.empty()) {
                auto& kept = actor->clips.emplace_back();
                kept.animation = std::move(bound);
                kept.layer = kMorphsOnlyLayer;
                kept.start = replaced->startMs / 1000.0;
                kept.end = kept.start;
                kept.fadeIn = kept.fadeOut = false;
                kept.atMs = clipMs(*replaced, kept.animation->animation->duration, replaced->startMs + replaced->lengthMs);
            }
        }
        if (own) {
            keepLostShape(*actor, *object, animations_);
        }
        // The replaced clip is gone in the game. Its last pose stays only on joints no other clip moves.
        if (replacedDone && !rootMoves) {
            if (auto bound = animations_.bound(actor->rig, replaced->name, replaced->flipped); bound && bound->animation) {
                auto& held = actor->clips.emplace_back();
                held.animation = std::move(bound);
                held.layer = own->layer;
                held.keptOnly = true;
                held.start = replaced->startMs / 1000.0;
                held.end = held.start;
                held.fadeIn = held.fadeOut = false;
                held.atMs = clipMs(*replaced, held.animation->animation->duration, replaced->startMs + replaced->lengthMs);
            }
        }
        // A stopped clip holds the pose it was stopped at, in full, however few of its frames were
        // drawn (a car's stop clip, played out within a few frames at ultra speed).
        if (own && nowMs - own->startMs >= own->lengthMs) {
            for (auto& clip : actor->clips) {
                if (clip.layer == ownLayer && isClip(clip, own->name)) {
                    clip.atMs = clipMs(*own, clip.animation->animation->duration, nowMs);
                    clip.fadeOut = false;
                }
            }
        }
        // A clock's hands stand at the time of day, however long their clip has played.
        for (auto& clip : actor->clips) {
            if (clip.animation && clip.animation->animation && ts2::scene::isClockClip(clip.animation->animation->name)) {
                const auto& globals = sim_->globals();
                clip.atMs = ts2::scene::clockClipMs(globals[ts2::sim::global::kHour], globals[ts2::sim::global::kMinute]);
            }
        }
    }
}

std::optional<std::vector<ts2::cobject::NamedWeight>> LotLife::drawnMorphs(const ts2::scene::Scene& scene, const ts2::scene::ScenePose& pose,
                                                                           std::int16_t object) {
    const auto actor = std::find_if(scene.objectActors.begin(), scene.objectActors.end(),
                                    [&](const ts2::scene::Actor& a) { return a.object == static_cast<std::uint32_t>(object); });
    const auto placed = std::find_if(scene.placedObjects.begin(), scene.placedObjects.end(),
                                     [&](const ts2::scene::PlacedObject& p) { return p.object == static_cast<std::uint32_t>(object); });
    if (actor == scene.objectActors.end() || actor->skinned.empty() || placed == scene.placedObjects.end() || placed->model.empty()) {
        return std::nullopt;
    }
    const std::size_t instance = actor->skinned.front().instance;
    const auto weights = pose.morphs.find(instance);
    const int mesh = instance < scene.instances.size() ? scene.instances[instance].mesh : -1;
    if (weights == pose.morphs.end() || mesh < 0 || static_cast<std::size_t>(mesh) >= scene.meshes.size()) {
        return std::nullopt;
    }
    const auto& drawn = scene.meshes[static_cast<std::size_t>(mesh)].morphs;
    std::vector<ts2::cobject::NamedWeight> out;
    for (const auto& m : objectMaterials_.savedMorphNames(placed->model)) {
        float weight = 0;
        const std::string group = ts2::scene::lower(m.group);
        const std::string name = ts2::scene::lower(m.name);
        for (std::size_t k = 0; k < drawn.size() && k < weights->second.size(); ++k) {
            if (drawn[k].group == group && drawn[k].name == name) {
                weight = weights->second[k];
            }
        }
        out.push_back({m.group, m.name, std::bit_cast<ts2::cobject::Word>(weight)});
    }
    if (out.empty()) {
        return std::nullopt;
    }
    return out;
}

// An object in a slot of one drawn skinned (one that has played a clip) hangs from that slot's bone
// as the clip poses it now, as the game attaches it under the bone: the food in a bowl a Sim lifts to
// eat. poseActors places it after whatever holds its container. A slot with no bone keeps the place
// placeObjects gave it.
void LotLife::hangInAnimated(ts2::scene::Scene& scene) {
    for (auto& actor : scene.objectActors) {
        actor.held.clear();
    }
    if (scene.objectActors.empty()) {
        return;
    }
    for (const auto& placed : scene.placedObjects) {
        if (placed.object >= objectPlaces_.size() || placed.instance >= scene.instances.size()) {
            continue;
        }
        const ObjectPlace& at = objectPlaces_[placed.object].place;
        if (!objectPlaces_[placed.object].known || at.gone || at.container <= 0 || at.slot < 0) {
            continue;
        }
        const auto container = std::find_if(scene.objectActors.begin(), scene.objectActors.end(),
                                            [&](const ts2::scene::Actor& a) { return a.object == static_cast<std::uint32_t>(at.container); });
        const auto slot = static_cast<std::size_t>(at.slot);
        if (container == scene.objectActors.end() || slot >= container->slotNodes.size() || container->slotNodes[slot] < 0) {
            continue;
        }
        container->held.push_back({placed.instance, container->slotNodes[slot], slotOffsetOf(at.offset)});
        for (auto& sim : scene.actors) {
            std::erase_if(sim.held, [&](const ts2::scene::Actor::Held& h) { return h.instance == placed.instance; });
        }
    }
}

// An object in a Sim's slot whose model has no skeleton of its own moves with the Sim's joints, as clothes
// do, and not with the slot. Modded body parts and accessories are made so.
void LotLife::moveWithHolders(ts2::scene::Scene& scene) {
    const auto follows = [&](std::size_t instance) {
        const int mesh = instance < scene.instances.size() ? scene.instances[instance].mesh : -1;
        return mesh >= 0 && static_cast<std::size_t>(mesh) < scene.meshes.size() && scene.meshes[static_cast<std::size_t>(mesh)].followsHolder;
    };
    const auto swap = [&](std::size_t instance, int mesh) {
        scene.instances[instance].mesh = mesh;
        objectMaterials_.showAgain(static_cast<std::int16_t>(scene.instances[instance].object));
        changedInstances_.push_back(instance);
    };
    std::set<std::size_t> held;
    for (auto& actor : scene.actors) {
        for (auto& h : actor.held) {
            if (!actor.rig || !follows(h.instance)) {
                h.joints.clear();
                continue;
            }
            const auto placed = std::ranges::find(scene.placedObjects, h.instance, &ts2::scene::PlacedObject::instance);
            const auto* object = placed != scene.placedObjects.end() ? sim_->world().find(static_cast<std::int16_t>(placed->object)) : nullptr;
            if (object == nullptr || object->data[kContainerField] != static_cast<std::int16_t>(actor.object)) {
                h.joints.clear();
                continue;
            }
            // One with clips of its own is drawn skinned already.
            if (std::ranges::find(scene.objectActors, placed->object, &ts2::scene::Actor::object) != scene.objectActors.end()) {
                onHolders_.erase(h.instance);
                h.joints = ts2::scene::skinNodes(scene.meshes[static_cast<std::size_t>(scene.instances[h.instance].mesh)], *actor.rig);
                continue;
            }
            const int now = scene.instances[h.instance].mesh;
            const auto known = onHolders_.find(h.instance);
            if (known == onHolders_.end() || known->second.first != now) {
                const int skinned = objectMaterials_.skinnedModel(placed->model, placed->overrides, scene);
                if (skinned < 0) {
                    continue;
                }
                onHolders_.insert_or_assign(h.instance, std::pair{skinned, now});
                swap(h.instance, skinned);
            }
            h.joints = ts2::scene::skinNodes(scene.meshes[static_cast<std::size_t>(scene.instances[h.instance].mesh)], *actor.rig);
            held.insert(h.instance);
        }
    }
    std::erase_if(onHolders_, [&](const auto& drawn) {
        const auto& [instance, meshes] = drawn;
        if (held.contains(instance)) {
            return false;
        }
        const bool clips = std::ranges::find(scene.objectActors, instance, &ts2::scene::Actor::instance) != scene.objectActors.end();
        if (!clips && instance < scene.instances.size() && scene.instances[instance].mesh == meshes.first) {
            swap(instance, meshes.second);
        }
        return true;
    });
}

bool LotLife::carriedBySim(const ts2::sim::SimObject& object) const {
    // Containers of a broken lot may hold each other.
    constexpr int kMostNesting = 8;
    const ts2::sim::SimObject* holder = &object;
    for (int depth = 0; depth < kMostNesting && holder != nullptr; ++depth) {
        holder = sim_->world().find(holder->data[kContainerField]);
        if (holder != nullptr && holder->isPerson()) {
            return true;
        }
    }
    return false;
}

// An object a Sim carries draws a moving shadow outdoors in place of its own and none in a room, where
// only the Sim's shows. So does what lies in it, as food on a plate. One that asks for its model's
// shadow groups or for no shadow draws none. Put down, it gets its own back.
void LotLife::shadeHeld(ts2::scene::Scene& scene) {
    for (const auto& placed : scene.placedObjects) {
        if (placed.instance >= scene.instances.size()) {
            continue;
        }
        auto& instance = scene.instances[placed.instance];
        const auto was = heldShadows_.find(placed.instance);
        if (!heldNow_.contains(placed.instance)) {
            if (was != heldShadows_.end()) {
                instance.shadow = was->second;
                heldShadows_.erase(was);
                shaded_.push_back(placed.instance);
            }
            continue;
        }
        if (was == heldShadows_.end()) {
            heldShadows_.emplace(placed.instance, instance.shadow);
        }
        using ts2::scene::objectshadow::Kind;
        const auto* object = placed.object <= static_cast<std::uint32_t>(INT16_MAX) ? sim_->world().find(static_cast<std::int16_t>(placed.object)) : nullptr;
        auto facts = instance.shadowFacts;
        if (object != nullptr) {
            facts.data68 = object->data[kShadowTypeField];
        }
        const Kind asked = ts2::scene::objectshadow::requested(facts);
        const bool casts = object != nullptr && carriedBySim(*object) && (asked == Kind::Sun || asked == Kind::Live);
        const Kind wanted = casts ? Kind::Live : Kind::None;
        // Checked every frame, as relighting the lot gives every object its own shadow back.
        if (instance.shadow != wanted) {
            instance.shadow = wanted;
            shaded_.push_back(placed.instance);
        }
    }
}

// Objects with flag field 2 (object data 0x28) flag 4 fade, by where they stand. One in a slot is never
// more solid than the object holding it. In a cutscene everything but its actors, what they carry,
// doors and windows fades, by its box.
float LotLife::nearFade(const ts2::scene::Scene& scene, const ts2::scene::PlacedObject& placed, const ts2::sim::SimObject& object) const {
    constexpr std::size_t kFlagField2 = 0x28;
    constexpr int kFadesNearCamera = 1 << 3;
    constexpr int kMostHolders = 16;  // guards against objects that hold each other
    constexpr int kDoorType = 8, kWindowType = 9;
    if (!objectFade_) {
        return 1;
    }
    float alpha = 1;
    const auto* at = &placed;
    const auto* held = &object;
    for (int holders = 0; holders < kMostHolders; ++holders) {
        std::array<float, 3> origin{};
        scene.instances[at->instance].transform.apply(origin.data(), true);
        if (objectFade_->subject) {
            const auto& cutscene = sim_->world().cutscene();
            const int type = held->definition.field(ts2::objd::field::kType);
            if (fadePose_ == nullptr || type == kDoorType || type == kWindowType || (cutscene && cutscene->shows(held->id))) {
                break;
            }
            const bool inReach = ts2::scene::objectfade::mayFade(*objectFade_, *objectFade_->subject, origin);
            if (const auto box = inReach ? ts2::scene::objectfade::drawnBox(scene, *fadePose_, at->instance) : std::nullopt) {
                alpha = std::min(alpha, ts2::scene::objectfade::alphaBefore(*objectFade_, *objectFade_->subject, origin, *box));
            }
        } else if (!objectFade_->everyObject && (held->data[kFlagField2] & kFadesNearCamera) == 0) {
            break;
        } else {
            alpha = std::min(alpha, ts2::scene::objectfade::alphaAt(*objectFade_, origin));
        }
        const std::int16_t holder = held->data[kContainerField];
        held = holder > 0 ? sim_->world().find(holder) : nullptr;
        const auto next = held == nullptr ? scene.placedObjects.end()
                                          : std::find_if(scene.placedObjects.begin(), scene.placedObjects.end(),
                                                         [&](const auto& p) { return p.object == static_cast<std::uint32_t>(holder); });
        if (next == scene.placedObjects.end() || next->instance >= scene.instances.size()) {
            alpha = std::min(alpha, objectFade_->subject && goneSims_.contains(holder) ? 0.0f : 1.0f);
            break;
        }
        at = &*next;
    }
    return alpha;
}

// The same for a Sim, who fades only in a cutscene, when not one of its actors. 1 for any other object.
float LotLife::simNearFade(const ts2::scene::Scene& scene, std::int16_t sim) const {
    const auto& cutscene = sim_->world().cutscene();
    if (!objectFade_ || !objectFade_->subject || fadePose_ == nullptr || sim <= 0 || (cutscene && cutscene->has(sim))) {
        return 1;
    }
    const auto actor = std::find_if(scene.actors.begin(), scene.actors.end(), [&](const auto& a) { return a.object == static_cast<std::uint32_t>(sim); });
    if (actor == scene.actors.end()) {
        return 1;
    }
    std::array<float, 3> origin{};
    actor->place.apply(origin.data(), true);
    if (!ts2::scene::objectfade::mayFade(*objectFade_, *objectFade_->subject, origin)) {
        return 1;
    }
    const auto box = ts2::scene::objectfade::drawnBox(scene, *fadePose_, *actor);
    return box ? ts2::scene::objectfade::alphaBefore(*objectFade_, *objectFade_->subject, origin, *box) : 1;
}

bool LotLife::goneBeforeCamera(const ts2::scene::Scene& scene, const ts2::sim::SimObject& sim) const {
    if (fadePose_ == nullptr) {
        return goneSims_.contains(sim.id);
    }
    float alpha = simNearFade(scene, sim.id);
    const auto seat = std::find_if(scene.placedObjects.begin(), scene.placedObjects.end(), [&](const auto& p) {
        return sim.data[kContainerField] > 0 && p.object == static_cast<std::uint32_t>(sim.data[kContainerField]);
    });
    const auto* seatObject = seat != scene.placedObjects.end() && seat->instance < scene.instances.size() ? sim_->world().find(sim.data[kContainerField]) : nullptr;
    if (seatObject != nullptr) {
        alpha = std::min(alpha, nearFade(scene, *seat, *seatObject));
    }
    constexpr float kGoes = 0.75f;
    return alpha <= kGoes || (alpha < 1 && goneSims_.contains(sim.id));
}

static std::array<float, 4> shapeColorOf(const ts2::sim::SimObject& object, float alpha) {
    constexpr std::size_t kRedField = 0x49, kGreenField = 0x4A, kBlueField = 0x4B;
    const auto share = [&](std::size_t field) { return static_cast<float>(static_cast<std::uint8_t>(object.data[field])) / 255.0f; };
    return {share(kRedField), share(kGreenField), share(kBlueField), alpha};
}

// A Sim the cutscene's camera looks past goes whole when an object there would be down to three quarters, and
// is back once nothing fades it at all. In Buy and Build mode a Sim takes the sale colours as objects do.
void LotLife::fadeSims(ts2::scene::Scene& scene) {
    const auto& cutscene = sim_->world().cutscene();
    const bool fading = cutscene && objectFade_ && objectFade_->subject;
    std::set<std::size_t> faded;
    std::set<std::int16_t> goneNow;
    for (const auto& actor : scene.actors) {
        const auto* sim = actor.object != 0 && actor.object <= static_cast<std::uint32_t>(INT16_MAX) ? sim_->world().find(static_cast<std::int16_t>(actor.object)) : nullptr;
        if (sim == nullptr || sim->removed) {
            continue;
        }
        const bool gone = fading && !cutscene->has(sim->id) && goneBeforeCamera(scene, *sim);
        if (gone) {
            goneNow.insert(sim->id);
        }
        const std::uint8_t alpha = gone ? std::uint8_t{0} : ts2::sim::modelAlpha(*sim);
        const std::int16_t style = drawStyle(*sim);
        const bool ghost = style == kGhostStyle;
        const bool seeThrough = alpha == 0 || ghost || style == kFadingStyle;
        const auto sale = seeThrough ? std::nullopt : saleLook(style, false);
        if (!seeThrough && !sale) {
            continue;
        }
        const auto color = sale ? sale->color : shapeColorOf(*sim, static_cast<float>(alpha) / 255.0f);
        const bool white = sale && sale->whiteAmbient, solid = sale && sale->solid;
        for (const auto& part : actor.skinned) {
            if (part.instance >= scene.instances.size()) {
                continue;
            }
            faded.insert(part.instance);
            if (gone) {
                fadedNearCamera_.push_back(part.instance);
            }
            auto& instance = scene.instances[part.instance];
            if (instance.shapeColor != color || instance.shapeAdds != ghost || instance.whiteAmbient != white || instance.shapeSolid != solid) {
                instance.shapeColor = color;
                instance.shapeAdds = ghost;
                instance.whiteAmbient = white;
                instance.shapeSolid = solid;
                shapeColored_.push_back(part.instance);
            }
        }
    }
    for (const std::size_t instance : fadedSims_) {
        if (!faded.contains(instance) && instance < scene.instances.size()) {
            scene.instances[instance].shapeColor.reset();
            scene.instances[instance].shapeAdds = false;
            scene.instances[instance].whiteAmbient = false;
            scene.instances[instance].shapeSolid = false;
            shapeColored_.push_back(instance);
        }
    }
    fadedSims_ = std::move(faded);
    goneSims_ = std::move(goneNow);
}

void LotLife::fadeObjects(ts2::scene::Scene& scene, const ts2::scene::ScenePose& pose, const std::optional<ts2::scene::objectfade::View>& view) {
    objectFade_ = view;
    fadePose_ = &pose;
    fadedNearCamera_.clear();
    fadeSims(scene);
    shapeColors(scene);
    fadePose_ = nullptr;
}

// The shape colour is object data 0x49, 0x4A and 0x4B with the lower of 0x39 and 0x48 as alpha, each the low
// byte in 255ths. Alpha 0 hides an object in any draw style. What Buy mode's hand can't put down is (1, 0.1,
// 0.1) at 0.9 with white ambient, and what a Buy tool would take is grey (0.5, 0.5, 0.5) at 0.9. A rug in its
// own colour (the dance floor) always takes it, solid. The sale colours come before that one and after
// the others. A laid rug's go over it instead (see showSaleRugs).
void LotLife::shapeColors(ts2::scene::Scene& scene) {
    for (const auto& placed : scene.placedObjects) {
        if (placed.object > static_cast<std::uint32_t>(INT16_MAX) || placed.instance >= scene.instances.size()) {
            continue;
        }
        const auto* object = sim_->world().find(static_cast<std::int16_t>(placed.object));
        std::optional<std::array<float, 4>> color;
        const float nearness = object != nullptr && !object->removed ? nearFade(scene, placed, *object) : 1;
        const std::uint8_t alpha = object != nullptr ? ts2::sim::modelAlpha(*object) : std::uint8_t{255};
        const std::int16_t style = object != nullptr && !object->removed ? drawStyle(*object) : std::int16_t{0};
        const bool ghost = style == kGhostStyle;
        std::optional<SaleLook> sale;
        if (object != nullptr && !object->removed && !isLaidRug(scene, scene.instances[placed.instance])) {
            sale = saleLook(style, object->definition.field(ts2::objd::field::kType) == ts2::scene::kRugType);
        }
        if (object != nullptr && !object->removed && (nearness < 1 || alpha == 0 || ghost || style == kFadingStyle)) {
            sale.reset();
            color = shapeColorOf(*object, ts2::scene::objectfade::fadedByte(alpha, nearness));
            constexpr std::uint8_t kHalf = 128;
            if (nearness < 1 && alpha >= kHalf) {
                fadedNearCamera_.push_back(placed.instance);
            }
        } else if (sale) {
            color = sale->color;
        } else if (object != nullptr && !object->removed && ts2::scene::showsOwnColor(object->definition)) {
            color = shapeColorOf(*object, 1.0f);
        }
        const bool designHover = designHovered_ != 0 && placed.object == designHovered_;
        const bool toolLook = handRefusedParts_.contains(placed.object) || designHover;
        if (designHover) {
            color = std::array<float, 4>{0.5f, 0.5f, 0.5f, 0.9f};
        } else if (toolLook) {
            color = std::array<float, 4>{1.0f, 0.1f, 0.1f, 0.9f};
        }
        if (toolLook) {
            sale.reset();
        }
        auto& instance = scene.instances[placed.instance];
        const bool adds = ghost && !toolLook;
        const bool refused = toolLook || (sale && sale->adds);
        const bool white = sale && sale->whiteAmbient, solid = sale && sale->solid;
        if (instance.shapeColor != color || instance.shapeAdds != adds || instance.refusedLook != refused || instance.whiteAmbient != white ||
            instance.shapeSolid != solid) {
            instance.shapeColor = color;
            instance.shapeAdds = adds;
            instance.refusedLook = refused;
            instance.whiteAmbient = white;
            instance.shapeSolid = solid;
            shapeColored_.push_back(placed.instance);
        }
    }
}

// Mirrors and pools don't show vampires (person data 0x54, the state flags, bit 2), the plumbobs or the
// Overhead Meter. What a vampire carries still shows, as it is an object of its own.
void LotLife::leaveOutOfReflections(ts2::scene::Scene& scene) {
    constexpr std::size_t kStateFlags = 0x54;
    constexpr int kVampireFlag = 4;
    static constexpr std::array<std::uint32_t, 3> kUnreflected{0xF37E5AE0, 0x109D91A1, 0x0CBBE10E};  // PlumbBob, PlumbBob - Employee, Overhead Meter
    const auto leaveOut = [&](std::size_t index, bool out) {
        if (index < scene.instances.size() && scene.instances[index].noReflection != out) {
            scene.instances[index].noReflection = out;
            reflectionChanged_.push_back(index);
        }
    };
    for (const auto& placed : scene.placedObjects) {
        const auto type = placed.object <= static_cast<std::uint32_t>(INT16_MAX) ? drawnTypes_.find(static_cast<std::int16_t>(placed.object)) : drawnTypes_.end();
        leaveOut(placed.instance, type != drawnTypes_.end() && std::ranges::find(kUnreflected, type->second) != kUnreflected.end());
    }
    for (const auto& actor : scene.actors) {
        const auto* sim = actor.object != 0 && actor.object <= static_cast<std::uint32_t>(INT16_MAX) ? sim_->world().find(static_cast<std::int16_t>(actor.object)) : nullptr;
        for (const auto& skinned : actor.skinned) {
            leaveOut(skinned.instance, sim != nullptr && (sim->personData[kStateFlags] & kVampireFlag) != 0);
        }
    }
}

std::vector<std::size_t> LotLife::plumbobInstances(const ts2::scene::Scene& scene) const {
    constexpr std::uint32_t kPlumbob = 0xF37E5AE0;
    std::vector<std::size_t> out;
    for (const auto& placed : scene.placedObjects) {
        const auto type = placed.object <= static_cast<std::uint32_t>(INT16_MAX) ? drawnTypes_.find(static_cast<std::int16_t>(placed.object)) : drawnTypes_.end();
        if (type != drawnTypes_.end() && type->second == kPlumbob) {
            out.push_back(placed.instance);
        }
    }
    return out;
}

void LotLife::relightAll(ts2::scene::Scene& scene) {
    for (const auto& placed : scene.placedObjects) {
        if (placed.instance >= scene.instances.size()) {
            continue;
        }
        const auto& instance = scene.instances[placed.instance];
        if (std::all_of(instance.transform.m.begin(), instance.transform.m.end(), [](float v) { return v == 0; })) {
            continue;  // removed by a script
        }
        relight(scene, placed.instance, placed.lotFrame.rigidInverse() * instance.transform, instance.level - scene.groundLevel);
    }
    for (const auto& actor : scene.actors) {
        const auto inLot = actor.lotFrame.rigidInverse() * actor.place;
        for (const auto& skinned : actor.skinned) {
            if (skinned.instance < scene.instances.size()) {
                relight(scene, skinned.instance, inLot, scene.instances[skinned.instance].level - scene.groundLevel);
            }
        }
        const int storey = actor.skinned.empty() || actor.skinned[0].instance >= scene.instances.size()
                               ? 0
                               : scene.instances[actor.skinned[0].instance].level - scene.groundLevel;
        for (const auto& held : actor.held) {
            relight(scene, held.instance, inLot, storey);
        }
    }
    std::sort(relit_.begin(), relit_.end());
    relit_.erase(std::unique(relit_.begin(), relit_.end()), relit_.end());
}

void LotLife::relight(ts2::scene::Scene& scene, std::size_t index, const ts2::scene::Transform& inLot, int storey) {
    if (index >= scene.instances.size()) {
        return;
    }
    auto& instance = scene.instances[index];
    if (scene.thingSun && instance.part == ts2::scene::Part::Object) {
        ts2::scene::Instance placed = instance;
        placed.transform = inLot;
        if (auto sun = scene.thingSun(scene, placed); sun != instance.sun) {
            instance.sun = std::move(sun);
            relit_.push_back(index);
        }
        if (scene.thingSunBefore) {
            if (auto sun = scene.thingSunBefore(scene, placed); sun != instance.sunBefore) {
                instance.sunBefore = std::move(sun);
                relit_.push_back(index);
            }
        }
    }
    if (!cutsceneLit_.contains(index)) {
        giveLights(scene, index, inLot, storey, nullptr);
    }
}

void LotLife::giveOpeningLights(ts2::scene::Scene& scene, std::size_t index, const ts2::scene::Transform& inLot, int storey) {
    if (!scene.openingLights) {
        return;
    }
    auto& instance = scene.instances[index];
    ts2::scene::Instance placed = instance;
    placed.transform = inLot;
    std::vector<int> parts;
    for (auto& set : scene.openingLights(scene, placed, storey)) {
        const auto same = set ? std::find(scene.lightSets.begin(), scene.lightSets.end(), *set) : scene.lightSets.end();
        if (set && same == scene.lightSets.end() && scene.lightSets.size() >= kMaxLightSets) {
            return;
        }
        parts.push_back(set ? static_cast<int>(same - scene.lightSets.begin()) : -1);
        if (set && same == scene.lightSets.end()) {
            scene.lightSets.push_back(std::move(*set));
        }
    }
    if (parts != instance.partLightSets) {
        instance.partLightSets = std::move(parts);
        relit_.push_back(index);
    }
}

void LotLife::giveLights(ts2::scene::Scene& scene, std::size_t index, const ts2::scene::Transform& inLot, int storey,
                         const ts2::scene::objectlights::SceneLamps* lamps) {
    auto& instance = scene.instances[index];
    if (instance.mesh < 0 || static_cast<std::size_t>(instance.mesh) >= scene.meshes.size()) {
        return;
    }
    if (instance.lightGroup == ts2::scene::LightGroup::Portals) {
        if (lamps == nullptr) {
            giveOpeningLights(scene, index, inLot, storey);
        }
        return;
    }
    if (!scene.thingLights) {
        return;
    }
    const auto setNow = [&](std::size_t part) {
        const int set = part < instance.partLightSets.size() ? instance.partLightSets[part] : instance.lightSet;
        return set >= 0 && static_cast<std::size_t>(set) < scene.lightSets.size() ? set : -1;
    };
    // A cutscene's lights move, so an older set seldom matches.
    const std::size_t from = lamps != nullptr ? scene.lightSets.size() : 0;
    std::vector<int> parts;
    for (auto& set : scene.thingLights(scene.meshes[static_cast<std::size_t>(instance.mesh)], inLot,
                                       ts2::scene::objectlights::lightStorey(scene.floorHeight, inLot, storey), instance.lightGroup, lamps)) {
        if (const int now = lamps != nullptr ? setNow(parts.size()) : -1; now >= 0 && scene.lightSets[static_cast<std::size_t>(now)] == set) {
            parts.push_back(now);
            continue;
        }
        const auto same = std::find(scene.lightSets.begin() + static_cast<std::ptrdiff_t>(from), scene.lightSets.end(), set);
        if (same == scene.lightSets.end() && scene.lightSets.size() >= kMaxLightSets) {
            return;
        }
        parts.push_back(static_cast<int>(same - scene.lightSets.begin()));
        if (same == scene.lightSets.end()) {
            scene.lightSets.push_back(std::move(set));
        }
    }
    int whole = -1;
    if (!parts.empty() && std::all_of(parts.begin(), parts.end(), [&](int set) { return set == parts[0]; })) {
        whole = parts[0];
        parts.clear();
    }
    if (whole != instance.lightSet || parts != instance.partLightSets) {
        instance.lightSet = whole;
        instance.partLightSets = std::move(parts);
        relit_.push_back(index);
    }
}

void LotLife::dressForSeason(ts2::scene::Scene& scene) {
    const auto season = summerLooks_ ? ts2::scene::SeasonLook{} : ts2::scene::seasonLook(sim_->world().weather());
    if (dressedFor_ == season) {
        return;
    }
    const auto sheltered = [&](const ts2::scene::PlacedObject& placed) {
        const auto* object = placed.object <= static_cast<std::uint32_t>(INT16_MAX) ? sim_->world().find(static_cast<std::int16_t>(placed.object)) : nullptr;
        return object != nullptr && objectMaterials_.sheltered(*object);
    };
    std::vector<bool> snowed;
    for (const auto& placed : scene.placedObjects) {
        snowed.push_back(!placed.model.empty() && !objectMaterials_.snowModel(placed.model, sheltered(placed)).empty());
    }
    objectMaterials_.setSeason(season);
    // Looked at again each time snow starts to show, as what is built only changes in Buy and Build mode.
    std::optional<ts2::sim::SnowReach> reach;
    if (season.snow && season.accumulation > 0 && lot_) {
        reach.emplace(*lot_, sim_->world());
    }
    objectMaterials_.setSnowReach(std::move(reach));
    dressedFor_ = season;
    for (std::size_t i = 0; i < scene.placedObjects.size(); ++i) {
        auto& placed = scene.placedObjects[i];
        if (placed.model.empty() || placed.object > static_cast<std::uint32_t>(INT16_MAX) || placed.instance >= scene.instances.size()) {
            continue;
        }
        const bool covered = sheltered(placed);
        std::string model = objectMaterials_.seasonModel(placed.model, covered);
        if (ts2::scene::lower(model) == ts2::scene::lower(placed.model) && snowed[i] == !objectMaterials_.snowModel(model, covered).empty()) {
            continue;
        }
        const auto id = static_cast<std::int16_t>(placed.object);
        auto& instance = scene.instances[placed.instance];
        placed.model = std::move(model);
        placed.overrides = objectMaterials_.seasonMaterials(std::move(placed.overrides), covered);
        const int mesh = placed.savedJoints.empty() ? objectMaterials_.model(placed.model, placed.overrides, scene)
                                                    : objectMaterials_.posedModel(placed.model, placed.overrides, placed.savedJoints, scene);
        instance.mesh = objectMaterials_.withSnow(placed.model, mesh, covered, scene);
        if (instance.shadowMesh >= 0) {
            instance.shadowMesh = objectMaterials_.model(placed.model, scene);
        }
        // One that follows a clip is skinned to its new model when next drawn.
        std::erase_if(scene.objectActors, [&](const ts2::scene::Actor& a) { return a.object == placed.object; });
        unskinned_.erase(placed.object);
        groupsCheckedAt_.erase(id);
        objectMaterials_.showAgain(id);
        changedInstances_.push_back(placed.instance);
        if (std::ranges::any_of(instance.transform.m, [](float v) { return v != 0; })) {
            relight(scene, placed.instance, placed.lotFrame.rigidInverse() * instance.transform, instance.level - scene.groundLevel);
        }
    }
}

// Lets go of the figures of Sims that are gone, so a new Sim given one's id is drawn as itself, without
// the old one's clips or the outfit being made for it. The id can pass on before this runs, to another
// Sim or to an object such as the next carpool's parts, as several ticks can run between two updates.
// Only the update may call this: the frame's pose finds Sims by actor list place and their instances by
// number, so a ray query between frames needs both left as they are.
void LotLife::removeGoneSims(ts2::scene::Scene& scene) {
    auto& world = sim_->world();
    std::erase_if(scene.actors, [&](const ts2::scene::Actor& a) {
        if (a.object == 0 || a.object > static_cast<std::uint32_t>(INT16_MAX)) {
            return false;
        }
        const auto id = static_cast<std::int16_t>(a.object);
        const auto created = createdSims_.find(id);
        const auto* sim = world.findIncludingRemoved(id);
        // A Sim the lot was loaded with keeps its figure while Buy mode's undo could bring it back.
        const bool kept = sim != nullptr && (!sim->removed || (sim->keptUntilUnload && created == createdSims_.end()));
        if (kept && sim->isPerson() && sim->definition.guid() == a.simType) {
            return false;
        }
        for (const auto& s : a.skinned) {
            if (s.instance < scene.instances.size()) {
                freeSimInstance(scene, s.instance);
            }
        }
        if (created != createdSims_.end()) {
            createdSims_.erase(created);
        }
        triedSims_.erase(id);
        ownAnimations_.erase(a.object);
        latestOutfit_.erase(id);
        return true;
    });
}

// Draws objects scripts create after load as the lot draws its objects (placeObjects finds them moved
// from nowhere). One without a model gets an empty instance so RayTrace can start or end on it, at
// the object's origin, as the game aims at its model bounds' middle. A removed one's instance goes to
// the next object created. New objects take the lowest free id, so all ids are checked, and an id now
// held by another type is drawn anew. Removed Sims are left to removeGoneSims.
void LotLife::addCreatedObjects(ts2::scene::Scene& scene) {
    // A lot that keeps creating objects can't grow the scene past this.
    constexpr std::size_t kMaxCreated = 4096;
    auto& world = sim_->world();
    // What is drawn for `id` is taken out: a created object's instance goes to the next one created,
    // a lot object's draws nothing from now on.
    const auto undraw = [&](std::int16_t id) {
        const auto created = created_.find(id);
        std::vector<std::size_t> indices;
        for (const auto& p : scene.placedObjects) {
            if (p.object == static_cast<std::uint32_t>(id)) {
                indices.push_back(p.instance);
            }
        }
        for (const std::size_t index : indices) {
            if (created != created_.end()) {
                scene.instances[index] = ts2::scene::Instance{};
                freeInstances_.push_back(index);
            } else {
                scene.instances[index].transform.m.fill(0.0f);
            }
            for (auto& actor : scene.actors) {
                std::erase_if(actor.held, [&](const ts2::scene::Actor::Held& h) { return h.instance == index; });
            }
            std::erase_if(moved_, [&](const auto& m) { return m.first == index; });
            heldShadows_.erase(index);
            clipBases_.erase(index);
            changedInstances_.push_back(index);
        }
        std::erase_if(scene.objectActors, [&](const ts2::scene::Actor& a) { return a.object == static_cast<std::uint32_t>(id); });
        std::erase_if(scene.placedObjects, [&](const ts2::scene::PlacedObject& p) { return p.object == static_cast<std::uint32_t>(id); });
        if (static_cast<std::size_t>(id) < objectPlaces_.size()) {
            objectPlaces_[static_cast<std::size_t>(id)] = {};
        }
        holesDue_ = true;
        drawnTypes_.erase(id);
        drawnModels_.erase(id);
        groupsCheckedAt_.erase(id);
        // What was known of the old object's model goes with it, so the next one at this id starts afresh.
        unskinned_.erase(static_cast<std::uint32_t>(id));
        // A multi-tile part at this id, or the parts it leads, may be another object's now.
        partSlots_.clear();
        objectMaterials_.showAgain(id);
        if (created != created_.end()) {
            created_.erase(created);
        }
    };
    // An object whose script showed a group its drawn model left out is drawn again with it. Each
    // object's materials are checked once per change.
    for (const auto& placed : scene.placedObjects) {
        const auto* object = placed.object <= static_cast<std::uint32_t>(INT16_MAX) ? world.find(static_cast<std::int16_t>(placed.object)) : nullptr;
        if (object == nullptr || object->removed || object->materialChanges.empty() || placed.instance >= scene.instances.size()) {
            continue;
        }
        auto [checked, added] = groupsCheckedAt_.try_emplace(object->id, object->materialVersion);
        if (!added && checked->second == object->materialVersion) {
            continue;
        }
        checked->second = object->materialVersion;
        if (lacksShownGroup(*object, objectMaterials_, scene, scene.instances[placed.instance].mesh)) {
            regroup_.insert(object->id);
            createdFor_.reset();
        }
    }
    for (auto it = outsideWorld_.begin(); it != outsideWorld_.end();) {
        const auto* object = world.find(*it);
        const auto drawn = drawnTypes_.find(*it);
        if (object == nullptr || object->removed || drawn == drawnTypes_.end() || drawn->second != object->definition.guid()) {
            it = outsideWorld_.erase(it);
        } else if (object->data[kContainerField] > 0 || (object->x != ts2::sim::kOffLot && object->y != ts2::sim::kOffLot)) {
            // An object reset as the lot loaded (its type changed since the save) is outside the world
            // although the lot's scene drew it where it was saved. That drawing follows it, and a second
            // one would stay behind: a plumbob left on the first selected Sim.
            const bool sceneDraws = std::any_of(scene.placedObjects.begin(), scene.placedObjects.end(),
                                                [&](const ts2::scene::PlacedObject& p) { return p.object == static_cast<std::uint32_t>(*it); });
            if (!sceneDraws) {
                drawnTypes_.erase(*it);
                createdFor_.reset();
            }
            it = outsideWorld_.erase(it);
        } else {
            ++it;
        }
    }
    // Objects only change this way when the world's objects version does, and this runs every frame.
    const bool objectsSame = createdFor_ == world.objectsVersion();
    if (!objectsSame) {
        std::vector<std::int16_t> gone;
        for (const auto& [id, index] : created_) {
            const auto* object = world.find(id);
            if (object == nullptr || object->removed) {
                gone.push_back(id);
            }
        }
        for (const std::int16_t id : gone) {
            undraw(id);
        }
    }
    // New objects take the lowest free id, so Sims are looked for among all of them. Each is tried once.
    world.nextAfter(0, [&](const ts2::sim::SimObject& o) {
        if (o.isPerson() && !o.removed && !triedSims_.contains(o.id)) {
            loadMadePet(world.neighborIdOf(o));
        }
        // A Sim the loader is building is drawn once it is built.
        if (!o.isPerson() || o.removed || simLoading(o)) {
            return false;
        }
        if (std::exchange(triedSims_[o.id], o.definition.guid()) == o.definition.guid() ||
            std::any_of(scene.actors.begin(), scene.actors.end(), [&](const ts2::scene::Actor& a) { return a.object == static_cast<std::uint32_t>(o.id); })) {
            return false;
        }
        try {
            if (!addCreatedSim(scene, o)) {
                ts2::diag::warning(std::format("Sim {} (neighbor {}) is not drawn: it has no look yet", o.id, world.neighborIdOf(o)));
            } else {
                dressFromSource(o.id);
            }
        } catch (const std::exception& ex) {
            ts2::diag::warning(std::format("Sim {} is not drawn: its look can't be read: {}", o.id, ex.what()));
        }
        return false;
    });
    if (objectsSame) {
        return;
    }
    world.nextAfter(0, [&](const ts2::sim::SimObject& o) {
        // A Sim made under the id of a lot object that went takes that object's drawing away with it.
        // It would follow the Sim around otherwise.
        if (o.isPerson() && !o.removed && drawnTypes_.contains(o.id)) {
            undraw(o.id);
        }
        if (o.isPerson() || o.removed) {
            return false;
        }
        // A lot object keeps its chosen materials through a new model: the game (with Seasons, as
        // every install that runs NeoTS2 has) sets each group's chosen material again on the new
        // model by group name, a counter top's hole mask with it (see PlacedObject::chosen).
        std::vector<ts2::scenegraph::MaterialOverride> kept, masks;
        // The groups a script showed that the drawn model leaves out, built into the new one. Groups
        // it has keep their own materials and masks, as a counter top under a sink keeps its hole.
        auto scriptShown = shownGroups(o, objectMaterials_, scene);
        // Kept when only its groups change, as the lot saved some objects above their storey's floor.
        struct KeptPlace {
            ts2::scene::Transform transform;
            int level = 0;
            KnownPlace known;
        };
        std::optional<KeptPlace> keptPlace;
        if (const auto drawn = drawnTypes_.find(o.id); drawn != drawnTypes_.end()) {
            const auto drawnModel = drawnModels_.find(o.id);
            const bool sameModel = drawnModel != drawnModels_.end() ? drawnModel->second == o.model : o.model.empty();
            const bool regroup = regroup_.contains(o.id);
            if (drawn->second == o.definition.guid() && sameModel && !regroup) {
                return false;
            }
            // A script giving a lot object the model the lot already shows for it changes nothing. A
            // chimney's pieces set their graphics as the lot starts, and they keep the heights the
            // lot saved for them.
            const auto shown = std::find_if(scene.placedObjects.begin(), scene.placedObjects.end(),
                                            [&](const ts2::scene::PlacedObject& p) { return p.object == static_cast<std::uint32_t>(o.id); });
            if (drawn->second == o.definition.guid() && !created_.contains(o.id) && shown != scene.placedObjects.end() && !regroup &&
                !o.model.empty() && ts2::scene::lower(ts2::scene::withoutSeason(shown->model)) == ts2::scene::lower(ts2::scene::withoutSeason(o.model))) {
                drawnModels_[o.id] = o.model;
                return false;
            }
            if (shown != scene.placedObjects.end()) {
                kept = shown->chosen;
                // Only the same model keeps its own groups. A new model may lack a group the old one drew.
                if (sameModel && drawn->second == o.definition.guid() && shown->instance < scene.instances.size()) {
                    const auto& old = scene.instances[shown->instance];
                    const auto slot = static_cast<std::size_t>(o.id);
                    if (regroup && slot < objectPlaces_.size() && objectPlaces_[slot].known && !objectPlaces_[slot].place.gone) {
                        keptPlace = KeptPlace{old.transform, old.level, objectPlaces_[slot]};
                    }
                    const int mesh = old.mesh;
                    if (mesh >= 0 && static_cast<std::size_t>(mesh) < scene.meshes.size()) {
                        const auto& primitives = scene.meshes[static_cast<std::size_t>(mesh)].primitives;
                        std::erase_if(scriptShown, [&](const ts2::scenegraph::MaterialOverride& m) {
                            return std::ranges::any_of(primitives, [&](const ts2::scene::Primitive& p) { return p.group == m.group; });
                        });
                    }
                }
                // The hole masks stay with the object apart from them, for scripts that set its top later.
                std::copy_if(shown->overrides.begin(), shown->overrides.end(), std::back_inserter(masks), [](const ts2::scenegraph::MaterialOverride& m) {
                    return ts2::scene::lower(m.material).find("-cutout-") != std::string::npos;
                });
            }
            undraw(o.id);
        }
        if (created_.size() >= kMaxCreated) {
            ts2::diag::warning(std::format("object {} is not drawn: {} created objects already are", o.id, kMaxCreated));
            return false;
        }
        regroup_.erase(o.id);
        const bool covered = objectMaterials_.sheltered(o);
        const std::string model = objectMaterials_.seasonModel(modelName(assets_, o), covered);
        // A group a script set before the new model takes the object's hole mask with it, as Change
        // Material does, so a counter top under a sink keeps its hole when the counter changes model.
        for (auto& m : scriptShown) {
            m.material = ts2::scene::withSavedCutout(m.material, ts2::scene::lower(m.group), masks);
        }
        auto built = kept;
        built.insert(built.end(), scriptShown.begin(), scriptShown.end());
        built = objectMaterials_.seasonMaterials(std::move(built), covered);
        ts2::scene::Instance instance;
        instance.mesh = model.empty() ? -1 : objectMaterials_.withSnow(model, objectMaterials_.model(model, built, scene), covered, scene);
        instance.name = std::format("{} {}", o.id, model);
        instance.part = ts2::scene::Part::Object;
        instance.object = static_cast<std::uint32_t>(o.id);
        instance.transform.m.fill(0.0f);
        // Its shadow is what it asks for until it is first placed (see shadePlaced).
        instance.shadowFacts = shadowFacts(o, model, instance.mesh, scene);
        instance.shadow = ts2::scene::objectshadow::requested(instance.shadowFacts);
        instance.objectType = static_cast<std::uint16_t>(instance.shadowFacts.type);
        instance.sunTest = ts2::scene::objectsun::testFor(instance.shadowFacts.type);
        if (instance.sunTest == ts2::scene::SunTest::NodePosition) {
            instance.lightGroup = ts2::scene::LightGroup::Portals;
        }
        std::size_t index = scene.instances.size();
        if (!freeInstances_.empty()) {
            index = freeInstances_.back();
            freeInstances_.pop_back();
            scene.instances[index] = std::move(instance);
        } else {
            scene.instances.push_back(std::move(instance));
        }
        ts2::scene::PlacedObject placed{static_cast<std::uint32_t>(o.id), index, lotFrame_, {}};
        placed.model = model;
        placed.chosen = kept;
        placed.savedBlends = o.storedShapes;
        masks.insert(masks.end(), built.begin(), built.end());
        placed.overrides = std::move(masks);
        for (std::size_t slot = 0; slot < assets_.containerSlotCount(o.definition.guid()) && !model.empty(); ++slot) {
            const std::string bone = assets_.slotBone(o.definition.guid(), slot);
            const ts2::scene::Transform* at = bone.empty() ? nullptr : objectMaterials_.bone(model, bone);
            placed.slots.push_back(at ? std::optional<ts2::scene::Transform>(*at) : std::nullopt);
        }
        while (!placed.slots.empty() && !placed.slots.back()) {
            placed.slots.pop_back();
        }
        scene.placedObjects.push_back(std::move(placed));
        created_[o.id] = index;
        drawnTypes_[o.id] = o.definition.guid();
        drawnModels_[o.id] = o.model;
        // Built with every group its scripts show, so it is checked again only when they change. A group
        // its shape doesn't have would otherwise draw it again every frame.
        groupsCheckedAt_[o.id] = o.materialVersion;
        objectMaterials_.showAgain(o.id);
        const auto slot = static_cast<std::size_t>(o.id);
        if (slot >= objectPlaces_.size()) {
            objectPlaces_.resize(slot + 1);
        }
        if (keptPlace) {
            auto& now = scene.instances[index];
            now.transform = keptPlace->transform;
            now.level = keptPlace->level;
            objectPlaces_[slot] = keptPlace->known;
            const auto inLot = lotFrame_.rigidInverse() * now.transform;
            shadePlaced(scene, index, inLot, keptPlace->known.place.direction);
            layWallShadows(scene, index, inLot);
            relight(scene, index, inLot, now.level - scene.groundLevel);
        } else {
            // Never placed yet, so placeObjects places it.
            objectPlaces_[slot] = {ObjectPlace{.gone = true}, true};
        }
        changedInstances_.push_back(index);
        return false;
    });
    createdFor_ = world.objectsVersion();
    noteObjectsWithoutModel(scene);
}

bool LotLife::hasGeometry(const std::string& model) {
    if (model.empty() || ts2::scene::lower(model) == "nullmodel") {
        return false;
    }
    const auto [known, added] = modelGeometry_.try_emplace(model, false);
    if (added) {
        known->second = objectMaterials_.modelBox(model).has_value();
    }
    return known->second;
}

void LotLife::noteObjectsWithoutModel(const ts2::scene::Scene& scene) {
    std::unordered_set<std::uint32_t> drawn;
    for (const auto& placed : scene.placedObjects) {
        if (placed.instance < scene.instances.size() &&
            (scene.instances[placed.instance].shadowFacts.drawable || hasGeometry(placed.model))) {
            drawn.insert(placed.object);
        }
    }
    withoutModel_.clear();
    sim_->world().nextAfter(0, [&](const ts2::sim::SimObject& o) {
        if (!o.isPerson() && !o.removed && !drawn.contains(static_cast<std::uint32_t>(o.id))) {
            withoutModel_.insert(o.id);
        }
        return false;
    });
}

std::optional<std::string> LotLife::objectModelName(std::uint32_t guid, std::uint32_t named) const {
    constexpr std::uint32_t kModelNames = 0x85;
    const auto* type = sim_->code().objectType(guid);
    if (type == nullptr) {
        return std::nullopt;
    }
    const std::uint32_t row = named != 0 ? named : type->definition.field(ts2::objd::field::kDefaultModel);
    return row != 0 ? assets_.objectString(type->group, kModelNames, row) : std::nullopt;
}

std::optional<LotLife::ObjectPicture> LotLife::addObjectPicture(ts2::scene::Scene& scene, std::uint32_t guid, std::uint32_t named) {
    const auto name = objectModelName(guid, named);
    return name ? addModelPicture(scene, *name, {}) : std::nullopt;
}

std::optional<LotLife::ObjectPicture> LotLife::addPhotoBackdrop(ts2::scene::Scene& scene) {
    const std::string model = ts2::scene::kBoothBackdrop;
    const int mesh = objectMaterials_.model(model, {}, scene);
    if (mesh < 0 || static_cast<std::size_t>(mesh) >= scene.meshes.size()) {
        return std::nullopt;
    }
    return ObjectPicture{.instances = {addPictureInstance(scene, mesh, model, {})}};
}

std::optional<LotLife::ObjectPicture> LotLife::addModelPicture(ts2::scene::Scene& scene, const std::string& modelName,
                                                               const std::vector<ts2::scenegraph::MaterialOverride>& overrides) {
    const std::string model = ts2::sim::drawnModelName(modelName);
    if (model.empty()) {
        return std::nullopt;
    }
    const int mesh = objectMaterials_.model(model, overrides, scene);
    if (mesh < 0 || static_cast<std::size_t>(mesh) >= scene.meshes.size()) {
        return std::nullopt;
    }
    // The box takes in the shadows the picture hides, as the game's does.
    const auto box = objectMaterials_.modelBox(model);
    if (!box) {
        return std::nullopt;
    }
    const auto& [low, high] = *box;
    auto view = ts2::scene::modelPictureView(assets_, model + "_cres", low, high);
    if (!view) {
        return std::nullopt;
    }
    return ObjectPicture{{addPictureInstance(scene, mesh, model, {})}, std::move(*view)};
}

std::optional<LotLife::ObjectPicture> LotLife::addStoredPicture(ts2::scene::Scene& scene, std::uint32_t archive, std::int16_t owner) {
    const auto stored = ts2::sim::storedObjects(sim_->world(), sim_->code(), archive, owner);
    for (std::size_t i = 0; !stored.empty() && i < stored.front().pictures.size(); ++i) {
        if (const auto& picture = stored.front().pictures[i].picture; !assets_.hasLotPicture(picture.name)) {
            assets_.addLotPicture(picture);
        }
    }
    // Where each object's model stands, none for one that hangs in nothing drawn.
    std::vector<std::optional<ts2::scene::Transform>> places(stored.size());
    std::array<float, 3> low{1e9f, 1e9f, 1e9f}, high{-1e9f, -1e9f, -1e9f};
    ObjectPicture picture;
    for (std::size_t i = 0; i < stored.size(); ++i) {
        const auto& object = stored[i];
        std::vector<ts2::scenegraph::MaterialOverride> overrides;
        auto shapes = object.shapes;
        // The scene still knows how the lot showed an object it was loaded with.
        const auto shown = std::ranges::find(scene.placedObjects, static_cast<std::uint32_t>(object.id), &ts2::scene::PlacedObject::object);
        if (object.fromLot && shown != scene.placedObjects.end()) {
            overrides = shown->overrides;
            shapes = shown->savedBlends;
        }
        for (const auto& change : object.materials) {
            const std::string group = ts2::scene::lower(change.group);
            if (!group.empty()) {
                std::erase_if(overrides, [&](const auto& o) { return ts2::scene::lower(o.group) == group; });
                overrides.push_back({change.material, group});
            }
        }
        const int plain = object.model.empty() ? -1 : objectMaterials_.model(object.model, overrides, scene);
        if (i == 0) {
            places[i] = ts2::scene::Transform{};
        } else if (object.holder && places[*object.holder]) {
            const auto& holder = stored[*object.holder];
            const std::string bone = object.slot < assets_.containerSlotCount(holder.guid) ? assets_.slotBone(holder.guid, object.slot) : std::string();
            const auto* at = bone.empty() ? nullptr : objectMaterials_.bone(holder.model, bone);
            places[i] = at != nullptr ? *places[*object.holder] * *at : *places[*object.holder];
        }
        const auto box = places[i] && plain >= 0 ? objectMaterials_.modelBox(object.model) : std::nullopt;
        if (!box) {
            continue;
        }
        for (int corner = 0; corner < 8; ++corner) {
            std::array<float, 3> at{};
            for (std::size_t k = 0; k < 3; ++k) {
                at[k] = (corner & (1 << k)) != 0 ? box->second[k] : box->first[k];
            }
            places[i]->apply(at.data(), true);
            for (std::size_t k = 0; k < 3; ++k) {
                low[k] = std::min(low[k], at[k]);
                high[k] = std::max(high[k], at[k]);
            }
        }
        // Only a skinned model draws shapes (see animateObjects).
        const int skinned = objectMaterials_.savedMorphNames(object.model).empty() ? -1 : objectMaterials_.skinnedModel(object.model, overrides, scene);
        const auto rig = skinned >= 0 ? objectMaterials_.objectRig(object.model, {}) : nullptr;
        const bool posed = rig && !rig->nodes.empty();
        picture.instances.push_back(addPictureInstance(scene, posed ? skinned : plain, object.model, *places[i]));
        if (posed) {
            const auto clip = object.animation ? animations_.bound(rig, object.animation->name, object.animation->flipped) : nullptr;
            const float atMs = clip ? clipMs(*object.animation, clip->animation->duration, drawnMs()) : 0.0f;
            ts2::scene::poseObjectForPicture(scene, picture.instances.back(), *rig, clip.get(), atMs, shapes, picture.posed);
        }
    }
    auto view = picture.instances.empty() ? std::nullopt : ts2::scene::modelPictureView(assets_, stored.front().model + "_cres", low, high);
    if (!view) {
        removeObjectPicture(scene, picture);
        return std::nullopt;
    }
    picture.view = std::move(*view);
    return picture;
}

std::vector<LotLife::DirtPile> LotLife::dirtPiles(const ts2::scene::Scene& scene) const {
    constexpr std::size_t kGraphic = 0, kCategory = 0x3B;
    constexpr std::int16_t kDirtPile = 0x9C;
    std::vector<DirtPile> piles;
    sim_->world().nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const ts2::sim::SimObject& o) {
        if (o.data[kCategory] != kDirtPile || o.removed || !o.tile || o.isPerson() || ts2::scene::dirtPileMask(o.data[kGraphic]) == nullptr) {
            return false;
        }
        const auto placed = std::ranges::find_if(scene.placedObjects, [&](const auto& p) { return p.object == static_cast<std::uint32_t>(o.id); });
        if (placed != scene.placedObjects.end() && placed->instance < scene.instances.size() && scene.instances[placed->instance].mesh >= 0) {
            piles.push_back({o.id, o.data[kGraphic], scene.instances[placed->instance].transform});
        }
        return false;
    });
    return piles;
}

std::optional<LotLife::ObjectPicture> LotLife::addAwningPicture(ts2::scene::Scene& scene, const std::string& cap) {
    const std::string model = ts2::sim::drawnModelName(cap);
    const int mesh = model.empty() ? -1 : objectMaterials_.model(model, {}, scene);
    const auto box = model.empty() ? std::nullopt : objectMaterials_.modelBox(model);
    if (mesh < 0 || static_cast<std::size_t>(mesh) >= scene.meshes.size() || !box) {
        return std::nullopt;
    }
    constexpr float kQuarter = 1.5707964f;
    const std::array places{ts2::scene::Transform::at(0.5f, 0, 0, -kQuarter), ts2::scene::Transform::at(-0.5f, 0, 0, kQuarter)};
    std::array<float, 3> low{1e9f, 1e9f, 1e9f}, high{-1e9f, -1e9f, -1e9f};
    for (const auto& place : places) {
        for (int corner = 0; corner < 8; ++corner) {
            std::array<float, 3> at{};
            for (std::size_t i = 0; i < 3; ++i) {
                at[i] = (corner & (1 << i)) != 0 ? box->second[i] : box->first[i];
            }
            place.apply(at.data(), true);
            for (std::size_t i = 0; i < 3; ++i) {
                low[i] = std::min(low[i], at[i]);
                high[i] = std::max(high[i], at[i]);
            }
        }
    }
    auto view = ts2::scene::awningPictureView(assets_, low, high);
    if (!view) {
        return std::nullopt;
    }
    ObjectPicture picture{{}, std::move(*view)};
    for (const auto& place : places) {
        picture.instances.push_back(addPictureInstance(scene, mesh, model, place));
    }
    return picture;
}

std::optional<LotLife::ObjectPicture> LotLife::addDormerPicture(ts2::scene::Scene& scene, const std::string& name) {
    const std::string model = ts2::sim::drawnModelName(name);
    const int mesh = model.empty() ? -1 : objectMaterials_.model(model, {}, scene);
    const auto box = model.empty() ? std::nullopt : objectMaterials_.modelBox(model);
    if (mesh < 0 || static_cast<std::size_t>(mesh) >= scene.meshes.size() || !box) {
        return std::nullopt;
    }
    auto view = ts2::scene::dormerPictureView(assets_, box->first, box->second);
    if (!view) {
        return std::nullopt;
    }
    ObjectPicture picture{{}, std::move(*view)};
    picture.instances.push_back(addPictureInstance(scene, mesh, model, ts2::scene::Transform::at(0, 0, 0, 0)));
    return picture;
}

std::optional<LotLife::ObjectPicture> LotLife::addPlatformPicture(ts2::scene::Scene& scene, std::int32_t key) {
    using Kind = ts2::content::BuildScripts::Platform::Kind;
    constexpr float kTop = 0.5f, kPostFoot = -0.35f;
    const auto& scripts = assets_.buildScripts();
    const auto entry = std::ranges::find_if(scripts.platformCatalog, [&](const auto& k) { return k.key == key; });
    const auto platform = entry != scripts.platformCatalog.end() ? scripts.platforms.find(entry->product) : scripts.platforms.end();
    if (platform == scripts.platforms.end()) {
        return std::nullopt;
    }
    // A pool is a shallow basin seen from inside, its floor at the bottom. Its water isn't drawn yet.
    const bool pool = platform->second.kind == Kind::Pool;
    const float foot = pool ? -0.25f : -2.5f, floorAt = pool ? foot : kTop;
    const auto floor = scripts.platformFloors.find(entry->product);
    if (floor == scripts.platformFloors.end()) {
        return std::nullopt;
    }
    const bool diagonal = entry->variant == 1;
    auto view = ts2::scene::platformPictureView(assets_, {0, 0, 0}, {1, 1, kTop}, diagonal);
    // A floor or wallpaper shows its plain texture here, as no light map is laid on it.
    const auto pictureMaterial = [&](const std::string& pattern, bool wall) {
        const int lit = objectMaterials_.material(assets_.patternMaterial(pattern, wall), scene);
        if (lit < 0 || !assets_.litByLightMap(pattern, wall)) {
            return lit;
        }
        auto plain = scene.materials[static_cast<std::size_t>(lit)];
        plain.name += " (platform picture)";
        const auto made = std::ranges::find(scene.materials, plain.name, &ts2::scene::Material::name);
        if (made != scene.materials.end()) {
            return static_cast<int>(made - scene.materials.begin());
        }
        plain.unlit = true;
        plain.normalMap = -1;
        plain.color = {1, 1, 1, 1};
        scene.materials.push_back(std::move(plain));
        return static_cast<int>(scene.materials.size()) - 1;
    };
    const int top = pictureMaterial(floor->second, false);
    if (!view || top < 0) {
        return std::nullopt;
    }
    ts2::scene::Mesh mesh;
    mesh.name = "platform picture";
    using Corners = std::array<std::array<float, 3>, 4>;
    const auto addQuad = [](ts2::scene::Primitive& into, const Corners& corners, const std::array<float, 3>& normal, const std::array<float, 8>& uvs) {
        const auto first = static_cast<std::uint32_t>(into.positions.size() / 3);
        for (const auto& corner : corners) {
            into.positions.insert(into.positions.end(), corner.begin(), corner.end());
            into.normals.insert(into.normals.end(), normal.begin(), normal.end());
        }
        into.uvs.insert(into.uvs.end(), uvs.begin(), uvs.end());
        for (const std::uint32_t i : {0u, 1u, 2u, 0u, 2u, 3u}) {
            into.indices.push_back(first + i);
        }
    };
    ts2::scene::Primitive deck;
    deck.material = top;
    addQuad(deck, {{{0, 0, floorAt}, {1, 0, floorAt}, {1, 1, floorAt}, {0, 1, floorAt}}}, {0, 0, 1},
            pool       ? std::array<float, 8>{0, 0.3f, 0.3f, 0.3f, 0.3f, 0.75f, 0, 0.75f}
            : diagonal ? std::array<float, 8>{-0.5f, 0.5f, 0.5f, -0.5f, 1.5f, 0.5f, 0.5f, 1.5f} : std::array<float, 8>{0, 0, 0, 1, 1, 1, 1, 0});
    mesh.primitives.push_back(std::move(deck));
    const auto style = scripts.wallStyles.find(platform->second.wallStyle);
    if (style != scripts.wallStyles.end() && style->second.rendered) {
        ts2::scene::Primitive sides;
        sides.material = pictureMaterial(style->second.defaultPattern, true);
        // The wall's texture repeats twice across a side.
        constexpr std::array<float, 8> kSide{0, 1, 2, 1, 2, 0, 0, 0};
        constexpr std::array<std::array<float, 2>, 5> kRound{{{0, 1}, {0, 0}, {1, 0}, {1, 1}, {0, 1}}};
        for (std::size_t i = 0; i + 1 < kRound.size(); ++i) {
            const auto &from = pool ? kRound[i + 1] : kRound[i], &to = pool ? kRound[i] : kRound[i + 1];
            addQuad(sides, {{{from[0], from[1], foot}, {to[0], to[1], foot}, {to[0], to[1], kTop}, {from[0], from[1], kTop}}},
                    {to[1] - from[1], from[0] - to[0], 0}, kSide);
        }
        if (sides.material >= 0) {
            mesh.primitives.push_back(std::move(sides));
        }
    }
    const int block = static_cast<int>(scene.meshes.size());
    scene.meshes.push_back(std::move(mesh));
    ObjectPicture picture{{addPictureInstance(scene, block, "platform picture", {})}, std::move(*view)};
    if (platform->second.supportLayout != 0) {
        const std::string post = ts2::sim::drawnModelName(objectModelName(platform->second.supportObject).value_or(""));
        if (const int model = post.empty() ? -1 : objectMaterials_.model(post, {}, scene); model >= 0) {
            picture.instances.push_back(addPictureInstance(scene, model, post, ts2::scene::Transform::at(0.5f, 0.5f, kPostFoot, 0)));
        }
    }
    return picture;
}

std::size_t LotLife::addPictureInstance(ts2::scene::Scene& scene, int mesh, const std::string& model, const ts2::scene::Transform& place) {
    ts2::scene::Instance instance;
    instance.mesh = mesh;
    instance.name = model;
    instance.transform = place;
    instance.part = ts2::scene::Part::Object;
    instance.shadow = ts2::scene::objectshadow::Kind::None;
    std::size_t index = scene.instances.size();
    if (!freeSimInstances_.empty() && freeSimInstances_.back() < scene.instances.size()) {
        index = freeSimInstances_.back();
        freeSimInstances_.pop_back();
        scene.instances[index] = std::move(instance);
    } else {
        scene.instances.push_back(std::move(instance));
    }
    changedInstances_.push_back(index);
    return index;
}

} // namespace app
