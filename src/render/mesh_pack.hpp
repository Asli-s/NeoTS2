// Meshes laid out for the GPU: the vertex, index and skin data every renderer uploads, and where each
// primitive lies in it. Nothing here depends on a graphics API.
#pragma once

#include "scene/scene.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace ts2::render {

constexpr std::uint32_t kVertexFloats = 17;  // position, normal, texture coordinates, alpha, light-map coordinates, color, tangent

// The same vertex as the SDL GPU renderer stores it, in two streams. Every vertex has the base part
// (32 bytes): position, normal as half floats (x, y, z, 0), texture coordinates and alpha. The extra
// part (20 bytes) holds light-map coordinates, the color as four bytes (red, green, blue, 255) and the
// tangent as half floats. Colors come from the mesh files' bytes, so they come back exactly. Most
// primitives have no light map, color or tangent: they share one run of extra parts with the values
// they would have (see gpuStreams), so theirs take no room.
constexpr std::uint32_t kGpuVertexBytes = 32, kGpuExtraBytes = 20;
constexpr std::uint32_t kGpuNormalOffset = 12, kGpuUvOffset = 20, kGpuAlphaOffset = 28;
constexpr std::uint32_t kGpuLightUvOffset = 0, kGpuColorOffset = 8, kGpuTangentOffset = 12;
// A float as a half float, rounded to the nearest (ties to even).
std::uint16_t halfFloat(float f);
// One vertex of kVertexFloats floats as its two parts.
void gpuBase(const float* vertex, std::uint8_t* out);
void gpuExtra(const float* vertex, std::uint8_t* out);
// Whether a vertex's extra part differs from the one a vertex without a light map, color and tangent has.
bool hasExtra(const float* vertex);

// Four joints, four weights, the vertex's place in the morph data (kNoMorphVertex for none) and its
// eye coordinates (see scene::Primitive::eyeUvs, 0 for none).
constexpr std::uint32_t kSkinBytes = 4 + 4 * sizeof(float) + sizeof(std::uint32_t) + 2 * sizeof(float);
constexpr std::uint32_t kSkinEyeOffset = 4 + 4 * sizeof(float) + sizeof(std::uint32_t);
constexpr std::uint32_t kNoMorphVertex = 0xFFFFFFFF;
// A morphing vertex's floats in the morph data: per stream its position delta and the morph it takes
// (x, y, z, morph), then per stream its normal delta (x, y, z, 0).
constexpr std::uint32_t kMorphVertexFloats = 2 * scene::Primitive::kMorphStreams * 4;

// Where a primitive lies in its set of mesh buffers (see MeshData). Meshes share a few buffers,
// because binding a different buffer for every draw is slow.
struct GpuPrimitive {
    std::uint32_t buffers = 0;  // index into the scene's mesh buffer sets
    std::uint32_t firstVertex = 0;
    std::uint32_t firstIndex = 0;
    std::uint32_t firstSkin = 0;  // in the set's skin data, for skinned primitives
    bool skinned = false;         // has joints and weights per vertex
    unsigned count = 0;     // indices
    // Its lists of fewer triangles (see scene::Primitive::lighter), which follow the full one.
    struct Lighter {
        float distance = 0;
        unsigned skip = 0, count = 0;  // indices from `firstIndex` to the list, and in it
    };
    std::vector<Lighter> lighter;
    unsigned vertices = 0;  // vertices, which the indices count from 0
    int material = -1;
    // Its first extra part in the set's extra stream (see gpuStreams), and whether those are its own.
    std::uint32_t firstExtra = 0;
    bool ownExtras = false;
    bool lightMapped = false;  // has light-map coordinates
    bool vertexColors = false;  // has its own vertex colours
    bool tangents = false;     // has tangents (and texture coordinates), for normal maps
    std::size_t source = 0;    // its index among the scene mesh's primitives
    bool shadowGroup = false;  // one of the model's ground or wall shadow groups (see scene::objectshadow)
    std::uint8_t wallShadow = 0;  // its scene::objectshadow::WallShadow bit, 0 for none
    int alphaSort = -1;  // see scene::Primitive::alphaSort
    int groupIndex = -1;  // see scene::Primitive::groupIndex
    // The box around its vertices in model space. Skinned primitives move out of it (see skinBounded).
    std::array<float, 3> low{}, high{};
    bool hasBox = false;  // the box is finite
    bool cullable = false;
    // For a sea's surface (see scene::Material::skirtSea): boxes around its triangles that aren't
    // faded out whole, by square of ground, which tell where on the screen it is far closer than its one large box.
    struct Patch {
        std::array<float, 3> low, high;
    };
    std::vector<Patch> patches;
    // For a skinned primitive: the box its vertices stay in with morph weights from 0 to 1, and the
    // highest joint it reads. skinBounded means its joint weights are never negative and sum to at
    // most 1, so each posed vertex lies within the box's copies under its joints and the model origin.
    std::array<float, 3> morphLow{}, morphHigh{};
    std::uint8_t mostJoint = 0;
    bool skinBounded = false;
    // A mirror's glass (see scene::Material::mirror) that lies flat: its plane in model space as a
    // unit normal toward its front and an offset, a point p lying on it where dot(normal, p) + offset
    // is 0. The glass of an object playing a clip is one while all of it follows one joint (glassJoint,
    // -1 without joints), so it stays flat.
    bool mirror = false;
    std::array<float, 4> plane{};
    int glassJoint = -1;
};

struct GpuMesh {
    std::vector<GpuPrimitive> primitives;
    // The box around its cullable primitives' boxes, tested first so most primitives need no test.
    std::array<float, 3> low{}, high{};
    bool anyCullable = false;
};

// Meshes laid out for one set of mesh buffers.
struct MeshData {
    std::vector<float> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<std::uint8_t> skin;
    std::vector<float> morphs;  // the morphing vertices' deltas (see kMorphVertexFloats)
    bool tooBig = false;  // some primitives were left out (a buffer's size is 32-bit)
};

// A set's vertices laid out for the SDL GPU renderer (see kGpuVertexBytes).
struct GpuStreams {
    std::vector<std::uint8_t> base, extras;
};
// Lays out `vertices` (MeshData::vertices) as the two streams. Each of `primitives` (all those drawn
// from these vertices) gets its own extra parts when any of its vertices needs them, and otherwise
// points at the shared run at the end, which is as long as the longest of them.
GpuStreams gpuStreams(std::span<const float> vertices, std::span<GpuPrimitive* const> primitives);
// The primitives of `meshes`, leaving out the meshes `skip` marks.
std::vector<GpuPrimitive*> primitivesOf(std::vector<GpuMesh>& meshes, const std::vector<bool>* skip = nullptr);

// The plane a primitive's triangles lie in, as GpuPrimitive::plane, its normal toward the side their
// corners run counterclockwise seen from. None when they have no area or don't lie flat.
std::optional<std::array<float, 4>> flatPlane(const scene::Primitive& p);
std::optional<int> onlyJoint(const scene::Primitive& p);
// See GpuPrimitive::patches. `low` and `high` are the primitive's finite box. Every index must be below
// the number of vertices.
std::vector<GpuPrimitive::Patch> trianglePatches(const scene::Primitive& p, const std::array<float, 3>& low, const std::array<float, 3>& high);

// How sharply the surface bends at each vertex, in turns of the normal per metre: the mean over its
// edges of how far the normals at their ends differ over the edge's length. Thin parts (ears, noses,
// fingers) bend most. Empty when the primitive has no normals. Soft skin light uses it.
std::vector<float> vertexCurvature(const scene::Primitive& p);

// Writes vertex `i` of a primitive as the GPU takes it (kVertexFloats floats at `v`), as packMesh does
// for a primitive that isn't a skinned Sim surface.
void packVertex(const scene::Primitive& p, std::size_t i, float* v);
// Appends a mesh's primitives to `data`, the set of mesh buffers numbered `buffers`.
GpuMesh packMesh(const scene::Mesh& mesh, std::span<const scene::Material> materials, std::uint32_t buffers, MeshData& data);

} // namespace ts2::render
