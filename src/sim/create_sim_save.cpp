#include "sim/create_sim_save.hpp"

#include "scene/age_data.hpp"
#include "scene/outfit_catalog.hpp"
#include "sim/character_models.hpp"
#include "sim/genetics.hpp"
#include "sim/hood_save.hpp"
#include "sim/lot_simulation.hpp"
#include "sim/made_household.hpp"
#include "sim/made_person.hpp"
#include "sim/template_households.hpp"

#include <algorithm>
#include <initializer_list>
#include <set>
#include <stdexcept>
#include <vector>

namespace ts2::sim {

namespace {

constexpr std::size_t kAge = 0x3A, kSpecies = 0xBA, kFamily = 0x3D, kClearedOnJoin = 0x43;
constexpr std::int16_t kTeenAge = 0x10;
constexpr std::int16_t kGrowUp = 0x40;

} // namespace

// Three random top bits over the next GUID count.
std::uint32_t newNumber(LotSimulation& simulation) {
    const auto top = static_cast<std::uint32_t>((static_cast<std::uint64_t>(simulation.vm().rng()) * 8) >> 32);
    return (top & 7u) << 29 | simulation.world().nextGuidCount();
}

Genome madeSimGenes(Genome genes, const std::string& skin, const std::string& hair, const std::string& eyes, bool inherited) {
    const auto show = [&](std::initializer_list<std::uint32_t> numbers, const std::string& shown) {
        const auto kept = genes.find(*numbers.begin());
        if (!inherited || kept == genes.end() || scene::catalogGuid(kept->second.dominant) != scene::catalogGuid(shown)) {
            for (const std::uint32_t number : numbers) {
                genes[number] = Gene{shown, shown};
            }
        }
    };
    show({kSkinGene, kSkinAllelesGene}, dashedGuid(skin));
    show({kHairGene}, dashedGuid(hair));
    show({kEyeGene}, dashedGuid(eyes));
    return genes;
}

void dropOtherMadeSims(LotSimulation& simulation, std::span<const MadeFamilySim> sims) {
    World& world = simulation.world();
    const std::set<std::int16_t> added = world.addedNeighbors();
    for (const std::int16_t id : added) {
        if (std::ranges::none_of(sims, [&](const MadeFamilySim& made) { return made.sim.neighbor == id; })) {
            world.dropAddedNeighbor(id);
        }
    }
}

void joinMadeFamily(LotSimulation& simulation, std::span<const MadeFamilySim> sims, std::int16_t family, std::uint8_t language) {
    World& world = simulation.world();
    for (const MadeFamilySim& made : sims) {
        std::vector<std::int16_t>* data = world.neighborPersonData(made.sim.neighbor);
        if (data == nullptr || data->size() <= kSpecies) {
            continue;
        }
        if ((*data)[kAge] < kTeenAge) {
            MadePerson person = MadePerson::fromPersonData(*data);
            person.aspiration = kGrowUp;
            person.turnOns = {};
            CreateSimLot(simulation, false).setPerson(made.sim, person);
        }
        (*data)[kFamily] = family;
        (*data)[kClearedOnJoin] = 0;
        if (SimObject* object = world.find(made.sim.object); object != nullptr && object->isPerson() && object->personData.size() > kClearedOnJoin) {
            object->personData[kFamily] = family;
            object->personData[kClearedOnJoin] = 0;
        }
        if (const SavedNeighbor* neighbor = world.neighbor(made.sim.neighbor); neighbor != nullptr && !made.skin.empty()) {
            world.setNeighborGenes(made.sim.neighbor, madeSimGenes(neighbor->genes, made.skin, made.hair, made.eyes, made.inherited));
        }
        world.setNeighborFirstName(made.sim.neighbor, made.firstName);
        world.setNeighborSurname(made.sim.neighbor, made.surname);
        if (const auto* names = world.neighborLanguageNames(made.sim.neighbor); names != nullptr && language >= 1 && language <= names->size()) {
            auto typed = *names;
            typed[language - 1u] = {made.firstName, made.surname};
            world.setNeighborLanguageNames(made.sim.neighbor, std::move(typed));
        }
    }
}

std::uint32_t writeMadeFamily(dbpf::PackageImage& hood, LotSimulation& simulation, std::span<const MadeFamilySim> sims, std::int16_t family,
                              const std::string& name, bool college, const ProductOf& productOf, const scene::OutfitCatalog& catalog) {
    World& world = simulation.world();
    NewHousehold household;
    household.name = name;
    std::vector<HouseholdSim> members;
    std::vector<const scene::AgeData*> looks;
    for (const MadeFamilySim& made : sims) {
        const std::vector<std::int16_t>* data = world.neighborPersonData(made.sim.neighbor);
        const SavedNeighbor* neighbor = world.neighbor(made.sim.neighbor);
        // A Sim left out would still get its description and file.
        if (data == nullptr || neighbor == nullptr || data->size() <= kSpecies) {
            throw std::runtime_error("a Sim of the household isn't a neighbor");
        }
        household.members.push_back(neighbor->guid);
        members.push_back({(*data)[kAge], (*data)[kSpecies]});
        if (made.look != nullptr) {
            looks.push_back(made.look);
        }
    }
    household.funds = startingFunds(simulation.code(), members, college);
    household.album = newNumber(simulation);
    household.college = college;
    addHousehold(hood, family, household);
    addWardrobe(hood, family, broughtOutfits(looks, catalog), newNumber(simulation), productOf);
    fillMadeHouseholdPackage(hood, world);
    return household.album;
}

} // namespace ts2::sim
