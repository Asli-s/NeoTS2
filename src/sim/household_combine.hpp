#pragma once

#include "content/neighborhood.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/scenegraph.hpp"
#include "sim/made_wardrobe.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace ts2::sim {

// A household's humans and pets (person data 0xBA, 0 for a human) and the babies they carry
// (property 3 of a pregnancy token). A member without a neighbor counts as a human carrying none.
struct HouseholdCount {
    int humans = 0, pets = 0, unbornHumans = 0, unbornPets = 0;
};
HouseholdCount householdCount(const content::Neighborhood& hood, std::uint32_t family);

// globalProps.xml's maxTotalHumans, maxTotalPets and maxTotalSims, 0 for a value the file doesn't hold.
struct HouseholdLimits {
    int humans = 0, pets = 0, sims = 0;
};

// Why a household can't join the one living on a lot. The checks run in this order.
enum class CombineRefusal {
    None,
    Away,               // the lot's household is visiting another lot
    TooMany,
    TooManyWithBabies,
    NoHumans,
};
CombineRefusal combineRefusal(const HouseholdCount& lot, const HouseholdCount& moving, bool lotHouseholdAway, const HouseholdLimits& limits);

// Without `of` they bring nothing.
struct JoiningClothes {
    std::function<std::vector<scenegraph::Link>(const std::vector<std::uint32_t>& guids)> of;
    std::uint32_t firstEntry = 1;
    ProductOf productOf;
};

// Combine Households in the neighborhood's package. The Sims bring the clothes of their own files, and the
// rest of their old wardrobe is gone, as in the game. Not done yet: its inventory tokens and family history.
// Returns an empty text when it worked, else why not, and the package is then not to be written.
std::string combineHouseholds(dbpf::PackageImage& hood, std::uint32_t moving, std::uint32_t lot, const JoiningClothes& clothes = {});

// Takes a deleted household out of the neighborhood's package: its family record and name, its
// inventory and its wardrobe. A record that can't be read stays.
void removeHousehold(dbpf::PackageImage& hood, std::uint32_t family);

} // namespace ts2::sim
