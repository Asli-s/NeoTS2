#include "sim/house_move.hpp"

#include "content/text_tokens.hpp"
#include "formats/business.hpp"
#include "formats/fami.hpp"
#include "formats/lot_description.hpp"
#include "formats/objd.hpp"
#include "formats/objf.hpp"
#include "formats/qfs.hpp"
#include "formats/resource_types.hpp"
#include "formats/sdsc.hpp"
#include "formats/srel.hpp"
#include "sim/household_combine.hpp"
#include "sim/lot_changes.hpp"
#include "sim/lot_place.hpp"
#include "sim/move_in_rules.hpp"

#include <algorithm>
#include <format>
#include <limits>
#include <map>
#include <stdexcept>
#include <string_view>

namespace ts2::sim {

namespace {

constexpr std::uint32_t kLocalGroup = 0xFFFFFFFF;
constexpr std::string_view kCatalogPrefix = "cx_";
constexpr std::size_t kNumberDigits = 8;

std::vector<std::uint8_t> bodyOf(const dbpf::StoredResource& r) {
    return r.compressed ? qfs::decompress(r.bytes) : r.bytes;
}

void put(dbpf::PackageImage& package, dbpf::StoredResource resource) {
    const auto there = std::ranges::find(package.resources, resource.key, &dbpf::StoredResource::key);
    if (there != package.resources.end()) {
        *there = std::move(resource);
        return;
    }
    package.resources.push_back(std::move(resource));
    package.dataOrder.push_back(package.resources.size() - 1);
}

// A Sim's object definition as one who exists only in family trees.
std::vector<std::uint8_t> familyTreeDefinition(std::vector<std::uint8_t> objd) {
    constexpr std::size_t kFieldsStart = 64, kVersion = 0, kAddedByVersion = 0x40;
    constexpr std::uint16_t kWrittenVersion = 0x8D, kFamilyTreeOnly = 0x11;
    if (objd.size() < kFieldsStart + 2 * (kAddedByVersion + 1)) {
        throw std::runtime_error("a Sim's object definition is too short");
    }
    const auto set = [&](std::size_t field, std::uint16_t value) {
        objd[kFieldsStart + 2 * field] = static_cast<std::uint8_t>(value);
        objd[kFieldsStart + 2 * field + 1] = static_cast<std::uint8_t>(value >> 8);
    };
    const auto version = static_cast<std::uint16_t>(objd[kFieldsStart] | objd[kFieldsStart + 1] << 8);
    // Older definitions lack this field, which the game fills with 1 as it writes them anew.
    if (version < kWrittenVersion) {
        set(kVersion, kWrittenVersion);
        set(kAddedByVersion, 1);
    }
    set(objd::field::kType, kFamilyTreeOnly);
    return objd;
}

} // namespace

dbpf::PackageImage familyTreeCharacter(dbpf::PackageImage character, std::span<const std::uint8_t> installedPacks) {
    constexpr std::uint32_t kAlsoKept = 0x5B12BF90;  // not known yet what it holds, no shipped Sim has one
    dbpf::removeResources(character, [](const dbpf::ResourceKey& key) {
        return key.type != types::kObjectDefinition && key.type != objf::kType && key.type != types::kCatalogString && key.type != types::kImage &&
               key.type != kAlsoKept;
    });
    for (dbpf::StoredResource& r : character.resources) {
        if (r.key.type == types::kObjectDefinition) {
            r = dbpf::storeResource(r.key, familyTreeDefinition(bodyOf(r)));
        }
    }
    putInstalledPacks(character, installedPacks);
    return character;
}

namespace {

struct StoredSim {
    dbpf::StoredResource* stored = nullptr;
    sdsc::Record record;
};

std::map<std::int16_t, StoredSim> simsOf(dbpf::PackageImage& hood) {
    std::map<std::int16_t, StoredSim> out;
    for (dbpf::StoredResource& r : hood.resources) {
        if (r.key.type == sdsc::kType) {
            auto record = sdsc::readUpgradedRecord(bodyOf(r));
            if (!record) {
                throw std::runtime_error("a Sim's description can't be read");
            }
            const std::int16_t id = record->neighborId;
            out[id] = {&r, std::move(*record)};
        }
    }
    return out;
}

} // namespace

std::uint32_t newCatalogNumber(std::span<const std::string> names) {
    const auto taken = [&](std::uint32_t number) {
        const std::string house = content::lowered(catalogHouseName(number)), sims = content::lowered(catalogSimName(number, 0));
        const std::string_view simPrefix = std::string_view(sims).substr(0, sims.rfind('_') + 1);
        return std::ranges::any_of(names, [&](const std::string& name) {
            const std::string file = content::lowered(name);
            return file == house || file.starts_with(simPrefix);
        });
    };
    std::uint32_t number = 1;
    while (taken(number)) {
        ++number;
    }
    return number;
}

std::string catalogHouseName(std::uint32_t number) {
    return std::format("{}{:08}.package", kCatalogPrefix, number);
}

std::string catalogSimName(std::uint32_t number, std::uint32_t guid) {
    return std::format("{0}Character_{0}{1:08}_{2:08x}.package", kCatalogPrefix, number, guid);
}

CatalogHouse packHouse(dbpf::PackageImage lot, const MoveHood& hood, const dbpf::PackageImage& hoodPackage, std::int32_t id, std::uint8_t language,
                       std::span<const std::uint8_t> installedPacks, const HouseholdFiles* household, const std::atomic<bool>& stop) {
    if (const std::string problem = prepareLotForPack(hood, hoodPackage, id, language, lot); !problem.empty()) {
        throw std::runtime_error(problem);
    }
    CatalogHouse out;
    if (household != nullptr) {
        PackedHousehold packed = packHousehold(*household->mainHood, id, language, household->characters, household->picture, stop, PackFor::Bin);
        for (dbpf::StoredResource& r : packed.family.resources) {
            put(lot, std::move(r));
        }
        out.sims = std::move(packed.sims);
        for (PackedSim& sim : out.sims) {
            putInstalledPacks(sim.character, installedPacks);
        }
    }
    putInstalledPacks(lot, installedPacks);
    // The game writes 0x00010000 in the header's word at 0x40 of a lot it saves.
    lot.header[0x42] = 1;
    out.lot = std::move(lot);
    return out;
}

std::optional<MovedHousehold> removeMovedHousehold(dbpf::PackageImage& main, std::int32_t lot, std::span<const std::filesystem::path> characterFiles,
                                                   std::span<const std::uint8_t> installedPacks) {
    constexpr std::size_t kFamily = 0x3D, kUnlinked = 0xA5;  // person data
    const auto household = householdOn(main, lot);
    if (!household) {
        return std::nullopt;
    }
    MovedHousehold out;
    out.family = static_cast<std::uint16_t>(household->first);
    const std::set<std::uint32_t> guids(household->second.members.begin(), household->second.members.end());
    std::set<std::uint32_t> found;

    auto sims = simsOf(main);
    std::set<std::int16_t> changed;
    std::set<std::uint32_t> relationships;  // the records that go, by instance
    const auto relationship = [](std::int16_t from, std::int16_t to) {
        return static_cast<std::uint32_t>(static_cast<std::uint16_t>(from)) << 16 | static_cast<std::uint16_t>(to);
    };
    for (const auto& [id, sim] : sims) {
        if (guids.contains(sim.record.guid)) {
            out.members.insert(id);
            found.insert(sim.record.guid);
            for (const std::uint32_t other : sim.record.relationships) {
                relationships.insert(relationship(id, static_cast<std::int16_t>(other)));
                relationships.insert(relationship(static_cast<std::int16_t>(other), id));
            }
        }
    }
    for (auto& [id, sim] : sims) {
        std::vector<std::uint32_t> kept;
        for (const std::uint32_t other : sim.record.relationships) {
            const auto towards = static_cast<std::int16_t>(other);
            if (out.members.contains(towards)) {
                relationships.insert(relationship(id, towards));
            } else {
                kept.push_back(other);
            }
        }
        if (kept.size() != sim.record.relationships.size()) {
            sim.record.relationships = std::move(kept);
            changed.insert(id);
        }
    }
    for (const std::int32_t member : out.members) {
        const auto id = static_cast<std::int16_t>(member);
        sdsc::Record& record = sims.at(id).record;
        record.relationships.clear();
        record.personData[kFamily] = 0;
        record.personData[kUnlinked] = 1;
        changed.insert(id);
    }
    for (const std::int16_t id : changed) {
        const StoredSim& sim = sims.at(id);
        *sim.stored = dbpf::storeResource(sim.stored->key, sdsc::writeRecord(sim.record));
    }

    const std::atomic<bool> stop{false};
    for (const auto& [guid, file] : charactersByGuid(characterFiles, std::move(found), stop)) {
        out.characters.emplace_back(file, familyTreeCharacter(readCharacter(file), installedPacks));
    }
    dbpf::removeResources(main, [&](const dbpf::ResourceKey& key) { return key.type == srel::kType && relationships.contains(key.instance); });
    removeHousehold(main, out.family);
    return out;
}

bool giveUpOwnedLots(dbpf::PackageImage& hood, const std::set<std::int32_t>& owners) {
    LotChanges changes;
    changes.owner = 0;
    changes.flagsCleared = 0x40;  // a household is there now
    std::set<std::uint32_t> lots;
    for (dbpf::StoredResource& r : hood.resources) {
        if (r.key.type != nhood::kLotDescriptionType) {
            continue;
        }
        const auto body = bodyOf(r);
        const std::int32_t owner = nhood::parseLotDescription(body).owner;
        if (owner == 0 || !owners.contains(owner)) {
            continue;
        }
        auto record = nhood::readLotDescriptionRecord(body);
        if (!record) {
            record = nhood::readOlderLotDescriptionRecord(body);
        }
        if (!record) {
            throw std::runtime_error("a lot's description is of a version that can't be written");
        }
        applyLotChanges(*record, changes);
        r = dbpf::storeResource(r.key, nhood::writeLotDescriptionRecord(*record));
        lots.insert(r.key.instance);
    }
    dbpf::removeResources(hood, [&](const dbpf::ResourceKey& key) { return key.type == business::kType && lots.contains(key.instance); });
    return !lots.empty();
}

bool payLotOwner(dbpf::PackageImage& main, const nhood::LotDescriptionRecord& lot, bool inVacationPlace, std::int64_t worth) {
    constexpr std::size_t kFamily = 0x3D;  // person data
    constexpr std::uint8_t kResidential = 0;
    if (lot.own.type != lot_type::kCommunity && !(lot.own.type == kResidential && inVacationPlace)) {
        return false;
    }
    const std::int32_t owner = lot.owner;
    if (owner <= 0 || owner > std::numeric_limits<std::int16_t>::max()) {
        return false;
    }
    const auto sims = simsOf(main);
    const auto sim = sims.find(static_cast<std::int16_t>(owner));
    if (sim == sims.end() || sim->second.record.personData[kFamily] <= 0) {
        return false;
    }
    const dbpf::ResourceKey key{fami::kType, kLocalGroup, static_cast<std::uint32_t>(sim->second.record.personData[kFamily]), 0};
    const auto stored = std::ranges::find(main.resources, key, &dbpf::StoredResource::key);
    if (stored == main.resources.end()) {
        return false;
    }
    fami::Family family = fami::parse(bodyOf(*stored));
    if (family.extraBytes != 0) {
        throw std::runtime_error("a household's record holds bytes that can't be written back");
    }
    family.funds = static_cast<std::int32_t>(std::clamp<std::int64_t>(family.funds + worth, 0, std::numeric_limits<std::int32_t>::max()));
    family.funds2 = family.funds;
    *stored = dbpf::storeResource(stored->key, fami::write(family));
    return true;
}

} // namespace ts2::sim
