#include "scene/model_detail.hpp"

#include <algorithm>
#include <atomic>
#include <functional>

namespace ts2::scene {

namespace {

std::atomic<std::uint32_t> wantedLevel{0};
std::atomic<bool> firstJoint{false};

} // namespace

void setModelDetail(ModelDetail detail) {
    wantedLevel = detail.level;
    firstJoint = detail.firstJointOnly;
}

ModelDetail modelDetail() {
    return {wantedLevel, firstJoint};
}

std::vector<std::uint32_t> detailsToTry(const scenegraph::Shape& shape, std::uint32_t asked) {
    std::vector<std::uint32_t> levels;
    for (std::size_t item = 0; item < shape.geometryNodes.size(); ++item) {
        levels.push_back(detailOf(shape, item));
    }
    std::ranges::sort(levels, std::greater{});
    levels.erase(std::unique(levels.begin(), levels.end()), levels.end());
    const auto fits = std::ranges::find_if(levels, [&](std::uint32_t level) { return level <= asked; });
    if (fits == levels.end() && !levels.empty()) {
        return {levels.back()};
    }
    return {fits, levels.end()};
}

} // namespace ts2::scene
