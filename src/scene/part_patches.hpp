#pragma once

#include "scene/mesh_parts.hpp"
#include "scene/part_shade.hpp"
#include "scene/scene.hpp"
#include "scene/texel_colour.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

// The colours painted side by side on one part, such as a cushion's stripes. Not in the original game.
namespace ts2::scene {

inline constexpr std::size_t kMostPartColours = 3;

using PartColours = std::vector<std::vector<Rgb>>;

struct PatchMap {
    std::vector<std::uint8_t> colour;
    std::vector<std::uint8_t> other;
    std::vector<std::uint8_t> share;  // of `colour`, 255 where unmixed
    std::vector<Shade> shade;
};

[[nodiscard]] PartColours paintedColours(const Image& picture, const PartMap& map);

[[nodiscard]] std::vector<Rgb> partColours(const Image& picture, const PartMap& map, std::size_t part, std::size_t count);

[[nodiscard]] PatchMap patchesOf(const Image& picture, const PartMap& map, const PartColours& colours);

[[nodiscard]] PartColours coloursWhere(const Image& picture, const PartMap& map, const PartColours& colours, const PatchMap& where);

} // namespace ts2::scene
