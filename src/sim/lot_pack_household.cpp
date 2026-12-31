#include "sim/lot_pack_household.hpp"

#include "diag/log.hpp"
#include "formats/fami.hpp"
#include "formats/famt.hpp"
#include "formats/long_path.hpp"
#include "formats/lot_records.hpp"
#include "formats/neighbor_remap.hpp"
#include "formats/ngbh.hpp"
#include "formats/objd.hpp"
#include "formats/objf.hpp"
#include "formats/propset.hpp"
#include "formats/qfs.hpp"
#include "formats/reference_list.hpp"
#include "formats/resource_types.hpp"
#include "formats/sdsc.hpp"
#include "formats/srel.hpp"
#include "formats/str.hpp"
#include "paths/names.hpp"
#include "sim/lot_place.hpp"
#include "sim/template_wardrobes.hpp"

#include <algorithm>
#include <array>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <tuple>
#include <unordered_set>
#include <utility>

namespace ts2::sim {

namespace {

constexpr std::uint32_t kLocalGroup = 0xFFFFFFFF;
// The Sims' own data tables carry the description's type in the instance's high word.
constexpr std::uint32_t kSimTables = sdsc::kType;
// Four words: 2, 1 (a count, as far as is known), the household's id and -1.
constexpr std::uint32_t kHouseholdLink = 0x6DB6F410;
constexpr std::uint32_t kHouseholdPicture = 0x6CD85218;
constexpr std::uint32_t kExportedInstance = 1;
// Family inventory tokens whose properties are neighbor ids: of the household, and of others.
constexpr std::uint32_t kHouseholdSimsToken = 0x4DD398A5, kOtherSimsToken = 0xEDD39930;
// A memory's subject is a GUID, its low word in property 5 and its high word in 6.
constexpr std::uint16_t kMemoryFlag = 2;
constexpr std::size_t kMemoryProperties = 12, kSubjectLow = 5, kSubjectHigh = 6;

std::vector<std::uint8_t> bodyOf(const dbpf::StoredResource& r) {
    return r.compressed ? qfs::decompress(r.bytes) : r.bytes;
}

std::uint32_t neighborInstance(std::int16_t id) {
    return static_cast<std::uint16_t>(id);
}

std::vector<std::uint8_t> words(std::span<const std::uint32_t> values) {
    std::vector<std::uint8_t> out;
    for (const std::uint32_t v : values) {
        for (int shift = 0; shift < 32; shift += 8) {
            out.push_back(static_cast<std::uint8_t>(v >> shift));
        }
    }
    return out;
}

struct HoodSim {
    const dbpf::StoredResource* stored = nullptr;
    sdsc::Record record;
};

struct Hood {
    std::map<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>, const dbpf::StoredResource*> byKey;  // type, instance, high instance
    std::map<std::int16_t, HoodSim> sims;
    std::map<std::uint32_t, std::int16_t> ids;  // by GUID
    std::map<std::int16_t, famt::SimTies> ties;
    std::map<std::int16_t, ngbh::Inventory> simInventories, familyInventories;

    const dbpf::StoredResource* find(std::uint32_t type, std::uint32_t instance, std::uint32_t high = 0) const {
        const auto it = byKey.find({type, instance, high});
        return it != byKey.end() ? it->second : nullptr;
    }
};

Hood readHood(const dbpf::PackageImage& package) {
    Hood hood;
    for (const dbpf::StoredResource& r : package.resources) {
        hood.byKey[{r.key.type, r.key.instance, r.key.instanceHigh}] = &r;
        if (r.key.type == sdsc::kType) {
            auto record = sdsc::readUpgradedRecord(bodyOf(r));
            if (!record) {
                throw std::runtime_error("a Sim's description can't be read");
            }
            hood.ids[record->guid] = record->neighborId;
            const std::int16_t id = record->neighborId;
            hood.sims[id] = {&r, std::move(*record)};
        } else if (r.key.type == famt::kType) {
            for (famt::SimTies& ties : famt::parse(bodyOf(r)).sims) {
                const std::int16_t id = ties.sim;
                hood.ties[id] = std::move(ties);
            }
        } else if (r.key.type == ngbh::kType) {
            auto record = ngbh::readAnyRecord(bodyOf(r));
            if (!record) {
                throw std::runtime_error("the neighborhood's inventories can't be read");
            }
            hood.simInventories = {std::make_move_iterator(record->neighbors.begin()), std::make_move_iterator(record->neighbors.end())};
            hood.familyInventories = {std::make_move_iterator(record->families.begin()), std::make_move_iterator(record->families.end())};
        }
    }
    return hood;
}

struct Company {
    std::set<std::int16_t> household, others;

    bool contains(std::int16_t id) const { return household.contains(id) || others.contains(id); }
    std::vector<std::int16_t> all() const {
        std::vector<std::int16_t> out(household.begin(), household.end());
        out.insert(out.end(), others.begin(), others.end());
        return out;
    }
};

// Returns whether any Sims were added.
bool addCompany(const Hood& hood, std::int16_t family, Company& company) {
    const std::size_t households = company.household.size(), others = company.others.size();
    const auto addHousehold = [&](std::int16_t id) {
        if (hood.sims.contains(id)) {
            company.household.insert(id);
            company.others.erase(id);
        }
    };
    const auto addOther = [&](std::int16_t id) {
        if (hood.sims.contains(id) && !company.household.contains(id)) {
            company.others.insert(id);
        }
    };
    if (const auto inventory = hood.familyInventories.find(family); inventory != hood.familyInventories.end()) {
        for (const xobj::Token& token : inventory->second.singular) {
            for (const std::int16_t id : token.properties) {
                if (token.guid == kHouseholdSimsToken) {
                    addHousehold(id);
                } else if (token.guid == kOtherSimsToken) {
                    addOther(id);
                }
            }
        }
    }
    for (const std::int16_t sim : company.household) {
        const auto inventory = hood.simInventories.find(sim);
        if (inventory == hood.simInventories.end()) {
            continue;
        }
        for (const xobj::Token& token : inventory->second.singular) {
            if ((token.flags & kMemoryFlag) == 0 || token.properties.size() < kMemoryProperties) {
                continue;
            }
            const auto subject = hood.ids.find(static_cast<std::uint32_t>(static_cast<std::uint16_t>(token.properties[kSubjectHigh])) << 16 |
                                               static_cast<std::uint16_t>(token.properties[kSubjectLow]));
            if (subject != hood.ids.end()) {
                addOther(subject->second);
            }
        }
    }
    // Family ties are followed from the household's Sims only, through every Sim they reach.
    std::vector<std::int16_t> open(company.household.begin(), company.household.end());
    std::set<std::int16_t> reached(open.begin(), open.end());
    while (!open.empty()) {
        const auto ties = hood.ties.find(open.back());
        open.pop_back();
        if (ties == hood.ties.end()) {
            continue;
        }
        for (const famt::Tie& tie : ties->second.ties) {
            if (hood.sims.contains(tie.other) && reached.insert(tie.other).second) {
                addOther(tie.other);
                open.push_back(tie.other);
            }
        }
    }
    return company.household.size() != households || company.others.size() != others;
}

dbpf::PackageImage emptyPackage() {
    return dbpf::readImage(emptyLotPackage());
}

void add(dbpf::PackageImage& package, dbpf::StoredResource resource) {
    resource.key.group = kLocalGroup;
    package.resources.push_back(std::move(resource));
    package.dataOrder.push_back(package.resources.size() - 1);
}

void add(dbpf::PackageImage& package, std::uint32_t type, std::uint32_t instance, std::span<const std::uint8_t> body) {
    add(package, dbpf::storeResource({type, kLocalGroup, instance, 0}, body));
}

void addSims(dbpf::PackageImage& out, const Hood& hood, const Company& company) {
    famt::FamilyTies ties;
    neighbor_remap::Tables tables;
    std::set<std::int16_t> ids;
    for (const std::int16_t id : company.all()) {
        ids.insert(id);
        const HoodSim& sim = hood.sims.at(id);
        // The game writes every description at its own version.
        dbpf::StoredResource description = sdsc::readRecord(bodyOf(*sim.stored)) ? *sim.stored : dbpf::storeResource(sim.stored->key, sdsc::writeRecord(sim.record));
        description.key.instance = sim.record.guid;
        add(out, std::move(description));
        for (const std::uint32_t towards : sim.record.relationships) {
            if (const auto* relationship = hood.find(srel::kType, neighborInstance(id) << 16 | (towards & 0xFFFF))) {
                add(out, *relationship);
            }
        }
    }
    std::vector<std::uint32_t> dna;
    for (const std::int16_t id : ids) {
        if (const auto* record = hood.find(types::kSimDna, neighborInstance(id))) {
            add(out, *record);
            dna.push_back(neighborInstance(id));
        }
        if (const auto known = hood.ties.find(id); known != hood.ties.end()) {
            ties.sims.push_back(known->second);
        }
        tables.simGuids.emplace_back(neighborInstance(id), hood.sims.at(id).record.guid);
    }
    for (const std::int16_t id : company.household) {
        tables.sims.push_back(neighborInstance(id));
        if (const auto inventory = hood.simInventories.find(id); inventory != hood.simInventories.end()) {
            add(out, ngbh::kLotSimInventoryType, neighborInstance(id), ngbh::writePackedLotInventory(inventory->second));
        }
        if (const auto* own = hood.find(types::kDataTables, neighborInstance(id), kSimTables)) {
            add(out, *own);
        }
    }
    for (const std::int16_t id : company.others) {
        tables.others.push_back(neighborInstance(id));
    }
    add(out, lotrecords::kDnaIndexType, kExportedInstance, lotrecords::writeDnaIndex(dna));
    add(out, famt::kType, kExportedInstance, famt::write(ties));
    add(out, neighbor_remap::kExportType, kExportedInstance, neighbor_remap::writeExport(tables));
}

// The entries of a wardrobe the game doesn't pack. Where several name one piece of clothing, it packs
// the one stored last in the package.
std::set<std::uint32_t> repeatedEntries(const dbpf::PackageImage& package, const Hood& hood, const std::set<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>>& wardrobe) {
    std::map<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t>, std::uint32_t> last;  // by piece of clothing
    std::set<std::uint32_t> repeated;
    for (const std::size_t at : package.dataOrder) {
        const dbpf::StoredResource& r = package.resources[at];
        if (r.key.type != kWardrobeEntryType || r.key.instanceHigh != 0 || !wardrobe.contains({r.key.type, r.key.group, r.key.instance})) {
            continue;
        }
        const dbpf::StoredResource* list = hood.find(reflist::kType, r.key.instance);
        const std::vector<scenegraph::Link> links = list != nullptr ? reflist::parse(bodyOf(*list)) : std::vector<scenegraph::Link>{};
        const std::uint32_t object = propset::number(propset::parse(bodyOf(r)), "objectidx");
        if (object >= links.size()) {
            continue;
        }
        const scenegraph::Link& piece = links[object];
        const auto [there, added] = last.try_emplace({piece.type, piece.group, piece.instance, piece.instanceHigh}, r.key.instance);
        if (!added) {
            repeated.insert(std::exchange(there->second, r.key.instance));
        }
    }
    return repeated;
}

// A packed household can't take its other lots along, so it gets their worth as money.
void addOwnedLots(const Hood& hood, std::int16_t id, std::span<const OwnedLot> ownedLots, fami::Family& family) {
    constexpr std::size_t kFamily = 0x3D;  // person data
    for (const OwnedLot& lot : ownedLots) {
        if (lot.owner <= 0 || lot.owner > std::numeric_limits<std::int16_t>::max()) {
            continue;
        }
        const auto owner = hood.sims.find(static_cast<std::int16_t>(lot.owner));
        if (owner == hood.sims.end() || owner->second.record.personData[kFamily] != id) {
            continue;
        }
        family.funds = static_cast<std::int32_t>(std::clamp<std::int64_t>(family.funds + lot.value, 0, std::numeric_limits<std::int32_t>::max()));
        family.funds2 = family.funds;
    }
}

void addFamily(dbpf::PackageImage& out, const dbpf::PackageImage& package, const Hood& hood, std::int16_t id, fami::Family family, std::uint8_t language,
               std::span<const std::uint8_t> picture, PackFor packFor, std::span<const OwnedLot> ownedLots) {
    const std::uint32_t instance = neighborInstance(id);
    if (packFor == PackFor::File) {
        family.value6 = 0;
        family.id7 = 0;  // its story album stays behind
        addOwnedLots(hood, id, ownedLots, family);
    }
    add(out, fami::kType, instance, fami::write(family));
    if (const auto* stored = hood.find(types::kStringTable, instance)) {
        const auto body = bodyOf(*stored);
        const str::StringTable table = str::parse(body);
        str::Record texts;  // without the table's name and the texts' comments
        for (const str::Entry* text : table.inLanguage(language)) {
            texts.entries.push_back({language, text->value, {}});
        }
        add(out, types::kStringTable, instance, str::writeRecord(texts));
    }
    const auto inventory = hood.familyInventories.find(id);
    if (inventory != hood.familyInventories.end()) {
        add(out, ngbh::kPackedFamilyInventoryType, kExportedInstance, ngbh::writePackedLotInventory(inventory->second));
    }
    const std::array<std::uint32_t, 4> link{2, 1, instance, 0xFFFFFFFF};
    add(out, kHouseholdLink, kExportedInstance, words(link));
    const auto wardrobe = wardrobeKeys(package, instance);
    const std::set<std::uint32_t> repeated = repeatedEntries(package, hood, wardrobe);
    for (const dbpf::StoredResource& r : package.resources) {
        if (r.key.instanceHigh == 0 && wardrobe.contains({r.key.type, r.key.group, r.key.instance}) && !repeated.contains(r.key.instance)) {
            add(out, r);
        }
    }
    if (!picture.empty()) {
        add(out, types::kImage, kHouseholdPicture, picture);
    }
}

std::vector<std::uint8_t> readFile(const std::filesystem::path& file) {
    std::ifstream in(files::longPath(file), std::ios::binary);
    if (!in) {
        throw std::runtime_error("a Sim's character file can't be opened");
    }
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

} // namespace

dbpf::PackageImage readCharacter(const std::filesystem::path& file) {
    return dbpf::readImage(readFile(file));
}

std::map<std::uint32_t, std::filesystem::path> charactersByGuid(std::span<const std::filesystem::path> characterFiles, std::set<std::uint32_t> wanted,
                                                                const std::atomic<bool>& stop) {
    std::map<std::uint32_t, std::filesystem::path> out;
    for (const auto& file : characterFiles) {
        if (stop) {
            throw std::runtime_error("stopped");
        }
        if (wanted.empty()) {
            break;
        }
        try {
            dbpf::Package package(file);
            for (const auto& entry : package.entries()) {
                if (entry.key.type != types::kObjectDefinition) {
                    continue;
                }
                const std::uint32_t guid = objd::parse(package.read(entry)).guid();
                if (wanted.erase(guid) != 0) {
                    out[guid] = file;
                }
            }
        } catch (const std::exception& ex) {
            diag::warnOnce("lot pack: a character file can't be read, " + paths::utf8Text(file.filename()) + ": " + ex.what());
        }
    }
    if (!wanted.empty()) {
        throw std::runtime_error("a Sim's character file is missing");
    }
    return out;
}

std::optional<std::pair<std::int16_t, fami::Family>> householdOn(const dbpf::PackageImage& hood, std::int32_t lot) {
    std::unordered_set<std::uint32_t> sims;
    bool allRead = true;
    for (const dbpf::StoredResource& r : hood.resources) {
        if (r.key.type == sdsc::kType) {
            try {
                sims.insert(sdsc::parse(bodyOf(r)).guid);
            } catch (const std::exception&) {
                allRead = false;
            }
        }
    }
    std::optional<std::pair<std::int16_t, fami::Family>> family;
    for (const dbpf::StoredResource& r : hood.resources) {
        if (r.key.type != fami::kType) {
            continue;
        }
        fami::Family read = fami::parse(bodyOf(r));
        if (read.lot != lot || (allRead && !fami::keepExistingMembers(r.key.instance, read, sims))) {
            continue;
        }
        const auto id = static_cast<std::int16_t>(r.key.instance);
        if (!family || fami::comesBefore(read, static_cast<std::uint16_t>(id), family->second, static_cast<std::uint16_t>(family->first))) {
            family.emplace(id, std::move(read));
        }
    }
    return family;
}

PackedHousehold packHousehold(const dbpf::PackageImage& package, std::int32_t lot, std::uint8_t language,
                              std::span<const std::filesystem::path> characterFiles, std::span<const std::uint8_t> picture,
                              const std::atomic<bool>& stop, PackFor packFor, std::span<const OwnedLot> ownedLots) {
    const Hood hood = readHood(package);
    const auto family = householdOn(package, lot);
    if (!family) {
        throw std::runtime_error("no household lives there");
    }
    Company company;
    for (const std::uint32_t guid : family->second.members) {
        if (const auto id = hood.ids.find(guid); id != hood.ids.end()) {
            company.household.insert(id->second);
        }
    }
    while (addCompany(hood, family->first, company)) {
    }

    PackedHousehold out;
    out.family = emptyPackage();
    addSims(out.family, hood, company);
    addFamily(out.family, package, hood, family->first, family->second, language, picture, packFor, ownedLots);

    std::set<std::uint32_t> guids;
    for (const std::int16_t id : company.all()) {
        guids.insert(hood.sims.at(id).record.guid);
    }
    const auto files = charactersByGuid(characterFiles, std::move(guids), stop);
    for (const std::int16_t id : company.all()) {
        if (stop) {
            throw std::runtime_error("stopped");
        }
        PackedSim sim;
        sim.guid = hood.sims.at(id).record.guid;
        sim.file = files.at(sim.guid);
        sim.character = readCharacter(sim.file);
        if (company.others.contains(id)) {
            dbpf::removeResources(sim.character, [packFor](const dbpf::ResourceKey& key) {
                return key.type != types::kObjectDefinition && (key.type != objf::kType || packFor == PackFor::File) && key.type != types::kCatalogString && key.type != types::kImage;
            });
        }
        out.sims.push_back(std::move(sim));
    }
    return out;
}

} // namespace ts2::sim
