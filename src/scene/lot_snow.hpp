#pragma once

#include "content/lot.hpp"
#include "scene/scene.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace ts2::scene {

// Snow or hail on a lot and on the ground around it. Some snow is a thin layer laid over the ground
// and floors. Much snow also gets a ground of its own, 0.2 to 0.4 above the lot's.

// What lies on the ground now.
struct SnowState {
    int level = 0;       // 0 none, 1 some, 2 much
    bool hail = false;
    bool night = false;

    bool operator==(const SnowState&) const = default;
};

// The scene's images snow is drawn with, -1 for one the game doesn't have.
struct SnowImages {
    int first = -1, second = -1;  // the thin layer's two pictures
    int hail = -1;
    int bump = -1;                // deep snow's normal map
    int roof = -1;                // the thin layer's on roofs
    int noise = -1;               // breaks up the edges of the snow on objects
};

// What decides where snow lies on a lot. Points are in the lot's tiles, storeys count from the ground's 0.
struct SnowPlaces {
    std::int32_t width = 0, height = 0;  // tiles
    std::int32_t groundLevel = 0;        // the ground storey's level in the scene
    std::function<bool(std::int32_t storey, float x, float y)> open;       // the quarter tile is open to the sky
    std::function<bool(float x, float y)> openToDeep;                      // and no driveway or other object keeps deep snow off the ground storey's tile
    std::function<bool(float x, float y)> noRoom;                          // in no room of the ground storey and under no roof's region
    std::function<bool(std::int32_t storey, std::int32_t x, std::int32_t y)> locked;  // a road or sidewalk tile
    std::function<bool(float x, float y)> beach;
    std::function<bool(float x, float y)> pool;
    std::function<bool(std::int32_t x, std::int32_t y)> wet;               // the tile has a corner under a pond's water
    std::function<std::optional<float>(float x, float y)> waterHeight;     // a pond's surface as drawn
    std::function<bool(std::int32_t x, std::int32_t y)> cleared;           // an object on the tile keeps deep snow off it
    std::function<float(float x, float y)> floorHeight;                    // the ground storey's
    std::function<std::array<float, 3>(float x, float y)> landNormal;      // which way the land past the lot's edge faces, empty for the floor's own
    std::vector<content::CurvedPoolCorner> curvedPools;
    std::vector<std::array<float, 4>> walls;                               // the ground storey's walls and fences, x0, y0, x1, y1
};

// The thin layer's draw layer, just after rugs and driveways, so it lies over them too.
inline constexpr int kThinSnowLayer = -1;

// A piece of the thin layer, lying exactly on the ground or floor instance `on`.
struct ThinSnow {
    std::size_t on = 0;
    bool road = false;  // on locked tiles, which get only the first of the two pictures
    Primitive surface;
};
// The thin layer over a lot's ground and floors as the scene draws them.
[[nodiscard]] std::vector<ThinSnow> thinSnow(const Scene& scene, const SnowPlaces& places);

// The colour snow's own shading takes: what sunlight on deep snow and on objects is multiplied by, and for a
// roof's thin layer the light added to it. With realistic nights (not in the original game) it is as dim and
// grey at night as the rest of the light.
[[nodiscard]] std::array<float, 3> snowTint(SnowCover::Kind kind, bool night, bool neighborhood);

// The least part of the sunlight deep snow on a roof shows, however far it turns away. None in the original
// game. Realistic nights leave so little other light that the dark side would be black.
[[nodiscard]] float snowLeastSun(SnowCover::Kind kind, bool night);

// The surface of deep snow on the ground storey, in the lot's coordinates. It rises and falls a little,
// is heaped along walls, and slopes down to the floor at the lot's edge and where it ends. It stops
// at the surface of ponds, whose beds show the thin layer alone. Unlike in the original game, the slope at
// the lot's edge isn't shaded, so no line shows where the land around it begins. Empty for a lot larger
// than 256 tiles a side.
[[nodiscard]] Primitive deepSnow(const SnowPlaces& places);

// Covers the lot's own roofs with a thin layer, for some snow only. The instances changed are returned.
std::vector<std::size_t> snowOnRoofs(Scene& scene, const SnowState& state, const SnowImages& images);

// The snow on an object of the scene, or none where `lies` is false or the picture is missing.
[[nodiscard]] SnowCover objectSnow(const SnowImages& images, bool lies);
// Snow on the neighborhood's plants and decorations in a range of instances. One wearing a season's own
// model has none, since a snowy model has its snow already. The instances changed are returned.
std::vector<std::size_t> snowOnProps(Scene& scene, std::size_t first, std::size_t count, const SnowState& state, const SnowImages& images);

// Covers the ground around the lot and its roads with what lies there now. The instances changed are
// returned.
std::vector<std::size_t> snowAroundLot(Scene& scene, const SnowState& state, const SnowImages& images);

// Not in the original game, which shows no neighbor's house in lot view: shows on those houses what lies
// on the land now (see Instance::neighborSnow). The instances changed are returned.
std::vector<std::size_t> snowOnNeighbors(Scene& scene, const SnowState& state, const SnowImages& images);

} // namespace ts2::scene
