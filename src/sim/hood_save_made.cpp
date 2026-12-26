#include "sim/hood_save.hpp"

#include "formats/famt.hpp"
#include "formats/lot_records.hpp"
#include "formats/ngbh.hpp"
#include "formats/sdsc.hpp"
#include "formats/srel.hpp"
#include "sim/hood_save_detail.hpp"
#include "sim/relationship_table.hpp"
#include "sim/world.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <vector>

namespace ts2::sim {

HoodSaveCounts fillMadeHouseholdPackage(dbpf::PackageImage& hood, const World& world) {
    HoodSaveCounts counts;
    const std::set<std::int16_t>& household = world.addedNeighbors();
    // Sims made and dropped this run are left out too, as their wants and tables can outlast them.
    std::set<std::int16_t> others;
    const auto other = [&](std::int16_t id) {
        if (!household.contains(id)) {
            others.insert(id);
        }
    };
    if (const std::set<std::int16_t>* neighbors = world.neighbors()) {
        std::ranges::for_each(*neighbors, other);
    }
    for (const auto& [id, history] : world.wantsState().histories) {
        other(id);
    }
    for (const auto& [id, tables] : world.neighborDataTablesInUse()) {
        other(id);
    }
    counts.newNeighbors = hoodsave::addNewDescriptions(hood, world, {});
    counts.newDna = hoodsave::addNewDna(hood, world, {});
    std::map<std::int16_t, std::vector<std::uint32_t>> lists;
    for (const std::int16_t from : household) {
        for (const std::int16_t to : world.neighborRelationshipTargets(from)) {
            const std::vector<std::int32_t>* values = world.neighborRelationshipValues(from, to);
            if (!household.contains(to) || values == nullptr || values->empty()) {
                continue;
            }
            const auto instance = static_cast<std::uint32_t>(static_cast<std::uint16_t>(from)) << 16 | static_cast<std::uint16_t>(to);
            const dbpf::ResourceKey key{srel::kType, 0xFFFFFFFF, instance, 0};
            // A record a broken file left at this key is replaced, never doubled.
            if (const auto old = std::ranges::find_if(hood.resources, [&](const dbpf::StoredResource& r) { return r.key == key; });
                old != hood.resources.end()) {
                *old = dbpf::storeResource(key, srel::writeRecord({*values}));
            } else {
                hood.resources.push_back(dbpf::storeResource(key, srel::writeRecord({*values})));
                hood.dataOrder.push_back(hood.resources.size() - 1);
            }
            lists[from].push_back(static_cast<std::uint16_t>(to));
            ++counts.relationships;
        }
    }
    std::map<std::int16_t, const SimObject*> onLot;
    world.nextAfter(0, [&](const SimObject& object) {
        if (const std::int16_t id = object.isPerson() ? world.neighborIdOf(object) : std::int16_t{0}; household.contains(id)) {
            onLot.emplace(id, &object);
        }
        return false;
    });
    for (dbpf::StoredResource& resource : hood.resources) {
        const auto id = static_cast<std::int16_t>(resource.key.instance);
        if (resource.key.type == sdsc::kType && household.contains(id)) {
            std::optional<sdsc::Record> record = sdsc::readUpgradedRecord(hoodsave::bodyOf(resource));
            if (!record) {
                continue;
            }
            if (const auto sim = onLot.find(id); sim != onLot.end()) {
                const auto& own = sim->second->personData;
                const std::vector<std::int16_t> description(record->personData.begin(), record->personData.end());
                record->personData = savedDescriptionPersonData(description, std::span<const std::int16_t>(own.begin(), own.size()));
            }
            const SavedNeighbor* neighbor = world.neighbor(id);
            record->relationships = savedRelationshipList(neighbor ? std::span<const std::uint32_t>(neighbor->relationshipTable)
                                                                   : std::span<const std::uint32_t>(),
                                                          {}, lists[id]);
            resource = dbpf::storeResource(resource.key, sdsc::writeRecord(*record));
            ++counts.descriptions;
        } else if (resource.key.type == famt::kType) {
            counts.familyTies = hoodsave::saveFamilyTies(resource, world, {});
        } else if (resource.key.type == ngbh::kType) {
            counts.inventories = hoodsave::saveInventories(resource, world, others, HoodPart::Sims, 0, 0);
        } else if (resource.key.type == lotrecords::kShortRecordType) {
            counts.neighborCounter = hoodsave::saveNeighborCounter(resource, world);
        }
    }
    counts.wants = hoodsave::saveWants(hood, world, others);
    std::tie(counts.dataTables, counts.dataTablesRemoved) = hoodsave::saveNeighborDataTables(hood, world, others);
    return counts;
}

} // namespace ts2::sim
