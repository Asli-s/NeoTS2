#pragma once

#include "formats/dbpf_writer.hpp"

#include <cstdint>
#include <optional>
#include <string>

namespace ts2::sim {

// A household leaving its home for the family bin, with the family bin's Move Family.
struct MoveOut {
    std::uint32_t family = 0;
    std::int32_t home = 0;
    std::uint8_t lotType = 0;   // the home's (see lot_type)
    std::int32_t worth = 0;     // what the lot is worth
    std::int32_t building = 0;  // the apartment building it lives in, 0 for none
};

// Takes the household off its home in the main neighborhood's package. It is paid what the lot is
// worth. A dorm and a Greek house pay nothing, and an apartment gives its deposit back. The members of
// a Greek house lose their membership. `placing` is the package that places the home, which can be
// `main`. Returns an empty text when it worked, else why not, and the package is then not to be written.
std::string moveHouseholdOut(dbpf::PackageImage& main, const dbpf::PackageImage& placing, const MoveOut& out);

// `hood` is the package that places the apartment. None when its inventories can't be read.
std::optional<std::int32_t> apartmentDeposit(const dbpf::PackageImage& hood, std::int32_t home);

// The lots' side, in any package that places the home or its building: the home loses its owner, a
// Greek house becomes an ordinary house, and the building no longer lists the household. False when
// the package places neither.
bool emptyHome(dbpf::PackageImage& hood, const MoveOut& out);

// Ends the jobs at a business on the lot the household left. The business itself stays. `main` keeps the Sims
// and `placing` places the lot, and they can be the same package. Returns how many Sims lost their job.
int dismissEmployees(dbpf::PackageImage& main, const dbpf::PackageImage& placing, std::int32_t home);

} // namespace ts2::sim
