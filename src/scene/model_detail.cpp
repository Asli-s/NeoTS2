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

std::string simplerNodeName(const std::string& node, std::uint32_t level) {
    const auto at = node.find('_');
    return at == std::string::npos ? std::string{} : node.substr(0, at) + "LOD" + std::to_string(level) + node.substr(at);
}

std::vector<std::uint32_t> twinLevels(const scenegraph::Shape& shape) {
    // Twins past this level, such as the ones for the neighborhood at 90, are only drawn when the shape lists them.
    constexpr std::uint32_t kLast = 30;
    if (shape.geometryNodes.size() != 1 || shape.geometryNodes.front().empty() || detailOf(shape, 0) != 0) {
        return {};
    }
    auto levels = shape.namedLevels.empty() ? std::vector<std::uint32_t>{kCoarseLevel} : shape.namedLevels;
    std::erase_if(levels, [](std::uint32_t level) { return level == 0 || level > kLast; });
    std::ranges::sort(levels);
    levels.erase(std::unique(levels.begin(), levels.end()), levels.end());
    return levels;
}

} // namespace ts2::scene
