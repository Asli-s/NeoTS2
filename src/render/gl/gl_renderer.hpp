#pragma once

#include "platform/platform.hpp"
#include "render/frame_plan.hpp"
#include "render/gl/gl_api.hpp"
#include "render/irenderer.hpp"
#include "render/mesh_pack.hpp"
#include "render/shared_state.hpp"
#include "render/terrain_mesh.hpp"
#include "scene/scene.hpp"

#include <array>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace ts2::render {

// Draws a Scene with OpenGL 2.1 (and a few common extensions) for systems that have no more, with
// GLSL 1.20 shaders made from the SDL GPU renderer's HLSL (see CMakeLists.txt). All GPU work is on the
// drawing thread, except that where the driver shares objects between contexts, prepare() uploads in a
// context of its own on its caller's thread. Elsewhere prepare() only gathers uploads for swap().
class GlRenderer final : public RendererState, private ResourceQuery {
public:
    GlRenderer(platform::Window& window, const std::filesystem::path& shaderFolder);
    ~GlRenderer() override;

    using IRenderer::upload;
    [[nodiscard]] Capabilities capabilities() const override;
    [[nodiscard]] Prepared prepare(const scene::Scene& scene) const override;
    void upload(Prepared prepared) override;
    [[nodiscard]] Prepared swap(Prepared prepared) override;
    [[nodiscard]] bool uploaded() override { return true; }
    void setSprites(const std::vector<std::pair<int, const scene::Image*>>& images) override;
    [[nodiscard]] bool drawInset(const Camera& camera, unsigned width, unsigned height) override;
    void dropInset() override;
    [[nodiscard]] bool draw(const Camera& camera) override;
    [[nodiscard]] bool drawToFile(const Camera& camera, unsigned width, unsigned height, const std::filesystem::path& path) override;
    [[nodiscard]] std::optional<scene::Image> drawViewToImage(const Camera& camera, unsigned width, unsigned height) override;
    [[nodiscard]] std::optional<scene::Image> drawInstancesToImage(const Camera& camera, unsigned width, unsigned height,
                                                                   std::optional<scene::ObjectLighting> lighting, bool gameAlpha = false) override;
    std::string backend() const override { return "opengl"; }
    std::string device() const override;
    void benchmark(const Camera& camera, unsigned width, unsigned height, int frames) override;
    void addMaterials(const scene::Scene& scene) override;
    void addMeshes(const scene::Scene& scene) override;
    std::size_t imagesUploaded() const override;
    void replaceMeshes(const scene::Scene& scene, const std::vector<std::size_t>& indexes) override;
    bool releaseUploaded(const std::vector<std::size_t>& meshes, const std::vector<int>& images, const std::vector<int>& cubes) override;
    void setImages(const scene::Scene& scene, const std::vector<int>& indexes, bool fade = false, bool levels = false) override;
    void setImagePixels(int index, const scene::Image& image) override;
    void setLightMapFade(float fade) override;
    void setLightMapFadeFrom(const std::map<int, scene::Image>& images) override;
    void setSkybox(const std::vector<scene::Image>& faces) override;
    void setTerrainLightMap(const scene::Image& lightMap) override;
    void setTerrainGround(const scene::PaintedTerrain& t) override;
    void setNeighborhoodSky(const std::vector<scene::Image>& faces) override;
    void setSurroundings(const scene::Scene& scene) override;

private:
    // What the frame plan asks about the uploaded scene (see ResourceQuery).
    const std::vector<GpuMesh>& meshes() const override { return gpu_->meshes; }
    bool hasImage(int index) const override;
    bool hasEnvCube(int index) const override;
    bool hasFadeFrom(int index) const override;
    float lightMapFade() const override { return gpu_->lightMapFade; }
    bool skinReady(std::uint32_t buffers) const override;

    // How a texture's texels are read: with its smaller levels, from the full size one only, or the
    // nearest texel of that one.
    enum class Filter : std::uint8_t { Mips, FullSize, Nearest, SmoothNear, SmoothFar };

    // A texture object and how it is sampled right now. A GL 2 texture carries its sampler's state,
    // so the wrap mode is set when a draw needs another than the last one used.
    struct Texture {
        GLuint id = 0;
        GLenum target = GL_TEXTURE_2D;
        bool mips = false;
        GLint wrap = GL_REPEAT;
        Filter filter = Filter::Mips;
    };
    // Objects to delete on the drawing thread: a prepared scene can be let go of on any thread.
    struct Graveyard {
        std::mutex lock;
        std::vector<GLuint> textures, buffers;
    };
    // One vertex and one index buffer: the uploaded scene's meshes, then each batch of meshes added
    // later (see addMeshes). Skinned primitives are posed on the CPU from `vertices` and `skin`.
    struct MeshBuffers {
        GLuint vertices = 0;
        GLuint indices = 0;
        std::vector<float> cpuVertices;
        std::vector<std::uint8_t> cpuSkin;
        std::vector<float> cpuMorphs;  // see MeshData::morphs
    };
    // What a scene is drawn with on the GPU.
    struct SceneGpu {
        std::vector<Texture> textures;  // id 0 where an image is broken
        Texture white;                  // stands in for surfaces without a texture
        std::vector<GpuMesh> meshes;
        std::vector<MeshBuffers> meshBuffers;
        std::vector<Texture> envCubes;
        Texture blackCube;
        Texture skybox;  // a lot's sky
        // Light maps being faded from, by the image they are replacing (see setImages), and how far
        // the fade has gone (0 .. 1).
        std::map<int, Texture> fadingFrom;
        // The sizes of the images setImagePixels writes into.
        std::map<int, std::pair<std::uint32_t, std::uint32_t>> streamed;
        float lightMapFade = 1;

        // A neighborhood's painted terrain (see scene::PaintedTerrain). OpenGL 2 has no texture arrays:
        // each paint texture is its own, and the alpha maps and cells' textures of four paints share one.
        GLuint terrainVertices = 0, terrainIndices = 0;
        unsigned terrainIndexCount = 0;
        std::vector<Texture> terrainPaints;
        std::vector<std::uint8_t> terrainSlices;  // the paint textures some cell shows
        std::array<Texture, 2> terrainAlphas, terrainCells;
        Texture terrainLight, terrainGradient;
        TerrainUniforms terrainUniforms{};
        // Its roads, one texture each, drawn in runs of quads that share one.
        GLuint roadVertices = 0, roadIndices = 0;
        std::vector<Texture> roadTextures;
        std::vector<RoadMesh::Run> roadRuns;
        float lightMapSize = 1280;
        // Its lots' imposters.
        GLuint imposterVertices = 0, imposterIndices = 0;
        std::vector<Texture> imposterTextures;
        std::vector<ImposterMesh::Part> imposterDraws;
        int snow = 0;  // see PaintedTerrain::snow
        std::vector<Texture> snowLayers;
        // The neighborhood water's sheet, its ripples and the sky it reflects.
        GLuint waterVertices = 0, waterIndices = 0;
        unsigned waterIndexCount = 0;
        Texture ripples, skyCube;
        float waterLevel = 0;
        WaterUniforms waterUniforms{};

        void release(Graveyard& graveyard);
        // Releases up to `count` textures. True when none are left.
        bool releaseTextures(Graveyard& graveyard, std::size_t count);
    };
    // What prepare gathers on any thread, for swap to upload on the drawing thread.
    struct Staged {
        std::vector<scene::Image> images;
        const std::vector<scene::Image>* borrowed = nullptr;  // the scene's own, when it outlives the upload: nothing is copied
        std::set<std::size_t> noMips;  // light maps, drawn without smaller levels
        std::vector<GpuMesh> meshes;
        MeshData meshData;
        std::vector<scene::Image> skybox;
        std::vector<std::vector<scene::Image>> envCubes;
        std::optional<scene::PaintedTerrain> terrain;
    };
    // A scene prepared: staged until swap uploads it, then on the GPU.
    struct GpuPrepared final : PreparedBase {
        ~GpuPrepared() override { release(); }
        void releaseSome(std::size_t textures) override;
        void release();
        std::shared_ptr<Graveyard> graveyard;
        std::unique_ptr<Staged> staged;
        std::unique_ptr<SceneGpu> gpu;
    };

    // A shader program and where its inputs are.
    struct Program {
        GLuint id = 0;
        GLint vertex = -1, fragment = -1;  // the vertex and fragment shaders' constants
    };

    // Contexts sharing objects with the drawing one, for prepare() to upload in on other threads.
    struct SharedContext {
        platform::GlContextPtr context;
        bool busy = false;
    };
    void makeSharedContexts(unsigned count);
    void destroySharedContexts();
    // Uploads `scene` in a shared context. Null when there is none to be had (the caller stages it instead).
    std::unique_ptr<SceneGpu> uploadShared(const scene::Scene& scene) const;
    bool onDrawingThread() const { return std::this_thread::get_id() == drawingThread_; }
    // Forgets what is bound, which an upload on the drawing thread changes (another thread has its own context).
    void forgetBindings();

    // Gathering and uploading (gl_upload.cpp).
    static std::unique_ptr<Staged> stage(const scene::Scene& scene, bool copyImages = true);
    void uploadStaged(SceneGpu& gpu, Staged& staged);
    Texture uploadTexture(const scene::Image& image, bool mips, bool anisotropic = true);
    Texture uploadRaw(unsigned width, unsigned height, const std::uint8_t* rgba, bool nearest);
    GLuint uploadBuffer(GLenum target, const void* data, std::size_t bytes);
    void uploadTerrain(SceneGpu& gpu, const scene::PaintedTerrain& terrain);
    Texture uploadCube(const std::vector<scene::Image>& faces, bool mips = false);
    MeshBuffers uploadMeshBuffers(MeshData& data);
    void release(Texture& texture);
    std::vector<bool> usedSets() const;
    void releaseUnusedSets();
    void releaseBuffer(GLuint& buffer);
    void collectGarbage();

    // Programs (gl_shaders.cpp).
    Program loadProgram(const std::filesystem::path& folder, const char* vertex, const char* fragment, const char* vertexBlock,
                        const char* fragmentBlock, std::initializer_list<const char*> samplers);
    GLuint compile(GLenum stage, const std::filesystem::path& file);
    void makePrograms(const std::filesystem::path& folder);

    // Frames (gl_draw.cpp).
    [[nodiscard]] bool render(unsigned width, unsigned height, const Camera& camera);
    void drawList(const FrameView& f, std::span<const Draw> list, int blend);
    void drawBlended(const FrameView& f, std::span<const Draw> all);
    void drawParticles(const FrameView& f, const ParticleBatch& batch);
    void drawSprites(unsigned width, unsigned height);
    // The coarse blocks over naked Sims, from a copy of the picture drawn so far.
    void drawCensor(const FrameView& f, unsigned width, unsigned height);
    void bindTexture(unsigned unit, Texture& texture, GLint wrap, Filter filter = Filter::Mips);
    void drawSky(const FrameView& f, const Texture& cube, float up);
    void drawTerrain(const FrameView& f, const Mat4& viewProjection, bool reflected);
    void drawWater(const FrameView& f, unsigned width, unsigned height);
    // The water's reflection: the sky and the terrain above the water, mirrored in it.
    [[nodiscard]] bool reflectionReady(unsigned width, unsigned height);
    void drawReflection(const FrameView& f, unsigned width, unsigned height);
    void releaseReflection();
    void bindFramebuffer(GLuint framebuffer);
    void drawRoads(const FrameView& f);
    void drawImposters(const FrameView& f, ImposterLayer layer);
    // A draw's state: how it blends, whether it tests and writes depth (and how), and what it writes.
    struct State {
        // 0 none, 1 over, 2 add, 3 imposter light (multiply), 4 premultiplied over, 5 sum, 6 colour added,
        // 7 multiply, 8 added to what is there times its alpha
        int blend = 0;
        bool cull = false;
        bool lines = false;   // the triangles' edges alone
        bool nearer = false;  // depth nudged nearer, to show over the surface under it
        bool behind = false;  // lines nudged behind the faces they outline
        bool depthTest = true;
        bool depthWrite = true;
        GLenum depthFunc = GL_GEQUAL;
        bool colorWrite = true;
        bool operator==(const State&) const = default;
    };
    void setState(const State& state);
    void attributes(unsigned location, int size, GLsizei stride, std::size_t offset);
    Texture& textureFor(const TextureRef& ref);
    void setAttributes(unsigned mask);
    void useProgram(const Program& program);
    // Poses a skinned primitive's vertices on the CPU into the streaming buffer.
    void poseSkinned(const GpuPrimitive& p, const MeshBuffers& buffers, std::size_t instance);
    [[nodiscard]] bool drawOffscreen(const Camera& camera, unsigned width, unsigned height, scene::Image& out);
    // Draws one frame into the off-screen target (made at that size), left bound.
    [[nodiscard]] bool renderToTarget(const Camera& camera, unsigned width, unsigned height);
    void bindWindow();
    void invalidateState();
    void releaseTarget();

    platform::Window* window_ = nullptr;
public:
    void setWaitForScreen(bool on) override {
        if (window_ != nullptr) {
            window_->setSwapInterval(on ? 1 : 0);
        }
    }
private:
    platform::GlContextPtr context_;
    std::thread::id drawingThread_;
    mutable std::mutex poolLock_;
    mutable std::condition_variable poolFree_;
    mutable std::vector<SharedContext> pool_;
    bool closing_ = false;  // the pool is being destroyed (under poolLock_): no context is lent any more
    gl::Api gl_;
    std::shared_ptr<Graveyard> graveyard_ = std::make_shared<Graveyard>();
    std::string vendor_, renderer_, version_;

    Program scene_, ui_, particle_, terrain_, road_, imposter_, sky_, water_;
    GLuint skyVertices_ = 0;  // the corners of the sky's triangle
    GLuint streamVertices_ = 0;  // a posed skinned primitive's vertices
    GLuint spriteVertices_ = 0;

    std::vector<Texture> spriteTextures_;
    std::vector<float> scratch_;  // what is sent to a streaming buffer
    std::vector<std::array<unsigned, 2>> spriteSizes_;
    void releaseSprites();

    // What is set in the GL state now, so that draws only change what they must.
    GLuint program_ = 0;
    unsigned attributeMask_ = 0;
    std::optional<State> state_;
    GLuint arrayBuffer_ = 0, elementBuffer_ = 0;
    std::array<std::pair<GLuint, GLint>, 8> bound_{};  // texture and how it is sampled (wrap, plus 0x10000 unfiltered) by unit

    // The off-screen target of drawOffscreen, remade when its size changes.
    GLuint targetFramebuffer_ = 0, targetColor_ = 0, targetDepth_ = 0;
    unsigned targetWidth_ = 0, targetHeight_ = 0;
    // The second view's own (see drawInset).
    struct InsetTarget {
        GLuint framebuffer = 0, depth = 0;
        unsigned width = 0, height = 0;
        Texture picture;
    };
    InsetTarget inset_;
    void swapInsetTarget();
    // The water's reflection, the size of the target drawn to.
    GLuint reflectionFramebuffer_ = 0, reflectionDepth_ = 0;
    Texture reflection_;
    Texture censorScene_;  // the picture without its censor blocks
    std::vector<scene::ParticleVertex> censorCells_;
    unsigned reflectionWidth_ = 0, reflectionHeight_ = 0;
    GLuint framebuffer_ = 0;  // what is drawn to: 0 for the window
    static constexpr unsigned kMaxOffscreen = 8192;

    std::unique_ptr<SceneGpu> gpu_ = std::make_unique<SceneGpu>();
};

} // namespace ts2::render
