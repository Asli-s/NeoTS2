#pragma once

#include "formats/dbpf_writer.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace ts2::dbpf {
class Package;
}

namespace ts2::sim {

// The apartments a neighborhood's package places, without those whose description can't be read.
std::vector<std::int32_t> apartments(dbpf::Package& hood);

// Returns why it failed, empty when it worked. After a failure `hood` must not be written. The caller
// removes the apartment's own file and moves its graves.
std::string removeEmptyApartment(dbpf::PackageImage& hood, std::int32_t apartment);

} // namespace ts2::sim
