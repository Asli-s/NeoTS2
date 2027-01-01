#pragma once

#include "content/lot.hpp"
#include "formats/dbpf_writer.hpp"

namespace ts2::content {

// Puts the lot's build data back into its package as a save writes it: every wall graph, the wall
// coverings (wall layer 4), the wall and floor pattern maps, the fence posts and the cells of the grids,
// and the lot's lowest and highest levels. Only resources the package holds already are written, and a grid only
// when its size is unchanged or the lot got more storeys, but a wall graph the lot holds and the package
// doesn't (a layer a shipped lot lacks) is added. The coverings name walls by their ids in the wall
// graphs, so when a record can't be made, or a wall graph the wall manager keeps wasn't read, none is
// written. Returns how many were.
int putBuildRecords(dbpf::PackageImage& package, const Lot& lot);

// Puts only the name of the lot's own lighting file back, for a lot nothing was built on. Returns 1 when
// the package held another name, else 0.
int putLightingFile(dbpf::PackageImage& package, const Lot& lot);

// The names of missing patterns' stand-ins are not compared, as the shipped files of one building differ there.
bool sameBuilding(const dbpf::PackageImage& a, const dbpf::PackageImage& b);
bool sameLotBounds(const dbpf::PackageImage& a, const dbpf::PackageImage& b);
void copyBuilding(dbpf::PackageImage& to, const dbpf::PackageImage& from);

} // namespace ts2::content
