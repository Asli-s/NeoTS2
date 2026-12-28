#pragma once

#include "scene/scene.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace ts2::scene {

inline constexpr std::uint8_t kNoPart = 255;
inline constexpr std::size_t kMostParts = 8;

struct PlacedMesh {
    const Mesh* mesh = nullptr;
    Transform place{};
    // By primitive, empty for none.
    std::vector<bool> seeThrough{};
};

// The scene must outlive it.
PlacedMesh placeMesh(const Scene& scene, std::size_t mesh, const Transform& place);

// `subset` is in lower case.
struct PartTexture {
    std::string subset{};
    const Image* image = nullptr;
    bool cutOut = false;
    std::vector<std::string> alsoOn{};
};

struct PartMap {
    std::uint32_t width = 0, height = 0;
    std::vector<std::uint8_t> part;
    // The texels within 8 of a covered one take its part too, as smaller mip levels and filtering mix them in.
    std::vector<bool> covered;
    std::vector<bool> hole;
};

struct MeshPart {
    std::size_t texture = 0;  // index into the part textures
    float area = 0;           // square metres
};

struct MeshParts {
    std::vector<MeshPart> parts;  // largest first, at most kMostParts
    std::vector<PartMap> maps;    // one per part texture, empty for one that can't be used
    // By mesh, primitive and triangle.
    std::vector<std::vector<std::vector<std::uint8_t>>> ofTriangle;
};

MeshParts findParts(std::span<const PlacedMesh> meshes, std::span<const PartTexture> textures);

} // namespace ts2::scene
