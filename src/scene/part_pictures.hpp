#pragma once

#include "scene/mesh_parts.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace ts2::scene {

std::vector<bool> partsShown(std::span<const PlacedMesh> meshes, const MeshParts& parts);

// `size` is in pixels, at most 512.
std::vector<Image> partPictures(std::span<const PlacedMesh> meshes, const MeshParts& parts, unsigned size,
                                std::array<std::uint8_t, 3> highlight, std::array<std::uint8_t, 3> plain);

} // namespace ts2::scene
