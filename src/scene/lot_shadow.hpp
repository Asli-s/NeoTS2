#pragma once

#include "content/user_props.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ts2::content {
struct Lot;
}
namespace ts2::scene {
struct Scene;
struct ShadowRoof;
}

namespace ts2::scene::lotshadow {

// The sun's shadow over a lot, as the game works it out for its light maps: a height map of eight
// samples a tile (the topmost floor over each spot, the tops of its walls, its roofs and its awnings),
// swept away from the sun.
// The light maps then dim the sun wherever the shadow passes above a surface.

constexpr int kSamplesPerTile = 8;
constexpr float kCell = 1.0f / kSamplesPerTile;

// A wall as the shadow sees it: tile points on a level. A fence or railing stands `fenceHeight`
// above its own level, any other wall reaches the floor of the level above.
struct Wall {
    int level = 0;
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool fence = false;
    float fenceHeight = 0;
};

// `level` is the storey its posts stand on.
struct AwningAt {
    int level = 0, x = 0, y = 0;
};

struct Inputs {
    int width = 0, height = 0;  // the lot in tiles
    int levels = 0;             // 0 .. levels - 1
    // The height of a level's floor at a tile corner.
    std::function<float(int x, int y, int level)> corner;
    // Whether a tile quarter has floor on a level (bit 0 west, 1 north, 2 east, 3 south). The ground
    // level always counts.
    std::function<bool(int x, int y, int level, int quarter)> floorAt;
    std::vector<Wall> walls;
    // The lot's roofs level by level, by id within a level. Greenhouse roofs cast no shadow. roofShift is how far `around` moved the lot's tiles.
    std::shared_ptr<const std::vector<ShadowRoof>> roofs;
    float roofShift = 0;
    std::vector<AwningAt> awnings;
    // The ground's height at a point when it is drawn other than between its saved corners (smooth
    // lot skirts round its sea bed, not in the original game), so it casts and takes the sun's
    // shadow where it is drawn. Empty otherwise.
    std::function<float(float x, float y)> drawnGround;
};

struct Grid {
    int width = 0, height = 0;          // samples
    std::vector<float> heights, ground, shadow;
    // The shadow's height over a point (world tiles), or -1000 outside the grid.
    float shadowAt(float x, float y) const;
    float groundAt(int sampleX, int sampleY) const;
};

// A lot's floors, corner heights and walls. A covering for which `fenceHeight` gives a height is a
// fence or railing standing that high above its floor. The inputs read from `lot`, which must
// outlive them. pagodas: the install's pagoda roof settings. A covering `halfWall` picks casts from
// a stage's height up where both its ends touch the stage, as the game has it for half walls but
// not for fences.
Inputs fromLot(const content::Lot& lot, const std::function<std::optional<float>(std::uint32_t covering)>& fenceHeight,
              const content::PagodaTuning& pagodas = {}, const std::function<bool(std::uint32_t covering)>& halfWall = {});

// Not in the original game: a ceiling over every tile quarter that is in a room and has none above it,
// as triangles, so that the sun Sun Shadows at Realistic draws reaches rooms through their windows
// alone. `roomAt` gives the room at a point of a level, 0 outdoors. `open` picks tiles under glass.
std::vector<std::array<float, 3>> ceilings(const Inputs& in, const std::function<std::int16_t(int level, float x, float y)>& roomAt,
                                           const std::function<bool(int x, int y)>& open);

// The height of a level's floor at a point: between its four corners (levels outside the lot's are
// a storey (3) below its lowest or above its highest).
float elevation(const Inputs& in, float x, float y, int level);

// A tile's four corner heights on a level, for many elevations in one tile: on the lot's own
// levels, elevation(in, x, y, level) is cornersOf(in, floor(x), floor(y), level).at(x, y).
struct Corners {
    float x0y0 = 0, x1y0 = 0, x0y1 = 0, x1y1 = 0;
    float at(float x, float y) const;
    // The same from how far (x, y) lies into the tile, 0..1 each way.
    float between(float fx, float fy) const;
};
Corners cornersOf(const Inputs& in, int x, int y, int level);

// The same lot with `margin` tiles of open ground around it each way, that ground at the height of
// the lot's nearest edge, so the shadow can be followed past the lot's edge onto the lot skirt (the
// game's stops at the edge). The returned inputs read `in`'s, as those read the lot.
Inputs around(const Inputs& in, int margin);

// `sun` points toward the sun, normalized. Lots larger than 256 tiles a side give nothing.
Grid build(const Inputs& in, const std::array<float, 3>& sun);

// The same in two steps, for a shadow that other lots' buildings take part in (not in the original
// game, whose shadow stops at the lot's edge): the heights alone, then the shadow swept over them.
Grid heights(const Inputs& in, const std::array<float, 3>& sun);
void sweep(Grid& grid, const std::array<float, 3>& sun);

// Another lot's heights. `place` takes that lot's tiles to this lot's, as the rows of a 3 x 4 matrix.
struct Caster {
    std::shared_ptr<const Grid> grid;
    std::array<float, 12> place{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
};
// Lays each caster's heights and ground over the samples around the lot in `grid`, which was made
// with `margin` tiles around the lot (see around), where something stands on the caster's ground.
// The lot's own samples are left as they are. Lots stand a whole number of quarter turns from each
// other, so samples fall on samples.
void addCasters(Grid& grid, int margin, const std::vector<Caster>& casters);

// The middle of a grid made with `margin` tiles around a lot, with `keep` of them left on each side.
Grid inner(const Grid& grid, int margin, int keep);

// How much of the sun reaches a point under a shadow `depth` deep (the shadow's height above it):
// all of it at or above the shadow, fading out over `zone` (hmSunLightTransitionZone) below it.
float sunVisible(float depth, float zone);

// How high a fence casts its shadow: the top of its post model, even where the rail is taller,
// as the models stand in `scene` (meshes named after them). A fence with no post casts from its
// rail. 0 when the model is not there.
float fenceTop(const Scene& scene, const std::string& post, const std::string& rail);

} // namespace ts2::scene::lotshadow
