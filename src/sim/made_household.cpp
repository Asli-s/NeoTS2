#include "sim/made_household.hpp"

#include "formats/fami.hpp"
#include "formats/qfs.hpp"
#include "formats/resource_types.hpp"
#include "formats/str.hpp"
#include "sim/code_source.hpp"
#include "sim/made_person.hpp"
#include "sim/template_wardrobes.hpp"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <optional>
#include <stdexcept>

namespace ts2::sim {

namespace {

constexpr std::uint32_t kPackageGroup = 0xFFFFFFFF;

std::vector<std::uint8_t> bodyOf(const dbpf::StoredResource& resource) {
    return resource.compressed ? qfs::decompress(resource.bytes) : resource.bytes;
}

void put(dbpf::PackageImage& hood, const dbpf::ResourceKey& key, std::span<const std::uint8_t> body) {
    const auto old = std::ranges::find_if(hood.resources, [&](const dbpf::StoredResource& r) { return r.key == key; });
    if (old != hood.resources.end()) {
        *old = dbpf::storeResource(key, body);
        return;
    }
    hood.resources.push_back(dbpf::storeResource(key, body));
    hood.dataOrder.push_back(hood.resources.size() - 1);
}

// The game keeps family records' data newest first, so a new household's goes ahead of the others'.
void putFamilyFirst(dbpf::PackageImage& hood, std::uint32_t instance) {
    const auto isFamily = [&](std::size_t i) { return hood.resources[i].key.type == fami::kType; };
    const auto own = std::ranges::find_if(hood.dataOrder, [&](std::size_t i) { return isFamily(i) && hood.resources[i].key.instance == instance; });
    const auto first = std::ranges::find_if(hood.dataOrder, isFamily);
    if (own != hood.dataOrder.end() && first < own) {
        std::rotate(first, own, own + 1);
    }
}

// The Sim's place in the "Additional Money" table, none for a baby or an unknown age.
std::optional<std::size_t> amountIndex(const HouseholdSim& sim) {
    constexpr std::int16_t kToddler = 2, kChild = 3, kTeen = 0x10, kAdult = 0x13, kElder = 0x33;
    constexpr std::size_t kPetAmount = 4;
    if (sim.species != 0) {
        return kPetAmount;
    }
    switch (sim.age) {
    case kAdult:
    case kElder: return 0;
    case kTeen: return 1;
    case kChild: return 2;
    case kToddler: return 3;
    default: return std::nullopt;
    }
}

std::int32_t tunedMoney(CodeSource& code, const char* name, float missing) {
    const fcns::Tunings* tunings = code.familyTunings();
    const float value = tunings != nullptr ? tunings->find(name).value_or(missing) : missing;
    // A broken tuning file could hold anything, and a household adds up several.
    constexpr float kMost = 1.0e7f;
    return static_cast<std::int32_t>(value >= 0 && value <= kMost ? value : missing);
}

} // namespace

std::int16_t freeHouseholdId(const dbpf::PackageImage& hood, const std::set<std::int16_t>& unloaded) {
    std::set<std::uint32_t> used;
    for (const dbpf::StoredResource& r : hood.resources) {
        if (r.key.type == fami::kType) {
            used.insert(r.key.instance);
        }
    }
    for (std::int16_t id = 1; id < kFirstSpecialHousehold; ++id) {
        if (!used.contains(static_cast<std::uint32_t>(id)) || unloaded.contains(id)) {
            return id;
        }
    }
    throw std::runtime_error("the neighborhood has no free household id left");
}

std::int32_t nextHouseholdNumber(const dbpf::PackageImage& hood) {
    std::int32_t highest = 0;
    for (const dbpf::StoredResource& r : hood.resources) {
        if (r.key.type == fami::kType) {
            highest = std::max(highest, fami::parse(bodyOf(r)).value4);
        }
    }
    // A broken record can hold the largest number there is, and the next would overflow.
    if (highest == std::numeric_limits<std::int32_t>::max()) {
        throw std::runtime_error("a household's running number is at its limit");
    }
    return highest + 1;
}

bool onlyPets(std::span<const FamilySim> sims) {
    return !sims.empty() && std::ranges::all_of(sims, &FamilySim::pet);
}

MadeFamilyProblem madeFamilyProblem(std::span<const FamilySim> sims, const std::string& name) {
    constexpr std::uint32_t kAdult = 0x08, kElder = 0x10, kYoungAdult = 0x40;
    const auto grown = [](const FamilySim& sim) { return (sim.age & (kAdult | kElder | kYoungAdult)) != 0; };
    const bool parents = std::ranges::all_of(sims, [&](const FamilySim& sim) { return grown(sim) || sim.hasParent; });
    const bool named = !name.empty() || onlyPets(sims);
    if (!sims.empty() && parents && named && !hasForbiddenLetter(name)) {
        return MadeFamilyProblem::None;
    }
    if (sims.empty()) {
        return MadeFamilyProblem::NoSims;
    }
    const bool adult = std::ranges::any_of(sims, [](const FamilySim& sim) { return (sim.age & (kAdult | kYoungAdult)) != 0; });
    if (!adult && !std::ranges::all_of(sims, grown)) {
        return MadeFamilyProblem::NoAdult;
    }
    if (!parents) {
        return MadeFamilyProblem::NoParent;
    }
    return !named ? MadeFamilyProblem::NoName : MadeFamilyProblem::NameLetters;
}

std::int32_t newFamilyMoney(CodeSource& code) {
    constexpr float kNewFamily = 20000.0f;  // the game's own value when the tuning lacks it
    return tunedMoney(code, "money for new family", kNewFamily);
}

std::int32_t startingFunds(CodeSource& code, std::span<const HouseholdSim> sims, bool college) {
    if (std::ranges::none_of(sims, [](const HouseholdSim& sim) { return sim.species == 0; })) {
        return 0;
    }
    if (college) {
        constexpr float kPerStudent = 2000.0f;  // the game's own value when the tuning lacks it
        return static_cast<std::int32_t>(sims.size()) * tunedMoney(code, "money per sim for college households", kPerStudent);
    }
    constexpr std::uint32_t kInheritanceController = 0x8C9BEF69;
    constexpr std::uint16_t kAdditionalMoney = 0x1009;
    const ObjectType* controller = code.objectType(kInheritanceController);
    const std::vector<std::int16_t>* amounts = controller != nullptr ? code.constants(controller->group, kAdditionalMoney) : nullptr;
    const auto amount = [&](std::size_t index) {
        return amounts != nullptr && index < amounts->size() ? std::int32_t{(*amounts)[index]} : 0;
    };
    std::int32_t funds = newFamilyMoney(code) - amount(0);
    for (const HouseholdSim& sim : sims) {
        if (const auto index = amountIndex(sim)) {
            funds += amount(*index);
        }
    }
    return funds;
}

void addHousehold(dbpf::PackageImage& hood, std::int16_t id, const NewHousehold& household) {
    if (id < 1 || id >= kFirstSpecialHousehold) {
        throw std::invalid_argument("a new household's id is out of range");
    }
    const auto instance = static_cast<std::uint32_t>(id);
    // The id was picked earlier and may have been taken since. A family with members is never written over.
    for (const dbpf::StoredResource& r : hood.resources) {
        if (r.key.type == fami::kType && r.key.instance == instance && !fami::parse(bodyOf(r)).members.empty()) {
            throw std::invalid_argument("a new household's id belongs to a family with members");
        }
    }
    dropWardrobe(hood, instance);
    fami::Family family;
    family.value4 = nextHouseholdNumber(hood);
    family.funds = family.funds2 = household.funds;
    family.members = household.members;
    family.id7 = household.album;
    family.value8 = household.college ? 2 : 1;
    put(hood, {fami::kType, kPackageGroup, instance, 0}, fami::write(family));
    putFamilyFirst(hood, instance);
    // The name, then an empty description, in US English alone.
    constexpr std::uint8_t kEnglish = 1;
    str::Record texts;
    texts.entries = {{kEnglish, household.name, {}}, {kEnglish, {}, {}}};
    put(hood, {types::kStringTable, kPackageGroup, instance, 0}, str::writeRecord(texts));
}

} // namespace ts2::sim
