#pragma once

#include "formats/scenegraph.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ts2::scene {

struct ModelDetail {
    std::uint32_t level = 0;
    bool firstJointOnly = false;
};
void setModelDetail(ModelDetail detail);
ModelDetail modelDetail();

std::vector<std::uint32_t> detailsToTry(const scenegraph::Shape& shape, std::uint32_t asked);

inline std::uint32_t detailOf(const scenegraph::Shape& shape, std::size_t item) {
    return item < shape.detailLevels.size() ? shape.detailLevels[item] : 0u;
}

} // namespace ts2::scene
