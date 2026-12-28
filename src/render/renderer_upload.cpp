#include "render/gpu_report.hpp"
#include "render/image_levels.hpp"
#include "render/renderer.hpp"
#include "render/terrain_mesh.hpp"
#include "render/renderer_internals.hpp"

#include "diag/log.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <format>
#include <functional>
#include <set>
#include <stdexcept>
#include <utility>

namespace ts2::render {

using namespace render_detail;

namespace render_detail {

SDL_GPUTransferBuffer* filledUpload(SDL_GPUDevice* device, const void* data, Uint32 size) {
    SDL_GPUTransferBufferCreateInfo info{};
    info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    info.size = size;
    SDL_GPUTransferBuffer* buffer = SDL_CreateGPUTransferBuffer(device, &info);
    void* mapped = buffer ? SDL_MapGPUTransferBuffer(device, buffer, false) : nullptr;
    if (mapped == nullptr) {
        SDL_ReleaseGPUTransferBuffer(device, buffer);
        return nullptr;
    }
    std::memcpy(mapped, data, size);
    SDL_UnmapGPUTransferBuffer(device, buffer);
    return buffer;
}

void* mapStream(SDL_GPUDevice* device, StreamUpload& stream, Uint32 size) {
    if (size > stream.capacity) {
        if (stream.buffer != nullptr) {
            SDL_ReleaseGPUTransferBuffer(device, stream.buffer);
        }
        SDL_GPUTransferBufferCreateInfo info{};
        info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        info.size = std::max(size, stream.capacity * 2);
        stream.buffer = SDL_CreateGPUTransferBuffer(device, &info);
        stream.capacity = stream.buffer != nullptr ? info.size : 0;
    }
    // Cycling hands out spare memory while the GPU still reads the last frame's copy, so a new frame
    // neither waits for it nor needs a new buffer.
    return stream.buffer != nullptr ? SDL_MapGPUTransferBuffer(device, stream.buffer, true) : nullptr;
}

SDL_GPUBuffer* filledBuffer(SDL_GPUDevice* device, UploadPass& pass, SDL_GPUBufferUsageFlags usage, const void* data, Uint32 size) {
    SDL_GPUBufferCreateInfo info{};
    info.usage = usage;
    info.size = size;
    Filling<SDL_GPUBuffer> b(device, SDL_CreateGPUBuffer(device, &info), "GPU buffer");
    if (!pass.buffer(data, size, b.get(), "buffer")) {
        throw sdlError("GPU upload buffer");
    }
    return b.keep();
}

namespace {

// The GPU's compressed format for an image's DXT levels, or none when the GPU can't sample it. The
// largest level's sides must be whole blocks.
SDL_GPUTextureFormat blockFormat(SDL_GPUDevice* device, const scene::Image& image) {
    if (image.blockLevels.empty() || image.width % 4 != 0 || image.height % 4 != 0) {
        return SDL_GPU_TEXTUREFORMAT_INVALID;
    }
    const SDL_GPUTextureFormat format = image.blockFormat == scene::kDxt1   ? SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM
                                        : image.blockFormat == scene::kDxt3 ? SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM
                                        : image.blockFormat == scene::kDxt5 ? SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM
                                                                 : SDL_GPU_TEXTUREFORMAT_INVALID;
    if (format == SDL_GPU_TEXTUREFORMAT_INVALID || !SDL_GPUTextureSupportsFormat(device, format, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER)) {
        return SDL_GPU_TEXTUREFORMAT_INVALID;
    }
    return format;
}

// An image drawn from its DXT levels as the file stores them, every level its own.
SDL_GPUTexture* uploadBlocks(SDL_GPUDevice* device, UploadPass& pass, const scene::Image& image, SDL_GPUTextureFormat format) {
    const auto levels = static_cast<Uint32>(image.blockLevels.size());
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = format;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = image.width;
    info.height = image.height;
    info.layer_count_or_depth = 1;
    info.num_levels = levels;
    Filling<SDL_GPUTexture> texture(device, SDL_CreateGPUTexture(device, &info), "GPU texture");
    for (Uint32 level = 0; level < levels; ++level) {
        const auto& blocks = image.blockLevels[level];
        SDL_GPUTextureRegion to{};
        to.texture = texture.get();
        to.mip_level = level;
        to.w = std::max(1u, image.width >> level);
        to.h = std::max(1u, image.height >> level);
        to.d = 1;
        if (!pass.texture(blocks.data(), blocks.size(), to, format, "compressed texture")) {
            throw sdlError("GPU upload buffer");
        }
    }
    return texture.keep();
}

// Whether every texel of the image, and of its own smaller levels when `own`, is black.
bool blackWithAlpha(const scene::Image& image, bool own) {
    const auto black = [](const std::vector<std::uint8_t>& rgba) {
        for (std::size_t i = 0; i + 3 < rgba.size(); i += 4) {
            if ((rgba[i] | rgba[i + 1] | rgba[i + 2]) != 0) {
                return false;
            }
        }
        return true;
    };
    if (!black(image.rgba)) {
        return false;
    }
    return !own || std::all_of(image.smallerLevels.begin(), image.smallerLevels.end(), black);
}

} // namespace

SDL_GPUTexture* uploadTexture(SDL_GPUDevice* device, UploadPass& pass, const scene::Image& image, bool mips,
                              std::vector<SDL_GPUTexture*>& withMips) {
    if (const SDL_GPUTextureFormat format = scene::drawnFromBlocks(image) ? blockFormat(device, image) : SDL_GPU_TEXTUREFORMAT_INVALID;
        format != SDL_GPU_TEXTUREFORMAT_INVALID) {
        return uploadBlocks(device, pass, image, format);
    }
    if (!complete(image)) {
        scene::Image decoded;
        const scene::Image& plain = withPixels(image, decoded);
        return complete(plain) ? uploadTexture(device, pass, plain, mips, withMips) : nullptr;
    }
    const bool own = mips && ownLevels(image);
    const Uint32 levels = mips ? static_cast<Uint32>(std::floor(std::log2(std::max(image.width, image.height)))) + 1 : 1;
    // Alpha-only images (texture format 3, the objects' shadows) keep one byte a texel, as the game
    // stores them. Their colour is black, which is what such a texture reads as.
    const bool alphaOnly = blackWithAlpha(image, own) &&
                           SDL_GPUTextureSupportsFormat(device, SDL_GPU_TEXTUREFORMAT_A8_UNORM, SDL_GPU_TEXTURETYPE_2D,
                                                        SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = alphaOnly ? SDL_GPU_TEXTUREFORMAT_A8_UNORM : SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    info.width = image.width;
    info.height = image.height;
    info.layer_count_or_depth = 1;
    info.num_levels = levels;
    Filling<SDL_GPUTexture> texture(device, SDL_CreateGPUTexture(device, &info), "GPU texture");
    SDL_GPUTexture* t = texture.get();
    std::vector<std::uint8_t> alphas;
    auto copyLevel = [&](const std::vector<std::uint8_t>& rgba, Uint32 level) {
        const std::vector<std::uint8_t>* pixels = &rgba;
        if (alphaOnly) {
            alphas.resize(rgba.size() / 4);
            for (std::size_t i = 0; i < alphas.size(); ++i) {
                alphas[i] = rgba[i * 4 + 3];
            }
            pixels = &alphas;
        }
        SDL_GPUTextureRegion to{};
        to.texture = t;
        to.mip_level = level;
        to.w = std::max(1u, image.width >> level);
        to.h = std::max(1u, image.height >> level);
        to.d = 1;
        if (!pass.texture(pixels->data(), pixels->size(), to, info.format, "texture")) {
            throw sdlError("GPU upload buffer");
        }
    };
    copyLevel(image.rgba, 0);
    for (Uint32 level = 1; own && level < levels; ++level) {
        copyLevel(image.smallerLevels[level - 1], level);
    }
    if (levels > 1 && !own) {
        withMips.push_back(t);
    }
    return texture.keep();
}

SDL_GPUTexture* uploadCube(SDL_GPUDevice* device, UploadPass& pass, const std::vector<scene::Image>& faces) {
    // A cube's faces must be square, or the GPU refuses it and the whole upload fails.
    if (faces.size() != 6 || faces.front().width == 0 || faces.front().width != faces.front().height) {
        return nullptr;
    }
    const auto& face = faces.front();
    for (const auto& f : faces) {
        if (f.width != face.width || f.height != face.height || !complete(f)) {
            return nullptr;
        }
    }
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_CUBE;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = face.width;
    info.height = face.height;
    info.layer_count_or_depth = 6;
    info.num_levels = 1;
    Filling<SDL_GPUTexture> texture(device, SDL_CreateGPUTexture(device, &info), "GPU texture");
    for (Uint32 l = 0; l < 6; ++l) {
        SDL_GPUTextureRegion to{};
        to.texture = texture.get();
        to.layer = l;
        to.w = face.width;
        to.h = face.height;
        to.d = 1;
        if (!pass.texture(faces[l].rgba.data(), faces[l].rgba.size(), to, info.format, "cube face")) {
            throw sdlError("GPU upload buffer");
        }
    }
    return texture.keep();
}

} // namespace render_detail

void SdlGpuRenderer::SceneGpu::release(SDL_GPUDevice* device) {
    meshes.clear();
    for (auto* t : textures) {
        if (t) {
            SDL_ReleaseGPUTexture(device, t);
        }
    }
    textures.clear();
    for (const auto& [index, texture] : fadingFrom) {
        if (texture) {
            SDL_ReleaseGPUTexture(device, texture);
        }
    }
    fadingFrom.clear();
    for (const auto& [index, s] : streamed) {
        if (s.transfer) {
            SDL_ReleaseGPUTransferBuffer(device, s.transfer);
        }
    }
    streamed.clear();
    if (white) {
        SDL_ReleaseGPUTexture(device, white);
        white = nullptr;
    }
    for (auto& set : meshBuffers) {
        for (auto** b : set.all()) {
            if (*b) {
                SDL_ReleaseGPUBuffer(device, *b);
            }
        }
    }
    meshBuffers.clear();
    for (auto** b : {&terrainVertices, &terrainIndices, &waterVertices, &waterIndices, &roadVertices, &roadIndices,
                     &imposterVertices, &imposterIndices, &seaCover}) {
        if (*b) {
            SDL_ReleaseGPUBuffer(device, *b);
            *b = nullptr;
        }
    }
    for (auto** t : {&terrainPaints, &terrainAlphas, &terrainCells, &terrainLight, &terrainGradient, &skyCube, &skybox, &blackCube, &ripples, &roadTextures}) {
        if (*t) {
            SDL_ReleaseGPUTexture(device, *t);
            *t = nullptr;
        }
    }
    for (auto* list : {&imposterTextures, &snowLayers}) {
        for (auto* t : *list) {
            if (t) {
                SDL_ReleaseGPUTexture(device, t);
            }
        }
        list->clear();
    }
    for (auto* t : envCubes) {
        if (t) {
            SDL_ReleaseGPUTexture(device, t);
        }
    }
    envCubes.clear();
    imposterDraws.clear();
    terrainIndexCount = 0;
    waterIndexCount = 0;
    roadIndexCount = 0;
}

IRenderer::Prepared SdlGpuRenderer::prepare(const scene::Scene& scene) const {
    static std::atomic<std::uint64_t> serials{0};
    auto p = std::make_unique<GpuPrepared>();
    p->device = device_;
    p->serial = ++serials;
    p->gpu = std::make_unique<SceneGpu>();
    p->gpu->upload(device_, scene, p->withMips);
    copyScene(*p, scene);
    return Prepared(std::move(p));
}

void SdlGpuRenderer::upload(Prepared prepared) {
    (void)swap(std::move(prepared));
}

IRenderer::Prepared SdlGpuRenderer::swap(Prepared prepared) {
    if (!prepared.get()) {
        prepared = Prepared(std::make_unique<GpuPrepared>());
    }
    auto* made = dynamic_cast<GpuPrepared*>(prepared.get());
    if (made == nullptr) {
        throw std::logic_error("a scene prepared by another renderer was given to the SDL GPU one");
    }
    auto& p = *made;
    if (!p.gpu) {
        p.gpu = std::make_unique<SceneGpu>();
    }
    p.device = device_;
    std::swap(gpu_, p.gpu);
    {
        const std::lock_guard lock(geometryLock_);
        geometry_.clear();
        ++geometryScene_;
    }
    swapScene(p);
    objectPicturesDrawn_ = 0;
    lampMap_.drawn = {};
    lampMap_.simDrawn = {};
    // SDL makes mip levels with its own blit pipelines, which it keeps without a lock: only here, on
    // the drawing thread. The fence comes after them and the copies sent before.
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
    if (cmd == nullptr) {
        throw sdlError("GPU command buffer");
    }
    for (auto* t : p.withMips) {
        SDL_GenerateMipmapsForGPUTexture(cmd, t);
    }
    p.withMips.clear();
    if (uploadFence_) {
        SDL_ReleaseGPUFence(device_, uploadFence_);
    }
    uploadFence_ = submitWithFence(cmd);
    return prepared;
}

bool SdlGpuRenderer::uploaded() {
    if (uploadFence_ && SDL_QueryGPUFence(device_, uploadFence_)) {
        SDL_ReleaseGPUFence(device_, uploadFence_);
        uploadFence_ = nullptr;
    }
    return uploadFence_ == nullptr;
}

void SdlGpuRenderer::GpuPrepared::releaseSome(std::size_t textures) {
    if (gpu && gpu->releaseTextures(device, textures)) {
        release();
    }
}

bool SdlGpuRenderer::SceneGpu::releaseTextures(SDL_GPUDevice* device, std::size_t count) {
    for (auto* list : {&textures, &imposterTextures}) {
        for (; count > 0 && !list->empty(); --count) {
            if (list->back()) {
                SDL_ReleaseGPUTexture(device, list->back());
            }
            list->pop_back();
        }
    }
    return textures.empty() && imposterTextures.empty();
}

void SdlGpuRenderer::GpuPrepared::release() {
    if (gpu) {
        gpu->release(device);
        gpu.reset();
    }
    withMips.clear();
}

// One copy pass a scene is uploaded in, and the ways of filling buffers and textures in it. Textures
// whose mip levels the GPU still has to make go into `withMips`.
struct SdlGpuRenderer::SceneGpu::Copy {
    SDL_GPUDevice* device;
    UploadPass& pass;
    std::vector<SDL_GPUTexture*>& withMips;
    const scene::Image whiteImage{1, 1, {255, 255, 255, 255}};

    // Uploads one layer or face of `to`'s texture, throwing when the GPU is out of memory.
    void layer(const void* texels, std::size_t size, const SDL_GPUTextureRegion& to, SDL_GPUTextureFormat format, const char* kind) {
        if (!pass.texture(texels, size, to, format, kind)) {
            throw sdlError("GPU upload buffer");
        }
    }
    SDL_GPUBuffer* buffer(SDL_GPUBufferUsageFlags usage, const void* data, Uint32 size) { return filledBuffer(device, pass, usage, data, size); }
    SDL_GPUTexture* texture(const scene::Image& image, bool mips = true) { return uploadTexture(device, pass, image, mips, withMips); }
    // A texture array of `layers` layers, each `w` by `h` texels taken from layerData(layer).
    SDL_GPUTexture* array(SDL_GPUTextureFormat format, Uint32 w, Uint32 h, Uint32 layers, Uint32 levels, Uint32 bytesPerTexel,
                          const std::function<const std::uint8_t*(Uint32)>& layerData) {
        SDL_GPUTextureCreateInfo info{};
        info.type = SDL_GPU_TEXTURETYPE_2D_ARRAY;
        info.format = format;
        info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | (levels > 1 ? SDL_GPU_TEXTUREUSAGE_COLOR_TARGET : 0);
        info.width = w;
        info.height = h;
        info.layer_count_or_depth = layers;
        info.num_levels = levels;
        Filling<SDL_GPUTexture> tex(device, SDL_CreateGPUTexture(device, &info), "GPU texture");
        for (Uint32 l = 0; l < layers; ++l) {
            SDL_GPUTextureRegion to{};
            to.texture = tex.get();
            to.layer = l;
            to.w = w;
            to.h = h;
            to.d = 1;
            layer(layerData(l), std::size_t{w} * h * bytesPerTexel, to, format, "texture array layer");
        }
        return tex.keep();
    }
    // A texture array of whole images with their mip levels. Each must be the first one's size, and a
    // broken one or one of another size is drawn white.
    SDL_GPUTexture* images(const scene::SharedImages& given) {
        const scene::Image& first = !given.empty() && complete(given.front()) ? given.front() : whiteImage;
        std::vector<std::uint8_t> blank;
        const auto texels = [&](Uint32 l) {
            if (l < given.size() && complete(given[l]) && given[l].width == first.width && given[l].height == first.height) {
                return given[l].rgba.data();
            }
            blank.assign(static_cast<std::size_t>(first.width) * first.height * 4, 255);
            return static_cast<const std::uint8_t*>(blank.data());
        };
        const Uint32 levels = static_cast<Uint32>(std::floor(std::log2(std::max(first.width, first.height)))) + 1;
        SDL_GPUTexture* filled = array(SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, first.width, first.height,
                                       static_cast<Uint32>(std::max<std::size_t>(given.size(), 1)), levels, 4, texels);
        if (levels > 1) {
            withMips.push_back(filled);
        }
        return filled;
    }
    // A plain 2D texture, with or without mip levels. White when the image is broken.
    SDL_GPUTexture* plain(const scene::Image& given, bool mips) {
        const scene::Image& image = complete(given) ? given : whiteImage;
        const Uint32 levels = mips ? static_cast<Uint32>(std::floor(std::log2(std::max(image.width, image.height)))) + 1 : 1;
        SDL_GPUTextureCreateInfo info{};
        info.type = SDL_GPU_TEXTURETYPE_2D;
        info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | (levels > 1 ? SDL_GPU_TEXTUREUSAGE_COLOR_TARGET : 0);
        info.width = image.width;
        info.height = image.height;
        info.layer_count_or_depth = 1;
        info.num_levels = levels;
        Filling<SDL_GPUTexture> tex(device, SDL_CreateGPUTexture(device, &info), "GPU texture");
        SDL_GPUTextureRegion to{};
        to.texture = tex.get();
        to.w = image.width;
        to.h = image.height;
        to.d = 1;
        layer(image.rgba.data(), image.rgba.size(), to, info.format, "texture");
        if (levels > 1) {
            withMips.push_back(tex.get());
        }
        return tex.keep();
    }
};

namespace {

// A batch of copies the GPU refused, with what the scene held.
struct UploadRefused : std::runtime_error {
    UploadRefused(const std::string& what, std::string held) : std::runtime_error(what), tally(std::move(held)) {}
    std::string tally;
};

constexpr Uint32 kFirstSmallBatch = kMostRememberedBatch;

} // namespace

// A scene the GPU refuses is sent again one copy at a time. If every copy goes in, the batch was too
// big, and later uploads go in smaller batches. Otherwise they go one at a time.
void SdlGpuRenderer::SceneGpu::upload(SDL_GPUDevice* device, const scene::Scene& scene, std::vector<SDL_GPUTexture*>& withMips) {
    const Uint64 started = SDL_GetTicksNS();
    const auto report = [&](std::size_t copies, Uint32 batch) {
        const std::string memory = videoMemoryText();
        diag::info(std::format("GPU upload: {} copies in {:.2f} s, {}{}", copies, static_cast<double>(SDL_GetTicksNS() - started) / 1e9,
                               batch == 0 ? "in one batch" : batch == 1 ? "one at a time" : std::format("in batches of {}", batch),
                               memory.empty() ? "" : ", video memory: " + memory));
    };
    if (const Uint32 batch = batchSize(); batch != 1) {
        const std::size_t mipsBefore = withMips.size();
        try {
            report(uploadParts(device, scene, withMips, batch).copies, batch);
            return;
        } catch (const UploadRefused& refused) {
            const std::string memory = videoMemoryText();
            diag::error(std::string(refused.what()) + ". The scene held " + refused.tally + (memory.empty() ? "" : ". Video memory: " + memory));
        }
        release(device);
        withMips.resize(mipsBefore);
        diag::warning("GPU upload: sending the scene again one copy at a time");
    }
    // Refused copies leave their textures unfilled, and the rest of the scene can still be shown.
    const Uint32 batch = batchSize();
    const UploadCount count = uploadParts(device, scene, withMips, 1);
    report(count.copies, 1);
    if (batch != 1 && count.refused == 0) {
        diag::warning("GPU upload: every copy went in one at a time, so later uploads go in smaller batches");
    }
    setBatchSize(count.refused > 0 || batch == 1 ? 1 : batch == 0 ? kFirstSmallBatch : std::max(1u, batch / 4));
}

SdlGpuRenderer::SceneGpu::UploadCount SdlGpuRenderer::SceneGpu::uploadParts(SDL_GPUDevice* device, const scene::Scene& scene, std::vector<SDL_GPUTexture*>& withMips,
                                                  std::uint32_t copiesPerSubmit) {
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device);
    if (cmd == nullptr) {
        throw sdlError("GPU command buffer");
    }
    UploadPass pass(device, cmd, copiesPerSubmit);
    Copy c{device, pass, withMips};
    pass.setPart("images");
    uploadImages(c, scene);
    pass.setPart("meshes");
    uploadMeshes(c, scene);
    if (scene.terrain && scene.terrain->paints() > 0 && !scene.terrain->textures.empty()) {
        const auto& t = *scene.terrain;
        pass.setPart("terrain");
        uploadTerrainGrid(c, t);
        uploadTerrainTextures(c, t);
        if (t.sky.size() == 6) {
            pass.setPart("sky");
            skyCube = uploadSkyCube(c, t.sky);
        }
        pass.setPart("water");
        uploadWater(c, t);
        if (!t.roads.empty() && !t.roadTextures.empty()) {
            pass.setPart("roads");
            uploadRoads(c, t);
        }
        if (!t.imposters.empty()) {
            pass.setPart("lot imposters");
            uploadImposters(c, t);
        }
    }
    // A lot's skybox: a cube map of six faces of one size, drawn behind everything.
    pass.setPart("sky boxes");
    skybox = uploadCube(device, pass, scene.skybox);
    envCubes.reserve(scene.envCubes.size());
    for (const auto& faces : scene.envCubes) {
        envCubes.push_back(uploadCube(device, pass, faces));
    }
    blackCube = uploadCube(device, pass, std::vector<scene::Image>(6, scene::Image{1, 1, {0, 0, 0, 255}}));

    pass.end();
    // Waited for here: on another thread this keeps the first frame that draws the scene from
    // waiting for the copies.
    SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(pass.commandBuffer());
    const std::string failed = fence == nullptr ? sdlError("GPU upload").what() : "";
    const bool done = fence != nullptr ? waitForFence(device, fence) : SDL_WaitForGPUIdle(device);
    if (fence != nullptr) {
        SDL_ReleaseGPUFence(device, fence);
    }
    if (copiesPerSubmit != 1) {
        if (fence == nullptr || pass.refusedCount() > 0) {
            throw UploadRefused(fence == nullptr ? failed : "GPU upload: " + pass.refused().front().what, pass.tally());
        }
    } else if (fence == nullptr) {
        diag::error(failed);
    }
    if (!done) {
        throw std::runtime_error("GPU upload: the copies didn't finish");
    }
    return {pass.copies(), pass.refusedCount()};
}

// The scene's images, and a white texture for surfaces without one.
void SdlGpuRenderer::SceneGpu::uploadImages(Copy& c, const scene::Scene& scene) {
    // Light maps are drawn as the game draws them: one level, no mipmaps.
    std::set<std::size_t> lightMaps;
    if (scene.lightMaps) {
        for (const int i : scene.lightMaps->floors) lightMaps.insert(static_cast<std::size_t>(i));
        for (const int i : scene.lightMaps->floorIncidence) lightMaps.insert(static_cast<std::size_t>(i));
        lightMaps.insert(static_cast<std::size_t>(scene.lightMaps->walls));
        lightMaps.insert(static_cast<std::size_t>(scene.lightMaps->wallIncidence));
        lightMaps.insert(static_cast<std::size_t>(scene.lightMaps->skirtLamps));
    }
    for (std::size_t i = 0; i < scene.images.size(); ++i) {
        const auto& image = scene.images[i];
        textures.push_back(uploadable(image) ? c.texture(image, !lightMaps.contains(i)) : nullptr);
    }
    white = c.texture({1, 1, {255, 255, 255, 255}});
}

// All meshes go into one vertex, one index and one skin buffer. Each primitive keeps where its part starts.
void SdlGpuRenderer::SceneGpu::uploadMeshes(Copy& c, const scene::Scene& scene) {
    MeshData data;
    meshBuffers.emplace_back();
    for (const auto& mesh : scene.meshes) {
        meshes.push_back(packMesh(mesh, scene.materials, 0, data));
    }
    if (data.tooBig) {
        diag::warning("renderer: the scene's meshes are too big for one GPU buffer; some are left out");
    }
    if (!data.indices.empty()) {
        const auto streams = gpuStreams(data.vertices, primitivesOf(meshes));
        meshBuffers[0].vertices = c.buffer(SDL_GPU_BUFFERUSAGE_VERTEX, streams.base.data(), static_cast<Uint32>(streams.base.size()));
        meshBuffers[0].extras = c.buffer(SDL_GPU_BUFFERUSAGE_VERTEX, streams.extras.data(), static_cast<Uint32>(streams.extras.size()));
        meshBuffers[0].indices = c.buffer(SDL_GPU_BUFFERUSAGE_INDEX, data.indices.data(), static_cast<Uint32>(data.indices.size() * sizeof(std::uint32_t)));
    }
    if (!data.skin.empty()) {
        meshBuffers[0].skin = c.buffer(SDL_GPU_BUFFERUSAGE_VERTEX, data.skin.data(), static_cast<Uint32>(data.skin.size()));
    }
    if (!data.morphs.empty()) {
        meshBuffers[0].morphs = c.buffer(SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, data.morphs.data(), static_cast<Uint32>(data.morphs.size() * sizeof(float)));
    }
}

// The neighborhood terrain's grid of points and its tiles.
void SdlGpuRenderer::SceneGpu::uploadTerrainGrid(Copy& c, const scene::PaintedTerrain& t) {
    const IndexedMesh m = terrainGrid(t);
    terrainVertices = c.buffer(SDL_GPU_BUFFERUSAGE_VERTEX, m.vertices.data(), static_cast<Uint32>(m.vertices.size() * sizeof(float)));
    if (!m.indices.empty()) {  // every tile can be hidden (a lot's own ground stands in for it)
        terrainIndices = c.buffer(SDL_GPU_BUFFERUSAGE_INDEX, m.indices.data(), static_cast<Uint32>(m.indices.size() * sizeof(std::uint32_t)));
    }
    terrainIndexCount = static_cast<unsigned>(m.indices.size());
}

// The terrain's paints, where each shows, its light map and its underwater gradient.
void SdlGpuRenderer::SceneGpu::uploadTerrainTextures(Copy& c, const scene::PaintedTerrain& t) {
    terrainPaints = c.images(t.textures);
    const Uint32 paints = static_cast<Uint32>(t.paints());
    const std::size_t map = static_cast<std::size_t>(t.alphaSize) * t.alphaSize;
    terrainAlphas = c.array(SDL_GPU_TEXTUREFORMAT_R8_UNORM, t.alphaSize, t.alphaSize, paints, 1, 1,
                            [&](Uint32 l) { return t.alphas.data() + l * map; });
    const std::size_t cells = static_cast<std::size_t>(t.cellsX) * t.cellsY;
    terrainCells = c.array(SDL_GPU_TEXTUREFORMAT_R8_UNORM, t.cellsX, t.cellsY, paints, 1, 1,
                           [&](Uint32 l) { return t.cellTextures.data() + l * cells; });
    // The light map, white (no change) when there is none.
    const scene::Image& light = complete(t.lightMap) ? t.lightMap : c.whiteImage;
    terrainLight = c.array(SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, light.width, light.height, 1, 1, 4,
                           [&](Uint32) { return light.rgba.data(); });
    terrainUniforms = {static_cast<float>(t.alphaSize), t.textureRepeat, static_cast<float>(t.cellTiles), static_cast<float>(paints),
                       static_cast<float>(t.cellsX), static_cast<float>(t.cellsY), t.lightMap.width ? t.lightMapScale : 1.0f, t.litFrom,
                       t.gradientDepth, 0, 0, 0, seaHazeMode(t), t.waterLevel, std::isfinite(t.seaLight) ? t.seaLight : 1.0f, 0,
                       {t.snowLight[0], t.snowLight[1], t.snowLight[2], 0}};
    terrainGradient = c.plain(t.underwaterGradient.width ? t.underwaterGradient : c.whiteImage, false);
    // Its first column, row by row, for the objects darkened below the water.
    const scene::Image& g = t.underwaterGradient;
    const std::size_t rows = complete(g) && g.width > 0 ? std::min<std::size_t>(g.height, kUnderwaterRows) : 0;
    for (std::size_t r = 0; r < rows; ++r) {
        for (std::size_t k = 0; k < 4; ++k) {
            underwaterRows[r][k] = g.rgba[r * g.width * 4 + k] / 255.0f;
        }
    }
    snow = t.snow;
    for (const auto& layer : t.snowLayers) {
        snowLayers.push_back(c.plain(layer, true));
    }
    const bool usable = rows > 0 && std::isfinite(t.litFrom) && std::isfinite(t.gradientDepth) && t.gradientDepth > 0;
    poolStyleSea = t.poolStyleSea;
    seaLevel = t.waterLevel;
    seaLight = std::isfinite(t.seaLight) ? t.seaLight : 1.0f;
    if (t.columns > 1 && t.rows > 1 && t.tileSize > 0 && t.seaCover.size() == static_cast<std::size_t>(t.columns - 1) * (t.rows - 1)) {
        seaCover = c.buffer(SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, t.seaCover.data(), static_cast<Uint32>(t.seaCover.size() * sizeof(float)));
        seaCoverSize = {static_cast<float>(t.columns - 1), static_cast<float>(t.rows - 1)};
        seaTile = t.tileSize;
    }
    underwater = {t.litFrom, t.gradientDepth, usable ? static_cast<float>(rows) : 0.0f, seaHazeMode(t)};
}

// The water sheet: a quad per wet tile at the water level, texture coordinates in tiles, with its
// ripples.
void SdlGpuRenderer::SceneGpu::uploadWater(Copy& c, const scene::PaintedTerrain& t) {
    const IndexedMesh water = waterSheet(t);
    const auto& wv = water.vertices;
    const auto& wi = water.indices;
    if (wi.empty() || t.sky.size() != 6 || !t.ripples.width) {
        return;
    }
    waterVertices = c.buffer(SDL_GPU_BUFFERUSAGE_VERTEX, wv.data(), static_cast<Uint32>(wv.size() * sizeof(float)));
    waterIndices = c.buffer(SDL_GPU_BUFFERUSAGE_INDEX, wi.data(), static_cast<Uint32>(wi.size() * sizeof(std::uint32_t)));
    waterIndexCount = static_cast<unsigned>(wi.size());
    waterLevel = t.waterLevel;
    ripples = c.plain(t.ripples, true);
    waterUniforms = {{t.reflectionTint[0], t.reflectionTint[1], t.reflectionTint[2], t.reflectionStrength}, {0, 0},
                     t.reflectionOffset, t.rippleScale, t.rippleSpeed, 0, {0, 0}};
}

// The neighborhood's sky cube map with its mip levels: six faces of one size.
SDL_GPUTexture* SdlGpuRenderer::SceneGpu::uploadSkyCube(Copy& c, const std::vector<scene::Image>& given) {
    const bool whole = given.size() == 6 && complete(given.front()) && given.front().width == given.front().height &&
                       std::all_of(given.begin(), given.end(), [&](const scene::Image& f) {
                           return complete(f) && f.width == given.front().width && f.height == given.front().height;
                       });
    if (!whole) {
        diag::warnOnce("renderer: the neighborhood sky isn't six square faces of one size, so it is white");
    }
    const std::vector<scene::Image> white(whole ? 0 : 6, c.whiteImage);
    const std::vector<scene::Image>& sky = whole ? given : white;
    const auto& face = sky.front();
    const Uint32 skyLevels = static_cast<Uint32>(std::floor(std::log2(std::max(face.width, face.height)))) + 1;
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_CUBE;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    info.width = face.width;
    info.height = face.height;
    info.layer_count_or_depth = 6;
    info.num_levels = skyLevels;
    Filling<SDL_GPUTexture> skyCube(c.device, SDL_CreateGPUTexture(c.device, &info), "GPU texture");
    for (Uint32 l = 0; l < 6; ++l) {
        SDL_GPUTextureRegion to{};
        to.texture = skyCube.get();
        to.layer = l;
        to.w = face.width;
        to.h = face.height;
        to.d = 1;
        c.layer(sky[l].rgba.data(), sky[l].rgba.size(), to, info.format, "sky face");
    }
    if (skyLevels > 1) {
        c.withMips.push_back(skyCube.get());
    }
    return skyCube.keep();
}

// The roads: a quad per tile, split like the terrain's tiles.
void SdlGpuRenderer::SceneGpu::uploadRoads(Copy& c, const scene::PaintedTerrain& t) {
    const IndexedMesh roads = roadQuads(t).mesh;
    const auto& rv = roads.vertices;
    const auto& ri = roads.indices;
    roadVertices = c.buffer(SDL_GPU_BUFFERUSAGE_VERTEX, rv.data(), static_cast<Uint32>(rv.size() * sizeof(float)));
    roadIndices = c.buffer(SDL_GPU_BUFFERUSAGE_INDEX, ri.data(), static_cast<Uint32>(ri.size() * sizeof(std::uint32_t)));
    roadIndexCount = static_cast<unsigned>(ri.size());
    roadTextures = c.images(t.roadTextures);
    lightMapSize = t.lightMapScale * t.tileSize;
}

SDL_GPUTexture* SdlGpuRenderer::SceneGpu::uploadImposterTexture(Copy& c, const scene::Image& image) {
    // High's pictures bring only their DXT5 blocks, a level each.
    if (const SDL_GPUTextureFormat format = image.rgba.empty() && image.blockLevels.size() == 1 ? blockFormat(c.device, image) : SDL_GPU_TEXTUREFORMAT_INVALID;
        format != SDL_GPU_TEXTUREFORMAT_INVALID) {
        return uploadBlocks(c.device, c.pass, image, format);
    }
    scene::Image decoded;
    return c.plain(withPixels(image, decoded), false);
}

// The lot imposters: all parts in one buffer, each drawn with its own texture. Only the textures
// the parts use are on the GPU: those already there are kept, and those no longer used are freed.
void SdlGpuRenderer::SceneGpu::uploadImposters(Copy& c, const scene::PaintedTerrain& t) {
    const ImposterMesh parts = imposterParts(t);
    std::vector<bool> used(t.imposterTextures.size(), false);
    for (const auto& part : parts.draws) {
        used[part.texture] = true;
        if (part.lightMap >= 0) {
            used[static_cast<std::size_t>(part.lightMap)] = true;
        }
    }
    imposterTextures.resize(used.size(), nullptr);
    for (std::size_t i = 0; i < used.size(); ++i) {
        SDL_GPUTexture*& texture = imposterTextures[i];
        if (used[i] && texture == nullptr) {
            texture = uploadImposterTexture(c, t.imposterTextures[i]);
        } else if (!used[i] && texture != nullptr) {
            // SDL frees it once the frames in flight are done.
            SDL_ReleaseGPUTexture(c.device, std::exchange(texture, nullptr));
        }
    }
    const auto& iv = parts.mesh.vertices;
    const auto& ii = parts.mesh.indices;
    imposterDraws.clear();
    for (const auto& part : parts.draws) {
        ImposterDraw draw{part.kind};
        draw.lot = part.lot;
        draw.texture = imposterTextures[part.texture];
        draw.lightMap = part.lightMap >= 0 ? imposterTextures[static_cast<std::size_t>(part.lightMap)] : nullptr;
        std::copy(part.tint.begin(), part.tint.end(), draw.tint);
        draw.firstIndex = part.firstIndex;
        draw.indexCount = part.indexCount;
        draw.vertexOffset = part.vertexOffset;
        draw.low = part.low;
        draw.high = part.high;
        imposterDraws.push_back(draw);
    }
    imposterVertices = c.buffer(SDL_GPU_BUFFERUSAGE_VERTEX, iv.data(), static_cast<Uint32>(iv.size() * sizeof(float)));
    imposterIndices = c.buffer(SDL_GPU_BUFFERUSAGE_INDEX, ii.data(), static_cast<Uint32>(ii.size() * sizeof(std::uint32_t)));
}

SdlGpuRenderer::GpuImposterTextures::~GpuImposterTextures() {
    for (auto* t : textures) {
        SDL_ReleaseGPUTexture(device, t);
    }
}

IRenderer::ImposterTextures SdlGpuRenderer::prepareImposterTextures(const scene::SharedImages& images) const {
    auto ahead = std::make_unique<GpuImposterTextures>();
    ahead->device = device_;
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
    if (cmd == nullptr) {
        return {};
    }
    std::vector<SDL_GPUTexture*> withMips;
    UploadPass pass(device_, cmd);
    SceneGpu::Copy c{device_, pass, withMips};
    for (const auto& image : images) {
        ahead->textures.push_back(SceneGpu::uploadImposterTexture(c, image));
    }
    pass.end();
    if (!submit(pass.commandBuffer())) {
        return {};  // its copies never ran, so addImposters uploads the textures itself
    }
    return ahead;
}

void SdlGpuRenderer::addImposters(const scene::Scene& scene, ImposterTextures ahead) {
    if (!gpu_ || !scene.terrain || scene.terrain->imposterTextures.size() < gpu_->imposterTextures.size()) {
        setSurroundings(scene);
        return;
    }
    SceneGpu& g = *gpu_;
    // Textures uploaded ahead stand for the gained ones, so that only the parts go up now.
    if (auto* given = dynamic_cast<GpuImposterTextures*>(ahead.get());
        given != nullptr && given->device == device_ && g.imposterTextures.size() + given->textures.size() == scene.terrain->imposterTextures.size()) {
        g.imposterTextures.insert(g.imposterTextures.end(), given->textures.begin(), given->textures.end());
        given->textures.clear();
    }
    for (auto** b : {&g.imposterVertices, &g.imposterIndices}) {
        if (*b) {
            SDL_ReleaseGPUBuffer(device_, *b);
            *b = nullptr;
        }
    }
    g.imposterDraws.clear();
    if (scene.terrain->imposters.empty()) {
        return;
    }
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
    if (cmd == nullptr) {
        throw sdlError("GPU command buffer");
    }
    std::vector<SDL_GPUTexture*> withMips;
    UploadPass pass(device_, cmd);
    SceneGpu::Copy c{device_, pass, withMips};
    g.uploadImposters(c, *scene.terrain);
    pass.end();
    submit(pass.commandBuffer());
}

void SdlGpuRenderer::setSurroundings(const scene::Scene& scene) {
    if (!gpu_) {
        return;
    }
    SceneGpu& g = *gpu_;
    // Lot view's ground around the lot may now lie under a sea of the other style.
    if (scene.terrain) {
        g.underwater[3] = seaHazeMode(*scene.terrain);
    }
    // SDL frees what a frame in flight still uses once that frame is done.
    for (auto** b : {&g.imposterVertices, &g.imposterIndices}) {
        if (*b) {
            SDL_ReleaseGPUBuffer(device_, *b);
            *b = nullptr;
        }
    }
    for (auto* t : g.imposterTextures) {
        if (t) {
            SDL_ReleaseGPUTexture(device_, t);
        }
    }
    g.imposterTextures.clear();
    g.imposterDraws.clear();
    const bool imposters = scene.terrain && !scene.terrain->imposters.empty();
    if (!imposters) {
        return;
    }
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
    if (cmd == nullptr) {
        throw sdlError("GPU command buffer");
    }
    std::vector<SDL_GPUTexture*> withMips;
    UploadPass pass(device_, cmd);
    SceneGpu::Copy c{device_, pass, withMips};
    if (imposters) {
        g.uploadImposters(c, *scene.terrain);
    }
    pass.end();
    submit(pass.commandBuffer());
}

void SdlGpuRenderer::setSeaLight(float light) {
    if (gpu_ && std::isfinite(light)) {
        gpu_->seaLight = light;
        gpu_->terrainUniforms.seaLight = light;
    }
}

void SdlGpuRenderer::setTerrainLightMap(const scene::Image& lightMap) {
    if (gpu_->terrainLight == nullptr || !complete(lightMap)) {
        return;
    }
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
    if (cmd == nullptr) {
        diag::warnOnce(std::string("renderer: a picture update was skipped: ") + SDL_GetError());
        return;  // the old picture stays until the next update
    }
    SDL_GPUTexture* fresh = nullptr;
    {
        std::vector<SDL_GPUTexture*> withMips;
        UploadPass pass(device_, cmd);
        SceneGpu::Copy c{device_, pass, withMips};
        fresh = c.array(SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, lightMap.width, lightMap.height, 1, 1, 4,
                        [&](Uint32) { return lightMap.rgba.data(); });
        pass.end();
        cmd = pass.commandBuffer();
    }
    submit(cmd);
    // SDL frees a released texture once the frames drawing with it are done.
    SDL_ReleaseGPUTexture(device_, std::exchange(gpu_->terrainLight, fresh));
}

void SdlGpuRenderer::setTerrainGround(const scene::PaintedTerrain& t) {
    const std::size_t map = static_cast<std::size_t>(t.alphaSize) * t.alphaSize;
    if (!gpu_ || gpu_->terrainVertices == nullptr || gpu_->terrainAlphas == nullptr || t.paints() == 0 ||
        static_cast<float>(t.paints()) != gpu_->terrainUniforms.layers || static_cast<float>(t.alphaSize) != gpu_->terrainUniforms.alphaSize ||
        t.heights.size() != static_cast<std::size_t>(t.columns) * t.rows || t.normals.size() != t.heights.size() * 3) {
        return;
    }
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
    if (cmd == nullptr) {
        diag::warnOnce(std::string("renderer: a terrain update was skipped: ") + SDL_GetError());
        return;  // the old ground stays
    }
    SDL_GPUBuffer *vertices = nullptr, *indices = nullptr, *roadVertices = nullptr, *roadIndices = nullptr;
    SDL_GPUTexture *alphas = nullptr, *light = nullptr;
    unsigned indexCount = 0, roadIndexCount = 0;
    {
        std::vector<SDL_GPUTexture*> withMips;
        UploadPass pass(device_, cmd);
        SceneGpu::Copy c{device_, pass, withMips};
        const IndexedMesh grid = terrainGrid(t);
        vertices = c.buffer(SDL_GPU_BUFFERUSAGE_VERTEX, grid.vertices.data(), static_cast<Uint32>(grid.vertices.size() * sizeof(float)));
        if (!grid.indices.empty()) {
            indices = c.buffer(SDL_GPU_BUFFERUSAGE_INDEX, grid.indices.data(), static_cast<Uint32>(grid.indices.size() * sizeof(std::uint32_t)));
        }
        indexCount = static_cast<unsigned>(grid.indices.size());
        alphas = c.array(SDL_GPU_TEXTUREFORMAT_R8_UNORM, t.alphaSize, t.alphaSize, static_cast<Uint32>(t.paints()), 1, 1,
                         [&](Uint32 l) { return t.alphas.data() + l * map; });
        if (complete(t.lightMap)) {
            light = c.array(SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, t.lightMap.width, t.lightMap.height, 1, 1, 4,
                            [&](Uint32) { return t.lightMap.rgba.data(); });
        }
        if (gpu_->roadVertices != nullptr && !t.roads.empty()) {
            const IndexedMesh roads = roadQuads(t).mesh;
            roadVertices = c.buffer(SDL_GPU_BUFFERUSAGE_VERTEX, roads.vertices.data(), static_cast<Uint32>(roads.vertices.size() * sizeof(float)));
            roadIndices = c.buffer(SDL_GPU_BUFFERUSAGE_INDEX, roads.indices.data(), static_cast<Uint32>(roads.indices.size() * sizeof(std::uint32_t)));
            roadIndexCount = static_cast<unsigned>(roads.indices.size());
        }
        pass.end();
        cmd = pass.commandBuffer();
    }
    submit(cmd);
    // SDL frees released buffers and textures once the frames drawing with them are done.
    SDL_ReleaseGPUBuffer(device_, std::exchange(gpu_->terrainVertices, vertices));
    if (gpu_->terrainIndices != nullptr) {
        SDL_ReleaseGPUBuffer(device_, gpu_->terrainIndices);
    }
    gpu_->terrainIndices = indices;
    gpu_->terrainIndexCount = indexCount;
    SDL_ReleaseGPUTexture(device_, std::exchange(gpu_->terrainAlphas, alphas));
    if (light != nullptr) {
        SDL_ReleaseGPUTexture(device_, std::exchange(gpu_->terrainLight, light));
    }
    if (roadVertices != nullptr) {
        SDL_ReleaseGPUBuffer(device_, std::exchange(gpu_->roadVertices, roadVertices));
        SDL_ReleaseGPUBuffer(device_, std::exchange(gpu_->roadIndices, roadIndices));
        gpu_->roadIndexCount = roadIndexCount;
    }
}

void SdlGpuRenderer::setNeighborhoodSky(const std::vector<scene::Image>& faces) {
    if (gpu_->skyCube == nullptr || faces.size() != 6 || faces.front().width == 0 || faces.front().width != faces.front().height ||
        !std::all_of(faces.begin(), faces.end(), [&](const scene::Image& f) {
            return f.width == faces.front().width && f.height == faces.front().height && complete(f);
        })) {
        return;
    }
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
    if (cmd == nullptr) {
        diag::warnOnce(std::string("renderer: a picture update was skipped: ") + SDL_GetError());
        return;  // the old picture stays until the next update
    }
    SDL_GPUTexture* fresh = nullptr;
    {
        std::vector<SDL_GPUTexture*> withMips;
        UploadPass pass(device_, cmd);
        SceneGpu::Copy c{device_, pass, withMips};
        fresh = SceneGpu::uploadSkyCube(c, faces);
        pass.end();
        cmd = pass.commandBuffer();
    }
    SDL_GenerateMipmapsForGPUTexture(cmd, fresh);
    submit(cmd);
    SDL_ReleaseGPUTexture(device_, std::exchange(gpu_->skyCube, fresh));
}

} // namespace ts2::render
