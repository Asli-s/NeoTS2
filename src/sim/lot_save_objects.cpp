#include "sim/lot_save_detail.hpp"
#include "diag/log.hpp"
#include "sim/stored_objects.hpp"
#include "sim/vm_execution.hpp"
#include "formats/lot_records.hpp"
#include "formats/hash.hpp"
#include "formats/object_archive.hpp"
#include "formats/objd.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <optional>
#include <set>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ts2::sim {

using namespace lot_save_detail;

namespace {

// `values` without the zeros a load added past `kept`, so a frame nothing wrote to is saved with
// the shape it was read with. Values a script wrote are never dropped.
// `values` cut or padded with zeros to `count`, keeping any value past it that isn't 0.
std::vector<std::int16_t> sized(const std::vector<std::int16_t>& values, std::size_t count) {
    std::size_t end = values.size();
    while (end > count && values[end - 1] == 0) {
        --end;
    }
    std::vector<std::int16_t> out(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(end));
    if (out.size() < count) {
        out.resize(count, 0);
    }
    return out;
}

// Copies as many values as the record held, so a record keeps the shape the lot was saved with.
template <typename T, std::size_t N>
void copyAsMany(std::vector<std::int16_t>& out, const std::array<T, N>& values) {
    for (std::size_t i = 0; i < out.size(); ++i) {
        out[i] = i < values.size() ? values[i] : 0;
    }
}

// How many semi-global attributes the game gives an object of a type, which its type table entry
// keeps as its fifth value.
std::size_t semiAttributeCount(const objt::Entry& entry) {
    return static_cast<std::size_t>(entry.unknown[8]) | static_cast<std::size_t>(entry.unknown[9]) << 16;
}

// The record of an object made since the lot loaded, for a type no object of the lot has a record
// of to start from, as the game writes one for an object just made: these values, then the
// object's own state over them.
xobj::SavedObject freshRecord(const objt::Entry& entry, const objd::ObjectDefinition& definition) {
    xobj::SavedObject record;
    record.version = xobj::kWrittenVersion;
    record.header.value2 = 1;
    record.header.value4 = -1;
    record.attributes.assign(attributeCount(definition), 0);
    constexpr std::size_t kMaxSemiAttributes = 0x7FFF;
    record.semiAttributes.assign(std::min(semiAttributeCount(entry), kMaxSemiAttributes), 0);
    record.tail.emplace();
    record.tail->relationshipVersion = 3;
    record.tail->slots.marker = -101;
    return record;
}

// The block a multi-tile object's record ends with, from where it stands now: its tile offset from
// its lead (x, y, then storeys, as three i32), its tile in the model from OBJD field 0x0B (x as a
// signed byte, y unsigned) and its storey there from OBJD field 0x38 (three i32), then the lead's id
// (i16). None without a lead.
std::optional<std::vector<std::uint8_t>> multiTileBlock(const World& world, const SimObject& object) {
    const SimObject* lead = world.find(object.data[kLeadTileField]);
    if (lead == nullptr) {
        return std::nullopt;
    }
    constexpr double kTile = 65536.0;
    const std::uint16_t sub = object.definition.field(objd::field::kMultiTileSubIndex);
    const std::array<std::int32_t, 6> values{
        static_cast<std::int32_t>(std::lround((static_cast<double>(object.x) - lead->x) / kTile)),
        static_cast<std::int32_t>(std::lround((static_cast<double>(object.y) - lead->y) / kTile)),
        object.level - lead->level,
        static_cast<std::int8_t>(sub >> 8),
        sub & 0xFF,
        object.definition.field(objd::field::kMultiTileLevel)};
    std::vector<std::uint8_t> block;
    const auto put = [&](std::uint32_t v, int bytes) {
        for (int i = 0; i < bytes; ++i) {
            block.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
        }
    };
    for (const std::int32_t v : values) {
        put(static_cast<std::uint32_t>(v), 4);
    }
    put(static_cast<std::uint16_t>(lead->id), 2);
    return block;
}

// The types of the objects the lot was saved with that are not on it now. A lot makes its own
// controllers as it loads, so an object it made then of one of those types stands in for a saved
// object that is gone: the lot making it again, not a new object. Saving those would add one more
// at every save. Objects made later in play are new whatever their type.
std::unordered_set<std::int32_t> remadeTypes(const SaveState& save) {
    std::unordered_set<std::int32_t> remade;
    for (const auto& [id, type] : save.typeByObject) {
        if (continuingObject(save.world, *save.types, id, type) == nullptr) {
            remade.insert(type);
        }
    }
    return remade;
}

// Stores `body` under `key`, over the resource there or after the others.
void putResource(dbpf::PackageImage& package, const dbpf::ResourceKey& key, std::span<const std::uint8_t> body) {
    const auto at = std::find_if(package.resources.begin(), package.resources.end(), [&](const dbpf::StoredResource& r) { return r.key == key; });
    if (at != package.resources.end()) {
        *at = dbpf::storeResource(key, body);
    } else {
        package.resources.push_back(dbpf::storeResource(key, body));
        package.dataOrder.push_back(package.resources.size() - 1);
    }
}

bool isSimClipHandle(std::int32_t value) { return (static_cast<std::uint32_t>(value) & 0xE0000000) == 0x40000000; }

std::optional<std::size_t> frameAwaitingClip(const SimObject& sim) {
    if (!sim.animation || sim.animation->frame >= sim.thread.frames.size()) {
        return std::nullopt;
    }
    const PlayingAnimation& clip = *sim.animation;
    const Frame& frame = sim.thread.frames[clip.frame];
    const bool waits = frame.group == clip.group && frame.instance == clip.tree && frame.pc == clip.pc && frame.code != nullptr &&
                       frame.pc < frame.code->instructions.size() && frame.code->instructions[frame.pc].opcode == vm_detail::kAnimateSimOpcode;
    return waits ? std::optional(clip.frame) : std::nullopt;
}

bool sameClip(const std::string& a, const std::string& b) {
    return std::ranges::equal(a, b, [](char x, char y) {
        return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
    });
}

std::int32_t savedClipHandle(const dbpf::StoredResource& scene, const std::string& name) {
    const auto record = cobject::readRecord(bodyOf(scene));
    if (!record) {
        return 0;
    }
    for (const cobject::Animation& a : record->animatable.animations) {
        const auto handle = static_cast<std::int32_t>(a.request.flags);
        if (a.kind == cobject::Animation::Kind::Clip && a.instance.state == 1 && a.request.type.starts_with("si") && isSimClipHandle(handle) &&
            sameClip(a.request.name, name)) {
            return handle;
        }
    }
    return 0;
}

std::optional<cobject::Record> otherLotSimScene(const std::vector<std::filesystem::path>& lots) {
    for (const auto& path : lots) {
        try {
            std::ifstream in(path, std::ios::binary);
            const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
            const dbpf::PackageImage lot = dbpf::readImage(bytes);
            std::set<std::uint32_t> sims;
            for (const auto& resource : lot.resources) {
                if (resource.key.type == types::kSavedPerson) {
                    sims.insert(resource.key.instance);
                }
            }
            std::optional<cobject::Record> found;
            std::uint32_t lowest = UINT32_MAX;
            for (const auto& resource : lot.resources) {
                if (resource.key.type != types::kSceneObject || resource.key.instance >= lowest || !sims.contains(resource.key.instance)) {
                    continue;
                }
                if (auto record = cobject::readRecord(bodyOf(resource)); record && record->chain == cobject::Chain::Person) {
                    found = std::move(record);
                    lowest = resource.key.instance;
                }
            }
            if (found) {
                return found;
            }
        } catch (const std::exception&) {
        }
    }
    return std::nullopt;
}

// The scene record of the Sim with the lowest id the lot was loaded with, else of another lot.
// Empty when none reads.
std::optional<cobject::Record> anotherSimScene(const SaveState& save) {
    std::optional<cobject::Record> found;
    std::uint32_t lowest = UINT32_MAX;
    for (const dbpf::StoredResource& resource : save.package.resources) {
        if (resource.key.type != types::kSceneObject || resource.key.instance >= lowest ||
            listedObject(save, static_cast<std::int32_t>(resource.key.instance)).object == nullptr) {
            continue;
        }
        if (auto record = cobject::readRecord(bodyOf(resource)); record && record->chain == cobject::Chain::Person) {
            found = std::move(record);
            lowest = resource.key.instance;
        }
    }
    return found ? found : otherLotSimScene(save.owners.otherLots);
}

// The animatable part of the record of the object with the lowest id the lot was loaded with whose
// record is a cAnimatable one, not a Sim's. Empty when none reads.
std::optional<cobject::AnimatablePart> anotherObjectAnimatable(const SaveState& save) {
    std::optional<cobject::AnimatablePart> found;
    std::uint32_t lowest = UINT32_MAX;
    for (const dbpf::StoredResource& resource : save.package.resources) {
        if (resource.key.type != types::kSceneObject || resource.key.instance >= lowest ||
            listedObject(save, static_cast<std::int32_t>(resource.key.instance)).object == nullptr) {
            continue;
        }
        if (auto record = cobject::readRecord(bodyOf(resource)); record && record->chain == cobject::Chain::Animatable) {
            found = std::move(record->animatable);
            lowest = resource.key.instance;
        }
    }
    return found;
}

// A lot that can't be read is skipped.
std::optional<xobj::SavedObject> otherLotSimRecord(const std::vector<std::filesystem::path>& lots) {
    for (const auto& path : lots) {
        try {
            std::ifstream in(path, std::ios::binary);
            const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
            const dbpf::PackageImage lot = dbpf::readImage(bytes);
            const auto map = mapOf(lot);
            const auto typeTable = typesOf(lot);
            if (!map || !typeTable) {
                continue;
            }
            const std::unordered_set<std::uint32_t> sims = listedSims(*map, *typeTable);
            for (const auto& resource : lot.resources) {
                if (resource.key.type != types::kSavedPerson || !sims.contains(resource.key.instance)) {
                    continue;
                }
                try {
                    xobj::SavedObject record = readSaved(resource, map->version, xobj::RecordKind::Person);
                    if (record.person) {
                        return record;
                    }
                } catch (const std::exception&) {
                }
            }
        } catch (const std::exception&) {
        }
    }
    return std::nullopt;
}

// Another Sim's record to start a new Sim's from. Its attribute count doesn't matter, as the attributes are
// written from the Sim itself. Reading the other lots takes long, so they are only asked when this one has
// no Sim's record.
std::optional<xobj::SavedObject> anotherSimRecord(SaveState& save, const SimObject& object, const objt::Entry& entry) {
    std::vector<std::pair<std::uint16_t, std::size_t>> sims;
    for (const auto& [index, at] : save.templates) {
        if (const objt::Entry* e = save.types->find(index); e != nullptr && e->kind == objt::kPersonKind) {
            sims.emplace_back(index, at);
        }
    }
    std::sort(sims.begin(), sims.end());
    std::optional<xobj::SavedObject> record;
    for (const auto& [index, at] : sims) {
        try {
            xobj::SavedObject other = readSaved(save.package.resources[at], save.version, xobj::RecordKind::Person);
            const bool sameCount = other.attributes.size() == attributeCount(object.definition);
            if (other.person && (sameCount || !record)) {
                record = std::move(other);
                if (sameCount) {
                    break;
                }
            }
        } catch (const std::exception&) {
        }
    }
    if (!record) {
        record = otherLotSimRecord(save.owners.otherLots);
    }
    if (record) {
        // A Sim saved under fewer packs keeps fewer semi-global attributes. The new Sim gets the count its
        // own type entry gives, as the game writes it.
        record->semiAttributes.resize(semiAttributeCount(entry), 0);
    }
    return record;
}

// The record to start a new object's record from. A record left at its id by an object of the same type,
// from a session where it was made the same way, is the closest thing to the record the game
// would write. Failing that, the record of another object of its type says what the game writes
// for the type. Empty when neither reads and the object is not an ordinary one.
std::optional<xobj::SavedObject> recordToStartFrom(SaveState& save, const SimObject& object, const objt::Entry& entry,
                                                   std::vector<dbpf::StoredResource>::iterator at, xobj::RecordKind kind) {
    std::optional<xobj::SavedObject> from;
    if (at != save.package.resources.end()) {
        try {
            xobj::SavedObject left = readSaved(*at, save.version, kind);
            // A record left by an object of another type rarely has the counts this type gets.
            if (left.attributes.size() == attributeCount(object.definition) &&
                left.semiAttributes.size() == semiAttributeCount(entry)) {
                from = std::move(left);
            }
        } catch (const std::exception&) {
        }
    }
    if (!from) {
        const auto sibling = save.templates.find(entry.index);
        if (sibling != save.templates.end()) {
            try {
                from = readSaved(save.package.resources[sibling->second], save.version, kind);
            } catch (const std::exception&) {
            }
        }
        // With no record of its type to start from, an object gets the record the game writes for
        // an object just made. A multi-tile one's block is filled from where it stands as it is written.
        if (!from && (kind == xobj::RecordKind::Object || kind == xobj::RecordKind::ObjectWithMaterial)) {
            from = freshRecord(entry, object.definition);
            ++save.counts.objectsFresh;
        }
        // A new Sim's type is its own, so it starts from another Sim's record, whose layout every
        // Sim's record shares, the one of the lowest type entry with the same counts.
        if (!from && kind == xobj::RecordKind::Person) {
            from = anotherSimRecord(save, object, entry);
        }
    }
    return from;
}

const Walking* walkOf(const SimObject& sim, std::size_t at) {
    const Walking* walk = sim.walking ? &*sim.walking : nullptr;
    while (walk != nullptr && walk->frame != at) {
        walk = walk->outer ? &*walk->outer : nullptr;
    }
    return walk;
}

// The route the frame at `at` runs, saved as the game saves one that has not taken a step yet, as the walk
// restarts from where the Sim stands on load. A made slot is saved as slot -1 with its bytes. BUGFIX: a
// step-aside isn't saved. The original writes it after the walk's route, and a load then takes its end for the
// walk's own arrival.
std::optional<lotrecords::RouteObject> routeInProgress(const SimObject& sim, std::size_t at) {
    const Frame& frame = sim.thread.frames[at];
    const Walking* running = walkOf(sim, at);
    if (running == nullptr) {
        return frame.resumedRoute;
    }
    const Walking& walk = *running;
    if (!walk.started || walk.turnOnly || (walk.slotNumber < 0 && !walk.madeSlot)) {
        return std::nullopt;
    }
    lotrecords::RouteObject route;
    route.sim = route.other = static_cast<std::int16_t>(sim.id);
    route.target = walk.slotOwner;
    if (walk.madeSlot) {
        route.slot = -1;
        route.madeSlot = lotrecords::madeSlotBytes(walk.madeSlot->flags, walk.madeSlot->distance, walk.madeSlot->facing);
    } else {
        route.slot = static_cast<std::int16_t>(walk.slotGlobal ? walk.slotNumber + kFirstGlobalSlot : walk.slotNumber);
    }
    route.flagA = 1;
    route.helper = walk.eyeAttractor;
    route.tree = walk.tree;
    route.owner = frame.stackObjectId;
    route.owner2 = frame.runningOnId;
    route.node = walk.pc;
    return route;
}

std::array<std::uint16_t, 4> savedPause(const std::array<std::int16_t, 4>& pause) {
    std::array<std::uint16_t, 4> out{};
    std::ranges::transform(pause, out.begin(), [](std::int16_t w) { return static_cast<std::uint16_t>(w); });
    return out;
}

void clearInteractions(xobj::PersonState& state) {
    state.running = blankInteraction(0);
    state.interrupted = blankInteraction(0);
    state.queue.clear();
    state.runs.clear();
    state.entries.clear();
    state.runningSub.reset();
    state.subStartCount = 0;
    state.subQueue.clear();
    state.text.clear();
    state.pickedIconIndex = 0;
    state.pickedIconGuid = 0;
    state.pickedIconObject = 0;
    state.values = {};
    state.list.clear();
}

// Saved interactions that didn't read are stale and can be in another version's layout.
void dropUnreadInteractions(xobj::SavedObject& record) {
    if (record.person && record.person->stateUnread) {
        record.person->state = {};
        clearInteractions(record.person->state);
        record.person->stateUnread = false;
        record.rest.clear();
    }
}

} // namespace

namespace lot_save_detail {

xobj::SavedObject asTemplate(const xobj::SavedObject& record) {
    xobj::SavedObject out = record;
    out.attributes.assign(out.attributes.size(), 0);
    out.semiAttributes.assign(out.semiAttributes.size(), 0);
    out.data = {};
    out.temps = {};
    out.tokenSource = {};
    if (out.tail) {
        out.tail->stack.clear();
        out.tail->effects.clear();
        out.tail->materials.clear();
        out.tail->timers.clear();
        out.tail->relationshipIds.clear();
        out.tail->token = {};
    }
    if (out.person) {
        out.person->motives = {};
        out.person->motives2 = {};
        out.person->personData.assign(out.person->personData.size(), 0);
        // A Sim just made has done nothing yet: its tail's first value is 0 and it holds no
        // interactions. The engine fills its running interaction and queues from the Sim as it is now.
        if (out.tail) {
            out.tail->value1 = 0;
        }
        dropUnreadInteractions(out);
        clearInteractions(out.person->state);
    }
    return out;
}

xobj::SavedObject readSaved(const dbpf::StoredResource& resource, std::uint32_t version, xobj::RecordKind kind) {
    xobj::SavedObject saved = xobj::parse(bodyOf(resource), version, kind);
    if (version == xobj::kWrittenVersion) {
        return saved;
    }
    auto moved = xobj::upgraded(std::move(saved));
    if (!moved) {
        throw std::runtime_error("XOBJ: no upgrade from this version");
    }
    return std::move(*moved);
}

std::optional<std::vector<xobj::StackFrame>> stackOf(const xobj::SavedObject& loaded, const SimObject& object,
                                                     const TypeOwners& owners, bool archived) {
    std::vector<xobj::StackFrame> frames;
    const auto& was = loaded.tail ? loaded.tail->stack : std::vector<xobj::StackFrame>{};
    for (std::size_t at = 0; at < object.thread.frames.size(); ++at) {
        const Frame& frame = object.thread.frames[at];
        const auto owner = owners.indexByGroup.find(frame.codeOwner);
        if (owner == owners.indexByGroup.end() && !archived) {
            return std::nullopt;
        }
        // The fields the lot's loader does not read keep what the frame at this depth was saved
        // with, since nothing in the running lot says what they should be.
        xobj::StackFrame out = at < was.size() ? was[at] : xobj::StackFrame{};
        const auto was_ = owners.groupByIndex.find(out.codeOwner);
        const bool keepsOwner = at < was.size() && (archived || (was_ != owners.groupByIndex.end() && was_->second == frame.codeOwner));
        // Only the frame saved at this depth running the same tree is this one, carried on.
        const bool continues = keepsOwner && static_cast<std::uint16_t>(out.treeId) == frame.instance;
        out.codeOwner = archived ? std::int16_t{0} : keepsOwner ? out.codeOwner : owner->second;
        out.treeId = static_cast<std::int16_t>(frame.instance);
        out.node = frame.pc;
        // A frame saves as many parameters and locals as its tree declares, as the game writes nearly
        // every frame, and a new one the object's own id first. One carried on keeps the counts it
        // was saved with. A tree reads a local past those it has as an error.
        const std::size_t takes = frame.code != nullptr ? frame.code->argCount : frame.params.size();
        const std::size_t has = frame.code != nullptr ? frame.code->localCount : frame.locals.size();
        out.params = sized(frame.params, continues ? was[at].params.size() : takes);
        out.locals = sized(frame.locals, continues ? was[at].locals.size() : has);
        if (!continues) {
            out.value1 = object.id;
        }
        out.objectId = frame.stackObjectId;
        out.value2 = frame.runningOnId;
        // The game's saves mark a routing primitive with a saved route as waiting.
        const bool routes = routeInProgress(object, at).has_value();
        out.value3 = frame.idleStarted || routes ? 1 : 0;
        // Until its script runs, a loaded Sim waits for the clip it was saved with.
        if (continues && object.resumedClip && was[at].node == frame.pc && isSimClipHandle(was[at].value3)) {
            out.value3 = was[at].value3;
        }
        frames.push_back(std::move(out));
    }
    return frames;
}

std::optional<cobject::Record> freshSimScene(SaveState& save, const SimObject& sim) {
    const auto another = anotherSimScene(save);
    if (!another) {
        return std::nullopt;
    }
    const float x = static_cast<float>(sim.y) / 65536.0f, y = static_cast<float>(sim.x) / 65536.0f;
    const float floor = save.owners.floorHeight ? save.owners.floorHeight(sim.level, x, y) : 0.0f;
    return newSimSceneRecord(*another, sim, save.world, save.world.clockMs(), save.anyAnimation, floor, save.owners, &save.clipHandles);
}

} // namespace lot_save_detail

xobj::SavedObject objectRecord(const xobj::SavedObject& loaded, const SimObject& object, const TypeOwners& owners,
                               SaveCounters* counters) {
    xobj::SavedObject record = loaded;
    bool stackFromState = false;
    record.attributes = object.attributes;
    copyAsMany(record.semiAttributes, object.semiAttributes);
    std::copy_n(object.data.begin(), std::min(object.data.size(), record.data.size()), record.data.begin());
    record.temps = object.thread.temps;
    record.header.location = {static_cast<float>(object.x) / 65536.0f, static_cast<float>(object.y) / 65536.0f};
    record.header.value1 = object.level;
    record.header.stepOver = object.stepOver;
    record.header.value6 = object.hangHeight;
    if (object.staircase >= 0) {
        record.header.value3 = object.stairHeight;
        record.header.value4 = object.staircase;
    } else if (!object.isPerson() && record.header.value4 < 0) {
        record.header.value3 = object.elevation;
    }
    const auto& source = object.tokenSource;
    record.tokenSource = {source.kind,     source.id,       source.counted, source.index,
                          source.guidLow,  source.guidHigh, source.flags,   source.propertyCount};
    if (record.tail) {
        xobj::Tail& tail = *record.tail;
        tail.arrays = object.arrays;
        tail.shorts = object.arrayIterators;
        tail.strings = object.savedMaterialNames ? *object.savedMaterialNames : object.materialNames;
        tail.materials.clear();
        for (const ChosenRecolour& r : object.recolours) {
            tail.materials.push_back({r.model, r.subset, r.material});
        }
        tail.timers.clear();
        for (const ObjectTimer& t : object.timers) {
            tail.timers.push_back({t.id, t.tree, static_cast<std::uint16_t>(t.setter), t.flags, t.interval, t.countdown, t.args});
        }
        tail.token.guid = object.token.guid;
        tail.token.flags = object.token.flags;
        tail.token.value1 = object.token.value1;
        tail.token.value2 = object.token.value2;
        tail.token.value3 = object.token.category;
        tail.relationshipVersion = 3;
        tail.relationshipIds = owners.relationshipList ? owners.relationshipList(object) : object.relationshipTable;
        tail.token.properties = object.token.properties;
        // A record whose slot marker is not negative keeps the lot's own slots, so writing the
        // object's there would not be read back.
        if (tail.slots.marker < 0) {
            tail.slots.values = object.slots;
        }
        // The effects it plays now, in the list's second version as the game writes it. One that had
        // effects keeps its list, empty when they have all ended.
        if (owners.runningEffects) {
            tail.effects = owners.runningEffects(object.id);
            if (!tail.effects.empty() || tail.effectFlag != 0) {
                constexpr std::uint16_t kEffectListVersion = 2;
                tail.effectFlag = 1;
                tail.effectVersion = kEffectListVersion;
            }
        }
        if (const auto frames = stackOf(loaded, object, owners)) {
            tail.stack = *frames;
            stackFromState = true;
        }
    }
    if (record.person) {
        dropUnreadInteractions(record);
        SaveCounters none;
        saveQueue(record.person->state, object, counters != nullptr ? *counters : none, owners.tunings);
        record.person->state.collectiblesLow = object.vacationCollectibles[0];
        record.person->state.collectiblesHigh = object.vacationCollectibles[1];
        // The runs go with the stack: each is the depth it started at and the object the frame there
        // runs on. With the stack kept as loaded they stay as loaded too.
        if (stackFromState) {
            std::vector<xobj::SavedRun>& runs = record.person->state.runs;
            runs.clear();
            for (const std::size_t depth : object.runDepths) {
                if (depth >= 1 && depth <= record.tail->stack.size()) {
                    runs.push_back({record.tail->stack[depth - 1].value2, static_cast<std::int16_t>(depth), false});
                }
            }
            const std::vector<Frame>& frames = object.thread.frames;
            const auto sub = std::ranges::find_if(frames, [&](const Frame& f) {
                return f.runsInteraction && object.runningSub && f.interactionId == object.runningSub->id;
            });
            const auto under = sub != frames.end() ? sub - frames.begin() : 0;
            record.person->state.subStartCount = static_cast<std::uint16_t>(
                std::ranges::count_if(runs, [&](const xobj::SavedRun& run) { return run.depth <= under; }));
        }
        record.person->motives = object.motives;
        record.person->motives2 = object.motivesAtDecay;
        for (std::size_t i = 0; i < record.person->personData.size(); ++i) {
            record.person->personData[i] = object.personData[i];
        }
    }
    return record;
}

namespace lot_save_detail {

void addNewObjects(SaveState& save) {
    const objt::ObjectTypeTable& types = *save.types;
    std::unordered_map<std::uint32_t, const objt::Entry*> entryByGuid;
    for (const objt::Entry& entry : types.entries) {
        entryByGuid.emplace(entry.guid, &entry);
    }
    const std::unordered_set<std::int32_t> remade = remadeTypes(save);
    // The objects other objects' saved frames run on. These are never left out: the game crashes
    // loading a Sim whose interaction runs on an object the lot doesn't hold.
    std::unordered_set<std::int16_t> runOn;
    save.world.nextAfter(0, [&](const SimObject& object) {
        for (const Frame& f : object.thread.frames) {
            if (f.runningOnId != object.id) {
                runOn.insert(f.runningOnId);
            }
        }
        return false;
    });
    // Read once, when the first new cAnimatable object needs it. New objects are not listed, so the
    // records written here never change it.
    std::optional<std::optional<cobject::AnimatablePart>> animatable;
    const auto leaveOut = [&](const SimObject& object, const char* why) {
        ++save.counts.objectsUnnamed;
        diag::warning(std::format("save: object {} ({}) is left out: {}", object.id, object.definition.name, why));
    };
    save.world.nextAfter(0, [&](const SimObject& object) {
        const auto id = static_cast<std::int32_t>(object.id);
        if (save.done.contains(id) || listedObject(save, id).object != nullptr) {
            return false;
        }
        const auto entry = entryByGuid.find(object.definition.guid());
        if (entry == entryByGuid.end()) {
            leaveOut(object, "the lot has no entry for its type");
            return false;
        }
        if (save.owners.madeAsLoaded.contains(object.id) && remade.contains(static_cast<std::int32_t>(entry->second->index)) &&
            !runOn.contains(object.id)) {
            ++save.counts.objectsRemade;
            return false;
        }
        const std::uint32_t type = wantedType(*entry->second);
        const auto kind = resourceKind(type);
        const dbpf::ResourceKey key{type, 0xFFFFFFFF, static_cast<std::uint32_t>(id), 0};
        const auto at = std::find_if(save.package.resources.begin(), save.package.resources.end(),
                                     [&](const dbpf::StoredResource& r) { return r.key == key; });
        const std::optional<xobj::SavedObject> from = recordToStartFrom(save, object, *entry->second, at, *kind);
        if (!from) {
            leaveOut(object, "there is no record to start from");
            return false;
        }
        xobj::SavedObject record = objectRecord(asTemplate(*from), object, save.owners, &save.counters);
        if (*kind == xobj::RecordKind::ObjectWithMaterial) {
            const auto block = multiTileBlock(save.world, object);
            if (!block || !record.tail) {
                leaveOut(object, "its other parts aren't there");
                return false;
            }
            record.tail->materialBlock = *block;
        }
        std::vector<std::uint8_t> written;
        try {
            written = xobj::write(record, *kind);
        } catch (const std::exception&) {
            leaveOut(object, "its record can't be written");
            return false;
        }
        putResource(save.package, key, written);
        ++save.counts.objectsAdded;
        save.done.insert(id);
        // A new Sim gets the routing aggregate every idle Sim has, with nothing in it, and a scene record
        // placing it where it stands, which a load needs to put it there.
        if (*kind == xobj::RecordKind::Person) {
            putResource(save.package, {lotrecords::kRoutingAggregateType, 0xFFFFFFFF, static_cast<std::uint32_t>(id), 0},
                        lotrecords::writeRoutingAggregate({}));
            if (const auto scene = freshSimScene(save, object)) {
                putResource(save.package, {types::kSceneObject, 0xFFFFFFFF, static_cast<std::uint32_t>(id), 0}, cobject::writeRecord(*scene));
                ++save.counts.scenes;
            }
        } else if (const auto chain = sceneChainOf(object); chain && save.owners.modelName &&
                                                             (object.data[kLeadTileField] <= 0 || object.data[kLeadTileField] == object.id)) {
            // A new object gets a record of its own, over any a removed object left at its id. The parts of a
            // multi-tile object other than its lead are left as they are, as what the game writes for them
            // isn't known yet.
            if (*chain == cobject::Chain::Animatable && !animatable) {
                animatable = anotherObjectAnimatable(save);
            }
            // A cPerson record of an object that isn't saved as a Sim (a Sim template) starts from the
            // settings the game makes. What else the game writes for one is not known yet.
            cobject::AnimatablePart made;
            made.settings = newAnimatableSettings();
            const auto another = *chain == cobject::Chain::Animatable ? *animatable : std::optional(made);
            if (another) {
                putResource(save.package, {types::kSceneObject, 0xFFFFFFFF, static_cast<std::uint32_t>(id), 0},
                            cobject::writeRecord(newObjectSceneRecord(*chain, save.owners.modelName(object), *another, object, save.world,
                                                                     save.world.clockMs(), save.anyAnimation, save.owners, &save.clipHandles)));
                ++save.counts.scenes;
            }
        }
        return false;
    });
}

static std::vector<std::uint8_t> lotPicturePart(const SaveState& save, const std::string& name, const archive::Key& key) {
    const auto& made = save.world.lotPictures();
    if (const auto it = std::ranges::find(made, name, &content::LotPicture::name); it != made.end()) {
        return key.type == archive::kMaterialKey ? it->material : it->texture;
    }
    const dbpf::ResourceKey kept{key.type, 0xFFFFFFFF, key.instance, key.instanceHigh};
    const auto it = std::ranges::find(save.package.resources, kept, &dbpf::StoredResource::key);
    try {
        return it != save.package.resources.end() ? bodyOf(*it) : std::vector<std::uint8_t>{};
    } catch (const std::exception& ex) {
        diag::warnOnce(std::string("save: a picture of an object put away can't be read: ") + ex.what());
        return {};
    }
}

void buildPendingArchives(SaveState& save) {
    if (!save.types) {
        return;
    }
    // One part's saved state, as the archive writes it. A multi-tile object's part on the lot carries a
    // material block, which the archive leaves out.
    const auto partState = [&](const SimObject& object) -> std::optional<archive::Part> {
        const objt::Entry* entry = nullptr;
        for (const std::vector<objt::Entry>* list : {&std::as_const(save.types->entries), &save.owners.archivedTypes}) {
            for (const objt::Entry& e : *list) {
                if (entry == nullptr && e.guid == object.definition.guid()) {
                    entry = &e;
                }
            }
        }
        const auto kind = entry ? resourceKind(wantedType(*entry)) : std::nullopt;
        if (!kind || *kind == xobj::RecordKind::Person) {
            return std::nullopt;
        }
        // The record it was loaded with, when the loaded map lists it at its id with its type, else one
        // to start from as for a new object.
        const auto listed = save.typeByObject.find(object.id);
        const bool loadedWith = listed != save.typeByObject.end() && listed->second == static_cast<std::int32_t>(entry->index);
        const dbpf::ResourceKey key{wantedType(*entry), 0xFFFFFFFF, static_cast<std::uint32_t>(object.id), 0};
        const auto at = std::find_if(save.package.resources.begin(), save.package.resources.end(),
                                     [&](const dbpf::StoredResource& r) { return r.key == key; });
        std::optional<xobj::SavedObject> base;
        if (loadedWith && at != save.package.resources.end()) {
            base = readSaved(*at, save.version, *kind);
        } else if (const auto from = recordToStartFrom(save, object, *entry, at, *kind)) {
            base = asTemplate(*from);
        } else {
            return std::nullopt;
        }
        archive::Part part;
        part.state = objectRecord(*base, object, save.owners, &save.counters);
        part.values = storedTables(object.dataTables);
        if (part.state.tail) {
            if (auto frames = stackOf(*base, object, save.owners, true)) {
                part.state.tail->stack = std::move(*frames);
            }
        }
        return part;
    };
    // The lead part's scene as an archive keeps it: only the object part, whatever the lot saves the
    // object with, as in every archive the game writes. An object out of the world stands at the
    // origin there, still turned as it faces. One made since the lot loaded and not drawn lists its
    // model's joints at rest.
    const auto sceneOf = [&](const SimObject& lead) -> std::optional<cobject::Record> {
        const dbpf::ResourceKey key{types::kSceneObject, 0xFFFFFFFF, static_cast<std::uint32_t>(lead.id), 0};
        const auto scene = std::find_if(save.package.resources.begin(), save.package.resources.end(),
                                        [&](const dbpf::StoredResource& r) { return r.key == key; });
        const auto listed = save.typeByObject.find(lead.id);
        const auto type = std::find_if(save.types->entries.begin(), save.types->entries.end(),
                                       [&](const objt::Entry& e) { return e.guid == lead.definition.guid(); });
        const bool loadedWith = listed != save.typeByObject.end() && type != save.types->entries.end() &&
                                listed->second == static_cast<std::int32_t>(type->index);
        cobject::Record out;
        if (loadedWith && scene != save.package.resources.end()) {
            auto loaded = cobject::readRecord(bodyOf(*scene));
            if (!loaded) {
                return std::nullopt;
            }
            out.object = currentScene(save, std::move(*loaded), lead, save.anyAnimation).object;
        } else {
            if (!sceneChainOf(lead) || !save.owners.modelName) {
                return std::nullopt;
            }
            const std::string model = save.owners.modelName(lead);
            out.object = newObjectSceneRecord(cobject::Chain::Object, model, {}, lead, save.world, save.world.clockMs(), save.anyAnimation,
                                              save.owners, &save.clipHandles)
                             .object;
            if (out.object.joints.size() == 1 && save.owners.modelJoints) {
                if (auto rest = save.owners.modelJoints(model)) {
                    out.object.joints.insert(out.object.joints.end(), rest->begin(), rest->end());
                }
            }
        }
        if (lead.x == kOffLot) {
            std::fill_n(out.object.place.begin(), 3, cobject::Word{0});
            if (!out.object.joints.empty()) {
                std::fill_n(out.object.joints.front().place.begin(), 3, cobject::Word{0});
            }
        }
        return out;
    };
    // One object's archived form, none when it can't be written. Its number is the count of parts of
    // a multi-tile object and 0 for another.
    const auto archived = [&](const World::PendingArchive& put, const World::PendingObject& pending) -> std::optional<archive::Object> {
        const auto stateOf = [&](std::int16_t id) -> const SimObject* {
            const auto it = std::find_if(put.state.begin(), put.state.end(), [&](const SimObject& o) { return o.id == id; });
            return it != put.state.end() ? &*it : nullptr;
        };
        const SimObject* lead = pending.parts.empty() ? nullptr : stateOf(pending.parts.front());
        if (lead == nullptr) {
            return std::nullopt;
        }
        archive::Object out;
        out.guid = pending.guid;
        out.value = lead->definition.guid() != pending.guid ? static_cast<std::uint32_t>(pending.parts.size()) : 0;
        try {
            for (const std::int16_t id : pending.parts) {
                const SimObject* part = stateOf(id);
                auto state = part ? partState(*part) : std::nullopt;
                if (!state) {
                    return std::nullopt;
                }
                out.parts.push_back(std::move(*state));
            }
            auto scene = sceneOf(*lead);
            if (!scene) {
                return std::nullopt;
            }
            out.scene = std::move(*scene);
        } catch (const std::exception&) {
            return std::nullopt;
        }
        return out;
    };
    for (const World::PendingArchive& pending : save.world.pendingArchives()) {
        if (!pending.record.empty()) {
            save.counts.archives.push_back({pending.id, pending.owner, pending.record, pending.pictures});
            continue;
        }
        archive::Record record;
        bool whole = !pending.objects.empty();
        for (const World::PendingObject& object : pending.objects) {
            auto made = archived(pending, object);
            if (!made) {
                whole = false;
                break;
            }
            record.objects.push_back(std::move(*made));
        }
        // Each material whose name starts with "#" ("#0x<group>!<name>") adds the keys of its TXMT and TXTR,
        // named after the material, object by object and in the scene record's order. The lot's own
        // materials among them are copied too, or a painting would lose its picture.
        std::vector<archive::PictureCopy> pictures;
        for (const archive::Object& o : record.objects) {
            for (const cobject::NodeMaterials& node : o.scene.object.materials) {
                for (const auto& [material, subset] : node.subsets) {
                    if (material.empty() || material[0] != '#') {
                        continue;
                    }
                    const std::size_t bang = material.find('!');
                    const std::string name = bang != std::string::npos ? material.substr(bang + 1) : material;
                    for (const auto& [type, suffix] : {std::pair{archive::kMaterialKey, "_txmt"}, std::pair{archive::kTextureKey, "_txtr"}}) {
                        const hash::ScenegraphKey key = hash::scenegraphKey(name + suffix);
                        record.keys.push_back({type, key.instance, key.instanceHigh});
                        if (auto own = lotPicturePart(save, name, record.keys.back()); !own.empty()) {
                            pictures.push_back({type == archive::kMaterialKey ? archive::kMaterialCopy : archive::kTextureCopy,
                                                static_cast<std::uint32_t>(record.keys.size()), std::move(own)});
                        }
                    }
                }
            }
        }
        try {
            if (whole) {
                save.counts.archives.push_back({pending.id, pending.owner, archive::writeRecord(record), std::move(pictures)});
                continue;
            }
        } catch (const std::exception&) {
        }
        ++save.counts.archivesLeftOut;
    }
}

void nameAwaitedClips(SaveState& save) {
    std::unordered_map<std::uint32_t, const dbpf::StoredResource*> scenes;
    for (const dbpf::StoredResource& resource : save.package.resources) {
        if (resource.key.type == types::kSceneObject) {
            scenes.emplace(resource.key.instance, &resource);
        }
    }
    for (dbpf::StoredResource& resource : save.package.resources) {
        const auto id = static_cast<std::int32_t>(resource.key.instance);
        if (resource.key.type != types::kSavedPerson || !save.done.contains(id) || save.keptStacks.contains(id)) {
            continue;
        }
        const SimObject* sim = save.world.find(static_cast<std::int16_t>(id));
        const auto awaiting = sim != nullptr ? frameAwaitingClip(*sim) : std::nullopt;
        if (sim == nullptr || (!awaiting && !sim->resumedClip)) {
            continue;
        }
        const auto scene = scenes.find(resource.key.instance);
        const std::int32_t handle = scene != scenes.end() ? savedClipHandle(*scene->second, awaiting ? sim->animation->name : sim->resumedClip->name) : 0;
        xobj::SavedObject record = xobj::parse(bodyOf(resource), xobj::kWrittenVersion, xobj::RecordKind::Person);
        if (!record.tail) {
            continue;
        }
        for (std::size_t at = 0; at < record.tail->stack.size(); ++at) {
            std::int32_t& value = record.tail->stack[at].value3;
            if (awaiting == at) {
                value = handle;
            } else if (isSimClipHandle(value)) {
                // The lowest bit only says whether the clip is mirrored.
                value = ((value ^ handle) & ~1) == 0 ? handle : 0;
            }
        }
        resource = dbpf::storeResource(resource.key, xobj::write(record, xobj::RecordKind::Person));
    }
}

void writeRoutingAggregates(SaveState& save) {
    for (dbpf::StoredResource& resource : save.package.resources) {
        if (resource.key.type != lotrecords::kRoutingAggregateType) {
            continue;
        }
        const auto id = static_cast<std::int32_t>(resource.key.instance);
        const SimObject* sim = id > 0 && id <= 0x7FFF ? save.world.find(static_cast<std::int16_t>(id)) : nullptr;
        if (sim == nullptr || !sim->isPerson() || save.keptStacks.contains(id)) {
            continue;
        }
        auto aggregate = lotrecords::readRoutingAggregate(bodyOf(resource));
        if (!aggregate) {
            continue;
        }
        aggregate->objects = 0;
        aggregate->objectBytes.clear();
        aggregate->extra.reset();
        aggregate->list.assign(sim->destinations.begin(), sim->destinations.end());
        const auto& frames = sim->thread.frames;
        for (std::size_t at = 0; at < frames.size() && aggregate->objects < static_cast<std::int32_t>(lotrecords::kMostRoutes); ++at) {
            const auto route = routeInProgress(*sim, at);
            if (!route) {
                continue;
            }
            const auto bytes = lotrecords::writeRouteObject(*route);
            aggregate->objectBytes.insert(aggregate->objectBytes.end(), bytes.begin(), bytes.end());
            ++aggregate->objects;
            const Walking* walk = walkOf(*sim, at);
            if (walk != nullptr && walk->pause) {
                const Walking::Pause& pause = *walk->pause;
                aggregate->extra = savedPause({pause.caller, pause.words[0], pause.words[1], pause.words[2]});
            } else if (walk == nullptr && frames[at].resumedPause) {
                aggregate->extra = savedPause(*frames[at].resumedPause);
            }
        }
        resource = dbpf::storeResource(resource.key, lotrecords::writeRoutingAggregate(*aggregate));
        save.counts.routes += aggregate->objects > 0 ? 1 : 0;
    }
}

} // namespace lot_save_detail

} // namespace ts2::sim
