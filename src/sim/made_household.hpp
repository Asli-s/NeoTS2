#pragma once

#include "formats/dbpf_writer.hpp"

#include <cstdint>
#include <set>
#include <span>
#include <string>
#include <vector>

namespace ts2::sim {

class CodeSource;

// Household ids from here up are the game's own kinds, such as townies.
constexpr std::int16_t kFirstSpecialHousehold = 32000;

// Throws std::runtime_error when no id is left.
std::int16_t freeHouseholdId(const dbpf::PackageImage& hood, const std::set<std::int16_t>& unloaded);

std::int32_t nextHouseholdNumber(const dbpf::PackageImage& hood);

struct HouseholdSim {
    std::int16_t age = 0;      // person data 0x3A
    std::int16_t species = 0;  // person data 0xBA, 0 for a human
};

// The money a new family starts with, before anything its Sims bring.
std::int32_t newFamilyMoney(CodeSource& code);

// A family's own amount covers one adult. A college household gets one amount per Sim and nothing else.
// Without a human there is no money at all.
std::int32_t startingFunds(CodeSource& code, std::span<const HouseholdSim> sims, bool college);

enum class MadeFamilyProblem : std::uint8_t { None, NoSims, NoAdult, NoParent, NoName, NameLetters };

struct FamilySim {
    std::uint32_t age = 0;
    bool hasParent = false;
    bool pet = false;
};

bool onlyPets(std::span<const FamilySim> sims);

// An adult or young adult is asked for only when something else is wrong too, so a teen whose
// parent is an elder is let through. A grown pet counts as an adult.
MadeFamilyProblem madeFamilyProblem(std::span<const FamilySim> sims, const std::string& name);

struct NewHousehold {
    std::string name;
    std::vector<std::uint32_t> members;  // the Sims' GUIDs
    std::int32_t funds = 0;
    std::uint32_t album = 0;
    bool college = false;  // made in a college, whose family bin then lists it
};

// Writes the family record and name, in no lot, over an empty family's record and old wardrobe.
// Throws std::invalid_argument for an id outside 1 to 31,999 or one a family with members has.
void addHousehold(dbpf::PackageImage& hood, std::int16_t id, const NewHousehold& household);

} // namespace ts2::sim
