#pragma once

#include "formats/scenegraph.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ts2::scene {

inline constexpr std::uint32_t kCoarseLevel = 15;

struct ModelDetail {
    std::uint32_t level = 0;
    bool firstJointOnly = false;
    bool operator==(const ModelDetail&) const = default;
};
void setModelDetail(ModelDetail detail);
ModelDetail modelDetail();

std::vector<std::uint32_t> detailsToTry(const scenegraph::Shape& shape, std::uint32_t asked);

// "hair_tslocator_gmnd" at level 15 is "hairLOD15_tslocator_gmnd". Empty for a name without an underscore.
std::string simplerNodeName(const std::string& node, std::uint32_t level);

// Only a shape that lists a single node has twins. One that names no level has one at level 15.
std::vector<std::uint32_t> twinLevels(const scenegraph::Shape& shape);

inline std::uint32_t detailOf(const scenegraph::Shape& shape, std::size_t item) {
    return item < shape.detailLevels.size() ? shape.detailLevels[item] : 0u;
}

} // namespace ts2::scene
