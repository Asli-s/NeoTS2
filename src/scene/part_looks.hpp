#pragma once

#include "scene/mesh_parts.hpp"
#include "scene/part_patches.hpp"
#include "scene/scene.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace ts2::scene {

struct PaintGuide {
    Image picture;
    PartColours colours;
    std::vector<int> design;  // an index into the others, -1 for the picture itself
    bool fromSource = false;   // the picture is the design a recolour was made from, and not the recolour
};

[[nodiscard]] PaintGuide guideFrom(const Image& picture, std::span<const Image> others, const PartMap& map, PartColours& own);

[[nodiscard]] std::optional<std::size_t> likestDesign(const Image& picture, std::span<const Image> others);

void splitPart(const Image& picture, const PartMap& map, std::size_t part, std::size_t count, PaintGuide& guide, PartColours& own);

[[nodiscard]] Image guidePicture(const Image& picture, std::span<const Image> others, const PartMap& map, std::span<const int> design);

} // namespace ts2::scene
