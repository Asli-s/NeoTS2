// What drawing a frame needs from the game's rules, apart from any graphics API: what is in view, in
// which order it is drawn, and the numbers the shaders are given for each draw. A renderer carries
// the plan out with its own calls.
#pragma once

#include "render/lamp_shadows.hpp"
#include "render/math.hpp"
#include "render/mesh_pack.hpp"
#include "render/shared_state.hpp"
#include "render/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace ts2::render {

constexpr std::size_t kObjectLights = 8;  // as many as the game's shaders take

struct VertexUniforms {
    float viewProjection[16];
    float model[16];
    float ambient[4];  // w: 1 when lit as the game lights objects (see scene::ObjectLighting), 3 as its lot skirt
    float lightDirections[kObjectLights][4];  // w: a point light's range squared (0: directional)
    float lightColors[kObjectLights][4];      // w: 1 when the light adds highlights
    float lightPositions[kObjectLights][4];   // a point light's position and falloff
    float lightCones[kObjectLights][4];       // a spot light's edge cosine, 1 / (inner - edge) cosines, 1, the share of a soft reach it fades over
    float thumbnail[4];  // the material's diffuse and the thumbnail scale (see scene::ObjectLighting)
    float pixelLights[4];         // how many lights are lit per pixel through the normal map, and which (whole numbers)
    float eye[4];                 // the camera's position
    float specular[4];            // the material's specular scale and power (0: none)
    // A cel-shaded material (see scene::CelShade). x: 1 for its colour, 2 for its outline (0: neither),
    // y: the rim's offset, or the outline's depth push, z: the rim's light damping, w: shininess.
    float cel[4];
    float celLight[4];  // xyz: toward the light in the world, w: the outline's width
    // xyz: the camera's right, forward and up added together (see celShadeLight in object_light.hlsli),
    // w: the material's depth offset in clip space (see scene::Material::depthOffset).
    float celHalf[4];
    float swing[4];  // x: scene::Swing's kind plus 1 (0: none), y: its angle, z: its reach
};

struct SkinnedUniforms {
    VertexUniforms frame;
    std::uint32_t jointBase;
    std::uint32_t morphRow;  // see RendererState::morphRow
    std::uint32_t padding[2];
    float eyes[4];  // see RendererState::eyesOf
};

struct FragmentUniforms {
    float color[4];
    float sunDirection[4];  // w: the scene::Material::TextureUse
    float hasTexture;
    float alphaCutoff;
    float unlit;
    float alphaReplicate;  // above 0: the texture's alpha times this stands in for its colour
    float lightMap[4];  // x: the gain on the light map (0: none), y: 1 to leave the material's colour out, z: 1 for terrain
    float pixelLightColors[3][4];  // the colours of the lights lit per pixel
    float pixelLightCount;         // how many (0: none)
    float normalMapped;            // 1: the per-pixel normal from the normal map, 0: straight out
    float simLighting;             // 1: lit as the game's Sim materials (see scene::Material)
    float lightMapFade;            // how much of the light map is the new one (see IRenderer::setLightMapFade)
    float envCube[4];              // the environment cube's colour scale, w: 1 when on (see scene::Material)
    // The camera's right, up and forward, right's w 1 to look the cube up in the camera's space.
    float cameraRight[4];
    // Their w: how much of v is added to u and of u to v, for a turning texture (see showTexture).
    float cameraUp[4];
    float cameraForward[4];
    float emissive[4];  // added to the light before the texture (see scene::Material), w: 1 when on
    float uvTile[4];    // the texture coordinates times xy plus zw (see showTexture)
    float shadowReceiver[4];  // x: 1 when Sims' projected shadows fall on it, y: its level, z: 1 to fade them by the light map, w: 1 for a floor
    float caustics[4];        // x: 1 for a pool floor, 2 for a pool wall, 3 for the caustics alone over a pond's ground, 0 for none (see scene::Material), yzw: the texture light
    float neighborLight[4];   // w: 2 for the ground around the lot, which leaves out the neighbors' real houses' lots
    float wallMask[4];        // x: 1 when a wall mask cuts it, y: 1 when the mask runs the other way along u (see scene::Material::mask), z: the bits of the other shadow lamps (see skinLight), w: 1 when lamps' shadows and light through windows may fall on it, 1.25 for a door, arch or window, for a Sim with views of its own 2 plus its place
    float terrainTexture[4];  // x: 1 for terrain, y: 1 with a detail texture, z: its repeats (see scene::Material::terrain), w: 1 to hide how the texture itself repeats
    float underwaterShade[4];  // x: 1 when darkened below the water (see scene::Material::partlyUnderwater), y: 1 when hazed under a pool-style sea, z: 1 for the ground lot view hazes
    float skirtLamps[3][4];    // a lot skirt's lamp light from the light map: its coordinates' rows, then x the gain (see scene::Instance::skirtLampMap)
    float skinLight[4];        // x: 1 to light it as skin (see IRenderer::setSoftSkinLight), y: 1 when its texture's alpha is how much is skin, z: 1 for an alien's, w: the bits of the first 24 shadow lamps lighting it, -1 for all of them (0 for none). For a door, arch or window y and z are less than 0, the bits of the lamps in other rooms than its part
    float highlight[4];        // x: 1 for a highlighted floor tile, 2 for a wall tile (0: none), y: its grey (see TileHighlight)
    float highlightToTile[2][4];  // the scene to the tile's u and v, 0 to 1 across it
    float streetShadow[2][4];     // see IRenderer::setStreetShadow
    // A cel-shaded material: x 1 for its colour, 2 for its outline (0: neither), y 1 with a rim, 2 with
    // an inverted rim, z 1 with a highlight, w 1 when the ramp's row is the vertices' alpha.
    float cel[4];
    float snow[4];         // x: the kind of snow (see scene::SnowCover::Kind), y: 1 at night, z: how much of the second picture shows, w: 1 for a lot's lit as on the land around it
    float snowRepeat[4];   // xy: how often each of its pictures repeats in a tile, z: 1 to hide how they repeat. Deep snow, xyz: the ground under the cursor, w: 1 for its solid part, 2 for the see-through part (0: whole)
    float snowAmbient[4];  // rgb: the ambient light on deep snow, roofs and objects, w: the red of an object's first light
    float snowTint[4];     // rgb: see scene::snowTint, w: see scene::snowLeastSun
    float shimmer[4];      // xyz: the direction to the light the snow's glints catch, w: how strong they are (see IRenderer::setSnowShimmer)
    float shimmerEye[4];   // xyz: the camera's position
    float sunSplit[4];     // rgb: the sun's light in the light map, w: 1 when the sun's view shades it, 2 for a neighbor's ground, 3 for a thing in a room, whose lights hold no sun, rgb then the sun's light on things outdoors (see Shadows::sunLight)
};

// The shaders' constant buffers pack in 16-byte rows, so these must match them field for field.
static_assert(sizeof(VertexUniforms) % 16 == 0 && offsetof(VertexUniforms, eye) == 688 && offsetof(VertexUniforms, specular) == 704 &&
              offsetof(VertexUniforms, celHalf) == 752);
static_assert(offsetof(VertexUniforms, swing) == 768 && offsetof(SkinnedUniforms, jointBase) == 784 && sizeof(SkinnedUniforms) % 16 == 0);
static_assert(sizeof(FragmentUniforms) % 16 == 0 && offsetof(FragmentUniforms, lightMap) == 48 &&
              offsetof(FragmentUniforms, envCube) == 128 && offsetof(FragmentUniforms, emissive) == 192 &&
              offsetof(FragmentUniforms, uvTile) == 208 && offsetof(FragmentUniforms, shadowReceiver) == 224 &&
              offsetof(FragmentUniforms, caustics) == 240 && offsetof(FragmentUniforms, highlight) % 16 == 0 &&
              offsetof(FragmentUniforms, highlightToTile) == offsetof(FragmentUniforms, highlight) + 16);

// The Sims' shadow pictures share one atlas, a square of tiles each simshadows::kResolution texels
// wide.
constexpr int kShadowTilesAcross = 4;
constexpr std::size_t kMaxShadowCasters = kShadowTilesAcross * kShadowTilesAcross;

// The most neighbors drawn as real houses whose lots the ground around a lot leaves out. The scene
// shader's neighborGround array holds as many.
constexpr std::size_t kMaxNeighborGrounds = 32;
// The most rows of the neighborhood's underwater gradient the scene shader is given (the game's has 64).
constexpr std::size_t kUnderwaterRows = 64;

// What the scene's fragment shader is given once a frame about the Sims' projected shadows.
struct ShadowUniforms {
    // Each caster's picture camera (see simshadows::camera), indoors its quad (simshadows::indoorQuad).
    float cameras[kMaxShadowCasters][16];
    float casters[kMaxShadowCasters][4];   // x, y: its tile's corner in the atlas (0..1), z: its level, w: 1 indoors
    float shade[4];                        // rgb: what a shadow multiplies the ground by, w: how many casters
    // The lot objects' shadows: the grid's first tile (x, y) and its size in tiles (z by w, 0 for none).
    float objectGrid[4];
    // The pools' caustics: world to the pool shadow map's texture coordinates and depth, world to
    // the lot, and toward the sun with the time in seconds.
    float poolShadow[16];
    float toLot[16];
    float poolSun[4];
    float ambientOcclusion[4];  // x: 1 when the surfaces drawn are multiplied by it, y: 1 when only their bounce light is
    // The lots of the neighbors drawn as real houses (x0, x1, y0, y1 in the world), which the ground around
    // the lot leaves out, and how many there are (the first number).
    float neighborGround[kMaxNeighborGrounds][4];
    float neighborGrounds[4];
    // The neighborhood's underwater gradient: x the water's height, y the depth the gradient spans,
    // z how many of its rows are given (0 for none, outside the neighborhood view), and the rows
    // from the surface down.
    float underwater[4];
    float underwaterGradient[kUnderwaterRows][4];
    // The lot's outdoor floor quarters, the only floor the objects' pictures fall on: the scene's
    // frame to the lot's (three rows), and the mask's tiles along x and y, its first level and how
    // many levels it holds (0 for none, when every floor takes them).
    float objectFloorsToLot[3][4];
    float objectFloors[4];
    float seaLevel[4];      // x: the pool-style sea's surface, which its haze is deepened from, yz: the tiles along x and y its cover is known for (0 for none), w: how bright its haze is (see scene::PaintedTerrain::seaLight)
    float seaTile[4];       // x: the size of those tiles (see scene::PaintedTerrain::seaCover)
    // The lot's lit ground for bounce light (see scene::LitGround): the scene's frame to the lot's
    // (three rows), then its texels along x and y, its levels (0: none) and its strength, then the
    // level of the lot's ground as Sims' and objects' shadows count levels and 1 where it holds walls,
    // then the objects' grid's origin and cell size, and its cells along x, y and z and its levels (0:
    // none).
    float litGroundToLot[3][4];
    float litGround[4][4];
    // What the sun sees (see SunView): the world to its texture coordinates and depth, toward the sun,
    // and its size in texels (0 for none) with how far a surface is moved out along its normal and
    // toward the sun, so that it doesn't shade itself.
    float sunMap[16];
    float sunMapToSun[4];
    float sunMapSize[4];
};
static_assert(sizeof(ShadowUniforms) % 16 == 0 && offsetof(ShadowUniforms, shade) == 1280 && offsetof(ShadowUniforms, objectGrid) == 1296 &&
              offsetof(ShadowUniforms, poolShadow) == 1312 && offsetof(ShadowUniforms, poolSun) == 1440);

// The lamps casting shadows (see LampPicks).
struct LampUniforms {
    float lampPlaces[kShadowLamps][4];  // xyz, w: the height of its storey's floor
    float lampColors[kShadowLamps][4];  // rgb, w: its falloff
    // A spot light's way back up its beam, w: its cone's outer edge (a cosine), both times its strength on
    // floors over that on things. For others floorColor and floorFade.
    float lampAxes[kShadowLamps][4];
    // x: one over a spot light's cone's soft width (over the same strength), for others floorRest, y: 1 for a
    // spot light plus 2 with a window near, z: how much of its shadows show, w: how far it lights things.
    float lampCones[kShadowLamps][4];
    float lampMap[4];  // x: the texels a side of each view, y: how far their shadows reach, zw: rows and blocks (see LampLayout)
    std::uint32_t lampWindows[kShadowLamps][kWindowViews];  // see windowsInView
};
// A shader reads no farther than this into its values with Vulkan.
static_assert(sizeof(ShadowUniforms) <= 4096 && sizeof(LampUniforms) <= 4096);

// The views of single Sims (see ShadowSims), a Sim's kSimLamps after each other.
struct SimLampUniforms {
    float views[kShadowSims * kSimLamps][3][4];  // see CloseView::rows, the first one's w: its lamp's place plus 1 (0 for none)
    float simMap[4];                             // x: the texels a side of each, y: where they start down the lamps' map, zw: that map's size
};
static_assert(sizeof(SimLampUniforms) <= 4096);

// The lot objects' pictures from the sun: an atlas of kObjectTilesAcross square tiles of
// simshadows::kResolution texels, each picture in the corner of its tile.
constexpr int kObjectTilesAcross = 16;
constexpr std::size_t kMaxObjectPictures = kObjectTilesAcross * kObjectTilesAcross;
// The places' list: a row of kObjectPlaceTexels texels each (the camera's first three rows, then
// the tile's corner, the picture's share of the atlas and the level, then the rect).
constexpr int kObjectPlaceTexels = 5;
constexpr std::size_t kMaxObjectPlaces = 1024;
// The grid over the lot: up to kObjectGridSlots places per tile, kObjectGridTexels texels of four
// each. A picture's box spans several tiles, so a tile in a flower bed or by a fence is reached by many.
constexpr int kObjectGridTexels = 8;
constexpr int kObjectGridSlots = 4 * kObjectGridTexels;
constexpr int kMaxObjectGrid = 256;
// The outdoor floor mask: a texel per lot tile and level, a channel per quarter.
constexpr int kMaxObjectFloorTiles = 256;
constexpr int kMaxObjectFloorLevels = 8;

// What an object's picture is blurred into its tile with.
struct ObjectBlurUniforms {
    float weights[25][4];  // x only, see FramePlan::outdoorBlurWeights
    float tile[4];         // x, y: the tile's corner in the atlas (texels), z: the picture's size (texels)
};

// What the blur shader is given: each tap's weight (see simshadows::blurWeight), across then up.
struct ShadowBlurUniforms {
    // The taps' weights out to 3 texels, x by (across + 3) * 7 + (up + 3), for the outdoor blur
    // (index 0, nothing past 2) and the indoor one (index 1).
    float weights[2][49][4];
    float indoor[kMaxShadowCasters][4];  // x: 1 when the caster in that tile is indoors
};

// A neighborhood's painted terrain (see scene::PaintedTerrain).
struct TerrainUniforms {
    float alphaSize, textureRepeat, cellTiles, layers, cellsX, cellsY, lightMapScale, litFrom;
    float gradientDepth, reflected;
    float slice, passAlpha;  // OpenGL 2 draws a pass per paint texture (see terrain.frag.hlsl), unused elsewhere
    float seaHaze;           // 1 under the neighborhood view's pool-style sea, 2 around the lot in lot view's
    float seaLevel;          // its surface, which its haze is deepened from
    float seaLight;          // how bright its haze is now (see scene::PaintedTerrain::seaLight)
    float breakTiling;       // 1 to hide how the paints repeat (OpenGL 2 leaves them repeating)
    float snowLight[4];      // added to the light map in snow (see scene::PaintedTerrain::snowLight)
};

struct WaterUniforms {
    float tint[4];
    float screen[2];
    float offset, scale, speed, time, padding[2];
};

// What a pool's water surface is drawn with (see pool.vert.hlsl).
struct PoolUniforms {
    float viewProjection[16];
    float model[16];
    float eye[4];
    float waveX[4];
    float waveY[4];
    float waveNormal[4];
    float light[4];
    float lightColor[4];
    float night[4];
    float time[4];
    float tint[4];
};
static_assert(sizeof(PoolUniforms) == 272);

// What a beach lot's sea is drawn with (see sea.vert.hlsl).
struct SeaUniforms {
    float viewProjection[16];
    float model[16];
    float eye[4];
    float time[4];  // x: seconds, y: how much the ripples blur the mirror image
    float tint[4];
    float scale[4];  // rgb: what the mirror image is multiplied by, a: opacity added
};
static_assert(sizeof(SeaUniforms) == 192);

// What the water in a lot's ponds is drawn with (see pond.vert.hlsl).
struct PondUniforms {
    float viewProjection[16];
    float model[16];
    float eye[4];
    float light[4];   // rgb: the outdoors' texture light, which tints the sky's reflection
    float ripple[4];  // x: seconds the lot has run unpaused, y: the slide's turn rate (radians a second), z: repeats per tile, w: 1 for ice
    float moonlight[4];  // rgb: the colour the ripples take in realistic nights, w: how far the water takes the moonlight's colour
};
static_assert(sizeof(PondUniforms) == 192);

// What the pond's fragment shader takes of them.
struct PondFragmentUniforms {
    float light[4];
    float moonlight[4];
};

// How far under a pool's water the lot is mirrored for its reflection.
constexpr float kPoolMirrorDrop = 0.01f;

// The pools' caustics tile and shadow map, in texels a side (the game's causticsTile and
// poolRenderTarget).
constexpr unsigned kCausticsTile = 64;
constexpr unsigned kPoolShadowMap = 1024;

// The sun's view of a pool, as the game fits it for the caustics: looking along the sun, across the
// pool's box (see scene::Instance::poolBox) widened 2 tiles each way and raised 6, as deep as the
// box is along the sun and as tall as that depth, hanging from the box's top. `clip` takes the
// world to its clip space (depth 0 to 1), `texture` to the shadow map's texture coordinates and
// depth, `toLot` to the lot.
struct PoolLight {
    Mat4 clip, texture, toLot;
};
// The sun's view of the played lot, for Sun Shadows at Realistic (not in the original game). `clip` takes
// the world to its clip space, `texture` to its texture coordinates and depth.
constexpr unsigned kSunMap = 4096;
struct SunView {
    Mat4 clip, texture;
    Vec3 toSun{};
    float texel = 0;  // a texel's side in the world
};
// Looking along the sun at the box around `points`, `margin` wider to each side. A caster nearer the
// sun than the box counts as standing at its near side. None without points or with a broken one.
std::optional<SunView> sunView(std::span<const Vec3> points, const Vec3& toSun, float margin);

// What a surface that blocks the sun is drawn with (see sun_caster.frag.hlsl).
struct SunCasterUniforms {
    float uvTile[4];
    float cut[4];   // x: the least alpha drawn (0 for all), y: 1 with a texture, z: the material's alpha, w: 1 to let light through see-through hair
    float mask[4];  // x: 1 when a wall mask cuts it, y: 1 when the mask runs the other way along u, zw: how much of v is added to u and of u to v
};

// u and v times `tile` xy, plus v and u times `cross`, plus `tile` zw.
struct TextureCoordinates {
    float tile[4] = {1, 1, 0, 0};
    float cross[2] = {};
};
TextureCoordinates showTexture(const scene::Material* m, double seconds);

// `seconds` is real time, which game speed doesn't change.
std::array<float, 4> swingAt(const scene::Material* m, const std::optional<std::array<float, 4>>& shapeColor, double seconds);

PoolLight poolLight(const std::array<float, 12>& lotPlace, const std::array<float, 6>& box, const Vec3& toSun);

// What draws the caustics tile: the flipbook's frame (column, row) out of 8 by 4, and its colour.
struct CausticsUniforms {
    float frame[4];  // xy: the frame's corner in the flipbook (0..1), zw: one frame's size
    float color[4];
};
CausticsUniforms causticsFrame(float seconds, float brightness);

// The view a pool's reflection is drawn with: `viewProjection` mirrored in the level plane at
// height `plane`, then flipped left to right as the game flips it, which keeps triangles' winding.
// Its depth is w minus the height above the plane, so nothing below the plane is drawn and the
// lowest surface in front wins, as in the game's reflection. `keepBelow` draws that much under the
// plane too (0 in the game).
Mat4 poolMirror(const Mat4& viewProjection, float plane, float keepBelow = 0);

// The view a mirror's reflection is drawn with: poolMirror's in any plane. `plane` is a unit normal
// toward the camera's side and an offset (see GpuPrimitive::plane), in world space. Nothing behind
// the plane is drawn, as the game clips its mirrors' reflections at the glass. `keepBehind` draws
// that much behind it too.
Mat4 planeMirror(const Mat4& viewProjection, const std::array<float, 4>& plane, float keepBehind = 0);

// What a mirror's glass is drawn with (see mirror.vert.hlsl): the same place as the scene's.
struct MirrorUniforms {
    float viewProjection[16];
    float model[16];
};
static_assert(sizeof(MirrorUniforms) == 128);

enum class InView { Outside, Inside, Partly };

// Where a model-space box lies against the view of `clip` (projection * view * model). It is
// outside when all eight corners are outside the same side of the clip volume (-w <= x, y <= w,
// 0 <= z <= w), so none of its triangles can show, and inside when no corner is outside any side.
InView boxInView(const Mat4& clip, const std::array<float, 3>& low, const std::array<float, 3>& high);
// The same answer as boxInView giving Outside, cheaper as most boxes on screen settle at their first corner.
bool boxOutside(const Mat4& clip, const std::array<float, 3>& low, const std::array<float, 3>& high);

// How the game sorts a blended surface: the view depth of its box's nearest corner, a corner at or
// behind the camera counting as on the near plane. `clip`'s last row gives the view depth (the
// projection's w).
float nearestDepth(const Mat4& clip, const std::array<float, 3>& low, const std::array<float, 3>& high, float nearZ);

// A texture a draw samples, as a renderer finds it among what it uploaded.
struct TextureRef {
    enum class Kind : std::uint8_t {
        White,      // stands in for surfaces without a texture
        Image,      // the scene's image `index`
        BlackCube,  // stands in for materials without an environment cube
        EnvCube,    // the scene's environment cube `index`
        FadeFrom,   // the light map `index` is fading from (see IRenderer::setImages)
    };
    Kind kind = Kind::White;
    int index = 0;
    bool operator==(const TextureRef&) const = default;
};

// How a texture is sampled: repeating, or clamped at its edges. Both filter with mip levels.
// The others are clamped and read only the full-size texture, as cel-shaded ramps are. SmoothNear filters
// only where the texture is drawn larger than it is, SmoothFar only where it is smaller.
enum class SamplerKind : std::uint8_t { Repeat, Clamped, Point, Smooth, SmoothNear, SmoothFar };

struct SamplerBinding {
    TextureRef texture;
    SamplerKind sampler = SamplerKind::Repeat;
    bool operator==(const SamplerBinding&) const = default;
};

// What a plan asks of the renderer about what it has uploaded.
class ResourceQuery {
public:
    virtual ~ResourceQuery() = default;
    // The uploaded scene's meshes, by scene mesh index.
    [[nodiscard]] virtual const std::vector<GpuMesh>& meshes() const = 0;
    // Whether the scene's image / environment cube / faded-from light map is uploaded (not broken or out of range).
    [[nodiscard]] virtual bool hasImage(int index) const = 0;
    [[nodiscard]] virtual bool hasEnvCube(int index) const = 0;
    [[nodiscard]] virtual bool hasFadeFrom(int index) const = 0;
    [[nodiscard]] virtual float lightMapFade() const = 0;
    // Whether skinned primitives of mesh buffer set `buffers` can be drawn: it has skin data, and
    // there are joint matrices on the GPU.
    [[nodiscard]] virtual bool skinReady(std::uint32_t buffers) const = 0;
};

// How a frame is seen.
struct FrameView {
    const Camera* camera = nullptr;
    float aspect = 1, fovY = 0, nearZ = 0;
    float height = 0;  // of the picture, in pixels
    Mat4 viewProjection;
    Vec3 sun{};

    static FrameView make(const Camera& camera, unsigned width, unsigned height);
    // The view keeps a pointer to its camera, so a temporary one would be gone before it is read.
    static FrameView make(Camera&& camera, unsigned width, unsigned height) = delete;
};

// What the sky shader is given: the camera's right and up (scaled to the field of view) and forward,
// forward's w being `up`: 1, or -1 for the rays mirrored in the water.
std::array<float, 12> skyCamera(const FrameView& f, float up);

// skyCamera's mirrored rays, also flipped left to right as a mirror image drawn with poolMirror is.
std::array<float, 12> mirroredSkyCamera(const FrameView& f);
// The same mirrored in any plane (see planeMirror).
std::array<float, 12> mirroredSkyCamera(const FrameView& f, const std::array<float, 4>& plane);

// A primitive to draw, with what its draw needs.
struct Draw {
    const GpuPrimitive* primitive;
    const scene::Instance* instance;
    const scene::Material* material;
    int layer;    // the material's draw layer
    float depth;  // blended: the game's sort depth (nearestDepth)
    float sun;    // how much of the sun reaches it
    const GpuPrimitive::Lighter* lighter = nullptr;  // drawn in place of all its triangles, null for all

    [[nodiscard]] unsigned firstIndex() const { return primitive->firstIndex + (lighter ? lighter->skip : 0); }
    [[nodiscard]] unsigned count() const { return lighter ? lighter->count : primitive->count; }
};

// The part of a pool's mirror image (see poolMirror) that the pool surfaces among `blended` read, as
// x0, x1, y0, y1 in the mirror's clip space (-1..1). It allows for the waves, the ripples' shift,
// murky water's blur and filtering, so nothing outside it is ever seen. The whole image when a
// surface can't be bounded.
std::array<float, 4> poolMirrorArea(const FrameView& f, std::span<const Draw> blended, unsigned width, unsigned height);
// The same for the sea surfaces among `blended` and the sea's mirror image, none when no sea is in view.
std::optional<std::array<float, 4>> seaMirrorArea(const FrameView& f, std::span<const Draw> blended, unsigned width, unsigned height);
// `viewProjection` with that area stretched over the whole clip space, to cull what lies outside it.
// Depth is unchanged, so blended surfaces sort as before.
Mat4 narrowedTo(const Mat4& viewProjection, const std::array<float, 4>& area);

// A mirror's glass in view: its plane in world space facing the camera (see planeMirror), and the
// part of its mirror image it shows, as x0, x1, y0, y1 in the mirror's clip space (see
// poolMirrorArea).
struct MirrorGlass {
    std::array<float, 4> plane;
    std::array<float, 4> area;
};
// None for a draw that isn't a flat glass (see GpuPrimitive::mirror), one seen from behind (the game
// draws only its front) and one off the screen.
std::optional<MirrorGlass> mirrorGlass(const FrameView& f, const Draw& d, const scene::Transform& place, unsigned width, unsigned height);

// One mirror image to draw: the glasses in one plane, their areas joined, and the target it is drawn
// into. Images whose areas overlap go into different targets.
struct MirrorImage {
    std::array<float, 4> plane;
    std::array<float, 4> area;
    int target;
};
// Gathers `glasses` into mirror images, using at most `targets` targets. `glassImage` gets each
// glass's index into the result, or -1 for a glass left without its reflection when the targets run
// out.
std::vector<MirrorImage> planMirrors(std::span<const MirrorGlass> glasses, int targets, std::vector<int>& glassImage);

// What one draw pushes and binds.
struct DrawUniforms {
    SkinnedUniforms vertex{};
    FragmentUniforms fragment{};
    std::array<SamplerBinding, 8> samplers{};
};

// Draws next to each other in a list that differ only in where they stand, drawn as one.
struct RepeatedDraw {
    std::size_t first = 0, count = 0;  // which draws of the list
    std::size_t place = 0;             // the first one's place among the frame's
};
using Place = std::array<float, 12>;  // an instance's transform, as the repeated scene shader reads it

struct FramePlan {
    // Makes the instance boxes that are missing or out of date (see RendererState::instanceBlocks_).
    static void refreshInstanceBlocks(RendererState& state, const ResourceQuery& resources);
    // About where a posed Sim's part is. A vertex may stand out of it.
    struct PartBox {
        Vec3 low{}, high{};
    };
    static std::optional<PartBox> posedPartBox(const RendererState& state, const ResourceQuery& resources, std::size_t index);
    // Makes this frame's boxes around posed Sims (see RendererState::skinBoxes_).
    static void refreshSkinBoxes(RendererState& state, const std::vector<GpuMesh>& meshes);
    // The mesh instance `i` is drawn with: its own, or its detailed one (see IRenderer::setDetailedTrees).
    static int meshShown(const RendererState& state, const std::vector<GpuMesh>& meshes, std::size_t i);
    // The shown instances' primitives in view, split by how they are drawn (opaque, layered, blended)
    // and in the game's order: by layer, and blended surfaces of a layer from the farthest to the nearest.
    static void collectDraws(const RendererState& state, const ResourceQuery& resources, const FrameView& f, std::vector<Draw>& opaque,
                             std::vector<Draw>& layers, std::vector<Draw>& blended);
    // Finds the draws of `list` to draw as one, such as a neighborhood's trees of one kind, and the places
    // of each.
    static void repeatedDraws(std::span<const Draw> list, std::span<const DrawUniforms> uniforms, std::vector<RepeatedDraw>& repeated,
                              std::vector<Place>& places);
    // Whether a shape-coloured surface (a fading object, or one Buy mode's hand refuses) first writes
    // its depth alone, so its colour lands only on the nearest of its surfaces. The game's standard
    // material adds that pass for a fading object unless the material is alpha-tested or adds its
    // colour, or its name holds "book", "teddybear" or "bed". A refused object always has it.
    static bool writesDepthFirst(const Draw& d);
    // Hair writes depth only where it is at least half opaque, so its thin ends don't hide what is behind
    // them.
    static float depthFirstCutoff(const Draw& d, const DrawUniforms& u);
    static bool addsForLook(const Draw& d);
    // Whether an opaque surface's depth can be drawn before it. Not water, the ground cut away under neighbors'
    // houses, deep snow open round the cursor, nor clothes whose alpha is how much skin shows, which would leave
    // other pixels.
    static bool depthFirst(const Draw& d, const DrawUniforms& u);
    // Turns a cel-shaded draw's uniforms into its outline's: pushed out by the outline's width and
    // in its colour.
    static void makeCelOutline(DrawUniforms& u, const scene::CelShade& cel, float nearZ);
    // Where the surfaces of layers up to `layer` end in `blended`, searching from `from`.
    static std::size_t endOfLayer(std::span<const Draw> blended, std::size_t from, int layer);
    // The least alpha a particle's pixel is drawn with: more for the kind that writes depth.
    static float particleAlphaReference(std::uint8_t draw);
    // One draw's uniforms and textures: its place, the lights it is lit by, and its material.
    static DrawUniforms uniformsFor(const RendererState& state, const ResourceQuery& resources, const FrameView& f, const Draw& d, int blend);
    // A pool's water surface's uniforms (see scene::Material::poolSurface).
    static PoolUniforms poolUniformsFor(const RendererState& state, const FrameView& f, const Draw& d);
    static scene::Transform glassPlace(const RendererState& state, const Draw& d);
    // A mirror's glass's uniforms (see scene::Material::mirror).
    static MirrorUniforms mirrorUniformsFor(const FrameView& f, const scene::Transform& place);
    // The water in a lot's ponds' uniforms (see scene::Material::pondWater).
    static PondUniforms pondUniformsFor(const RendererState& state, const FrameView& f, const Draw& d);
    // The first pool water surface in `blended`, nullptr for none.
    static const Draw* poolWater(const std::vector<Draw>& blended);
    // A beach lot's sea's uniforms (see scene::Material::skirtSea).
    static SeaUniforms seaUniformsFor(const RendererState& state, const FrameView& f, const Draw& d);
    // The first beach sea in `blended` that lights the pools' caustics, else the first beach sea.
    static const Draw* skirtSea(const std::vector<Draw>& blended);
    // What casts the pools' shadow for their caustics, as the game draws it: lot objects and Sims, and
    // the pool's own floor and walls, wherever they reach the sun's view `clip`.
    static void poolCasters(const RendererState& state, const ResourceQuery& resources, const Mat4& clip, std::vector<Draw>& out);
    // The played lot as the sun sees it, none with Sun Shadows at Classic or the sun's shadows off.
    static std::optional<SunView> lotSunView(const RendererState& state, const ResourceQuery& resources);
    // What blocks the sun in that view: everything in setSunCasters but glass and ground shadows.
    static void sunCasters(const RendererState& state, const ResourceQuery& resources, const Mat4& clip, std::vector<Draw>& out);
    // What can cast a shadow from the picked lamps, with its box in the world.
    struct LampCaster {
        Draw draw;
        Vec3 low{}, high{};
        bool building = false;  // walls that stop the lot's own light, floors, roofs, doors and windows
        bool window = false;    // a wall between a room and the outdoors with a window's hole in it
        bool door = false;      // a wall with a door's or arch's hole in it
        std::array<float, 3> outdoorSide{};  // the wall's, as scene::Instance::outdoorSide but in the world
        // Whether a lamp's light gets through its holes. Windows only let it out, as the lot's own light has
        // the rest. An arch lets it through both ways, and a closed door's leaf holds it back.
        [[nodiscard]] bool letsThrough(const Vec3& lamp) const {
            return door || (window && lamp[0] * outdoorSide[0] + lamp[1] * outdoorSide[1] < outdoorSide[2]);
        }
    };
    static void lampCasters(const RendererState& state, const ResourceQuery& resources, std::vector<LampCaster>& out);
    static SunCasterUniforms sunCasterUniforms(const RendererState& state, const ResourceQuery& resources, const Draw& d, bool holes = true);

    static std::vector<std::vector<Draw>> shadowCasters(const RendererState& state, const ResourceQuery& resources);
    // What a caster's primitive is drawn into its shadow picture with.
    static SkinnedUniforms shadowCasterUniforms(const RendererState& state, const Draw& d, std::size_t caster);
    // The shadows' camera and colour for the scene's fragment shader, for `casters` casters.
    static ShadowUniforms shadowUniforms(const RendererState& state, std::size_t casters);
    // The blur's weights, and which casters are indoors.
    static ShadowBlurUniforms shadowBlurUniforms(const RendererState& state);
    // The outdoor blur's 5 x 5 weights, x by (across + 2) * 5 + (up + 2), as the objects' pictures take them.
    static std::array<std::array<float, 4>, 25> outdoorBlurWeights();

private:
    // Whether the lighting drawn now is the neighborhood's night lighting.
    static bool atNight(const RendererState& state);
    // Whether a material shown only by day or only at night shows in the lighting drawn now.
    static bool shownNow(const RendererState& state, const scene::Material& m);
    static bool bumpsShown(const RendererState& state, const Draw& d);
    // Whether the sun's view shades a surface. A neighbor's house keeps the shadows in its light maps.
    static bool sunShades(const RendererState& state, const Draw& d);
    // Every primitive of setSunCasters that blocks light, given to `take` with its instance's number.
    template <typename Take>
    static void eachCaster(const RendererState& state, const ResourceQuery& resources, const Take& take);
    // The picked lamps that light a draw, a bit each: FragmentUniforms' skinLight w, wallMask z and w, then
    // skinLight y and z for a door, arch or window.
    static std::array<float, 5> shadowLampBits(const RendererState& state, const Draw& d, const FragmentUniforms& fu, const scene::ObjectLighting* lighting);
    static void setLights(const RendererState& state, DrawUniforms& u, const Draw& d, const scene::ObjectLighting& l, bool skirt, bool roof,
                          bool bumped);
    static void setMaterial(const RendererState& state, const ResourceQuery& resources, DrawUniforms& u, const FrameView& f, const Draw& d,
                            int blend, int normalMap, const scene::ObjectLighting* lighting);
    // A cel-shaded material's ramps and light (see scene::CelShade).
    static void setCelShade(const ResourceQuery& resources, DrawUniforms& u, const FrameView& f, const Draw& d, const scene::CelShade& cel);
    static void setSnow(const RendererState& s, const ResourceQuery& resources, DrawUniforms& u, const Draw& d);
};

} // namespace ts2::render
