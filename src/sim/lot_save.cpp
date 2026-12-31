#include "sim/lot_save.hpp"

#include "formats/datatables.hpp"
#include "formats/lot_records.hpp"
#include "formats/objd.hpp"
#include "formats/qfs.hpp"
#include "formats/resource_types.hpp"
#include "formats/srel.hpp"

#include "sim/data_tables.hpp"
#include "sim/lot_save_detail.hpp"
#include "sim/lot_simulation.hpp"
#include "sim/selection.hpp"
#include "sim/simulator_ids.hpp"
#include "sim/type_signature.hpp"
#include "sim/want_refill.hpp"
#include "sim/world.hpp"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ts2::sim {

using namespace lot_save_detail;

simi::Record simulatorRecord(const simi::Record& loaded, std::span<const std::int16_t> globals, std::uint32_t tickRandomState,
                             std::int64_t ticks, const std::optional<LotValueParts>& value, const std::optional<simi::Budget>& budget) {
    simi::Record record = loaded;
    std::copy_n(globals.begin(), std::min(globals.size(), record.globals.size()), record.globals.begin());
    record.tickRandomState = tickRandomState;
    record.ticks = static_cast<std::uint32_t>(ticks);
    if (value) {
        std::size_t at = 4;  // past the funds' second value
        for (const std::int32_t part : {value->land, value->furnishings, value->buildObjects, value->building}) {
            for (int byte = 0; byte < 4; ++byte) {
                record.rest.at(at++) = static_cast<std::uint8_t>(static_cast<std::uint32_t>(part) >> (8 * byte));
            }
        }
    }
    if (budget) {
        simi::setBudget(record, *budget);
    }
    return record;
}

simi::Record simulatorRecord(const simi::Record& loaded, LotSimulation& simulation) {
    return simulatorRecord(loaded, simulation.globals(), simulation.vm().rng.state(), simulation.world().lotTicks(),
                           simulation.world().lotValueParts(), simulation.world().householdBudget);
}

bool canSaveLot(const dbpf::PackageImage& package) {
    bool simulator = false, map = false;
    for (const dbpf::StoredResource& resource : package.resources) {
        if (resource.key.type == simi::kType && simi::readRecord(bodyOf(resource))) {
            simulator = true;
        } else if (isObjectMap(resource.key) && objm::readMapRecord(bodyOf(resource))) {
            map = true;
        }
    }
    return simulator && map;
}

namespace {

std::vector<std::filesystem::path> otherLotsOf(const std::filesystem::path& lot) {
    std::vector<std::filesystem::path> lots;
    if (lot.empty()) {
        return lots;
    }
    std::error_code error;
    for (std::filesystem::directory_iterator it(lot.parent_path(), error), end; !error && it != end; it.increment(error)) {
        const std::filesystem::path& path = it->path();
        if (path.extension() == ".package" && path.filename() != lot.filename()) {
            lots.push_back(path);
        }
    }
    std::sort(lots.begin(), lots.end());
    return lots;
}

// A Sim made this run whose character file this save doesn't write would be left out of the
// neighborhood, so the game would load a Sim on the lot with nothing behind it. Throws when the lot
// holds one. An NPC whose neighbor was made for its type needs no character file.
void refuseNewSims(const World& world, const std::set<std::int16_t>& written) {
    world.nextAfter(0, [&](const SimObject& object) {
        const std::int16_t neighbor = world.neighborIdOf(object);
        const SavedNeighbor* made = world.addedNeighbors().contains(neighbor) ? world.neighbor(neighbor) : nullptr;
        if (object.isPerson() && made != nullptr && !made->forType && !written.contains(neighbor)) {
            throw std::runtime_error("a Sim made since the lot loaded can't be saved, as its character file could not be made");
        }
        return false;
    });
}

// The type table entry the loaded object map gives each object, by id.
std::unordered_map<std::int32_t, std::int32_t> loadedTypeByObject(const std::optional<objm::MapRecord>& loadedMap) {
    std::unordered_map<std::int32_t, std::int32_t> typeByObject;
    if (loadedMap) {
        for (const auto& [id, type] : loadedMap->objects) {
            typeByObject.emplace(id, type);
        }
    }
    return typeByObject;
}

// One clip of the lot's own, for an object whose record holds nothing to build an animation from.
std::optional<cobject::Animation> anySimClip(const dbpf::PackageImage& package) {
    std::optional<cobject::Animation> anyAnimation;
    for (const dbpf::StoredResource& resource : package.resources) {
        if (anyAnimation || resource.key.type != types::kSceneObject) {
            continue;
        }
        if (const auto record = cobject::readRecord(bodyOf(resource))) {
            for (const cobject::Animation& a : record->animatable.animations) {
                if (a.kind == cobject::Animation::Kind::Clip && a.request.type == "sim") {
                    anyAnimation = a;
                    break;
                }
            }
        }
    }
    return anyAnimation;
}

// The clip handle counter goes on from the highest the lot's records saved, and the records save it
// past one new serial for each Sim on the lot, the most this save gives out, as a Sim plays one Sim
// clip at a time. The second counter stays at the highest saved.
ClipHandles clipHandlesFrom(const dbpf::PackageImage& package, const World& world) {
    ClipHandles handles;
    std::optional<std::int32_t> clock;
    for (const dbpf::StoredResource& resource : package.resources) {
        if (resource.key.type == lotrecords::kSgSystemType) {
            if (const auto system = lotrecords::readSgSystem(bodyOf(resource))) {
                clock = static_cast<std::int32_t>(system->values[0]);
            }
            continue;
        }
        if (resource.key.type != types::kSceneObject) {
            continue;
        }
        const auto record = cobject::readRecord(bodyOf(resource));
        if (!record) {
            continue;
        }
        if (record->chain != cobject::Chain::Object) {
            handles.last = std::max(handles.last, record->animatable.settings[0]);
            handles.second = std::max(handles.second, record->animatable.settings[1]);
        }
        for (const cobject::Animation& a : record->animatable.animations) {
            if (a.kind == cobject::Animation::Kind::Clip) {
                handles.savedTick = std::max(handles.savedTick, a.instance.savedTick);
            }
        }
    }
    handles.savedTick = clock.value_or(handles.savedTick);
    std::uint32_t sims = 0;
    world.nextAfter(0, [&](const SimObject& object) {
        sims += object.isPerson() ? 1 : 0;
        return false;
    });
    handles.saved = handles.last + sims;
    return handles;
}

// The counters new interactions written for Sims take their ids and numbers from. The game numbers
// interactions from the highest number its saved Sims hold. Ids go on from `lastLinkId`, the last
// one the simulator's id counter gave out.
SaveCounters countersFromSavedSims(const dbpf::PackageImage& package, std::uint16_t lastLinkId, std::uint32_t version) {
    SaveCounters counters;
    counters.lastLinkId = lastLinkId;
    for (const dbpf::StoredResource& resource : package.resources) {
        if (resource.key.type != types::kSavedPerson) {
            continue;
        }
        try {
            const xobj::SavedObject sim = xobj::parse(bodyOf(resource), version, xobj::RecordKind::Person);
            if (sim.person) {
                const auto take = [&](const xobj::SavedInteraction& i) {
                    counters.lastNumber = std::max(counters.lastNumber, i.number);
                };
                const auto& s = sim.person->state;
                take(s.running);
                take(s.interrupted);
                for (const auto* list : {&s.queue, &s.subQueue, &s.list}) {
                    for (const auto& i : *list) {
                        take(i);
                    }
                }
                if (s.runningSub) {
                    take(*s.runningSub);
                }
            }
        } catch (const std::exception&) {
        }
    }
    return counters;
}

// Where a record of each type the lot was saved with lies, for an object made since it loaded.
// What the game wrote for another object of its type is what it writes for the type, so a new
// object's record starts from one and takes the state of the object it is for.
std::unordered_map<std::uint16_t, std::size_t> recordOfEachType(const dbpf::PackageImage& package, const objt::ObjectTypeTable& types,
                                                                const std::unordered_map<std::int32_t, std::int32_t>& typeByObject) {
    std::unordered_map<std::uint16_t, std::size_t> templates;
    for (std::size_t at = 0; at < package.resources.size(); ++at) {
        const dbpf::ResourceKey& key = package.resources[at].key;
        const auto listed = typeByObject.find(static_cast<std::int32_t>(key.instance));
        if (listed == typeByObject.end() || !resourceKind(key.type)) {
            continue;
        }
        if (const objt::Entry* entry = types.find(static_cast<std::uint16_t>(listed->second));
            entry != nullptr && wantedType(*entry) == key.type) {
            templates.try_emplace(entry->index, at);
        }
    }
    return templates;
}

// Whether `now` stands elsewhere than `was` along the ground, or faces another way. Heights are left
// out, as an object's record can hold a height its floor doesn't give.
bool placeMoved(const cobject::Place& was, const cobject::Place& now) {
    const auto f = [](cobject::Word w) { return std::bit_cast<float>(w); };
    constexpr float kNear = 1e-3f;
    const bool moved = !(std::abs(f(was[0]) - f(now[0])) <= kNear && std::abs(f(was[1]) - f(now[1])) <= kNear);
    // A rotation and its negative are the same turn.
    const float dot = f(was[3]) * f(now[3]) + f(was[4]) * f(now[4]) + f(was[5]) * f(now[5]) + f(was[6]) * f(now[6]);
    return moved || !(std::abs(dot) >= 1 - kNear);
}

// The scene record of an object the lot was loaded with, as it is playing now. Empty for an
// object that is gone or a record that does not read.
std::optional<std::vector<std::uint8_t>> rewrittenScene(SaveState& save, const dbpf::StoredResource& resource,
                                                        const cobject::Animation* anyAnimation) {
    const SimObject* object = listedObject(save, static_cast<std::int32_t>(resource.key.instance)).object;
    if (object == nullptr) {
        return std::nullopt;
    }
    auto loaded = cobject::readRecord(bodyOf(resource));
    if (!loaded) {
        return std::nullopt;
    }
    // The game places a Sim by its scene record, and another object's would stand it at the lot's corner.
    if (object->isPerson() && loaded->chain != cobject::Chain::Person) {
        if (auto fresh = lot_save_detail::freshSimScene(save, *object)) {
            ++save.counts.scenes;
            return cobject::writeRecord(*fresh);
        }
        return std::nullopt;
    }
    cobject::Record record = lot_save_detail::currentScene(save, std::move(*loaded), *object, anyAnimation);
    std::vector<std::uint8_t> written = cobject::writeRecord(record);
    ++save.counts.scenes;
    return written;
}

// The saved record of an object the lot was loaded with, as it is now. Empty for a resource that
// holds no saved object and for a record left as loaded.
std::optional<std::vector<std::uint8_t>> rewrittenObject(SaveState& save, const dbpf::StoredResource& resource) {
    const auto kind = resourceKind(resource.key.type);
    if (!kind) {
        ++save.counts.keptAsLoaded;
        return std::nullopt;
    }
    // A record is written only for an object the lot was loaded with, whose record this is. An
    // object made since can land on an id whose old record is still in the package, even one the
    // map lists for an object gone since, and its state does not belong there. It gets a record of
    // its own as a new object.
    const ListedObject listed = listedObject(save, static_cast<std::int32_t>(resource.key.instance));
    if (listed.object == nullptr || listed.entry == nullptr || wantedType(*listed.entry) != resource.key.type) {
        ++save.counts.objectsKept;
        ++save.counts.keptAsLoaded;
        return std::nullopt;
    }
    try {
        const xobj::SavedObject loaded = readSaved(resource, save.version, *kind);
        const xobj::SavedObject ours = objectRecord(loaded, *listed.object, save.owners, &save.counters);
        if (loaded.tail && !listed.object->thread.frames.empty() && !stackOf(loaded, *listed.object, save.owners)) {
            ++save.counts.stacksKept;
            save.stale.insert(listed.entry->guid);
            save.keptStacks.insert(static_cast<std::int32_t>(resource.key.instance));
        }
        std::vector<std::uint8_t> written = xobj::write(ours, *kind);
        ++save.counts.objects;
        save.done.insert(static_cast<std::int32_t>(resource.key.instance));
        return written;
    } catch (const std::exception& ex) {
        if (save.upgrading) {
            throw std::runtime_error(std::string("an object of a lot saved by an older game could not be "
                                                 "written at the version the game writes now: ") +
                                     ex.what());
        }
        ++save.counts.keptAsLoaded;
        save.stale.insert(listed.entry->guid);
        return std::nullopt;
    }
}

// Writes the simulator, the scene records, the live camera's view and the record of every object
// the lot was loaded with. The object map and the type table are left for last.
void rewriteLoadedRecords(SaveState& save, std::span<const std::int16_t> globals, std::uint32_t tickRandomState,
                          const LotCameraView* view, const cobject::Animation* anyAnimation) {
    const std::uint32_t liveCamera = view ? savedcamera::instanceOf(view->rig.name) : 0;
    for (dbpf::StoredResource& resource : save.package.resources) {
        std::optional<std::vector<std::uint8_t>> written;
        if (resource.key.type == simi::kType) {
            if (const auto loaded = simi::readRecord(bodyOf(resource))) {
                written = simi::writeRecord(simulatorRecord(*loaded, globals, tickRandomState, save.lotTicks, save.lotValue, save.householdBudget));
                ++save.counts.simulator;
            }
        } else if (isObjectMap(resource.key) && save.types) {
            // Written last, once it is known which new objects got a record.
            continue;
        } else if (resource.key.type == types::kObjectTypeTable && save.types) {
            // Written last, once it is known which objects kept the stacks they were loaded with.
            continue;
        } else if (resource.key.type == types::kSceneObject) {
            written = rewrittenScene(save, resource, anyAnimation);
        } else if (view && resource.key.type == savedcamera::kType && resource.key.instance == liveCamera) {
            if (const auto loaded = savedcamera::readRecord(bodyOf(resource))) {
                written = savedcamera::writeRecord(
                    savedcamera::withAngles(savedcamera::viewRecord(*loaded, view->rig, view->state), view->rig, view->angles));
                ++save.counts.camera;
            }
        }
        if (!written) {
            written = rewrittenObject(save, resource);
            if (!written) {
                continue;
            }
        }
        resource = dbpf::storeResource(resource.key, *written);
    }
}

// Loading the lot takes the storey and walls from slot 0, even when the free camera wasn't used.
void writeFreeCamera(SaveState& save, const LotCameraView& view) {
    const std::uint32_t instance = savedcamera::instanceOf(savedcamera::kFreeCameraName);
    for (dbpf::StoredResource& resource : save.package.resources) {
        if (resource.key.type != savedcamera::kType || resource.key.instance != instance) {
            continue;
        }
        if (const auto loaded = savedcamera::readRecord(bodyOf(resource)); loaded && loaded->kind == savedcamera::kFreeKind) {
            auto filled = savedcamera::withFreeViews(*loaded, view.free);
            if (filled.free[0]) {
                filled.free[0]->storey = view.state.storey;
                filled.free[0]->wallMode = view.state.wallMode;
            }
            if (auto bytes = savedcamera::writeRecord(filled); bytes != savedcamera::writeRecord(*loaded)) {
                resource = dbpf::storeResource(resource.key, bytes);
                ++save.counts.camera;
            }
        }
        return;
    }
    if (!view.free[0]) {
        return;
    }
    savedcamera::Record record;
    record.kind = savedcamera::kFreeKind;
    save.package.resources.push_back(dbpf::storeResource({savedcamera::kType, 0xFFFFFFFF, instance, 0},
                                                         savedcamera::writeRecord(savedcamera::withFreeViews(record, view.free))));
    save.package.dataOrder.push_back(save.package.resources.size() - 1);
    ++save.counts.camera;
}

// Writes the object map, listing the objects that got a record. Needs `save.types`.
void writeObjectMap(SaveState& save) {
    for (dbpf::StoredResource& resource : save.package.resources) {
        if (!isObjectMap(resource.key)) {
            continue;
        }
        if (const auto loaded = objm::readMapRecord(bodyOf(resource))) {
            const objm::MapRecord map = objectMapRecord(*loaded, *save.types, save.world, &save.done);
            checkListedRecords(save.package, map, *save.types, save.typeByObject, save.upgrading);
            resource = dbpf::storeResource(resource.key, objm::writeMapRecord(map));
            ++save.counts.objectMap;
        } else {
            ++save.counts.keptAsLoaded;
        }
    }
}

// Writes the lot's staircase list (ObjM instance 2) as the world holds it now, in number order as
// the game's saves have it. A lot without one keeps none.
void writeStaircaseList(SaveState& save) {
    for (dbpf::StoredResource& resource : save.package.resources) {
        if (resource.key.type != types::kObjectMap || resource.key.instance != 2) {
            continue;
        }
        if (auto record = objm::readGroupsRecord(bodyOf(resource))) {
            record->groups.clear();
            for (const auto& [number, ids] : save.world.staircases) {
                record->groups.emplace_back(number, std::vector<std::uint16_t>(ids.begin(), ids.end()));
            }
            resource = dbpf::storeResource(resource.key, objm::writeGroupsRecord(*record));
        } else {
            ++save.counts.keptAsLoaded;
        }
    }
}

// Writes the object type table with the types' values as they are now. Needs `save.types`.
void writeTypeTable(SaveState& save) {
    for (dbpf::StoredResource& resource : save.package.resources) {
        if (resource.key.type != types::kObjectTypeTable) {
            continue;
        }
        if (!save.owners.savedValues.empty() || !save.owners.newTypes.empty()) {
            resource = dbpf::storeResource(resource.key, objt::write(typeTableRecord(*save.types, save.owners, save.stale)));
            ++save.counts.typeTable;
        } else {
            ++save.counts.keptAsLoaded;
        }
    }
}

// Gives each object the save wrote a relationship record towards each object it lists (see
// savedRelationships), as the game saves an object's relationships with it. Records no object lists
// stay as loaded.
void writeRelationships(SaveState& save) {
    std::unordered_map<std::uint32_t, std::size_t> loaded;
    for (std::size_t i = 0; i < save.package.resources.size(); ++i) {
        const dbpf::ResourceKey& key = save.package.resources[i].key;
        if (key.type == srel::kType && key.group == 0xFFFFFFFF && key.instanceHigh == 0) {
            loaded.emplace(key.instance, i);
        }
    }
    std::vector<std::int32_t> ids(save.done.begin(), save.done.end());
    std::sort(ids.begin(), ids.end());
    for (const std::int32_t id : ids) {
        const SimObject* object = save.world.find(static_cast<std::int16_t>(id));
        if (object == nullptr) {
            continue;
        }
        for (const std::uint32_t to : savedRelationships(save.world, *object)) {
            const std::vector<std::int16_t>* values = save.world.relationshipIfAny(object->id, static_cast<std::int16_t>(to));
            const auto instance = static_cast<std::uint32_t>(static_cast<std::uint16_t>(object->id)) << 16 | (to & 0xFFFF);
            const std::vector<std::uint8_t> body = srel::writeRecord({{values->begin(), values->end()}});
            const dbpf::ResourceKey key{srel::kType, 0xFFFFFFFF, instance, 0};
            if (const auto at = loaded.find(instance); at != loaded.end()) {
                save.package.resources[at->second] = dbpf::storeResource(key, body);
            } else {
                save.package.resources.push_back(dbpf::storeResource(key, body));
                save.package.dataOrder.push_back(save.package.resources.size() - 1);
                loaded.emplace(instance, save.package.resources.size() - 1);
            }
            ++save.counts.relationships;
        }
    }
}

datatables::Value savedDataValue(const DataValue& v);

// A table's pairs in the order the game's hash map lists them.
std::vector<datatables::Entry> savedPairs(const DataValue::Table& values) {
    std::vector<datatables::Entry> pairs;
    for (const DataValue& key : values.gameOrder()) {
        pairs.push_back({savedDataValue(key), savedDataValue(values.at(key))});
    }
    return pairs;
}

datatables::Value savedDataValue(const DataValue& v) {
    using Type = datatables::Value::Type;
    datatables::Value out;
    switch (v.kind) {
    case DataValue::Kind::Float: out.type = Type::Float; out.f = v.f; break;
    case DataValue::Kind::Int: out.type = Type::Int; out.i = v.i; break;
    case DataValue::Kind::Unsigned: out.type = Type::Unsigned; out.u = v.u; break;
    case DataValue::Kind::Bool: out.type = Type::Bool; out.b = v.b; break;
    case DataValue::Kind::String: out.type = Type::String; out.s = v.s; break;
    case DataValue::Kind::Table:
        out.type = Type::Table;
        if (v.table) {
            out.table = savedPairs(*v.table);
        }
        break;
    }
    return out;
}

bool readable(const dbpf::StoredResource& resource) {
    try {
        datatables::parse(resource.compressed ? qfs::decompress(resource.bytes) : resource.bytes);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

// Writes the script data tables of each object the save wrote, as the game's object save does: an
// object with no tables loses its record, and tables are written only when a script changed them
// since the lot loaded.
void writeDataTables(SaveState& save) {
    constexpr std::uint32_t kDataTablesInstanceHigh = 0x099C7F5A;
    std::unordered_map<std::uint32_t, std::size_t> loaded;
    for (std::size_t i = 0; i < save.package.resources.size(); ++i) {
        const dbpf::ResourceKey& key = save.package.resources[i].key;
        if (key.type == types::kDataTables && key.group == 0xFFFFFFFF && key.instanceHigh == kDataTablesInstanceHigh) {
            loaded.emplace(key.instance, i);
        }
    }
    std::vector<std::int32_t> ids(save.done.begin(), save.done.end());
    std::sort(ids.begin(), ids.end());
    std::unordered_set<std::uint32_t> emptied;
    for (const std::int32_t id : ids) {
        const SimObject* object = save.world.find(static_cast<std::int16_t>(id));
        if (object == nullptr) {
            continue;
        }
        const auto instance = static_cast<std::uint32_t>(static_cast<std::uint16_t>(object->id));
        if (object->dataTables.empty()) {
            // A record that can't be read is kept, its tables never having reached the object.
            if (const auto at = loaded.find(instance); at != loaded.end() && readable(save.package.resources[at->second])) {
                emptied.insert(instance);
            }
            continue;
        }
        if (!object->dataTablesChanged) {
            continue;
        }
        const dbpf::ResourceKey key{types::kDataTables, 0xFFFFFFFF, instance, kDataTablesInstanceHigh};
        const std::vector<std::uint8_t> body = datatables::write(savedDataTables(object->dataTables));
        if (const auto at = loaded.find(instance); at != loaded.end()) {
            save.package.resources[at->second] = dbpf::storeResource(key, body);
        } else {
            save.package.resources.push_back(dbpf::storeResource(key, body));
            save.package.dataOrder.push_back(save.package.resources.size() - 1);
        }
        ++save.counts.dataTables;
    }
    if (!emptied.empty()) {
        dbpf::removeResources(save.package, [&](const dbpf::ResourceKey& key) {
            return key.type == types::kDataTables && key.group == 0xFFFFFFFF && key.instanceHigh == kDataTablesInstanceHigh &&
                   emptied.contains(key.instance);
        });
        save.counts.dataTablesRemoved = static_cast<int>(emptied.size());
    }
}

} // namespace

datatables::DataTables savedDataTables(const DataTables& tables) {
    datatables::DataTables saved;
    for (const std::uint32_t id : tables.gameOrder()) {
        const DataTable& table = tables.at(id);
        saved.tables.push_back({id, table.name, savedPairs(table.values)});
    }
    return saved;
}

std::vector<std::uint32_t> savedRelationships(const World& world, const SimObject& object) {
    std::vector<std::uint32_t> ids;
    for (const std::uint32_t to : object.relationshipTable) {
        const std::vector<std::int16_t>* values = world.relationshipIfAny(object.id, static_cast<std::int16_t>(to));
        if (values != nullptr && !values->empty()) {
            ids.push_back(to);
        }
    }
    return ids;
}

// The lot's own weather and season, which it goes on with when it is next played.
static void writeWeather(dbpf::PackageImage& package, const weather::Weather& now) {
    weather::Weather record = now;
    const auto saved = std::ranges::find(package.resources, weather::kLotKey, &dbpf::StoredResource::key);
    bool named = false;
    if (saved != package.resources.end()) {
        try {
            record.name = weather::parse(bodyOf(*saved)).name;
            named = true;
        } catch (const std::runtime_error&) {
            // The new record replaces a broken one.
        }
    }
    if (!named) {
        record.name = "WeatherInfo for lot ";
        for (const dbpf::StoredResource& resource : package.resources) {
            if (const auto info = resource.key.type == nhood::kLotInfoType ? nhood::readLotInfo(bodyOf(resource)) : std::nullopt) {
                record.name += info->name;
                break;
            }
        }
    }
    if (saved != package.resources.end()) {
        *saved = dbpf::storeResource(saved->key, weather::write(record));
        return;
    }
    package.resources.push_back(dbpf::storeResource(weather::kLotKey, weather::write(record)));
    package.dataOrder.push_back(package.resources.size() - 1);
}

LotSaveCounts fillLotPackage(dbpf::PackageImage& package, const World& world, std::span<const std::int16_t> globals,
                             std::uint32_t tickRandomState, const TypeOwners& owners, const LotCameraView* view) {
    refuseNewSims(world, owners.writtenNewSims);
    // Records list the relationships the save writes records for.
    TypeOwners withLists = owners;
    if (!withLists.relationshipList) {
        withLists.relationshipList = [&world](const SimObject& object) { return savedRelationships(world, object); };
    }
    SaveState save{package, world, withLists};
    save.types = typesOf(package);
    // Types of objects made since the lot loaded that its table does not hold yet go on its end.
    if (save.types) {
        save.types->entries.insert(save.types->entries.end(), owners.newTypes.begin(), owners.newTypes.end());
        save.counts.typesAdded = static_cast<int>(owners.newTypes.size());
    }
    const auto loadedMap = mapOf(package);
    // A lot last saved by an older game holds its objects at the map's version, and every one still
    // listed must be written at the version the map is written at, or the game misreads it.
    save.upgrading = loadedMap && loadedMap->version != objm::kWrittenVersion;
    save.version = save.upgrading ? loadedMap->version : xobj::kWrittenVersion;
    save.typeByObject = loadedTypeByObject(loadedMap);
    const std::optional<cobject::Animation> anyAnimation = anySimClip(package);
    save.lotValue = world.lotValueParts();
    save.householdBudget = world.householdBudget;
    save.lotTicks = world.lotTicks();
    save.anyAnimation = anyAnimation ? &*anyAnimation : nullptr;
    save.clipHandles = clipHandlesFrom(package, world);
    // Ids the save has to make go on from the simulator's id counter, without moving it, as the
    // game's save leaves its globals as they are.
    save.counters = countersFromSavedSims(package, static_cast<std::uint16_t>(static_cast<std::uint16_t>(globals[kIdCounterGlobal]) - 1),
                                          save.version);
    if (save.types) {
        save.templates = recordOfEachType(package, *save.types, save.typeByObject);
    }
    rewriteLoadedRecords(save, globals, tickRandomState, view, anyAnimation ? &*anyAnimation : nullptr);
    if (view != nullptr) {
        writeFreeCamera(save, *view);
    }
    if (save.types) {
        addNewObjects(save);
        nameAwaitedClips(save);
        writeRoutingAggregates(save);
        buildPendingArchives(save);
        writeRelationships(save);
        writeDataTables(save);
        writeObjectMap(save);
        writeStaircaseList(save);
        writeTypeTable(save);
    }
    writeLotOutfits(save);
    writeLotPictures(save);
    writeWeather(package, world.weather());
    if (const auto changes = world.lotNumber() ? world.lotChanges().find(*world.lotNumber()) : world.lotChanges().end();
        changes != world.lotChanges().end()) {
        for (dbpf::StoredResource& resource : package.resources) {
            if (resource.key.type != nhood::kLotInfoType) {
                continue;
            }
            if (auto info = nhood::readLotInfo(bodyOf(resource))) {
                applyLotChanges(*info, changes->second);
                resource = dbpf::storeResource(resource.key, nhood::writeLotInfo(*info));
            }
        }
    }
    // Without import signatures the objects' "import lot" trees run only on the first load. The remap tables
    // of a lot from a template or the lots bin go too.
    dbpf::removeResources(package, [](const dbpf::ResourceKey& key) {
        return key.type == types::kImportSignature || key.type == types::kNeighborRemap || key.type == types::kNeighborRemapOther;
    });
    save.counts.lastLinkId = save.counters.lastLinkId;
    return save.counts;
}

LotSaveCounts fillLotPackage(dbpf::PackageImage& package, LotSimulation& simulation, const LotCameraView* view,
                             const std::set<std::int16_t>& writtenNewSims,
                             std::function<std::optional<cobject::Place>(std::int16_t)> drawnPlace,
                             std::function<std::optional<std::vector<cobject::PosedJoint>>(std::int16_t)> drawnJoints,
                             std::function<std::vector<xobj::Effect>(std::int16_t)> runningEffects,
                             std::function<std::optional<std::vector<cobject::NamedWeight>>(std::int16_t)> drawnMorphs,
                             std::function<std::optional<std::vector<cobject::PosedJoint>>(const std::string&)> modelJoints,
                             std::function<std::optional<std::array<float, 3>>(std::int16_t)> lookBoxPoint) {
    // The game's queue reads the names as soon as a Sim is selected, even while paused, so a save
    // right after a switch sees 0x80 gone.
    markShownNames(simulation.world(), simulation.globals());
    // Each Sim's waiting want refill runs before its wants are saved, as the game's save runs it.
    prepareWantsForSave({simulation.world(), simulation.code(), simulation.vm(), simulation.installedPacks()});
    if (const auto lot = simulation.world().lotNumber()) {
        constexpr std::uint32_t kSavedOnce = 1, kResetBySave = 4 | 8;  // 8 says the household moved out
        simulation.world().setLotFlags(*lot, kSavedOnce, true);
        simulation.world().setLotFlags(*lot, kResetBySave, false);
        simulation.valueObjects();
        simulation.classLotForSave();
    }
    TypeOwners owners;
    if (const auto types = typesOf(package)) {
        for (const objt::Entry& entry : types->entries) {
            if (const ObjectType* type = simulation.code().objectType(entry.guid)) {
                const auto index = static_cast<std::int16_t>(entry.index);
                owners.indexByGroup.emplace(type->group, index);
                owners.groupByIndex.emplace(index, type->group);
                owners.guidByGroup.emplace(type->group, entry.guid);
                owners.savedValues.emplace(entry.guid, savedTypeValues(simulation.code(), *type));
            }
        }
    }
    owners.madeAsLoaded = simulation.madeAsLoaded();
    owners.tunings = AutonomyTunings::from(simulation.code().tunings());
    owners.writtenNewSims = writtenNewSims;
    owners.otherLots = otherLotsOf(simulation.lotFile());
    owners.drawnPlace = std::move(drawnPlace);
    owners.modelJoints = std::move(modelJoints);
    owners.lookTarget = [&simulation, boxPoint = std::move(lookBoxPoint)](const LookTarget& target) {
        return savedLookTarget(simulation.world(), simulation.code(), target, boxPoint);
    };
    // The model name as the game keeps it: the one a script gave, else the row of the type's model
    // names that object data 0x00 gives, or OBJD field 0x48 when that is 0, with "_cres" cut off.
    owners.modelName = [&simulation](const SimObject& object) {
        constexpr std::uint16_t kModelNames = 0x85;
        std::string model = object.model;
        if (model.empty()) {
            const auto own = static_cast<std::uint16_t>(object.data[0]);
            const std::uint16_t row = own != 0 ? own : object.definition.field(objd::field::kDefaultModel);
            model = row != 0 ? simulation.code().dataName(object.group, kModelNames, row).value_or(std::string{}) : std::string{};
        }
        constexpr std::string_view kSuffix = "_cres";
        if (model.size() >= kSuffix.size()) {
            std::string tail = model.substr(model.size() - kSuffix.size());
            std::transform(tail.begin(), tail.end(), tail.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (tail == kSuffix) {
                model.resize(model.size() - kSuffix.size());
            }
        }
        return model;
    };
    owners.drawnJoints = std::move(drawnJoints);
    owners.runningEffects = std::move(runningEffects);
    owners.drawnMorphs = std::move(drawnMorphs);
    // A Sim on a stage stands above its storey's floor. The platform grid counts the ground as level 0.
    owners.floorHeight = [&simulation](std::int32_t level, float x, float y) {
        return simulation.floorHeight(level, x, y) + simulation.world().standingLift(level - 1, x, y);
    };
    owners.objectHeight = [&simulation](const SimObject& object) {
        // The scene's x and y are the position's y and x.
        const float x = static_cast<float>(object.y) / 65536.0f, y = static_cast<float>(object.x) / 65536.0f;
        // Shipped lots also have such lamps where no post stands, at the height they were saved with.
        const float post = simulation.fencePostLift(object);
        const float lift = post > 0 || !standsOnFencePost(object) ? post : object.elevation;
        return simulation.floorHeight(object.level, x, y) + simulation.standingRise(object, object.level, x, y) + lift;
    };
    addNewTypes(package, simulation, owners);
    const LotSaveCounts counts =
        fillLotPackage(package, simulation.world(), simulation.globals(), simulation.vm().rng.state(), owners, view);
    return counts;
}

namespace lot_save_detail {

cobject::Record currentScene(SaveState& save, cobject::Record loaded, const SimObject& object, const cobject::Animation* anyAnimation) {
    // An object whose script changed its graphic since the record was written shows the new model,
    // which a load draws. Its model node keeps the materials it had.
    if (!object.isPerson() && !object.model.empty() && save.owners.modelName) {
        const std::string model = save.owners.modelName(object);
        const auto same = [](std::string_view a, std::string_view b) {
            return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
                       return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
                   });
        };
        if (!model.empty() && !same(model, loaded.object.model)) {
            for (cobject::NodeMaterials& node : loaded.object.materials) {
                if (same(node.node, loaded.object.model)) {
                    node.node = model;
                }
            }
            loaded.object.model = model;
        }
    }
    cobject::Record record = sceneRecord(loaded, object, save.world, save.world.clockMs(), anyAnimation, &save.clipHandles, &save.owners);
    // A Sim's place is where it is now: where it stands, or the origin while it hangs in a slot, as
    // the game writes it. The load puts the Sim's body there.
    if (object.isPerson() && record.chain == cobject::Chain::Person) {
        record.object.place = simScenePlace(object, save.owners.floorHeight);
        if (const auto places = simPlacePair(object, record.object.place, save.owners)) {
            record.animatable.places = places;
        }
        // The joints are the skeleton's own root ("<name>_objt"), at that place too, then the skeleton's
        // joints in the pose the Sim is drawn in. A load poses the drawn Sim so. Stale joints drew it
        // where and as it was saved before, and none (a newborn's first record) left it in no pose.
        if (auto drawn = save.owners.drawnJoints ? save.owners.drawnJoints(object.id) : std::nullopt) {
            const auto root = std::find_if(record.object.joints.begin(), record.object.joints.end(),
                                           [](const cobject::PosedJoint& j) { return j.name.ends_with("_objt"); });
            std::string rootName = root != record.object.joints.end() ? root->name : object.definition.name + "_objt";
            drawn->insert(drawn->begin(), cobject::PosedJoint{std::move(rootName), {}});
            record.object.joints = std::move(*drawn);
        }
        for (cobject::PosedJoint& joint : record.object.joints) {
            if (joint.name.ends_with("_objt")) {
                joint.place = record.object.place;
            }
        }
    } else if (!object.isPerson() && record.chain == cobject::Chain::Animatable) {
        // An object a clip has posed keeps that pose, as the game saves its joints as they are drawn:
        // a plumbob raised over a skill meter stays raised. Its own root joint stays as loaded, and
        // one a record lacks is put first at the record's place, as every record the game writes
        // starts with it.
        auto& joints = record.object.joints;
        const auto root = std::find_if(joints.begin(), joints.end(), [](const cobject::PosedJoint& j) { return j.name.ends_with("_objt"); });
        const cobject::PosedJoint own = root != joints.end() ? *root : cobject::PosedJoint{object.definition.name + "_objt", record.object.place};
        if (auto drawn = save.owners.drawnJoints ? save.owners.drawnJoints(object.id) : std::nullopt) {
            drawn->insert(drawn->begin(), own);
            joints = std::move(*drawn);
        } else if (root == joints.end()) {
            joints.insert(joints.begin(), own);
        }
        putDrawnMorphs(record.object, object.id, save.owners);
    }
    // An object moved, turned or rehung since its record was written stands where it is now. What the game
    // writes for one off the lot or in a slot is not known yet.
    constexpr std::size_t kContainerField = 2;
    if (!object.isPerson() && object.tile && object.data[kContainerField] <= 0) {
        const cobject::Place now = objectScenePlace(object, save.owners);
        if (object.rehung || placeMoved(record.object.place, now) ||
            (record.chain == cobject::Chain::Animatable && placeMoved(record.animatable.place, now))) {
            const cobject::Place was = record.object.place;
            record.object.place = now;
            for (cobject::PosedJoint& joint : record.object.joints) {
                if (joint.name.ends_with("_objt") && joint.place == was) {
                    joint.place = now;
                }
            }
            // An animatable record keeps the place twice more, as a new object's record does.
            if (record.chain == cobject::Chain::Animatable) {
                if (const auto places = simPlacePair(object, now, save.owners)) {
                    record.animatable.places = places;
                    std::copy(places->begin() + 7, places->end(), record.animatable.place.begin());
                }
            }
        }
    }
    return record;
}

} // namespace lot_save_detail

void putViewRecord(dbpf::PackageImage& package, const lotrecords::ViewRecord& record) {
    const std::vector<std::uint8_t> bytes = lotrecords::writeViewRecord(record);
    for (dbpf::StoredResource& resource : package.resources) {
        if (resource.key.type == lotrecords::kViewRecordType) {
            resource = dbpf::storeResource(resource.key, bytes);
            return;
        }
    }
    package.resources.push_back(dbpf::storeResource({lotrecords::kViewRecordType, 0xFFFFFFFF, lotrecords::kViewRecordInstance, 0}, bytes));
    package.dataOrder.push_back(package.resources.size() - 1);
}

} // namespace ts2::sim
