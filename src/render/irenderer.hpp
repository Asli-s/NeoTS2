// What the game asks of a renderer. The SDL GPU renderer (Direct3D 12 or Vulkan) and the OpenGL 2
// renderer both implement it, so the game doesn't know which one draws.
#pragma once

#include "formats/tga.hpp"
#include "render/types.hpp"
#include "scene/censor.hpp"
#include "scene/scene.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace ts2::render {

// One floor tile or one tile's length of wall drawn in the game's highlighted look: its floor or
// wall material with the selection texture over it, without the light map. A floor shows twice
// its pattern where the texture's alpha is 1 and `grey` where it is 0. A wall shows its pattern
// times the alpha, plus `grey`.
struct TileHighlight {
    enum class Kind { Floor, Wall };
    Kind kind = Kind::Floor;
    int level = 0;              // a floor's storey, as Instance::level counts them
    std::size_t instance = 0;   // a wall's instance
    int image = -1;             // the selection texture, an image of the scene
    float grey = 0.25f;
    // Two rows taking a scene point (x, y, z, 1) to the tile's u and v, each 0 to 1 across the tile
    // (along the wall and up it, for a wall).
    std::array<float, 8> toTile{};
};

// What a renderer can't or won't do, so the game can leave out the settings that wouldn't work and
// the passes that wouldn't show. A renderer given a setting it lacks leaves it alone.
struct Capabilities {
    bool bumpMapping = true;               // normal maps (setBumpMapping)
    bool floorWallNormalMapping = true;    // normal maps on floors and walls (setFloorAndWallNormalMapping)
    bool waterReflection = true;           // the neighborhood water reflects the sky and ground
    bool terrainLayers = true;             // the neighborhood ground is painted in layers
    bool gpuSkinning = true;               // skinned meshes are posed by the GPU
    bool anisotropic = true;               // textures are filtered anisotropically
    bool threadedPrepare = true;           // prepare() can run on another thread and upload there
    bool offscreen = true;                 // drawToFile and drawInstancesToImage can draw off-screen
    bool projectedShadows = true;          // Sims' projected shadows (setShadows)
    int maxTextureSize = 8192;
    int mostSmoothEdgeSamples = 1;         // what setSmoothEdges can do on this card, 1 for nothing
    bool keptFrames = false;               // frames can be drawn first and shown later (drawKept)
    bool blockTextures = false;            // DXT textures are drawn as stored
    bool refill = true;                    // refillPrepared can put back what releaseUploaded freed
};

struct FilmCover {
    enum class Mode : std::uint8_t { Added, Blended, Tinted, Brightened };
    Mode mode = Mode::Blended;
    std::array<float, 4> color{1, 1, 1, 1};
    std::shared_ptr<const tga::Pixels> picture;
};

// What the game's filming cheats do to the view, all from 0 to 1. As it starts out it changes nothing.
struct FilmEffects {
    std::array<float, 4> bloom{0, 0, 0, 1};       // a blurred copy of the view tinted by the first three is added to the view times the last
    std::array<float, 3> vignette{0.5f, 0.5f, 0};  // where the view stays sharp (0, 0 the upper left), and how blurred it gets away from there
    float letterBox = 0;                          // the height of each black bar, as a share of the view's
    float grain = 0;
    float seconds = 0;
    std::vector<FilmCover> covers;
};

class IRenderer {
public:
    virtual ~IRenderer() = default;
    IRenderer() = default;
    IRenderer(const IRenderer&) = delete;
    IRenderer& operator=(const IRenderer&) = delete;

    // A renderer's own share of a scene uploaded but not drawn yet. It holds the scene's materials
    // and instances too (see prepare).
    class PreparedBase {
    public:
        virtual ~PreparedBase() = default;
        // Gives back up to `textures` of its textures, and the rest of it with the last ones. A GPU
        // may take a while to free what is given back, for hundreds at once.
        virtual void releaseSome(std::size_t textures) = 0;

        std::vector<scene::Material> materials;
        std::vector<scene::Instance> instances;
        std::optional<scene::ObjectLighting> objectLighting;
        std::vector<scene::ObjectLighting> lightSets;
    };

    // A scene uploaded but not drawn yet (see prepare). It is only handed back to the renderer that made it.
    class Prepared {
    public:
        Prepared() = default;
        explicit Prepared(std::unique_ptr<PreparedBase> impl) : impl_(std::move(impl)) {}
        Prepared(Prepared&&) noexcept = default;
        Prepared& operator=(Prepared&&) noexcept = default;
        void releaseSome(std::size_t textures) {
            if (impl_) {
                impl_->releaseSome(textures);
            }
        }
        [[nodiscard]] PreparedBase* get() const { return impl_.get(); }

    private:
        std::unique_ptr<PreparedBase> impl_;
    };

    [[nodiscard]] virtual Capabilities capabilities() const = 0;

    // Uploads a scene's images and meshes in place of what was uploaded before.
    void upload(const scene::Scene& scene) { upload(prepare(scene)); }
    // Uploads a scene's images and meshes without drawing them. A renderer whose
    // capabilities().threadedPrepare is set can do it on another thread, so a scene is uploaded as it is built.
    [[nodiscard]] virtual Prepared prepare(const scene::Scene& scene) const = 0;
    // Draws a prepared scene from now on, in place of what was uploaded before.
    virtual void upload(Prepared prepared) = 0;
    // The same, handing back the scene drawn so far, to be drawn again later without uploading it anew.
    [[nodiscard]] virtual Prepared swap(Prepared prepared) = 0;
    // Whether the GPU has done what the last upload gave it. A picture read back before then waits
    // for all of it (see drawInstancesToImage).
    [[nodiscard]] virtual bool uploaded() = 0;

    // Which uploaded instances to draw, one flag each. All of them when empty (as after upload).
    virtual void show(std::vector<std::uint8_t> visible) = 0;
    virtual bool posedInView(std::size_t instance, const Camera& camera, unsigned width, unsigned height) const = 0;

    // Adds or replaces sprite images by index (a slot past the end grows the list).
    virtual void setSprites(const std::vector<std::pair<int, const scene::Image*>>& images) = 0;
    // The color the frame starts from (RGB, 0 to 1).
    virtual void setClearColor(float r, float g, float b) = 0;
    // What to draw over the scene, in order, from the next frame on, and whether to draw the scene.
    // Takes the sprites and hands back the last ones in `sprites`, so the caller reuses their storage.
    virtual void showSprites(std::vector<Sprite>& sprites, bool scene = true) = 0;
    // The particles to draw from the next frame on, in order of their layers. Takes the lists and hands back the
    // last ones, so the caller reuses their storage.
    virtual void showParticles(std::vector<scene::ParticleVertex>& vertices, std::vector<ParticleBatch>& batches) = 0;
    // How many times larger than their pictures the sprites are drawn (the UI's size, 1 as the game
    // draws it). Above 1 their pictures are enlarged sharply.
    virtual void setSpriteScale(float scale) = 0;

    // Draws one frame. Returns false when the window can't be drawn to right now (minimized, or no
    // depth buffer).
    [[nodiscard]] virtual bool draw(const Camera& camera) = 0;
    // Whether the graphics device stopped taking work: many submits in a row failed. Nothing more is
    // drawn then, as each failed submit also leaks its command buffer.
    [[nodiscard]] virtual bool deviceLost() const { return false; }

    // Draws one frame off-screen and saves it as a PNG.
    [[nodiscard]] virtual bool drawToFile(const Camera& camera, unsigned width, unsigned height, const std::filesystem::path& path) = 0;
    // The same frame without the UI, as a picture (rows from the top). Nullopt when it can't be drawn.
    [[nodiscard]] virtual std::optional<scene::Image> drawViewToImage(const Camera& camera, unsigned width, unsigned height) = 0;
    // Draws only the shown instances off-screen over a clear (transparent) background, without the
    // sky, ground, water or sprites, and returns the picture (rows from the top). Everything is lit
    // by `lighting` (Sim portraits), or without it as the scene is (lot imposter pictures). With
    // `gameAlpha`, blended surfaces blend alpha by the colour's factors as the game's catalog pictures
    // do, so a see-through layer over an opaque one leaves the picture partly see-through, and soft
    // edges are not premultiplied. Nullopt when it can't be drawn.
    [[nodiscard]] virtual std::optional<scene::Image> drawInstancesToImage(const Camera& camera, unsigned width, unsigned height,
                                                                            std::optional<scene::ObjectLighting> lighting,
                                                                            bool gameAlpha = false) = 0;
    // A picture of a prepared scene: from where, how big, and which of its instances it shows. With
    // `pools`, the pool water it names lights the pools' floors and walls with its caustics whether or
    // not the picture shows it, and pool water shown is drawn over the mirror image of the sky and of
    // the instances `pools` names, as the game's imposter pictures show them.
    struct PreparedShot {
        Camera camera;
        unsigned width = 0, height = 0;
        std::vector<std::uint8_t> shown;
        std::vector<std::uint8_t> pools;
    };
    // Makes the smaller levels of up to `textures` of a prepared scene's textures that still need
    // them, on the drawing thread, so that a big scene's are spread over frames. True once none are
    // left (startPreparedImages makes any left first).
    [[nodiscard]] virtual bool makePreparedLevels(Prepared& scene, std::size_t textures) {
        (void)scene;
        (void)textures;
        return true;
    }
    // Lets go of what drawing prepared scenes' pictures keeps for the next ones, once none are drawn
    // for a while.
    virtual void releasePictureTargets() {}
    // Pictures of a prepared scene the GPU is drawing (see startPreparedImages).
    class PicturesBase {
    public:
        virtual ~PicturesBase() = default;
    };
    using Pictures = std::unique_ptr<PicturesBase>;
    // Starts drawing pictures of a scene prepared but not drawn, each as drawInstancesToImage draws
    // the drawn scene's lit as it is, without waiting for the GPU, and leaves the drawn scene as it
    // was. Null when the renderer can't draw a prepared scene. For High lot imposters.
    [[nodiscard]] virtual Pictures startPreparedImages(Prepared& scene, const std::vector<PreparedShot>& shots) {
        (void)scene;
        (void)shots;
        return {};
    }
    // The pictures once the GPU has drawn them, in the shots' order, empty for a shot it couldn't
    // draw. Nullopt until then.
    [[nodiscard]] virtual std::optional<std::vector<scene::Image>> takePreparedImages(PicturesBase& pictures) {
        (void)pictures;
        return std::vector<scene::Image>{};
    }

    // The name of the graphics API in use (e.g. "direct3d12").
    virtual std::string backend() const = 0;
    // The graphics card and its driver, as the driver names them (for the log).
    virtual std::string device() const = 0;
    // Draws `frames` frames off screen, each waited for, with timings on: their times go to the timing
    // report ("record frame" for building a frame, "gpu frame" for building and drawing it).
    virtual void benchmark(const Camera& camera, unsigned width, unsigned height, int frames) = 0;

    // The joint matrices a skinned instance is drawn with from the next frame on (see
    // scene::Mesh::skin). Skinned instances without them aren't drawn.
    virtual void setJoints(std::size_t instance, const std::vector<scene::Transform>& joints) = 0;
    // The weights a skinned instance's morphs are drawn with from the next frame on, one per morph of
    // its scene mesh (see scene::Mesh::morphs). Without them its morphs move nothing.
    virtual void setMorphWeights(std::size_t instance, const std::vector<float>& weights) = 0;
    // A face instance's eye values from the next frame on (see scene::mixEyes): direction x and y,
    // the left and right eye's stretch. Without them its eyes stay as modelled.
    virtual void setEyes(std::size_t instance, const std::array<float, 4>& eyes) = 0;
    // Moves an uploaded instance.
    virtual void setPlace(std::size_t instance, const scene::Transform& transform) = 0;
    // Draws an uploaded instance with these materials, one per primitive of its scene mesh (indexes
    // into the scene's materials, scene::kHiddenMaterial for primitives not drawn). Empty for its mesh's own.
    virtual void setMaterials(std::size_t instance, std::vector<int> materials) = 0;
    // Uploads the materials and images the drawn scene has gained since it was uploaded (both only
    // ever grow, in the scene's order).
    virtual void addMaterials(const scene::Scene& scene) = 0;
    virtual void changeMaterials(const scene::Scene& scene, const std::vector<int>& indexes) = 0;
    // The same for its meshes (after their materials).
    virtual void addMeshes(const scene::Scene& scene) = 0;
    // How many of the drawn scene's images are uploaded, the first ones in its order. Their pixels
    // are not read again.
    [[nodiscard]] virtual std::size_t imagesUploaded() const { return 0; }
    // Uploads the scene's meshes at these indexes again, in place of the uploaded ones. Buffers no
    // mesh draws from any more are freed.
    virtual void replaceMeshes(const scene::Scene& scene, const std::vector<std::size_t>& indexes) = 0;
    // Uploads only these runs (first vertex, count) of each of a mesh's primitives again. The mesh
    // must keep its primitives and their vertex counts. By default the whole mesh goes again.
    virtual void updateMeshVertices(const scene::Scene& scene, std::size_t mesh, const std::vector<std::pair<std::uint32_t, std::uint32_t>>& runs) {
        (void)runs;
        replaceMeshes(scene, {mesh});
    }

    // A scene's images and meshes uploaded ahead, to be added to the drawn scene (see prepareAddition).
    class AdditionBase {
    public:
        virtual ~AdditionBase() = default;
    };
    using Addition = std::unique_ptr<AdditionBase>;
    // Uploads the images, cubes and meshes `add` brings, leaving out the images that `shared` names
    // one of the drawn scene's for (an index of 0 or more). A renderer whose
    // capabilities().threadedPrepare is set can do it on another thread. Null when it can't upload
    // ahead. A `removable` addition's meshes are never shared with later ones, so releaseUploaded
    // can free them.
    [[nodiscard]] virtual Addition prepareAddition(const scene::Scene& add, const std::vector<int>& shared, bool removable) const {
        (void)add;
        (void)shared;
        (void)removable;
        return {};
    }
    // Frees images uploaded ahead that the drawn scene has come to share since, so the addition holds
    // only the others. `positions` count the images it uploaded, in order, from 0.
    virtual void leaveOutPrepared(Addition& addition, const std::vector<std::size_t>& positions) const {
        (void)addition;
        (void)positions;
    }
    // After the prepared scene's images (but the shared ones), materials and meshes were added to the
    // end of the drawn scene's, draws them from now on as addMaterials and addMeshes would. An
    // addition that doesn't match what the scene gained is dropped and the scene's new parts uploaded now.
    virtual void addPrepared(const scene::Scene& scene, Addition addition) {
        (void)addition;
        addMaterials(scene);
        addMeshes(scene);
    }
    // Frees the GPU copies of these meshes, images and cubes, which nothing shown may draw. Their
    // places stay empty for refillPrepared. False when the renderer can't free them.
    virtual bool releaseUploaded(const std::vector<std::size_t>& meshes, const std::vector<int>& images, const std::vector<int>& cubes) {
        (void)meshes;
        (void)images;
        (void)cubes;
        return false;
    }
    // Puts a re-prepared removable addition in the places releaseUploaded emptied: meshes from
    // `firstMesh`, naming materials from `firstMaterial`, images at `images` in order and cubes from
    // `firstCube`. False, changing nothing, when the addition doesn't fit them.
    virtual bool refillPrepared(Addition addition, std::size_t firstMesh, std::size_t firstMaterial, const std::vector<int>& images,
                                std::size_t firstCube) {
        (void)addition;
        (void)firstMesh;
        (void)firstMaterial;
        (void)images;
        (void)firstCube;
        return false;
    }
    // Replaces an uploaded instance with the scene's, or adds it as the next one. Its materials are
    // its mesh's own again. Light sets the scene has gained are taken too.
    virtual void setInstance(const scene::Scene& scene, std::size_t index) = 0;
    // Lights an uploaded instance with the light sets and sun the scene's has now.
    virtual void setLights(const scene::Scene& scene, std::size_t index) = 0;
    // Replaces the uploaded light sets and every instance's set numbers with the scene's, after the
    // scene dropped sets it no longer uses.
    virtual void replaceLightSets(const scene::Scene& scene) = 0;
    // Uploads the scene's images at these indexes again, in place of the uploaded ones, without
    // smaller levels (as light maps are drawn) unless `levels`. With `fade`, light maps are drawn
    // fading from the ones they replace (see setLightMapFade).
    virtual void setImages(const scene::Scene& scene, const std::vector<int>& indexes, bool fade = false, bool levels = false) = 0;
    // Puts new pixels in the scene's image at `index` from the next frame on, as a movie's frames
    // are shown: one level, no smaller ones. The first call makes the image a texture of its own,
    // later calls of the same size write into it and send only the pixels.
    virtual void setImagePixels(int index, const scene::Image& image) = 0;
    // How far light maps have faded to the ones setImages put in (0 .. 1, at 1 the old ones are let go).
    virtual void setLightMapFade(float fade) = 0;
    // The light maps a running fade starts from, by image index, in place of the ones setImages kept.
    virtual void setLightMapFadeFrom(const std::map<int, scene::Image>& images) = 0;
    // Draws a lot's sky with these six faces from the next frame on (see scene::Scene::skybox). None
    // when they are not six faces of one size.
    virtual void setSkybox(const std::vector<scene::Image>& faces) = 0;
    // Uploads a new light map for the neighborhood's painted terrain and roads in place of the one
    // uploaded with it. Nothing happens without an uploaded terrain or with a broken image.
    virtual void setTerrainLightMap(const scene::Image& lightMap) = 0;
    // Uploads the neighborhood terrain's heights, normals, paint maps, light map and road quads again
    // after they changed, keeping its textures, paint layers and water. Nothing happens without an
    // uploaded terrain or when the paint layers changed in number.
    virtual void setTerrainGround(const scene::PaintedTerrain&) {}
    // Sets how bright the neighborhood's pool-style sea is now (see scene::PaintedTerrain::seaLight).
    // Renderers that don't draw that sea leave it.
    virtual void setSeaLight(float) {}
    // Uploads a new sky cube for the neighborhood's water and its reflection, in place of the one
    // uploaded with it. Nothing happens without an uploaded sky or when the faces are not six squares
    // of one size.
    virtual void setNeighborhoodSky(const std::vector<scene::Image>& faces) = 0;
    // Uploads the scene's lot imposters again, in place of the uploaded ones:
    // lot view's surroundings at another View Distance.
    virtual void setSurroundings(const scene::Scene& scene) = 0;
    // Imposter textures uploaded ahead (see prepareImposterTextures).
    class ImposterTexturesBase {
    public:
        virtual ~ImposterTexturesBase() = default;
    };
    using ImposterTextures = std::unique_ptr<ImposterTexturesBase>;
    // Uploads imposter textures ahead of addImposters. A renderer whose capabilities().threadedPrepare
    // is set can do it on another thread. Null when it can't upload ahead.
    [[nodiscard]] virtual ImposterTextures prepareImposterTextures(const scene::SharedImages& images) const {
        (void)images;
        return {};
    }
    // Uploads the imposter textures the scene's terrain has gained since and draws its imposters
    // anew, keeping the textures uploaded before that its imposters still use. For imposters
    // replaced a lot at a time (see scene::replaceImposter). Textures uploaded ahead are taken for
    // the gained ones when they are as many.
    virtual void addImposters(const scene::Scene& scene, ImposterTextures ahead = {}) {
        (void)ahead;
        setSurroundings(scene);
    }
    // The light lot imposters' walls, roofs and slices are drawn with from the next frame on: the
    // lighting state's environment colour in lot view, white in the neighborhood.
    virtual void setImposterLight(const std::array<float, 3>& light) = 0;
    // Whether the lots' imposters are drawn, from the next frame on (lot view's Neighbors option). On
    // by default.
    virtual void setImpostersShown(bool shown) = 0;
    // The shape colour alpha a lot's imposter is drawn with from the next frame on (by lot id), as
    // lot view's Fade Distance fades it: its walls and roofs drawn blended without writing depth, and
    // its slices' alpha scaled.
    // 1, the default, draws it as it is.
    virtual void setImposterAlpha(std::uint32_t lot, float alpha) = 0;
    // The lots (by id) whose imposters are left out from the next frame on, such as neighbors drawn
    // as real houses. Their imposters stay uploaded, to show again at once.
    virtual void setImpostersLeftOut(std::set<std::uint32_t> lots) = 0;
    // How objects are lit from the next frame on (see scene::Scene::objectLighting).
    virtual void setObjectLighting(std::optional<scene::ObjectLighting> lighting) = 0;

    // The time animated surfaces are drawn at, in seconds: real time for the neighborhood water, and in a
    // lot real time that stops while the lot is paused for its pools' water, as the game's runs at every speed.
    virtual void setTime(float seconds) = 0;
    // The lot's clock in seconds, which stops while the lot is paused: what animated textures
    // (candle flames) play on. Real time in the neighborhood.
    virtual void setLotTime(double seconds) = 0;

    // Which shadows draw from the next frame on (the game's Shadows option). All by default.
    virtual void setShadowOptions(const scene::objectshadow::Options& options) = 0;
    // Whether mirrors and water show reflections (the game's reflectionWithExtraViewer). On by default.
    virtual void setReflections(bool on) = 0;
    // The same for the neighborhood water and a beach sea alone (nhoodWaterReflection). On by default.
    virtual void setWaterReflections(bool on) = 0;
    // How many samples each pixel of the main view takes to smooth the edges of what is drawn: 1, 2, 4 or
    // 8. The next frame draws with it.
    virtual void setSmoothEdges(int samples) { (void)samples; }
    // The lots of neighbors drawn as real houses (x0, x1, y0, y1 in the world), which bring their own ground
    // in place of the ground around the lot. The first kMaxNeighborGrounds count.
    virtual void setNeighborGrounds(const std::vector<std::array<float, 4>>& lots) { (void)lots; }
    // Darkens corners and contacts in the main view, not in the original game. `strength` is the power
    // how open a pixel is gets raised to, with 0 for none.
    virtual void setAmbientOcclusion(float strength) { (void)strength; }
    // Whether ambient occlusion is worked out at half the view's size, which costs less and is a little
    // softer, or at its full size. Half by default.
    virtual void setAmbientOcclusionHalfSize(bool half) { (void)half; }
    // The filming cheats' effects on the view, none by default. The UI is drawn over them.
    virtual void setFilmEffects(const std::optional<FilmEffects>& effects) { (void)effects; }
    // Keeps a picture of the view as `camera` sees it now, without the UI, for a cutscene to fade from.
    // It replaces the one kept before, which shows in it as it did in the view. False when there is none.
    [[nodiscard]] virtual bool holdView(const Camera& camera) { (void)camera; return false; }
    // How strongly the held view shows over the view and under the UI, from 0 to 1.
    virtual void setHeldView(float strength) { (void)strength; }
    virtual void dropHeldView() {}
    // Draws the scene as `camera` sees it, without the UI, into the picture the sprites of texture
    // kInsetTexture show. It keeps its textures until dropInset. False when it can't be drawn.
    [[nodiscard]] virtual bool drawInset(const Camera& camera, unsigned width, unsigned height) {
        (void)camera;
        (void)width;
        (void)height;
        return false;
    }
    virtual void dropInset() {}
    // Not in the original game: how many tiles one picture of the neighborhood ground's paints covers,
    // fewer for sharper ground, or 0 for the ground's own (13). The ground on and around a lot gets
    // finer by as much and the thin snow on it by that twice over, and all of it hides how its pictures
    // repeat. The next frame draws with it.
    virtual void setTerrainTiles(float tiles) { (void)tiles; }
    // Not in the original game: whether the neighborhood's trees are drawn with their detailed mesh
    // (see scene::Instance::detailMesh). The next frame draws with it.
    virtual void setDetailedTrees(bool on) { (void)on; }
    // Whether a lot's sea shows them too (enableOceanReflection in Graphics Rules).
    virtual void setSeaReflections(bool on) = 0;
    // Whether materials show specular highlights (the game's specHighlights, off at its Low
    // Lighting Quality). On by default.
    virtual void setSpecularHighlights(bool on) = 0;
    // Whether a frame waits for the screen's refresh. Without waiting, frames go out as fast as they
    // are drawn. On by default.
    virtual void setWaitForScreen(bool on) = 0;
    // The refresh rate of the screen the window is on, in Hz. 0 when it isn't known.
    [[nodiscard]] virtual double screenRefreshRate() const { return 0; }
    // Whether each frame drawn is kept, so that showAgain can show it for another refresh.
    virtual void setKeepFrames(bool on) { (void)on; }
    // Shows the frame drawn last again, waiting for the screen as a frame does. False when there is
    // no kept frame of the window's size, or the window can't be drawn to (minimized).
    [[nodiscard]] virtual bool showAgain() { return false; }
    // Draws a frame into the kept picture only, for showAgain to show, so the GPU can work on it until
    // the refresh. False when frames aren't kept or it couldn't be drawn.
    [[nodiscard]] virtual bool drawKept(const Camera& camera) {
        (void)camera;
        return false;
    }
    virtual void setBumpMapping(bool on) = 0;
    // Sims, floors and walls (the game's bumpMapping, on at its High Material Detail). Objects keep their
    // normal maps without it, as in the original. On by default.
    virtual void setMaterialDetailBumps(bool on) = 0;
    // The game's floorAndWallNormalMapping, on at its High Lighting Quality. It also needs the two above.
    // On by default.
    virtual void setFloorAndWallNormalMapping(bool on) = 0;
    // Not in the original game: Sims' skin lit softly, its light reaching a little past where the
    // surface turns from the light, warmed as light through skin is. Off by default.
    virtual void setSoftSkinLight(bool on) = 0;
    // Not in the original game: tiny glints in the snow that catch the sun or the moon from some
    // directions only, so they twinkle as the camera moves, and an icy sheen on deep snow. Off by default, and not under OpenGL 2.
    virtual void setSnowShimmer(bool on) = 0;
    // The ground under the cursor. A lot's deep snow within a tile of it gets more see-through towards it.
    // Instances with SnowCover::ByCursor::SeeThrough draw that part, and those with Solid the rest. None by default.
    virtual void setSnowCursor(std::optional<std::array<float, 3>> ground) = 0;
    // Sun Shadows at Realistic: which instances block the sun, whatever the view hides (see
    // Shadows::sunLight). None by default.
    virtual void setSunCasters(std::vector<std::uint8_t> casters) = 0;
    // Not in the original game: the picture the lot skirt takes the neighbors' houses' shadow from.
    // `image`'s alpha is how much sun gets through, and `rows` map a scene point to its coordinates.
    // -1 for none, the default.
    virtual void setStreetShadow(int image, const std::array<std::array<float, 4>, 2>& rows) = 0;
    // The Sims' projected shadows drawn from the next frame on (the game's, with its Shadows option
    // at High). None by default.
    virtual void setShadows(Shadows shadows) = 0;
    // Brightens a lot object (by its game object id, 0 for none) by adding `ambient` to its ambient light.
    virtual void setHighlight(std::uint32_t object, float ambient) = 0;
    // Covers these boxes of the scene with coarse blocks of its own colours from the next frame on, as
    // naked Sims are. Things in front of a box stay clear.
    virtual void setCensorBoxes(std::vector<scene::CensorBox> boxes) = 0;
    // Draws a floor tile or a wall tile highlighted from the next frame on, none to stop.
    virtual void setTileHighlight(std::optional<TileHighlight> highlight) = 0;
    // Draws an uploaded instance with this shape colour from the next frame on, none to stop (see
    // scene::Instance::shapeColor).
    virtual void setShapeColor(std::size_t instance, std::optional<std::array<float, 4>> color) = 0;
    // See scene::Instance::shapeAdds.
    virtual void setShapeAdds(std::size_t instance, bool on) = 0;
    // Draws an uploaded instance in Buy mode's refused look from the next frame on, or stops (see
    // scene::Instance::refusedLook).
    virtual void setRefusedLook(std::size_t instance, bool on) = 0;
    // See scene::Instance::whiteAmbient and shapeSolid.
    virtual void setShapeLight(std::size_t instance, bool whiteAmbient, bool solid) = 0;
    // Leaves an uploaded instance out of reflections from the next frame on, or shows it there again
    // (see scene::Instance::noReflection).
    virtual void setNoReflection(std::size_t instance, bool on) = 0;
    // Gives an uploaded lot object this shadow from the next frame on.
    virtual void setObjectShadow(std::size_t instance, scene::objectshadow::Kind shadow) = 0;
};

} // namespace ts2::render
