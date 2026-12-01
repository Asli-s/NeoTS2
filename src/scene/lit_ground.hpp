// Not in the original game: the light a lot's ground and floors send back up, for bounce light on
// what stands over them.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ts2::scene {

struct Scene;
struct Transform;
struct ObjectLighting;
struct ScenePose;

// A grid over the lot, storey by storey, of the light each spot of ground or floor sends back up: the
// light on it times its colour, blurred over about a tile so a spot also stands for what is around
// it. The sun's part is kept apart from the rest, so the shader can take it away under a Sim's or
// object's shadow. The walls' faces send their light too. The scene's fragment shader adds it to
// surfaces facing toward them, more the nearer they are.
struct LitGround {
    static constexpr int kPerTile = 2;           // texels a tile, along x and y
    static constexpr float kNone = -1.0e4f;      // the height where a storey has no floor
    int width = 0, height = 0;                    // texels along the lot's x and y
    int levels = 0;                               // storeys from the ground storey up
    // By level, then y, then x. rgb: the sun's light sent back up, a: the floor's height there (kNone
    // for none).
    std::vector<std::array<float, 4>> texels;
    // The same for the rest of the light, a: the texel's room (0 outdoors).
    std::vector<std::array<float, 4>> rest;
    // How much of `rest` the shader sends.
    static constexpr float kRestSent = 0.5f;
    // The same again: rgb, the light sent (the sun's and kRestSent of the rest) averaged over about
    // three tiles, and a, 1 on a floor in a room. A room's light already spreads such an average over
    // the room, its colours paled as the room's light pales them, so a floor there sends only how
    // much it differs from it.
    std::vector<std::array<float, 4>> average;
    // The straight walls along tile edges, kWallTexels each: by level, then the walls along x (from
    // (x, y) to (x + 1, y)), then those along y (from (x, y) to (x, y + 1)), each by y then x over one
    // more than the tiles each way. 0: the wall's bottom and top heights and 1 where one stands,
    // 1: the light its face toward +y (along x) or +x (along y) sends, 2: its other face's. A face
    // looking into a room (a 1) sends how much it differs from the faces around it, which can be
    // less than nothing.
    static constexpr int kWallTexels = 3;
    std::vector<std::array<float, 4>> walls;
    // The objects' light: a grid over the lot from just under its lowest floor, cells `cell` wide,
    // at `levels` sizes each half the one before. Each cell keeps six packed values, for the light
    // it sends toward +x, -x, +y, -y, +z and -z: rgb, how much the light its solid part sends that
    // way differs from the average around it (see average), packed as 128 + 255 x difference / 4,
    // and a, how solid it is. Floors and walls are solid and send nothing here, as the lit ground
    // holds their light. A coarser cell lays each way's light front to back as seen from where it
    // goes, so walls hide what is behind them at every size. By level, then z, then y, then x.
    // Shared by the copies made as the lot is lit again, none before its objects are added.
    struct Grid {
        std::array<float, 3> origin{0, 0, 0};
        float cell = 0;
        int nx = 0, ny = 0, nz = 0, levels = 0;
        std::vector<std::uint32_t> cells;
    };
    std::shared_ptr<const Grid> grid;
    // The scene's frame to the lot's own, three rows of a rigid transform.
    std::array<float, 12> toLot{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    float strength = 1;  // what the bounce is multiplied by
};

namespace litground {

using Color = std::array<float, 3>;

struct Inputs {
    // The colour of the floor covering on a tile's quarter (0: -x, 1: +y, 2: +x, 3: -y), or of the
    // ground on the ground storey, none where the storey has no floor there. Levels count from the
    // ground storey.
    std::function<std::optional<Color>(int level, int x, int y, int quarter)> floorColor;
    // A storey's floor height at a tile corner.
    std::function<float(int level, int x, int y)> corner;
    // Whether a tile's quarter is outdoors, where the light maps' alpha says how much sun reaches.
    std::function<bool(int level, int x, int y, int quarter)> outdoors;
    // The room a tile's quarter is in, so floor light stays in its room.
    std::function<int(int level, int x, int y, int quarter)> room;
    // Full sun's light on flat ground, as the light maps count light (1 for a texel's full light).
    Color sunOnFlat{0, 0, 0};
    float roomSaturation = 0.5f;  // how much of a covering's colour the room's light shows
    // The colour of a wall covering's material, none where it isn't known.
    std::function<std::optional<Color>(const std::string& material)> wallColor;
    int groundGridLevel = 0;  // the grid level of the ground storey, where the walls' levels count from
    float strength = 1;
};

// The lit ground of a lot whose floor light maps `scene` holds, with the light in them now.
LitGround build(const Scene& scene, const Inputs& in);

// What filling the objects' grid needs from a scene, copied so it can be filled beside the game:
// each lit part of a lot object with its shape (shared by the objects drawing the same mesh), where
// it stands, its colour and its light.
struct ObjectSamples {
    struct Shape {
        std::vector<float> positions, normals;
        std::vector<std::uint32_t> indices;
    };
    struct Part {
        std::size_t shape = 0;  // into shapes
        std::array<float, 12> place{};  // its transform in the scene, as Transform::m
        std::array<float, 12> toLot{};  // the scene's frame to the lot's
        Color color{1, 1, 1};           // its material's colour times its texture's average
        int lighting = -1;              // into lightings
        float sun = 1;                  // how much of the sun reaches it
        bool unlit = false;             // shown as its texture, as a lamp's glowing parts are
        float cover = 1;                // how much of a cut-out surface its texture shows
        bool daylight = false;          // lit by the daylight, no room's or lamp's light set of its own
    };
    std::vector<std::shared_ptr<const Shape>> shapes;
    std::vector<Part> parts;
    std::vector<ObjectLighting> lightings;
};

// What `scene`'s lot objects need for their grid, as they are lit now. `toLot` takes the scene's
// frame to the lot's.
ObjectSamples gatherObjects(const Scene& scene, const Transform& toLot);
// The objects' grid over `lit` (see LitGround::Grid), none for a lit ground without floors.
std::shared_ptr<const LitGround::Grid> fillGrid(const LitGround& lit, const ObjectSamples& objects);
// Both at once, into `lit`.
void addObjects(LitGround& lit, const Scene& scene, const Transform& toLot);

// The balls the Sims of `scene`, posed by `pose`, send bounce light from: one for each joint of their
// meshes that moves enough vertices, where those lie at rest, sized by how far they spread and
// coloured by their outfit there. Three rows each: the middle in the lit ground's lot frame and the
// radius, then how much the light sent toward +x, -x, +y, -y, +z and -z differs from the average
// around it (see LitGround::average), each as packed RGB the way the objects' grid packs it, the bits
// in a float. None without a lit ground.
void simBalls(const Scene& scene, const ScenePose& pose, std::vector<std::array<float, 4>>& out);

// The average light sent (see LitGround::average) on the highest floor at or below a point in the
// lot's frame, none off the floors.
Color averageAt(const LitGround& lit, float x, float y, float z);

// Whether a point in the lot's frame stands over a floor in a room.
bool indoorAt(const LitGround& lit, float x, float y, float z);

// Whether lots are lit with bounce light (the Bounce light launcher option), off by default.
void setOn(bool on);
bool on();

} // namespace litground

} // namespace ts2::scene
