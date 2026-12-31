#pragma once

#include "formats/dbpf_writer.hpp"
#include "sim/create_sim.hpp"
#include "sim/genetics.hpp"
#include "sim/made_wardrobe.hpp"

#include <cstdint>
#include <span>
#include <string>

namespace ts2::scene {
struct AgeData;
}

namespace ts2::sim {

class LotSimulation;

struct MadeFamilySim {
    CreateSimLot::Made sim;
    std::string firstName, surname;
    const scene::AgeData* look = nullptr;
    std::string skin, hair, eyes;  // GUIDs of its skin tone, own hair colour and eye family
    bool inherited = false;        // made by Make a Child
};

// A made Sim's genes: both alleles of its skin, hair and eyes are what it shows (GUIDs in any form).
// An `inherited` Sim keeps each gene whose dominant colour it shows.
Genome madeSimGenes(Genome genes, const std::string& skin, const std::string& hair, const std::string& eyes, bool inherited);

// A number of the game's GUID counter, for a new record's instance.
std::uint32_t newNumber(LotSimulation& simulation);

// Drops every Sim made since the neighborhood loaded but the household's, as only those are saved.
void dropOtherMadeSims(LotSimulation& simulation, std::span<const MadeFamilySim> sims);

// Sets person data 0x3D to `family` and clears 0x43. A baby, toddler or child gets Grow Up and no
// turn-ons. The typed names go in `language` only, the other languages keep the drawn ones.
void joinMadeFamily(LotSimulation& simulation, std::span<const MadeFamilySim> sims, std::int16_t family, std::uint8_t language);

// Returns the number of the household's story album. Call dropOtherMadeSims and joinMadeFamily first.
// After a throw `hood` is half written and must not be saved.
std::uint32_t writeMadeFamily(dbpf::PackageImage& hood, LotSimulation& simulation, std::span<const MadeFamilySim> sims, std::int16_t family,
                              const std::string& name, bool college, const ProductOf& productOf, const scene::OutfitCatalog& catalog);

} // namespace ts2::sim
