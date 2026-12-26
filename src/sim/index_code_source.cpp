#include "sim/index_code_source.hpp"

#include <algorithm>

#include "diag/log.hpp"
#include "formats/bcon.hpp"
#include "formats/fwav.hpp"
#include "formats/glob.hpp"
#include "formats/hash.hpp"
#include "formats/image.hpp"
#include "formats/objd.hpp"
#include "formats/person_slots.hpp"
#include "formats/propset.hpp"
#include "formats/resource_types.hpp"
#include "formats/slot.hpp"
#include "formats/str.hpp"
#include "sim/world.hpp"

#include <exception>
#include <format>

namespace ts2::sim {

namespace {

constexpr std::uint32_t kBehaviorConstants = 0x42434F4E;
constexpr std::uint32_t kSemiGlobalReference = 0x474C4F42;
constexpr std::uint8_t kUsEnglish = 1;
// The type new Sims are made from. Its own trees serve Sims whose files carry none.
constexpr std::uint32_t kTemplatePersonGuid = 0x7FD96B54;

std::uint64_t groupInstance(std::uint32_t group, std::uint16_t instance) {
    return static_cast<std::uint64_t>(group) << 32 | instance;
}

} // namespace

IndexCodeSource::IndexCodeSource(content::ResourceIndex& index) : index_(index) {
    for (const auto& r : index_.resources()) {
        if (r.entry.key.type == types::kBehavior) {
            groupsWithTrees_.insert(r.entry.key.group);
        }
        if (r.entry.key.type != kSemiGlobalReference) {
            continue;
        }
        try {
            const auto glob = glob::parse(index_.read(r));
            semiGlobals_.emplace(r.entry.key.group, hash::groupId(glob.semiGlobalName));
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("objects: a semi-global reference that can't be read is left out: ") + ex.what());
        }
    }
}

std::uint32_t IndexCodeSource::privateCodeGroup(std::uint32_t group) {
    objectType(0);  // finds the Sims' groups the first time
    const auto sim = simGroups_.find(group);
    if (sim == simGroups_.end()) {
        return group;
    }
    constexpr std::uint16_t kNpcTemplateType = 0x10;
    const ObjectType* original = sim->second != 0 ? objectType(sim->second) : nullptr;
    if (original != nullptr && original->definition.field(objd::field::kType) != kNpcTemplateType) {
        return group;
    }
    if (original != nullptr && groupsWithTrees_.contains(original->group)) {
        return original->group;
    }
    if (original == nullptr && groupsWithTrees_.contains(group)) {
        return group;
    }
    const ObjectType* templatePerson = objectType(kTemplatePersonGuid);
    return templatePerson != nullptr ? templatePerson->group : group;
}

std::shared_ptr<const bhav::Behavior> IndexCodeSource::behavior(std::uint32_t group,
                                                                std::uint16_t instance) {
    group = privateCodeGroup(group);
    const std::uint64_t key = groupInstance(group, instance);
    if (const auto it = behaviors_.find(key); it != behaviors_.end()) {
        return it->second;
    }

    std::shared_ptr<const bhav::Behavior> parsed;
    // A broken tree counts as missing, once, so it can't throw out of whatever needed it.
    if (const auto* r = index_.find({types::kBehavior, group, instance, 0})) {
        try {
            parsed = std::make_shared<const bhav::Behavior>(bhav::parse(index_.read(*r)));
        } catch (const std::exception& ex) {
            diag::warning(std::format("tree 0x{:08X} 0x{:04X} can't be read: {}", group, instance, ex.what()));
        }
    }
    behaviors_.emplace(key, parsed);
    return parsed;
}

std::shared_ptr<const ttab::InteractionTable> IndexCodeSource::interactionTable(std::uint32_t group,
                                                                               std::uint16_t instance) {
    const std::uint64_t key = groupInstance(group, instance);
    if (const auto it = interactionTables_.find(key); it != interactionTables_.end()) {
        return it->second;
    }
    std::shared_ptr<const ttab::InteractionTable> parsed;
    if (const auto* r = index_.find({types::kInteractionTable, group, instance, 0})) {
        try {
            parsed = std::make_shared<const ttab::InteractionTable>(ttab::parse(index_.read(*r)));
        } catch (const std::exception& ex) {
            diag::warning(std::format("interaction table 0x{:08X} 0x{:04X} can't be read: {}", group, instance, ex.what()));
        }
    }
    interactionTables_.emplace(key, parsed);
    return parsed;
}

const std::vector<std::int16_t>* IndexCodeSource::constants(std::uint32_t group,
                                                           std::uint16_t instance) {
    group = privateCodeGroup(group);
    const std::uint64_t key = groupInstance(group, instance);
    auto it = constants_.find(key);
    if (it == constants_.end()) {
        std::optional<std::vector<std::int16_t>> values;
        if (const auto* r = index_.find({kBehaviorConstants, group, instance, 0})) {
            try {
                values = bcon::parse(index_.read(*r)).values;
            } catch (const std::exception& ex) {
                diag::warning(std::format("constants 0x{:08X} 0x{:04X} can't be read: {}", group, instance, ex.what()));
            }
        }
        it = constants_.emplace(key, std::move(values)).first;
    }
    return it->second ? &*it->second : nullptr;
}

const std::vector<objf::Function>* IndexCodeSource::objectFunctions(const ObjectType& type) {
    const std::uint32_t group = privateCodeGroup(type.group);
    const std::uint64_t key = groupInstance(group, type.instance);
    auto it = objectFunctions_.find(key);
    if (it == objectFunctions_.end()) {
        std::optional<std::vector<objf::Function>> functions;
        if (const auto* r = index_.find({objf::kType, group, type.instance, 0})) {
            try {
                functions = objf::parse(index_.read(*r));
            } catch (const std::exception& ex) {
                diag::warning(std::format("object functions 0x{:08X} 0x{:04X} can't be read: {}",
                                          group, type.instance, ex.what()));
            }
        }
        it = objectFunctions_.emplace(key, std::move(functions)).first;
    }
    return it->second ? &*it->second : nullptr;
}

const std::vector<std::uint32_t>& IndexCodeSource::objectTypeGuids() {
    objectType(0);  // reads the object types the first time
    return objectTypeGuids_;
}

std::optional<std::filesystem::path> IndexCodeSource::customPackage(std::uint32_t guid) {
    const ObjectType* type = objectType(guid);
    return type != nullptr ? index_.customPackage({types::kObjectDefinition, type->group, type->instance, 0}) : std::nullopt;
}

std::vector<std::uint32_t> IndexCodeSource::objectDefinitionGuids() {
    objectType(0);  // reads the object types the first time
    std::vector<DefinitionSource> listed;
    for (const DefinitionSource& source : definitionSources_) {
        if (!definitionPackages_ || definitionPackages_(source.package)) {
            listed.push_back(source);
        }
    }
    const auto rank = [this](std::size_t package) { return definitionRank_ ? definitionRank_(package) : 0; };
    std::ranges::stable_sort(listed, [&](const DefinitionSource& a, const DefinitionSource& b) {
        if (a.package == b.package) {
            return a.offset < b.offset;
        }
        const int ra = rank(a.package), rb = rank(b.package);
        return ra != rb ? ra < rb : a.package > b.package;
    });
    std::vector<std::uint32_t> guids;
    std::unordered_set<std::uint32_t> seen;
    for (const DefinitionSource& source : listed) {
        if (seen.insert(source.guid).second) {
            guids.push_back(source.guid);
        }
    }
    // An override takes its definition out of the list and adds it again at the end.
    for (const std::uint32_t guid : overriddenGuids_) {
        if (const auto it = std::ranges::find(guids, guid); it != guids.end()) {
            guids.erase(it);
            guids.push_back(guid);
        }
    }
    return guids;
}

bool IndexCodeSource::setDefinitionField(std::uint32_t guid, std::size_t field, std::uint32_t value) {
    objectType(0);  // reads the object types the first time
    const auto it = objectTypes_.find(guid);
    if (it == objectTypes_.end()) {
        return false;
    }
    it->second.definition.setScriptField(field, value);
    return true;
}

const ObjectType* IndexCodeSource::addMadeObjectType(ObjectType type) {
    objectType(0);  // the saved types first, so a made one never hides one of them
    const auto [it, added] = objectTypes_.try_emplace(type.definition.guid(), std::move(type));
    return added ? &it->second : nullptr;
}

namespace {

// The SLOT `slotsId` of `group`, none when it is missing or can't be read.
std::optional<slot::Slots> readSlots(content::ResourceIndex& index, std::uint32_t group, std::uint16_t slotsId) {
    if (slotsId == 0) {
        return std::nullopt;
    }
    const auto* s = index.find({types::kSlots, group, slotsId, 0});
    if (s == nullptr) {
        return std::nullopt;
    }
    try {
        return slot::parse(index.read(*s));
    } catch (const std::exception& ex) {
        diag::warnOnce(std::string("objects: slots that can't be read are left out: ") + ex.what());
        return std::nullopt;
    }
}

void setSlots(ObjectType& type, const slot::Slots& slots) {
    type.containerSlots = slots.containerCount();
    type.routingSlots.clear();
    type.containerSlotEntries.clear();
    type.targetSlots.clear();
    for (const auto& entry : slots.entries) {
        if (entry.type == slot::kRoutingSlot) {
            type.routingSlots.push_back(entry);
        } else if (entry.type == slot::kContainerSlot) {
            type.containerSlotEntries.push_back(entry);
            slot::settleContainerSlot(type.containerSlotEntries.back());
        } else if (entry.type == slot::kTargetSlot) {
            type.targetSlots.push_back(entry);
        }
    }
}

} // namespace

void IndexCodeSource::takeOriginalSlots() {
    for (auto& [guid, type] : objectTypes_) {
        if (type.definition.field(objd::field::kType) != kPersonType) {
            continue;
        }
        const auto original = objectTypes_.find(objd::originalGuid(type.definition));
        if (original == objectTypes_.end() || original->first == guid) {
            continue;
        }
        const std::uint16_t slotsId = type.definition.field(objd::field::kSlotsId);
        const auto own = readSlots(index_, type.group, slotsId);
        if (!own) {
            continue;
        }
        const auto from = readSlots(index_, original->second.group, slotsId);
        if (from && objd::takesOriginalSlots(type.definition, own->entries.size(), original->second.definition, from->entries.size())) {
            setSlots(type, *from);
        }
    }
}

ObjectType IndexCodeSource::readType(const content::ResourceIndex::Resource& r, objd::ObjectDefinition definition, const ObjectType* replacing) {
    const std::uint32_t id = definition.guid();
    ObjectType slotted;
    if (const auto slots = readSlots(index_, r.entry.key.group, definition.field(objd::field::kSlotsId))) {
        setSlots(slotted, *slots);
    }
    if (const std::uint16_t oldId = replacing ? replacing->definition.field(objd::field::kMultiTileMasterId) : 0; oldId != 0) {
        if (const auto old = multiTilePartGuids_.find(static_cast<std::uint64_t>(replacing->group) << 16 | oldId); old != multiTilePartGuids_.end()) {
            std::erase(old->second, id);
        }
    }
    const std::uint16_t multiTileId = definition.field(objd::field::kMultiTileMasterId);
    if (multiTileId != 0 && definition.field(objd::field::kMultiTileSubIndex) == 0xFFFF) {
        multiTileMasters_.try_emplace(static_cast<std::uint64_t>(r.entry.key.group) << 16 | multiTileId, id);
    } else if (multiTileId != 0 && (replacing != nullptr || !objectTypes_.contains(id))) {
        multiTilePartGuids_[static_cast<std::uint64_t>(r.entry.key.group) << 16 | multiTileId].push_back(id);
    }
    return ObjectType{r.entry.key.group, std::move(definition), static_cast<std::uint16_t>(r.entry.key.instance),
                      slotted.containerSlots, std::move(slotted.routingSlots), std::move(slotted.containerSlotEntries),
                      std::move(slotted.targetSlots)};
}

const ObjectType* IndexCodeSource::objectType(std::uint32_t guid) {
    if (!objectTypesLoaded_) {
        objectTypesLoaded_ = true;
        std::vector<const content::ResourceIndex::Resource*> overrides;
        for (const auto& r : index_.resources()) {
            if (r.entry.key.type != types::kObjectDefinition) {
                continue;
            }
            const std::size_t package = index_.packageNumber(r.package);
            if (overridePackages_ && overridePackages_(package)) {
                overrides.push_back(&r);
                continue;
            }
            if (typePackages_ && !typePackages_(package)) {
                continue;
            }
            try {
                objd::ObjectDefinition definition = objd::parse(index_.read(r));
                const std::uint32_t id = definition.guid();
                definitionSources_.push_back({id, package, r.entry.offset});
                ObjectType type = readType(r, std::move(definition), nullptr);
                if (type.definition.field(objd::field::kType) == kPersonType &&
                    index_.packagePath(r.package).parent_path().filename() == "Characters") {
                    constexpr std::size_t kOriginalGuidLow = 0x46, kOriginalGuidHigh = 0x47;
                    simGroups_.try_emplace(r.entry.key.group,
                                           type.definition.field(kOriginalGuidLow) |
                                               static_cast<std::uint32_t>(type.definition.field(kOriginalGuidHigh)) << 16);
                }
                if (objectTypes_.try_emplace(id, std::move(type)).second) {
                    objectTypeGuids_.push_back(id);
                }
            } catch (const std::exception& ex) {
                diag::warnOnce(std::string("objects: an object definition that can't be read is left out: ") + ex.what());
            }
        }
        // The game reads each override package's definitions in the order their data sits in it.
        std::ranges::stable_sort(overrides, [this](const content::ResourceIndex::Resource* a, const content::ResourceIndex::Resource* b) {
            const std::size_t pa = index_.packageNumber(a->package), pb = index_.packageNumber(b->package);
            return pa != pb ? pa < pb : a->entry.offset < b->entry.offset;
        });
        for (const auto* r : overrides) {
            try {
                objd::ObjectDefinition definition = objd::parse(index_.read(*r));
                const std::uint32_t id = definition.guid();
                const auto replaced = objectTypes_.find(id);
                if (replaced != objectTypes_.end()) {
                    replaced->second = readType(*r, std::move(definition), &replaced->second);
                    overriddenGuids_.push_back(id);
                }
            } catch (const std::exception& ex) {
                diag::warnOnce(std::string("objects: an override object definition that can't be read is left out: ") + ex.what());
            }
        }
        takeOriginalSlots();
    }
    const auto it = objectTypes_.find(guid);
    return it != objectTypes_.end() ? &it->second : nullptr;
}

const std::map<std::string, std::string>* IndexCodeSource::ageData(std::uint32_t group) {
    constexpr std::uint32_t kAgeData = 0xAC598EAC;
    auto it = ageData_.find(group);
    if (it == ageData_.end()) {
        std::optional<std::map<std::string, std::string>> properties;
        if (const auto* r = index_.find({kAgeData, group, 1, 0})) {
            try {
                properties = propset::parse(index_.read(*r));
            } catch (const std::exception& ex) {
                diag::warning(std::format("age data 0x{:08X} can't be read: {}", group, ex.what()));
            }
        }
        it = ageData_.emplace(group, std::move(properties)).first;
    }
    return it->second ? &*it->second : nullptr;
}

bool IndexCodeSource::hasResource(const scenegraph::Link& key) {
    return index_.find({key.type, key.group, key.instance, key.instanceHigh}) != nullptr;
}

std::optional<std::vector<std::uint8_t>> IndexCodeSource::characterResource(std::uint32_t type, std::uint32_t group) {
    const auto* r = index_.find({type, group, 1, 0});
    if (r == nullptr) {
        return std::nullopt;
    }
    try {
        return index_.read(*r);
    } catch (const std::exception& ex) {
        diag::warning(std::format("resource 0x{:08X} of 0x{:08X} can't be read: {}", type, group, ex.what()));
        return std::nullopt;
    }
}

std::vector<std::pair<std::uint32_t, std::vector<std::uint8_t>>> IndexCodeSource::groupResources(std::uint32_t type,
                                                                                                    std::uint32_t group) {
    std::vector<std::pair<std::uint32_t, const content::ResourceIndex::Resource*>> found;
    for (const auto& r : index_.resources()) {
        if (r.entry.key.type == type && r.entry.key.group == group) {
            found.emplace_back(r.entry.key.instance, &r);
        }
    }
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<std::pair<std::uint32_t, std::vector<std::uint8_t>>> out;
    for (const auto& [instance, r] : found) {
        try {
            out.emplace_back(instance, index_.read(*r));
        } catch (const std::exception& ex) {
            diag::warning(std::format("resource 0x{:08X} of 0x{:08X} can't be read: {}", type, group, ex.what()));
        }
    }
    return out;
}

std::vector<std::pair<dbpf::ResourceKey, std::vector<std::uint8_t>>> IndexCodeSource::everyGroupResource(std::uint32_t group) {
    std::vector<std::pair<dbpf::ResourceKey, std::vector<std::uint8_t>>> out;
    for (const auto& r : index_.resources()) {
        if (r.entry.key.group == group) {
            out.emplace_back(r.entry.key, index_.read(r));
        }
    }
    return out;
}

const fcns::Tunings* IndexCodeSource::tunings() {
    constexpr std::uint32_t kAutonomyTunings = 2;
    return tuningsAt(kAutonomyTunings);
}

const fcns::Tunings* IndexCodeSource::familyTunings() {
    constexpr std::uint32_t kFamilyTunings = 4;
    return tuningsAt(kFamilyTunings);
}

const fcns::Tunings* IndexCodeSource::tuningsAt(std::uint32_t instance) {
    constexpr std::uint32_t kTunings = 0x46434E53;
    auto it = tunings_.find(instance);
    if (it == tunings_.end()) {
        std::optional<fcns::Tunings> found;
        if (const auto* r = index_.find({kTunings, kGlobalGroup, instance, 0})) {
            try {
                found = fcns::parse(index_.read(*r));
            } catch (const std::exception& ex) {
                diag::warnOnce("tunings: tuning file " + std::to_string(instance) + " can't be read: " + ex.what());
            }
        }
        it = tunings_.emplace(instance, std::move(found)).first;
    }
    return it->second ? &*it->second : nullptr;
}

const std::vector<slot::Entry>& IndexCodeSource::globalSlots() {
    constexpr std::uint32_t kGlobalSlots = 0x64;
    if (!globalSlots_) {
        std::vector<slot::Entry> found;
        if (const auto* r = index_.find({types::kSlots, kGlobalGroup, kGlobalSlots, 0})) {
            try {
                for (const auto& entry : slot::parse(index_.read(*r)).entries) {
                    if (entry.type == slot::kRoutingSlot) {
                        found.push_back(entry);
                    }
                }
            } catch (const std::exception& ex) {
                diag::warnOnce(std::string("objects: the global slots can't be read: ") + ex.what());
            }
        }
        globalSlots_ = std::move(found);
    }
    return *globalSlots_;
}

const ObjectType* IndexCodeSource::multiTileMaster(const ObjectType& part) {
    const std::uint16_t multiTileId = part.definition.field(objd::field::kMultiTileMasterId);
    if (multiTileId == 0) {
        return nullptr;
    }
    objectType(0);  // loads the types (and masters) on first use
    const auto it = multiTileMasters_.find(static_cast<std::uint64_t>(part.group) << 16 | multiTileId);
    return it != multiTileMasters_.end() ? objectType(it->second) : nullptr;
}

std::vector<const ObjectType*> IndexCodeSource::multiTileParts(const ObjectType& master) {
    constexpr std::size_t kLeadPartField = 0x3F, kLevelOffsetField = 0x38;
    const std::uint16_t multiTileId = master.definition.field(objd::field::kMultiTileMasterId);
    if (multiTileId == 0) {
        return {};
    }
    objectType(0);  // loads the types (and parts) on first use
    const auto it = multiTilePartGuids_.find(static_cast<std::uint64_t>(master.group) << 16 | multiTileId);
    if (it == multiTilePartGuids_.end()) {
        return {};
    }
    std::vector<const ObjectType*> parts;
    for (const std::uint32_t guid : it->second) {
        if (const ObjectType* part = objectType(guid)) {
            parts.push_back(part);
        }
    }
    auto lead = std::ranges::find_if(parts, [](const ObjectType* p) { return p->definition.field(kLeadPartField) != 0; });
    // Without a part marked as lead, the one on the object's first tile and level is.
    if (lead == parts.end()) {
        lead = std::ranges::find_if(parts, [](const ObjectType* p) {
            return p->definition.field(objd::field::kMultiTileSubIndex) == 0 && p->definition.field(kLevelOffsetField) == 0;
        });
    }
    if (lead == parts.end()) {
        return {};
    }
    std::rotate(parts.begin(), lead, lead + 1);
    return parts;
}

const std::vector<std::string>& IndexCodeSource::strings(std::uint32_t type, std::uint32_t group, std::uint16_t instance, Texts texts) {
    const auto key = std::tuple{type, group, instance, texts};
    auto it = strings_.find(key);
    if (it == strings_.end()) {
        std::vector<std::string> values;
        if (const auto* r = index_.find({type, group, instance, 0})) {
            try {
                const str::StringTable table = str::parse(index_.read(*r));
                const auto entries = texts == Texts::Shown ? table.inLanguage(str::textLanguage()) : table.forLanguage(kUsEnglish);
                for (const str::Entry* entry : entries) {
                    values.push_back(texts == Texts::Descriptions ? entry->description : entry->value);
                }
            } catch (const std::exception& ex) {
                diag::warning(std::format("strings 0x{:08X} 0x{:08X} 0x{:04X} can't be read: {}",
                                          type, group, instance, ex.what()));
            }
        } else if (type == types::kStringTable && texts != Texts::Descriptions && textTables_) {
            values = textTables_(group, instance);
        }
        it = strings_.emplace(key, std::move(values)).first;
    }
    return it->second;
}

std::optional<std::string> IndexCodeSource::string(std::uint32_t group, std::uint16_t instance, std::size_t index) {
    const auto& values = strings(types::kStringTable, group, instance);
    return index < values.size() ? std::optional<std::string>(values[index]) : std::nullopt;
}

std::optional<std::string> IndexCodeSource::dataName(std::uint32_t group, std::uint16_t instance, std::size_t index) {
    const auto& values = strings(types::kStringTable, group, instance, Texts::English);
    return index < values.size() ? std::optional<std::string>(values[index]) : std::nullopt;
}

std::optional<std::string> IndexCodeSource::stringDescription(std::uint32_t group, std::uint16_t instance, std::size_t index) {
    const auto& values = strings(types::kStringTable, group, instance, Texts::Descriptions);
    return index < values.size() ? std::optional<std::string>(values[index]) : std::nullopt;
}

std::optional<std::string> IndexCodeSource::soundFile(std::uint32_t group, std::uint16_t instance) {
    const auto [it, isNew] = soundFiles_.try_emplace(groupInstance(group, instance));
    if (const auto* r = isNew ? index_.find({types::kSoundName, group, instance, 0}) : nullptr) {
        try {
            it->second = fwav::soundName(index_.read(*r));
        } catch (const std::exception& ex) {
            diag::warning(std::format("sound name 0x{:08X} 0x{:04X} can't be read: {}", group, instance, ex.what()));
        }
    }
    return it->second;
}

std::optional<std::string> IndexCodeSource::catalogString(std::uint32_t group, std::uint16_t instance, std::size_t index) {
    const auto& values = strings(types::kCatalogString, group, instance);
    return index < values.size() ? std::optional<std::string>(values[index]) : std::nullopt;
}

std::optional<tga::Pixels> IndexCodeSource::image(std::uint32_t group, std::uint32_t instance, std::uint32_t maxSide) {
    const auto* r = index_.find({types::kImage, group, instance, 0});
    if (r == nullptr) {
        return std::nullopt;
    }
    try {
        return image::decode(index_.read(*r), maxSide);
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

std::optional<std::string> IndexCodeSource::interactionString(std::uint32_t group, std::uint16_t instance, std::size_t index) {
    const auto& values = strings(types::kInteractionStrings, group, instance);
    return index < values.size() ? std::optional<std::string>(values[index]) : std::nullopt;
}

std::optional<std::uint16_t> IndexCodeSource::behaviorByName(std::uint32_t group,
                                                             const std::string& name) {
    group = privateCodeGroup(group);
    if (!behaviorNamesLoaded_) {
        behaviorNamesLoaded_ = true;
        for (const auto& r : index_.resources()) {
            if (r.entry.key.type != types::kBehavior) {
                continue;
            }
            const auto bhavInstance = static_cast<std::uint16_t>(r.entry.key.instance);
            auto code = behavior(r.entry.key.group, bhavInstance);
            if (!code) {
                continue;
            }
            auto& names = behaviorNames_[r.entry.key.group];
            const auto [it, inserted] = names.try_emplace(code->name, bhavInstance);
            if (!inserted && bhavInstance < it->second) {
                it->second = bhavInstance;
            }
        }
    }
    const auto group_it = behaviorNames_.find(group);
    if (group_it == behaviorNames_.end()) {
        return std::nullopt;
    }
    const auto it = group_it->second.find(name);
    if (it == group_it->second.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::uint32_t IndexCodeSource::semiGlobalGroup(std::uint32_t objectGroup) {
    const auto it = semiGlobals_.find(objectGroup);
    return it != semiGlobals_.end() ? it->second : objectGroup;
}

} // namespace ts2::sim
