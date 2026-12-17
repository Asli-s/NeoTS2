#pragma once

#include "content/lot.hpp"
#include "content/neighborhood.hpp"
#include "formats/dbpf_writer.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace ts2::sim {

// Takes a placed lot out of its neighborhood's package as the game's Bulldoze does: the lot's
// description (0x0BF999E7, instance the lot id) and the lot's inventory in the neighborhood record
// (NGBH) go, everything else stays byte for byte. The lot's own package is deleted beside this.
// Empty when done, else why not, with the package unchanged. A neighborhood record older than 0xCB
// (as shipped) can't be written yet.
std::string removePlacedLot(dbpf::PackageImage& hood, std::int16_t lot);

// Gives the graves of a lot about to be bulldozed another lot, and returns how many it had. The main
// neighborhood's record lists every grave, its sub-neighborhoods' too, and a lot makes the graves the
// list has for it as it opens. A lot never opened has its graves only in its own package, so they are
// read from `saved`, the lot as saved (null when it can't be read), and listed first. `main` is that neighborhood's package and `hood` the same one read. A
// grave goes to the home of the closest living relative who has a house: the spouse, else a child, a
// parent, a brother or sister. Without one it goes to a community lot of the grave's neighborhood.
// Without that it is on no lot, as a grave in an inventory is, and stays on the list. With a record
// that can't be read nothing changes and the result is empty.
std::optional<std::size_t> moveGraves(dbpf::PackageImage& main, const content::Neighborhood& hood, std::int16_t lot, const content::Lot* saved);

} // namespace ts2::sim
