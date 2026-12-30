// The lot's objects and Sims, as the lot saved them: placed, in their containers' slots and in
// their Sims' hands.
#include "scene/lot_scene_builder.hpp"

#include "content/lot_pictures.hpp"
#include "content/neighborhood.hpp"
#include "diag/log.hpp"
#include "formats/dbpf.hpp"
#include "formats/hash.hpp"
#include "formats/objd.hpp"
#include "formats/resource_types.hpp"
#include "scene/object_lights.hpp"
#include "scene/sim_builder.hpp"
#include "scene/sims.hpp"
#include "scene/terrain_water.hpp"
#include "sim/object_snow.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <sstream>

namespace ts2::scene::lotscene {

namespace {

// Whether a saved position is on the lot. Written so that one that isn't a number is off it.
bool onLot(float x, float y) {
    return x >= 0 && y >= 0 && x <= 256 && y <= 256;
}

// The model an object shows when its scene record names none it can load: the row of its type's
// model names (string table 0x85) that object data 0x00 gives, or OBJD field 0x48 when that is 0 or the
// object has its fallback type, which starts over.
// Row 0 means no model. Empty for none.
std::string defaultModel(Assets& assets, const content::LotObject& object) {
    constexpr std::uint32_t kModelNames = 0x85;
    const auto* definition = object.type ? assets.objectDefinition(object.type->guid) : nullptr;
    const auto group = object.type ? assets.objectGroup(object.type->guid) : std::nullopt;
    if (definition == nullptr || !group) {
        return {};
    }
    const auto own = static_cast<std::uint16_t>(object.state.data[0]);
    const std::uint16_t row = own != 0 && !object.fallback ? own : definition->field(objd::field::kDefaultModel);
    return row != 0 ? assets.objectString(*group, kModelNames, row).value_or(std::string{}) : std::string{};
}

Transform savedSlotOffset(const content::LotObject& object) {
    const auto& data = object.state.data;
    return slotOffset(data[kDrawnOffsetData], data[kDrawnOffsetData + 1], data[kDrawnOffsetData + 2], data[kDrawnOffsetData + 3]);
}

Transform movedAsSaved(const content::LotObject& object, const Transform& place) {
    const auto& data = object.state.data;
    return movedOnLot(place, data[kDrawnOffsetData], data[kDrawnOffsetData + 1], data[kDrawnOffsetData + 2], data[kDrawnOffsetData + 3]);
}

} // namespace

void LotSceneBuilder::placeObjects() {
    dbpf::Package package{path_};
    constexpr std::uint32_t kMaterial = 0x49596978, kTexture = 0x1C4A276C;
    std::map<std::uint32_t, const dbpf::IndexEntry*> sceneRecords;
    std::map<std::array<std::uint32_t, 3>, const dbpf::IndexEntry*> pictureParts;
    for (const auto& e : package.entries()) {
        if (e.key.type == types::kSceneObject) {
            sceneRecords[e.key.instance] = &e;
        } else if (e.key.type == kMaterial || e.key.type == kTexture) {
            pictureParts[{e.key.type, e.key.instance, e.key.instanceHigh}] = &e;
        }
    }
    // The pictures made on the lot (paintings, photos) that `overrides` show.
    const auto readPictures = [&](const std::vector<scenegraph::MaterialOverride>& overrides) {
        for (const auto& o : overrides) {
            const std::string name(content::lotPictureName(o.material));
            if (name.empty() || assets_.hasLotPicture(name)) {
                continue;
            }
            const auto part = [&](std::uint32_t type, const char* ending) {
                const auto key = hash::scenegraphKey(name + ending);
                const auto found = pictureParts.find({type, key.instance, key.instanceHigh});
                return found != pictureParts.end() ? package.read(*found->second) : std::vector<std::uint8_t>{};
            };
            try {
                content::LotPicture picture{name, part(kMaterial, "_txmt"), part(kTexture, "_txtr")};
                if (!picture.material.empty() && !picture.texture.empty()) {
                    assets_.addLotPicture(picture);
                }
            } catch (const std::exception& ex) {
                diag::warnOnce(std::string("lot: a picture that can't be read is left out: ") + ex.what());
            }
        }
    };
    std::map<std::uint32_t, std::size_t> byId;
    // A multi-tile object's other parts, which draw nothing, by id.
    std::map<std::uint32_t, const content::LotObject*> parts;
    std::optional<sim::SnowReach> reach;
    if (b_.season().snow && b_.season().accumulation > 0) {
        reach.emplace(lot_);
    }
    for (const auto& object : lot_.objects) {
        // The lot's grids and wall graphs run along (location[1], location[0]), which is the world here.
        const auto& h = object.state.header;
        const float x = h.location[1], y = h.location[0];
        if (!onLot(x, y)) {
            log(object, "off the lot", "");
            continue;
        }
        if (isExtraTile(assets_, object)) {
            parts[object.id] = &object;
            log(object, "part of " + std::to_string(object.state.data[kLeadTileData]), "");
            continue;
        }
        const auto record = sceneRecords.find(object.id);
        if (record == sceneRecords.end()) {
            ++stats_.withoutRecord;
            log(object, "no scene record", "");
            continue;
        }
        scenegraph::SceneObject so;
        try {
            so = scenegraph::parseSceneObject(package.read(*record->second));
        } catch (const std::exception& ex) {
            ++stats_.withoutRecord;
            log(object, ex.what(), "");
            continue;
        }
        // A record naming no model can't load one, so the object gets its own, as the game's load does.
        // A stale record of a removed object, left under an id a new object took, names none.
        // So does one with its fallback type, whose record is of the missing type's model.
        if (so.model.empty() || object.fallback) {
            so.model = defaultModel(assets_, object);
        }
        if (object.fallback) {
            so.overrides.clear();
        }
        const std::string low = lower(so.model);
        if (so.model.empty() || low == "nullmodel" || low == "nomodel") {
            log(object, "no model", so.model);
            continue;
        }
        // The material chosen for each group, kept in the object's own saved list, goes on after the
        // scene record's, as the game sets it again when the lot loads. A counter top's hole mask
        // from the scene record goes with it. A sink saved dirty in its scene record but cleaned
        // since shows clean.
        std::vector<scenegraph::MaterialOverride> chosen;
        if (object.state.tail) {
            for (const auto& m : object.state.tail->materials) {
                const bool gone = object.fallback && !assets_.byName(kMaterial, m.material + "_txmt");
                if (!m.subset.empty() && !m.material.empty() && !gone) {
                    chosen.push_back({withSavedCutout(m.material, lower(m.subset), so.overrides), m.subset});
                }
            }
        }
        so.overrides.insert(so.overrides.end(), chosen.begin(), chosen.end());
        readPictures(so.overrides);
        // The lot may have been saved in another season.
        const bool sheltered = reach && !reach->unsheltered(h.value1 - 1, x, y);
        so.model = b_.seasonModel(so.model, sheltered);
        so.overrides = b_.seasonMaterials(std::move(so.overrides), sheltered);
        // Its joints as the lot saved them: a dining chair pushed under a table is drawn that way.
        const auto saved = lot_.savedJoints.find(object.id);
        std::string boneModel;
        const int mesh = b_.withSnowModel(so.model, b_.savedPoseModel(so.model, so.overrides,
                                                                      saved != lot_.savedJoints.end()
                                                                          ? std::span<const cobject::SavedJoint>(saved->second)
                                                                          : std::span<const cobject::SavedJoint>{},
                                                                      boneModel), sheltered);
        // A model with joints and nothing to draw still places the object, as one made during play
        // is placed. The fight's cloud plays at the joints of such a model.
        constexpr std::uint32_t kCres = 0xE519C933;
        if (mesh < 0 && !assets_.byName(kCres, so.model + "_cres")) {
            ++stats_.withoutModel;
            log(object, "model not found", so.model);
            continue;
        }
        // Stair pieces (header value 4 names their staircase) stand at the height in value 3, even
        // when it is 0 and the floor under them is lower. Other objects stand on their storey's
        // floor, raised by value 3 (the pieces of a stacked chimney).
        const int level = content::gridLevel(lot_, h.value1);
        const float angle = facingAngle(object.state.data[kFacingData]);
        const auto [floorX, floorY] = floorPoint(x, y, object.state.data[kFacingData], object.state.data[kWallPlacementData]);
        const float floorZ = heights_.blended(level, floorX, floorY);
        float z = h.value4 >= 0 ? h.value3 : floorZ + h.value3;
        // Another piece reaching down into the ground (a chimney's base) ends its full width at the
        // floor above, so that its tapered top tucks into the piece standing there.
        if (const auto range = mesh >= 0 ? heightRange(mesh) : std::array<float, 3>{}; h.value4 < 0 && range[0] < -kLevelHeight) {
            z = heights_.tile(level + 1, x, y) - range[2];
        }
        // A floating object sits on the water's surface with no offset.
        const auto water = lot_.flatGrids.find(content::kWaterHeightGridInstance);
        if (const auto surface = floatingHeight(water != lot_.flatGrids.end() ? &water->second : nullptr,
                                                static_cast<std::int16_t>(object.state.data[kPlacementData]),
                                                level == content::groundGridLevel(lot_), x, y, floorZ)) {
            z = *surface;
        }
        if (const auto savedZ = savedHeight(lot_, object)) {
            z = *savedZ;
        }
        shown_.push_back({&object, mesh, so.model, movedAsSaved(object, Transform::at(x, y, z, angle)), angle, 0, boneModel, so.overrides, std::move(chosen)});
        byId[object.id] = shown_.size() - 1;
        log(object, "placed", so.model);
    }
    // Objects held in a container slot (object data 2: container id, 3: slot number) sit at that
    // slot's bone in the container's model, so each is placed after its container. A multi-tile
    // object's other part names, in its own slots, bones of the model its lead draws (a two-tile wall
    // shelf's second tile holds slot_displayslot_3 and 2): an object it holds sits on the lead's model.
    auto holderOf = [&](std::size_t i) -> const content::LotObject* {
        const auto id = static_cast<std::uint32_t>(shown_[i].object->state.data[kContainerData]);
        const auto part = parts.find(id);
        return part != parts.end() ? part->second : nullptr;
    };
    auto containerOf = [&](std::size_t i) -> std::optional<std::size_t> {
        const Shown& s = shown_[i];
        if (s.object->state.data[kContainerData] <= 0) {
            return std::nullopt;
        }
        const content::LotObject* part = holderOf(i);
        const auto id = part ? static_cast<std::uint32_t>(part->state.data[kLeadTileData]) : static_cast<std::uint32_t>(s.object->state.data[kContainerData]);
        const auto container = byId.find(id);
        if (container != byId.end() && container->second != i) {
            return container->second;
        }
        return std::nullopt;
    };
    auto placeInSlot = [&](std::size_t i, std::size_t container) {
        Shown& s = shown_[i];
        const Shown& c = shown_[container];
        const Transform& base = c.world;
        const content::LotObject* part = holderOf(i);
        const content::LotObject& holder = part ? *part : *c.object;
        std::string name;
        if (holder.type) {
            name = assets_.slotBone(holder.type->guid, static_cast<std::size_t>(s.object->state.data[kSlotData]));
        }
        const Transform* bone = name.empty() ? nullptr : b_.bone(c.boneModel, name);
        const Transform slot = bone ? base * *bone : base;
        // The scene record keeps where it sits as seen from its holder's slot, in its root joint
        // ("<name>_objt"): a dish turned on a plate keeps its turn. Its own direction doesn't follow
        // the plate it sits on, so it counts only for records saved without joints.
        if (const auto saved = lot_.savedJoints.find(s.object->id); saved != lot_.savedJoints.end()) {
            const auto root = std::find_if(saved->second.begin(), saved->second.end(),
                                           [](const cobject::SavedJoint& j) { return j.name.ends_with("_objt"); });
            // A broken record's turn that isn't a unit one is made one, so it can't scale the object.
            std::array<float, 4> turn{};
            float length = 0;
            if (root != saved->second.end()) {
                turn = root->rotation;
                length = std::sqrt(turn[0] * turn[0] + turn[1] * turn[1] + turn[2] * turn[2] + turn[3] * turn[3]);
            }
            if (root != saved->second.end() && std::ranges::all_of(root->translation, [](float v) { return std::isfinite(v); }) &&
                std::isfinite(length) && length > 1e-6f) {
                for (float& v : turn) {
                    v /= length;
                }
                s.world = slot * Transform::of(root->translation, turn);
                ++stats_.inSlots;
                return;
            }
        }
        // Without one, its saved direction is the slot's rounded to 45 degrees unless the player turned
        // the object on it: keep whole quarter turns of difference.
        const float slotYaw = std::atan2(slot.m[4], slot.m[0]);
        const float turn = std::round(std::remainder(s.yaw - slotYaw, 2 * kPi) / (kPi / 2)) * (kPi / 2);
        s.world = slot * savedSlotOffset(*s.object) * Transform::at(0, 0, 0, turn);
        ++stats_.inSlots;
    };
    // A chain of containers is followed without recursion (a broken lot could chain thousands)
    // and placed from its outermost container in. A loop of containers is cut where it closes.
    std::vector<int> placed(shown_.size(), 0);  // 0 not yet, 1 in the chain being placed, 2 done
    std::vector<std::size_t> chain;
    for (std::size_t i = 0; i < shown_.size(); ++i) {
        chain.clear();
        for (std::optional<std::size_t> k = i; k && placed[*k] == 0; k = containerOf(*k)) {
            placed[*k] = 1;
            chain.push_back(*k);
        }
        for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
            const auto container = containerOf(*it);
            if (container && placed[*container] == 2) {
                placeInSlot(*it, *container);
            }
            placed[*it] = 2;
        }
        shown_[i].instance = b_.scene().instances.size();
        const std::string name = std::to_string(shown_[i].object->id) + " " + shown_[i].model;
        const int level = content::gridLevel(lot_, shown_[i].object->state.header.value1);
        Instance* instance = b_.place(shown_[i].mesh, name, shown_[i].world, Part::Object, level);
        if (instance == nullptr) {
            // A model with nothing to draw gets an instance with no mesh, which only gives its place.
            instance = &b_.scene().instances.emplace_back();
            instance->mesh = -1;
            instance->name = name;
            instance->transform = shown_[i].world;
            instance->part = Part::Object;
            instance->level = level;
        }
        {
            instance->object = shown_[i].object->id;
            PlacedObject record{shown_[i].object->id, shown_[i].instance, Transform{}, {}};
            record.model = shown_[i].model;
            record.overrides = shown_[i].overrides;
            record.chosen = shown_[i].chosen;
            if (const auto saved = lot_.savedJoints.find(shown_[i].object->id); saved != lot_.savedJoints.end()) {
                record.savedJoints = saved->second;
            }
            if (const auto blends = lot_.savedBlends.find(shown_[i].object->id); blends != lot_.savedBlends.end()) {
                record.savedBlends = blends->second;
            }
            if (shown_[i].object->type) {
                for (std::size_t slot = 0; slot < assets_.containerSlotCount(shown_[i].object->type->guid); ++slot) {
                    const std::string bone = assets_.slotBone(shown_[i].object->type->guid, slot);
                    const Transform* at = bone.empty() ? nullptr : b_.bone(shown_[i].boneModel, bone);
                    record.slots.push_back(at ? std::optional<Transform>(*at) : std::nullopt);
                }
                while (!record.slots.empty() && !record.slots.back()) {
                    record.slots.pop_back();
                }
            }
            if (const std::string* joint = b_.followJoint(shown_[i].boneModel)) {
                if (const Transform* at = b_.bone(shown_[i].boneModel, *joint)) {
                    record.followJoint = *joint;
                    record.followRest = *at;
                }
            }
            b_.scene().placedObjects.push_back(std::move(record));
            instance->sunTest = sunTestOf(*shown_[i].object);
            if (instance->sunTest == SunTest::NodePosition) {
                instance->lightGroup = LightGroup::Portals;
            }
            instance->shadowFacts = shadowFactsOf(*shown_[i].object, shown_[i].model, shown_[i].mesh);
            instance->objectType = static_cast<std::uint16_t>(instance->shadowFacts.type);
            instance->shadow = objectshadow::requested(instance->shadowFacts);
            if (instance->shadow == objectshadow::Kind::Sun || instance->shadow == objectshadow::Kind::Live) {
                instance->shadowMesh = b_.model(shown_[i].model, {});
            }
            instance->shadowFacing = static_cast<std::uint8_t>((2 - shown_[i].object->state.data[kFacingData]) & 7);
            drawRug(*instance, shown_[i]);
        }
        ++stats_.objects;
    }
}

// What the game reads from an object to choose its shadow (see objectshadow).
objectshadow::Facts LotSceneBuilder::shadowFactsOf(const content::LotObject& object, const std::string& model, int mesh) {
    objectshadow::Facts f;
    const auto* d = object.type ? assets_.objectDefinition(object.type->guid) : nullptr;
    f.type = d ? d->field(objd::field::kType) : 0;
    f.data8 = object.state.data[8];
    f.data13 = object.state.data[0x0D];
    f.data68 = object.state.data[0x44];
    f.data42 = object.state.data[0x2A];
    const auto& meshes = b_.scene().meshes;
    if (mesh >= 0 && static_cast<std::size_t>(mesh) < meshes.size()) {
        const auto& primitives = meshes[static_cast<std::size_t>(mesh)].primitives;
        f.drawable = !primitives.empty() && lower(model) != "nullmodel";
        f.hasShadowGroups = std::ranges::any_of(primitives, [](const Primitive& p) { return objectshadow::isShadowGroup(p.group); });
    }
    return f;
}

// A rug draws its texinfo model (see layRug). One without a texinfo model keeps its own model.
void LotSceneBuilder::drawRug(Instance& instance, const Shown& shown) {
    if (instance.objectType != kRugType || instance.mesh < 0) {
        return;
    }
    const int texinfo = b_.model(shown.model + "texinfo", shown.overrides);
    if (texinfo < 0) {
        return;
    }
    makeFloorLightMaps();
    const auto& ownParts = b_.scene().meshes[static_cast<std::size_t>(instance.mesh)].primitives;
    const int texture = ownParts.empty() ? -1 : ownParts.front().material;
    const auto* definition = shown.object->type ? assets_.objectDefinition(shown.object->type->guid) : nullptr;
    layRug(b_.scene(), instance, texinfo, texture, instance.mesh, instance.transform, false, definition != nullptr && showsOwnColor(*definition));
}

// Doors and windows are tested where their parts stand in their wall. The game never tests stairs,
// so they stay sunlit in a building's shadow. With lights by type they are tested just above their
// top, as a step's middle lies under the floor it leads to.
SunTest LotSceneBuilder::sunTestOf(const content::LotObject& object) {
    constexpr std::uint16_t kDoor = 8, kWindow = 9, kStairs = 10, kModularStairs = 11, kModularStairsPortal = 12;
    const auto* d = object.type ? assets_.objectDefinition(object.type->guid) : nullptr;
    const auto kind = d ? d->field(objd::field::kType) : 0;
    if (kind == kDoor || kind == kWindow) {
        return SunTest::NodePosition;
    }
    const bool stairs = kind == kStairs || kind == kModularStairs || kind == kModularStairsPortal;
    if (stairs) {
        return objectlights::lightsByType() ? SunTest::AboveTop : SunTest::Never;
    }
    return SunTest::BoxCentre;
}

// The Sims saved on the lot, each in what it wears: its parts from its character file, found by
// the Sim's object GUID. They stand on their storey's floor.
void LotSceneBuilder::placeSims() {
    if (!b_.placeSims()) {
        return;
    }
    std::vector<const content::LotObject*> sims;
    for (const auto& object : lot_.objects) {
        if (object.type && object.type->kind == objt::kPersonKind) {
            sims.push_back(&object);
        }
    }
    if (sims.empty()) {
        return;
    }
    const auto& floorHeight = b_.scene().floorHeight;
    std::map<std::uint32_t, std::filesystem::path> files;
    for (const auto& file : content::characterFiles(content::neighborhoodOfLot(path_))) {
        try {
            dbpf::Package package{file};
            for (const auto& e : package.entries()) {
                if (e.key.type == types::kObjectDefinition) {
                    files.emplace(objd::parse(package.read(e)).guid(), file);
                    break;
                }
            }
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("lot: an object file that can't be read is left out: ") + ex.what());
        }
    }
    for (const auto* sim : sims) {
        const auto& h = sim->state.header;
        const float x = h.location[1], y = h.location[0];
        const auto file = files.find(sim->type->guid);
        if (!onLot(x, y) || file == files.end()) {
            log(*sim, file == files.end() ? "no character file" : "off the lot", "");
            continue;
        }
        const Assets::CharacterInUse inUse(assets_, file->second);
        const SimLook look = simLook(assets_, file->second);
        const float angle = facingAngle(sim->state.data[kFacingData]);
        const int level = content::gridLevel(lot_, h.value1);
        const Transform at = Transform::at(x, y, heights_.tile(level, x, y), angle);
        // Standing, as the game shows an idle Sim: its age's idle loop, played from its start.
        const std::string idle = standingIdle(assets_, look.age, look.species);
        std::vector<Transform> world;
        Actor actor = buildSim(b_, rigs_, look, at, level, std::to_string(sim->id), idle, world);
        actor.object = sim->id;
        actor.simType = sim->type->guid;
        actor.basePose = standingPose(assets_, look.age, look.species);
        if (const auto saved = lot_.savedJoints.find(sim->id); saved != lot_.savedJoints.end()) {
            actor.savedJoints = saved->second;
        }
        actor.floorHeight = floorHeight;
        for (const auto& bone : simSlotBones(assets_, file->second)) {
            actor.slotNodes.push_back(actor.rig && !bone.empty() ? actor.rig->find(bone) : -1);
        }
        for (const auto& bone : simSlotBones(assets_, file->second, true)) {
            actor.targetNodes.push_back(actor.rig && !bone.empty() ? actor.rig->find(bone) : -1);
        }
        holdBySim(*sim, file->second, actor, world);
        b_.scene().actors.push_back(std::move(actor));
        ++stats_.sims;
        log(*sim, "placed", file->second.filename().string());
    }
}

// Objects a Sim holds (a ring, the plumbob over the selected Sim) go to the bone of the Sim's slot
// they are in, and follow it as the Sim moves. Through holders with no model of their own (the
// head slots holder), whose own slot offsets aren't known, they go to the holder's place. `world` is
// the Sim's rig as it stands now.
void LotSceneBuilder::holdBySim(const content::LotObject& sim, const std::filesystem::path& characterFile, Actor& actor,
                                const std::vector<Transform>& world) {
    std::map<std::uint32_t, const content::LotObject*> objects;
    for (const auto& o : lot_.objects) {
        objects[o.id] = &o;
    }
    // The rig node an object is held at, through its containers: -1 at the Sim's own place,
    // nullopt when not held by the Sim.
    std::map<std::uint32_t, std::optional<int>> held;
    auto node = [&](auto&& self, std::uint32_t id, int depth) -> std::optional<int> {
        if (id == sim.id) {
            return -1;
        }
        const auto o = objects.find(id);
        if (o == objects.end() || depth > 8 || o->second->state.data[kContainerData] <= 0) {
            return std::nullopt;
        }
        const auto container = static_cast<std::uint32_t>(o->second->state.data[kContainerData]);
        if (const auto it = held.find(id); it != held.end()) {
            return it->second;
        }
        std::optional<int> result;
        if (container == sim.id) {
            const std::string bone = simSlotBone(assets_, characterFile, static_cast<std::size_t>(o->second->state.data[kSlotData]));
            result = actor.rig && !bone.empty() ? actor.rig->find(bone) : -1;
        } else {
            result = self(self, container, depth + 1);
        }
        held[id] = result;
        return result;
    };
    for (auto& s : shown_) {
        if (s.object->state.data[kContainerData] <= 0) {
            continue;
        }
        if (const auto n = node(node, s.object->id, 0)) {
            const Transform offset = savedSlotOffset(*s.object);
            s.world = (*n >= 0 && static_cast<std::size_t>(*n) < world.size() ? actor.place * world[static_cast<std::size_t>(*n)]
                                                                               : actor.place) *
                      offset;
            b_.scene().instances[s.instance].transform = s.world;
            actor.held.push_back({s.instance, *n, offset});
        }
    }
}

// The lowest and highest points of a mesh, below and above its origin, and the highest point still
// at the mesh's full width (on the edge of its footprint).
std::array<float, 3> LotSceneBuilder::heightRange(int mesh) const {
    const auto& primitives = b_.scene().meshes[static_cast<std::size_t>(mesh)].primitives;
    std::array<float, 4> box{1e9f, 1e9f, -1e9f, -1e9f};
    std::array<float, 3> r{1e9f, -1e9f, -1e9f};
    for (const auto& p : primitives) {
        for (std::size_t i = 0; i + 2 < p.positions.size(); i += 3) {
            box = {std::min(box[0], p.positions[i]), std::min(box[1], p.positions[i + 1]), std::max(box[2], p.positions[i]),
                   std::max(box[3], p.positions[i + 1])};
            r[0] = std::min(r[0], p.positions[i + 2]);
            r[1] = std::max(r[1], p.positions[i + 2]);
        }
    }
    constexpr float eps = 1e-3f;
    for (const auto& p : primitives) {
        for (std::size_t i = 0; i + 2 < p.positions.size(); i += 3) {
            const float x = p.positions[i], y = p.positions[i + 1];
            if (std::abs(x - box[0]) < eps || std::abs(x - box[2]) < eps || std::abs(y - box[1]) < eps || std::abs(y - box[3]) < eps) {
                r[2] = std::max(r[2], p.positions[i + 2]);
            }
        }
    }
    return r;
}

} // namespace ts2::scene::lotscene

namespace ts2::scene {

bool showsOwnColor(const objd::ObjectDefinition& definition) {
    constexpr std::uint16_t kOwnColor = 3;
    return definition.field(objd::field::kType) == kRugType && definition.field(objd::field::kRugColor) == kOwnColor;
}

bool layRug(Scene& scene, Instance& instance, int texinfo, int texture, int own, const Transform& inLot, bool replace,
            bool ownColor) {
    const auto meshCount = static_cast<int>(scene.meshes.size());
    if (!scene.lightMaps || !scene.floorHeight || texinfo < 0 || texinfo >= meshCount || own >= meshCount || instance.level < 0 ||
        static_cast<std::size_t>(instance.level) >= scene.lightMaps->floors.size() || (replace && (instance.mesh < 0 || instance.mesh >= meshCount))) {
        return false;
    }
    const int lightMap = scene.lightMaps->floors[static_cast<std::size_t>(instance.level)];
    if (lightMap < 0 || static_cast<std::size_t>(lightMap) >= scene.images.size()) {
        return false;
    }
    // The floor light maps hold 8 texels a tile, over the floor grid.
    const float mapWidth = static_cast<float>(scene.images[static_cast<std::size_t>(lightMap)].width / 8);
    const float mapHeight = static_cast<float>(scene.images[static_cast<std::size_t>(lightMap)].height / 8);
    if (!(mapWidth > 0) || !(mapHeight > 0)) {
        return false;
    }
    const int level = instance.level;
    const bool ground = level == scene.groundLevel;
    const int storey = level - scene.groundLevel + 1;
    const Transform toModel = inLot.rigidInverse();
    Mesh rug = scene.meshes[static_cast<std::size_t>(texinfo)];
    rug.recipe.reset();  // built again from its file, it would no longer be laid
    rug.name = scene.meshes[static_cast<std::size_t>(texinfo)].name + " rug";
    for (Primitive& p : rug.primitives) {
        const std::size_t count = p.positions.size() / 3;
        std::vector<float> world(p.positions.begin(), p.positions.begin() + static_cast<std::ptrdiff_t>(count * 3));
        for (std::size_t v = 0; v < count; ++v) {
            inLot.apply(&world[v * 3], true);
        }
        const std::vector<float> placed = world;
        p.lightUvs.assign(count * 2, 0);
        // Each vertex takes the light-map place of the tile under its triangle's centre, and that
        // tile quarter's stage height. Above the ground each tile keeps to its own texels, as floors
        // there do. The game nudges rugs toward the camera, but here that loses to the floor's depth
        // at a slant, so rugs lie as far above the floor as the floor lies above its corners.
        auto lay = [&](std::size_t v, float tileX, float tileY, float lift) {
            if (v >= count) {
                return;
            }
            float* at = &world[v * 3];
            if (ground) {
                p.lightUvs[v * 2] = at[0] / mapWidth;
                p.lightUvs[v * 2 + 1] = at[1] / mapHeight;
                at[2] = scene.floorHeight(storey, at[0], at[1]) + 2 * kFloorLift + lift;
            } else {
                const float fx = std::clamp(at[0] - tileX, 0.0f, 1.0f), fy = std::clamp(at[1] - tileY, 0.0f, 1.0f);
                p.lightUvs[v * 2] = (tileX + (0.5f + 7 * fx) / 8) / mapWidth;
                p.lightUvs[v * 2 + 1] = (tileY + (0.5f + 7 * fy) / 8) / mapHeight;
                at[2] = placed[v * 3 + 2] + 2 * kFloorLift + lift;
            }
        };
        const std::size_t corners = p.indices.empty() ? count : p.indices.size();
        auto vertexAt = [&](std::size_t k) { return p.indices.empty() ? k : static_cast<std::size_t>(p.indices[k]); };
        for (std::size_t k = 0; k + 2 < corners; k += 3) {
            float cx = 0, cy = 0;
            for (std::size_t c = 0; c < 3; ++c) {
                const std::size_t v = vertexAt(k + c);
                if (v < count) {
                    cx += world[v * 3] / 3;
                    cy += world[v * 3 + 1] / 3;
                }
            }
            // The quarter is the triangle from the tile's nearest edge to its centre: low x, high y,
            // high x, low y in the floor grid's order.
            const float tileX = std::floor(cx), tileY = std::floor(cy);
            const float dx = cx - tileX - 0.5f, dy = cy - tileY - 0.5f;
            const std::size_t quarter = std::abs(dx) > std::abs(dy) ? (dx < 0 ? 0 : 2) : (dy > 0 ? 1 : 3);
            const bool stage = scene.stageQuarter && std::abs(tileX) < 1.0e6f && std::abs(tileY) < 1.0e6f &&
                               scene.stageQuarter(level, static_cast<int>(tileX), static_cast<int>(tileY), quarter);
            for (std::size_t c = 0; c < 3; ++c) {
                lay(vertexAt(k + c), tileX, tileY, stage ? kStageHeight : 0.0f);
            }
        }
        for (std::size_t v = 0; v < count; ++v) {
            toModel.apply(&world[v * 3], true);
            std::copy_n(&world[v * 3], 3, &p.positions[v * 3]);
        }
        // The texture is the own model's first part's, whatever the texinfo model's material names.
        const int source = texture >= 0 && static_cast<std::size_t>(texture) < scene.materials.size() ? texture : p.material;
        if (source < 0 || static_cast<std::size_t>(source) >= scene.materials.size()) {
            continue;
        }
        const std::string name = scene.materials[static_cast<std::size_t>(source)].name + (ownColor ? " coloured rug" : " rug");
        const auto made = std::find_if(scene.materials.begin(), scene.materials.end(), [&](const Material& m) { return m.name == name; });
        if (made != scene.materials.end()) {
            p.material = static_cast<int>(made - scene.materials.begin());
            continue;
        }
        Material m = scene.materials[static_cast<std::size_t>(source)];
        m.name = name;
        m.alpha = AlphaMode::Blend;
        m.clamp = !ownColor;
        m.unlit = ownColor;
        m.neverWritesDepth = true;
        m.takesTextureLight = false;
        m.takesSnow = false;  // the ground's thin snow lies over it
        m.layer = -2;
        scene.materials.push_back(std::move(m));
        p.material = static_cast<int>(scene.materials.size()) - 1;
    }
    // It is clicked as its own model is.
    if (own >= 0) {
        const Mesh& ownMesh = scene.meshes[static_cast<std::size_t>(own)];
        rug.pick = ownMesh.pickRead ? ownMesh.pick : ownMesh.primitives;
        for (Primitive& p : rug.pick) {
            p.material = -1;
        }
        rug.pickRead = true;
    }
    if (replace) {
        scene.meshes[static_cast<std::size_t>(instance.mesh)] = std::move(rug);
    } else {
        scene.meshes.push_back(std::move(rug));
        instance.mesh = static_cast<int>(scene.meshes.size()) - 1;
    }
    if (ownColor) {
        return true;
    }
    instance.lightMap = lightMap;
    if (static_cast<std::size_t>(instance.level) < scene.lightMaps->floorIncidence.size()) {
        instance.incidenceMap = scene.lightMaps->floorIncidence[static_cast<std::size_t>(instance.level)];
    }
    instance.lightMapGain = 1.6f;
    instance.lightMapOnly = true;
    return true;
}

void liftRug(Instance& instance, int own) {
    const Instance unlaid;
    instance.mesh = own;
    instance.lightMap = unlaid.lightMap;
    instance.incidenceMap = unlaid.incidenceMap;
    instance.lightMapGain = unlaid.lightMapGain;
    instance.lightMapOnly = unlaid.lightMapOnly;
}

} // namespace ts2::scene
