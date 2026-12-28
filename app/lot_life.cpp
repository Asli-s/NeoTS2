#include "lot_life.hpp"
#include "lot_life_clips.hpp"

#include "diag/log.hpp"
#include "formats/propset.hpp"
#include "scene/look_at.hpp"
#include "scene/pool_water.hpp"
#include "sim/made_wardrobe.hpp"
#include "sim/object_model.hpp"
#include "sim/route_goals.hpp"
#include "sim/selection.hpp"
#include "sim/snap.hpp"
#include "sim/turn.hpp"

#include <algorithm>
#include <chrono>
#include <climits>
#include <cmath>
#include <exception>
#include <format>
#include <functional>
#include <limits>
#include <set>
#include <string>

namespace app {

namespace {

// Object data 2 and 3: the object something is held by and its slot there.
constexpr std::size_t kContainerField = 2, kSlotField = 3;

// How many times real time the speed clock runs at each speed.
float clockRate(ts2::sim::Speed speed) {
    return speed == ts2::sim::Speed::Ultra ? 21.0f : speed == ts2::sim::Speed::High ? 3.0f : 1.0f;
}

bool lookLeftRoom(const ts2::sim::World& world, const ts2::sim::SimObject& sim, const ts2::sim::LookTarget& target) {
    constexpr std::size_t kRoomField = 0x1D;
    const auto* current = sim.look.current();
    const auto* object = target.checksRoom && current != nullptr && current->id == target.request ? world.find(target.object) : nullptr;
    return object != nullptr && object->data[kRoomField] != sim.data[kRoomField];
}

// How far ahead a walk's way is read where the Sim hasn't moved yet (route slivers shorter than this don't turn it).
constexpr float kRouteAhead = 0.01f;

// Sets `held` to the scene instances of the objects Sims hold, with what hangs in their slots (see
// LotLife::hangInAnimated). It is made again only when they change, as it is asked for every frame.
void heldInstances(const ts2::scene::Scene& scene, std::set<std::size_t>& held) {
    thread_local std::vector<std::size_t> now;
    now.clear();
    for (const auto& actor : scene.actors) {
        for (const auto& h : actor.held) {
            now.push_back(h.instance);
        }
    }
    // Objects nest a few deep at most (food in a bowl in the hand). The cap stops a broken lot's
    // containers that hold each other.
    constexpr int kMaxNesting = 8;
    for (int depth = 0; depth < kMaxNesting; ++depth) {
        const std::size_t found = now.size();
        for (const auto& actor : scene.objectActors) {
            const bool inHand = std::any_of(actor.skinned.begin(), actor.skinned.end(), [&](const ts2::scene::Actor::Skinned& s) {
                return std::find(now.begin(), now.end(), s.instance) != now.end();
            });
            for (const auto& h : actor.held) {
                if (inHand && std::find(now.begin(), now.end(), h.instance) == now.end()) {
                    now.push_back(h.instance);
                }
            }
        }
        if (now.size() == found) {
            break;
        }
    }
    std::sort(now.begin(), now.end());
    now.erase(std::unique(now.begin(), now.end()), now.end());
    if (!std::equal(now.begin(), now.end(), held.begin(), held.end())) {
        held = std::set<std::size_t>(now.begin(), now.end());
    }
}

// Where a Sim is drawn: where the simulation has it, a walking Sim as far along its route as it gets
// by `nowMs` (the simulation moves it a step at a time), facing the route's way there. A Sim turning
// in place stays at the heading it turns from, and its turn clip turns the body, as the game draws it.
struct SimFrame {
    float x = 0, y = 0;  // route coordinates
    float heading = 0;
    std::optional<float> pathHeading;  // while walking
    float walked = 0;                  // along the route, while walking
};
SimFrame simFrame(const ts2::sim::SimObject& sim, double nowMs) {
    SimFrame f;
    f.x = static_cast<float>(sim.x) / 65536.0f;
    f.y = static_cast<float>(sim.y) / 65536.0f;
    f.heading = sim.heading ? *sim.heading : ts2::sim::compassHeading(sim.data[1]);
    if (sim.turning) {
        f.heading = sim.turning->start;
    }
    // A walk's turns on the spot are drawn as turns, from where they start.
    if (sim.walking && sim.walking->turn) {
        f.heading = sim.walking->turn->from;
    }
    if (sim.walking && ts2::sim::alongPlan(*sim.walking)) {
        const auto& walk = *sim.walking;
        f.walked = ts2::sim::walkedAt(walk.plan, static_cast<float>(std::max(0.0, nowMs - walk.startMs)));
        const auto at = ts2::sim::walkPoint(walk, f.walked);
        f.x = at.x;
        f.y = at.y;
        // Where the walk hasn't moved yet, the route's way just ahead. A step keeps the Sim's facing.
        const auto way = at.heading ? at.heading : ts2::sim::walkPoint(walk, kRouteAhead).heading;
        if (way && !walk.plan.keepsFacing) {
            f.heading = *way;
            f.pathHeading = way;
        }
    }
    return f;
}

// How high a Sim stands at (x, y) on its level: on the floor, 0.75 above it on a stage, or at a pool's
// water surface, which the swim clips hang the body below. The pool's region decides it, not whether
// the Sim swims, so a Sim snapped in for a dive stands there as the clip falls to the surface. The
// scene's x is the lot's y.
float standHeight(const ts2::scene::Actor& actor, const ts2::sim::World& world, std::int32_t level, float x, float y) {
    constexpr std::int32_t kLevelBelowGround = 0;
    if (world.standsInPool(level - 1, x, y)) {
        return ts2::scene::poolwater::surfaceHeight(actor.floorHeight(kLevelBelowGround, x, y));
    }
    return actor.floorHeight(level, x, y) + world.standingLift(level - 1, x, y);
}

// A Sim in the sea stands on the sea bed and its scripts lift it for the pools' idle clips. Swimming
// clips hold the body at the surface themselves, and clips along a route play without the lift.
float drawnLift(const ts2::sim::SimObject& sim) {
    constexpr float kHundredth = 0.01f;
    return sim.walking && sim.walking->started ? 0.0f : kHundredth * static_cast<float>(sim.drawnOffset.height);
}

constexpr std::size_t kCensorFlags = 0x1E;  // person data, see ts2::scene::CensorFlag

// Draws a Sim in an object's slot (a seat, a stair step) at the slot's bone and turned as it is, as the
// game does, so a stair's slots stand a step higher each. The Sim's drawn offset counts from that
// bone, which puts a pet on a sofa's cushion. `slotAt` places an object's slot (see
// LotLife::slotPlace) and `partSlot` one of a multi-tile part drawn by its lead (a double bed's far side).
// A Sim carried in another Sim's slot hangs at that slot's bone once posed (see Actor::carrier), and
// until then stands at its last pose (`pose`) while in the same slot, else at its carrier's place.
void placeSim(ts2::scene::Actor& actor, const ts2::sim::World& world, const ts2::sim::SimObject& sim, const SimFrame& frame,
              const ts2::scene::Scene& scene,
              const std::function<std::optional<ts2::scene::Transform>(const ts2::scene::PlacedObject&, std::size_t slot)>& slotAt,
              const std::function<std::optional<ts2::scene::Transform>(std::int16_t part, std::size_t slot)>& partSlot,
              const ts2::scene::ScenePose* pose) {
    const std::pair<std::uint32_t, std::size_t> lastHold{actor.carrier, actor.carrierSlot};
    actor.carrier = 0;
    if (sim.x == ts2::sim::kOffLot || sim.y == ts2::sim::kOffLot) {
        // Out of the world (a Sim gone onto a school bus): not drawn, as an unplaced object isn't.
        actor.place.m.fill(0.0f);
        return;
    }
    if (!actor.floorHeight) {
        return;
    }
    if (const std::int16_t holder = sim.data[kContainerField]; holder > 0 && sim.data[kSlotField] >= 0) {
        actor.carrierOffset = slotOffsetOf(sim.drawnOffset);
        // Where the bone was last posed counts only while the Sim hangs in the slot it hung in then.
        const auto lastBone = [&]() -> const ts2::scene::Transform* {
            if (pose == nullptr || lastHold != std::pair{static_cast<std::uint32_t>(holder), static_cast<std::size_t>(sim.data[kSlotField])}) {
                return nullptr;
            }
            const auto last = pose->carried.find(actor.object);
            return last != pose->carried.end() ? &last->second : nullptr;
        };
        const auto carrier = std::find_if(scene.actors.begin(), scene.actors.end(),
                                          [&](const ts2::scene::Actor& a) { return a.object == static_cast<std::uint32_t>(holder); });
        if (carrier != scene.actors.end() && &*carrier != &actor) {
            actor.carrier = carrier->object;
            actor.carrierSlot = static_cast<std::size_t>(sim.data[kSlotField]);
            // Just snapped in, it hangs at the slot's bone as the carrier was last posed, so the clips it
            // starts there have the slot as their place, as the game's do.
            actor.place = carrier->place;
            if (pose != nullptr) {
                const auto index = static_cast<std::size_t>(carrier - scene.actors.begin());
                const auto nodes = std::find_if(pose->nodes.begin(), pose->nodes.end(), [&](const auto& n) { return n.first == index; });
                const int node = actor.carrierSlot < carrier->slotNodes.size() ? carrier->slotNodes[actor.carrierSlot] : -1;
                if (const auto* last = lastBone()) {
                    actor.place = *last * actor.carrierOffset;
                } else if (nodes != pose->nodes.end() && node >= 0 && static_cast<std::size_t>(node) < nodes->second.size()) {
                    actor.place = carrier->place * nodes->second[static_cast<std::size_t>(node)] * actor.carrierOffset;
                }
            }
            return;
        }
        const auto container = std::find_if(scene.placedObjects.begin(), scene.placedObjects.end(),
                                            [&](const ts2::scene::PlacedObject& c) { return c.object == static_cast<std::uint32_t>(holder); });
        const auto slot = static_cast<std::size_t>(sim.data[kSlotField]);
        // In a slot of an object drawn by its clips (a car's seat), it hangs at the slot's bone as the
        // object is drawn, as a carried Sim does.
        const auto drawn = std::find_if(scene.objectActors.begin(), scene.objectActors.end(),
                                        [&](const ts2::scene::Actor& a) { return a.object == static_cast<std::uint32_t>(holder); });
        if (drawn != scene.objectActors.end() && slot < drawn->slotNodes.size() && drawn->slotNodes[slot] >= 0) {
            actor.carrier = drawn->object;
            actor.carrierSlot = slot;
            if (const auto* last = lastBone()) {
                actor.place = *last * actor.carrierOffset;
                return;
            }
        }
        if (container != scene.placedObjects.end() && container->instance < scene.instances.size()) {
            if (const auto at = slotAt(*container, slot)) {
                actor.place = *at * actor.carrierOffset;
                return;
            }
        }
        if (const auto at = partSlot(holder, slot)) {
            actor.place = *at * actor.carrierOffset;
            return;
        }
    }
    const float x = frame.y;  // the lot's x and y are the position's y and x
    const float y = frame.x;
    actor.place = actor.lotFrame * ts2::scene::Transform::at(x, y, standHeight(actor, world, sim.level, x, y) + drawnLift(sim),
                                                             ts2::sim::drawnHeading(frame.heading));
}

// A Sim and what it holds are on the storey the simulation has the Sim on (1 = ground), so a view
// of a lower storey hides them as it hides objects up there.
void setSimStorey(ts2::scene::Scene& scene, const ts2::scene::Actor& actor, int level) {
    const int storey = scene.groundLevel + level - 1;
    for (const auto& part : actor.skinned) {
        if (part.instance < scene.instances.size()) {
            scene.instances[part.instance].level = storey;
        }
    }
    for (const auto& held : actor.held) {
        if (held.instance < scene.instances.size()) {
            scene.instances[held.instance].level = storey;
        }
    }
}

// A Sim's looks are in its character file, or for a Sim without one in its object's group.
std::optional<std::int16_t> outfitProperty(ts2::sim::LotSimulation& sim, ts2::scene::OutfitProperties& outfits,
                                           std::int16_t neighbor, std::uint16_t category, std::uint16_t property) {
    if (const auto file = sim.characterFile(neighbor)) {
        return outfits.get(*file, category, property);
    }
    const auto group = sim.characterGroup(neighbor);
    return group ? std::optional<std::int16_t>(outfits.get(*group, category, property)) : std::nullopt;
}

} // namespace

ts2::scene::Transform slotOffsetOf(const ts2::sim::SimObject::DrawnOffset& offset) {
    return ts2::scene::slotOffset(offset.x, offset.y, offset.height, offset.turn);
}

void LotLife::OwnAnimations::noteStarts(const ts2::sim::SimObject& object, const ts2::scene::Transform& place, bool walks,
                                        const std::optional<ts2::scene::Transform>& hung,
                                        const std::optional<ts2::scene::Transform>& snapped,
                                        std::pair<std::int16_t, std::int16_t> holderSlot) {
    const auto drawn = [&](const Started& s) {
        const auto is = [&](const std::optional<ts2::sim::PlayingAnimation>& a) { return a && a->startMs == s.startMs && a->name == s.name; };
        return is(current) || is(previous) || is(held) ||
               std::any_of(object.overlays.begin(), object.overlays.end(),
                           [&](const ts2::sim::PlayingOverlay& o) { return o.startMs == s.startMs && o.name == s.name; });
    };
    std::erase_if(started, [&](const auto& s) { return !drawn(s); });
    // Out of the world the Sim has no place (see placeSim). Its clips take the place it has once it is
    // back, so a taxi driver snapped into the seat while the car is still off the lot sits at the seat.
    if (object.x == ts2::sim::kOffLot || object.y == ts2::sim::kOffLot) {
        return;
    }
    const auto note = [&](const std::string& name, double startMs) {
        if (std::none_of(started.begin(), started.end(), [&](const auto& s) { return s.startMs == startMs && s.name == name; })) {
            Started& s = started.emplace_back(Started{name, startMs, place});
            if (hung) {
                s.fromCarrier = hung->rigidInverse() * place;
                s.carrierSlot = holderSlot;
            } else if (snapped) {
                s.fromCarrier = snapped;
                s.carrierSlot = holderSlot;
            }
        }
    };
    if (current && !walks) {
        note(current->name, current->startMs);
    }
    for (const auto& overlay : object.overlays) {
        note(overlay.name, overlay.startMs);
    }
}

// The game's packages, opened when a load script first asks about a Sim's clothes or needs the walking map.
ts2::scene::Assets& openedFor(LoadLooks& looks, const std::filesystem::path& install) {
    if (!looks.assets) {
        looks.assets = std::make_unique<ts2::scene::Assets>(install);
    }
    return *looks.assets;
}

// What the walking map is built from while the lot loads. LotLife gives the simulation its own after.
ts2::sim::RouteSources loadingRouteSources(const std::filesystem::path& install, const std::shared_ptr<LoadLooks>& looks) {
    const auto opened = [install, looks, made = std::make_shared<std::optional<ts2::sim::RouteSources>>()]() -> const ts2::sim::RouteSources& {
        if (!*made) {
            *made = routeSources(openedFor(*looks, install), nullptr);
        }
        return **made;
    };
    ts2::sim::RouteSources sources;
    sources.fenceBlocks = [opened](std::uint32_t fence) { return opened().fenceBlocks(fence); };
    sources.postFootprint = [opened](std::uint32_t fence) { return opened().postFootprint(fence); };
    sources.models = [opened](const std::string& name) { return opened().models(name); };
    return sources;
}

LoadedSimulation loadSimulation(const std::filesystem::path& install, const std::filesystem::path& lot,
                                std::optional<std::uint32_t> seed, std::optional<std::int16_t> lastNeighborhood, std::optional<MoveIn> moveIn,
                                std::vector<std::string> customStations, std::optional<ts2::sim::World::LotTrip> trip,
                                const std::filesystem::path& neighborhoodPackage, std::optional<NameTexts> names, bool newLot) {
    LoadedSimulation loaded;
    loaded.looks = std::make_shared<LoadLooks>();
    const auto lookup = [install, looks = loaded.looks, moveIn, customStations = std::move(customStations), trip,
                         names = std::move(names), newLot](ts2::sim::LotSimulation& sim) {
        if (names) {
            sim.world().setBabyFirstNames(names->babyBoy, names->babyGirl);
            sim.world().setNameTables(names->tables);
            sim.world().setLanguageNameTables(names->languageTables);
        }
        // A Sim reset as the lot loads is put where nothing is in the way.
        sim.setRouteSources(loadingRouteSources(install, looks));
        if (moveIn) {
            sim.moveIn(moveIn->family, moveIn->cost);
        }
        if (trip) {
            sim.enterLot(*trip);
        }
        if (newLot) {
            sim.setNewLot();
        }
        // A stereo saved on a custom station starts it again as the lot loads, and falls back to a
        // station of the game's when the saved one is not among the names.
        sim.world().setCustomStationNames([customStations] { return customStations; });
        sim.world().setOutfitProperty([install, looks, &sim](std::int16_t neighbor, std::uint16_t category, std::uint16_t property) {
            if (!looks->outfits) {
                looks->outfits = std::make_unique<ts2::scene::OutfitProperties>(openedFor(*looks, install));
            }
            return outfitProperty(sim, *looks->outfits, neighbor, category, property);
        });
    };
    try {
        loaded.sim = std::make_unique<ts2::sim::LotSimulation>(install, lot, nullptr, seed, lastNeighborhood, lookup, neighborhoodPackage);
    } catch (const std::exception& ex) {
        loaded.problem = ex.what();
        ts2::diag::error("the lot's Sims won't come to life: " + loaded.problem);
    }
    return loaded;
}

LotLife::LotLife(LoadedSimulation loaded, ts2::scene::Assets& assets,
                 std::shared_ptr<const RouteModelTable> routeModels)
    : assets_(assets), sim_(std::move(loaded.sim)), animations_(assets), outfits_(assets), objectMaterials_(assets) {
    followDefinitionChanges();  // those the lot's loading made
    sim_->setRouteSources(routeSources(assets, std::move(routeModels)));
    sim_->setHasModel([this](const ts2::sim::SimObject& object) { return !withoutModel_.contains(object.id); });
    sim_->world().setObjectMade([this](ts2::sim::SimObject& object) {
        if (!object.isPerson()) {
            giveModelColours(object);
        }
    });
    sim_->world().setLinkedGroups([this](const ts2::sim::SimObject& object, const std::string& group) { return linkedGroups(object, group); });
    // A birth then finds the baby outfits read and doesn't stop the game to read them.
    babyCatalog_ = std::async(std::launch::async, [packages = assets.skinPackages()] { return ts2::scene::readBabyCatalog(packages); }).share();
    outfitCatalog_ = std::async(std::launch::async, [packages = assets.skinCatalog(), products = assets.skinCatalogProducts()] {
        return ts2::scene::readOutfitCatalog(packages, products);
    }).share();
    catalogBins_ = std::async(std::launch::async, [packages = assets.catalogBins()] { return ts2::scene::readCatalogBins(packages); }).share();
    try {
        sim_->routeWorld();
    } catch (const std::exception& ex) {
        ts2::diag::error(std::string("the lot's route grid could not be built: ") + ex.what());
    }
    sim_->world().nextAfter(0, [this](const ts2::sim::SimObject& o) {
        if (!o.isPerson()) {
            drawnTypes_[o.id] = o.definition.guid();
            if (o.x == ts2::sim::kOffLot || o.y == ts2::sim::kOffLot) {
                outsideWorld_.insert(o.id);
            }
        }
        return false;
    });
    for (const auto& [id, type] : drawnTypes_) {
        if (auto* part = sim_->world().find(id)) {
            giveModelColours(*part);
        }
    }
    sim_->world().setAnimationLengths([this](const std::string& name) { return animations_.length(name); });
    sim_->world().setAnimationCarries([this](const std::string& name) { return animations_.hasTargetType(name, 2); });
    sim_->world().setAnimationMovesSkeleton([this](const std::string& name) { return animations_.hasTargetType(name, 1); });
    sim_->world().setLocoClips([this](const std::string& name) -> std::optional<ts2::sim::LocoClip> {
        const auto a = animations_.find(name);
        return a ? std::optional<ts2::sim::LocoClip>({name, a->duration, a->travel, a->loopPhase, a->match, a->speed, a->rootTurn, a->category}) : std::nullopt;
    });
    sim_->world().setAnimationEventTime([this](const std::string& name, int id) { return animations_.eventTime(name, id); });
    sim_->world().setGripHeight([this](const std::string& name) { return animations_.gripHeight(name); });
    sim_->world().setAnimationEvents([this](const std::string& name) -> const std::vector<ts2::sim::AnimationEvent>& {
        if (const auto it = animationEvents_.find(name); it != animationEvents_.end()) {
            return it->second;
        }
        std::vector<ts2::sim::AnimationEvent> events;
        for (const auto& [ms, id] : animations_.simAnticsEvents(name)) {
            events.push_back({ms, id, {}});
        }
        for (const auto& [ms, sound] : animations_.soundEvents(name)) {
            events.push_back({ms, 0, sound});
        }
        std::stable_sort(events.begin(), events.end(), [](const auto& a, const auto& b) { return a.timeMs < b.timeMs; });
        return animationEvents_.emplace(name, std::move(events)).first->second;
    });
    sim_->world().setAnimationTurns([this](const std::string& name, float ms) { return animations_.rootTurn(name, ms); });
    if (loaded.looks && loaded.looks->outfits) {
        outfits_ = std::move(*loaded.looks->outfits);
        outfits_.useAssets(assets);
    }
    sim_->world().setOutfitProperty([this](std::int16_t neighbor, std::uint16_t category, std::uint16_t property) {
        return outfitProperty(*sim_, outfits_, neighbor, category, property);
    });
    sim_->world().setNeighborOutfits([this](std::int16_t neighbor) -> std::vector<ts2::scenegraph::Link> {
        const auto* saved = sim_->world().neighbor(neighbor);
        if (saved == nullptr || !sim_->characterFile(neighbor)) {
            return {};
        }
        const std::vector<ts2::scene::AgeData> looks = outfitAgeData(saved->guid);
        std::vector<const ts2::scene::AgeData*> each;
        for (const auto& look : looks) {
            each.push_back(&look);
        }
        return ts2::sim::broughtOutfits(each, outfitCatalog_.get());
    });
    sim_->world().setOutfitObjectClothes([this](std::uint32_t guid, std::int16_t neighbor) {
        ts2::sim::World::OutfitObjectClothes clothes;
        const auto* saved = sim_->world().neighbor(neighbor);
        const auto* own = saved != nullptr ? sim_->code().objectType(saved->guid) : nullptr;
        const auto* looks = own != nullptr ? sim_->code().ageData(own->group) : nullptr;
        if (looks == nullptr) {
            return clothes;
        }
        clothes.simFound = true;
        const std::uint32_t gender = ts2::propset::number(*looks, "gender");
        const std::vector<ts2::scene::AgeData> outfits = outfitAgeData(guid);
        std::vector<const ts2::scene::AgeData*> fitting;
        for (const auto& outfit : outfits) {
            const std::uint32_t madeFor = ts2::propset::number(outfit.properties, "gender");
            if (madeFor == 0 || (madeFor & gender) != 0) {
                fitting.push_back(&outfit);
            }
        }
        clothes.anyFits = !fitting.empty();
        clothes.outfits = ts2::sim::broughtOutfits(fitting, outfitCatalog_.get());
        return clothes;
    });
    sim_->world().setOutfitBuild([this](const ts2::sim::SimObject& sim, const ts2::sim::World::OutfitBuildRequest& request) {
        return buildOutfit(sim, request);
    });
    sim_->world().setOutfitExists([this](const ts2::scenegraph::Link& outfit) { return assets_.skinResource(outfit).has_value(); });
    sim_->world().setFailedSurgery([this](const ts2::sim::SimObject& sim) { return failSurgery(sim); });
    sim_->world().setNeighborOutfitCheck([this](std::int16_t neighbor) { checkNeighborOutfits(neighbor); });
    sim_->world().setShowLotPicture([this](const ts2::content::LotPicture& picture) { assets_.addLotPicture(picture); });
    sim_->world().setHasOutfit([this](const ts2::sim::SimObject& object, std::uint32_t category) -> std::optional<bool> {
        const std::int16_t neighbor = sim_->world().neighborIdOf(object);
        if (const auto file = neighbor != 0 ? sim_->characterFile(neighbor) : std::nullopt) {
            return outfits_.hasOutfit(*file, category);
        }
        return outfits_.hasOutfit(object.group, category);
    });
    sim_->world().setWardrobeOutfits([this](std::uint32_t family, std::uint32_t age, std::uint32_t gender, std::uint32_t category) {
        return ts2::scene::wardrobeOutfitCount(outfitCatalog_.get(), sim_->world().familyWardrobe(family), age, gender, category);
    });
    sim_->world().setBeachJewelry([this](std::size_t index) -> std::optional<ts2::scenegraph::Link> {
        constexpr std::uint32_t kJewelry = 8;
        const ts2::scenegraph::Link collection{0x6C4F359D, 0x4F184AA9, 0xB343967F, 0};
        const auto found = ts2::scene::collectionOverlays(catalogBins_.get(), outfitCatalog_.get(), collection);
        return index < found.size() && found[index]->subtype == kJewelry ? std::optional(found[index]->key) : std::nullopt;
    });
    sim_->world().setAgeDataBuild([this](const ts2::sim::SimObject& sim, std::uint32_t age) { return buildAgeData(sim, age); });
}

bool LotLife::slopedOffGround(const ts2::scene::Scene& scene, const ts2::scene::SceneRays::Hit& hit) const {
    const int storey = hit.level - scene.groundLevel + 1;
    if (storey == 1 || !scene.floorHeight) {
        return false;
    }
    const auto [y, x] = routePoint(hit.point);  // the lot's x and y are the position's y and x
    const float left = std::floor(x), top = std::floor(y);
    const float height = scene.floorHeight(storey, left, top);
    return scene.floorHeight(storey, left + 1, top) != height || scene.floorHeight(storey, left, top + 1) != height ||
           scene.floorHeight(storey, left + 1, top + 1) != height;
}

void LotLife::traceIn(ts2::scene::Scene& scene, const ts2::scene::ScenePose& pose, const std::vector<std::uint8_t>& shown) {
    rays_ = std::make_unique<ts2::scene::SceneRays>(scene);
    pose_ = &pose;
    sim_->world().setSimScale([&scene](std::int16_t object) {
        for (const auto& actor : scene.actors) {
            if (actor.object == static_cast<std::uint32_t>(object) && actor.rig) {
                return actor.rig->stretch;
            }
        }
        return 1.0f;
    });
    sim_->world().setRayQuery([this, &scene, &pose, &shown](const ts2::sim::RayRequest& request) -> std::optional<ts2::sim::RayAnswer> {
        addCreatedObjects(scene);
        placeObjects(scene);
        std::optional<ts2::scene::SceneRays::Point> to;
        if (request.to) {
            to = rayPoint(*request.to, scene);
        }
        const auto traced = rays_->trace(rayPoint(request.from, scene), to, pose, shown);
        ts2::sim::RayAnswer answer;
        answer.slotMissing = traced.slotMissing;
        answer.objectMissing = traced.objectMissing;
        for (const auto& hit : traced.hits) {
            using Kind = ts2::scene::SceneRays::Hit::Kind;
            const auto kind = hit.kind == Kind::Wall ? ts2::sim::RayHit::Kind::Wall
                            : hit.kind == Kind::Floor ? ts2::sim::RayHit::Kind::Floor : ts2::sim::RayHit::Kind::Object;
            answer.hits.push_back({kind, static_cast<std::int16_t>(hit.object), hit.t, hit.kind == Kind::Floor && slopedOffGround(scene, hit)});
        }
        return answer;
    });
    sim_->world().setLookReach([this, &scene](const ts2::sim::SimObject& sim, const ts2::sim::LookTarget& target) {
        return lookReaches(sim, target, scene);
    });
    sim_->world().setSlotBones([this, &scene](const ts2::sim::SimObject& container, std::int16_t slot) {
        return slotBonePlace(container, slot, scene);
    });
    for (auto& actor : scene.actors) {
        if (const auto* sim = actor.object <= static_cast<std::uint32_t>(INT16_MAX) ? sim_->world().find(static_cast<std::int16_t>(actor.object)) : nullptr;
            sim != nullptr && sim->isPerson()) {
            shapeBody(actor, *sim);
        }
    }
    if (!scene.actors.empty()) {
        lotFrame_ = scene.actors.front().lotFrame;
    } else if (!scene.placedObjects.empty()) {
        lotFrame_ = scene.placedObjects.front().lotFrame;
    }
    sim_->world().setCameraPoint([this]() -> std::optional<std::array<float, 2>> {
        if (!cameraEye_) {
            return std::nullopt;
        }
        return routePoint(*cameraEye_);
    });
    // Where each object is as the lot loaded, so one a script moves in the loading ticks is drawn where
    // it went: the plumbob takes the selected Sim's head while the lot opens paused.
    placeObjects(scene);
}

std::array<float, 2> LotLife::routePoint(const std::array<float, 3>& scenePoint) const {
    // Into the lot's frame (a turn and a move, so the turn's transpose undoes it).
    const auto& m = lotFrame_.m;
    const float d[3] = {scenePoint[0] - m[3], scenePoint[1] - m[7], scenePoint[2] - m[11]};
    const float lotX = m[0] * d[0] + m[4] * d[1] + m[8] * d[2];
    const float lotY = m[1] * d[0] + m[5] * d[1] + m[9] * d[2];
    return {lotY, lotX};  // the lot's x and y are the position's y and x
}

std::array<float, 3> LotLife::sceneDirection(float dx, float dy) const {
    // Out of the lot's frame: the turn alone, with the lot's x and y being the position's y and x.
    const auto& m = lotFrame_.m;
    return {m[0] * dy + m[1] * dx, m[4] * dy + m[5] * dx, m[8] * dy + m[9] * dx};
}

ts2::sim::Speed LotLife::speed() {
    const auto s = static_cast<ts2::sim::Speed>(sim_->globals()[ts2::sim::global::kSpeed]);
    return s == ts2::sim::Speed::High || s == ts2::sim::Speed::Ultra ? s : ts2::sim::Speed::Normal;
}

void LotLife::setSpeed(ts2::sim::Speed speed) {
    if (speed != this->speed()) {
        ts2::diag::step(std::string("speed: ") + (speed == ts2::sim::Speed::Ultra ? "ultra" : speed == ts2::sim::Speed::High ? "high" : "normal"));
    }
    ts2::sim::setSpeed(sim_->globals(), static_cast<std::int16_t>(speed));
    pacer_.setSpeed(clockRate(speed));
    setPaused(false);
}

void LotLife::speedThroughSleep() {
    const ts2::sim::Speed before = speed();
    ts2::sim::speedThroughSleep(sim_->world(), sim_->globals());
    if (speed() != before) {
        ts2::diag::step(speed() == ts2::sim::Speed::Ultra ? "speed: ultra while no playable Sim is awake" : "speed: back as a playable Sim is awake");
    }
}

std::int16_t LotLife::selected() { return sim_->globals()[ts2::sim::global::kSelectedPerson]; }

void LotLife::select(std::int16_t sim) {
    if (sim != selected()) {
        ts2::diag::step(std::format("selected Sim {}", sim));
    }
    sim_->globals()[ts2::sim::global::kSelectedPerson] = sim;
}

void LotLife::selectNext() {
    select(ts2::sim::nextSelected(sim_->world(), sim_->code(), sim_->globals()));
}

bool LotLife::paused() { return sim_->globals()[ts2::sim::global::kPaused] != 0; }

void LotLife::setPaused(bool paused) {
    if (paused != this->paused()) {
        ts2::diag::step(paused ? "paused" : "unpaused");
    }
    sim_->globals()[ts2::sim::global::kPaused] = paused ? 1 : 0;
}

// The game takes a multi-tile part's lead as the target of a look.
LotLife::LookAim LotLife::lookAim(const ts2::sim::LookTarget& target, const ts2::scene::Scene& scene) {
    LookAim aim;
    aim.request = target.request;
    aim.object = target.object;
    const auto& world = sim_->world();
    const ts2::sim::SimObject* object = target.object == -1 ? nullptr : world.find(target.object);
    if (object == nullptr) {
        return aim;
    }
    const std::int16_t lead = object->data[ts2::sim::kLeadTileField];
    if (lead != 0 && lead != object->id && world.find(lead) != nullptr) {
        aim.object = lead;
        object = world.find(lead);
    }
    if ((target.pointKind != 1 && target.pointKind != 2) || object->isPerson()) {
        return aim;
    }
    aimAtSlot(aim, *object, target.pointKind, target.slot, scene);
    return aim;
}

std::optional<std::array<float, 3>> LotLife::lookBoxPoint(std::int16_t id) {
    const auto& world = sim_->world();
    const ts2::sim::SimObject* object = world.find(id);
    if (object == nullptr || !rays_ || pose_ == nullptr) {
        return std::nullopt;
    }
    const ts2::sim::SimObject* lead = world.find(object->data[ts2::sim::kLeadTileField]);
    const auto drawn = static_cast<std::uint32_t>(lead != nullptr ? lead->id : id);
    bool slotMissing = false, objectMissing = false;
    const auto model = rays_->locate({drawn, 0, 0, ts2::scene::Transform{}}, *pose_, slotMissing, objectMissing);
    const auto at = rays_->locate({drawn, 0, 0, std::nullopt}, *pose_, slotMissing, objectMissing);
    if (!model || !at) {
        return std::nullopt;
    }
    std::array<float, 3> point{at->m[3], at->m[7], at->m[11]};
    model->rigidInverse().apply(point.data(), true);
    return point;
}

LotLife::LookAim LotLife::lookAim(const ts2::sim::SimObject& sim, const ts2::scene::Scene& scene) {
    const int following = sim.look.following();
    const auto target = std::find_if(sim.lookTargets.begin(), sim.lookTargets.end(),
                                      [&](const ts2::sim::LookTarget& t) { return t.request == following; });
    return target != sim.lookTargets.end() ? lookAim(*target, scene) : LookAim{};
}

std::optional<std::array<float, 3>> LotLife::lookPoint(const ts2::sim::LookTarget& target, const LookAim& aim, double nowMs) {
    if (target.object == -1) {
        return cameraEye_;
    }
    if ((aim.objectSlot && !aim.local) || sim_->world().find(aim.object) == nullptr) {
        return std::nullopt;
    }
    bool slotMissing = false, objectMissing = false;
    const ts2::scene::SceneRays::Point point{static_cast<std::uint32_t>(aim.object), target.pointKind, target.slot, drawnJoint(aim, nowMs)};
    const auto place = rays_->locate(point, *pose_, slotMissing, objectMissing);
    return place ? std::optional(std::array<float, 3>{place->m[3], place->m[7], place->m[11]}) : std::nullopt;
}

std::optional<bool> LotLife::lookReaches(const ts2::sim::SimObject& sim, const ts2::sim::LookTarget& target, const ts2::scene::Scene& scene) {
    const auto actor = std::find_if(scene.actors.begin(), scene.actors.end(),
                                    [&](const ts2::scene::Actor& a) { return a.object == static_cast<std::uint32_t>(sim.id); });
    if (actor == scene.actors.end() || !actor->rig || pose_ == nullptr || !rays_) {
        return std::nullopt;
    }
    const auto index = static_cast<std::size_t>(actor - scene.actors.begin());
    const auto posed = std::find_if(pose_->nodes.begin(), pose_->nodes.end(), [&](const auto& n) { return n.first == index; });
    if (posed == pose_->nodes.end() || posed->second.size() != actor->rig->nodes.size()) {
        return std::nullopt;
    }
    const auto head = ts2::scene::headPlace(*actor->rig, ts2::scene::headChain(*actor->rig), posed->second);
    const auto at = head ? lookPoint(target, lookAim(target, scene), drawnMs()) : std::nullopt;
    if (!at) {
        return std::nullopt;
    }
    ts2::sim::LookPose look;
    look.neck = head->neck;
    look.head = head->head;
    look.headRest = head->headRest;
    look.pet = head->pet;
    look.target = *at;
    actor->place.rigidInverse().apply(look.target.data(), true);
    return ts2::sim::insideLookCone(look);
}

// An object's slots are read from its SLOT list, counting the entries of that kind from 0. A slot at
// a bone is that bone of the model, any other its offset (x, -y, z) in the model.
void LotLife::aimAtSlot(LookAim& aim, const ts2::sim::SimObject& object, int kind, std::size_t slot, const ts2::scene::Scene& scene) {
    constexpr std::uint16_t kModelBones = 0x90;
    aim.objectSlot = true;
    auto& code = sim_->code();
    const auto* type = code.objectType(object.definition.guid());
    const auto* slots = type == nullptr ? nullptr : kind == 1 ? &type->targetSlots : &type->routingSlots;
    if (slots == nullptr || slot >= slots->size()) {
        return;
    }
    aim.slotFound = true;
    const auto& entry = (*slots)[slot];
    if (!ts2::sim::isBoneSlot(entry)) {
        aim.local = ts2::scene::Transform::at(entry.x, -entry.y, entry.z, 0);
        return;
    }
    // The bone is the first joint its "Model - Bones" entry names, aimed at as drawn (see drawnJoint).
    const auto names = entry.bone >= 0 ? code.dataName(type->group, kModelBones, static_cast<std::size_t>(entry.bone)) : std::nullopt;
    const auto joints = names ? ts2::sim::slotJointNames(*names) : std::vector<std::string>{};
    const auto placed = std::find_if(scene.placedObjects.begin(), scene.placedObjects.end(),
                                     [&](const ts2::scene::PlacedObject& p) { return p.object == static_cast<std::uint32_t>(aim.object); });
    if (joints.empty() || placed == scene.placedObjects.end() || placed->model.empty()) {
        return;
    }
    const auto rig = objectMaterials_.objectRig(placed->model, placed->savedJoints);
    const int node = rig ? rig->find(joints.front()) : -1;
    if (node >= 0) {
        std::vector<ts2::scene::Transform> rest;
        ts2::scene::poseRig(*rig, nullptr, 0, rest);
        aim.local = rest[static_cast<std::size_t>(node)];
        aim.model = placed->model;
        aim.joint = joints.front();
        aim.rig = rig;
        aim.node = node;
    }
}

// Where in the scene a ray starts or ends. A slot at a bone the model or body lacks is where the
// object is.
ts2::scene::SceneRays::Point LotLife::rayPoint(const ts2::sim::RayPoint& point, const ts2::scene::Scene& scene) {
    ts2::scene::SceneRays::Point placed{static_cast<std::uint32_t>(point.object), point.kind, point.slot};
    const auto* object = sim_->world().find(point.object);
    if (object == nullptr || (point.kind != 1 && point.kind != 2)) {
        return placed;
    }
    // A Sim's targeting slots are bones of its own body, which the scene finds.
    if (point.kind == 1 && object->isPerson()) {
        const auto actor = std::find_if(scene.actors.begin(), scene.actors.end(),
                                        [&](const ts2::scene::Actor& a) { return a.object == placed.object; });
        if (actor != scene.actors.end() && point.slot < actor->targetNodes.size() && actor->targetNodes[point.slot] < 0) {
            placed.local = ts2::scene::Transform{};
        }
        return placed;
    }
    LookAim aim;
    aim.object = point.object;
    aimAtSlot(aim, *object, point.kind, point.slot, scene);
    if (aim.slotFound) {
        placed.local = drawnJoint(aim, sim_->world().clockMs()).value_or(ts2::scene::Transform{});
    }
    return placed;
}

// Where a look's bone is as the object is drawn at `nowMs`, in its model's space: moved by the
// object's clip, else where it was last drawn, else at rest. The game aims at the bone's own scene
// node, which its clips move.
std::optional<ts2::scene::Transform> LotLife::drawnJoint(const LookAim& aim, double nowMs) {
    const auto* object = sim_->world().find(aim.object);
    if (object == nullptr || !aim.rig || aim.node < 0) {
        return aim.local;
    }
    const std::vector<ts2::scene::HeldJoint>* held = nullptr;
    if (pose_ != nullptr) {
        if (const auto found = pose_->held.find(static_cast<std::uint32_t>(aim.object)); found != pose_->held.end()) {
            held = &found->second;
        }
    }
    if (object->animation) {
        if (const auto posed = objectMaterials_.jointPose(*object, nowMs, animations_, aim.model, aim.joint, nullptr, held)) {
            return posed;
        }
    }
    if (held != nullptr && held->size() == aim.rig->nodes.size()) {
        std::vector<ts2::scene::Transform> world;
        ts2::scene::poseRig(*aim.rig, nullptr, 0, world, held);
        return world[static_cast<std::size_t>(aim.node)];
    }
    return aim.local;
}

// Turns each Sim's head as its looks have it (Look At). The look moves on as the Sim is posed, from
// where its neck is then toward where its target was last drawn, and the head IK follows it. The
// states it took are told at the next update.
void LotLife::lookHeads(ts2::scene::Scene& scene, double nowMs) {
    for (auto& [id, changes] : lookChanges_) {
        sim_->tellLookStates(id, changes);
    }
    lookChanges_.clear();
    for (auto& actor : scene.actors) {
        auto* sim = actor.object != 0 && actor.rig ? sim_->world().find(static_cast<std::int16_t>(actor.object)) : nullptr;
        if (sim == nullptr || !sim->isPerson() || !sim->look.busy() || pose_ == nullptr || !rays_) {
            actor.look = nullptr;
            actor.lookBodyTurn = nullptr;
            continue;
        }
        const auto id = static_cast<std::int16_t>(actor.object);
        const ts2::scene::Transform fromLot = actor.place.rigidInverse();
        const LookAim aim = lookAim(*sim, scene);
        actor.lookBodyTurn = [this, id, nowMs]() {
            const auto* sim = sim_->world().find(id);
            const auto* current = sim != nullptr ? sim->look.current() : nullptr;
            return current != nullptr ? current->weightAt(nowMs) * sim->look.spineYaw() : 0.0f;
        };
        actor.look = [this, id, fromLot, nowMs, aim](const ts2::scene::HeadPlace& head) -> std::optional<ts2::scene::HeadLook> {
            auto* sim = sim_->world().find(id);
            if (sim == nullptr) {
                return std::nullopt;
            }
            ts2::sim::LookPose look;
            look.neck = head.neck;
            look.head = head.head;
            look.eye = head.eye;
            look.headTurn = head.headTurn;
            look.headRest = head.headRest;
            look.rootTurn = head.rootTurn;
            look.root = head.root;
            look.pet = head.pet;
            // Where the target is, from the rig's space.
            const int following = sim->look.following();
            const auto target = std::find_if(sim->lookTargets.begin(), sim->lookTargets.end(),
                                              [&](const ts2::sim::LookTarget& t) { return t.request == following; });
            std::optional<std::array<float, 3>> at;
            if (target != sim->lookTargets.end()) {
                if (lookLeftRoom(sim_->world(), *sim, *target)) {
                    sim->look.lose(nowMs);
                }
                if (target->object == -1 || aim.request == following) {
                    at = lookPoint(*target, aim, nowMs);
                }
            }
            if (at) {
                float p[3] = {(*at)[0], (*at)[1], (*at)[2]};
                fromLot.apply(p, true);
                look.target = {p[0], p[1], p[2]};
            } else {
                // A point not placed yet (another kind of slot, or none drawn) ends the look, which turns
                // back from where it last aimed.
                sim->look.lose(nowMs);
                look.target = sim->look.target();
            }
            auto& changes = lookChanges_[id];
            sim->look.update(nowMs, look, changes);
            const auto* current = sim->look.current();
            if (current == nullptr) {
                return std::nullopt;
            }
            const float weight = current->weightAt(nowMs);
            return ts2::scene::HeadLook{weight, sim->look.target(), sim->look.pole(), weight * sim->look.spineYaw()};
        };
    }
}

void LotLife::followDefinitionChanges() {
    const auto& changes = sim_->world().definitionFieldChanges();
    for (; definitionChangesFollowed_ < changes.size(); ++definitionChangesFollowed_) {
        const auto& change = changes[definitionChangesFollowed_];
        assets_.setDefinitionField(change.guid, change.field, change.value);
    }
}

void LotLife::update(double ms, ts2::scene::Scene& scene) {
    using ts2::sim::LotSimulation;
    using ts2::sim::Speed;
    moved_.clear();
    changedInstances_.clear();
    shownChanged_ = false;
    changedMeshes_.clear();
    relit_.clear();
    shapeColored_.clear();
    shaded_.clear();
    reflectionChanged_.clear();
    if (paused()) {
        // The time already run towards the next tick is kept, so the Sims hold the moment they were
        // drawn at instead of stepping back to the last tick.
        sim_->pausedPass();
        wasPaused_ = true;
    } else {
        if (wasPaused_) {
            pacer_.resume();
            wasPaused_ = false;
        }
        // A script that changed the speed changed it as the speed buttons do.
        if (pacer_.clock().rate() != clockRate(speed())) {
            pacer_.setSpeed(clockRate(speed()));
        }
        constexpr float kFastestSwing = 1.25f;
        scene.hairStill = clockRate(speed()) > kFastestSwing;
        // This frame's time less what the clock already took in while the last frame's ticks ran.
        watchMs_ += std::max(0.0, ms - frameTicksMs_);
        const auto start = std::chrono::steady_clock::now();
        const auto taken = [&] { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count(); };
        pacer_.frame(
            speed() == Speed::Ultra, [&] { sim_->tick(); },
            [&] { return static_cast<std::int64_t>(std::floor(watchMs_ + taken())); },
            // A camera move ends the frame's ticks, as running out of time does.
            [&] { return sim_->cameraStarted() ? std::numeric_limits<double>::max() : taken(); });
        frameTicksMs_ = taken();
        watchMs_ += frameTicksMs_;
    }
    followDefinitionChanges();
    // Drawn at the speed clock's time, as the game plays clips by that clock. Ticks often run several
    // behind it, so capping the lead at a tick would stall the drawing and make walks stutter. Never
    // behind the last tick, as clips here are timed from the tick that started them.
    leadMs_ = std::max(0.0, static_cast<double>(pacer_.owedMs()));
    if (leadMs_ > 0) {
        sim_->tellAnimationEvents(drawnMs());
    }
    // Before anything dresses or poses a Sim, so none is done to the figure of the one who had its id.
    removeGoneSims(scene);
    buildNewAges(scene);
    if (!loadedSimsDressed_) {
        loadedSimsDressed_ = true;
        for (const auto& actor : scene.actors) {
            if (actor.object != 0 && actor.object <= static_cast<std::uint32_t>(INT16_MAX)) {
                dressFromSource(static_cast<std::int16_t>(actor.object));
            }
        }
    }
    wearLookToggles(scene);
    wearBoughtClothes(scene);
    wearHairOverrides(scene);
    wearFaceOverrides(scene);
    wearSkinChanges(scene);
    wearChangedOutfits(scene);
    // Objects the simulation moved go to their new places first: a Sim riding in one (a carpool
    // passenger) is placed by its slot, as the car stands now.
    dressForSeason(scene);
    placeObjects(scene);
    for (auto& actor : scene.actors) {
        if (const auto* object = actor.object ? sim_->world().find(static_cast<std::int16_t>(actor.object)) : nullptr) {
            poseSim(actor, *object, scene);
        }
    }
    std::set<std::uint32_t> posed;
    for (const auto& actor : scene.actors) {
        posed.insert(actor.object);
    }
    addCreatedObjects(scene);
    // A Sim drawn for the first time is posed in the same frame, so it never shows for a frame where
    // it was made (the Therapist, made out of the world, flashed at the lot's corner).
    for (auto& actor : scene.actors) {
        if (actor.object != 0 && !posed.contains(actor.object)) {
            if (const auto* object = sim_->world().find(static_cast<std::int16_t>(actor.object))) {
                poseSim(actor, *object, scene);
            }
        }
    }
    placeObjects(scene);
    cutHoles(scene);
    stretchPosts(scene);
    hideModels(scene);
    heldInstances(scene, heldNow_);
    followClips(scene);
    animateObjects(scene);
    hangInAnimated(scene);
    shadeChanged(scene);
    shadeHeld(scene);
    layObjectShadows(scene);
    shapeColors(scene);
    leaveOutOfReflections(scene);
    placeHandMarker(scene);
    placeToolMarkers(scene);
    placeToolBox(scene);
    placeToolTiles(scene);
    for (auto* list : {&changedInstances_, &relit_}) {
        std::sort(list->begin(), list->end());
        list->erase(std::unique(list->begin(), list->end()), list->end());
    }
    objectMaterials_.update(sim_->world(), scene);
    lookHeads(scene, drawnMs());
}


void LotLife::poseSim(ts2::scene::Actor& actor, const ts2::sim::SimObject& object, ts2::scene::Scene& scene) {
    auto& own = ownAnimations_[actor.object];
    const auto& now = object.animation;
    const double nowMs = drawnMs();
    const bool walking = object.walking && ts2::sim::alongPlan(*object.walking);
    const auto tailOver = [&own](double ms) {
        return own.tail && ms - own.tail->startMs >= ts2::sim::walkFadeOutMs(own.tail->plan) + ts2::sim::kWalkFadeMs;
    };
    // A stopped walk that settled: what the Sim held is gone.
    if (object.walkSettledMs && own.settledMs != object.walkSettledMs) {
        own.settledMs = object.walkSettledMs;
        own.settledAt = actor.place;
        own.current.reset();
        own.previous.reset();
        own.held.reset();
        own.tail.reset();
    }
    if (walking) {
        // The walk is drawn from its plan. What the Sim did before stays, to fade out under it.
        // A walk that has handed back plays out its own fade under the new one, in place of
        // its last pose.
        if (!own.walking || own.walkStartMs != object.walking->startMs) {
            // The walk drawn last handed back and this one started within the same update.
            // Its clips play out their fade under this one, as when it handed back on an update of its own.
            if (own.walking && object.walkTail && object.walkTail->startMs == own.walkStartMs) {
                own.tail = *object.walkTail;
                own.tailHeading = own.endedHeading;
                own.current.reset();
            }
            own.walking = true;
            own.walkStartMs = object.walking->startMs;
            if (tailOver(own.walkStartMs)) {
                own.tail.reset();
            }
            own.previous = own.current ? std::move(own.current) : own.tail ? std::nullopt : std::move(own.held);
            // An Animate Sim clip that has played out is gone.
            if (own.previous && own.previous->fades && own.previous->finished(object.walking->startMs)) {
                own.previous.reset();
            }
            own.held.reset();
        }
        if (tailOver(nowMs)) {
            own.tail.reset();
        }
        own.current = now;
    } else {
        if (own.walking) {
            // The walk's route has handed back. Its clips play out their fade, and the Sim
            // then keeps its last pose, which the simulation's animation holds when it has
            // played (a stop's last pose). A walk without a stop ends in a standing clip.
            own.walking = false;
            // Of a walk stopped before it moved the Sim, only the clips under it are left.
            own.current = object.walking && object.walking->stopped ? std::move(own.previous) : std::nullopt;
            own.previous.reset();
            own.held.reset();
            if (now && now->finished(sim_->world().clockMs())) {
                own.held = now;
            }
            own.tail.reset();
            if (object.walkTail && object.walkTail->startMs == own.walkStartMs) {
                own.tail = *object.walkTail;
                own.tailHeading = own.endedHeading;
            }
        }
        if (tailOver(nowMs)) {
            own.tail.reset();
        }
        const auto same = [&](const std::optional<ts2::sim::PlayingAnimation>& a) {
            return a && a->startMs == now->startMs && a->name == now->name;
        };
        // A clip drawn here follows the object's own as its pace or its fade changes.
        for (auto* drawnClip : {&own.current, &own.previous}) {
            for (const auto* playing : {object.animation ? &*object.animation : nullptr, object.ending ? &*object.ending : nullptr}) {
                if (*drawnClip && playing != nullptr && (*drawnClip)->startMs == playing->startMs && (*drawnClip)->name == playing->name &&
                    ((*drawnClip)->pace.hurryRate != playing->pace.hurryRate || (*drawnClip)->interrupted != playing->interrupted)) {
                    *drawnClip = *playing;
                }
            }
        }
        if (now && !same(own.current) && !same(own.held)) {
            // A new animation fades in over the one before it, or over the last pose of one
            // that has played out, as the game's play clips follow one another. One starting
            // as a walk ends fades in over the walk's clips instead.
            own.previous = own.tail ? std::nullopt : own.current ? std::move(own.current) : std::move(own.held);
            // An Animate Sim clip is gone at its end, so one that has played out can't come back.
            if (own.previous && own.previous->fades && !stillPlaying(*own.previous, *now)) {
                own.previous.reset();
            }
            own.current = *now;
            own.held.reset();
        }
        if (own.previous && own.current) {
            if (nowMs > previousGoneMs(*own.previous, *own.current, animations_)) {
                own.previous.reset();
            }
        }
        // An Animate Sim clip that has played and that nothing followed fades out, then is gone
        // (locomotion clips aside). One that doesn't blend out (Animate Sim byte 2 flag 0x40)
        // holds its last pose until the next animation takes over, as the game's does.
        if (!now && own.current && !own.current->loops && !own.current->baseHeading && own.current->blendsOut &&
            (own.current->fades ? own.current->fadingOut(nowMs) : own.current->finished(nowMs))) {
            const double endMs = own.current->startMs + own.current->lengthMs;
            const bool fading = object.ending && object.ending->startMs == own.current->startMs && object.ending->name == own.current->name;
            // A clip fades within its own length, and one without fades is dropped at its end.
            if (!fading || nowMs >= endMs) {
                own.held = std::move(own.current);
                own.current.reset();
                own.previous.reset();
            }
        }
    }
    const SimFrame frame = simFrame(object, nowMs);
    // As the game places each clip, one playing as the Sim snaps into a carrier's or an object's slot
    // stays where it was in the world, and from then on hangs from the slot's bone with the Sim: its
    // start place is kept as seen from the bone, taken once per slot, and follows the bone (a
    // carpool passenger's seated clips drive off with the car).
    std::optional<ts2::scene::Transform> hung;
    const std::pair<std::int16_t, std::int16_t> holderSlot{object.data[kContainerField], object.data[kSlotField]};
    // Where it hung when last posed counts only while it is still in that slot. On the frame it
    // moves into another holder's slot, the new slot is where its clips are kept from.
    if (pose_ != nullptr && holderSlot.first > 0 && actor.carrier == static_cast<std::uint32_t>(holderSlot.first) &&
        actor.carrierSlot == static_cast<std::size_t>(holderSlot.second)) {
        if (const auto found = pose_->carried.find(actor.object); found != pose_->carried.end()) {
            hung = found->second;
        }
    }
    if (!hung && holderSlot.first > 0 && holderSlot.second >= 0) {
        const auto container = std::find_if(scene.placedObjects.begin(), scene.placedObjects.end(), [&](const ts2::scene::PlacedObject& c) {
            return c.object == static_cast<std::uint32_t>(holderSlot.first);
        });
        if (container != scene.placedObjects.end() && container->instance < scene.instances.size()) {
            hung = slotPlace(*container, static_cast<std::size_t>(holderSlot.second), scene);
        }
        if (!hung) {
            hung = partSlot(holderSlot.first, static_cast<std::size_t>(holderSlot.second), scene);
        }
    }
    for (auto& s : own.started) {
        if (!hung) {
            s.fromCarrier.reset();
            continue;
        }
        if (!s.fromCarrier || s.carrierSlot != holderSlot) {
            s.fromCarrier = hung->rigidInverse() * s.place;
            s.carrierSlot = holderSlot;
        }
        s.place = *hung * *s.fromCarrier;
    }
    const StartedAt startedAt = [&own](const std::string& name, double startMs) -> std::optional<ts2::scene::Transform> {
        for (const auto& s : own.started) {
            if (s.startMs == startMs && s.name == name) {
                return s.place;
            }
        }
        return std::nullopt;
    };
    // A walk that handed back plays on along its plan and path, its clips weighed by the walk's
    // fade, facing the way the path runs there (a step keeps the facing it walked with).
    std::optional<ts2::scene::Transform> tailPlace;
    if (own.tail) {
        const float sinceStart = static_cast<float>(nowMs - own.tail->startMs);
        const float walked = ts2::sim::walkedAt(own.tail->plan, sinceStart);
        ts2::sim::walkPoses(own.tail->plan, walked, tailPoses_, false, &own.tail->path);
        const float weight = ts2::sim::walkWeight(own.tail->plan, sinceStart);
        for (auto& pose : tailPoses_) {
            pose.weight *= weight;
        }
        if (actor.floorHeight) {
            const auto at = own.tail->path.at(walked);
            const float heading = at.heading && !own.tail->plan.keepsFacing ? *at.heading : own.tailHeading;
            tailPlace = actor.lotFrame * ts2::scene::Transform::at(at.y, at.x, standHeight(actor, sim_->world(), own.tail->level, at.y, at.x), heading);
        }
    }
    const auto* tailPoses = own.tail ? &tailPoses_ : nullptr;
    const double tailMs = own.tail ? std::min(own.tail->startMs, nowMs) : 0;
    const float drawn = ts2::sim::drawnHeading(frame.heading);
    if (walking) {
        // The walk's clips weigh by the walk's own fades, half as it starts (see walkWeight).
        // Drawn at the nearest eighth, they turn by the rest of the walk's heading.
        ts2::sim::walkPoses(object.walking->plan, frame.walked, walkPoses_, false, &object.walking->path);
        const float weight = ts2::sim::walkWeight(object.walking->plan, static_cast<float>(nowMs - object.walking->startMs));
        for (auto& pose : walkPoses_) {
            pose.weight *= weight;
            pose.turn += ts2::sim::wrapAngle(frame.heading - drawn);
        }
        own.endedHeading = frame.heading;
        const double fade = std::clamp((nowMs - object.walking->startMs) / ts2::sim::kWalkFadeMs, 0.0, 1.0);
        playClips(actor, object, std::nullopt, own.previous, drawn, animations_, &walkPoses_, static_cast<float>(fade), object.walking->startHeading,
                  tailPoses, own.tailHeading, startedAt, tailPlace, std::min(object.walking->startMs, nowMs), tailMs);
    } else {
        playClips(actor, object, own.current, own.previous, drawn, animations_, nullptr, 1, 0, tailPoses, own.tailHeading,
                  startedAt, tailPlace, 0, tailMs);
        // Frames are drawn a little ahead of the simulation, which starts the next clip only once it
        // reaches this one's fade-out start (or end, without a fade out). Until then this clip doesn't
        // fade, as the game starts the next one in the frame the fade out begins. Otherwise a reader's
        // hand would sink to the carry pose and back between reading clips.
        const auto& current = own.current;
        if (current && object.animation && object.animation->startMs == current->startMs && object.animation->name == current->name &&
            sim_->world().clockMs() < current->startMs + current->lengthMs - current->fadeOutMs) {
            const std::string name = ts2::scene::lower(current->name);
            for (auto& clip : actor.clips) {
                if (clip.layer != current->layer || !clip.animation || !clip.animation->animation) {
                    continue;
                }
                if (const std::string drawnName = ts2::scene::lower(clip.animation->animation->name); drawnName == name || drawnName == name + "_anim") {
                    clip.fadeOut = false;
                }
            }
        }
    }
    if (own.neutralFaces != object.simResets) {
        own.neutralFaces = object.simResets;
        addNeutralFace(actor, object, animations_);
    }
    actor.hairStart = object.simResets;
    if (own.settledMs && nowMs < *own.settledMs + ts2::sim::kSettleWalkPoseMs) {
        addSettleClips(actor, object, *own.settledMs, own.settledAt, animations_, sim_->world().locoClips(),
                       sim_->world().walkSetOf(object));
    }
    placeSim(
        actor, sim_->world(), object, frame, scene, [&](const ts2::scene::PlacedObject& p, std::size_t slot) { return slotPlace(p, slot, scene); },
        [&](std::int16_t part, std::size_t slot) { return partSlot(part, slot, scene); }, pose_);
    own.noteStarts(object, actor.place, walking, hung, actor.carrier != 0 ? std::optional(actor.carrierOffset) : std::nullopt, holderSlot);
    setSimStorey(scene, actor, object.level);
    actor.censor = assets_.censorBlocks() ? static_cast<std::uint16_t>(object.personData[kCensorFlags]) : std::uint16_t{0};
    actor.censorFemale = object.personData[ts2::sim::kGenderPersonData] != 0;
    // The game picks a Sim's lights afresh as it moves.
    if (actor.place.m != own.litPlace || object.level != own.litLevel) {
        own.litPlace = actor.place.m;
        own.litLevel = object.level;
        const auto inLot = actor.lotFrame.rigidInverse() * actor.place;
        for (const auto& skinned : actor.skinned) {
            relight(scene, skinned.instance, inLot, object.level - 1);
        }
        for (const auto& held : actor.held) {
            relight(scene, held.instance, inLot, object.level - 1);
        }
    }
}

} // namespace app
