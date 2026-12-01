#pragma once

#include "formats/dbpf_writer.hpp"

#include <cstdint>
#include <string>

namespace ts2::sim {

// Takes a placed lot out of its neighborhood's package as the game's Bulldoze does: the lot's
// description (0x0BF999E7, instance the lot id) and the lot's inventory in the neighborhood record
// (NGBH) go, everything else stays byte for byte. The lot's own package is deleted beside this.
// Empty when done, else why not, with the package unchanged. A neighborhood record older than 0xCB
// (as shipped) can't be written yet.
std::string removePlacedLot(dbpf::PackageImage& hood, std::int16_t lot);

} // namespace ts2::sim
