#include "sim/send_to_college.hpp"

#include "formats/fami.hpp"
#include "formats/lot_description.hpp"
#include "formats/qfs.hpp"
#include "formats/sdsc.hpp"
#include "sim/household_combine.hpp"
#include "sim/lot_changes.hpp"
#include "sim/made_household.hpp"
#include "sim/template_households.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>

namespace ts2::sim {

namespace {

constexpr std::size_t kGradePoints = 0x38, kLifeStage = 0x3A, kFamily = 0x3D, kClearedOnJoin = 0x43, kGhostFlags = 0x44, kUnlinked = 0xA5;
constexpr std::uint32_t kPackageGroup = 0xFFFFFFFF, kStudentBin = 2;

std::vector<std::uint8_t> bodyOf(const dbpf::StoredResource& resource) {
    return resource.compressed ? qfs::decompress(resource.bytes) : resource.bytes;
}

std::int32_t tuned(const fcns::Tunings* tunings, const char* name, float missing) {
    // A broken tuning file could hold anything.
    constexpr float kMost = 1.0e6f;
    const float value = tunings != nullptr ? tunings->find(name).value_or(missing) : missing;
    return static_cast<std::int32_t>(value >= 0 && value <= kMost ? value : missing);
}

// What the scholarships a Sim won are worth. A scholarship is a token with an amount in each property.
std::int32_t scholarships(const content::Neighborhood& hood, std::int16_t neighbor) {
    constexpr std::uint32_t kScholarship = 0x4ECDB7A1;
    constexpr std::uint16_t kHidden = 1;
    if (!hood.record) {
        return 0;
    }
    const auto inventory = hood.record->neighbors.find(neighbor);
    if (inventory == hood.record->neighbors.end()) {
        return 0;
    }
    std::int64_t worth = 0;
    for (const auto* tokens : {&inventory->second.singular, &inventory->second.counted}) {
        for (const auto& token : *tokens) {
            if (token.guid == kScholarship && (token.flags & kHidden) == 0) {
                for (const std::int16_t amount : token.properties) {
                    worth += amount;
                }
            }
        }
    }
    return static_cast<std::int32_t>(std::clamp<std::int64_t>(worth, std::numeric_limits<std::int32_t>::min(), std::numeric_limits<std::int32_t>::max()));
}

dbpf::StoredResource* find(dbpf::PackageImage& hood, std::uint32_t type, std::uint32_t instance) {
    const auto it = std::ranges::find(hood.resources, dbpf::ResourceKey{type, kPackageGroup, instance, 0}, &dbpf::StoredResource::key);
    return it != hood.resources.end() ? &*it : nullptr;
}

} // namespace

std::vector<CollegeBound> collegeBound(const content::Neighborhood& hood, const fcns::Tunings* tunings,
                                       const std::function<bool(std::uint32_t guid)>& hasCharacterFile) {
    constexpr std::int16_t kTeen = 16, kOlder = 19;
    const std::int32_t perStudent = tuned(tunings, "money per sim for college households", 2000);
    const std::int32_t lowestGrade = tuned(tunings, "minimum grade for college admission", 2);
    std::vector<CollegeBound> out;
    for (const auto& [id, sim] : hood.neighbors) {
        const auto data = [&](std::size_t field) { return field < sim.personData.size() ? sim.personData[field] : std::int16_t{0}; };
        const auto family = hood.families.find(static_cast<std::uint16_t>(data(kFamily)));
        const bool teen = data(kLifeStage) >= kTeen && data(kLifeStage) < kOlder;
        if (!teen || (data(kGhostFlags) & 1) != 0 || data(kUnlinked) != 0 || family == hood.families.end() || family->second.value8 == kStudentBin ||
            family->second.currentLot != family->second.lot) {
            continue;
        }
        const bool household = data(kFamily) > 0 && data(kFamily) < kFirstSpecialHousehold;
        if (household) {
            const auto owner = hood.lotOwners.find(family->second.lot);
            const bool ownsHome = family->second.lot != 0 && owner != hood.lotOwners.end() && owner->second == id;
            if (data(kGradePoints) < lowestGrade || ownsHome) {
                continue;
            }
        }
        if (hasCharacterFile(sim.guid)) {
            out.push_back({id, sim.guid, household, perStudent + scholarships(hood, id)});
        }
    }
    return out;
}

SentToCollege sendToCollege(dbpf::PackageImage& main, const std::string& name, std::span<const CollegeBound> sims, std::uint32_t album) {
    const std::int16_t id = freeHouseholdId(main, unloadedHouseholds(main));
    NewHousehold made;
    made.name = name;
    made.album = album;
    made.college = true;
    SentToCollege sent;
    sent.household = static_cast<std::uint32_t>(id);
    for (const CollegeBound& sim : sims) {
        dbpf::StoredResource* description = find(main, sdsc::kType, static_cast<std::uint16_t>(sim.neighbor));
        std::optional<sdsc::Record> record = description != nullptr ? sdsc::readUpgradedRecord(bodyOf(*description)) : std::nullopt;
        if (!record || record->guid != sim.guid) {
            throw std::runtime_error("a Sim's description is missing or of a version that can't be written");
        }
        const auto old = static_cast<std::uint32_t>(static_cast<std::uint16_t>(record->personData[kFamily]));
        if (dbpf::StoredResource* household = find(main, fami::kType, old)) {
            fami::Family family = fami::parse(bodyOf(*household));
            if (family.extraBytes != 0) {
                throw std::runtime_error("a household's record holds bytes that can't be written back");
            }
            std::erase(family.members, sim.guid);
            *household = dbpf::storeResource(household->key, fami::write(family));
            sent.left.insert(old);
        }
        record->personData[kFamily] = id;
        record->personData[kClearedOnJoin] = 0;
        *description = dbpf::storeResource(description->key, sdsc::writeRecord(*record));
        made.members.push_back(sim.guid);
        made.funds = static_cast<std::int32_t>(
            std::clamp<std::int64_t>(std::int64_t{made.funds} + sim.brings, std::numeric_limits<std::int32_t>::min(), std::numeric_limits<std::int32_t>::max()));
    }
    addHousehold(main, id, made);
    for (const std::uint32_t old : sent.left) {
        const fami::Family family = fami::parse(bodyOf(*find(main, fami::kType, old)));
        // The game keeps household 0.
        if (old == 0 || !family.members.empty()) {
            continue;
        }
        if (family.lot != 0) {
            sent.emptyHomes.insert(family.lot);
        }
        removeHousehold(main, old);
    }
    for (const std::int32_t lot : markMovedOut(main, sent.emptyHomes)) {
        sent.emptyHomes.erase(lot);
    }
    return sent;
}

std::set<std::int32_t> markMovedOut(dbpf::PackageImage& hood, const std::set<std::int32_t>& lots) {
    constexpr std::uint32_t kMovedOutOf = 8;
    LotChanges changes;
    changes.owner = 0;
    changes.flagsSet = kMovedOutOf;
    std::set<std::int32_t> marked;
    for (const std::int32_t lot : lots) {
        dbpf::StoredResource* resource = find(hood, nhood::kLotDescriptionType, static_cast<std::uint32_t>(lot));
        if (resource == nullptr) {
            continue;
        }
        const auto body = bodyOf(*resource);
        auto record = nhood::readLotDescriptionRecord(body);
        if (!record) {
            record = nhood::readOlderLotDescriptionRecord(body);
        }
        if (!record) {
            throw std::runtime_error("a lot's description is of a version that can't be written");
        }
        applyLotChanges(*record, changes);
        *resource = dbpf::storeResource(resource->key, nhood::writeLotDescriptionRecord(*record));
        marked.insert(lot);
    }
    return marked;
}

} // namespace ts2::sim
