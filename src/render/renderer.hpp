#pragma once

#include "render/censor_cells.hpp"
#include "render/frame_plan.hpp"
#include "render/irenderer.hpp"
#include "render/math.hpp"
#include "render/mesh_pack.hpp"
#include "render/shared_state.hpp"
#include "scene/scene.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

struct SDL_Window;
struct SDL_GPUDevice;
struct SDL_GPUBuffer;
struct SDL_GPUTransferBuffer;
struct SDL_GPUTexture;
struct SDL_GPUSampler;
struct SDL_GPUGraphicsPipeline;
struct SDL_GPUCommandBuffer;
struct SDL_GPURenderPass;
struct SDL_GPUFence;

namespace ts2::render {

// An upload buffer for data sent every frame, see mapStream.
struct StreamUpload {
    SDL_GPUTransferBuffer* buffer = nullptr;
    std::uint32_t capacity = 0;  // bytes
};

// A neighbor's pool (a real house's) and its shadow map.
struct NeighborPool {
    SDL_GPUTexture* map = nullptr;
    std::array<float, 4> area{};  // x0, y0, x1, y1 in the world
    PoolLight light{};
    // What the map was drawn for.
    Vec3 toSun{};
    std::uint64_t scene = 0;  // see geometryScene_
    std::size_t instances = 0;
};

// Draws a Scene with the GPU through SDL (Direct3D 12 or Vulkan): opaque surfaces first, then
// alpha-tested ones, then blended ones. Shaders are loaded from files in `shaderFolder`.
class SdlGpuRenderer final : public RendererState, private ResourceQuery {
public:
    SdlGpuRenderer(SDL_Window* window, const std::filesystem::path& shaderFolder);
    ~SdlGpuRenderer() override;

    using IRenderer::upload;
    [[nodiscard]] Capabilities capabilities() const override;
    void setSmoothEdges(int samples) override;
    void setAmbientOcclusion(float strength) override;
    void setAmbientOcclusionHalfSize(bool half) override;
    void setFilmEffects(const std::optional<FilmEffects>& effects) override;
    [[nodiscard]] bool holdView(const Camera& camera) override;
    void setHeldView(float strength) override { heldStrength_ = strength; }
    void dropHeldView() override;
    [[nodiscard]] bool drawInset(const Camera& camera, unsigned width, unsigned height) override;
    void dropInset() override;
    [[nodiscard]] Prepared prepare(const scene::Scene& scene) const override;
    void upload(Prepared prepared) override;
    [[nodiscard]] Prepared swap(Prepared prepared) override;
    [[nodiscard]] bool uploaded() override;
    void setSprites(const std::vector<std::pair<int, const scene::Image*>>& images) override;
    [[nodiscard]] bool draw(const Camera& camera) override;
    [[nodiscard]] bool deviceLost() const override { return deviceLost_; }
    [[nodiscard]] bool drawToFile(const Camera& camera, unsigned width, unsigned height, const std::filesystem::path& path) override;
    [[nodiscard]] std::optional<scene::Image> drawViewToImage(const Camera& camera, unsigned width, unsigned height) override;
    [[nodiscard]] std::optional<scene::Image> drawInstancesToImage(const Camera& camera, unsigned width, unsigned height,
                                                                   std::optional<scene::ObjectLighting> lighting, bool gameAlpha = false) override;
    [[nodiscard]] bool makePreparedLevels(Prepared& scene, std::size_t textures) override;
    void releasePictureTargets() override;
    [[nodiscard]] Pictures startPreparedImages(Prepared& scene, const std::vector<PreparedShot>& shots) override;
    [[nodiscard]] std::optional<std::vector<scene::Image>> takePreparedImages(PicturesBase& pictures) override;
    std::string backend() const override;
    std::string device() const override;
    void benchmark(const Camera& camera, unsigned width, unsigned height, int frames) override;
    void addMaterials(const scene::Scene& scene) override;
    void addMeshes(const scene::Scene& scene) override;
    std::size_t imagesUploaded() const override;
    void replaceMeshes(const scene::Scene& scene, const std::vector<std::size_t>& indexes) override;
    void updateMeshVertices(const scene::Scene& scene, std::size_t mesh, const std::vector<std::pair<std::uint32_t, std::uint32_t>>& runs) override;
    [[nodiscard]] Addition prepareAddition(const scene::Scene& add, const std::vector<int>& shared, bool removable) const override;
    void leaveOutPrepared(Addition& addition, const std::vector<std::size_t>& positions) const override;
    void addPrepared(const scene::Scene& scene, Addition addition) override;
    bool releaseUploaded(const std::vector<std::size_t>& meshes, const std::vector<int>& images, const std::vector<int>& cubes) override;
    bool refillPrepared(Addition addition, std::size_t firstMesh, std::size_t firstMaterial, const std::vector<int>& images,
                        std::size_t firstCube) override;
    void setImages(const scene::Scene& scene, const std::vector<int>& indexes, bool fade = false, bool levels = false) override;
    void setImagePixels(int index, const scene::Image& image) override;
    void setLightMapFade(float fade) override;
    void setLightMapFadeFrom(const std::map<int, scene::Image>& images) override;
    void setSkybox(const std::vector<scene::Image>& faces) override;
    void setTerrainLightMap(const scene::Image& lightMap) override;
    void setTerrainGround(const scene::PaintedTerrain& t) override;
    void setSeaLight(float light) override;
    void setNeighborhoodSky(const std::vector<scene::Image>& faces) override;
    void setSurroundings(const scene::Scene& scene) override;
    [[nodiscard]] ImposterTextures prepareImposterTextures(const scene::SharedImages& images) const override;
    void addImposters(const scene::Scene& scene, ImposterTextures ahead = {}) override;

private:
    // What the frame plan asks about the uploaded scene (see ResourceQuery).
    const std::vector<GpuMesh>& meshes() const override { return gpu_->meshes; }
    bool hasImage(int index) const override;
    bool hasEnvCube(int index) const override;
    bool hasFadeFrom(int index) const override;
    float lightMapFade() const override { return gpu_->lightMapFade; }
    bool skinReady(std::uint32_t buffers) const override;
    // The texture and sampler a plan's reference stands for.
    SDL_GPUTexture* textureFor(const TextureRef& ref) const;
    SDL_GPUSampler* samplerFor(SamplerKind kind) const {
        switch (kind) {
        case SamplerKind::Clamped: return clampedSampler_;
        case SamplerKind::Point: return shadowPoint_;
        case SamplerKind::Smooth: return shadowSampler_;
        case SamplerKind::SmoothNear: return smoothNear_;
        case SamplerKind::SmoothFar: return smoothFar_;
        case SamplerKind::Repeat: break;
        }
        return sampler_;
    }

    // One vertex, one index and one skin buffer: the uploaded scene's meshes, then each batch of
    // meshes added later (see addMeshes).
    struct MeshBuffers {
        SDL_GPUBuffer* vertices = nullptr;
        SDL_GPUBuffer* extras = nullptr;  // the vertices' extra parts (see gpuStreams)
        SDL_GPUBuffer* indices = nullptr;
        SDL_GPUBuffer* skin = nullptr;
        SDL_GPUBuffer* morphs = nullptr;  // the morphing vertices' deltas (see MeshData::morphs), none without
        // Bytes the vertex and index buffers hold, 0 for a set replaceMeshes didn't make.
        std::uint32_t vertexCapacity = 0, extraCapacity = 0, indexCapacity = 0;
        // All of the set's buffers, to free them.
        std::array<SDL_GPUBuffer**, 5> all() { return {&vertices, &extras, &indices, &skin, &morphs}; }
    };
    // Binds a primitive's vertices, extra parts and, when skinned, its skin data from `buffers`.
    static void bindVertices(SDL_GPURenderPass* pass, const MeshBuffers& buffers, const GpuPrimitive& p, bool skinned);
    // Binds what a skinned draw from `buffers` reads besides its vertices: the joint matrices and
    // morph weights, and the set's morph deltas (a stand-in when it has none).
    void bindSkinStorage(SDL_GPURenderPass* pass, const MeshBuffers& buffers);

    void release();
    void create(const std::filesystem::path& shaderFolder);
    // The steps create makes the shaders, pipelines and samplers in (renderer_pipelines.cpp).
    // What the main view is drawn with. A pipeline only works on targets of its own sample count, so
    // smoothing edges needs a second set of them.
    struct PassPipelines {
        // By two-sided, then opaque, blended, added, summed, blended writing depth, opaque over a depth
        // drawn already, brightened, depth only, wireframe, blended over the surface under it, or
        // wireframe behind its faces.
        // Opaque and alpha-tested surfaces write depth, blended ones don't, except a Sim's blended hair
        // and the Build mode previews. Opaque over depth is only made with depth clamped and without
        // the game's alpha blending.
        SDL_GPUGraphicsPipeline* scene[2][14] = {};
        SDL_GPUGraphicsPipeline* skinnedScene[2][14] = {};  // the same for skinned primitives
        // Opaque surfaces drawn at several places at once (see RepeatedDraw), by two-sided, then over a
        // depth drawn already. Not made with the game's alpha blending.
        SDL_GPUGraphicsPipeline* repeatedScene[2][2] = {};
        // Opaque surfaces' depth alone, drawn first to save the light of what they cover. By whether they
        // can have holes, then plain, skinned or repeated, then two-sided. Only made for smooth edges.
        SDL_GPUGraphicsPipeline* depthFirst[2][3][2] = {};
        std::array<SDL_GPUGraphicsPipeline*, 8> particles{};  // by effects::ParticleBlock::Draw
        SDL_GPUGraphicsPipeline* censor = nullptr;  // the blocks over a naked Sim
        SDL_GPUGraphicsPipeline* sprite = nullptr;
        SDL_GPUGraphicsPipeline* terrain = nullptr;
        SDL_GPUGraphicsPipeline* road = nullptr;
        SDL_GPUGraphicsPipeline* sky = nullptr;
        SDL_GPUGraphicsPipeline* water = nullptr;  // the neighborhood's
        SDL_GPUGraphicsPipeline* pond = nullptr;   // the water in the lot's ponds
        SDL_GPUGraphicsPipeline* pool = nullptr;   // the pools' water surface
        SDL_GPUGraphicsPipeline* mirror = nullptr; // a mirror's glass showing its mirror image
        SDL_GPUGraphicsPipeline* sea = nullptr;    // a beach lot's sea
        // Its lots' imposters (see scene::PaintedTerrain::ImposterPart): the terrain's light map, the
        // terrain's texture, walls and slices, and roofs. A fading imposter's walls and roofs (see
        // setImposterAlpha) are blended by their alpha, without writing depth.
        SDL_GPUGraphicsPipeline* imposterLight = nullptr;
        SDL_GPUGraphicsPipeline* imposterTerrain = nullptr;
        SDL_GPUGraphicsPipeline* imposterWall = nullptr;
        SDL_GPUGraphicsPipeline* imposterRoof = nullptr;
        SDL_GPUGraphicsPipeline* imposterFadedWall = nullptr;
        SDL_GPUGraphicsPipeline* imposterFadedRoof = nullptr;
        SDL_GPUGraphicsPipeline* imposterSnow = nullptr;  // snow on slices, only where they were drawn
    };
    // Fills `out` for targets of `samples` samples. Throws when one can't be made.
    void makePassPipelines(PassPipelines& out, int samples);
    void releasePassPipelines(PassPipelines& pipelines);
    // The most samples setSmoothEdges can use on this card, 1 for none.
    int askMostSmoothEdgeSamples() const;
    // With `gameAlpha`, blending takes the colour's factors for alpha too, as Direct3D 9 blends
    // without a separate alpha blend, and no depth-clipped pipelines are made.
    void makeScenePipelines(const std::filesystem::path& shaders, PassPipelines& out, int samples, bool gameAlpha = false);
    void makeSpritePipeline(const std::filesystem::path& shaders, PassPipelines& out, int samples);
    void makeParticlePipelines(const std::filesystem::path& shaders, PassPipelines& out, int samples);
    void makeSamplers();
    void makeTerrainPipeline(const std::filesystem::path& shaders, PassPipelines& out, int samples);
    void makeRoadPipeline(const std::filesystem::path& shaders, PassPipelines& out, int samples);
    void makeImposterPipelines(const std::filesystem::path& shaders, PassPipelines& out, int samples, bool cutsFar = false);
    void makeSkyPipeline(const std::filesystem::path& shaders, PassPipelines& out, int samples);
    void makeWaterPipeline(const std::filesystem::path& shaders, PassPipelines& out, int samples);
    void makePoolPipeline(const std::filesystem::path& shaders, PassPipelines& out, int samples, bool gameAlpha = false);
    void makeSeaPipeline(const std::filesystem::path& shaders, PassPipelines& out, int samples);
    void makePondPipeline(const std::filesystem::path& shaders, PassPipelines& out, int samples, bool gameAlpha = false);
    void makeMirrorPipeline(const std::filesystem::path& shaders, PassPipelines& out, int samples);
    void makeCausticsPipelines(const std::filesystem::path& shaders);
    void makeShadowPipelines(const std::filesystem::path& shaders);
    void destroy();
    void releaseSprites();
    // The sprites' corners, then the held view's.
    void uploadSpriteVertices(SDL_GPUCommandBuffer* cmd, unsigned width, unsigned height);
    [[nodiscard]] bool spritesReady() const { return (!sprites_.empty() || holdsView()) && spriteVertices_ != nullptr; }
    void uploadJoints(SDL_GPUCommandBuffer* cmd);
    // Records one frame. False when it couldn't (no depth buffer), with nothing recorded.
    [[nodiscard]] bool render(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* target, unsigned width, unsigned height, const Camera& camera);
    // The steps render records a frame in, and what they share (renderer_draw.cpp).
    struct Frame;
    // The steps of render (see each in renderer_draw.cpp).
    ShadowUniforms frameShadows(Frame& f);
    void drawPictureCaustics(const Frame& f, ShadowUniforms& shadows);
    void drawWaterMirrors(const Frame& f, const Draw* pool, const Draw* sea, const std::vector<Draw>& blended);
    bool drawOcclusionPasses(const Frame& f, const std::vector<Draw>& opaque, const std::vector<DrawUniforms>& opaqueUniforms,
                             const std::vector<RepeatedDraw>& repeated, ShadowUniforms& shadows, bool smooth);
    // Makes the opaque draws' uniforms, and finds and uploads those drawn at several places at once.
    void prepareOpaque(const Frame& f, const std::vector<Draw>& opaque, std::vector<DrawUniforms>& uniforms, std::vector<RepeatedDraw>& repeated);
    // False when there are none, or they can't be uploaded.
    [[nodiscard]] bool uploadPlaces(SDL_GPUCommandBuffer* cmd, const std::vector<Place>& places);
    // Binds the places of a repeated draw, for the pipelines that read them.
    void bindPlaces(SDL_GPURenderPass* pass, const RepeatedDraw& repeated);
    // A frame's draw lists, and what prepareOpaque made of the opaque one.
    struct FrameLists {
        const std::vector<Draw>& opaque;
        const std::vector<Draw>& layers;
        const std::vector<Draw>& blended;
        const std::vector<DrawUniforms>& opaqueUniforms;
        const std::vector<RepeatedDraw>& repeated;
    };
    // Whether the main view uses the smooth-edge targets, occlusion, and occlusion's depth to start from.
    struct MainPass {
        bool smooth = false, occluded = false, overDepth = false;
        bool depthFirst = false;
        bool film = false;  // drawn into film_.scene for the filming cheats, the UI left for after them
        bool censored = false;  // drawn into censorScene_, for drawCensored to finish
    };
    void drawMainPass(Frame& f, SDL_GPUTexture* target, SDL_GPUTexture* depthTexture, const Camera& camera, const FrameLists& lists,
                      ShadowUniforms& shadows, const MainPass& how);
    // The blocks over naked Sims (renderer_censor.cpp). collectCensor gets this view's ready outside a
    // render pass, true when there are any, and drawCensorCells draws them in one, reading `seen`.
    [[nodiscard]] bool collectCensor(const Frame& f, const CensorArea& within);
    void drawCensorCells(const Frame& f, SDL_GPUGraphicsPipeline* pipeline, SDL_GPUTexture* seen);
    // Finishes a main view drawn into censorScene_: the view in `target`, the blocks and the UI over it.
    void drawCensored(Frame& f, SDL_GPUTexture* target, SDL_GPUTexture* depthTexture, const MainPass& how);
    // The same for `area` of a mirror image just drawn.
    struct MirrorTarget;
    void censorMirror(Frame& mirror, const MirrorTarget& target, const CensorArea& area);
    [[nodiscard]] bool reflectionReady(unsigned width, unsigned height);
    void drawReflection(const Frame& f);
    void drawSky(const Frame& f, SDL_GPURenderPass* on, SDL_GPUTexture* cube, const std::array<float, 12>& camera);
    void drawTerrain(const Frame& f, SDL_GPURenderPass* on, const Mat4& viewProjection, bool reflected);
    // `ready` is each draw's uniforms when they were made already, or empty.
    // `overDepth` draws opaque surfaces whose depth is in the target already, without writing it.
    // `repeated` are the opaque draws to draw as one.
    void drawList(const Frame& f, std::span<const Draw> list, int blend, std::span<const DrawUniforms> ready = {}, bool overDepth = false,
                  std::span<const RepeatedDraw> repeated = {});
    // The blended surfaces and the particles together, by layer.
    void drawBlended(const Frame& f, std::span<const Draw> all);
    void drawParticles(const Frame& f, const ParticleBatch& batch);
    void uploadParticleVertices(SDL_GPUCommandBuffer* cmd);
    // A mirror image's colour and depth textures, the size of the screen as the game's are.
    struct MirrorTarget {
        SDL_GPUTexture* color = nullptr;
        SDL_GPUTexture* depth = nullptr;
        unsigned width = 0, height = 0;
    };
    // Makes `target`'s textures at the size drawn at. False when they couldn't be made, to be tried
    // again next frame.
    [[nodiscard]] bool mirrorReady(MirrorTarget& target, unsigned width, unsigned height);
    // What a mirror image shows: the lot for a pool's, the beach sea's own list for the sea's, the
    // neighborhood water's for the neighborhood's, and the lot for a mirror's glass.
    enum class Mirrored { Pool, Sea, Neighborhood, Glass };
    // The scene mirrored in `plane` (see planeMirror) into `target`, only within `area` of its clip
    // space. Without `clear` what the target holds outside `area` is kept.
    void clearMirror(const Frame& f, const MirrorTarget& target);
    void drawMirror(const Frame& f, const std::array<float, 4>& plane, float keepBelow, const MirrorTarget& target, Mirrored what,
                    const std::array<float, 4>& area, bool clear = true);
    void drawPoolSurface(const Frame& f, const Draw& d);
    void drawSkirtSea(const Frame& f, const Draw& d);
    void drawPondWater(const Frame& f, const Draw& d);
    // The pools' caustics tile and shadow map for the pool water draw `pool`, and the shadow
    // uniforms they are read with. False when they couldn't be drawn (no sun or no flipbook).
    // Without `passes` the caustics tile and the pool's shadow map are taken as they were drawn last.
    [[nodiscard]] bool drawPoolCaustics(const Frame& f, const Draw& pool, ShadowUniforms& shadows, bool passes = true);
    void drawPoolShadow(const Frame& f, const PoolLight& light, SDL_GPUTexture* map);
    void drawNeighborPoolShadows(const Frame& f, const std::vector<Draw>& blended);
    [[nodiscard]] const NeighborPool* neighborPoolOf(const Draw& d) const;
    void pushShadows(const Frame& f, const ShadowUniforms& shadows);
    [[nodiscard]] std::size_t drawShadows(const Frame& f);
    void makeObjectShadowPipelines(const std::filesystem::path& shaders);
    // Makes the objects' pictures, list and grid again when the shadows' layout changed.
    void updateObjectShadows(const Frame& f);
    void updateLitGround(const Frame& f);
    void updateSimBalls(const Frame& f);
    // Draws a layout's pictures from number `first` on, after the ones drawn before.
    void drawObjectPictures(const Frame& f, const scene::objectshadow::Layout& layout, std::size_t first);
    // False when the upload couldn't be staged, so the next frame tries again.
    bool uploadObjectPlaces(const Frame& f, const scene::objectshadow::Layout& layout);
    void drawRoads(const Frame& f);
    void drawWater(const Frame& f);
    void drawSprites(const Frame& f);
    // The sprites in a pass of their own over what `target` holds.
    void drawSpritesOver(Frame& f, SDL_GPUTexture* target, SDL_GPUTexture* depthTexture);
    // The filming cheats (renderer_film.cpp): whether the view goes through them, with their pipelines and
    // textures made, and the effects drawn from film_.scene into `target`.
    [[nodiscard]] bool filmReady(unsigned width, unsigned height);
    void makeFilmPipelines();
    void releaseFilm();
    bool makeFilmNoise();
    SDL_GPUTexture* filmPicture(const std::shared_ptr<const tga::Pixels>& picture);
    void drawFilm(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* target);
    // Ambient occlusion (renderer_occlusion.cpp).
    void makeOcclusionPipelines();
    void releaseOcclusion();
    void syncOcclusionPipelines();
    [[nodiscard]] bool occlusionReady(unsigned width, unsigned height);
    using DepthPipelines = SDL_GPUGraphicsPipeline* [3][2];
    // Draws the opaque surfaces' depth. With `leaveOut`, without those FramePlan::depthFirst leaves out.
    void drawDepth(const Frame& f, SDL_GPURenderPass* pass, std::span<const Draw> opaque, std::span<const DrawUniforms> uniforms,
                   std::span<const RepeatedDraw> repeated, const DepthPipelines& solid, const DepthPipelines& holes, bool leaveOut);
    void drawOcclusion(const Frame& f, std::span<const Draw> opaque, std::span<const DrawUniforms> uniforms, std::span<const RepeatedDraw> repeated);
    // Traces the objects' bounce light for the view, after the occlusion. Whether it did.
    [[nodiscard]] bool drawObjectBounce(const Frame& f);
    // Draws one frame into a new texture and reads it back as RGBA.
    [[nodiscard]] bool drawOffscreen(const Camera& camera, unsigned width, unsigned height, scene::Image& out);
    static constexpr unsigned kMaxOffscreen = 8192;
    void drawImposters(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, const Mat4& viewProjection, ImposterLayer layer, bool cutsFar);

    SDL_Window* window_ = nullptr;
public:
    void setWaitForScreen(bool on) override;
    [[nodiscard]] double screenRefreshRate() const override;
    void setKeepFrames(bool on) override;
    [[nodiscard]] bool showAgain() override;
    [[nodiscard]] bool drawKept(const Camera& camera) override;
private:
    // Submits a command buffer, logging SDL's reason when it fails. False (null for the fence version)
    // when it failed. Safe from the worker threads that prepare uploads.
    bool submit(SDL_GPUCommandBuffer* cmd) const;
    SDL_GPUFence* submitWithFence(SDL_GPUCommandBuffer* cmd) const;
    // Counts the window frames that failed in a row, to their swapchain or their submit, and takes a
    // long run of them as a lost device (see deviceLost). Only the main thread's frames count, so
    // uploads that still work can't hide frames that keep failing.
    void noteFrame(bool worked);
    int failedFrames_ = 0;
    bool deviceLost_ = false;
    SDL_GPUDevice* device_ = nullptr;
    // A depth buffer, remade only when the size drawn at changes: one for the window (and shots),
    // one for portraits, so drawing a portrait doesn't remake the window's.
    struct DepthBuffer {
        SDL_GPUTexture* texture = nullptr;
        unsigned width = 0, height = 0;
    };
    SDL_GPUTexture* depthFor(DepthBuffer& depth, unsigned width, unsigned height);
    DepthBuffer windowDepth_, portraitDepth_;
    // The main view's targets while edges are smoothed, resolved into the frame's own target as the
    // pass ends. Remade when the size drawn at changes.
    SDL_GPUTexture* smoothTarget(DepthBuffer& buffer, bool isDepth, unsigned width, unsigned height);
    DepthBuffer smoothColor_, smoothDepth_;
    DepthBuffer censorScene_;  // the picture without its blocks, which they take their colours from
    std::vector<scene::ParticleVertex> censorCells_;
    SDL_GPUBuffer* censorVertices_ = nullptr;
    std::uint32_t censorCapacity_ = 0;  // vertices the buffer holds
    StreamUpload censorUpload_;
    // While frames are kept (see setKeepFrames), the window's frame is drawn here and copied to the
    // screen. `keptShown_` is whether it holds the last frame drawn.
    SDL_GPUTexture* keptTarget(unsigned width, unsigned height);
    void showKept(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* screen);
    DepthBuffer kept_;
    // The view held to fade from and how strongly it shows, with the texture the next one is drawn into.
    DepthBuffer held_, nextHeld_;
    float heldStrength_ = 0;
    [[nodiscard]] bool holdsView() const { return heldStrength_ > 0 && held_.texture != nullptr; }
    bool keepFrames_ = false, keptShown_ = false;
    int smoothSamples_ = 1;  // of the main view: 1, or 2, 4 or 8 when smoothing edges
    int mostSmoothSamples_ = 1;  // asked once when the renderer is made
    std::filesystem::path shaderFolder_;
    // Mirror images, shots of Sims and everything else keep one sample. The main view's pass uses
    // `smooth_` when it has more, and `drawing_` is the set of the pass being recorded.
    PassPipelines single_, smooth_;
    // Prepared scenes' pictures (see startPreparedImages) are drawn with only its scene and pool
    // pipelines, which blend alpha as the game's pictures were blended.
    PassPipelines picture_;
    PassPipelines cutImposters_;  // only the imposters', for a view that cuts at the far plane
    bool picturing_ = false;  // while a prepared scene's pictures are drawn
    const PassPipelines* drawing_ = &single_;
    SDL_GPUSampler* sampler_ = nullptr;
    SDL_GPUSampler* clampedSampler_ = nullptr;  // sampler_, clamped at the edges
    // The scene's pipelines clipping depth instead of clamping it, for the pools' reflection.
    SDL_GPUGraphicsPipeline* clippedPipelines_[2][14] = {};
    SDL_GPUGraphicsPipeline* clippedSkinnedPipelines_[2][14] = {};
    SDL_GPUBuffer* jointBuffer_ = nullptr;  // jointData_ on the GPU
    SDL_GPUBuffer* noMorphs_ = nullptr;  // bound in place of a mesh set's morph deltas when it has none
    std::size_t jointCapacity_ = 0;  // floats the buffer holds
    StreamUpload jointUpload_;

    SDL_GPUSampler* spriteSampler_ = nullptr;  // clamped, as sprites are drawn whole
    std::vector<SDL_GPUTexture*> spriteTextures_;
    std::vector<std::array<unsigned, 2>> spriteSizes_;
    SDL_GPUBuffer* spriteVertices_ = nullptr;
    unsigned spriteCapacity_ = 0;  // vertices the buffer holds
    StreamUpload spriteUpload_;

    SDL_GPUBuffer* particleBuffer_ = nullptr;
    std::uint32_t particleCapacity_ = 0;  // vertices the buffer holds
    StreamUpload particleUpload_;
    SDL_GPUBuffer* placeBuffer_ = nullptr;  // the frame's repeated draws' places
    std::uint32_t placeCapacity_ = 0;       // places the buffer holds
    StreamUpload placeUpload_;

    // The neighborhood water's reflection, drawn each frame.
    SDL_GPUTexture* reflection_ = nullptr;
    SDL_GPUTexture* reflectionDepth_ = nullptr;
    unsigned reflectionWidth_ = 0, reflectionHeight_ = 0;

    // The lot mirrored in the pools' water, each frame a pool is in view.
    MirrorTarget poolReflection_;
    bool poolReflected_ = false;  // poolReflection_ holds this frame's picture
    // While a prepared scene's picture is drawn: its pools (see PreparedShot::pools), none for none.
    const std::vector<std::uint8_t>* picturePools_ = nullptr;
    // The prepared scene whose pictures' caustics tile and pool shadow map were drawn last (see
    // GpuPrepared::serial), as they don't change from one picture of it to the next.
    std::uint64_t pictureScene_ = 0, pictureCausticsScene_ = 0;
    // A beach lot's sea mirror image, each frame the sea is in view.
    MirrorTarget seaReflection_;
    bool seaReflected_ = false;  // seaReflection_ holds this frame's picture
    bool seaFromWater_ = false;  // the sea shows the water sheet's reflection (a neighborhood's pool-style sea)
    // The mirrors' images, each frame mirrors are in view (see planMirrors). Each is the size of the
    // screen, so a few are kept at most. A mirror past them shows the game's grey without one.
    static constexpr int kMirrorTargets = 3;
    std::array<MirrorTarget, kMirrorTargets> mirrorTargets_;
    // This frame's glasses showing a mirror image, and the target each reads.
    struct ShownGlass {
        const GpuPrimitive* primitive;
        const scene::Instance* instance;
        int target;
    };
    std::vector<ShownGlass> shownGlasses_;
    // Draws the mirror images of the glasses among `lists` and notes them in shownGlasses_.
    void drawMirrorImages(const Frame& f, std::initializer_list<std::span<const Draw>> lists);
    void drawMirrorGlass(const Frame& f, const Draw& d, int target);
    // The pools' caustics: the tile drawn from the flipbook each frame, and the shadow map from the
    // sun (depth along the sun, with its depth buffer), made once.
    SDL_GPUGraphicsPipeline* causticsPipeline_ = nullptr;
    SDL_GPUGraphicsPipeline* poolShadowPipeline_ = nullptr;
    SDL_GPUGraphicsPipeline* poolShadowSkinnedPipeline_ = nullptr;
    SDL_GPUTexture* causticsTile_ = nullptr;
    SDL_GPUSampler* causticsSampler_ = nullptr;  // repeats the tile at its full size
    SDL_GPUTexture* poolShadow_ = nullptr;
    SDL_GPUTexture* poolShadowDepth_ = nullptr;
    // What the sun sees, for Sun Shadows at Realistic (not in the original game).
    struct SunMap {
        SDL_GPUGraphicsPipeline* pipeline = nullptr;
        SDL_GPUGraphicsPipeline* skinnedPipeline = nullptr;
        SDL_GPUTexture* depth = nullptr;
        std::shared_ptr<const std::vector<std::array<float, 3>>> ceilings;
        SDL_GPUBuffer* ceilingVertices = nullptr;
        SDL_GPUBuffer* ceilingExtras = nullptr;
        std::uint32_t ceilingCount = 0;
        bool failed = false;
    } sunMap_;
    void updateSunCeilings(const Frame& f);
    void releaseSunCeilings();
    bool sunMapReady();
    void makeSunMap();
    void releaseSunMap();
    // Draws it for this frame. Whether surfaces take the sun's shadows from it.
    bool drawSunMap(const Frame& f, ShadowUniforms& shadows);
    struct CasterPipelines {
        SDL_GPUGraphicsPipeline* plain = nullptr;
        SDL_GPUGraphicsPipeline* skinned = nullptr;
    };
    // Draws a caster's depth as the sun or a lamp sees it through `clip`. `bound` is the pipeline bound so
    // far. Without `holes`, a wall's doors, arches and windows are closed.
    void drawCaster(const Frame& f, SDL_GPURenderPass* pass, const CasterPipelines& pipelines, const Mat4& clip, const Draw& d,
                    SDL_GPUGraphicsPipeline*& bound, bool holes = true, bool throughHair = false);
    // With `keepNearer`, what stands nearer than the view's near side is kept, at that side.
    // `smallDepth` is for a map of 16 bits a texel, half the usual.
    CasterPipelines makeCasterPipelines(bool keepNearer, bool smallDepth);
    // What each lamp casting shadows sees, not in the original game (see LampLayout).
    struct LampMap {
        CasterPipelines pipelines;
        SDL_GPUGraphicsPipeline* wipe = nullptr;
        SDL_GPUTexture* depth = nullptr;
        LampLayout layout;
        // What each view was last drawn with, 0 for nothing. One is drawn again only when that changes.
        std::array<std::array<std::uint64_t, LampLayout::kViews>, kShadowLamps> drawn{};
        std::array<std::uint64_t, kShadowSims * kSimLamps> simDrawn{};  // the same for the views of single Sims
        std::array<std::array<std::uint32_t, kWindowViews>, kShadowLamps> windows{};  // see windowsInView
        std::array<Vec3, kShadowLamps> places{};
        std::size_t frames = 0;
        std::uint64_t lastTime = 0;
        bool failed = false;
    } lampMap_;
    bool lampMapReady(std::size_t lamps);
    void makeLampMap(const LampLayout& layout);
    void releaseLampMap();
    // Draws it for this frame. Whether any lamp casts shadows.
    bool drawLampMap(const Frame& f, LampUniforms& values);
    LampUniforms lampValues_{};
    SimLampUniforms simLampValues_{};
    // The shadow maps of the neighbors' pools (real houses), the nearest to the camera this frame first.
    std::vector<NeighborPool> neighborPools_;
    std::size_t neighborPoolsShown_ = 0;
    ShadowUniforms shadowsPushed_{};

    // The Sims' projected shadows: their pictures and the same blurred, an atlas each (see
    // kShadowTilesAcross), and how they are drawn and read.
    SDL_GPUGraphicsPipeline* shadowCasterPipeline_ = nullptr;
    SDL_GPUGraphicsPipeline* shadowBlurPipeline_ = nullptr;
    SDL_GPUTexture* shadowPictures_ = nullptr;
    SDL_GPUTexture* shadowBlurred_ = nullptr;
    SDL_GPUSampler* shadowSampler_ = nullptr;  // linear, clamped, no mip levels
    SDL_GPUSampler* shadowPoint_ = nullptr;    // nearest texel, clamped
    SDL_GPUSampler *smoothNear_ = nullptr, *smoothFar_ = nullptr;
    // The lot objects' shadows from the sun: each picture drawn into a scratch picture, then blurred
    // into its tile of an atlas (see kObjectTilesAcross), and the places' list and the grid saying
    // which places reach each tile. All made again only when the layout changes.
    SDL_GPUGraphicsPipeline* objectCasterPipeline_ = nullptr;
    SDL_GPUGraphicsPipeline* objectBlurPipeline_ = nullptr;
    SDL_GPUTexture* objectScratch_ = nullptr;
    SDL_GPUTexture* objectPictures_ = nullptr;
    SDL_GPUTexture* objectPlaces_ = nullptr;
    SDL_GPUTexture* objectGrid_ = nullptr;
    SDL_GPUTexture* objectFloors_ = nullptr;
    std::shared_ptr<const scene::objectshadow::Layout> objectLayout_;
    std::size_t objectPicturesDrawn_ = 0;  // how many of its pictures this scene has drawn
    std::array<float, 4> objectGridArea_{};  // see ShadowUniforms::objectGrid
    std::array<float, 16> objectFloorsArea_{};  // see ShadowUniforms::objectFloorsToLot and objectFloors
    // The lot's lit ground (see scene::LitGround), sent again when it changes.
    SDL_GPUBuffer* litGroundBuffer_ = nullptr;
    std::shared_ptr<const scene::LitGround> litGroundSent_;
    SDL_GPUBuffer* gridBuffer_ = nullptr;  // the objects' grid, which only bounce.frag reads
    // The Sims' balls for bounce light (see Shadows::simBalls), sent each frame they change.
    SDL_GPUBuffer* simBallBuffer_ = nullptr;
    StreamUpload simBallUpload_;
    std::vector<std::array<float, 4>> simBallsSent_;
    int simBallCount_ = 0;
    std::shared_ptr<const scene::LitGround::Grid> gridSent_;
    std::array<float, 28> litGroundArea_{};  // see ShadowUniforms::litGroundToLot and litGround

    // Ambient occlusion's targets at the size drawn at: the depth pass, how open each pixel is, and the
    // same blurred.
    struct OcclusionTargets {
        // The objects' bounce light: worked out in bounceLow at a quarter of the view's size, then
        // brought up into bounceView with the openness.
        SDL_GPUTexture* bounceLow = nullptr;
        SDL_GPUTexture* bounceView = nullptr;
        SDL_GPUTexture* depth = nullptr;
        SDL_GPUTexture* normals = nullptr;  // the drawn surfaces' normals, written with depth
        // At half size it is worked out from halfDepth and blurred into raw and soft, then brought up
        // to the view's size in blurred. At full size halfDepth and soft aren't made.
        SDL_GPUTexture* halfDepth = nullptr;
        SDL_GPUTexture* raw = nullptr;
        SDL_GPUTexture* soft = nullptr;
        SDL_GPUTexture* blurred = nullptr;
        unsigned width = 0, height = 0;
        bool half = false;
    };
    // Its pipelines while it is on: depth by unskinned, skinned or repeated, then two-sided, for surfaces
    // with holes and then without.
    struct Occlusion : OcclusionTargets {
        SDL_GPUGraphicsPipeline* depthPipelines[3][2] = {};
        SDL_GPUGraphicsPipeline* solidPipelines[3][2] = {};
        SDL_GPUGraphicsPipeline* occlusionPipeline = nullptr;
        SDL_GPUGraphicsPipeline* blurPipeline = nullptr;
        SDL_GPUGraphicsPipeline* upsamplePipeline = nullptr;
        SDL_GPUGraphicsPipeline* halfDepthPipeline = nullptr;
        // The objects' bounce light (see bounce.frag and bounce_up.frag).
        SDL_GPUGraphicsPipeline* bouncePipeline = nullptr;
        SDL_GPUGraphicsPipeline* bounceUpPipeline = nullptr;
    };
    Occlusion occlusion_;
    // The second view's picture (see drawInset) and its own set of every target sized to the view.
    // Sharing the main view's would remake them twice a frame.
    struct InsetView {
        DepthBuffer picture;
        DepthBuffer depth, smoothColor, smoothDepth, censor;
        MirrorTarget water, pool, sea;
        std::array<MirrorTarget, kMirrorTargets> mirrors;
        OcclusionTargets occlusion;
        std::size_t lampFrames = 0;  // see LampMap::frames, by which each view looks at its lamps in turn
    };
    InsetView inset_;
    void swapViewTargets();
    // The filming cheats' pipelines and textures, made when one is first used.
    struct Film {
        SDL_GPUGraphicsPipeline* blur = nullptr;
        SDL_GPUGraphicsPipeline* bloom = nullptr;
        SDL_GPUGraphicsPipeline* view = nullptr;
        SDL_GPUTexture* scene = nullptr;  // the main view, at the size drawn at
        SDL_GPUTexture* bloomScratch = nullptr;
        SDL_GPUTexture* bloomBlur = nullptr;
        SDL_GPUTexture* vignetteScratch = nullptr;
        SDL_GPUTexture* vignetteBlur = nullptr;
        SDL_GPUTexture* noise = nullptr;
        bool noiseTried = false;
        std::array<SDL_GPUGraphicsPipeline*, 4> covers{};
        std::vector<std::pair<std::shared_ptr<const tga::Pixels>, SDL_GPUTexture*>> pictures;
        unsigned width = 0, height = 0;
    };
    Film film_;
    std::optional<FilmEffects> filmEffects_;
    bool filmFailed_ = false;  // its pipelines couldn't be made, so it isn't tried each frame
    float occlusionStrength_ = 0;
    bool bounceOcclusion_ = false;  // occlusion drawn for bounce light alone, with the option off
    bool occlusionHalf_ = false;
    SDL_GPUTexture* noOcclusion_ = nullptr;  // bound when there is none, as the scene shader asks for a texture
    SDL_GPUTexture* occlusionBound_ = nullptr;  // what the scene shader reads this frame

    SDL_GPUSampler* clampedMips_ = nullptr;  // clamped, with mip levels (road textures)

    // One of its lots' imposters' parts.
    struct ImposterDraw {
        scene::PaintedTerrain::ImposterPart::Kind kind;
        std::uint32_t lot = 0;  // the lot it shows
        SDL_GPUTexture* texture = nullptr;
        SDL_GPUTexture* lightMap = nullptr;
        float tint[3] = {1, 1, 1};
        std::uint32_t firstIndex = 0, indexCount = 0;
        std::int32_t vertexOffset = 0;
        std::array<float, 3> low{}, high{};  // the box around its vertices
    };
    SDL_GPUSampler* pointSampler_ = nullptr;  // nearest texel, no mip levels (imposter walls and slices)

    // What a scene is drawn with on the GPU. It owns its textures and buffers until release(). The
    // renderer and a prepared scene hold it by pointer, swapped in upload, never copied.
    struct SceneGpu {
        SceneGpu() = default;
        SceneGpu(const SceneGpu&) = delete;
        SceneGpu& operator=(const SceneGpu&) = delete;
        // Fills it from a scene. Textures that still need their smaller levels made are added to
        // `withMips` (made on the main thread, see upload).
        void upload(SDL_GPUDevice* device, const scene::Scene& scene, std::vector<SDL_GPUTexture*>& withMips);
        struct UploadCount {
            std::size_t copies = 0, refused = 0;
        };
        // One try at upload, `copiesPerSubmit` copies at a time (0: all at once). Returns how many copies
        // were recorded and how many the GPU refused one at a time. Throws UploadRefused when a larger
        // batch is refused.
        UploadCount uploadParts(SDL_GPUDevice* device, const scene::Scene& scene, std::vector<SDL_GPUTexture*>& withMips, std::uint32_t copiesPerSubmit);
        // The steps upload fills it in, in one copy pass (renderer_upload.cpp).
        struct Copy;
        void uploadImages(Copy& c, const scene::Scene& scene);
        void uploadMeshes(Copy& c, const scene::Scene& scene);
        void uploadTerrainGrid(Copy& c, const scene::PaintedTerrain& t);
        void uploadTerrainTextures(Copy& c, const scene::PaintedTerrain& t);
        void uploadWater(Copy& c, const scene::PaintedTerrain& t);
        static SDL_GPUTexture* uploadSkyCube(Copy& c, const std::vector<scene::Image>& sky);
        void uploadRoads(Copy& c, const scene::PaintedTerrain& t);
        void uploadImposters(Copy& c, const scene::PaintedTerrain& t);
        static SDL_GPUTexture* uploadImposterTexture(Copy& c, const scene::Image& image);
        void release(SDL_GPUDevice* device);
        // Releases up to `count` textures. True when none are left.
        bool releaseTextures(SDL_GPUDevice* device, std::size_t count);

        std::vector<SDL_GPUTexture*> textures;
        SDL_GPUTexture* white = nullptr;  // stands in for surfaces without a texture
        std::vector<GpuMesh> meshes;
        std::vector<MeshBuffers> meshBuffers;
        // A neighborhood's painted terrain (see scene::PaintedTerrain).
        SDL_GPUBuffer* terrainVertices = nullptr;
        SDL_GPUBuffer* terrainIndices = nullptr;
        unsigned terrainIndexCount = 0;
        SDL_GPUTexture* terrainPaints = nullptr;
        SDL_GPUTexture* terrainAlphas = nullptr;
        SDL_GPUTexture* terrainCells = nullptr;
        SDL_GPUTexture* terrainLight = nullptr;
        SDL_GPUTexture* terrainGradient = nullptr;
        TerrainUniforms terrainUniforms{};
        // The underwater gradient as the scene shader is given it (see ShadowUniforms::underwater).
        std::array<float, 4> underwater{};
        float seaLevel = 0;  // see PaintedTerrain::waterLevel
        float seaLight = 1;  // see PaintedTerrain::seaLight
        // PaintedTerrain::seaCover, its tiles along x and y and their size.
        SDL_GPUBuffer* seaCover = nullptr;
        std::array<float, 2> seaCoverSize{};
        float seaTile = 0;
        std::array<std::array<float, 4>, kUnderwaterRows> underwaterRows{};
        // Its water: the sheet, the sky cube map and the ripple map.
        SDL_GPUBuffer* waterVertices = nullptr;
        SDL_GPUBuffer* waterIndices = nullptr;
        unsigned waterIndexCount = 0;
        SDL_GPUTexture* skyCube = nullptr;
        SDL_GPUTexture* ripples = nullptr;
        float waterLevel = 0;
        bool poolStyleSea = false;  // see PaintedTerrain::poolStyleSea
        WaterUniforms waterUniforms{};
        SDL_GPUTexture* skybox = nullptr;  // a lot's sky
        // Materials' environment cubes (scene::Scene::envCubes, null where broken), and a black one
        // bound for materials without.
        std::vector<SDL_GPUTexture*> envCubes;
        SDL_GPUTexture* blackCube = nullptr;
        // Light maps being faded from, by the image they are replacing (see setImages), and how far
        // the fade has gone (0 .. 1).
        std::map<int, SDL_GPUTexture*> fadingFrom;
        float lightMapFade = 1;
        // Images setImagePixels writes into: their size and the upload buffer kept for them.
        struct Streamed {
            unsigned width = 0, height = 0;
            SDL_GPUTransferBuffer* transfer = nullptr;
        };
        std::map<int, Streamed> streamed;
        // Its roads.
        SDL_GPUBuffer* roadVertices = nullptr;
        SDL_GPUBuffer* roadIndices = nullptr;
        unsigned roadIndexCount = 0;
        SDL_GPUTexture* roadTextures = nullptr;
        float lightMapSize = 1280;
        // Its lots' imposters.
        SDL_GPUBuffer* imposterVertices = nullptr;
        SDL_GPUBuffer* imposterIndices = nullptr;
        std::vector<SDL_GPUTexture*> imposterTextures;
        std::vector<ImposterDraw> imposterDraws;
        int snow = 0;  // see PaintedTerrain::snow
        std::vector<SDL_GPUTexture*> snowLayers;
    };
    std::unique_ptr<SceneGpu> gpu_ = std::make_unique<SceneGpu>();
    SDL_GPUFence* uploadFence_ = nullptr;  // until the last upload is done

    // Buffers pictures of prepared scenes are read back into, kept by the side of the square they
    // hold for the next pictures (see startPreparedImages). Pictures may be let go on any thread.
    struct TransferPool {
        std::mutex lock;
        SDL_GPUDevice* device = nullptr;  // none once the device is gone
        std::map<unsigned, std::vector<SDL_GPUTransferBuffer*>> free;
        SDL_GPUTransferBuffer* take(unsigned side);
        void giveBack(unsigned side, SDL_GPUTransferBuffer* buffer);
        // Lets go of the buffers kept, and with `forever` takes no more back (the device is going).
        void releaseAll(bool forever);
    };
    std::shared_ptr<TransferPool> transferPool_ = std::make_shared<TransferPool>();
    // The targets they are drawn into, a square of each power-of-two side, used by one picture after
    // another, and the depth buffer render() uses instead of its own while one is drawn.
    struct PictureTarget {
        SDL_GPUTexture* color = nullptr;
        DepthBuffer depth;
    };
    std::map<unsigned, PictureTarget> pictureTargets_;
    DepthBuffer* pictureDepth_ = nullptr;
    // Imposter textures uploaded ahead, let go unless taken.
    struct GpuImposterTextures final : ImposterTexturesBase {
        ~GpuImposterTextures() override;
        SDL_GPUDevice* device = nullptr;
        std::vector<SDL_GPUTexture*> textures;
    };
    // Pictures being drawn: a buffer to read each back into, done with the fence.
    struct GpuPictures final : PicturesBase {
        ~GpuPictures() override;
        SDL_GPUDevice* device = nullptr;
        SDL_GPUFence* fence = nullptr;
        std::shared_ptr<TransferPool> pool;
        bool swapRedBlue = false;
        struct Target {
            SDL_GPUTransferBuffer* transfer = nullptr;
            unsigned side = 0;  // of the square the buffer holds
            unsigned width = 0, height = 0;
        };
        std::vector<Target> targets;
    };
    // A mesh's geometry as packed for the GPU, told apart by two hashes of its bytes and its sizes.
    struct GeometryKey {
        std::uint64_t a = 0, b = 0;
        std::uint64_t sizes = 0;
        bool operator==(const GeometryKey&) const = default;
    };
    struct GeometryKeyHash {
        std::size_t operator()(const GeometryKey& k) const { return static_cast<std::size_t>(k.a); }
    };
    // Where an added mesh's primitives lie: their buffer set, and each one's first vertex, index
    // and extra part.
    struct GeometryStart {
        std::uint32_t firstVertex = 0, firstIndex = 0, firstExtra = 0;
        bool ownExtras = false;
    };
    struct SharedGeometry {
        std::uint32_t set = 0;
        std::vector<GeometryStart> starts;
    };
    // The geometry added scenes (neighbor houses) brought to the drawn scene, so the same object in
    // another house draws from it instead of a copy. Added scenes' meshes never change once added.
    // Read on the threads that prepare additions.
    mutable std::mutex geometryLock_;
    std::unordered_map<GeometryKey, SharedGeometry, GeometryKeyHash> geometry_;
    std::uint64_t geometryScene_ = 1;  // changes with every scene swapped in, which empties geometry_
    struct GpuAddition final : AdditionBase {
        ~GpuAddition() override { release(); }
        void release();
        SDL_GPUDevice* device = nullptr;
        std::vector<SDL_GPUTexture*> textures, cubes;
        std::vector<SDL_GPUTexture*> withMips;  // their smaller levels are made in addPrepared
        MeshBuffers buffers;
        // Their primitives name the scene's materials from 0, and buffer set 0 unless `shared` says
        // they draw from geometry already on the GPU.
        std::vector<GpuMesh> meshes;
        std::vector<bool> shared;
        std::vector<std::optional<GeometryKey>> keys;  // the others' geometry, for later additions to share
        std::uint64_t scene = 0;      // the drawn scene the shared ones belong to (see geometryScene_)
        std::size_t materials = 0;    // how many materials the scene brought
    };
    // A scene uploaded but not drawn yet (see prepare).
    struct GpuPrepared final : PreparedBase {
        ~GpuPrepared() override { release(); }
        void releaseSome(std::size_t textures) override;
        void release();
        SDL_GPUDevice* device = nullptr;
        std::unique_ptr<SceneGpu> gpu;
        std::vector<SDL_GPUTexture*> withMips;  // their smaller levels are made in upload
        std::uint64_t serial = 0;               // a number no other prepared scene has
    };
};

} // namespace ts2::render
