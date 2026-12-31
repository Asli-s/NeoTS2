#pragma once

#include "content/lot.hpp"
#include "content/neighborhood.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/fcns.hpp"
#include "formats/lot_description.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace ts2::sim {

struct PlaceLotReader {
    // Without its business.
    std::function<std::int32_t(const nhood::LotDescriptionRecord&)> value;
    std::function<std::optional<content::Lot>(std::int32_t)> lot;
};

struct ClearedPlace {
    std::string problem;  // empty when it worked, else nothing may be written
    std::vector<std::int32_t> lots;
    std::size_t households = 0;
    std::size_t graves = 0;
};

// Readies the main neighborhood's package for the deletion of an added place. Its households move to the
// family bin and are paid as with Move Family, owners of its lots are paid and its graves move elsewhere.
// `hood` is the main neighborhood as read with its places.
ClearedPlace clearPlace(dbpf::PackageImage& main, const dbpf::PackageImage& place, content::Neighborhood hood, const fcns::Tunings* tunings,
                        const PlaceLotReader& reader);

} // namespace ts2::sim
