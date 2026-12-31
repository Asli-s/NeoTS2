#include "sim/hood_objects.hpp"

#include "content/install.hpp"
#include "content/neighborhood.hpp"
#include "content/resource_index.hpp"
#include "diag/log.hpp"
#include "formats/dbpf.hpp"
#include "formats/fami.hpp"
#include "formats/ngbh.hpp"
#include "formats/objd.hpp"
#include "formats/sdsc.hpp"
#include "sim/clock.hpp"
#include "sim/hood_save_detail.hpp"
#include "sim/index_code_source.hpp"
#include "sim/inventory.hpp"
#include "sim/lot_simulation.hpp"
#include "sim/lot_world.hpp"
#include "sim/lua_runtime.hpp"
#include "sim/vm.hpp"
#include "sim/world.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <span>
#include <stdexcept>
#include <utility>

namespace ts2::sim {

namespace {

// The first is noted on a Sim, the others on the neighborhood.
constexpr std::uint32_t kHobbyToken = 0x33F6E0FB, kBadgesToken = 0xF0A9D3DD, kBestFriendsToken = 0x1438C1DF;
constexpr std::array<std::uint32_t, 9> kBadges{0x505FDC28, 0x705FDC8F, 0x905FDBB5, 0x505FDBC6, 0xB05FDC1B,
                                               0x105FDC52, 0xD05FDB91, 0xF3D9B8DA, 0xD3DB2A27};

// Favorite hobbies, best friends without FreeTime, and townies' badges.
constexpr std::array<std::uint32_t, 3> kTypes{0x13F6D543, 0xF5125A55, 0xF0AB567B};

bool holds(const std::vector<xobj::Token>& tokens, std::uint32_t guid) {
    return std::ranges::any_of(tokens, [guid](const xobj::Token& token) { return token.guid == guid; });
}

bool holds(const ngbh::Inventory& inventory, std::uint32_t guid) {
    return holds(inventory.counted, guid) || holds(inventory.singular, guid);
}

bool same(const std::vector<xobj::Token>& a, const std::vector<xobj::Token>& b) {
    return std::ranges::equal(a, b, [](const xobj::Token& x, const xobj::Token& y) {
        return x.guid == y.guid && x.flags == y.flags && x.value1 == y.value1 && x.value2 == y.value2 && x.value3 == y.value3 &&
               x.properties == y.properties;
    });
}

struct SavedSims {
    std::optional<ngbh::Neighborhood> record;
    std::vector<sdsc::SimDescription> sims;
    std::map<std::uint32_t, std::uint32_t> families;  // by the Sim's GUID
};

SavedSims readSims(dbpf::Package& main) {
    SavedSims out;
    for (const dbpf::IndexEntry& entry : main.entries()) {
        const std::uint32_t type = entry.key.type;
        if (type != ngbh::kType && type != sdsc::kType && type != fami::kType) {
            continue;
        }
        try {
            const std::vector<std::uint8_t> body = main.read(entry);
            if (type == ngbh::kType) {
                out.record = ngbh::parse(body);
            } else if (type == sdsc::kType) {
                out.sims.push_back(sdsc::parse(body));
                out.sims.back().neighborId = static_cast<std::int16_t>(entry.key.instance);
            } else {
                for (const std::uint32_t guid : fami::parse(body).members) {
                    std::uint32_t& family = out.families[guid];
                    family = std::max(family, entry.key.instance);
                }
            }
        } catch (const std::exception& ex) {
            diag::warnOnce(std::format("neighborhood objects: record 0x{:08X} {} can't be read: {}", type, entry.key.instance, ex.what()));
        }
    }
    return out;
}

bool isHuman(const sdsc::SimDescription& sim) {
    constexpr std::size_t kSpecies = 0xBA;  // 0 for a human
    return sim.personData.size() <= kSpecies || sim.personData[kSpecies] == 0;
}

struct ChangedInventory {
    InventoryKind kind = InventoryKind::Global;
    std::int16_t id = 0;
    const Inventory* now = nullptr;
    ngbh::Inventory before;
};

std::vector<ChangedInventory> changedInventories(const World& world) {
    std::vector<ChangedInventory> out;
    const SavedNeighborhood* hood = world.savedNeighborhood();
    const ngbh::Neighborhood* record = hood != nullptr ? hood->record.get() : nullptr;
    for (const auto& [key, inventory] : world.usedInventories()) {
        const auto [kind, id] = key;
        const bool sims = kind == InventoryKind::Neighbor && id > 0 && id <= std::numeric_limits<std::int16_t>::max();
        if (!sims && kind != InventoryKind::Global) {
            continue;
        }
        ngbh::Inventory before;
        if (record != nullptr && !sims) {
            before = record->global;
        } else if (record != nullptr) {
            if (const auto saved = record->neighbors.find(id); saved != record->neighbors.end()) {
                before = saved->second;
            }
        }
        const ngbh::Inventory now = toSavedInventory(inventory);
        if (!same(now.counted, before.counted) || !same(now.singular, before.singular)) {
            out.push_back({kind, static_cast<std::int16_t>(id), &inventory, std::move(before)});
        }
    }
    return out;
}

bool gained(const ChangedInventory& change, std::span<const std::uint32_t> guids) {
    const ngbh::Inventory now = toSavedInventory(*change.now);
    return std::ranges::any_of(guids, [&](std::uint32_t guid) { return holds(now, guid) && !holds(change.before, guid); });
}

void countGiven(const World& world, HoodObjectsRun& run) {
    static constexpr std::array<std::uint32_t, 1> kHobby{kHobbyToken};
    for (const ChangedInventory& change : changedInventories(world)) {
        if (change.kind == InventoryKind::Neighbor) {
            run.favoriteHobbies += gained(change, kHobby) ? 1 : 0;
            run.badges += gained(change, kBadges) ? 1 : 0;
        }
    }
    for (const auto& [id, tables] : world.neighborDataTablesInUse()) {
        run.bestFriends += world.neighborDataTablesChanged(id) ? 1 : 0;
    }
}

bool runsInNeighborhood(const ObjectType& type) {
    constexpr std::uint16_t kGlobalType = 7, kNeighborhoodView = 2;
    constexpr std::size_t kMadeOnLoadField = 0x2A;
    return type.definition.field(objd::field::kType) == kGlobalType && (type.definition.field(kMadeOnLoadField) & kNeighborhoodView) != 0 &&
           std::ranges::find(kTypes, type.definition.guid()) != kTypes.end();
}

void takeChanges(sdsc::Record& record, const World& world, const SavedNeighbor& saved, std::int16_t id) {
    for (std::size_t i = 0; i < record.personData.size(); ++i) {
        const std::int16_t now = world.neighborPersonValue(id, i);
        if (now != (i < saved.personData.size() ? saved.personData[i] : 0)) {
            record.personData[i] = now;
        }
    }
}

// `waiting` keeps the Sims whose description could not be written.
int writeDescriptions(dbpf::PackageImage& main, const World& world, std::set<std::int16_t>& waiting) {
    int written = 0;
    for (dbpf::StoredResource& resource : main.resources) {
        const auto id = static_cast<std::int16_t>(resource.key.instance);
        const SavedNeighbor* saved = world.neighbor(id);
        if (resource.key.type != sdsc::kType || !waiting.contains(id) || saved == nullptr) {
            continue;
        }
        std::optional<sdsc::Record> record = sdsc::readUpgradedRecord(hoodsave::bodyOf(resource));
        if (!record) {
            continue;
        }
        takeChanges(*record, world, *saved, id);
        resource = dbpf::storeResource(resource.key, sdsc::writeRecord(*record));
        waiting.erase(id);
        ++written;
    }
    return written;
}

int putInventories(ngbh::Record& record, const World& world, const std::set<std::int16_t>& leftOut) {
    int written = 0;
    for (const ChangedInventory& change : changedInventories(world)) {
        if (change.kind == InventoryKind::Global) {
            record.global.counted = toSavedTokens(change.now->counted);
            record.global.singular = toSavedTokens(change.now->singular);
        } else if (leftOut.contains(change.id)) {
            continue;
        } else {
            hoodsave::putInventory(record.neighbors, change.id, *change.now);
        }
        ++written;
    }
    return written;
}

dbpf::PackageImage readPackage(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("the neighborhood's package can't be opened");
    }
    return dbpf::readImage(std::vector<std::uint8_t>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()));
}

void setViewGlobals(Vm& vm, const std::filesystem::path& install, const std::filesystem::path& opened) {
    constexpr std::size_t kCurrentHouse = 0x0A, kNeighborhood = 0x28, kNeighborhoodType = 0x36;
    vm.globals[kCurrentHouse] = -1;
    if (const auto identity = content::neighborhoodIdentity(opened)) {
        vm.globals[kNeighborhood] = static_cast<std::int16_t>(identity->id);
        vm.globals[kNeighborhoodType] = static_cast<std::int16_t>(identity->type);
    }
    setGameEdition(vm.globals, content::installedPacksMask(content::findProducts(install)));
}

} // namespace

bool HoodObjectsDue::within(const HoodObjectsDue& other) const {
    return (!badges || other.badges) && (!bestFriends || other.bestFriends) && std::ranges::includes(other.withoutHobby, withoutHobby);
}

HoodObjectsDue hoodObjectsDue(dbpf::Package& main) {
    const SavedSims saved = readSims(main);
    HoodObjectsDue due;
    if (!saved.record) {
        return due;
    }
    due.badges = !holds(saved.record->global, kBadgesToken);
    due.bestFriends = !holds(saved.record->global, kBestFriendsToken);
    for (const sdsc::SimDescription& sim : saved.sims) {
        const auto family = saved.families.find(sim.guid);
        // Scripts read the family as a signed 16-bit number.
        if (!isHuman(sim) || family == saved.families.end() || static_cast<std::int16_t>(family->second) <= 0) {
            continue;
        }
        const auto inventory = saved.record->neighbors.find(sim.neighborId);
        if (inventory == saved.record->neighbors.end() || !holds(inventory->second, kHobbyToken)) {
            due.withoutHobby.insert(sim.neighborId);
        }
    }
    return due;
}

HoodObjectsRun runHoodObjects(World& world, CodeSource& code, Vm& vm) {
    HoodObjectsRun run;
    std::set<std::uint32_t> made;
    for (const std::uint32_t guid : code.objectDefinitionGuids()) {
        const ObjectType* type = code.objectType(guid);
        if (type == nullptr || !runsInNeighborhood(*type) || !made.insert(guid).second) {
            continue;
        }
        const LuaRuntime* scripts = world.scripts();
        const std::size_t errors = scripts != nullptr ? scripts->scriptErrors : 0;
        const std::string name = type->definition.name;
        const SimObject* object = vm.create(guid, true);
        ++run.objects;
        if (object != nullptr && object->failedRun) {
            const FailedRun& failed = *object->failedRun;
            run.problems.push_back(std::format("{} (0x{:08X}): {}, in 0x{:08X} 0x{:04X} at {}", name, guid, failed.why, failed.group, failed.instance, failed.line));
        }
        if (scripts != nullptr && scripts->scriptErrors > errors) {
            run.problems.push_back(std::format("{} (0x{:08X}): script error in {}", name, guid, scripts->lastScriptError));
        }
    }
    countGiven(world, run);
    return run;
}

int writeHoodObjects(dbpf::PackageImage& main, const World& world) {
    const auto tokens = std::ranges::find_if(main.resources, [](const dbpf::StoredResource& r) { return r.key.type == ngbh::kType; });
    std::optional<ngbh::Record> record = tokens != main.resources.end() ? ngbh::readAnyRecord(hoodsave::bodyOf(*tokens)) : std::nullopt;
    if (!record || world.neighbors() == nullptr) {
        return 0;
    }
    std::set<std::int16_t> unwritten;
    for (const std::int16_t id : *world.neighbors()) {
        if (world.neighborPersonDataChanged(id)) {
            unwritten.insert(id);
        }
    }
    int written = writeDescriptions(main, world, unwritten);
    if (const int inventories = putInventories(*record, world, unwritten); inventories > 0) {
        *tokens = dbpf::storeResource(tokens->key, ngbh::writeRecord(*record));
        written += inventories;
    }
    return written + hoodsave::saveNeighborDataTables(main, world, unwritten).first;
}

std::optional<dbpf::PackageImage> openHoodObjects(const std::filesystem::path& install, const std::filesystem::path& opened, std::uint32_t seed,
                                                  HoodObjectsRun& run) {
    const std::filesystem::path main = content::neighborhoodPackage(opened.parent_path());
    content::ResourceIndex index = loadGameCode(install, main.parent_path());
    IndexCodeSource code(index);
    code.setDefinitionPackages(definitionPackages(index, install), definitionRanks(index));
    code.setTypePackages(objectTypePackages(index, install));
    code.setOverridePackages(overridePackagesOf(index, install));
    World world;
    std::shared_ptr<LuaRuntime> scripts = loadGameScripts(install, code);
    if (!scripts) {
        return std::nullopt;
    }
    world.setScripts(std::move(scripts));
    world.setNeighborhood(savedNeighborhood(content::loadNeighborhood(main), code));
    Vm vm(code, {}, &world);
    vm.rng.seed(seed);
    setViewGlobals(vm, install, opened);
    run = runHoodObjects(world, code, vm);
    dbpf::PackageImage image = readPackage(main);
    return writeHoodObjects(image, world) > 0 ? std::optional(std::move(image)) : std::nullopt;
}

} // namespace ts2::sim
