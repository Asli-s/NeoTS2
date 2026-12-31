#include "sim/hood_save.hpp"

#include "formats/famt.hpp"
#include "formats/fami.hpp"
#include "formats/lot_records.hpp"
#include "formats/lot_description.hpp"
#include "formats/ngbh.hpp"
#include "formats/qfs.hpp"
#include "formats/resource_types.hpp"
#include "formats/sdsc.hpp"
#include "formats/srel.hpp"
#include "formats/str.hpp"
#include "formats/weather.hpp"
#include "sim/clock.hpp"
#include "sim/hood_save_detail.hpp"
#include "sim/household_combine.hpp"
#include "sim/lot_businesses.hpp"
#include "sim/lot_world.hpp"
#include "sim/made_household.hpp"
#include "sim/move_in_rules.hpp"
#include "sim/relationship_table.hpp"
#include "sim/world.hpp"

#include <algorithm>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace ts2::sim {

namespace {

using hoodsave::bodyOf;

// A shipped lot's older record is upgraded as the game saves it.
std::optional<nhood::LotDescriptionRecord> readDescription(const dbpf::StoredResource& resource) {
    const auto body = bodyOf(resource);
    auto record = nhood::readLotDescriptionRecord(body);
    return record ? record : nhood::readOlderLotDescriptionRecord(body);
}

void renameFromBuilding(nhood::LotDescriptionRecord& apartment, const World& world) {
    const SavedNeighborhood* hood = world.savedNeighborhood();
    if (hood == nullptr || apartment.own.type != lot_type::kApartment) {
        return;
    }
    const auto building = hood->lotNames.find(apartment.value1);
    if (building == hood->lotNames.end() || building->second != apartment.own.name) {
        return;
    }
    for (const auto& [lot, family, controlRoom, roommate] : world.lotApartments(apartment.value1)) {
        if (lot == static_cast<std::uint32_t>(apartment.id)) {
            apartment.own.name = apartmentName(building->second, family);
            return;
        }
    }
}

std::string shownName(const dbpf::PackageImage& hood) {
    constexpr dbpf::ResourceKey kName{types::kCatalogString, 0xFFFFFFFF, 1, 0};
    const auto at = std::ranges::find(hood.resources, kName, &dbpf::StoredResource::key);
    if (at == hood.resources.end()) {
        return {};
    }
    try {
        const str::StringTable table = str::parse(bodyOf(*at));
        const auto texts = table.inLanguage(str::textLanguage());
        return texts.empty() ? std::string{} : texts.front()->value;
    } catch (const std::runtime_error&) {
        return {};
    }
}

// The record keeps its name, and a missing or broken one is made anew. Returns whether the package changed.
bool saveWeather(dbpf::PackageImage& hood, const World& world) {
    constexpr std::uint32_t kFirstNamedVersion = 3;
    const auto at = std::ranges::find(hood.resources, weather::kNeighborhoodKey, &dbpf::StoredResource::key);
    std::vector<std::uint8_t> before;
    std::optional<std::string> name;
    if (at != hood.resources.end()) {
        try {
            before = bodyOf(*at);
            const weather::Weather saved = weather::parse(before);
            // The game's name for an older record it upgrades.
            name = saved.version < kFirstNamedVersion ? std::string("WeatherInfo") : saved.name;
        } catch (const std::runtime_error&) {
            // Made anew below.
        }
    }
    weather::Weather record;
    record.name = name ? *name : "WeatherInfo for neighborhood " + shownName(hood);
    record.values = world.weather().values;
    const std::vector<std::uint8_t> body = weather::write(record);
    if (body == before) {
        return false;
    }
    dbpf::StoredResource stored = dbpf::storeResource(weather::kNeighborhoodKey, body);
    if (at != hood.resources.end()) {
        *at = std::move(stored);
    } else {
        hood.resources.push_back(std::move(stored));
        hood.dataOrder.push_back(hood.resources.size() - 1);
    }
    return true;
}

// Writes the records of families made this run that the package doesn't have yet.
void addMadeFamilies(dbpf::PackageImage& hood, const World& world, const std::set<std::uint32_t>& leftOutGuids) {
    std::set<std::uint32_t> missing = world.madeFamilies();
    for (const dbpf::StoredResource& resource : hood.resources) {
        if (resource.key.type == fami::kType) {
            missing.erase(resource.key.instance);
        }
    }
    for (const std::uint32_t id : missing) {
        NewHousehold family;
        family.name = world.familyName(id);
        std::ranges::copy_if(world.familyMemberGuids(id), std::back_inserter(family.members),
                             [&](std::uint32_t guid) { return !leftOutGuids.contains(guid); });
        family.funds = world.familyFunds(id).value_or(0);
        family.album = world.familyAlbumSet(id).value_or(0);
        family.college = world.studentHousehold(id);
        addHousehold(hood, static_cast<std::int16_t>(id), family);
    }
}

} // namespace

std::array<std::int16_t, 231> savedDescriptionPersonData(std::span<const std::int16_t> description,
                                                         std::span<const std::int16_t> sim) {
    std::array<std::int16_t, 231> out{};
    for (std::size_t i = 0; i < out.size(); ++i) {
        const std::span<const std::int16_t> from = sharedWithNeighbor(i) ? sim : description;
        out[i] = i < from.size() ? from[i] : std::int16_t{0};
    }
    return out;
}

HoodSaveCounts fillNeighborhoodPackage(dbpf::PackageImage& hood, const dbpf::PackageImage& lot, std::uint32_t lotId,
                                       const World& world, std::span<const std::int16_t> globals, const LeftOutNeighbors& notWritten,
                                       HoodPart part) {
    HoodSaveCounts counts;
    const bool sims = part != HoodPart::Place;
    const bool place = part != HoodPart::Sims;
    const std::set<std::int16_t> leftOut = notWritten.value_or(world.addedNeighbors());
    std::set<std::uint32_t> leftOutGuids;
    for (const std::int16_t id : leftOut) {
        if (const SavedNeighbor* n = world.neighbor(id)) {
            leftOutGuids.insert(n->guid);
        }
    }
    const std::optional<std::uint32_t> household = world.lotHousehold();
    // The Sims on the lot, by neighbor id.
    std::unordered_map<std::int16_t, const SimObject*> onLot;
    world.nextAfter(0, [&](const SimObject& object) {
        if (object.isPerson()) {
            if (const std::int16_t id = world.neighborIdOf(object); id > 0) {
                onLot.emplace(id, &object);
            }
        }
        return false;
    });
    std::optional<nhood::LotInfoRecord> lotInfo;
    for (const dbpf::StoredResource& resource : lot.resources) {
        if (resource.key.type == nhood::kLotInfoType) {
            lotInfo = nhood::readLotInfo(bodyOf(resource));
            break;
        }
    }
    // A neighbor made this run gets its description and DNA first, and is then saved like the others.
    if (sims) {
        counts.newNeighbors = hoodsave::addNewDescriptions(hood, world, leftOut);
        counts.newDna = hoodsave::addNewDna(hood, world, leftOut);
        counts.changedDna = hoodsave::saveChangedDna(hood, world, leftOut);
        addMadeFamilies(hood, world, leftOutGuids);
    }
    std::map<std::uint32_t, std::size_t> relationshipRecords;
    for (std::size_t i = 0; i < hood.resources.size(); ++i) {
        if (hood.resources[i].key.type == srel::kType) {
            relationshipRecords.emplace(hood.resources[i].key.instance, i);
        }
    }
    const auto instanceOf = [](std::int16_t from, std::int16_t to) {
        return static_cast<std::uint32_t>(static_cast<std::uint16_t>(from)) << 16 | static_cast<std::uint16_t>(to);
    };
    // Each relationship record takes the values the neighbor holds now. A neighbor whose
    // relationships changed has its description saved again too, as the game does.
    std::set<std::int16_t> changed;
    std::map<std::int16_t, std::vector<std::int16_t>> made;  // new records by neighbor, unordered
    if (const std::set<std::int16_t>* neighbors = sims ? world.neighbors() : nullptr) {
        for (const std::int16_t from : *neighbors) {
            for (const std::int16_t to : world.neighborRelationshipTargets(from)) {
                const std::vector<std::int32_t>* values = world.neighborRelationshipValues(from, to);
                if (values == nullptr || leftOut.contains(from) || leftOut.contains(to)) {
                    continue;
                }
                const auto at = relationshipRecords.find(instanceOf(from, to));
                if (at == relationshipRecords.end()) {
                    // The game seldom saves an empty record (2 of 34,819 in played neighborhoods). A
                    // script's failed lookup leaves one here, so only one holding values is saved.
                    if (!values->empty()) {
                        made[from].push_back(to);
                        changed.insert(from);
                    }
                    continue;
                }
                dbpf::StoredResource& resource = hood.resources[at->second];
                const std::vector<std::uint8_t> old = bodyOf(resource);
                std::size_t leftOver = 0;
                const std::optional<srel::Record> record = srel::readRecord(old, &leftOver);
                // A failed lookup leaves an empty relationship, which must not replace the record.
                const bool onlyLookedUp = values->empty() && std::ranges::find(world.neighborRelationshipsAdded(), std::pair{from, to}) != world.neighborRelationshipsAdded().end();
                if (!record || record->values == *values || onlyLookedUp) {
                    continue;
                }
                std::vector<std::uint8_t> body = srel::writeRecord({*values});
                // Old bytes past the new end stay, as in the wants records.
                if (old.size() > body.size()) {
                    body.insert(body.end(), old.begin() + static_cast<std::ptrdiff_t>(body.size()), old.end());
                }
                resource = dbpf::storeResource(resource.key, body);
                ++counts.relationships;
                changed.insert(from);
            }
        }
    }
    // A Sim unlinked from its character loses its relationships both ways. A record neither Sim's list
    // names stays, as the game leaves it.
    std::set<std::uint32_t> unlinkedRelationships;
    if (sims) {
        const auto lists = [&world](std::int16_t from, std::int16_t to) {
            const SavedNeighbor* neighbor = world.neighbor(from);
            return neighbor != nullptr && std::ranges::any_of(neighbor->relationshipTable, [to](std::uint32_t id) { return static_cast<std::int16_t>(id) == to; });
        };
        changed.insert(world.unlinkedNeighbors().begin(), world.unlinkedNeighbors().end());
        for (const auto& [instance, at] : relationshipRecords) {
            const auto from = static_cast<std::int16_t>(instance >> 16), to = static_cast<std::int16_t>(instance & 0xFFFF);
            if ((world.unlinkedNeighbor(from) || world.unlinkedNeighbor(to)) && world.neighborRelationshipValues(from, to) == nullptr &&
                (lists(from, to) || lists(to, from))) {
                unlinkedRelationships.insert(instance);
                changed.insert(from);
            }
        }
    }
    counts.weather = place && world.lotIsHome() && saveWeather(hood, world);
    std::vector<dbpf::StoredResource> madeRecords;
    for (dbpf::StoredResource& resource : hood.resources) {
        if (!sims && resource.key.type != ngbh::kType && resource.key.type != nhood::kLotDescriptionType) {
            continue;
        }
        if (resource.key.type == sdsc::kType) {
            const auto id = static_cast<std::int16_t>(resource.key.instance);
            const auto sim = onLot.find(id);
            std::optional<sdsc::Record> record = sdsc::readUpgradedRecord(bodyOf(resource));
            if (!record) {
                continue;
            }
            constexpr std::size_t kFamilyPersonData = 0x3D;
            const bool renumbered = world.neighbor(id) != nullptr && record->personData.size() > kFamilyPersonData &&
                                    world.neighborPersonValue(id, kFamilyPersonData) != record->personData[kFamilyPersonData];
            if (sim == onLot.end() && !changed.contains(id) && !renumbered && !world.neighborPersonDataChanged(id)) {
                continue;
            }
            // The neighbor's working copy holds what scripts changed in it while the lot ran.
            std::vector<std::int16_t> description(record->personData.begin(), record->personData.end());
            for (std::size_t i = 0; i < description.size(); ++i) {
                description[i] = world.neighborPersonValue(id, i);
            }
            if (sim != onLot.end()) {
                const auto& own = sim->second->personData;
                record->personData = savedDescriptionPersonData(description, std::span<const std::int16_t>(own.begin(), own.size()));
            } else {
                std::copy_n(description.begin(), std::min(description.size(), record->personData.size()), record->personData.begin());
            }
            const SavedNeighbor* neighbor = world.neighbor(id);
            std::vector<std::uint32_t> kept, added;
            for (const std::int16_t to : world.neighborRelationshipTargets(id)) {
                if (leftOut.contains(to)) {
                    continue;
                }
                kept.push_back(static_cast<std::uint16_t>(to));
            }
            // Made since the neighborhood loaded, with a record already saved or saved now.
            const std::vector<std::int16_t>& fresh = made[id];
            for (const auto& [from, to] : world.neighborRelationshipsAdded()) {
                const std::vector<std::int32_t>* values = world.neighborRelationshipValues(from, to);
                if (from == id && ((relationshipRecords.contains(instanceOf(from, to)) && values != nullptr && !values->empty()) ||
                                   std::find(fresh.begin(), fresh.end(), to) != fresh.end())) {
                    added.push_back(static_cast<std::uint16_t>(to));
                }
            }
            record->relationships = savedRelationshipList(neighbor ? std::span<const std::uint32_t>(neighbor->relationshipTable)
                                                                   : std::span<const std::uint32_t>(record->relationships),
                                                          kept, added);
            resource = dbpf::storeResource(resource.key, sdsc::writeRecord(*record));
            ++counts.descriptions;
            for (const std::int16_t to : fresh) {
                const dbpf::ResourceKey key{srel::kType, 0xFFFFFFFF, instanceOf(id, to), 0};
                madeRecords.push_back(dbpf::storeResource(key, srel::writeRecord({*world.neighborRelationshipValues(id, to)})));
            }
        } else if (resource.key.type == fami::kType) {
            fami::Family family;
            try {
                family = fami::parse(bodyOf(resource));
            } catch (const std::runtime_error&) {
                continue;
            }
            if (family.extraBytes != 0) {
                continue;
            }
            bool rewrite = false;
            // The family living on the lot saves the lot's funds, and they become its last saved funds.
            if (household && resource.key.instance == *household && globals.size() > global::kBudgetHigh) {
                family.funds = funds(globals);
                family.funds2 = family.funds;
                rewrite = true;
                counts.family = true;
                counts.savedFunds = std::pair{resource.key.instance, family.funds};
            } else if (const auto scriptFunds = world.familyFundsSet(resource.key.instance); scriptFunds && *scriptFunds != family.funds) {
                // Another family keeps the funds a script gave it. Only the familyFunds cheat and leaving its
                // home change its last saved funds.
                family.funds = *scriptFunds;
                family.funds2 = world.familyLastSavedFundsSet(resource.key.instance).value_or(family.funds2);
                rewrite = true;
            }
            // A family that moved in this run has this lot as its home and current lot, and scripts
            // set the lot a family is on vacation at.
            if (const auto lots = world.familyLotIds(resource.key.instance);
                lots && (lots->home != family.lot || lots->current != family.currentLot || lots->vacation != family.vacationLot)) {
                family.lot = lots->home;
                family.currentLot = lots->current;
                family.vacationLot = lots->vacation;
                rewrite = true;
            }
            if (const auto album = world.familyAlbumSet(resource.key.instance); album && *album != family.id7) {
                family.id7 = *album;
                rewrite = true;
            }
            if (const auto home = world.familyHomeFlags(resource.key.instance); home && *home != (family.flags & World::kHomeFlags)) {
                family.flags = (family.flags & ~World::kHomeFlags) | *home;
                rewrite = true;
            }
            // A Sim born or made into the family joins its members, after those it had.
            std::vector<std::uint32_t> members;
            for (const std::uint32_t guid : world.familyMemberGuids(resource.key.instance)) {
                if (!leftOutGuids.contains(guid)) {
                    members.push_back(guid);
                }
            }
            if (world.hasFamily(resource.key.instance) && members != family.members) {
                family.members = std::move(members);
                rewrite = true;
                ++counts.familyMembers;
            }
            if (rewrite) {
                resource = dbpf::storeResource(resource.key, fami::write(family));
            }
        } else if (resource.key.type == famt::kType) {
            counts.familyTies = hoodsave::saveFamilyTies(resource, world, leftOut);
        } else if (resource.key.type == ngbh::kType) {
            counts.inventories =
                hoodsave::saveInventories(resource, world, leftOut, part, lotId, world.archiveOwner(InventoryKind::Lot, static_cast<std::int32_t>(lotId)));
        } else if (resource.key.type == lotrecords::kShortRecordType && notWritten) {
            counts.neighborCounter = hoodsave::saveNeighborCounter(resource, world);
        } else if (resource.key.type == nhood::kLotDescriptionType) {
            const bool played = resource.key.instance == lotId && lotInfo && place;
            const auto changes = world.lotChanges().find(static_cast<std::int32_t>(resource.key.instance));
            if (!played && changes == world.lotChanges().end()) {
                continue;
            }
            std::optional<nhood::LotDescriptionRecord> record = readDescription(resource);
            if (!record) {
                continue;
            }
            if (played) {
                record->own = *lotInfo;
                // The room light percents, by room as the game keeps them, with what scripts set.
                record->roomLights.clear();
                for (const auto& [room, percent] : world.roomLightPercents()) {
                    record->roomLights.emplace_back(static_cast<std::uint16_t>(room), static_cast<std::uint16_t>(percent));
                }
                counts.lotDescription = true;
            }
            if (changes != world.lotChanges().end()) {
                applyLotChanges(*record, changes->second);
                ++counts.changedLots;
            }
            if (played) {
                renameFromBuilding(*record, world);
            }
            resource = dbpf::storeResource(resource.key, nhood::writeLotDescriptionRecord(*record));
        }
    }
    counts.changedLots += saveBusinesses(hood, world, leftOut);
    if (!sims) {
        return counts;
    }
    for (const std::uint32_t family : world.removedFamilies()) {
        removeHousehold(hood, family);
    }
    if (!unlinkedRelationships.empty()) {
        dbpf::removeResources(hood, [&](const dbpf::ResourceKey& key) { return key.type == srel::kType && unlinkedRelationships.contains(key.instance); });
    }
    counts.groupNames = hoodsave::saveGroups(hood, world);
    counts.wants = hoodsave::saveWants(hood, world, leftOut);
    std::tie(counts.dataTables, counts.dataTablesRemoved) =
        hoodsave::saveNeighborDataTables(hood, world, leftOut);
    for (dbpf::StoredResource& resource : madeRecords) {
        hood.resources.push_back(std::move(resource));
        hood.dataOrder.push_back(hood.resources.size() - 1);
        ++counts.relationships;
    }
    return counts;
}

std::set<std::int32_t> lotsWithChangedInventories(const World& world) {
    const SavedNeighborhood* hood = world.savedNeighborhood();
    const auto same = [](const std::vector<xobj::Token>& saved, const std::vector<std::shared_ptr<InventoryToken>>& now) {
        auto at = saved.begin();
        for (const auto& t : now) {
            if (!t) {
                continue;
            }
            if (at == saved.end() || std::tie(at->guid, at->flags, at->value1, at->value2, at->value3, at->properties) !=
                                         std::tie(t->guid, t->flags, t->value1, t->value2, t->category, t->properties)) {
                return false;
            }
            ++at;
        }
        return at == saved.end();
    };
    const ngbh::Neighborhood* record = hood != nullptr ? hood->record.get() : nullptr;
    const ngbh::Inventory none{};
    std::set<std::int32_t> lots;
    for (const auto& [key, inventory] : world.usedInventories()) {
        if (key.first != InventoryKind::Lot) {
            continue;
        }
        const ngbh::Inventory* before = &none;
        if (record != nullptr) {
            const auto it = record->lots.find(key.second);
            before = it != record->lots.end() ? &it->second : &none;
        }
        if (!same(before->counted, inventory.counted) || !same(before->singular, inventory.singular)) {
            lots.insert(key.second);
        }
    }
    return lots;
}

int saveLotChanges(dbpf::PackageImage& hood, const World& world, const std::set<std::int16_t>& leftOut, std::int16_t place) {
    int changed = 0;
    for (dbpf::StoredResource& resource : hood.resources) {
        if (resource.key.type == ngbh::kType && place < 0) {
            changed += hoodsave::saveInventories(resource, world, leftOut, HoodPart::Place, 0, place);
            continue;
        }
        if (resource.key.type != nhood::kLotDescriptionType) {
            continue;
        }
        const auto changes = world.lotChanges().find(static_cast<std::int32_t>(resource.key.instance));
        if (changes == world.lotChanges().end()) {
            continue;
        }
        if (auto record = readDescription(resource)) {
            applyLotChanges(*record, changes->second);
            resource = dbpf::storeResource(resource.key, nhood::writeLotDescriptionRecord(*record));
            ++changed;
        }
    }
    return changed + saveBusinesses(hood, world, leftOut);
}

bool putNeighborhoodCamera(dbpf::PackageImage& hood, const camera::Config& rig, const savedcamera::ViewState& state) {
    const std::uint32_t instance = savedcamera::instanceOf("Neighborhood");
    const auto withView = [&](savedcamera::Record record) {
        if (!record.orbit[0]) {
            record.orbit[0].emplace().byte1 = state.freeZoom ? 1 : 0;
        }
        return savedcamera::writeRecord(savedcamera::viewRecord(record, rig, state));
    };
    for (dbpf::StoredResource& resource : hood.resources) {
        if (resource.key.type != savedcamera::kType || resource.key.instance != instance) {
            continue;
        }
        const std::vector<std::uint8_t> before = bodyOf(resource);
        const auto loaded = savedcamera::readRecord(before);
        if (!loaded || loaded->kind != savedcamera::kOrbitKind) {
            return false;
        }
        const std::vector<std::uint8_t> bytes = withView(*loaded);
        if (bytes == before) {
            return false;
        }
        resource = dbpf::storeResource(resource.key, bytes);
        return true;
    }
    hood.resources.push_back(dbpf::storeResource({savedcamera::kType, 0xFFFFFFFF, instance, 0}, withView({})));
    hood.dataOrder.push_back(hood.resources.size() - 1);
    return true;
}

} // namespace ts2::sim
