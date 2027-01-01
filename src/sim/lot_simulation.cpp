#include "sim/lot_simulation.hpp"

#include "content/downloads.hpp"
#include "sim/footsteps.hpp"
#include "sim/forget_object.hpp"
#include "sim/game_sort.hpp"
#include "sim/newborn_save.hpp"
#include "sim/beach_objects.hpp"
#include "sim/global_objects.hpp"
#include "sim/ground_click.hpp"
#include "sim/idle_spot.hpp"
#include "sim/import_lot.hpp"
#include "sim/in_view.hpp"
#include "sim/linked_interactions.hpp"
#include "sim/lot_clearing.hpp"
#include "sim/lot_businesses.hpp"
#include "sim/lot_class.hpp"
#include "sim/object_model.hpp"

#include "content/added_packages.hpp"
#include "content/build_scripts.hpp"
#include "content/genetics_catalog.hpp"
#include "content/household_wardrobes.hpp"
#include "content/recolour_catalog.hpp"
#include "content/install.hpp"
#include "content/lot.hpp"
#include "content/missing_walls.hpp"
#include "scene/lot_parts.hpp"
#include "content/neighborhood.hpp"
#include "content/scripts.hpp"
#include "content/ui_data.hpp"
#include "content/wants.hpp"
#include "diag/log.hpp"
#include "diag/timing.hpp"
#include "formats/hash.hpp"
#include "formats/dbpf.hpp"
#include "formats/face_shape.hpp"
#include "formats/lot_description.hpp"
#include "formats/object_archive.hpp"
#include "formats/resource_types.hpp"
#include "formats/simi.hpp"
#include "paths/names.hpp"
#include "sim/lua_runtime.hpp"
#include "sim/memories.hpp"
#include "sim/object_footprint.hpp"
#include "sim/object_reset.hpp"
#include "sim/object_turn.hpp"
#include "sim/overlay_events.hpp"
#include "sim/pie_menu.hpp"
#include "sim/recolour_rows.hpp"
#include "sim/route_destinations.hpp"
#include "sim/room_access.hpp"
#include "sim/route_goals.hpp"
#include "sim/route_portals.hpp"
#include "sim/selection.hpp"
#include "sim/snap.hpp"
#include "sim/step_over.hpp"
#include "sim/vacation_days.hpp"
#include "sim/want_refill.hpp"
#include "sim/witch_lots.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <limits>
#include <format>
#include <future>
#include <map>
#include <numbers>
#include <optional>
#include <set>
#include <vector>

namespace ts2::sim {

namespace {

const auto programStart = std::chrono::steady_clock::now();

// The seed the game makes from the clock: the time in seconds since 1970 xor (ms | ms << 16), where ms
// counts the milliseconds since the program started.
std::uint32_t clockSeed() {
    const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    const auto ms = static_cast<std::uint32_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - programStart).count());
    return static_cast<std::uint32_t>(seconds) ^ (ms | (ms << 16));
}

// Scripts may run this many primitives in one tick before they are stopped.
constexpr std::size_t kMaxStepsPerRun = 100000;
constexpr std::size_t kMaxLoggedStops = 32;
constexpr std::size_t kMaxLoggedStarts = 5000;  // a long play session's worth. The log file has its own cap too

} // namespace

content::ResourceIndex loadGameCode(const std::filesystem::path& install, const std::filesystem::path& neighborhood) {
    content::ResourceIndex index;
    const auto products = content::findProducts(install);
    // First, so that the few resources they share with the object packages stay those packages'.
    for (const auto& path : content::overridePackages(products)) {
        index.addPackage(path);
    }
    for (const auto& path : content::gameObjectPackages(products)) {
        index.addPackage(path);
    }
    content::addAddedPackages(index, products);
    content::addDownloads(index);
    content::addCharacters(index, neighborhood);
    return index;
}

namespace {

// The want definitions and want trees of the player's mods. The game reads both like any other
// resource, so a mod can replace one or add its own.
std::vector<content::WantResource> modWantResources(content::ResourceIndex& index) {
    std::vector<content::WantResource> out;
    for (const auto& r : index.resources()) {
        if (r.entry.key.type != types::kWantDefinition && r.entry.key.type != types::kWantTree) {
            continue;
        }
        try {
            out.push_back({r.entry.key, index.read(r)});
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("wants: a mod's want that can't be read is left out: ") + ex.what());
        }
    }
    return out;
}

class ArchivedObjects {
public:
    explicit ArchivedObjects(const std::filesystem::path& file) : package_(file) {
        for (const auto& e : package_.entries()) {
            if (e.key.type == archive::kType) {
                entries_.try_emplace(e.key.instance, e);
            }
        }
    }
    std::optional<std::uint32_t> firstGuid(std::uint32_t id) {
        const auto at = entries_.find(id);
        const auto record = at != entries_.end() ? archive::readRecord(package_.read(at->second)) : std::nullopt;
        return record && !record->objects.empty() ? std::optional(record->objects.front().guid) : std::nullopt;
    }

private:
    dbpf::Package package_;
    std::map<std::uint32_t, dbpf::IndexEntry> entries_;
};

void dropForeignArchives(World& world, CodeSource& code, const std::map<std::int32_t, std::filesystem::path>& places) {
    std::map<std::int16_t, std::optional<ArchivedObjects>> opened;
    world.dropForeignArchives(code, [&](std::uint32_t id, std::int16_t owner) -> std::optional<std::uint32_t> {
        try {
            const auto [archives, added] = opened.try_emplace(owner);
            if (const auto place = places.find(-owner); added && place != places.end()) {
                archives->second.emplace(place->second);
            }
            return archives->second ? archives->second->firstGuid(id) : std::nullopt;
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("simulation: object archives can't be read: ") + ex.what());
            return std::nullopt;
        }
    });
}

} // namespace

std::shared_ptr<LuaRuntime> loadGameScripts(const std::filesystem::path& install, CodeSource& code) {
    const auto package = content::objectScriptsPackage(install);
    if (!package) {
        return nullptr;
    }
    const auto loaded = content::loadObjectScripts(*package);
    auto runtime = std::make_shared<LuaRuntime>();
    runtime->installedPacks = content::installedPacksMask(content::findProducts(install));
    runtime->load(loaded.modules, loaded.scripts, &code);
    return runtime;
}

namespace {

// What a door's Portal check tree is given when the route planner asks about crossing it from `from`
// to `to`: the rooms at the two ends, their levels, parts and routing slots, and 0 (planning, where a
// Sim walking through gives 1). The apartment door's check reads the slots, so it can let a Sim
// through one way and not the other.
std::array<std::int16_t, 9> doorWayParams(const World& world, const StairPortal::End& from, const StairPortal::End& to) {
    constexpr std::int16_t kPlanning = 0;
    const auto room = [&](const StairPortal::End& end) {
        return static_cast<std::int16_t>(world.rooms().roomAtPosition(end.level - 1, end.x, end.y));
    };
    return {room(from), room(to), static_cast<std::int16_t>(from.level), static_cast<std::int16_t>(to.level), from.part, to.part,
            static_cast<std::int16_t>(from.slot), static_cast<std::int16_t>(to.slot), kPlanning};
}

std::vector<WallPiece> stageSides(const content::Lot& lot) {
    constexpr std::uint32_t kStageSide = 301;
    std::vector<WallPiece> sides;
    if (lot.stageWalls) {
        const wallgraph::PointIndex point(*lot.stageWalls);
        for (const auto& wall : lot.stageWalls->walls) {
            const auto* from = point(wall.from);
            const auto* to = point(wall.to);
            if (from != nullptr && to != nullptr) {
                sides.push_back({*from, *to, kStageSide});
            }
        }
    }
    return sides;
}

constexpr std::size_t kPortalFunction = 15;  // OBJf entry

// The first of `parts` with a Portal function, which checks and runs the way through them.
const SimObject* portalPart(const World& world, CodeSource& code, std::initializer_list<std::int16_t> parts) {
    for (const std::int16_t id : parts) {
        const SimObject* part = world.find(id);
        const ObjectType* type = part != nullptr ? code.objectType(part->definition.guid()) : nullptr;
        const auto* functions = type != nullptr ? code.objectFunctions(*type) : nullptr;
        if (functions != nullptr && kPortalFunction < functions->size() && (*functions)[kPortalFunction].action != 0) {
            return part;
        }
    }
    return nullptr;
}

// An object as a seat, with its Sit and Stand trees and its routing slots.
Seat seatOf(const World& world, CodeSource& code, const SimObject& object) {
    constexpr std::size_t kSitEntry = 0x1A, kStandEntry = 0x1B;
    const ObjectType* type = code.objectType(object.definition.guid());
    const auto* functions = type != nullptr ? code.objectFunctions(*type) : nullptr;
    const auto has = [&](std::size_t entry) { return functions != nullptr && entry < functions->size() && (*functions)[entry].action != 0; };
    Seat seat{&object, has(kSitEntry), has(kStandEntry), {}};
    if ((seat.hasSit || seat.hasStand) && type != nullptr) {
        for (const slot::Entry& entry : type->routingSlots) {
            seat.slots.push_back({entry, slotJoints(world, code, object, entry, type->group)});
        }
    }
    return seat;
}

// Where a Sim held by `container` may set off from (see seatStarts). None when no part of it has a
// Stand tree, or when it is a way through, such as an elevator.
std::vector<SeatStart> spotsBySeat(const World& world, CodeSource& code, const SimObject& container, const SlotGoalWorld& around) {
    constexpr std::size_t kLeadField = 0x13;
    constexpr std::size_t kMaxParts = 64;  // more is a sign of broken data
    const std::int16_t lead = container.data[kLeadField] > 0 ? container.data[kLeadField] : container.id;
    if (container.isPerson() || portalPart(world, code, {lead}) != nullptr) {
        return {};
    }
    std::vector<Seat> parts;
    world.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& o) {
        if (!o.isPerson() && !o.removed && o.x != kOffLot && (o.id == container.id || o.id == lead || o.data[kLeadField] == lead)) {
            parts.push_back(seatOf(world, code, o));
        }
        return parts.size() >= kMaxParts;
    });
    return std::ranges::any_of(parts, &Seat::hasStand) ? seatStarts(parts, around) : std::vector<SeatStart>{};
}

// What crossing between `parts` costs: 1 + the portal part's data 0x35 / 100.
float portalCost(const World& world, CodeSource& code, std::initializer_list<std::int16_t> parts) {
    constexpr std::size_t kCostField = 0x35;
    const SimObject* part = portalPart(world, code, parts);
    return part != nullptr ? 1.0f + 0.01f * static_cast<float>(part->data[kCostField]) : 1.0f;
}

} // namespace

std::function<bool(std::size_t)> overridePackagesOf(const content::ResourceIndex& index, const std::filesystem::path& install) {
    std::vector<bool> listed(index.packageCount(), false);
    for (std::size_t i = 0; i < listed.size(); ++i) {
        const std::filesystem::path& path = index.packagePath(i);
        const auto relative = path.lexically_relative(install);
        listed[i] = !relative.empty() && *relative.begin() != ".." && paths::foldedName(path.parent_path().filename()) == "overrides" &&
                    paths::foldedName(path.parent_path().parent_path().filename()) == "res";
    }
    return [listed = std::move(listed)](std::size_t package) { return package < listed.size() && listed[package]; };
}

std::function<bool(std::size_t)> definitionPackages(const content::ResourceIndex& index, const std::filesystem::path& install) {
    const auto inInstall = [&](const std::filesystem::path& path) {
        const auto relative = path.lexically_relative(install);
        return !relative.empty() && *relative.begin() != "..";
    };
    std::vector<bool> listed(index.packageCount(), false);
    std::optional<std::size_t> newestSnapshot;
    for (std::size_t i = 0; i < listed.size(); ++i) {
        const std::filesystem::path& path = index.packagePath(i);
        if (inInstall(path)) {
            if (paths::foldedName(path.filename()) == "objects.package" && paths::foldedName(path.parent_path().filename()) == "objects") {
                newestSnapshot = i;
            } else {
                listed[i] = true;
            }
        } else if (path.parent_path().filename() != "Characters") {
            listed[i] = true;
        }
    }
    if (newestSnapshot) {
        listed[*newestSnapshot] = true;
    }
    return [listed = std::move(listed)](std::size_t package) { return package < listed.size() && listed[package]; };
}

// Where other packages (Downloads) stand is not known yet, so they come last.
std::function<int(std::size_t)> definitionRanks(const content::ResourceIndex& index) {
    std::vector<int> ranks(index.packageCount(), 3);
    for (std::size_t i = 0; i < ranks.size(); ++i) {
        const std::string name = paths::foldedName(index.packagePath(i).filename());
        ranks[i] = name.ends_with(".bundle.package") ? 0 : name == "objects.package" ? 1 : name == "spobjects.package" ? 2 : 3;
    }
    return [ranks = std::move(ranks)](std::size_t package) { return package < ranks.size() ? ranks[package] : 3; };
}

std::function<bool(std::size_t)> objectTypePackages(const content::ResourceIndex& index, const std::filesystem::path& install) {
    std::vector<bool> characters(index.packageCount(), false);
    for (std::size_t i = 0; i < characters.size(); ++i) {
        characters[i] = index.packagePath(i).parent_path().filename() == "Characters";
    }
    return [listed = definitionPackages(index, install), characters = std::move(characters)](std::size_t package) {
        return listed(package) || (package < characters.size() && characters[package]);
    };
}

LotSimulation::LotSimulation(const std::filesystem::path& install, const std::filesystem::path& lot,
                             std::function<void(const StepInfo&)> onLoadStep, std::optional<std::uint32_t> seed,
                             std::optional<std::int16_t> lastNeighborhood,
                             const std::function<void(LotSimulation&)>& beforeLoad, const std::filesystem::path& neighborhoodPackage)
    : index_(loadGameCode(install, neighborhoodPackage.empty() ? content::neighborhoodOfLot(lot) : neighborhoodPackage.parent_path())), code_(index_), vm_(code_, {.maxSteps = kMaxStepsPerRun}, &world_),
      installedPacks_(content::installedPacksMask(content::findProducts(install))), motiveUpdate_(code_, installedPacks_) {
    lotFile_ = lot;
    world_.setLoadingLot(true);
    const auto lotName = lot.stem();
    world_.setCreateSimLot(lotName == "CAS!" || lotName == "YACAS!");
    world_.setRoofOver([this](float x, float y, std::int32_t topLevel) { return placementRoofs_ && placementRoofs_->covers(x, y, topLevel); });
    const auto asScriptsCount = [](const std::vector<RouteRect>& rects) {
        std::vector<std::array<float, 4>> out;
        for (const RouteRect& r : rects) {
            out.push_back({r.y0, r.x0, r.y1, r.x1});
        }
        return out;
    };
    world_.setObjectFootprint([this, asScriptsCount](const SimObject& object) { return asScriptsCount(standingFootprint(object)); });
    world_.setSpanningFootprint([this, asScriptsCount](const SimObject& object) { return asScriptsCount(spanningFootprint(object)); });
    motiveUpdate_.setMemoryScore([this](SimObject& sim) { updateMemoryScore(sim); });
    vm_.onInteractionStart = [this](const SimObject& sim, const QueuedInteraction& started) { logInteractionStart(sim, started); };
    code_.setDefinitionPackages(definitionPackages(index_, install), definitionRanks(index_));
    code_.setTypePackages(objectTypePackages(index_, install));
    code_.setOverridePackages(overridePackagesOf(index_, install));
    // Read in the background from the start, so that a birth doesn't stop the game to read it.
    const auto catalog = std::async(std::launch::async, [install] {
                             try {
                                 return content::loadGeneticsCatalog(content::findProducts(install));
                             } catch (const std::exception& ex) {
                                 diag::warnOnce(std::string("genetics: the skin catalogs can't be read: ") + ex.what());
                                 return content::GeneticsCatalog{};
                             }
                         }).share();
    world_.setGeneticsCatalog([catalog] { return &catalog.get(); });
    auto recolours = std::async(std::launch::async, [install] {
        try {
            return content::loadRecolourCatalog(content::findProducts(install));
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("recolours: the material catalogs can't be read: ") + ex.what());
            return content::RecolourCatalog{};
        }
    });
    world_.geneticsRandom().seed(seed ? *seed : clockSeed());
    world_.characterRandom().seed(seed ? *seed : clockSeed());
    vm_.resetSim = [this](SimObject& sim) {
        if (const ObjectType* type = code_.objectType(sim.definition.guid())) {
            resetAfterFailure(sim, *type);
        }
    };
    content::Lot readLot = content::loadLot(lot);
    content::useFallbackTypes(readLot, [this](std::uint32_t guid) {
        const ObjectType* type = code_.objectType(guid);
        return type != nullptr && type->definition.field(objd::field::kType) != kPersonType;
    });
    products_ = content::findProducts(install);
    buildScripts_ = content::loadBuildScripts(products_);
    const bool wallsReplaced = replaceMissingWalls(readLot);
    lot_ = std::make_shared<const content::Lot>(std::move(readLot));
    // Held here too, as the route world lets lot_ go when a load script first needs it.
    const std::shared_ptr<const content::Lot> held = lot_;
    const content::Lot& saved = *held;
    objectModels_ = saved.objectModels;
    savedJoints_ = saved.savedJoints;
    report_ = buildWorld(saved, code_, world_);
    if (wallsReplaced) {
        std::vector<std::int16_t> ids;
        world_.nextAfter(0, [&](const SimObject& o) {
            ids.push_back(o.id);
            return false;
        });
        for (const std::int16_t id : ids) {
            constexpr std::size_t kRoomField = 0x1D;
            SimObject* o = world_.find(id);
            if (o != nullptr && o->data[kRoomField] != -1 && o->x >= 0 && o->y >= 0) {
                world_.updateRoom(*o);
            }
        }
    }
    // An object with its fallback type has that type's model, not a saved one.
    for (const content::LotObject& o : saved.objects) {
        const SimObject* object = o.fallback ? world_.find(static_cast<std::int16_t>(o.id)) : nullptr;
        const std::uint16_t row = object != nullptr ? object->definition.field(objd::field::kDefaultModel) : 0;
        if (row != 0) {
            constexpr std::uint16_t kModelNames = 0x85;
            objectModels_[o.id] = drawnModelName(code_.dataName(object->group, kModelNames, row).value_or(""));
        }
    }
    recolours_ = recolours.get();
    applyChosenRecolours(saved, code_, world_, recolours_);
    world_.setGiveRecolour([this](SimObject& object, const ChosenRecolour& r) {
        return applyRecolour(code_, object, recolours_, r.model, r.subset, r.material);
    });
    world_.nextAfter(0, [&](const SimObject& o) {
        savedGuids_.emplace(static_cast<std::uint32_t>(o.id), o.definition.guid());
        return false;
    });
    buildingPrices_ = std::async(std::launch::async, [install, products = products_, scripts = buildScripts_]() -> std::optional<content::BuildingPrices> {
                          try {
                              return content::loadBuildingPrices(install, products, scripts);
                          } catch (const std::exception& ex) {
                              diag::warnOnce(std::string("lot value: the build prices can't be read: ") + ex.what());
                              return std::nullopt;
                          }
                      }).share();
    std::map<std::int16_t, SimAsSaved> asSaved;
    takeLotShape(saved);
    world_.setNeighborRemap(saved.neighborRemap ? std::optional(saved.neighborRemap->neighborIds) : std::nullopt);
    world_.setLotRemap(saved.lotRemap);
    std::set<std::uint32_t> unreadOutfits = saved.outfitNumbers;
    std::erase_if(unreadOutfits, [&](std::uint32_t number) { return saved.outfits.contains(number); });
    world_.setLotOutfits(saved.outfits, std::move(unreadOutfits));
    std::copy_n(saved.globals.begin(), std::min(saved.globals.size(), vm_.globals.size()), vm_.globals.begin());
    // The game sets these anew on each load. It allows 8 visitors at once on a fast computer.
    constexpr std::size_t kCommandLineSwitches = 0x21, kMostVisitors = 0x32;
    constexpr std::int16_t kVisitorsOnFastComputer = 8;
    vm_.globals[kCommandLineSwitches] = 0;
    vm_.globals[kMostVisitors] = kVisitorsOnFastComputer;
    checkHeldSpeed(vm_.globals);
    writeMode();
    world_.setLotTicks(saved.simulatorTicks);
    world_.householdBudget = saved.householdBudget;
    // A lot saved without a random state starts from the clock, as the game seeds its generator.
    vm_.rng.seed(saved.randomState ? *saved.randomState : seed ? *seed : clockSeed());
    updateTimeOfDay(vm_.globals);
    setGameEdition(vm_.globals, installedPacks_);
    constexpr std::size_t kLastNeighborhoodGlobal = 0x2B;
    if (lastNeighborhood && kLastNeighborhoodGlobal < vm_.globals.size()) {
        vm_.globals[kLastNeighborhoodGlobal] = *lastNeighborhood;
    }
    // The want definitions come first: wants saved by an older game take numbers from them as the
    // neighborhood loads.
    if (const auto wants = content::wantsPackage(install)) {
        const auto mods = modWantResources(index_);
        auto defs = std::make_shared<content::WantDefinitions>(content::loadWantDefinitions(*wants, mods));
        if (const auto tuning = content::wantTuningPackage(install)) {
            const std::string text = content::loadWantTuning(*tuning);
            defs->categories = content::parseWantCategories(text);
            defs->aspirationLevels = content::parseAspirationLevels(text);
            defs->lifetimeGoals = content::parseLifetimeGoals(text);
            defs->lifetimeWants = content::parseLifetimeWants(text);
            if (const auto influence = content::parseInfluenceCurve(text)) {
                defs->influenceLevels = influence->inverse();
            }
        }
        world_.setWantDefinitions(std::move(defs));
        if (const auto trees = content::wantTreesPackage(install)) {
            world_.setWantTrees(std::make_shared<const std::vector<want_trees::Tree>>(content::loadWantTrees(*trees, mods)));
        }
    }
    world_.setWitchLotNames([install, names = std::optional<std::array<std::string, 2>>{}]() mutable {
        if (names) {
            return *names;
        }
        constexpr std::uint32_t kNeighborhoodText = 0x7F3A262A, kFortress = 0x00DF0010, kPalace = 0x00DF0011;  // leakcheck: ok
        content::UiData texts(install);
        names = {texts.text(kNeighborhoodText, kFortress), texts.text(kNeighborhoodText, kPalace)};
        return *names;
    });
    const auto hoodFolder = neighborhoodPackage.empty() ? content::neighborhoodOfLot(lot) : neighborhoodPackage.parent_path();
    const auto hood = content::neighborhoodPackage(hoodFolder);
    if (std::filesystem::exists(hood)) {
        const content::Neighborhood loaded = content::loadNeighborhood(hood);
        findHousehold(loaded, lot);
        std::map<std::int32_t, std::string> names;
        const auto records = content::neighborhoodRecords(hoodFolder.parent_path(), &names);
        world_.setNeighborhood(savedNeighborhood(loaded, code_, records, world_.wantDefinitions(), std::move(names)));
        dropForeignArchives(world_, code_, loaded.subPackages);
        try {
            dbpf::Package package{hood};
            world_.setFamilyWardrobes(content::readHouseholdWardrobes(package));
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("household wardrobes can't be read, every household owns none: ") + ex.what());
        }
        addTypeNeighbors(world_, code_);
        asSaved = simsAsSaved(world_);
        linkSimsToNeighbors(world_);
        world_.nextAfter(0, [&](const SimObject& object) {
            loadSimWants({world_, code_, vm_, installedPacks_}, object);
            return false;
        });
        // Globals 0x28 and 0x36 are the id and type of the neighborhood that places the lot: a
        // sub-neighborhood's for one of its lots, so that "Lot - Is College Lot?" sees type 2 on a
        // college's lots. Scripts ask NeighborhoodManager about the id.
        constexpr std::size_t kCurrentNeighborhoodGlobal = 0x28, kNeighborhoodTypeGlobal = 0x36;
        const auto number = content::lotNumber(lot);
        const auto placing = number ? world_.placedLotNeighborhood(*number) : std::nullopt;
        const nhoodid::NeighborhoodId* current = loaded.identity ? &*loaded.identity : nullptr;
        if (placing) {
            if (const auto it = std::ranges::find(records, *placing, &nhoodid::NeighborhoodId::id); it != records.end()) {
                current = &*it;
            }
        }
        std::optional<nhoodid::NeighborhoodId> openedFrom;
        if (!neighborhoodPackage.empty()) {
            openedFrom = content::neighborhoodIdentity(neighborhoodPackage);
            current = openedFrom ? &*openedFrom : current;
        }
        if (current != nullptr && kNeighborhoodTypeGlobal < vm_.globals.size()) {
            vm_.globals[kCurrentNeighborhoodGlobal] = static_cast<std::int16_t>(current->id);
            vm_.globals[kNeighborhoodTypeGlobal] = static_cast<std::int16_t>(current->type);
        }
        // The game sets Current House and the lot type from the lot itself after reading the saved
        // globals. A lot copied in under a new number keeps its old one there until it is saved.
        constexpr std::size_t kCurrentHouseGlobal = 0x0A, kLotTypeGlobal = 0x29;
        if (number) {
            world_.setLotNumber(*number);
            world_.dropUnknownFromBusiness(*number);
            vm_.globals[kCurrentHouseGlobal] = static_cast<std::int16_t>(*number);
        } else if (!neighborhoodPackage.empty()) {
            // Create a Sim's backdrop runs only on house 0, its own lot.
            vm_.globals[kCurrentHouseGlobal] = 0;
        }
        if (number && loaded.lotTypes.contains(*number)) {
            world_.setLotType(loaded.lotTypes.at(*number));
            vm_.globals[kLotTypeGlobal] = static_cast<std::int16_t>(loaded.lotTypes.at(*number));
            // Versions up to 0.4.5 left the building's type in an apartment's own package. The next save
            // corrects it.
            constexpr std::uint8_t kApartment = 9;
            if (world_.lotType() == kApartment) {
                world_.changeLotType(*number, kApartment);
                world_.setLotFlags(*number, nhood::kApartmentFlag, true);
            }
        }
        // Global 9, Current Family, is the lot's household (see World::lotHousehold), or 0, whatever
        // the lot saved. The lot's scripts make that family's missing Sims as it loads, so a stale value
        // from a shipped college lot would bring another family to the mailbox.
        constexpr std::size_t kCurrentFamilyGlobal = 0x09;
        if (number) {
            world_.pickGuestHousehold();
            vm_.globals[kCurrentFamilyGlobal] = static_cast<std::int16_t>(world_.lotHousehold().value_or(0));
        }
        if (number && loaded.lotShapes.contains(*number)) {
            const auto& shape = loaded.lotShapes.at(*number);
            world_.setLotShape({shape.beachSide});
            lotDescription_ = shape;
        }
        classLoadedLot(world_, code_, vm_.globals);
        if (number) {
            const auto seasons = current ? current->seasons : nhoodid::NeighborhoodId{}.seasons;
            world_.weather() = content::lotWeather(lot, seasons, world_.lotIsHome());
            loadedInSeason_ = content::lotWeather(lot, seasons, true).values[weather::Weather::kSeason];
        } else {
            world_.weather() = loaded.weather.value_or(weather::Weather{});
        }
        constexpr std::uint32_t kSeasonsPack = 1u << 7;
        if ((installedPacks_ & kSeasonsPack) == 0) {
            for (const auto value : {weather::Weather::kAccumulationLevel, weather::Weather::kAccumulationType, weather::Weather::kPrecipitationType}) {
                world_.weather().values[value] = 0;
            }
        }
        setWitchLotWeather(world_, installedPacks_);
        findCharacterFiles();
        world_.setHasCharacterFile([this](std::int16_t neighbor) { return characterFile(neighbor).has_value(); });
        world_.setHasFaceShape([this](std::int16_t neighbor) { return parentFaceShape(*this, neighbor).has_value(); });
        const auto archiveFile = [this, hood, places = loaded.subPackages](std::int16_t owner) -> std::optional<std::filesystem::path> {
            if (owner >= 0) {
                return owner > 0 ? characterFile(owner) : std::optional(hood);
            }
            const auto place = places.find(-owner);
            return place != places.end() ? std::optional(place->second) : std::nullopt;
        };
        const std::size_t lost = world_.dropLostArchives([archiveFile](std::int16_t owner) -> std::optional<std::set<std::uint32_t>> {
            try {
                if (const auto file = archiveFile(owner)) {
                    std::set<std::uint32_t> ids;
                    const dbpf::Package package(*file);
                    for (const auto& e : package.entries()) {
                        if (e.key.type == archive::kType) {
                            ids.insert(e.key.instance);
                        }
                    }
                    return ids;
                }
            } catch (const std::exception& ex) {
                diag::warnOnce(std::string("simulation: object archives can't be read: ") + ex.what());
            }
            return std::nullopt;
        });
        if (lost != 0) {
            diag::warnOnce("simulation: " + std::to_string(lost) + " saved items lost their stored object and are plain items now");
        }
        world_.setArchiveCounterReader([archiveFile](std::int16_t owner) -> std::optional<std::uint32_t> {
            try {
                if (const auto file = archiveFile(owner)) {
                    dbpf::Package character(*file);
                    for (const auto& e : character.entries()) {
                        if (e.key.type == archive::kCounterType && e.key.instance == 0) {
                            const auto bytes = character.read(e);
                            if (bytes.size() >= 8) {
                                return static_cast<std::uint32_t>(bytes[4] | bytes[5] << 8 | bytes[6] << 16 | static_cast<std::uint32_t>(bytes[7]) << 24);
                            }
                        }
                    }
                }
            } catch (const std::exception& ex) {
                diag::warnOnce(std::string("simulation: an archive counter can't be read: ") + ex.what());
            }
            return std::nullopt;
        });
        std::set<std::int32_t> movedOutOf;
        for (const auto& [id, shape] : loaded.lotShapes) {
            if (shape.movedOutOf) {
                movedOutOf.insert(id);
            }
        }
        world_.setSavedLotMoneyReader([hood, movedOutOf](std::int32_t lot) -> std::optional<World::SavedLotMoney> {
            std::filesystem::path file = hood.parent_path() / "Lots" / hood.parent_path().filename();
            file += "_Lot" + std::to_string(lot) + ".package";
            std::error_code ec;
            if (lot <= 0 || !std::filesystem::is_regular_file(file, ec)) {
                return std::nullopt;
            }
            try {
                dbpf::Package package(file);
                std::optional<World::SavedLotMoney> money;
                std::optional<simi::LotValue> parts;
                std::optional<std::uint32_t> flags;
                std::optional<std::int32_t> land;
                bool played = false;
                for (const auto& e : package.entries()) {
                    played = played || e.key.type == simi::kType;
                    if (e.key.type == simi::kType && !money) {
                        const auto bytes = package.read(e);
                        if (const auto funds = simi::readFunds(bytes)) {
                            money = World::SavedLotMoney{*funds, std::nullopt};
                            parts = simi::readLotValue(bytes);
                        }
                    } else if (e.key.type == nhood::kLotInfoType && !flags) {
                        if (const auto info = nhood::readLotInfo(package.read(e))) {
                            flags = info->flags;
                            land = landValue(static_cast<std::int32_t>(info->width), static_cast<std::int32_t>(info->depth), info->roadSides);
                        }
                    }
                }
                constexpr std::uint32_t kLeaveOutSecond = 8;
                if (!played && land) {
                    money = World::SavedLotMoney{std::nullopt, land};
                }
                if (money && parts && flags) {
                    money->value = simi::lotValue(*parts, (*flags & kLeaveOutSecond) == kLeaveOutSecond || movedOutOf.contains(lot));
                }
                return money;
            } catch (const std::exception& ex) {
                diag::warnOnce(std::string("simulation: a lot's saved funds can't be read: ") + ex.what());
            }
            return std::nullopt;
        });
        // Both open the file each time, as a save rewrites it.
        world_.setArchiveReader([archiveFile](std::uint32_t id, std::int16_t owner) -> std::optional<std::vector<std::uint8_t>> {
            try {
                if (const auto file = archiveFile(owner)) {
                    dbpf::Package in(*file);
                    for (const auto& e : in.entries()) {
                        if (e.key.type == archive::kType && e.key.instance == id) {
                            return in.read(e);
                        }
                    }
                }
            } catch (const std::exception& ex) {
                diag::warnOnce(std::string("simulation: object archives can't be read: ") + ex.what());
            }
            return std::nullopt;
        });
        world_.setArchivePictureReader([archiveFile](std::uint32_t id, std::int16_t owner) {
            std::vector<archive::PictureCopy> pictures;
            try {
                if (const auto file = archiveFile(owner)) {
                    dbpf::Package in(*file);
                    for (const auto& e : in.entries()) {
                        if ((e.key.type == archive::kMaterialCopy || e.key.type == archive::kTextureCopy) && e.key.instance == id) {
                            pictures.push_back({e.key.type, e.key.instanceHigh, in.read(e)});
                        }
                    }
                }
            } catch (const std::exception& ex) {
                diag::warnOnce(std::string("simulation: the pictures of put away objects can't be read: ") + ex.what());
            }
            return pictures;
        });
    }
    world_.setSavedLotPictureReader([this](const std::string& name) -> std::optional<content::LotPicture> {
        content::LotPicture picture{name, {}, {}};
        try {
            dbpf::Package package(lotFile_);
            const auto part = [&](std::uint32_t type, const char* ending) {
                const auto named = hash::scenegraphKey(name + ending);
                const auto at = std::ranges::find_if(package.entries(), [&](const auto& e) {
                    return e.key.type == type && e.key.instance == named.instance && e.key.instanceHigh == named.instanceHigh;
                });
                return at != package.entries().end() ? package.read(*at) : std::vector<std::uint8_t>{};
            };
            picture.material = part(archive::kMaterialKey, "_txmt");
            picture.texture = part(archive::kTextureKey, "_txtr");
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("simulation: a picture of the lot can't be read: ") + ex.what());
        }
        return picture.material.empty() || picture.texture.empty() ? std::nullopt : std::optional(std::move(picture));
    });
    world_.setScripts(loadGameScripts(install, code_));
    std::unordered_set<std::int16_t> fromSave;
    world_.nextAfter(0, [&](const SimObject& o) {
        fromSave.insert(o.id);
        return false;
    });
    if (beforeLoad) {
        beforeLoad(*this);
    }
    if (!world_.lotTrip().onTrip && !movingIn_ && world_.resumedTrip(false, inVacationPlace(vm_.globals))) {
        enterLot({});
    }
    if (world_.lotNumber()) {
        setFunds(vm_.globals, world_.openingFunds());
    }
    vm_.onStep = std::move(onLoadStep);
    // Effects a script starts or stops as the lot loads go into the ones the lot opens with.
    world_.setEffectCommands([this](const EffectCommand& c) {
        if (SimObject* object = world_.find(c.object)) {
            changeSavedEffects(*object, c);
        }
    });
    makeGlobalObjects(world_, code_, vm_);
    if (newLot_) {
        makeBeachObjects(world_, vm_);
    }
    startObjects();
    clearAfterMoveOut();
    const std::int32_t season = world_.weather().values[weather::Weather::kSeason];
    if (loadedInSeason_ && *loadedInSeason_ != season) {
        vm_.sendMessage(message::kSeasonChanged, {static_cast<std::int16_t>(season), static_cast<std::int16_t>(*loadedInSeason_), 0, 0});
    }
    if (!saved.importSignatures.empty()) {
        imported_ = true;
        constexpr std::uint32_t kTemplateSignature = 2;
        runImportLot(std::ranges::find(saved.importSignatures, kTemplateSignature) != saved.importSignatures.end());
    }
    if (movingIn_) {
        startMoveIn(*movingIn_);
    }
    removeSimsWhoLeft(asSaved);
    freeLeftInUse();
    // What the load deleted is gone before Live mode starts, so the ids of the lot's unknown objects
    // are free for its tool and the first tick.
    freeRemoved();
    vm_.onStep = nullptr;
    world_.setEffectCommands({});
    world_.nextAfter(0, [&](const SimObject& o) {
        if (!fromSave.contains(o.id)) {
            madeAsLoaded_.insert(o.id);
        }
        return false;
    });
    enterLiveMode(saved);
}

void LotSimulation::classLotForSave() {
    constexpr std::size_t kNeighborhoodTypeGlobal = 0x36;
    const auto lot = world_.lotNumber();
    if (!lot || !lotDescription_) {
        return;
    }
    const auto worth = lotWorth(world_, code_, vm_.globals.at(kNeighborhoodTypeGlobal), *lot, true);
    if (worth) {
        classSavedLot(world_, code_, vm_.globals, static_cast<std::int32_t>(lotDescription_->width) * 10, *worth);
    }
}

// The railings of the stair pieces `pieces`, each piece asked for its model type.
std::int32_t LotSimulation::stairRailings(const std::vector<std::int16_t>& pieces) {
    constexpr std::uint16_t kGetModelType = 0x30;  // OBJf entry
    std::int32_t railings = 0;
    for (const std::int16_t id : pieces) {
        SimObject* piece = world_.find(id);
        const ObjectType* type = piece != nullptr ? code_.objectType(piece->definition.guid()) : nullptr;
        const auto* functions = type != nullptr ? code_.objectFunctions(*type) : nullptr;
        if (functions == nullptr || kGetModelType >= functions->size() || !vm_.hasTree(type->group, (*functions)[kGetModelType].action)) {
            continue;
        }
        const RunResult r = vm_.runEvent(*piece, type->group, (*functions)[kGetModelType].action, id, {});
        note(r, id);
        if (piece = world_.find(id); piece != nullptr && r.outcome == Outcome::True) {
            railings += railingsOf(piece->thread.temps[0]);
        }
    }
    return railings;
}

// Scores the rooms' floors and walls, and has the Sims' Environment follow the score from then on.
void LotSimulation::scoreBuilding(const content::Lot& lot) {
    const std::optional<content::BuildingPrices>& prices = buildingPrices_.get();
    if (!prices) {
        return;
    }
    roomScores_ = RoomScores(lot, world_.rooms(), buildScripts_, *prices, RoomScoreTunings::from(code_.tunings()));
    objectsScoredAt_.reset();
    motiveUpdate_.setRoomScore([this](const SimObject& sim) {
        if (objectsScoredAt_ != ticks_) {
            roomScores_.countObjects(world_, code_, hasModel_);
            objectsScoredAt_ = ticks_;
        }
        return roomScores_.at(sim, floorLight_ ? floorLight_(sim) : std::nullopt);
    });
}

void LotSimulation::enterLiveMode(const content::Lot& lot) {
    scoreBuilding(lot);
    valueBuilding(lot);
    valueObjects();
}

void LotSimulation::valueBuilding(const content::Lot& lot) {
    if (!lotDescription_) {
        return;
    }
    diag::Timer timer("lot value");
    const std::optional<content::BuildingPrices>& prices = buildingPrices_.get();
    const auto building = prices ? content::buildingValue(lot, buildScripts_, *prices) : std::nullopt;
    if (!building) {
        diag::warnOnce("lot value: the lot keeps its saved value, as its prices or walls can't be read");
        return;
    }
    valuedBuilding_ = {landValue(static_cast<std::int32_t>(lotDescription_->width), static_cast<std::int32_t>(lotDescription_->depth), lotDescription_->roadSides),
                       *building, prices->stairRailing, content::hasBuilding(lot, buildScripts_)};
    if (lot.worldBounds) {
        vm_.globals.at(global::kLotSize) =
            static_cast<std::int16_t>(static_cast<std::uint32_t>(lot.worldBounds->maxX) - static_cast<std::uint32_t>(lot.worldBounds->minX) + 1u);
    }
}

void LotSimulation::valueObjects() {
    const ObjectsValue objects = objectsValue(world_, code_);
    if (const auto family = world_.playedFamily(); family && !world_.lotTrip().onTrip) {
        world_.setFamilyHomeFlags(*family, (objects.telephone ? World::kHasTelephone : 0) | (objects.baby ? World::kHasBaby : 0) |
                                               (objects.computer ? World::kHasComputer : 0));
    }
    if (!valuedBuilding_) {
        return;
    }
    LotValueParts parts;
    parts.land = valuedBuilding_->land;
    parts.furnishings = objects.furnishings;
    parts.buildObjects = static_cast<std::int32_t>(static_cast<std::uint32_t>(objects.buildObjects) +
                                                   static_cast<std::uint32_t>(stairRailings(objects.stairPieces)) * static_cast<std::uint32_t>(valuedBuilding_->stairRailing));
    parts.building = valuedBuilding_->building;
    world_.setLotValueParts(parts);

    const auto set = [this](std::size_t high, std::size_t low, std::int32_t value) {
        constexpr std::int32_t kSplit = 1000;
        vm_.globals.at(high) = static_cast<std::int16_t>(value / kSplit);
        vm_.globals.at(low) = static_cast<std::int16_t>(value % kSplit);
    };
    set(global::kLotValueHigh, global::kLotValueLow, parts.land);
    set(global::kObjectsValueHigh, global::kObjectsValueLow,
        static_cast<std::int32_t>(static_cast<std::uint32_t>(parts.furnishings) + static_cast<std::uint32_t>(parts.buildObjects)));
    vm_.globals.at(global::kLotHasHouse) = objects.house || valuedBuilding_->stands ? 1 : 0;
}

bool LotSimulation::replaceMissingWalls(content::Lot& lot) {
    const auto anyFence = [](const auto& coverings) { return std::ranges::any_of(coverings, [](const auto& c) { return walllayer::isFence(c.type); }); };
    std::set<std::uint32_t> known, halfWalls, greenhouse;
    if (anyFence(lot.savedWallCoverings) || !lot.fencePosts.empty()) {
        known = content::loadFencesWith(products_, "guid");
        halfWalls = content::loadFencesWith(products_, "ishalfwall");
        greenhouse = content::loadGreenhouseFences(products_);
        for (const auto& fence : buildScripts_.fences) {
            known.insert(fence.id);
        }
    }
    return content::replaceMissingWalls(lot, buildScripts_, [&](std::uint32_t style) -> std::optional<content::WallManager::Fence> {
        if (!known.contains(style)) {
            return std::nullopt;
        }
        content::WallManager::Fence fence;
        fence.halfWall = halfWalls.contains(style);
        fence.greenhouse = greenhouse.contains(style);
        return fence;
    });
}

void LotSimulation::takeLotShape(const content::Lot& lot) {
    if (lot.worldBounds) {
        const auto& b = *lot.worldBounds;
        world_.setTileBounds(World::TileBounds{b.minX, b.minY, b.maxX, b.maxY, b.minLevel, b.maxLevel});
    }
    {
        // A copy of the grid, as the lot is let go once the route world is built.
        const scene::Heights fromLot(lot);
        const auto heights = std::make_shared<const scene::Heights>(fromLot.grid() ? std::make_shared<const array3d::Array3D>(*fromLot.grid())
                                                                                   : nullptr);
        const int groundLevel = content::gridLevel(lot, 1);
        floorHeight_ = [heights, groundLevel](std::int32_t level, float x, float y) { return heights->blended(level - 1 + groundLevel, x, y); };
    }
    world_.setWalls(WallTiles::fromLot(lot));
    world_.setSightWalls(WallTiles::builtWalls(lot));
    world_.setSnapWalls(WallTiles::coveredWalls(lot));
    world_.setStageSides(WallTiles::stageSides(lot));
    {
        // A wall style stops Sims by its blocksLocomotion, a fence unless Sims may walk over it. A
        // covering the catalog doesn't have stops them.
        const std::set<std::uint32_t> walkOver = content::loadWalkOverFences(products_);
        world_.setNearWalls(WallTiles::stoppingWalls(lot, [&](std::uint32_t covering) {
            if (walllayer::isFence(covering)) {
                return !walkOver.contains(covering);
            }
            const auto style = buildScripts_.wallStyles.find(covering);
            return style == buildScripts_.wallStyles.end() || style->second.blocksLocomotion;
        }));
    }
    const std::set<std::uint32_t> greenhouse = content::loadGreenhouseFences(products_);
    world_.setLoadWalls(WallTiles::wallsCovered(lot, [this, &greenhouse](std::uint32_t covering) {
        if (walllayer::isFence(covering)) {
            return greenhouse.contains(covering);
        }
        const auto style = buildScripts_.wallStyles.find(covering);
        return style == buildScripts_.wallStyles.end() || style->second.bearsLoad;
    }));
    std::vector<World::WallSection> sections;
    std::unordered_map<std::int32_t, const wallgraph::Wall*> walls;
    std::optional<wallgraph::PointIndex> points;
    if (lot.roomGraph) {
        for (const auto& w : lot.roomGraph->walls) {
            walls.emplace(w.id, &w);
        }
        points.emplace(*lot.roomGraph);
    }
    for (const auto& e : lot.wallCoverings) {
        if (!buildScripts_.isRoomWall(e.type)) {
            continue;
        }
        World::WallSection section;
        if (const auto wall = walls.find(static_cast<std::int32_t>(e.wall)); wall != walls.end() && points) {
            const auto* from = (*points)(wall->second->from);
            const auto* to = (*points)(wall->second->to);
            if (from != nullptr && to != nullptr) {
                section = {*from, *to, true};
            }
        }
        sections.push_back(section);
    }
    world_.setWallSections(std::move(sections));
    {
        static constexpr std::uint32_t kKeptOutStyles[] = {300, 301};
        std::vector<WallPiece> pieces;
        for (const auto& e : lot.wallCoverings) {
            const auto wall = walls.find(static_cast<std::int32_t>(e.wall));
            if (wall == walls.end() || !points || buildScripts_.fenceArches.contains(e.type) ||
                std::ranges::find(kKeptOutStyles, e.type) != std::end(kKeptOutStyles)) {
                continue;
            }
            const auto* from = (*points)(wall->second->from);
            const auto* to = (*points)(wall->second->to);
            if (from != nullptr && to != nullptr) {
                pieces.push_back({*from, *to, e.type});
            }
        }
        world_.setWallOutline(std::make_shared<const WallOutline>(pieces, stageSides(lot)), greenhouse);
        const std::set<std::uint32_t> walkOver = content::loadWalkOverFences(products_);
        std::vector<WallPiece> joining;
        for (const WallPiece& piece : pieces) {
            if (walkOver.contains(piece.type)) {
                joining.push_back(piece);
            }
        }
        world_.setRoomJoiningWalls(std::move(joining));
    }
    if (const auto graph = lot.layerGraphs.find(content::kLayerGraphInstances[1]); graph != lot.layerGraphs.end()) {
        world_.setWeatherRegions(RoomMap(graph->second));
    }
    world_.setOutside(OutsideGrid(lot, world_.weatherRegions()));
    paintsUnderfoot_ = content::PaintsUnderfoot(lot);
    floorNames_.clear();
    for (const auto& [id, pattern] : lot.floorPatterns) {
        std::string name = pattern.name;
        std::transform(name.begin(), name.end(), name.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c; });
        floorNames_.emplace(id, std::move(name));
    }
    if (const auto floors = lot.grids.find(content::kFloorGridInstance); floors != lot.grids.end()) {
        const int ground = content::groundGridLevel(lot);
        // A copy of its own: the loaded lot is freed once the routing world is built.
        world_.setFloorPattern([grid = std::make_shared<const array3d::Array3D>(floors->second), ground](int level, int x, int y, int quarter) -> std::optional<std::uint16_t> {
            constexpr int kQuarters = 4;
            const auto index = static_cast<std::int64_t>(level) + ground;
            if (quarter < 0 || quarter >= kQuarters || index < 0 || index > std::numeric_limits<std::int32_t>::max() ||
                !grid->contains(static_cast<std::int32_t>(index), x, y)) {
                return std::nullopt;
            }
            return static_cast<std::uint16_t>(grid->i16(static_cast<std::int32_t>(index), x, y, static_cast<std::size_t>(quarter)));
        });
    }
    if (auto locked = lockedTiles(lot)) {
        world_.setLockedTile(std::move(locked));
    }
    world_.setPlatformRegion(platformRegions(lot));
    std::vector<RoundedPoolCorner> corners;
    for (const auto& c : lot.curvedPools) {
        corners.push_back({c.x, c.y, c.direction});
    }
    world_.setRoundedPoolCorners(std::move(corners));
    if (const auto heights = lot.grids.find(content::kFloorHeightGridInstance);
        heights != lot.grids.end() && heights->second.elementSize == sizeof(float) && lot.worldBounds) {
        const int ground = content::groundGridLevel(lot);
        const auto& b = *lot.worldBounds;
        world_.setTerrainHeight([grid = std::make_shared<const array3d::Array3D>(heights->second), ground, b](int x, int y) -> std::optional<float> {
            // The game clamps the corner to the lot's corners, from its first tile to one past its last.
            x = std::clamp(x, b.minX, b.maxX + 1);
            y = std::clamp(y, b.minY, b.maxY + 1);
            if (!grid->contains(ground, x, y)) {
                return std::nullopt;
            }
            return grid->f32(ground, x, y, 0);
        });
    } else {
        world_.setTerrainHeight({});
    }
    world_.setWaterHeight({});
    if (const auto water = lot.flatGrids.find(content::kWaterHeightGridInstance); water != lot.flatGrids.end() && lot.worldBounds) {
        const auto& b = *lot.worldBounds;
        world_.setWaterHeight([grid = std::make_shared<const terrain::Array2D>(water->second), b](int x, int y) {
            return grid->f32(std::clamp(x, b.minX, b.maxX + 1), std::clamp(y, b.minY, b.maxY + 1));
        });
    }
    placementGround_.emplace(lot);
    world_.setSurface([this](int level, int x, int y, int quarter) { return !placementGround_ || placementGround_->surfaceAt(level, x, y, quarter); });
    // Nothing hangs on a wall whose style the catalog doesn't have.
    placementWalls_.emplace(lot, [this](std::uint32_t style) {
        const auto found = buildScripts_.wallStyles.find(style);
        return found != buildScripts_.wallStyles.end() ? PlacementWalls::StyleRules{found->second.mayAttachObjects, found->second.blocksPlacement}
                                                       : PlacementWalls::StyleRules{false, true};
    });
    placementRoofs_.emplace(lot);
    awningPosts_ = content::awningPosts(lot);
}

// Every object in a room the rebuild changed takes its room again. One whose room is now another, or a
// door whose lead has data 0x0D bit 0x10 or 0x40, runs Room Changed (OBJf 7).
void LotSimulation::takeRooms(const content::Lot& lot) {
    constexpr std::size_t kRoomField = 0x1D;
    constexpr int kDoorType = 8;
    constexpr std::size_t kWallFlagsField = 0x0D;
    constexpr std::int16_t kDoorWallFlags = 0x50;
    RoomMap rooms = lotRooms(lot);
    const std::set<std::int32_t> changed = rooms.changedSince(world_.rooms());
    world_.setRooms(std::move(rooms));
    if (changed.empty()) {
        return;
    }
    std::vector<std::int16_t> ids;
    world_.nextAfter(0, [&](const SimObject& o) {
        ids.push_back(o.id);
        return false;
    });
    for (const std::int16_t id : ids) {
        SimObject* o = world_.find(id);
        if (o == nullptr || o->data[kRoomField] == -1 || o->x < 0 || o->y < 0) {
            continue;
        }
        const std::int32_t room = world_.rooms().roomAtPosition(o->level - 1, static_cast<float>(o->x) / 65536.0f,
                                                                static_cast<float>(o->y) / 65536.0f);
        if (!changed.contains(room)) {
            continue;
        }
        world_.updateRoom(*o);
        const ObjectType* type = code_.objectType(o->definition.guid());
        if (type == nullptr) {
            continue;
        }
        const SimObject* lead = o->data[kLeadTileField] > 0 ? world_.find(o->data[kLeadTileField]) : nullptr;
        const SimObject& flagsOf = lead != nullptr ? *lead : *o;
        const bool flaggedDoor = type->definition.field(objd::field::kType) == kDoorType && (flagsOf.data[kWallFlagsField] & kDoorWallFlags) != 0;
        if (flaggedDoor || o->data[kRoomField] != o->checkedRoom) {
            checkRoom(id);
        }
    }
    checkRooms();
}

// Objects get rooms in the middle of a move, and the game checks them as the move ends.
void LotSimulation::checkRooms() {
    constexpr std::size_t kRoomField = 0x1D;
    // A Room Changed function that keeps moving objects would never end.
    constexpr int kMostRounds = 16;
    for (int round = 0; round < kMostRounds; ++round) {
        const std::vector<std::int16_t> ids = world_.takeRoomsToCheck();
        if (ids.empty()) {
            return;
        }
        for (const std::int16_t id : ids) {
            const SimObject* o = world_.find(id);
            if (o != nullptr && o->data[kRoomField] != o->checkedRoom) {
                checkRoom(id);
            }
        }
    }
}

// An object with portals runs Room Changed only when the two rooms they join changed, and gets both. Any other
// object gets its own room.
void LotSimulation::checkRoom(std::int16_t id) {
    constexpr std::size_t kRoomField = 0x1D;
    constexpr std::uint16_t kRoomChanged = 7;  // OBJf entry
    SimObject* o = world_.find(id);
    if (o == nullptr) {
        return;
    }
    o->checkedRoom = o->data[kRoomField];
    const ObjectType* type = code_.objectType(o->definition.guid());
    const auto* functions = type != nullptr ? code_.objectFunctions(*type) : nullptr;
    if (functions == nullptr || kRoomChanged >= functions->size() || (*functions)[kRoomChanged].action == 0 ||
        !vm_.hasTree(type->group, (*functions)[kRoomChanged].action)) {
        return;
    }
    bool hasPortals = false;
    const auto portalRooms = portalRoomsChanged(world_, code_, *o, &hasPortals);
    if (hasPortals && !portalRooms) {
        return;
    }
    const std::int16_t first = portalRooms ? (*portalRooms)[0] : o->checkedRoom;
    const std::int16_t second = portalRooms ? (*portalRooms)[1] : std::int16_t{-1};
    runOwnFunction(id, kRoomChanged, {first, second, 0, 0}, true);
}

void LotSimulation::lotChanged(const content::Lot& lot) {
    const WallTiles wallsBefore = world_.snapWalls();
    takeLotShape(lot);
    takeRooms(lot);
    // What stands beside a wall that was built or removed reads its walls again.
    std::vector<std::int16_t> besideWalls;
    world_.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& o) {
        if (o.tile && !o.isPerson() && wallsBefore.at(o.tile->level - 1, o.tile->x, o.tile->y) != world_.snapWalls().at(o.tile->level - 1, o.tile->x, o.tile->y)) {
            besideWalls.push_back(o.id);
        }
        return false;
    });
    for (const std::int16_t id : besideWalls) {
        updateWallAdjacency(world_, code_, id, functionRunner());
    }
    if (!routeWorld_) {
        // Not built yet: it is built from this lot when first asked for.
        lot_ = std::make_shared<const content::Lot>(lot);
        return;
    }
    if (routeSources_) {
        // Objects bought since the lot loaded keep the models the old route world was given.
        RouteWorld built(lot, routeSources_->fenceBlocks, routeSources_->postFootprint, floorCosts(),
                         {&world_.rooms(), &world_.weatherRegions()}, groundCost(), floorStandIns(world_));
        built.addObjects(world_, code_, routeWorld_->objectModels(), routeSources_->models);
        routeWorld_ = std::move(built);
        world_.takeFootprintChanges();
        routeLinks_.clear();
        doorWays_.clear();
        stairs_.reset();
    }
}

void LotSimulation::setRouteSources(RouteSources sources) {
    routeSources_ = std::move(sources);
    world_.setModelBones([this](std::int16_t id, const std::string& bone) -> std::optional<ModelBone> {
        const SimObject* object = world_.find(id);
        const std::string name = object != nullptr ? modelOf(*object) : std::string();
        const RouteModel* model = !name.empty() && routeSources_->models ? routeSources_->models(name) : nullptr;
        if (model == nullptr) {
            return std::nullopt;
        }
        // As the object was posed when the lot was saved (a dining chair pushed in keeps its seat slid).
        const auto saved = isSaved(*object) ? savedJoints_.find(static_cast<std::uint32_t>(id)) : savedJoints_.end();
        return posedModelBone(*model, bone, saved != savedJoints_.end() ? std::span<const cobject::SavedJoint>(saved->second)
                                                                             : std::span<const cobject::SavedJoint>());
    });
    world_.setSlotRouter([this](const SimObject& sim, const SimObject& owner, const slot::Entry& slot,
                                const std::vector<std::optional<ModelBone>>& joints) { return routeToSlot(sim, owner, slot, joints); });
    world_.setPlacementSpots([this](const SimObject& placed, const SimObject& owner, const slot::Entry& slot,
                                    std::span<const std::optional<ModelBone>> joints) {
        return placementSpots(placed, owner, slot, joints);
    });
    world_.setFloorHeights([this](float x, float y, std::int32_t level) { return floorHeight(level, y, x); });
    world_.setObjectFits([this](const SimObject& placed, float x, float y, std::int32_t level, std::int16_t direction) {
        return objectFits(placed, x, y, level, direction);
    });
    world_.setClearSpot([this](const SimObject& sim, float x, float y, std::int32_t level) { return clearSpot(sim, x, y, level); });
    world_.setObjectInTheWay([this](const SimObject& placed, float x, float y, std::int32_t level, std::int16_t direction, float border) {
        if (placed.isPerson()) {
            return placeTest(placed, x, y, level, intersectionsFor(placed), border).has_value();
        }
        const ObjectType* type = code_.objectType(placed.definition.guid());
        return type != nullptr && objectInTheWay(placed, *type, x, y, level, direction, border);
    });
    world_.setStepBlocker([this](const SimObject& sim, float x, float y, std::int32_t level) { return stepBlocker(sim, x, y, level); });
    world_.setSnapBlocker([this](const SimObject& sim, float x, float y, std::int32_t level, std::int16_t direction) {
        return snapBlocker(sim, x, y, level, direction);
    });
    world_.setIdleSpotTaken([this](const SimObject& sim) {
        constexpr std::size_t kDirectionField = 1;
        return snapBlocker(sim, sim.x / 65536.0f, sim.y / 65536.0f, sim.level, sim.data[kDirectionField], GoalFit::Clearance).code != 0;
    });
}

const content::BuildingPrices* LotSimulation::prices() const {
    const auto& read = buildingPrices_.get();
    return read ? &*read : nullptr;
}

const std::map<std::string, float>& LotSimulation::floorCosts() const {
    const auto* catalog = prices();
    return catalog != nullptr ? catalog->floorRoutingCosts : buildScripts_.floorRoutingCosts;
}

float LotSimulation::groundCost() {
    constexpr float kMissing = 2;  // the game's own value when the tuning lacks one
    constexpr float kMost = 1.0e6f;
    const float cost = fcns::finiteOr(code_.tunings(), "routing terrain tile penalty cost", kMissing);
    return cost >= 0 && cost <= kMost ? cost : kMissing;  // a path search needs a cost that isn't negative
}

bool LotSimulation::snowLies() const {
    constexpr std::int32_t kSnow = 1;
    const auto& now = world_.weather().values;
    return now[weather::Weather::kAccumulationType] == kSnow && now[weather::Weather::kAccumulationLevel] != 0;
}

bool LotSimulation::openSnowAt(int level, float x, float y) const {
    return snowLies() && world_.outside().open(level, y, x).value_or(false);
}

void LotSimulation::routeThroughSnow() {
    if (routeWorld_->setSnow(snowLies(), world_.outside())) {
        markLinksStale(0);
    }
}

std::string LotSimulation::footstepSurface(const SimObject& sim) {
    const auto* catalog = prices();
    const auto& surfaces = catalog != nullptr ? catalog->floorSurfaces : buildScripts_.floorSurfaces;
    return sim::footstepSurface(world_, code_, sim, [&](std::uint16_t pattern) {
        const auto name = floorNames_.find(pattern);
        SteppedFloor floor{name != floorNames_.end() ? name->second : std::string(), {}};
        if (const auto surface = surfaces.find(floor.name); surface != surfaces.end()) {
            floor.surface = surface->second;
        }
        return floor;
    }, [&](int x, int y) {
        return paintsUnderfoot_.sound(x, y, catalog != nullptr ? catalog->groundSounds : buildScripts_.groundSounds);
    });
}

std::optional<std::string> LotSimulation::footstepShoe(const SimObject& sim, std::uint32_t shoe) const {
    return sim::footstepShoe(world_, sim, shoe);
}

const RouteWorld* LotSimulation::routeWorld() {
    if (!routeSources_) {
        return nullptr;
    }
    if (!routeWorld_) {
        if (!lot_) {
            return nullptr;
        }
        RouteWorld built(*lot_, routeSources_->fenceBlocks, routeSources_->postFootprint, floorCosts(),
                         {&world_.rooms(), &world_.weatherRegions()}, groundCost(), floorStandIns(world_));
        built.addObjects(world_, code_, objectModels_, routeSources_->models);
        routeWorld_ = std::move(built);
        world_.takeFootprintChanges();  // already as they are now
        lot_.reset();
        routeLinks_.clear();
        doorWays_.clear();
        stairs_.reset();
    } else if (auto changed = world_.takeFootprintChanges(); !changed.empty()) {
        // An object made since the lot loaded routes by its own model too.
        for (const std::int16_t id : changed) {
            const SimObject* object = world_.find(id);
            if (object != nullptr && !routeWorld_->knowsModel(static_cast<std::uint32_t>(id))) {
                if (std::string name = modelOf(*object); !name.empty()) {
                    routeWorld_->setModel(static_cast<std::uint32_t>(id), std::move(name));
                }
            }
        }
        for (const int level : routeWorld_->updateObjects(world_, code_, routeSources_->models, changed)) {
            markLinksStale(level);
        }
        // The ways through a door, a stair or a portal are found again once any of its parts changed.
        for (const std::int16_t id : changed) {
            const SimObject* object = world_.find(id);
            if (stairs_ && ((object != nullptr && isStairOrPortal(code_, *object)) || std::ranges::any_of(*stairs_, [&](const StairPortal& p) {
                                return p.from.part == id || p.to.part == id;
                            }))) {
                stairs_.reset();
            }
            doorWays_.erase(object != nullptr && object->data[0x13] > 0 ? object->data[0x13] : id);
        }
    }
    routeThroughSnow();
    return routeWorld_->levels() > 0 ? &*routeWorld_ : nullptr;
}

// The game plans these as it does a Sim's goals, the placed object in the Sim's place and without
// the wall tests. Its object is not in its own way, and objects whose "allow intersection" function
// lets the placed object through don't block it, as they let a walking Sim through (see
// intersectionsFor). The Therapist stands on the session marker this way, which lets the
// patient and the Therapist in.
std::vector<std::pair<float, float>> LotSimulation::placementSpots(const SimObject& placed, const SimObject& owner, const slot::Entry& slot,
                                                                   std::span<const std::optional<ModelBone>> joints) {
    std::vector<std::pair<float, float>> spots;
    const RouteWorld* routes = routeWorld();
    const RouteGrid* grid = routes != nullptr ? routes->level(owner.level - 1) : nullptr;
    if (grid == nullptr) {
        return spots;
    }
    const SimObject* lead = placed.data[0x13] != 0 ? world_.find(placed.data[0x13]) : nullptr;
    const auto placedLead = static_cast<std::uint32_t>(lead != nullptr ? lead->id : placed.id);
    SlotGoalWorld goalWorld;
    goalWorld.walls = &world_.walls();
    goalWorld.placing = true;
    goalWorld.slotFlags = slot.routingFlags;
    goalWorld.otherRoom = otherRoomThan(owner);
    goalWorld.simRadius = routingRadius(placed);
    goalWorld.openSnow = [this](int level, float x, float y) { return openSnowAt(level, x, y); };
    goalWorld.floorCost = [grid](int, float x, float y) { return floorCostAt(*grid, x, y); };
    const RouteIntersects intersects = intersectionsFor(placed);
    const bool passesObjects = placed.isPerson() && meetsNothing(placed);
    goalWorld.canStand = [grid, placedLead, &intersects, passesObjects](int, float x, float y, std::int16_t, GoalFit fit) {
        return canStandAt(*grid, x, y, placedLead, intersects, fit, passesObjects);
    };
    RouteRandom random(++routePlans_ * 2654435761u);
    std::vector<RouteGoal> goals = isBoneSlot(slot)    ? boneSlotGoals(owner, slot, joints, placed, goalWorld, random)
                                   : isPointSlot(slot) ? pointSlotGoal(owner, slot, goalWorld)
                                                       : sweptSlotGoals(owner, slot, placed, goalWorld, random);
    gameSort(goals.begin(), goals.end(), [](const RouteGoal& a, const RouteGoal& b) { return a.score > b.score; });
    for (const RouteGoal& g : goals) {
        spots.emplace_back(g.x, g.y);
    }
    return spots;
}

// The game's placement test, of the whole object for a part of a multi-tile object. The spot must be
// on a routed level of the lot.
// The rules are in oneTileErrors. Data 0x1E 1 needs outdoors, 2 indoors, and allowed heights data 4 must
// have bit 0, the floor.
bool LotSimulation::objectFits(const SimObject& placed, float x, float y, std::int32_t level, std::int16_t direction) {
    return groupFits(placed, x, y, level, direction);
}

std::optional<std::array<float, 2>> LotSimulation::fencePostSpot(const SimObject& placed, float x, float y, std::int32_t level) const {
    // A 16.16 position holds no corner past this, and NaN fails the test too.
    constexpr float kFarthest = 32767.0f;
    if (!standsOnFencePost(placed) || !placementWalls_ || !(std::abs(x) < kFarthest) || !(std::abs(y) < kFarthest)) {
        return std::nullopt;
    }
    const float cx = std::floor(x + 0.5f), cy = std::floor(y + 0.5f);
    // The walls' grid runs on the game's axes, swapped from a position's.
    const auto gx = static_cast<std::int32_t>(cy), gy = static_cast<std::int32_t>(cx);
    const auto fence = placementWalls_->post(gx, gy, level - 1);
    const auto kind = fence && fenceKinds_ ? fenceKinds_(*fence) : std::nullopt;
    if (!kind || kind->greenhouse || !(kind->height > 0) || (hiddenPosts_ && hiddenPosts_(level - 1, gx, gy)) ||
        placementWalls_->lightWallAt(gx, gy, level - 1)) {
        return std::nullopt;
    }
    if (objectOnPost(gy, gx, level, [&](const SimObject& o) { return o.id == placed.id; }) != nullptr) {
        return std::nullopt;
    }
    return std::array<float, 2>{cx, cy};
}

float LotSimulation::fencePostLift(const SimObject& object) const {
    constexpr std::uint16_t kFixedTile = 0x10000 - 1;
    if (!standsOnFencePost(object) || !placementWalls_ || object.x == kOffLot || object.y == kOffLot ||
        (object.x & kFixedTile) != 0 || (object.y & kFixedTile) != 0) {
        return 0;
    }
    // On the game's axes, swapped from a position's.
    const auto fence = placementWalls_->post(object.y >> 16, object.x >> 16, object.level - 1);
    const auto kind = fence && fenceKinds_ ? fenceKinds_(*fence) : std::nullopt;
    return kind && kind->height > 0 ? kind->height : 0;
}

bool LotSimulation::isSaved(const SimObject& object) const {
    const auto guid = savedGuids_.find(static_cast<std::uint32_t>(object.id));
    return guid != savedGuids_.end() && guid->second == object.definition.guid();
}

std::string LotSimulation::modelOf(const SimObject& object) {
    constexpr std::uint16_t kModelNames = 0x85;
    if (isSaved(object) && object.model.empty()) {
        const auto name = objectModels_.find(static_cast<std::uint32_t>(object.id));
        return name != objectModels_.end() ? name->second : std::string();
    }
    return createdModelName(object, [&](std::size_t row) { return code_.dataName(object.group, kModelNames, row); });
}

// The middle of a wall running through `placed`'s footprint at (x, y) facing `direction`, on the
// game's axes (see PlacementWalls), unless data 0x2A has bit 0x400 or 0x2000. Objects with OBJD 0x4E
// set, and doors with data 0x0D bits 0x50, are tested by their footprint's bounding box.
std::optional<std::array<float, 2>> LotSimulation::wallInTheWay(const SimObject& placed, const ObjectType& type, float x, float y,
                                                                std::int32_t level, std::int16_t direction, bool fencesAllowed) {
    constexpr std::size_t kPlacementFlagsField = 0x2A, kWallFlagsField = 0x0D;
    constexpr std::uint16_t kThroughWalls = 0x400, kOnFenceTop = 0x2000, kDoorWallFlags = 0x50;
    constexpr int kDoorType = 8;
    const auto placement = static_cast<std::uint16_t>(placed.data[kPlacementFlagsField]);
    if (!placementWalls_ || (placement & (kThroughWalls | kOnFenceTop)) != 0) {
        return std::nullopt;
    }
    const std::string name = modelOf(placed);
    const RouteModel* model = !name.empty() && routeSources_ && routeSources_->models ? routeSources_->models(name) : nullptr;
    const std::vector<RouteRect> rects = objectPlacementFootprintAt(placed, placed, type, model, x, y, direction);
    // The game's axes run the other way round.
    const auto game = [](const RouteRect& r) { return GameRect{r.y0, r.x0, r.y1, r.x1}; };
    constexpr std::size_t kTestByBoxField = 0x4E;  // OBJD
    const bool byBox = type.definition.field(kTestByBoxField) != 0 ||
                       (type.definition.field(objd::field::kType) == kDoorType && (placed.data[kWallFlagsField] & kDoorWallFlags) != 0);
    if (byBox) {
        bool any = false;
        RouteRect box{};
        for (const RouteRect& r : rects) {
            if (!(r.x0 < r.x1 && r.y0 < r.y1)) {
                continue;
            }
            box = any ? RouteRect{std::min(box.x0, r.x0), std::min(box.y0, r.y0), std::max(box.x1, r.x1), std::max(box.y1, r.y1)} : r;
            any = true;
        }
        return any ? placementWalls_->crossing(game(box), level - 1, fencesAllowed) : std::nullopt;
    }
    for (const RouteRect& r : rects) {
        if (auto wall = placementWalls_->crossing(game(r), level - 1, fencesAllowed)) {
            return wall;
        }
    }
    return std::nullopt;
}

const SimObject& LotSimulation::modelLead(const SimObject& object) const {
    constexpr std::size_t kLeadField = 0x13;
    const bool part = object.definition.field(objd::field::kMultiTileMasterId) != 0 && object.data[kLeadField] > 0;
    const SimObject* lead = part ? world_.find(object.data[kLeadField]) : nullptr;
    return lead != nullptr ? *lead : object;
}

std::vector<RouteRect> LotSimulation::standingFootprint(const SimObject& o) {
    const ObjectType* type = code_.objectType(o.definition.guid());
    if (type == nullptr) {
        return {};
    }
    const SimObject& lead = modelLead(o);
    const std::string name = modelOf(lead);
    const RouteModel* model = !name.empty() && routeSources_ && routeSources_->models ? routeSources_->models(name) : nullptr;
    return objectPlacementFootprintAt(o, lead, *type, model, static_cast<float>(o.x) / 65536.0f, static_cast<float>(o.y) / 65536.0f, o.data[1]);
}

std::vector<RouteRect> LotSimulation::spanningFootprint(const SimObject& o) {
    const ObjectType* type = code_.objectType(o.definition.guid());
    if (type == nullptr) {
        return {};
    }
    const std::string name = modelOf(o);
    const RouteModel* model = !name.empty() && routeSources_ && routeSources_->models ? routeSources_->models(name) : nullptr;
    return spanningFootprintAt(o, *type, model, static_cast<float>(o.x) / 65536.0f, static_cast<float>(o.y) / 65536.0f, o.data[1]);
}

// Whether something stands in the way of `placed` at (x, y) facing `direction` in the placement test.
// An object on the same tile is tested first (see sameTileRefusal). Then objects on nearby tiles count
// when their footprints overlap and Sims within 0.3 tiles. A door that keeps room to open (data 0x0D
// bits 0x50) counts by that room instead of its footprint. Left out: objects in a slot or a hand, pairs
// either one's "allow intersection" (OBJf entry 5) lets through, pairs whose data 0x2A bit 0x1000 differs,
// parts of one multi-tile object, objects when either has data 8 bit 0x02 or 0x04 (except windows
// with OBJD 0x4B 0x93), and Sims when the placed object has data 8 bit 0x04 or 0x10.
// Flying Sims (person data 0x44 bit 0x20) with data 8 bit 0x01 or data 0x28 bit 0x1000 are left out too. A
// placed door that keeps room, or a placed object with data 0x28 bit 0x4000, is tested against the Sim's own
// small square instead.
std::optional<std::int16_t> LotSimulation::objectInTheWay(const SimObject& placed, const ObjectType& type, float x, float y, std::int32_t level,
                                                          std::int16_t direction, float border) {
    constexpr std::size_t kContainerField = 2, kFlagsField = 8, kFlags2Field = 0x28, kPlacementFlagsField = 0x2A, kLeadField = 0x13;
    constexpr std::int16_t kSimGroupFlag = 0x1000, kIgnoresSims = 0x14, kIgnoresObjects = 0x06, kMarked = 0x01, kFlies = 0x20;
    constexpr std::size_t kSimFlagsPersonData = 0x44;
    constexpr std::uint16_t kSimsByFootprint = 0x4000;
    constexpr float kSimClearance = 0.3f;
    constexpr int kWindowType = 9;
    const auto model = [&](const SimObject& o) -> const RouteModel* {
        const std::string name = modelOf(o);
        return !name.empty() && routeSources_ && routeSources_->models ? routeSources_->models(name) : nullptr;
    };
    // A part of a multi-tile object never meets its own parts.
    const auto isPart = [](const SimObject& o) { return o.definition.field(objd::field::kMultiTileMasterId) != 0 && o.data[kLeadField] > 0; };
    const SimObject& placedLead = modelLead(placed);
    std::vector<RouteRect> mine = objectPlacementFootprintAt(placed, placedLead, type, model(placedLead), x, y, direction);
    // The tiles round the spot's tile, or round every footprint rectangle for objects with OBJD 0x4E set.
    constexpr std::size_t kTestByBoxField = 0x4E;  // OBJD
    float x0 = std::floor(x), y0 = std::floor(y), x1 = x0, y1 = y0;
    if (type.definition.field(kTestByBoxField) != 0) {
        for (const RouteRect& r : mine) {
            x0 = std::min(x0, std::floor(r.x0));
            y0 = std::min(y0, std::floor(r.y0));
            x1 = std::max(x1, std::floor(r.x1));
            y1 = std::max(y1, std::floor(r.y1));
        }
    }
    const std::optional<std::vector<RouteRect>> kept = keptRoomAt(placed, type.definition.field(objd::field::kType), x, y, direction);
    if (kept) {
        mine = *kept;
    }
    for (RouteRect& r : mine) {
        r = {r.x0 - border, r.y0 - border, r.x1 + border, r.y1 + border};
    }
    const auto near = [&](const SimObject& o) {
        return o.tile && o.tile->level == level && o.tile->x >= x0 - 1 && o.tile->x <= x1 + 1 && o.tile->y >= y0 - 1 &&
               o.tile->y <= y1 + 1;
    };
    const auto passes = [&](const SimObject& o) {
        return ((placed.data[kPlacementFlagsField] ^ o.data[kPlacementFlagsField]) & kSimGroupFlag) != 0 ||
               intersectionsFor(placed)(static_cast<std::uint32_t>(o.id)).has_value() ||
               intersectionsFor(o)(static_cast<std::uint32_t>(placed.id)).has_value();
    };
    constexpr std::int16_t kObjectInTheWay = 0xC;
    std::optional<std::int16_t> code;
    world_.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& o) {
        if (o.removed || o.id == placed.id || o.x == kOffLot || o.data[kContainerField] > 0 || !near(o)) {
            return false;
        }
        if (isPart(placed) && isPart(o) && o.data[kLeadField] == placed.data[kLeadField]) {
            return false;
        }
        if (o.tile && o.tile->level == level && o.tile->x == static_cast<std::int32_t>(std::floor(x)) &&
            o.tile->y == static_cast<std::int32_t>(std::floor(y))) {
            if (const auto same = sameTileRefusal(placed, o, x, y, direction)) {
                code = same;
                return true;
            }
        }
        if (mine.empty()) {
            return false;
        }
        if (o.isPerson()) {
            const bool marked = (o.data[kFlagsField] & kMarked) != 0 || (o.data[kFlags2Field] & kSimGroupFlag) != 0;
            if ((placed.data[kFlagsField] & kIgnoresSims) || (marked && (o.personData[kSimFlagsPersonData] & kFlies)) || passes(o)) {
                return false;
            }
            if (kept || (static_cast<std::uint16_t>(placed.data[kFlags2Field]) & kSimsByFootprint)) {
                return std::ranges::any_of(clickFootprint(o), [&](const RouteRect& t) {
                    return std::ranges::any_of(mine, [&](const RouteRect& m) { return m.overlaps(t); });
                }) && (code = kObjectInTheWay);
            }
            const float px = static_cast<float>(o.x) / 65536.0f, py = static_cast<float>(o.y) / 65536.0f;
            return std::ranges::any_of(mine, [&](const RouteRect& r) {
                if (px < r.x0 - kSimClearance || px > r.x1 + kSimClearance || py < r.y0 - kSimClearance || py > r.y1 + kSimClearance) {
                    return false;
                }
                if ((px >= r.x0 && px <= r.x1) || (py >= r.y0 && py <= r.y1)) {
                    return true;
                }
                const float dx = px < r.x0 ? r.x0 - px : px - r.x1, dy = py < r.y0 ? r.y0 - py : py - r.y1;
                return dx * dx + dy * dy < kSimClearance * kSimClearance;
            }) && (code = kObjectInTheWay);
        }
        const ObjectType* other = code_.objectType(o.definition.guid());
        if (other == nullptr) {
            return false;
        }
        constexpr std::size_t kWindowKindField = 0x4B;  // OBJD
        constexpr int kTestedWindowKind = 0x93;
        const int otherType = other->definition.field(objd::field::kType);
        const bool testedWindow = otherType == kWindowType && other->definition.field(kWindowKindField) == kTestedWindowKind;
        if ((((placed.data[kFlagsField] | o.data[kFlagsField]) & kIgnoresObjects) != 0 && !testedWindow) || passes(o)) {
            return false;
        }
        const float ox = static_cast<float>(o.x) / 65536.0f, oy = static_cast<float>(o.y) / 65536.0f;
        // Of two doors only the placed one counts by its room.
        std::optional<std::vector<RouteRect>> theirRoom = kept ? std::nullopt : keptRoomAt(o, otherType, ox, oy, o.data[1]);
        const std::vector<RouteRect> theirs =
            theirRoom ? std::move(*theirRoom) : objectPlacementFootprintAt(o, modelLead(o), *other, model(modelLead(o)), ox, oy, o.data[1]);
        return std::ranges::any_of(theirs, [&](const RouteRect& t) {
            return std::ranges::any_of(mine, [&](const RouteRect& m) { return m.overlaps(t); });
        }) && (code = kObjectInTheWay);
    });
    return code;
}

// The test for another object on the spot's tile, which comes before the objects' footprints: code
// 0xC when both objects' data 0x3F have bit 0x01 or 0x08, or either has bit 0x04 and the other is a
// copy of the same object at the spot. Objects needing a wall along the same tile edge (data 0x0D) refuse
// too, unless either has data 0x52 bit 0x01 or they differ in its bit 0x04: two doors or windows with
// code 0x17, others with code 0xC when both data 0x3F have bit 0x02. The last rule is left out for an
// object the hand holds with Ctrl+Alt down.
std::optional<std::int16_t> LotSimulation::sameTileRefusal(const SimObject& placed, const SimObject& other, float x, float y,
                                                           std::int16_t direction) {
    constexpr std::size_t kSameTileField = 0x3F, kWallFlagsField = 0x0D, kEdgeFlagsField = 0x52;
    constexpr std::int16_t kObjectInTheWay = 0xC, kUsedWall = 0x17;
    constexpr int kDoorType = 8, kWindowType = 9;
    const auto mineFlags = static_cast<std::uint16_t>(placed.data[kSameTileField]);
    const auto theirFlags = static_cast<std::uint16_t>(other.data[kSameTileField]);
    if ((mineFlags & theirFlags & 0x09) != 0) {
        return kObjectInTheWay;
    }
    if (((mineFlags | theirFlags) & 0x04) != 0 && other.x == static_cast<std::int32_t>(std::lround(x * 65536.0f)) &&
        other.y == static_cast<std::int32_t>(std::lround(y * 65536.0f)) && other.definition.guid() == placed.definition.guid()) {
        return kObjectInTheWay;
    }
    // Edges on the game's axes, with facings mirrored as for the sides' rule.
    const auto edges = [](const SimObject& o, float ox, float oy, std::int16_t facing) {
        return PlacementWalls::neededEdges(static_cast<std::uint16_t>(o.data[kWallFlagsField]), static_cast<std::int32_t>(std::floor(oy)),
                                           static_cast<std::int32_t>(std::floor(ox)), static_cast<std::int16_t>((2 - facing) & 7));
    };
    const auto mine = edges(placed, x, y, direction);
    const auto theirs = edges(other, static_cast<float>(other.x) / 65536.0f, static_cast<float>(other.y) / 65536.0f, other.data[1]);
    const bool shared = std::ranges::any_of(mine, [&](const auto& a) {
        return std::ranges::any_of(theirs, [&](const auto& b) {
            return a == b || (a[0] == b[2] && a[1] == b[3] && a[2] == b[0] && a[3] == b[1]);
        });
    });
    const auto mineEdge = static_cast<std::uint16_t>(placed.data[kEdgeFlagsField]), theirEdge = static_cast<std::uint16_t>(other.data[kEdgeFlagsField]);
    if (!shared || (mineEdge & 0x01) != 0 || (theirEdge & 0x01) != 0 || ((mineEdge ^ theirEdge) & 0x04) != 0) {
        return std::nullopt;
    }
    const auto doorOrWindow = [&](const SimObject& o) {
        const ObjectType* t = code_.objectType(o.definition.guid());
        const int kind = t != nullptr ? t->definition.field(objd::field::kType) : 0;
        return kind == kDoorType || kind == kWindowType;
    };
    if (doorOrWindow(placed) && doorOrWindow(other)) {
        return kUsedWall;
    }
    if (!placed.sharesWall && (mineFlags & theirFlags & 0x02) != 0) {
        return kObjectInTheWay;
    }
    return std::nullopt;
}

// What blocks a walking Sim's step to (x, y) on `level`, as the game places a walking Sim each tick.
// The step is tested. When it fails, the same test runs where the Sim stands now, and when that
// fails too the step is taken anyway, so a Sim already in a bad spot can always walk out of it.
// Only a step that fails from a spot that passes is blocked, by the first Sim or object found
// (see placeTest). 0 when the step is taken.
std::int16_t LotSimulation::stepBlocker(const SimObject& sim, float x, float y, std::int32_t level) {
    std::optional<RouteIntersects> made;  // made only when a Sim or a dynamic item is met
    const RouteIntersects intersects = [&](std::uint32_t owner) {
        if (!made) {
            made = intersectionsFor(sim);
        }
        return (*made)(owner);
    };
    const auto test = [&](float atX, float atY) { return placeTest(sim, atX, atY, level, intersects); };
    return blockedStep(test, x, y, sim.x / 65536.0f, sim.y / 65536.0f);
}

// The first thing in the way of a walking Sim at (x, y): another Sim within 0.283 tiles, then an object whose
// footprint overlaps its square. Sims held in a slot or a hand don't count. The game also tests the floor and
// walls, which our paths already avoid.
std::optional<std::int16_t> LotSimulation::placeTest(const SimObject& sim, float x, float y, std::int32_t level,
                                                     const RouteIntersects& intersects, float border) {
    constexpr float kSimRadius = 0.283f;
    constexpr std::size_t kContainerField = 2;
    constexpr std::int16_t kSimGroupFlag = 0x1000;
    if (meetsNothing(sim)) {
        return std::nullopt;
    }
    const SimObject* other = world_.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& o) {
        if (!o.isPerson() || o.removed || o.id == sim.id || o.level != level || o.x == kOffLot || o.data[kContainerField] > 0) {
            return false;
        }
        if (std::hypot(o.x / 65536.0f - x, o.y / 65536.0f - y) >= kSimRadius) {
            return false;
        }
        if (passesOthers(o) || ((o.data[0x2A] ^ sim.data[0x2A]) & kSimGroupFlag)) {
            return false;
        }
        return !intersects(static_cast<std::uint32_t>(o.id)) && !intersectionsFor(o)(static_cast<std::uint32_t>(sim.id));
    });
    if (other != nullptr) {
        return other->id;
    }
    const RouteWorld* routes = routeWorld();
    const RouteGrid* grid = routes != nullptr ? routes->level(level - 1) : nullptr;
    if (grid == nullptr) {
        return std::nullopt;
    }
    const auto object = objectInTheWayOfSim(*grid, x, y, static_cast<std::uint32_t>(sim.id), intersects, GoalFit::Square, {{}, 0, border});
    if (!object || *object == 0 || *object > static_cast<std::uint32_t>(std::numeric_limits<std::int16_t>::max())) {
        return std::nullopt;
    }
    return static_cast<std::int16_t>(*object);
}

// The lowest code counts, so a tile code below 0xC goes before a Sim or an object in the way.
World::SnapRefused LotSimulation::snapBlocker(const SimObject& sim, float x, float y, std::int32_t level, std::int16_t direction, GoalFit fit) {
    constexpr std::int16_t kInTheWay = 0xC;
    const std::int16_t code = snapTileCode(sim, x, y, level, direction).value_or(0);
    if (code != 0 && !listsPlaces(code) && code < kInTheWay) {
        return {code, 0};
    }
    if (const std::int16_t blocker = snapObstacle(sim, x, y, level, direction, fit); blocker != 0) {
        return {kInTheWay, blocker};
    }
    return {code, 0};
}

// Another Sim counts within 0.283 tiles. Person data 0x49 grows the Sim's 0.2-tile square at an even
// facing, 1/16 tile per nibble. With `fit` Clearance an object counts within 0.3 tiles, also of the point
// behind a grown pet. Sims are tested first, as no file decides the order.
std::int16_t LotSimulation::snapObstacle(const SimObject& sim, float x, float y, std::int32_t level, std::int16_t direction, GoalFit fit) {
    constexpr float kSimRadius = 0.283f;
    constexpr std::size_t kContainerField = 2, kFlagsField = 8, kFlags2Field = 0x28, kPlacementFlagsField = 0x2A;
    constexpr std::size_t kSimFlagsPersonData = 0x44;
    constexpr std::int16_t kSkipsMarked = 0x20;
    constexpr std::int16_t kSimGroupFlag = 0x1000;
    constexpr std::int16_t kMarkedFlag = 0x01, kMarkedFlag2 = 0x1000, kExactFootprintFlag2 = 0x4000;
    const std::int16_t flags = sim.personData[kSimFlagsPersonData];
    if (meetsNothing(sim)) {
        return 0;
    }
    const RouteIntersects mine = intersectionsFor(sim);
    const SimObject* other = world_.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& o) {
        if (!o.isPerson() || o.removed || o.id == sim.id || o.level != level || o.x == kOffLot || o.data[kContainerField] > 0) {
            return false;
        }
        if (std::hypot(o.x / 65536.0f - x, o.y / 65536.0f - y) >= kSimRadius) {
            return false;
        }
        if (passesOthers(o) || ((o.data[kPlacementFlagsField] ^ sim.data[kPlacementFlagsField]) & kSimGroupFlag)) {
            return false;
        }
        return !mine(static_cast<std::uint32_t>(o.id)) && !intersectionsFor(o)(static_cast<std::uint32_t>(sim.id));
    });
    if (other != nullptr) {
        return other->id;
    }
    const RouteWorld* routes = routeWorld();
    const RouteGrid* grid = routes != nullptr ? routes->level(level - 1) : nullptr;
    if (grid == nullptr) {
        return 0;
    }
    const SimSquare square = simSquare(sim, direction);
    const auto skip = [&](std::uint32_t owner) {
        const SimObject* o = (flags & kSkipsMarked) ? world_.find(static_cast<std::int16_t>(owner)) : nullptr;
        return o != nullptr && ((o->data[kFlagsField] & kMarkedFlag) || (o->data[kFlags2Field] & kMarkedFlag2));
    };
    auto object = objectInTheWayOfSim(*grid, x, y, static_cast<std::uint32_t>(sim.id), mine, fit, square, skip);
    const auto rear = !object && fit == GoalFit::Clearance ? grownPetRear(sim) : std::nullopt;
    if (rear) {
        // Objects tested by their exact footprint only mind the Sim's own spot.
        const auto skipExact = [&](std::uint32_t owner) {
            const SimObject* o = world_.find(static_cast<std::int16_t>(owner));
            return skip(owner) || (o != nullptr && (o->data[kFlags2Field] & kExactFootprintFlag2));
        };
        object = objectInTheWayOfSim(*grid, (*rear)[0], (*rear)[1], static_cast<std::uint32_t>(sim.id), mine, fit, square, skipExact);
    }
    if (!object || *object == 0 || *object > static_cast<std::uint32_t>(std::numeric_limits<std::int16_t>::max())) {
        return 0;
    }
    return static_cast<std::int16_t>(*object);
}

// Whether `sim` may not cross a stair, a door or another portal, as the route planner asks: the check
// tree of the Portal function (OBJf entry 15) of the first of `parts` that has the function (see
// portalLetsThrough). A door's lets residents and greeted visitors through its outside doors. The
// tree gets `params` (see doorWayParams).
bool LotSimulation::portalRefused(const SimObject& sim, std::initializer_list<std::int16_t> parts, std::span<const std::int16_t> params) {
    const SimObject* part = portalPart(world_, code_, parts);
    SimObject* me = world_.find(sim.id);
    if (part == nullptr || me == nullptr) {
        return false;
    }
    const ObjectType* type = code_.objectType(part->definition.guid());
    const std::uint16_t check = (*code_.objectFunctions(*type))[kPortalFunction].check;
    if (check == 0) {
        return false;
    }
    return !portalLetsThrough(vm_, *me, *part, type->group, check, params);
}

// Which objects with changing footprints let `sim` walk through them, as the game's route planner
// asks. Each object's "allow intersection" function (OBJf entry 5) runs at once, as that object, with
// the Sim as both its stack object and param 0 (some trees read one, some the other). True lets the
// Sim through, at a cost of 1 + the object's data 0x0A / 100. Each object is asked once per route.
RouteIntersects LotSimulation::intersectionsFor(const SimObject& sim) {
    constexpr std::size_t kAllowIntersection = 5;
    auto asked = std::make_shared<std::map<std::uint32_t, std::optional<float>>>();
    return [this, asked, simId = sim.id](std::uint32_t owner) -> std::optional<float> {
        if (const auto known = asked->find(owner); known != asked->end()) {
            return known->second;
        }
        std::optional<float> through;
        SimObject* object = world_.find(static_cast<std::int16_t>(owner));
        const ObjectType* type = object != nullptr ? code_.objectType(object->definition.guid()) : nullptr;
        const auto* functions = type != nullptr ? code_.objectFunctions(*type) : nullptr;
        if (functions != nullptr && kAllowIntersection < functions->size() && (*functions)[kAllowIntersection].action != 0) {
            const std::int16_t args[] = {simId};
            const RunResult r = vm_.runEvent(*object, type->group, (*functions)[kAllowIntersection].action, simId, args);
            if (r.outcome == Outcome::True) {
                through = 1.0f + 0.01f * static_cast<float>(object->data[0x0A]);
            }
        }
        (*asked)[owner] = through;
        return through;
    };
}

// Before each plan the other Sims get rings in the path search (see simRingItems), each round its
// square where it stands now: every Sim on the lot and not held by an object, except one walking its
// route, unless that one is my route's last blocker. My own rings go. `target` is the route's target
// object. Rings stay until the next plan of any Sim moves them.
void LotSimulation::ringSims(const SimObject& sim, std::int16_t target) {
    constexpr std::size_t kContainerField = 2;
    constexpr float kHalfSquare = 0.1f;
    if (!routeWorld_) {
        return;
    }
    const std::int16_t blocker = sim.walking ? sim.walking->block.blocker : 0;
    std::set<std::int16_t> seen;
    const auto ring = [this](std::int16_t id, const std::optional<RouteWorld::SimRings>& rings) {
        for (const int level : routeWorld_->ringSim(id, rings)) {
            markLinksStale(level);
        }
    };
    world_.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& o) {
        if (!o.isPerson()) {
            return false;
        }
        seen.insert(o.id);
        const bool walking = o.walking && alongPlan(*o.walking) && o.id != blocker;
        std::optional<RouteWorld::SimRings> rings;
        if (o.id != sim.id && !o.removed && o.x != kOffLot && o.y != kOffLot && o.data[kContainerField] == 0 && !walking) {
            const float x = static_cast<float>(o.x) / 65536.0f, y = static_cast<float>(o.y) / 65536.0f;
            const auto square = placeFootprint({{-kHalfSquare, -kHalfSquare, kHalfSquare, kHalfSquare}}, x, y, 0);
            if (!square.empty()) {
                rings = RouteWorld::SimRings{o.level - 1, square.front(), o.id == target};
            }
        }
        ring(o.id, rings);
        return false;
    });
    // Sims gone from the lot take theirs with them.
    for (const std::int16_t id : routeWorld_->ringedSims()) {
        if (!seen.contains(id)) {
            ring(id, std::nullopt);
        }
    }
}

// The object a route names as in its way: a footprint's owner, or the part at the end of the door or
// stair that refuses the Sim.
std::int16_t LotSimulation::blockerObject(const RouteBlocker& blocker, std::span<const StairPortal> stairs) const {
    if (blocker.portal >= 0 && static_cast<std::size_t>(blocker.portal) < stairs.size()) {
        const StairPortal& p = stairs[static_cast<std::size_t>(blocker.portal)];
        return blocker.from == 0 ? p.from.part : p.to.part;
    }
    const auto id = static_cast<std::int16_t>(blocker.owner);
    const auto ways = doorWays_.find(id);
    if (blocker.door && ways != doorWays_.end()) {
        for (const StairPortal& p : ways->second) {
            const RouteDoor there{p.from.x, p.from.y, p.to.x, p.to.y}, back{p.to.x, p.to.y, p.from.x, p.from.y};
            if (*blocker.door == there || *blocker.door == back) {
                return (*blocker.door == there) == (blocker.from == 0) ? p.from.part : p.to.part;
            }
        }
    }
    return id;
}

// Go To Routing Slot's route: the slot's goals (see route_goals.hpp) and the path search to the best
// one it reaches, on the owner's level.
SlotRoute LotSimulation::routeToSlot(const SimObject& sim, const SimObject& owner, const slot::Entry& slot,
                                     const std::vector<std::optional<ModelBone>>& joints) {
    constexpr std::int16_t kPathNotFound = 2, kNoValidGoals = 6, kDestinationOccupied = 7, kBlockedByObject = 15;
    constexpr int kDoorType = 8;
    constexpr std::size_t kSimFlagsPersonData = 0x44, kContainerField = 2;
    SlotRoute route;
    const std::int16_t simFlags = sim.isPerson() ? sim.personData[kSimFlagsPersonData] : std::int16_t{0};
    RoutePassing passing;
    passing.objects = (simFlags & 0x02) != 0;
    passing.walls = (simFlags & 0x04) != 0;
    passing.ignoreCosts = (simFlags & 0x10) != 0;
    passing.lowObjects = (simFlags & 0x20) != 0;
    // A door's or stair's check tree can ask for a route of its own in the middle of a search.
    if (routing_) {
        route.failure = kPathNotFound;
        return route;
    }
    const RouteWorld* routes = routeWorld();
    ringSims(sim, owner.id);
    const int level = owner.level - 1;
    const RouteGrid* grid = routes != nullptr ? routes->level(level) : nullptr;
    if (grid == nullptr) {
        route.failure = kNoValidGoals;
        return route;
    }
    // A slot on another level is routed to over stairs whatever its flag 0x8000 (spots at other heights) says.
    struct Searching {
        bool& on;
        explicit Searching(bool& flag) : on(flag) { on = true; }
        ~Searching() { on = false; }
    } const searching(routing_);
    const RouteIntersects intersects = intersectionsFor(sim);
    SlotGoalWorld goalWorld;
    goalWorld.walls = &world_.walls();
    goalWorld.throughWalls = passing.walls;
    goalWorld.simRadius = routingRadius(sim);
    goalWorld.slotFlags = slot.routingFlags;
    goalWorld.floorCost = [routes](int onLevel, float x, float y) {
        const RouteGrid* on = routes->level(onLevel);
        return on != nullptr ? floorCostAt(*on, x, y) : 1.0f;
    };
    // The game keeps only the object itself from blocking its goals. A multi-tile object's footprint
    // is filed under its lead, so a part's goals are blocked by the whole object.
    const bool passesObjects = meetsNothing(sim);
    goalWorld.canStand = [routes, &intersects, passesObjects](int onLevel, float x, float y, std::int16_t id, GoalFit fit) {
        const RouteGrid* on = routes->level(onLevel);
        return on != nullptr && canStandAt(*on, x, y, static_cast<std::uint32_t>(id), intersects, fit, passesObjects);
    };
    goalWorld.hasFloor = [routes](int onLevel, float x, float y) {
        const RouteGrid* on = routes->level(onLevel);
        return on != nullptr && floorAt(*on, x, y);
    };
    goalWorld.openSnow = [this](int onLevel, float x, float y) { return openSnowAt(onLevel, x, y); };
    goalWorld.coveredWalls = &world_.snapWalls();
    goalWorld.stageSides = &world_.stageSides();
    std::optional<std::set<std::array<int, 3>>> doorTiles;
    goalWorld.doorInWall = [this, &doorTiles](int onLevel, int x, int y, std::uint8_t side) {
        if (!doorTiles) {
            doorTiles.emplace();
            world_.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& o) {
                if (o.tile && o.definition.field(objd::field::kType) == kDoorType) {
                    doorTiles->insert({o.tile->level - 1, o.tile->x, o.tile->y});
                }
                return false;
            });
        }
        return doorTiles->contains({onLevel, x, y}) && doorInPiece(world_, x, y, onLevel + 1, side);
    };
    goalWorld.onFence = [this](std::int16_t id, int onLevel, float x, float y) {
        constexpr std::size_t kPlacementFlagsField = 0x2A;
        constexpr std::int16_t kOnFence = 0x2000;
        const SimObject* o = world_.find(id);
        return o != nullptr && (o->data[kPlacementFlagsField] & kOnFence) != 0 && o->level - 1 == onLevel &&
               static_cast<float>(o->x) / 65536.0f == x && static_cast<float>(o->y) / 65536.0f == y;
    };
    goalWorld.inPool = [this](int onLevel, float x, float y) { return world_.standsInPool(onLevel, y, x); };
    goalWorld.doorOnTile = [this](int onLevel, int x, int y) {
        bool door = false;
        world_.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& o) {
            const ObjectType* t = o.isPerson() ? nullptr : code_.objectType(o.definition.guid());
            door = t != nullptr && t->definition.field(objd::field::kType) == kDoorType && o.level - 1 == onLevel && o.x != kOffLot &&
                   static_cast<int>(std::floor(o.x / 65536.0)) == x && static_cast<int>(std::floor(o.y / 65536.0)) == y;
            return door;
        });
        return door;
    };
    // Sims whose data 0x2A flag 0x1000 differs don't count, nor those an "allow intersection" function lets
    // through.
    goalWorld.simNear = [this, &sim, &intersects](int onLevel, float x, float y, std::int16_t ownerSim) {
        bool near = false;
        if (meetsNothing(sim)) {
            return false;
        }
        world_.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& o) {
            constexpr float kSimRadius = 0.283f;
            constexpr std::int16_t kSimGroupFlag = 0x1000;
            if (!o.isPerson() || o.removed || o.id == sim.id || o.id == ownerSim || o.level - 1 != onLevel || o.x == kOffLot) {
                return false;
            }
            if (std::hypot(o.x / 65536.0f - x, o.y / 65536.0f - y) >= kSimRadius) {
                return false;
            }
            if (passesOthers(o) || ((o.data[0x2A] ^ sim.data[0x2A]) & kSimGroupFlag)) {
                return false;
            }
            near = !intersects(static_cast<std::uint32_t>(o.id)) && !intersectionsFor(o)(static_cast<std::uint32_t>(sim.id));
            return near;
        });
        return near;
    };
    // The objects on a tile that may be seats.
    goalWorld.seatsOnTile = [this](int onLevel, int x, int y) {
        std::vector<Seat> seats;
        world_.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& o) {
            constexpr std::int16_t kPassFlags = 0x14;
            if (o.removed || o.level - 1 != onLevel || o.x == kOffLot || (o.data[8] & kPassFlags) ||
                static_cast<int>(std::floor(o.x / 65536.0)) != x || static_cast<int>(std::floor(o.y / 65536.0)) != y) {
                return false;
            }
            seats.push_back(seatOf(world_, code_, o));
            return false;
        });
        return seats;
    };
    RouteRandom random(++routePlans_ * 2654435761u);
    bool seatTaken = false;
    GoalMisses misses;
    const SimObject base = slotGoalBase(world_, code_, owner);
    goalWorld.otherRoom = otherRoomThan(base);
    goalWorld.uneven = unevenFrom(base);
    const bool swept = !isBoneSlot(slot) && !isPointSlot(slot);
    // A slot in a seat of the object is one goal, reached over the object's portals alone. A seat
    // someone or something is in can't be gone to.
    constexpr std::uint32_t kInContainerSlot = 1u << 25;
    std::vector<RouteGoal> seatGoal;
    if (!isPointSlot(slot) && (slot.routingFlags & kInContainerSlot) != 0) {
        const std::uint32_t seat = portalSeat(code_, owner, slot);
        const std::size_t place = (seat & 0xFFFF) - std::size_t{1};
        if (seat == 0 || place >= owner.slots.size()) {
            route.failure = kNoValidGoals;
            return route;
        }
        if (owner.slots[place] != 0) {
            route.failure = kDestinationOccupied;
            route.blocker = owner.slots[place];
            return route;
        }
        RouteGoal g;
        g.x = static_cast<float>(owner.x) / 65536.0f;
        g.y = static_cast<float>(owner.y) / 65536.0f;
        g.score = 100;
        g.level = level;
        g.seat = seat;
        seatGoal.push_back(g);
    }
    const std::vector<RouteGoal> goals = !seatGoal.empty()   ? seatGoal
                                         : isBoneSlot(slot)  ? boneSlotGoals(base, slot, joints, sim, goalWorld, random, &misses)
                                         : isPointSlot(slot) ? pointSlotGoal(base, slot, goalWorld, &misses)
                                                             : sweptSlotGoals(base, slot, sim, goalWorld, random, &seatTaken, &misses);
    if (goals.empty()) {
        route.failure = seatTaken ? kDestinationOccupied : noGoalReason(misses);
        return route;
    }
    // A social's slot faces the other Sim. A bone slot's spot faces as its bone turns, whatever the slot's flag
    // bit 12 says, which is only Snap's. The bone is where the object's container holds it, so a sink in a
    // counter's slot is matched.
    const auto facingAt = [&](const RouteGoal& goal) -> std::optional<std::int16_t> {
        if (goal.facing) {
            return static_cast<std::int16_t>(*goal.facing);
        }
        if (swept) {
            const auto facing = slotGoalFacing(base, slot, goal.x, goal.y);
            return facing ? std::optional(static_cast<std::int16_t>(*facing)) : std::nullopt;
        }
        const auto token = static_cast<std::size_t>(goal.token);
        if (isBoneSlot(slot) && goal.token >= 0 && token < joints.size() && joints[token]) {
            return static_cast<std::int16_t>(boneSlotFacing(base, *joints[token]));
        }
        return std::nullopt;
    };
    // A Sim at a good enough goal has nowhere to go, unless it faces another way.
    if (sim.level == owner.level || sim.data[kContainerField] > 0) {
        constexpr std::size_t kDirectionField = 1;
        constexpr float kNearlyFacing = std::numbers::pi_v<float> / 8;
        const bool inOwner = !seatGoal.empty() && sim.data[kContainerField] == owner.id;
        const auto at = inOwner ? std::optional(GoalAlreadyAt{0, true}) : goalAlreadyAt(goals, sim);
        const auto facing = at && !at->seated ? facingAt(goals[at->goal]) : std::nullopt;
        const float heading = sim.heading ? *sim.heading : compassHeading(sim.data[kDirectionField]);
        if (at && (!facing || std::abs(wrapAngle(compassHeading(*facing) - heading)) < kNearlyFacing)) {
            route.points = {{static_cast<float>(sim.x) / 65536.0f, static_cast<float>(sim.y) / 65536.0f}};
            route.goalObject = goals[at->goal].object;
            route.goalToken = goals[at->goal].token;
            return route;
        }
    }
    auto links = routeLinks_.find(level);
    if (links == routeLinks_.end()) {
        links = routeLinks_.emplace(level, RouteLinks::build(*grid)).first;
    } else if (links->second.stale) {
        links->second.rebuild(*grid);
    }
    // Each door as the game reads it when a plan starts: its lead's data 0x35 and 0x16.
    std::vector<RouteDoorState> doors;
    std::set<std::uint32_t> doorOwners;
    // The lot's stairs are part of the route world the game searches, so a route uses them even when
    // it ends on the level it starts on (a stage's stairs). Without stairs one level is searched.
    if (!stairs_) {
        stairs_ = stairPortals(world_, code_);
    }
    const std::vector<StairPortal> stairs = *stairs_;  // a check tree run below could change the lot's
    const bool allLevels = sim.level != owner.level || !stairs.empty() ||
                           std::ranges::any_of(goals, [level](const RouteGoal& g) { return g.level != level; });
    std::vector<const RouteItem*> doorItems;
    for (int l = routes->lowest(); l < routes->lowest() + routes->levels(); ++l) {
        if (const RouteGrid* g = routes->level(l); g != nullptr && (allLevels || l == level)) {
            for (const RouteItem& item : g->items()) {
                doorItems.push_back(&item);
            }
        }
    }
    for (const RouteItem* itemOf : doorItems) {
        const RouteItem& item = *itemOf;
        if (item.door && doorOwners.insert(item.owner).second) {
            if (const SimObject* o = world_.find(static_cast<std::int16_t>(item.owner))) {
                RouteDoorState d;
                d.owner = item.owner;
                d.extra = 1.0f + 0.01f * o->data[0x35];
                d.active[0] = (o->data[0x16] & 1) != 0;
                d.active[1] = (o->data[0x16] & 2) != 0;
                // Each way through the door is asked about in each direction, from its end there, when
                // the search first tries to cross it that way.
                auto known = doorWays_.find(o->id);
                if (known == doorWays_.end()) {
                    known = doorWays_.emplace(o->id, doorPortals(world_, code_, *o)).first;
                }
                for (const StairPortal& p : known->second) {
                    RouteDoorState::Way way{{p.from.x, p.from.y, p.to.x, p.to.y}};
                    const RouteDoor back{p.to.x, p.to.y, p.from.x, p.from.y};
                    if (std::any_of(d.ways.begin(), d.ways.end(), [&](const auto& w) { return w.door == way.door || w.door == back; })) {
                        continue;
                    }
                    way.ask = [this, &sim, p](int from) {
                        const StairPortal::End& a = from == 0 ? p.from : p.to;
                        const StairPortal::End& b = from == 0 ? p.to : p.from;
                        return portalRefused(sim, {a.part, b.part}, doorWayParams(world_, a, b));
                    };
                    if (portalPart(world_, code_, {p.from.part, p.to.part}) != nullptr) {
                        way.costAfterAsk = [this, p](int from) {
                            return from == 0 ? portalCost(world_, code_, {p.from.part, p.to.part}) : portalCost(world_, code_, {p.to.part, p.from.part});
                        };
                    }
                    d.ways.push_back(std::move(way));
                }
                doors.push_back(d);
            }
        }
    }
    // The search counts levels from the lowest one with a grid.
    const int lowest = routes->lowest();
    // A Sim in a seat it can stand up from sets off from a free spot by the seat, whichever the best way
    // starts at. Any other Sim, or one with no free spot, starts where it is.
    const SimObject* container = sim.data[kContainerField] > 0 ? world_.find(sim.data[kContainerField]) : nullptr;
    const RouteGrid* startGrid = container != nullptr ? routes->level(container->level - 1) : nullptr;
    std::vector<SeatStart> seatSpots;
    if (startGrid != nullptr) {
        SlotGoalWorld startWorld = goalWorld;
        startWorld.otherRoom = otherRoomThan(sim);
        startWorld.uneven = unevenFrom(sim);
        startWorld.canStand = [startGrid, &intersects, passesObjects](int, float x, float y, std::int16_t id, GoalFit fit) {
            return canStandAt(*startGrid, x, y, static_cast<std::uint32_t>(id), intersects, fit, passesObjects);
        };
        seatSpots = spotsBySeat(world_, code_, *container, startWorld);
    }
    // Compass direction 0 is -y and they turn towards +x.
    const auto startFacing = [](int direction) { return static_cast<float>(direction - 2) * std::numbers::pi_v<float> / 4; };
    std::vector<RouteStart> start;
    for (const SeatStart& s : seatSpots) {
        if (start.size() < kMaxRouteStarts) {
            start.push_back({s.x, s.y, container->level - 1 - lowest, startFacing(s.facing), 1.0f});
        }
    }
    if (start.empty()) {
        start.push_back({static_cast<float>(sim.x) / 65536.0f, static_cast<float>(sim.y) / 65536.0f, sim.level - 1 - lowest});
        // From a sectional sofa, a booth or an elevator the way out is over its portals.
        constexpr std::size_t kSlotField = 3, kLeadField = 0x13;
        const std::int16_t lead = container == nullptr ? std::int16_t{0} : container->data[kLeadField] > 0 ? container->data[kLeadField] : container->id;
        if (container != nullptr && std::ranges::any_of(stairs, [&](const StairPortal& p) { return p.owner == lead; })) {
            start.back().seat = seatKey(container->id, sim.data[kSlotField]);
        }
    }
    constexpr std::size_t kSpecies = 0xBA, kFacingField = 1;
    const std::optional<float> petFacing =
        sim.personData[kSpecies] != 0 ? std::optional<float>(startFacing(sim.data[kFacingField])) : std::nullopt;
    std::vector<RouteLevel> levels;
    std::vector<RoutePortal> portals;
    if (allLevels) {
        // Every level, joined by the lot's stairs, each as this Sim may cross it.
        for (int l = lowest; l < lowest + routes->levels(); ++l) {
            const RouteGrid* g = routes->level(l);
            auto found = routeLinks_.find(l);
            if (g != nullptr && found == routeLinks_.end()) {
                found = routeLinks_.emplace(l, RouteLinks::build(*g)).first;
            } else if (g != nullptr && found->second.stale) {
                found->second.rebuild(*g);
            }
            levels.push_back({g, g != nullptr ? &found->second : nullptr});
        }
        for (const StairPortal& p : stairs) {
            RoutePortal r;
            r.x[0] = p.from.x;
            r.y[0] = p.from.y;
            r.level[0] = p.from.level - 1 - lowest;
            r.x[1] = p.to.x;
            r.y[1] = p.to.y;
            r.level[1] = p.to.level - 1 - lowest;
            r.seat[0] = p.from.seat;
            r.seat[1] = p.to.seat;
            r.twoWay = p.twoWay;
            r.cost = portalCost(world_, code_, {p.from.part, p.to.part});
            r.ask = [this, &sim, &p](int from) {
                const StairPortal::End& a = from == 0 ? p.from : p.to;
                const StairPortal::End& b = from == 0 ? p.to : p.from;
                return portalRefused(sim, {a.part, b.part}, doorWayParams(world_, a, b));
            };
            r.costAfterAsk = [this, &p](int from) {
                return from == 0 ? portalCost(world_, code_, {p.from.part, p.to.part}) : portalCost(world_, code_, {p.to.part, p.from.part});
            };
            portals.push_back(std::move(r));
        }
    }
    // The best goals are tried first and the rest only when none of those can be reached.
    const auto search = [&](const RoutePassing& through) -> std::optional<RoutePlan> {
        constexpr std::uint32_t kRandomScore = 0x2000;
        std::vector<bool> tried(goals.size());
        for (int failures = 0; std::ranges::find(tried, false) != tried.end(); ++failures) {
            const std::vector<int> band = nextGoalBand(goals, tried, failures);
            if (band.empty()) {
                continue;
            }
            // The search aims at the goals' centre, or at one of them for a slot with random scores.
            const std::size_t picked = (slot.routingFlags & kRandomScore) ? static_cast<std::size_t>(random.next() * static_cast<double>(band.size())) : 0;
            float aimX = 0, aimY = 0;
            std::vector<RouteGoal> some;
            for (const int i : band) {
                const RouteGoal& g = goals[static_cast<std::size_t>(i)];
                tried[static_cast<std::size_t>(i)] = true;
                aimX += g.x / static_cast<float>(band.size());
                aimY += g.y / static_cast<float>(band.size());
                some.push_back(g);
                some.back().level = g.level - lowest;
            }
            if (slot.routingFlags & kRandomScore) {
                aimX = some[std::min(picked, some.size() - 1)].x;
                aimY = some[std::min(picked, some.size() - 1)].y;
            }
            auto found = allLevels ? planRoute(levels, portals, start, some, aimX, aimY, doors, routeJitter_, random, intersects, through, petFacing)
                                   : planRoute(*grid, links->second, start, some, aimX, aimY, doors, routeJitter_, random, intersects, through, petFacing);
            if (found) {
                found->goal = band[static_cast<std::size_t>(found->goal)];
                return found;
            }
        }
        return std::nullopt;
    };
    const std::optional<RoutePlan> plan = search(passing);
    if (!plan) {
        route.failure = kPathNotFound;
        // With failure feedback on, a second search looks for what is in the way, for the Sim to show.
        constexpr std::uint32_t kFailureTrees = 0x4000;
        if (slot.routingFlags & kFailureTrees) {
            RoutePassing finding = passing;
            finding.findBlocker = true;
            const auto through = search(finding);
            if (through && through->blocker) {
                route.failure = kBlockedByObject;
                route.blocker = blockerObject(*through->blocker, stairs);
            }
        }
        return route;
    }
    if (static_cast<std::size_t>(plan->start) < seatSpots.size()) {
        const SeatStart& from = seatSpots[static_cast<std::size_t>(plan->start)];
        route.startSlot = from.number;
        route.startObject = from.object;
    }
    for (std::size_t i = 0; i < plan->walk.size(); ++i) {
        const RouteWaypoint& w = plan->walk[i];
        route.points.emplace_back(w.x, w.y);
        if (w.kind != WaypointKind::LevelEnd || w.portal < 0 || static_cast<std::size_t>(w.portal) >= stairs.size()) {
            continue;
        }
        // The stair's end the walk reaches first is its entry.
        const StairPortal& p = stairs[static_cast<std::size_t>(w.portal)];
        const bool fromEnd = std::hypot(w.x - p.from.x, w.y - p.from.y) <= std::hypot(w.x - p.to.x, w.y - p.to.y);
        const StairPortal::End& entry = fromEnd ? p.from : p.to;
        const StairPortal::End& exit = fromEnd ? p.to : p.from;
        route.stairs.push_back({i, entry.part, exit.part, entry.slot, exit.slot, entry.level, exit.level, entry.facing});
    }
    // Each door crossed: the way through it nearest its entry point, entered from the end on the
    // side of the point before.
    for (std::size_t i = 1; i < plan->walk.size(); ++i) {
        const RouteWaypoint& w = plan->walk[i];
        const SimObject* lead = w.kind == WaypointKind::DoorEntry ? world_.find(static_cast<std::int16_t>(w.door)) : nullptr;
        if (lead == nullptr) {
            continue;
        }
        const RouteWaypoint& before = plan->walk[i - 1];
        const StairPortal* way = nullptr;
        float gap = 0;
        const auto ways = doorPortals(world_, code_, *lead);
        for (const StairPortal& p : ways) {
            const float g = std::hypot(w.x - (p.from.x + p.to.x) * 0.5f, w.y - (p.from.y + p.to.y) * 0.5f);
            if (way == nullptr || g < gap) {
                way = &p;
                gap = g;
            }
        }
        if (way == nullptr) {
            continue;
        }
        const bool fromEnd = std::hypot(before.x - way->from.x, before.y - way->from.y) <= std::hypot(before.x - way->to.x, before.y - way->to.y);
        const StairPortal::End& entry = fromEnd ? way->from : way->to;
        const StairPortal::End& exit = fromEnd ? way->to : way->from;
        route.doors.push_back(
            {i, entry.part, exit.part, entry.slot, exit.slot, entry.level, exit.level, std::nullopt, {entry.x, entry.y}, {exit.x, exit.y}});
    }
    const RouteGoal& reached = goals[static_cast<std::size_t>(plan->goal)];
    route.goalObject = reached.object;
    route.goalToken = reached.token;
    route.facing = facingAt(reached);
    return route;
}

void LotSimulation::findHousehold(const content::Neighborhood& hood, const std::filesystem::path& lot) {
    const auto number = content::lotNumber(lot);
    if (!number) {
        return;
    }
    for (const auto& [instance, family] : hood.families) {
        if (family.lot != *number || family.members.empty()) {
            continue;
        }
        for (const std::uint32_t guid : family.members) {
            const SimObject* sim = world_.nextAfter(0, [&](const SimObject& o) { return o.isPerson() && o.definition.guid() == guid; });
            if (sim != nullptr) {
                household_.push_back(sim->id);
            }
        }
        return;
    }
}

const std::vector<std::int16_t>& LotSimulation::household() const {
    const std::optional<std::uint32_t> family = world_.lotHousehold();
    if (!family) {
        return household_;
    }
    thread_local std::vector<std::int16_t> now;
    now.clear();
    for (const std::uint32_t guid : world_.familyMemberGuids(*family)) {
        const SimObject* sim = world_.nextAfter(0, [&](const SimObject& o) { return o.isPerson() && o.definition.guid() == guid; });
        if (sim != nullptr) {
            now.push_back(sim->id);
        }
    }
    if (now != familyHousehold_) {
        familyHousehold_ = now;
    }
    return familyHousehold_;
}

const std::vector<std::int16_t>& LotSimulation::selectableSims() const {
    thread_local std::vector<std::int16_t> now;
    now.clear();
    for (const SimObject* o = world_.nextAfter(INT16_MIN, [](const SimObject& s) { return s.isPerson(); }); o != nullptr;
         o = world_.nextAfter(o->id, [](const SimObject& s) { return s.isPerson(); })) {
        if (isSelectable(*o)) {
            now.push_back(o->id);
        }
    }
    if (now != selectable_) {
        selectable_ = now;
    }
    return selectable_;
}

std::vector<std::uint8_t> LotSimulation::simImage(std::int16_t sim, std::uint32_t instance) {
    const SimObject* object = world_.find(sim);
    const auto* image = object ? index_.find({types::kImage, object->group, instance}) : nullptr;
    return image ? index_.read(*image) : std::vector<std::uint8_t>{};
}

std::optional<std::uint32_t> LotSimulation::characterGroup(std::int16_t neighbor) {
    const SavedNeighbor* n = world_.neighbor(neighbor);
    const ObjectType* type = n ? code_.objectType(n->guid) : nullptr;
    return type ? std::optional(type->group) : std::nullopt;
}

std::optional<std::filesystem::path> LotSimulation::characterFile(std::int16_t neighbor) const {
    const SavedNeighbor* n = world_.neighbor(neighbor);
    const auto it = n ? characterFiles_.find(n->guid) : characterFiles_.end();
    return it != characterFiles_.end() ? std::optional<std::filesystem::path>(it->second) : std::nullopt;
}

float LotSimulation::floorHeight(std::int32_t level, float x, float y) const {
    return floorHeight_ ? floorHeight_(level, x, y) : 0.0f;
}

void LotSimulation::addCharacterFile(std::int16_t neighbor, const std::filesystem::path& path) {
    if (const SavedNeighbor* n = world_.neighbor(neighbor)) {
        characterFiles_.insert_or_assign(n->guid, path);
    }
}

void LotSimulation::findCharacterFiles() {
    characterFiles_.clear();
    std::vector<content::ResourceIndex::Resource> definitions;
    for (const auto& r : index_.resources()) {
        if (r.entry.key.type == types::kObjectDefinition && index_.packagePath(r.package).parent_path().filename() == "Characters") {
            definitions.push_back(r);
        }
    }
    for (const auto& r : definitions) {
        try {
            characterFiles_.emplace(objd::parse(index_.read(r)).guid(), index_.packagePath(r.package));
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("Sims: a character's object definition that can't be read is left out: ") + ex.what());
        }
    }
}

namespace {

// The parts of the multi-tile object `part` belongs to, its lead first.
std::vector<SimObject*> partsOnLot(World& world, CodeSource& code, const SimObject& part) {
    const std::int16_t lead = part.data[kLeadTileField];
    std::vector<SimObject*> parts;
    world.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](SimObject& o) {
        if (o.id == part.id || (lead > 0 && o.data[kLeadTileField] == lead && !o.isPerson())) {
            if (const ObjectType* type = code.objectType(o.definition.guid()); type != nullptr && isMultiTilePart(*type)) {
                parts.insert(o.id == lead ? parts.begin() : parts.end(), &o);
            }
        }
        return false;
    });
    return parts;
}

} // namespace

// Runs each object's Load function once the lot is loaded. An object whose type changed since the save is also
// reset, runs Init and then its Reset function. A Sim gets the Sim reset, which also resets the objects it was
// using, and runs only Reset. One changed part resets its whole multi-tile object, and only the changed parts
// run Reset. All parts are reset before any runs Init, and all run Init before any runs Reset.
// Each function runs to its end at once, within the usual step limit.
// What another object holds comes after its holder, so a Sim reset in bed is put beside a bed that is
// already back in place.
void LotSimulation::startObjects() {
    constexpr std::uint16_t kLoad = 2, kInit = 0, kReset = 0x2B;  // OBJf entries
    const std::set<std::int16_t> changed(report_.changedType.begin(), report_.changedType.end());
    std::vector<std::int16_t> ids;
    world_.nextAfter(0, [&](SimObject& o) {
        ids.push_back(o.id);
        if (o.isPerson() && o.currentInteraction == SimObject::CurrentInteraction::None) {
            o.currentInteraction = SimObject::CurrentInteraction::Blank;
        }
        return false;
    });
    // Runs object function `entry` of object `id`, if it still exists and has one. A function whose
    // tree doesn't exist is skipped without an error, as the game does (the Genie controller's Load
    // names one no pack ships).
    auto runFunction = [&](std::int16_t id, std::uint16_t entry) { runObjectFunction(id, entry); };
    // Init and Reset after a reset, with the two placement fields Init may not set.
    auto finishReset = [&](std::span<const std::int16_t> parts) {
        for (const std::int16_t id : parts) {
            runFunction(id, kInit);
            SimObject* me = world_.find(id);
            if (const ObjectType* type = me ? code_.objectType(me->definition.guid()) : nullptr) {
                finishSingleTileReset(*me, *type);
            }
        }
        for (const std::int16_t id : parts) {
            if (changed.contains(id)) {
                runFunction(id, kReset);
            }
            updateWallAdjacency(world_, code_, id, functionRunner(), true);
        }
    };
    std::vector<std::vector<std::int16_t>> resetGroups;
    std::set<std::int16_t> resetLeads;
    const auto resetWholeObject = [&](const SimObject& object) {
        const std::int16_t lead = object.data[kLeadTileField];
        if (lead > 0 && !resetLeads.insert(lead).second) {
            return;
        }
        auto& group = resetGroups.emplace_back();
        for (SimObject* part : partsOnLot(world_, code_, object)) {
            resetObject(*part, *code_.objectType(part->definition.guid()), code_);
            ++resets_;
            group.push_back(part->id);
        }
    };
    const auto start = [&](std::int16_t id) {
        runFunction(id, kLoad);
        SimObject* object = world_.find(id);
        const ObjectType* type = object ? code_.objectType(object->definition.guid()) : nullptr;
        if (type == nullptr || !changed.contains(id)) {
            return;
        }
        if (object->isPerson()) {
            resetAfterFailure(*object, *type);
            runFunction(id, kReset);
            return;
        }
        if (isMultiTilePart(*type)) {
            resetWholeObject(*object);
        } else {
            resetObject(*object, *type, code_);
            ++resets_;
            finishReset({&id, 1});
        }
    };
    constexpr std::size_t kContainerField = 2;
    std::unordered_set<std::int16_t> started;
    while (!ids.empty()) {
        const auto ready = std::ranges::stable_partition(ids, [&](std::int16_t id) {
            const SimObject* o = world_.find(id);
            const std::int16_t holder = o != nullptr ? o->data[kContainerField] : std::int16_t{0};
            return holder <= 0 || started.contains(holder) || world_.find(holder) == nullptr;
        });
        // Objects a broken save has holding each other all go now.
        const auto end = ready.begin() == ids.begin() ? ids.end() : ready.begin();
        std::for_each(ids.begin(), end, start);
        for (const auto& parts : std::exchange(resetGroups, {})) {
            finishReset(parts);
        }
        started.insert(ids.begin(), end);
        ids.erase(ids.begin(), end);
    }
    world_.nextAfter(0, [&](const SimObject& o) {
        ids.push_back(o.id);
        return false;
    });
    std::ranges::for_each(ids, [this](std::int16_t id) { checkRoom(id); });
    checkRooms();
    updateStepOvers();
    freeRemoved();
}

void LotSimulation::countOutingMinute() {
    constexpr std::size_t kOutingMinutes = 0xBD;
    world_.nextAfter(std::numeric_limits<std::int16_t>::min(), [](SimObject& o) {
        if (o.isPerson() && kOutingMinutes < o.personData.size() && o.personData[kOutingMinutes] > 0) {
            --o.personData[kOutingMinutes];
        }
        return false;
    });
}

void LotSimulation::countCollegeHour() {
    // Global 0x36 holds the type of the neighborhood that places the lot, 2 for a college.
    constexpr std::size_t kNeighborhoodTypeGlobal = 0x36, kCollegeHours = 0xAC;
    constexpr std::int16_t kCollege = 2, kLowest = -10;
    if (vm_.globals[kNeighborhoodTypeGlobal] != kCollege) {
        return;
    }
    for (const std::int16_t id : selectionOrder(world_, code_)) {
        SimObject* sim = world_.find(id);
        if (sim != nullptr && sim->isPerson() && kCollegeHours < sim->personData.size() && sim->personData[kCollegeHours] > kLowest) {
            --sim->personData[kCollegeHours];
        }
    }
}

void LotSimulation::clearAfterMoveOut() {
    constexpr std::size_t kNeighborhoodTypeGlobal = 0x36;
    constexpr std::int16_t kCollege = 2;
    constexpr std::uint8_t kResidential = 0, kDorm = 2, kGreekHouse = 3;
    const auto lot = world_.lotNumber();
    if (!lot || !lotDescription_ || !lotDescription_->movedOutOf) {
        return;
    }
    // Lots saved by NeoTS2 before it reset the flag can have it with a family living there.
    if (householdIsOnLot(world_)) {
        return;
    }
    // Student housing keeps its furnishings.
    const std::uint8_t type = world_.lotType();
    const bool furnishings = type != kDorm && type != kGreekHouse && (type != kResidential || vm_.globals[kNeighborhoodTypeGlobal] != kCollege);
    world_.removeBusiness(*lot);
    const std::vector<std::int16_t> left = objectsLeftBehind(world_, code_, furnishings);
    for (const std::int16_t id : left) {
        if (SimObject* object = world_.find(id)) {
            vm_.removeObject(*object);
        }
    }
    freeRemoved();
    makeGlobalObjects(world_, code_, vm_);
    diag::info(std::format("lot {}: cleared after its household moved out, {} objects", *lot, left.size()));
}

void LotSimulation::removeSimsWhoLeft(const std::map<std::int16_t, SimAsSaved>& saved) {
    countInHousehold(world_);
    const auto gone = simsWhoLeft(world_, saved, [this](const SimObject& sim) { return characterFiles_.contains(sim.definition.guid()); });
    for (const std::int16_t id : gone) {
        if (SimObject* sim = world_.find(id)) {
            diag::info(std::format("lot: Sim {} ({}) doesn't belong here anymore and is taken off", id, sim->definition.name));
            vm_.removeObject(*sim);
        }
    }
    freeRemoved();
}

// Up to 0.4.3 a Sim that left the lot kept what it was using in use, so nobody could use it again.
void LotSimulation::freeLeftInUse() {
    for (const std::int16_t id : report_.leftInUse) {
        SimObject* object = world_.find(id);
        if (const ObjectType* type = object != nullptr ? code_.objectType(object->definition.guid()) : nullptr) {
            resetAfterFailure(*object, *type);
        }
    }
    if (!report_.leftInUse.empty()) {
        diag::info(std::format("lot: {} objects a Sim left in use are free again", report_.leftInUse.size()));
    }
}

void LotSimulation::runImportLot(bool fromTemplate) {
    static const std::string kImportLot = "import lot";
    const std::array<std::int16_t, 4> args{static_cast<std::int16_t>(fromTemplate ? 1 : 0), 0, 0, 0};
    runTreeOnObjects(world_.listOrder(), kImportLot, args);
    runTreeOnInventories(world_, code_, vm_, kImportLot, args, [this](const RunResult& r, std::int16_t object) { note(r, object); });
    freeRemoved();
}

void LotSimulation::runTreeOnObjects(const std::vector<std::int16_t>& ids, const std::string& name, std::array<std::int16_t, 4> args) {
    for (const std::int16_t id : ids) {
        SimObject* me = world_.find(id);
        const ObjectType* type = me != nullptr ? code_.objectType(me->definition.guid()) : nullptr;
        if (type == nullptr) {
            continue;
        }
        if (const auto tree = treeByName(*type, name)) {
            note(vm_.runEvent(*me, type->group, *tree, 0, args), id);
        }
    }
    freeRemoved();
}

void LotSimulation::enterLot(const World::LotTrip& trip) {
    constexpr std::size_t kLotEntryMethodGlobal = 0x2C;
    const auto resumed = world_.resumedTrip(trip.onTrip, inVacationPlace(vm_.globals));
    World::LotTrip here = resumed.value_or(trip);
    here.ownsLot = resumed || world_.tripOwnsLot(trip);
    world_.setLotTrip(here);
    world_.startBusinessDay(here);
    world_.pickGuestHousehold();
    if (constexpr std::size_t kCurrentFamilyGlobal = 0x09; here.ownsLot && kCurrentFamilyGlobal < vm_.globals.size()) {
        vm_.globals[kCurrentFamilyGlobal] = static_cast<std::int16_t>(world_.lotHousehold().value_or(0));
    }
    if (here.onTrip && kLotEntryMethodGlobal < vm_.globals.size()) {
        vm_.globals[kLotEntryMethodGlobal] = 1;
    }
}

void LotSimulation::moveIn(std::uint32_t family, std::int32_t cost) {
    world_.moveFamilyIn(family);
    // Wraps as 32-bit arithmetic does, so broken funds or costs can't overflow.
    const auto funds = static_cast<std::uint32_t>(world_.familyFunds(family).value_or(0));
    world_.setFamilyFunds(family, static_cast<std::int32_t>(funds - static_cast<std::uint32_t>(cost)));
    movingIn_ = family;
}

void LotSimulation::startMoveIn(std::uint32_t family) {
    constexpr std::size_t kCurrentFamily = 0x09, kDaysRunning = 0x1C, kDaysPerMonth = 0x1D;
    constexpr std::int16_t kMonthDays = 30;  // the game's clock sets global 0x1D to 30 whenever it sets the time
    constexpr float kDefaultStartHour = 7;   // the game's own value when the tuning lacks one
    vm_.globals[kCurrentFamily] = static_cast<std::int16_t>(family);
    setFunds(vm_.globals, world_.familyFunds(family).value_or(0));
    const fcns::Tunings* tunings = code_.familyTunings();
    const float startHour = tunings != nullptr ? tunings->find("new family start hour").value_or(kDefaultStartHour) : kDefaultStartHour;
    // An hour outside the day, as a broken tuning file could give, leaves the hour as it is, as the game's clock does.
    if (startHour >= 0 && startHour < 24) {
        vm_.globals[global::kHour] = static_cast<std::int16_t>(startHour);
    }
    vm_.globals[global::kMinute] = 0;
    vm_.globals[kDaysPerMonth] = kMonthDays;
    updateTimeOfDay(vm_.globals);
    vm_.globals[kDaysRunning] = 0;
    if (world_.householdBudget) {
        world_.householdBudget = simi::Budget{};
    }
    vm_.globals[global::kPaused] = 0;
    runTreeOnObjects(world_.listOrder(), "reset lot", {});
}

FunctionRunner LotSimulation::functionRunner() {
    return {[this](std::int16_t id, std::uint16_t entry) { runObjectFunction(id, entry); }, [this](std::int16_t id) { runPlacement(id); }};
}

std::vector<TileSpot> LotSimulation::leavingSpot(const std::vector<std::int16_t>& ids) { return leaveSeatTiles(world_, code_, ids); }

void LotSimulation::cameToSpot(const std::vector<std::int16_t>& ids, const std::vector<TileSpot>& left) {
    settleSurroundings(world_, code_, ids, left, functionRunner());
    checkRooms();
}

void LotSimulation::runPlacement(std::int16_t id) {
    constexpr std::uint16_t kPlacement = 9, kRoomChanged = 7;  // OBJf entries
    runObjectFunction(id, kPlacement);
    const SimObject* me = world_.find(id);
    if (const auto rooms = me != nullptr ? portalRoomsChanged(world_, code_, *me) : std::nullopt) {
        runOwnFunction(id, kRoomChanged, {(*rooms)[0], (*rooms)[1], 0, 0}, true);
    }
}

std::optional<LotSimulation::SlotRedirect> LotSimulation::slotRedirection(std::int16_t object, std::int16_t held, std::int16_t lastSlot,
                                                                          std::int16_t lastContainer) {
    SimObject* me = world_.find(object);
    const ObjectType* type = me != nullptr ? code_.objectType(me->definition.guid()) : nullptr;
    if (type == nullptr) {
        return std::nullopt;
    }
    std::optional<std::uint16_t> tree;
    for (const std::uint32_t group : {type->group, code_.semiGlobalGroup(type->group), kGlobalGroup}) {
        if ((tree = code_.behaviorByName(group, "Slot Redirection"))) {
            break;
        }
    }
    if (!tree) {
        return std::nullopt;
    }
    const std::int16_t args[] = {held, lastSlot, lastContainer};
    const RunResult r = vm_.runEvent(*me, type->group, *tree, object, args);
    note(r, object);
    if (r.outcome != Outcome::True) {
        return std::nullopt;
    }
    const auto& temps = me->thread.temps;
    return SlotRedirect{temps[0], temps[1], temps[2]};
}

bool LotSimulation::containerRefuses(SimObject& holder, std::int16_t object, std::int16_t slot) {
    constexpr std::uint16_t kSlotTest = 0x34;  // OBJf entry
    const ObjectType* type = code_.objectType(holder.definition.guid());
    const auto* functions = type != nullptr ? code_.objectFunctions(*type) : nullptr;
    if (functions == nullptr || kSlotTest >= functions->size() || (*functions)[kSlotTest].action == 0 ||
        !vm_.hasTree(type->group, (*functions)[kSlotTest].action)) {
        return false;
    }
    const std::int16_t id = holder.id;
    const std::int16_t args[] = {slot, 0, 0, 0};
    const RunResult r = vm_.runEvent(holder, type->group, (*functions)[kSlotTest].action, object, args);
    note(r, id);
    return r.outcome == Outcome::True;
}

bool LotSimulation::takesInSlot(std::int16_t object, std::int16_t container, std::int16_t slot) {
    SimObject* held = world_.find(object);
    SimObject* holder = world_.find(container);
    const ObjectType* type = holder != nullptr ? code_.objectType(holder->definition.guid()) : nullptr;
    if (held == nullptr || holder == nullptr) {
        return false;
    }
    // First the locked-tile test at the slot's point: the slot's offset, or its bone, turned with the
    // container's facing (see lockedTileRefusal).
    if (type != nullptr && slot >= 0 && static_cast<std::size_t>(slot) < type->containerSlotEntries.size()) {
        const slot::Entry& entry = type->containerSlotEntries[static_cast<std::size_t>(slot)];
        std::optional<ModelBone> bone;
        if (isBoneSlot(entry) && world_.modelBones()) {
            const auto names = slotBoneNames(code_, *type, entry.bone);
            bone = jointOrMiddle(world_, *holder, slotJointNames(names.value_or(std::string())).front());
        }
        const SnapTarget point = routingSlotTarget(*holder, entry, bone).value_or(SnapTarget{holder->x, holder->y, holder->level, std::nullopt});
        if (lockedTileRefusal(world_, *held, point)) {
            return false;
        }
    }
    if (containerSlotRefusal(world_, type, *held, *holder, slot)) {
        return false;
    }
    const std::int32_t kind = type->containerSlotEntries[static_cast<std::size_t>(slot)].containerKind;
    return (kind < 5 || kind > 7) && !containerRefuses(*holder, object, slot);
}

void LotSimulation::runNamedTree(std::uint32_t guid, const std::string& name) {
    const std::int16_t id = world_.firstWithGuid(guid, false);
    SimObject* me = id != 0 ? world_.find(id) : nullptr;
    const ObjectType* type = me != nullptr ? code_.objectType(guid) : nullptr;
    if (const auto tree = type != nullptr ? code_.behaviorByName(type->group, name) : std::nullopt) {
        note(vm_.runOnce(*me, type->group, *tree), id);
    }
}

std::optional<std::array<std::int16_t, 3>> LotSimulation::askGlobalTree(const std::string& name, std::span<const std::int16_t> args) {
    constexpr std::size_t kGlobalSimObject = 0x2A;  // object definition field
    const auto tree = code_.behaviorByName(kGlobalGroup, name);
    const SimObject* runs = world_.nextAfter(0, [](const SimObject& o) { return o.definition.field(kGlobalSimObject) == 1; });
    SimObject* me = runs != nullptr ? world_.find(runs->id) : nullptr;
    return tree && me != nullptr ? askTree(*me, kGlobalGroup, *tree, 0, args) : std::nullopt;
}

std::optional<std::array<std::int16_t, 3>> LotSimulation::askObjectTree(std::int16_t id, const std::string& name, std::span<const std::int16_t> args) {
    SimObject* me = world_.find(id);
    const ObjectType* type = me != nullptr ? code_.objectType(me->definition.guid()) : nullptr;
    const auto tree = type != nullptr ? treeByName(*type, name) : std::nullopt;
    return tree ? askTree(*me, type->group, *tree, id, args) : std::nullopt;
}

std::optional<std::array<std::int16_t, 3>> LotSimulation::askTypeTree(std::int16_t id, std::uint32_t guid, const std::string& name,
                                                                       std::int16_t first) {
    SimObject* me = world_.find(id);
    const ObjectType* type = me != nullptr ? code_.objectType(guid) : nullptr;
    const auto tree = type != nullptr ? treeByName(*type, name) : std::nullopt;
    if (!tree) {
        return std::nullopt;
    }
    const std::uint32_t group = type->group;
    const std::int16_t before = std::exchange(me->thread.temps[0], first);
    const auto answer = askTree(*me, group, *tree, 0, {});
    if (SimObject* after = world_.find(id)) {
        after->thread.temps[0] = before;
    }
    return answer;
}

std::optional<std::uint16_t> LotSimulation::treeByName(const ObjectType& type, const std::string& name) {
    for (const std::uint32_t group : {type.group, code_.semiGlobalGroup(type.group), kGlobalGroup}) {
        if (const auto tree = code_.behaviorByName(group, name)) {
            return tree;
        }
    }
    return std::nullopt;
}

std::optional<std::array<std::int16_t, 3>> LotSimulation::askTree(SimObject& me, std::uint32_t codeOwner, std::uint16_t tree,
                                                                  std::int16_t stackObject, std::span<const std::int16_t> args) {
    const auto temps = me.thread.temps;
    const std::int16_t id = me.id;
    const RunResult r = vm_.runEvent(me, codeOwner, tree, stackObject, args);
    note(r, id);
    SimObject* after = world_.find(id);
    if (after == nullptr) {
        return std::nullopt;
    }
    const std::array<std::int16_t, 3> out{after->thread.temps[0], after->thread.temps[1], after->thread.temps[2]};
    after->thread.temps = temps;
    return r.outcome == Outcome::True ? std::optional(out) : std::nullopt;
}

void LotSimulation::runObjectFunction(std::int16_t id, std::uint16_t entry, std::span<const std::int16_t> args) {
    SimObject* me = world_.find(id);
    const ObjectType* type = me ? code_.objectType(me->definition.guid()) : nullptr;
    const auto* functions = type ? code_.objectFunctions(*type) : nullptr;
    if (functions == nullptr || entry >= functions->size() || (*functions)[entry].action == 0 ||
        !vm_.hasTree(type->group, (*functions)[entry].action)) {
        return;
    }
    note(vm_.runOnce(*me, type->group, (*functions)[entry].action, args), id);
}

std::optional<bool> LotSimulation::checkObjectFunction(std::int16_t id, std::uint16_t entry) {
    SimObject* me = world_.find(id);
    const ObjectType* type = me != nullptr ? code_.objectType(me->definition.guid()) : nullptr;
    const auto* functions = type != nullptr ? code_.objectFunctions(*type) : nullptr;
    if (functions == nullptr || entry >= functions->size() || (*functions)[entry].check == 0 || !vm_.hasTree(type->group, (*functions)[entry].check)) {
        return std::nullopt;
    }
    const RunResult r = vm_.runEvent(*me, type->group, (*functions)[entry].check, 0, {});
    note(r, id);
    return r.outcome == Outcome::True;
}

void LotSimulation::updateAfterRecolour(std::int16_t id) {
    constexpr std::uint16_t kUpdatedByDesignMode = 0x36;
    (void)runOwnFunction(id, kUpdatedByDesignMode, {});
}

bool LotSimulation::runOwnFunction(std::int16_t id, std::uint16_t entry, const std::array<std::int16_t, 4>& args, bool keepTemps) {
    SimObject* me = world_.find(id);
    const ObjectType* type = me != nullptr ? code_.objectType(me->definition.guid()) : nullptr;
    const auto* functions = type != nullptr ? code_.objectFunctions(*type) : nullptr;
    if (functions == nullptr || entry >= functions->size() || (*functions)[entry].action == 0 ||
        !vm_.hasTree(type->group, (*functions)[entry].action)) {
        return false;
    }
    note(vm_.runEvent(*me, type->group, (*functions)[entry].action, id, args, keepTemps), id);
    return true;
}

std::optional<std::int16_t> LotSimulation::modelType(std::int16_t id) {
    constexpr std::uint16_t kGetModelType = 0x30;
    const SimObject* me = world_.find(id);
    if (me == nullptr) {
        return std::nullopt;
    }
    const auto temps = me->thread.temps;
    if (!runOwnFunction(id, kGetModelType, {})) {
        return std::nullopt;
    }
    SimObject* after = world_.find(id);
    if (after == nullptr) {
        return std::nullopt;
    }
    const std::int16_t type = after->thread.temps[0];
    after->thread.temps = temps;
    return after->failedRun ? std::nullopt : std::optional(type);
}

void LotSimulation::setModelType(std::int16_t id, std::int16_t type) {
    constexpr std::uint16_t kSetModelByType = 0x2F;
    (void)runOwnFunction(id, kSetModelByType, {type, 0, 0, 0});
}

std::int32_t LotSimulation::stairRailingPrice() const {
    const auto* catalog = prices();
    return catalog != nullptr ? catalog->stairRailing : 0;
}

// The Sim reset, then the Sim's Cleanup function run there and then. The running interaction drops
// the interactions linked with it first, and what holds the Sim is reset too, so the bed it slept in
// is no longer in use.
void LotSimulation::restartSim(SimObject& sim, const ObjectType& type) {
    constexpr std::uint16_t kCleanup = 3;  // OBJf entry
    constexpr std::size_t kContainerField = 2;
    if (sim.running) {
        dropLinkedInteractions(world_, *sim.running, &sim, {});
    }
    SimObject* holder = sim.data[kContainerField] > 0 ? world_.find(sim.data[kContainerField]) : nullptr;
    const ObjectType* holderType = holder != nullptr && !holder->removed ? code_.objectType(holder->definition.guid()) : nullptr;
    if (holderType != nullptr) {
        const bool first = resettingSims_.insert(sim.id).second;
        resetLetGo(*holder, *holderType);
        if (first) {
            resettingSims_.erase(sim.id);
        }
    }
    if (vm_.isRunning(sim)) {
        sim.thread.routeEnd = ThreadState::RouteEnd::AtOnce;
    }
    resetSim(world_, sim, type, code_, vm_.rng,
             [this](SimObject& container, const SimObject& held, std::int16_t slot) { return containerRefuses(container, held.id, slot); });
    ++resets_;
    const auto* functions = code_.objectFunctions(type);
    if (functions != nullptr && kCleanup < functions->size() && (*functions)[kCleanup].action != 0 &&
        vm_.hasTree(type.group, (*functions)[kCleanup].action)) {
        note(vm_.runOnce(sim, type.group, (*functions)[kCleanup].action), sim.id);
    }
}

// A line in the log for each interaction a Sim starts, what a tester's Sim was doing before a problem.
void LotSimulation::logInteractionStart(const SimObject& sim, const QueuedInteraction& started) {
    auto& last = loggedStarts_[sim.id];
    if (last == std::pair{started.object, started.index} || loggedStartCount_ > kMaxLoggedStarts) {
        return;
    }
    last = {started.object, started.index};
    if (++loggedStartCount_ > kMaxLoggedStarts) {
        diag::info("simulation: no more interaction starts are logged for this lot");
        return;
    }
    const SimObject* object = world_.find(started.object);
    std::string name = object != nullptr ? interactionName(code_, *object, started.index) : "?";
    // A line a check tree offered goes by its own name.
    if (!started.name.empty() && started.name != name) {
        name = std::format("{}\" offered by \"{}", started.name, name);
    }
    const char* source = started.source == QueuedInteraction::Source::Player     ? "player"
                         : started.source == QueuedInteraction::Source::Autonomy ? "autonomy"
                                                                                 : "script";
    diag::info(std::format("simulation: Sim {} starts \"{}\" on {} {} ({}, tick {})", sim.id, name, object != nullptr ? object->definition.name : "?",
                           started.object, source, ticks_));
}

// Records a run that ended in a problem. An object that removed itself is not one: the game just
// stops its thread there.
void LotSimulation::note(const RunResult& r, std::int16_t object) {
    if (r.outcome == Outcome::True || r.outcome == Outcome::False || r.outcome == Outcome::Sleeping ||
        r.outcome == Outcome::MeRemoved) {
        return;
    }
    std::string why = outcomeName(r.outcome);
    why += r.reason.empty() ? "" : ": " + r.reason;
    why += r.detail.empty() ? "" : " (" + r.detail + ")";
    Stop& stop = stops_[why];
    if (stop.count++ == 0) {
        stop.first = r;
        stop.object = object;
        stop.tick = ticks_;
        // The first of each kind goes to the log too, with the tree and node it stopped in, at most
        // kMaxLoggedStops so a broken lot can't flood it.
        if (stops_.size() <= kMaxLoggedStops) {
            const auto bhav = code_.behavior(r.group, r.instance);
            diag::warning(std::format("simulation: object {} at tick {}: {}, in {} (0x{:08X} 0x{:04X}) at {}", object, ticks_, why,
                                      bhav ? bhav->name : std::string("?"), r.group, r.instance, r.pc));
            if (!r.calls.empty()) {
                diag::warning("simulation: the stack from the bottom: " + r.calls);
            }
        }
    }
}

bool LotSimulation::settleFailedRun(std::int16_t id) {
    SimObject* object = world_.find(id);
    if (object == nullptr || !object->failedRun) {
        return false;
    }
    RunResult failed;
    failed.outcome = Outcome::Error;
    failed.reason = "a tree run on it at once failed";
    const FailedRun run = std::move(*object->failedRun);
    object->failedRun.reset();
    failed.detail = run.why;
    failed.group = run.group;
    failed.instance = run.instance;
    failed.pc = run.line;
    note(failed, id);
    // The dialog names the error of the tree that failed on it.
    RunResult inner = failed;
    inner.reason = failed.detail;
    inner.detail.clear();
    if (!run.gap && holdForDialog(*object, inner)) {
        return true;
    }
    if (code_.objectType(object->definition.guid()) != nullptr) {
        resetFailed(id);
        return true;
    }
    world_.releaseUses(object->thread.frames);
    object->thread.frames.clear();
    object->runDepths.clear();
    return true;
}

// A Sim whose sight another Sim enters or leaves runs "CT - Visible People List Changed" with that
// Sim's id, 1 when it left and 1 when it left the lot or the storey. The tree makes it glance over.
void LotSimulation::noticePeople(SimObject& sim) {
    if (!sim.isPerson()) {
        return;
    }
    const std::int16_t id = sim.id;
    watchPeople(world_, sim, [&](const SightChange& change) {
        const auto tree = code_.treeNamed(sim.group, "CT - Visible People List Changed");
        if (tree) {
            const std::array<std::int16_t, 4> args{change.person, static_cast<std::int16_t>(change.left), static_cast<std::int16_t>(change.far), 0};
            note(vm_.runOnObjectNow(sim, sim.group, *tree, id, args), id);
        }
    });
}

// One object's turn in a tick: its thread runs until it waits.
void LotSimulation::stepObject(std::int16_t id) {
    if (settleFailedRun(id)) {
        return;
    }
    SimObject* object = world_.find(id);
    if (object == nullptr || !object->thread.isRunning()) {
        return;
    }
    object->inViewStale = true;
    // A thread that waits n ticks runs again on the n-th tick after: a Sleep of 1 goes on next tick.
    if (object->thread.sleepTicks > 0 && --object->thread.sleepTicks > 0) {
        if (countsWhileAsleep(*object)) {
            countTicksDown(*object);
        }
        motiveUpdate_.tick(*object, world_.lotTicks());
        noticePeople(*object);
        return;
    }
    const RunResult r = vm_.resume(*object);
    if (SimObject* ran = world_.findIncludingRemoved(id); ran != nullptr) {
        countTicksDown(*ran);
    }
    if (r.outcome != Outcome::Sleeping) {
        note(r, id);
    }
    if (r.outcome != Outcome::True && r.outcome != Outcome::False) {
        if (SimObject* ran = world_.find(id); ran != nullptr && !ran->removed) {
            motiveUpdate_.tick(*ran, world_.lotTicks());
        }
    }
    if (SimObject* ran = world_.find(id); ran != nullptr) {
        noticePeople(*ran);
    }
    // An object whose script fails is reset and starts over. With testingCheatsEnabled on, the game's errors
    // wait for the player's answer in its "Object Error" dialog instead.
    if (r.outcome == Outcome::True || r.outcome == Outcome::False || r.outcome == Outcome::Sleeping || r.outcome == Outcome::MeRemoved) {
        settleFailedRun(id);
        return;
    }
    SimObject* failed = world_.find(id);  // the run may have created or removed objects
    const ObjectType* type = failed != nullptr && !failed->removed ? code_.objectType(failed->definition.guid()) : nullptr;
    // Primitives we don't run yet are the engine's gaps, not the game's errors, so they never ask.
    if (type != nullptr && r.outcome != Outcome::Unsupported && holdForDialog(*failed, r)) {
        return;
    }
    if (type != nullptr) {
        resetFailed(id, r.inUse);
    }
}

void LotSimulation::tellSimsToForget(std::int16_t id) {
    // A copy, as a reset may add Sims.
    const std::vector<std::int16_t> sims = world_.personList();
    for (const std::int16_t simId : sims) {
        if (SimObject* other = simId != id ? world_.findIncludingRemoved(simId) : nullptr; other != nullptr && other->isPerson()) {
            forget(*other, id);
        }
    }
}

// The other Sims let go first, so nobody waits for a partner or object that has forgotten them.
void LotSimulation::resetFailed(std::int16_t id, std::span<const std::int16_t> inUse) {
    tellSimsToForget(id);
    SimObject* failed = world_.find(id);
    const ObjectType* type = failed != nullptr && !failed->removed ? code_.objectType(failed->definition.guid()) : nullptr;
    if (type != nullptr) {
        resetAfterFailure(*failed, *type, inUse);
    }
}

// Frees removed objects. What the lot saved for each of them is dropped first: a new object can be
// given the id and is made fresh.
// The game's delete first runs the object's On Delete (OBJf 0x31), on every part of a multi-tile
// object. A car asks for a trip's lot change from it once it has driven away.
// A deleted object runs Placement (OBJf 9) and Pickup (OBJf 10) again, then object data 0x19 and 0x3E become
// 0 and it runs Cleanup (OBJf 3), or Placement and Pickup once more without one. The parts of a multi-tile
// object run only Pickup and Cleanup, while the other parts are still there.
void LotSimulation::purgeRemoved() {
    constexpr std::uint16_t kCleanup = 3, kPlacement = 9, kPickup = 10, kOnDelete = 0x31;  // OBJf entries
    static constexpr std::size_t kLeadTile = 0x13;
    static constexpr std::array<std::size_t, 2> kResetFields{0x19, 0x3E};
    const auto run = [&](std::int16_t id, std::uint16_t entry, std::span<const std::int16_t> together = {}) {
        SimObject* o = world_.findIncludingRemoved(id);
        // An object kept for its archive runs only On Delete, once.
        const bool runs = o != nullptr && o->removed &&
                          (entry == kOnDelete ? !o->onDeleteRan && (!o->keptUntilUnload || o->keptForArchive) : !o->keptUntilUnload);
        const ObjectType* type = runs ? code_.objectType(o->definition.guid()) : nullptr;
        if (runs && entry == kOnDelete) {
            o->onDeleteRan = true;
        }
        const auto* functions = type != nullptr ? code_.objectFunctions(*type) : nullptr;
        if (functions == nullptr || entry >= functions->size() || (*functions)[entry].action == 0 || !vm_.hasTree(type->group, (*functions)[entry].action)) {
            return false;
        }
        // The object is still there while its delete runs these, so its trees can name it.
        const bool kept = o->keptUntilUnload;
        o->removed = false;
        o->keptUntilUnload = false;
        o->deleting = true;
        std::vector<SimObject*> others;
        for (const std::int16_t other : together) {
            if (SimObject* there = world_.findIncludingRemoved(other); there != nullptr && there->removed) {
                there->removed = false;
                there->deleting = true;
                others.push_back(there);
            }
        }
        world_.removedFlagChanged();
        // On Delete runs on the object's own stack and reads its temps, where a car keeps the lot it goes to.
        const std::uint16_t tree = (*functions)[entry].action;
        note(entry == kOnDelete ? vm_.runEvent(*o, type->group, tree, 0, {}, false) : vm_.runOnce(*o, type->group, tree), id);
        o->removed = true;
        o->keptUntilUnload = kept;
        o->deleting = false;
        for (SimObject* there : others) {
            there->removed = true;
            there->deleting = false;
        }
        world_.removedFlagChanged();
        return true;
    };
    for (const std::int16_t id : world_.takeNewlyKept()) {
        run(id, kOnDelete);
    }
    // What these resets delete in turn goes the same way. A broken mod's objects can delete each other
    // without end, so only so many rounds run.
    constexpr int kMostRounds = 8;
    std::unordered_set<std::int16_t> done;
    for (int round = 0; round < kMostRounds; ++round) {
        if (round > 0) {
            removeSlotContents(world_, vm_.resetSim);
        }
        std::vector<std::int16_t> going = world_.removedIds();
        std::erase_if(going, [&](std::int16_t id) { return done.contains(id); });
        if (going.empty()) {
            break;
        }
        if (round > 0) {
            forgetRemoved();
        }
        done.insert(going.begin(), going.end());
        for (const std::int16_t id : going) {
            run(id, kOnDelete);
        }
        std::unordered_set<std::int16_t> cleanedUp;
        const auto cleanUpParts = [&](std::int16_t lead) {
            if (!cleanedUp.insert(lead).second) {
                return;
            }
            std::vector<std::int16_t> parts;
            for (const std::int16_t id : going) {
                const SimObject* o = world_.findIncludingRemoved(id);
                if (o != nullptr && o->removed && !o->keptUntilUnload && o->definition.field(objd::field::kMultiTileMasterId) != 0 && o->data[kLeadTile] == lead) {
                    parts.push_back(id);
                }
            }
            for (const std::int16_t id : parts) {
                run(id, kPickup, parts);
            }
            for (const std::int16_t id : parts) {
                if (SimObject* o = world_.findIncludingRemoved(id)) {
                    std::ranges::for_each(kResetFields, [&](std::size_t field) { o->data[field] = 0; });
                    run(id, kCleanup, parts);
                }
            }
        };
        for (const std::int16_t id : going) {
            SimObject* o = world_.findIncludingRemoved(id);
            if (o != nullptr && o->definition.field(objd::field::kMultiTileMasterId) != 0) {
                cleanUpParts(o->data[kLeadTile]);
                continue;
            }
            run(id, kPlacement);
            run(id, kPickup);
            o = world_.findIncludingRemoved(id);
            if (o == nullptr || !o->removed || o->keptUntilUnload) {
                continue;
            }
            // A Sim's reset ends its scripts too. What it was using is let go of, or stays in use for good.
            if (o->isPerson() && resettingSims_.insert(id).second) {
                letGoOfUsed(*o, {}, !o->sparesOthersInUse);
                resettingSims_.erase(id);
            }
            for (const std::size_t field : kResetFields) {
                o->data[field] = 0;
            }
            if (!run(id, kCleanup)) {
                run(id, kPlacement);
                run(id, kPickup);
            }
        }
    }
    for (const std::int16_t id : world_.removedIds()) {
        const auto key = static_cast<std::uint32_t>(id);
        objectModels_.erase(key);
        savedGuids_.erase(key);
        savedJoints_.erase(key);
        madeAsLoaded_.erase(id);
        if (routeWorld_) {
            routeWorld_->forgetModel(key);
        }
    }
    world_.purge();
}

void LotSimulation::freeRemoved() {
    removeSlotContents(world_, vm_.resetSim);
    forgetRemoved();
    purgeRemoved();
}

// Before removed objects are freed, every Sim forgets each of them, as the game's delete tells them.
void LotSimulation::forgetRemoved() {
    const std::vector<std::int16_t> removed = world_.removedIds();
    if (removed.empty()) {
        return;
    }
    // A copy, as a reset may add Sims.
    const std::vector<std::int16_t> sims = world_.personList();
    for (const std::int16_t gone : removed) {
        for (const std::int16_t id : sims) {
            if (SimObject* sim = world_.find(id); sim != nullptr && sim->isPerson() && sim->id != gone) {
                std::erase(sim->peopleInSight, gone);
                forget(*sim, gone);
            }
        }
    }
}

void LotSimulation::forget(SimObject& sim, std::int16_t removed) {
    if (!forgetObject(sim, removed)) {
        return;
    }
    const SimObject* gone = world_.findIncludingRemoved(removed);
    const std::int16_t id = sim.id;
    if (const ObjectType* type = code_.objectType(sim.definition.guid())) {
        resetAfterFailure(sim, *type, {}, gone == nullptr || !gone->sparesOthersInUse);
    }
    if (SimObject* after = world_.findIncludingRemoved(id)) {
        forgetInterrupted(*after, removed);
    }
}

bool LotSimulation::holdForDialog(const SimObject& object, const RunResult& r) {
    // Far more than a player answers. Past it the errors reset the objects as with the cheat off.
    constexpr std::size_t kMaxHeldErrors = 16;
    if (!world_.testingCheats || objectErrors_.size() >= kMaxHeldErrors) {
        return false;
    }
    // One question for an object at a time.
    if (std::ranges::any_of(objectErrors_, [&](const ObjectError& e) { return e.object == object.id; })) {
        return true;
    }
    std::string text = r.outcome == Outcome::StepLimit ? "Too many iterations." : r.reason;
    if (r.outcome != Outcome::StepLimit && !r.detail.empty()) {
        text += " " + r.detail;
    }
    objectErrors_.push_back({object.id, ticks_, std::move(text), r});
    return true;
}

void LotSimulation::answerObjectError(ErrorAnswer answer) {
    if (objectErrors_.empty()) {
        return;
    }
    const ObjectError error = objectErrors_.front();
    objectErrors_.pop_front();
    SimObject* object = world_.find(error.object);
    if (object == nullptr) {
        return;
    }
    if (answer == ErrorAnswer::Delete) {
        world_.remove(*object);
    } else if (answer == ErrorAnswer::Reset) {
        resetFailed(error.object, error.run.inUse);
    }
}

void LotSimulation::resetLetGo(SimObject& object, const ObjectType& type) {
    if (vm_.inNestedRun(object)) {
        object.thread.resetWaits = true;
        return;
    }
    resetAfterFailure(object, type);
}

void LotSimulation::letGoOfUsed(SimObject& sim, std::span<const std::int16_t> inUse, bool resetUsed) {
    std::vector<std::int16_t> used(inUse.begin(), inUse.end());
    for (auto f = sim.thread.frames.rbegin(); f != sim.thread.frames.rend(); ++f) {
        if (f->inUseList && f->runningOnId != sim.id && std::ranges::find(used, f->runningOnId) == used.end()) {
            used.push_back(f->runningOnId);
        }
    }
    vm_.dropFrames(sim);
    if (!resetUsed) {
        return;
    }
    // Each of them is reset as the Sim lets go of it: every other Sim forgets it, then it gets the
    // reset an error gives it. A broken object a Sim was using shows its own error this way.
    for (const std::int16_t id : used) {
        SimObject* object = world_.find(id);
        const ObjectType* type = object != nullptr ? code_.objectType(object->definition.guid()) : nullptr;
        if (type == nullptr) {
            continue;
        }
        tellSimsToForget(id);
        if (SimObject* again = world_.find(id); again != nullptr && !again->removed) {
            resetLetGo(*again, *type);
        }
    }
}

// The game's reset after a script error. An object with a Cleanup function runs it and starts Main
// again with its data kept. One without gets a new object's reset, and so do all parts of its
// multi-tile object.
void LotSimulation::resetAfterFailure(SimObject& object, const ObjectType& type, std::span<const std::int16_t> inUse, bool resetUsed) {
    constexpr std::uint16_t kInit = 0, kCleanup = 3;  // OBJf entries
    if (object.isPerson()) {
        // A Sim already being reset is left alone, as the game guards its reset against itself.
        if (resettingSims_.contains(object.id)) {
            return;
        }
        resettingSims_.insert(object.id);
        letGoOfUsed(object, inUse, resetUsed);
        if (SimObject* me = world_.find(object.id)) {
            restartSim(*me, type);
        }
        resettingSims_.erase(object.id);
        return;
    }
    vm_.dropFrames(object);
    ++resets_;
    const std::int16_t id = object.id;
    auto treeOf = [&](const ObjectType& t, std::uint16_t entry) -> std::uint16_t {
        const auto* functions = code_.objectFunctions(t);
        return functions != nullptr && entry < functions->size() ? (*functions)[entry].action : 0;
    };
    // Cleanup and Init run to their end at once. One that waits is the object's own error, as the
    // game's error 0x451 is, so it is reset again or asks next.
    auto runAtOnce = [&](SimObject& on, const ObjectType& t, std::uint16_t entryTree) {
        if (!vm_.hasTree(t.group, entryTree)) {
            return;
        }
        const std::int16_t onId = on.id;
        if (const RunResult r = vm_.runOnce(on, t.group, entryTree); r.outcome != Outcome::Sleeping) {
            note(r, onId);
        }
    };
    if (const std::uint16_t cleanup = treeOf(type, kCleanup); cleanup != 0) {
        // The object is free again: its lockout and use count are 0 and it isn't marked in use.
        constexpr std::size_t kFlagsField = 0x08, kLockoutField = 0x19, kUseCountField = 0x3E;
        constexpr std::int16_t kInUseFlag = 0x20;
        object.data[kLockoutField] = 0;
        object.data[kUseCountField] = 0;
        runAtOnce(object, type, cleanup);
        if (SimObject* me = world_.find(id); me != nullptr && !me->removed) {
            me->data[kFlagsField] = static_cast<std::int16_t>(me->data[kFlagsField] & ~kInUseFlag);
            me->data[kUseCountField] = 0;
            restartMain(*me, type, code_);
        }
        return;
    }
    // A multi-tile object starts over as a whole: every part is reset before any runs Init.
    std::vector<std::int16_t> ids{id};
    if (isMultiTilePart(type)) {
        ids.clear();
        for (SimObject* part : partsOnLot(world_, code_, object)) {
            if (part->id != id) {
                vm_.dropFrames(*part);
            }
            ids.push_back(part->id);
        }
    }
    const auto forEach = [&](const auto& action) {
        for (const std::int16_t each : ids) {
            SimObject* me = world_.find(each);
            if (const ObjectType* t = me != nullptr && !me->removed ? code_.objectType(me->definition.guid()) : nullptr) {
                action(*me, *t);
            }
        }
    };
    forEach([&](SimObject& me, const ObjectType& t) { resetObject(me, t, code_); });
    forEach([&](SimObject& me, const ObjectType& t) {
        const std::int16_t meId = me.id;
        if (const std::uint16_t init = treeOf(t, kInit); init != 0) {
            runAtOnce(me, t, init);
        }
        if (SimObject* again = world_.find(meId); again != nullptr && !again->removed) {
            finishSingleTileReset(*again, t);
        }
    });
}

// The object's timers count down after its turn, as the game's scheduler runs them. One that runs
// out runs its tree at once on top of whatever the object is doing.
void LotSimulation::runTimers(std::int16_t id) {
    SimObject* owner = world_.find(id);
    if (owner == nullptr || owner->removed || owner->timers.empty()) {
        return;
    }
    const ObjectType* type = code_.objectType(owner->definition.guid());
    // Timers a fired tree sets wait for the next tick, as the game counts them before the loop. The
    // tree may also remove timers, so each is looked up again by its id.
    std::vector<std::uint16_t> ids;
    for (const auto& t : owner->timers) {
        ids.push_back(t.id);
    }
    for (const std::uint16_t timerId : ids) {
        auto& timers = owner->timers;
        const auto byId = [&timers](std::uint16_t wanted) {
            return std::find_if(timers.begin(), timers.end(), [&](const ObjectTimer& t) { return t.id == wanted; });
        };
        const auto timer = byId(timerId);
        if (timer == timers.end() || --timer->countdown >= 1) {
            continue;
        }
        const ObjectTimer fired = *timer;
        bool again = false;
        if (type != nullptr) {
            const RunResult r = vm_.runEvent(*owner, type->group, fired.tree, fired.setter, fired.args);
            note(r, id);
            again = r.outcome == Outcome::True;
        }
        owner = world_.find(id);  // the tree may have removed objects, this one too
        if (owner == nullptr || owner->removed) {
            return;
        }
        auto& after = owner->timers;
        const auto at = std::find_if(after.begin(), after.end(), [&](const ObjectTimer& t) { return t.id == fired.id; });
        if (at == after.end()) {
            continue;  // the tree removed it itself
        }
        if ((fired.flags & ObjectTimer::kRepeats) != 0 && again) {
            at->countdown = fired.interval;
        } else {
            after.erase(at);
        }
    }
}

void LotSimulation::updateStepOvers() {
    for (const std::int16_t id : world_.takeStepOverChanges()) {
        if (SimObject* o = world_.find(id)) {
            updateStepOver(world_, code_, vm_, *o);
        }
    }
}

void LotSimulation::tick() {
    diag::Timer timer("simulation tick");
    deliverPosted();
    world_.advanceClock(kNormalTickMs);
    // Kept between ticks so it reuses its storage.
    thread_local std::vector<std::int16_t> ids;
    ids.clear();
    world_.nextAfter(0, [&](const SimObject& o) {
        ids.push_back(o.id);
        return false;
    });
    for (const std::int16_t id : ids) {
        tellOverlayEvents(world_, vm_, id, [&](const RunResult& r) { note(r, id); }, world_.clockMs());
        tellAnimateSimEvents(world_, vm_, id, [&](const RunResult& r) { note(r, id); }, world_.clockMs());
        if (SimObject* o = world_.find(id); o != nullptr && !o->leftReaches.empty()) {
            note(vm_.finishLeftReaches(*o), id);
        }
        // Nothing hurries a cutscene's actors, so they keep up with its camera.
        if (SimObject* o = world_.find(id); o != nullptr && !(world_.cutscene() && world_.cutscene()->has(id))) {
            hurryAnimations(*o, world_.clockMs());
        }
    }
    stepCutscene(world_, world_.clockMs());
    // Ids run in order up to the highest one held as the pass starts. An object made during the pass
    // runs in it when it takes a free id after the one running.
    const std::int16_t last = world_.highestId();
    for (int i = 1; i <= last; ++i) {
        const auto id = static_cast<std::int16_t>(i);
        if (const SimObject* o = world_.findIncludingRemoved(id); o == nullptr || isSwitchedOff(*o)) {
            continue;
        }
        // The destinations a Sim made to make way go once nothing uses them, checked as its tick
        // starts, before its scripts run. All of them go once the Sim is gone.
        if (SimObject* o = world_.find(id); o != nullptr && !o->destinations.empty()) {
            cleanUpDestinations(world_, *o, false);
        }
        stepObject(id);
        runTimers(id);
        checkRooms();
        if (SimObject* o = world_.findIncludingRemoved(id); o != nullptr && o->removed && !o->destinations.empty()) {
            cleanUpDestinations(world_, *o, true);
        }
    }
    if (std::int16_t& busy = vm_.globals[global::kCameraBusy]; busy > 0) {
        --busy;
    }
    cameraStarted_ = std::exchange(vm_.globals[global::kCameraStarted], std::int16_t{0}) != 0;
    const std::int16_t hour = vm_.globals[global::kHour], minute = vm_.globals[global::kMinute];
    bool midnight = false;
    advanceClock(vm_.globals, [&] {
        dayPassed();
        midnight = true;
    });
    if (vm_.globals[global::kMinute] != minute) {
        countOutingMinute();
    }
    if (vm_.globals[global::kHour] != hour) {
        countCollegeHour();
        countBusinessHour(world_, vm_.globals, midnight);
    }
    if (midnight) {
        if (world_.householdBudget) {
            world_.householdBudget->startDay();
        }
        valueObjects();
    }
    updateStepOvers();
    freeRemoved();
    keepSelection(world_, code_, vm_.globals);
    markShownNames(world_, vm_.globals);
    stepWants({world_, code_, vm_, installedPacks_});
    if (world_.takeShowLot()) {
        askedToShow_ = true;
        world_.arriveOnLot(inVacationPlace(vm_.globals));
        startLotShownScripts();
    }
    world_.countTick();
    ++ticks_;
}

void LotSimulation::startLotShownScripts() {
    (void)askGlobalTree("CT - Move In Cinematic - Prep", {});
    (void)askGlobalTree("CT - Move In Cinematic", {});
}

void LotSimulation::dayPassed() {
    // A hotel's furniture keeps its value.
    constexpr std::uint8_t kHotel = 5;
    const bool keepsValue = world_.lotType() == kHotel;
    constexpr std::size_t kVacationDaysLeft = 0xC8, kNeighborId = 0x1F;
    constexpr std::int16_t kFewestDays = -10;
    const bool vacation = inVacationPlace(vm_.globals);
    world_.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](SimObject& o) {
        if (vacation && o.isPerson() && o.personData[kVacationDaysLeft] > kFewestDays) {
            --o.personData[kVacationDaysLeft];
        }
        passDay(o, code_, vm_.globals, keepsValue);
        if (o.isPerson() && o.personData[kNeighborId] > 0) {
            if (Inventory* inventory = world_.inventory(InventoryKind::Neighbor, o.personData[kNeighborId])) {
                dropFadedMemories(*inventory);
                fadeMemories(*inventory);
            }
            updateMemoryScore(o);
        }
        return false;
    });
}

void LotSimulation::updateMemoryScore(SimObject& sim) {
    constexpr std::size_t kAspiration = 0x2E, kMemoryScore = 0x36, kNeighborId = 0x1F;
    if (sim.personData[kNeighborId] <= 0) {
        return;
    }
    if (const Inventory* inventory = world_.inventory(InventoryKind::Neighbor, sim.personData[kNeighborId])) {
        sim.personData[kMemoryScore] = memoryScore(*inventory, sim.personData[kAspiration]);
    }
}

void LotSimulation::runOnEveryObject(std::uint16_t entry) {
    std::vector<std::int16_t> ids;
    world_.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& o) {
        ids.push_back(o.id);
        return false;
    });
    for (const std::int16_t id : ids) {
        runObjectFunction(id, entry);
    }
}

void LotSimulation::setMode(Mode mode) {
    if (mode == mode_) {
        return;
    }
    // Both run before the mode globals change, so scripts see the mode being left.
    constexpr std::uint16_t kStartLiveMode = 0x21, kStopLiveMode = 0x22;  // OBJf entries
    const auto live = [](Mode m) { return m == Mode::Live || m == Mode::CreateASim; };
    if (live(mode_)) {
        runOnEveryObject(kStopLiveMode);
        vm_.sendMessage(message::kLiveModeChanged, {0, 0, 0, 0});
    }
    if (live(mode)) {
        runOnEveryObject(kStartLiveMode);
        vm_.sendMessage(message::kLiveModeChanged, {1, 0, 0, 0});
    }
    mode_ = mode;
    world_.setLoadingLot(false);
    writeMode();
    world_.postMessage(message::kScreenModeSet, {vm_.globals.at(global::kScreenMode), 0, 0, 0});
}

void LotSimulation::showLoadingScreen() {
    setMode(Mode::Loading);
    freeRemoved();
}

void LotSimulation::tellSaving(std::uint32_t flags, std::uint32_t screen) {
    vm_.sendMessage(message::kGameSaving, {static_cast<std::int16_t>(flags), static_cast<std::int16_t>(screen), 0, 0});
    freeRemoved();
}

// A message posted by one of the trees run here waits for the next time.
void LotSimulation::deliverPosted() {
    for (const auto& [message, values] : world_.takePostedMessages()) {
        vm_.sendMessage(message, values);
    }
}

void LotSimulation::writeMode() {
    struct Pair {
        std::int16_t scripts, screen;
    };
    const Pair pair = mode_ == Mode::Live         ? Pair{0, 2}
                      : mode_ == Mode::Buy        ? Pair{2, 3}
                      : mode_ == Mode::Build      ? Pair{1, 4}
                      : mode_ == Mode::Options    ? Pair{3, 6}
                      : mode_ == Mode::Rewards    ? Pair{2, 11}
                      : mode_ == Mode::CreateASim ? Pair{0, 1}
                                                  : Pair{3, 0};
    vm_.globals.at(global::kMode) = pair.scripts;
    vm_.globals.at(global::kScreenMode) = pair.screen;
}

void LotSimulation::setLiveTool(bool on) {
    if (on && liveToolDestination_ == 0) {
        if (const SimObject* made = vm_.create(destination::kGoHere)) {
            liveToolDestination_ = made->id;
        }
    } else if (!on && liveToolDestination_ != 0) {
        // A script may have deleted the destination and its id gone to a new object.
        if (SimObject* held = world_.find(liveToolDestination_); held != nullptr && held->definition.guid() == destination::kGoHere) {
            world_.remove(*held);
        }
        liveToolDestination_ = 0;
    }
}

void LotSimulation::pausedPass() {
    deliverPosted();
    const std::int16_t last = world_.highestId();
    for (int i = 1; i <= last; ++i) {
        const auto id = static_cast<std::int16_t>(i);
        SimObject* o = world_.find(id);
        if (o == nullptr || !o->runsWhilePaused || isSwitchedOff(*o)) {
            continue;
        }
        // Its make-way destinations are kept up as in a tick (the game runs the same tick here).
        if (!o->destinations.empty()) {
            cleanUpDestinations(world_, *o, false);
        }
        stepObject(id);
        runTimers(id);
        checkRooms();
        if (SimObject* after = world_.findIncludingRemoved(id); after != nullptr && after->removed && !after->destinations.empty()) {
            cleanUpDestinations(world_, *after, true);
        }
    }
    updateStepOvers();
    freeRemoved();
    stepWants({world_, code_, vm_, installedPacks_}, true);
}

void LotSimulation::tellAnimationEvents(double nowMs) {
    // Kept between calls so it reuses its storage.
    thread_local std::vector<std::int16_t> ids;
    ids.clear();
    world_.nextAfter(0, [&](const SimObject& o) {
        ids.push_back(o.id);
        return false;
    });
    for (const std::int16_t id : ids) {
        tellOverlayEvents(world_, vm_, id, [&](const RunResult& r) { note(r, id); }, nowMs, false);
        tellAnimateSimEvents(world_, vm_, id, [&](const RunResult& r) { note(r, id); }, nowMs);
    }
}

void LotSimulation::tellLookStates(std::int16_t id, std::span<const LookController::Change> changes) {
    ts2::sim::tellLookStates(world_, vm_, id, changes, [&](const RunResult& r) { note(r, id); });
    if (SimObject* o = world_.find(id)) {
        noteLook(*o);
    }
}

void LotSimulation::markOnScreen(std::span<const std::int16_t> objects) {
    constexpr std::size_t kOnScreenMinute = 102, kDisableFlags = 0x38;
    const auto& g = vm_.globals;
    const auto minute = static_cast<std::int16_t>(g[global::kHour] * 60 + g[global::kMinute] + 1);
    for (const std::int16_t id : objects) {
        if (SimObject* o = world_.find(id); o != nullptr && o->isPerson() && o->data[kDisableFlags] == 0) {
            o->data[kOnScreenMinute] = minute;
        }
    }
}

} // namespace ts2::sim
