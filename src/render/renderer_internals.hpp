// What the renderer's files share: GPU resource helpers and the vertex layout sizes. renderer.cpp
// creates and ends the renderer, renderer_pipelines.cpp its shaders and pipelines, renderer_scene.cpp
// keeps what is shown, renderer_upload.cpp uploads scenes and renderer_draw.cpp draws frames.
#pragma once

#include "render/image_levels.hpp"
#include "render/renderer.hpp"

#include <SDL3/SDL.h>

#include <cstdint>
#include <stdexcept>
#include <string>
#include <cstring>
#include <utility>
#include <vector>

namespace ts2::render::render_detail {

// How the scene shader hazes what lies under a pool-style sea (see ShadowUniforms::underwater): 1 for
// everything (the neighborhood view's), 2 for the ground only (lot view's), 0 for nothing.
inline float seaHazeMode(const scene::PaintedTerrain& t) {
    return t.poolStyleSea ? 1.0f : t.seaHazesGround ? 2.0f : 0.0f;
}

// How open each pixel is, for ambient occlusion.
constexpr SDL_GPUTextureFormat kOcclusionFormat = SDL_GPU_TEXTUREFORMAT_R8_UNORM;
// The objects' bounce light, traced and brought up to the view's size (see bounce.frag).
constexpr SDL_GPUTextureFormat kBounceFormat = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
constexpr SDL_GPUTextureFormat kHalfDepthFormat = SDL_GPU_TEXTUREFORMAT_R32_FLOAT;
// Ambient occlusion's normals: each direction as 0.5 + 0.5 x its axis.
constexpr SDL_GPUTextureFormat kOcclusionNormalFormat = SDL_GPU_TEXTUREFORMAT_R10G10B10A2_UNORM;
// The scene pipelines' kind for opaque surfaces drawn over ambient occlusion's depth: they test it
// without writing it, so the card shades only what shows.
constexpr int kOpaqueOverDepth = 5;
// The scene pipelines' kind that adds a colour to what is there times the colour's alpha
// (AlphaMode::Brighten).
constexpr int kBrighten = 6;
// The scene pipelines' kind that writes depth and no colour: the pass the refused look draws first, so
// only an object's nearest surfaces take its added colour.
constexpr int kDepthOnly = 7;
// The scene pipelines' kind that draws the edges of the triangles, from both sides, testing depth
// without writing it (Material::wireframe). The lines are nudged nearer by kOverSurfaceBias steps and
// kLinesSlope times the face's slope, so they show whole over the faces they outline.
constexpr int kWireframe = 8;
// The scene pipelines' kind that blends over and writes depth a little nearer than it lies, so it
// shows over the surface under it (Material::overSurface).
constexpr int kOverSurface = 9;
// That nudge, in the smallest steps the depth can take there. A slope-scaled nudge would lift it
// over things standing on it, seen from a low camera.
constexpr float kOverSurfaceBias = 2.0f;
// The scene pipelines' kind that draws wireframe a little behind the faces it outlines
// (Material::wireframeBehind), nudged by kBehindBias steps and kBehindSlope times the face's slope.
constexpr int kWireframeBehind = 10;
constexpr float kBehindBias = -2.0f, kBehindSlope = -1.0f;
constexpr float kLinesSlope = 1.0f;
constexpr std::uint32_t kSpriteFloats = 8;  // position, texture coordinates, color

// Windows draws with Direct3D 12 and DXIL shaders, macOS with Metal and MSL shaders, other systems
// with Vulkan and SPIR-V shaders. The build makes only that kind, so the device must not fall back
// to another.
#ifdef _WIN32
constexpr SDL_GPUShaderFormat kShaderFormat = SDL_GPU_SHADERFORMAT_DXIL;
constexpr const char* kShaderExtension = ".dxil";
constexpr const char* kShaderEntrypoint = "main";
constexpr const char* kGraphicsApi = "Direct3D 12";
#elif defined(__APPLE__)
constexpr SDL_GPUShaderFormat kShaderFormat = SDL_GPU_SHADERFORMAT_MSL;
constexpr const char* kShaderExtension = ".msl";
// SPIRV-Cross renames each shader's main to main0, because Metal reserves the name main.
constexpr const char* kShaderEntrypoint = "main0";
constexpr const char* kGraphicsApi = "Metal";
#else
constexpr SDL_GPUShaderFormat kShaderFormat = SDL_GPU_SHADERFORMAT_SPIRV;
constexpr const char* kShaderExtension = ".spv";
constexpr const char* kShaderEntrypoint = "main";
constexpr const char* kGraphicsApi = "Vulkan";
#endif

inline std::runtime_error sdlError(const char* what) {
    return std::runtime_error(std::string(what) + ": " + SDL_GetError());
}

// Waits for a fence by asking it, not with SDL's wait, which holds the device's submit lock while it
// waits and so holds up every other submit, the frames' too. True once the fence is done, false when
// it isn't within `seconds`, as from a GPU that stopped answering.
inline bool waitForFence(SDL_GPUDevice* device, SDL_GPUFence* fence, double seconds = 10.0) {
    constexpr Uint64 kPollNs = 100'000;
    const Uint64 until = SDL_GetTicksNS() + static_cast<Uint64>(seconds * 1e9);
    while (!SDL_QueryGPUFence(device, fence)) {
        if (SDL_GetTicksNS() > until) {
            return false;
        }
        SDL_DelayNS(kPollNs);
    }
    return true;
}

// The resource SDL made. Throws when it couldn't (out of video memory) rather than uploading into null.
template <class T>
T* made(T* resource, const char* what) {
    if (resource == nullptr) {
        throw sdlError(what);
    }
    return resource;
}

inline void releaseResource(SDL_GPUDevice* device, SDL_GPUTexture* t) { SDL_ReleaseGPUTexture(device, t); }
inline void releaseResource(SDL_GPUDevice* device, SDL_GPUBuffer* b) { SDL_ReleaseGPUBuffer(device, b); }

// A texture or buffer being filled. It is released unless kept, so an upload that throws leaves nothing behind.
template <class T>
class Filling {
public:
    Filling(SDL_GPUDevice* device, T* resource, const char* what) : device_(device), resource_(made(resource, what)) {}
    Filling(const Filling&) = delete;
    Filling& operator=(const Filling&) = delete;
    ~Filling() {
        if (resource_) {
            releaseResource(device_, resource_);
        }
    }
    T* get() const { return resource_; }
    T* keep() { return std::exchange(resource_, nullptr); }

private:
    SDL_GPUDevice* device_;
    T* resource_;
};

// An upload buffer holding a copy of `size` bytes. Null when the GPU is out of memory.
SDL_GPUTransferBuffer* filledUpload(SDL_GPUDevice* device, const void* data, Uint32 size);

// Room for `size` bytes in an upload buffer kept between frames, to write and then unmap. Null when
// the GPU is out of memory. The old contents are gone.
void* mapStream(SDL_GPUDevice* device, StreamUpload& stream, Uint32 size);

// A copy pass for uploading many pictures and buffers. If the upload stops with an error before
// end(), the pass is closed and its command buffer cancelled. The upload buffers are released
// either way.
class UploadPass {
public:
    UploadPass(SDL_GPUDevice* device, SDL_GPUCommandBuffer* cmd) : device_(device), cmd_(cmd), copy_(SDL_BeginGPUCopyPass(cmd)) {}
    UploadPass(const UploadPass&) = delete;
    UploadPass& operator=(const UploadPass&) = delete;
    ~UploadPass() {
        unmap();
        if (copy_) {
            SDL_EndGPUCopyPass(copy_);
            SDL_CancelGPUCommandBuffer(cmd_);
        }
        for (auto* t : transfers_) {
            SDL_ReleaseGPUTransferBuffer(device_, t);
        }
    }

    SDL_GPUCopyPass* copy() const { return copy_; }

    // A copy of `size` bytes in an upload buffer. A null buffer when the GPU is out of memory. Small
    // pieces share big buffers: making one takes as long as copying a few hundred kilobytes.
    SDL_GPUTransferBufferLocation stage(const void* data, Uint32 size) {
        constexpr Uint32 kShared = 32u << 20;
        constexpr Uint32 kAlign = 512;  // where Direct3D 12 can copy a texture from
        if (size > kShared / 4) {
            SDL_GPUTransferBuffer* own = filledUpload(device_, data, size);
            if (own) {
                transfers_.push_back(own);
            }
            return {own, 0};
        }
        Uint32 at = (used_ + kAlign - 1) / kAlign * kAlign;
        if (mapped_ == nullptr || at + size > kShared) {
            unmap();
            SDL_GPUTransferBufferCreateInfo info{};
            info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
            info.size = kShared;
            shared_ = SDL_CreateGPUTransferBuffer(device_, &info);
            if (shared_ == nullptr) {
                return {nullptr, 0};
            }
            transfers_.push_back(shared_);
            mapped_ = static_cast<std::uint8_t*>(SDL_MapGPUTransferBuffer(device_, shared_, false));
            if (mapped_ == nullptr) {
                return {nullptr, 0};
            }
            at = 0;
        }
        std::memcpy(mapped_ + at, data, size);
        used_ = at + size;
        return {shared_, at};
    }

    // Closes the copy pass. The caller submits the command buffer.
    void end() {
        unmap();
        SDL_EndGPUCopyPass(copy_);
        copy_ = nullptr;
    }

private:
    void unmap() {
        if (mapped_) {
            SDL_UnmapGPUTransferBuffer(device_, shared_);
            mapped_ = nullptr;
        }
    }

    SDL_GPUDevice* device_;
    SDL_GPUCommandBuffer* cmd_;
    SDL_GPUCopyPass* copy_;
    std::vector<SDL_GPUTransferBuffer*> transfers_;
    SDL_GPUTransferBuffer* shared_ = nullptr;  // the one being filled
    std::uint8_t* mapped_ = nullptr;
    Uint32 used_ = 0;
};

// Defined in renderer_upload.cpp, as is filledUpload.

// A GPU buffer filled with `size` bytes in an upload pass.
SDL_GPUBuffer* filledBuffer(SDL_GPUDevice* device, UploadPass& pass, SDL_GPUBufferUsageFlags usage, const void* data, Uint32 size);

// A texture of a complete image, with mip levels unless `mips` is false. Those the GPU still has
// to make (SDL_GenerateMipmapsForGPUTexture, after the copy pass) go into `withMips`.
SDL_GPUTexture* uploadTexture(SDL_GPUDevice* device, UploadPass& pass, const scene::Image& image, bool mips,
                              std::vector<SDL_GPUTexture*>& withMips);

// A cube map of six faces of one size (a lot's skybox). Null when the faces are not that.
SDL_GPUTexture* uploadCube(SDL_GPUDevice* device, UploadPass& pass, const std::vector<scene::Image>& faces);

} // namespace ts2::render::render_detail

namespace ts2::render {

// One frame being recorded: where it goes and how it is seen.
struct SdlGpuRenderer::Frame : FrameView {
    SDL_GPUCommandBuffer* cmd = nullptr;
    SDL_GPURenderPass* pass = nullptr;  // the frame's main pass, once begun
    unsigned width = 0, height = 0;
    // The sky, the terrain, roads and imposters. A portrait shows its instances
    // alone, over a transparent background.
    bool extras = false;
    bool water = false;  // the neighborhood's water and its reflection
    bool depthClip = false;  // drawn with the pipelines that clip depth (a pool's reflection)
};

} // namespace ts2::render
