#include "sim/household_combine.hpp"

#include "content/household_wardrobes.hpp"
#include "formats/fami.hpp"
#include "formats/ngbh.hpp"
#include "formats/propset.hpp"
#include "formats/qfs.hpp"
#include "formats/reference_list.hpp"
#include "formats/sdsc.hpp"

#include <algorithm>
#include <optional>
#include <set>
#include <stdexcept>
#include <tuple>

namespace ts2::sim {

namespace {

constexpr std::size_t kFamilyPersonData = 0x3D, kPersonData43 = 0x43, kSpeciesPersonData = 0xBA;
constexpr std::uint32_t kStringsType = 0x53545223, kLocalGroup = 0xFFFFFFFF;
constexpr std::uint32_t kPregnancyToken = 0xED4CB1A4;
constexpr std::size_t kPregnancyProperties = 4, kBabiesProperty = 3;

std::vector<std::uint8_t> bodyOf(const dbpf::StoredResource& resource) {
    return resource.compressed ? qfs::decompress(resource.bytes) : resource.bytes;
}

int unbornBabies(const content::Neighborhood& hood, std::int16_t id) {
    if (!hood.record) {
        return 0;
    }
    const auto inventory = hood.record->neighbors.find(id);
    if (inventory == hood.record->neighbors.end()) {
        return 0;
    }
    for (const auto* list : {&inventory->second.singular, &inventory->second.counted}) {
        const auto token = std::ranges::find_if(*list, [](const xobj::Token& t) { return t.guid == kPregnancyToken; });
        if (token != list->end()) {
            return token->properties.size() >= kPregnancyProperties ? token->properties[kBabiesProperty] : 0;
        }
    }
    return 0;
}

dbpf::StoredResource* findResource(dbpf::PackageImage& hood, std::uint32_t type, std::uint32_t instance) {
    const auto it = std::ranges::find_if(hood.resources, [&](const dbpf::StoredResource& r) {
        return r.key.type == type && r.key.group == kLocalGroup && r.key.instance == instance && r.key.instanceHigh == 0;
    });
    return it != hood.resources.end() ? &*it : nullptr;
}

} // namespace

HouseholdCount householdCount(const content::Neighborhood& hood, std::uint32_t family) {
    HouseholdCount count;
    const auto it = hood.families.find(family);
    if (it == hood.families.end()) {
        return count;
    }
    for (const std::uint32_t guid : it->second.members) {
        // The highest id counts when two neighbors have one GUID, as in World::neighborIdWithGuid.
        const auto n = std::find_if(hood.neighbors.rbegin(), hood.neighbors.rend(), [&](const auto& entry) { return entry.second.guid == guid; });
        if (n == hood.neighbors.rend()) {
            ++count.humans;
            continue;
        }
        const auto& data = n->second.personData;
        const bool pet = data.size() > kSpeciesPersonData && data[kSpeciesPersonData] != 0;
        (pet ? count.pets : count.humans) += 1;
        (pet ? count.unbornPets : count.unbornHumans) += unbornBabies(hood, n->first);
    }
    return count;
}

CombineRefusal combineRefusal(const HouseholdCount& lot, const HouseholdCount& moving, bool lotHouseholdAway, const HouseholdLimits& limits) {
    if (lotHouseholdAway) {
        return CombineRefusal::Away;
    }
    const int humans = lot.humans + moving.humans, pets = lot.pets + moving.pets;
    const int unbornHumans = lot.unbornHumans + moving.unbornHumans, unbornPets = lot.unbornPets + moving.unbornPets;
    if (humans > limits.humans || pets > limits.pets || humans + pets > limits.sims) {
        return CombineRefusal::TooMany;
    }
    if (humans + unbornHumans > limits.humans || pets + unbornPets > limits.pets || humans + pets + unbornHumans + unbornPets > limits.sims) {
        return CombineRefusal::TooManyWithBabies;
    }
    return humans == 0 ? CombineRefusal::NoHumans : CombineRefusal::None;
}

void removeHousehold(dbpf::PackageImage& hood, std::uint32_t family) {
    for (dbpf::StoredResource& r : hood.resources) {
        if (r.key.type != ngbh::kType) {
            continue;
        }
        if (auto record = ngbh::readAnyRecord(bodyOf(r));
            record && std::erase_if(record->families, [&](const auto& entry) { return entry.first == static_cast<std::int16_t>(family); }) > 0) {
            r = dbpf::storeResource(r.key, ngbh::writeRecord(*record));
        }
    }
    // BUGFIX: the game leaves a wardrobe index whose object the wardrobe lists twice, so a
    // household given the same id later would own it. Every index filed under it goes.
    const scenegraph::Link collection{content::kCollectionType, kLocalGroup, family, 0};
    std::set<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>> wardrobe;
    std::map<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>, const dbpf::StoredResource*> lists;
    for (const dbpf::StoredResource& r : hood.resources) {
        if (r.key.type == reflist::kType) {
            lists[{r.key.group, r.key.instance, r.key.instanceHigh}] = &r;
        }
    }
    for (const dbpf::StoredResource& r : hood.resources) {
        if (r.key.type != content::kBinaryIndexType) {
            continue;
        }
        const auto list = lists.find({r.key.group, r.key.instance, r.key.instanceHigh});
        if (list == lists.end()) {
            continue;
        }
        try {
            const auto keys = content::binaryIndexKeys(propset::parse(bodyOf(r)), reflist::parse(bodyOf(*list->second)));
            if (keys && keys->collection == collection) {
                wardrobe.insert({r.key.group, r.key.instance, r.key.instanceHigh});
            }
        } catch (const std::runtime_error&) {
            continue;
        }
    }
    dbpf::removeResources(hood, [&](const dbpf::ResourceKey& key) {
        const bool ownInstance = key.group == kLocalGroup && key.instance == family && key.instanceHigh == 0;
        if (ownInstance && (key.type == fami::kType || key.type == fami::kHistoryType || key.type == kStringsType ||
                            key.type == content::kCollectionType || key.type == reflist::kType)) {
            return true;
        }
        return (key.type == content::kBinaryIndexType || key.type == reflist::kType) && wardrobe.contains({key.group, key.instance, key.instanceHigh});
    });
}

std::string combineHouseholds(dbpf::PackageImage& hood, std::uint32_t moving, std::uint32_t lot, const JoiningClothes& clothes) {
    try {
        if (moving == lot) {
            return "a household can't be added to itself";
        }
        dbpf::StoredResource* movingRecord = findResource(hood, fami::kType, moving);
        dbpf::StoredResource* lotRecord = findResource(hood, fami::kType, lot);
        if (movingRecord == nullptr || lotRecord == nullptr) {
            return "a household's family record is not in the neighborhood's package";
        }
        fami::Family from = fami::parse(bodyOf(*movingRecord)), to = fami::parse(bodyOf(*lotRecord));
        if (from.extraBytes != 0 || to.extraBytes != 0) {
            return "a family record holds bytes NeoTS2 can't write back";
        }
        const auto record = std::ranges::find_if(hood.resources, [](const dbpf::StoredResource& r) { return r.key.type == ngbh::kType; });
        if (record == hood.resources.end()) {
            return "the neighborhood's package has no neighborhood record";
        }
        if (!ngbh::readAnyRecord(bodyOf(*record))) {
            return "the neighborhood record can't be read";
        }
        // A Sim's description is that of the lowest neighbor id with its GUID.
        std::map<std::uint32_t, std::pair<std::size_t, sdsc::Record>> descriptions;
        for (std::size_t i = 0; i < hood.resources.size(); ++i) {
            const dbpf::StoredResource& r = hood.resources[i];
            if (r.key.type != sdsc::kType) {
                continue;
            }
            std::optional<sdsc::Record> read = sdsc::readUpgradedRecord(bodyOf(r));
            if (!read) {
                std::uint32_t guid = 0;
                try {
                    guid = sdsc::parse(bodyOf(r)).guid;
                } catch (const std::exception&) {
                    continue;
                }
                if (std::ranges::find(from.members, guid) != from.members.end()) {
                    return "a moving Sim's description is of a version NeoTS2 can't write";
                }
                continue;
            }
            const auto [at, added] = descriptions.try_emplace(read->guid, i, *read);
            if (!added && static_cast<std::int16_t>(r.key.instance) < static_cast<std::int16_t>(hood.resources[at->second.first].key.instance)) {
                at->second = {i, std::move(*read)};
            }
        }
        // A Sim without a description only leaves its household.
        std::vector<std::pair<std::size_t, sdsc::Record>> moved;
        std::vector<std::uint32_t> joined;
        for (const std::uint32_t guid : from.members) {
            const auto description = descriptions.find(guid);
            if (description == descriptions.end()) {
                continue;
            }
            // A Sim the lot's household lists already keeps the family number 0 its leaving gave it.
            sdsc::Record changed = description->second.second;
            if (std::ranges::find(to.members, guid) != to.members.end()) {
                changed.personData[kFamilyPersonData] = 0;
            } else {
                to.members.push_back(guid);
                joined.push_back(guid);
                changed.personData[kFamilyPersonData] = static_cast<std::int16_t>(lot);
                changed.personData[kPersonData43] = 0;
            }
            moved.emplace_back(description->second.first, std::move(changed));
        }
        to.funds = static_cast<std::int32_t>(static_cast<std::uint32_t>(to.funds) + static_cast<std::uint32_t>(from.funds));

        for (auto& [index, changed] : moved) {
            hood.resources[index] = dbpf::storeResource(hood.resources[index].key, sdsc::writeRecord(changed));
        }
        *lotRecord = dbpf::storeResource(lotRecord->key, fami::write(to));
        // The game's own families have no wardrobe.
        if (clothes.of && lot > 0 && lot < fami::kFirstGameFamily) {
            addToWardrobes(hood, {{lot, clothes.of(joined)}}, clothes.firstEntry, clothes.productOf);
        }
        removeHousehold(hood, moving);
        return {};
    } catch (const std::exception& ex) {
        return ex.what();
    }
}

} // namespace ts2::sim
