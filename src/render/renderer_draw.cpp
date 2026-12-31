#include "render/renderer.hpp"
#include "render/renderer_internals.hpp"

#include "diag/log.hpp"
#include "diag/timing.hpp"
#include "scene/lot_skirt.hpp"
#include "scene/sim_shadows.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <limits>
#include <utility>

namespace ts2::render {

using namespace render_detail;

void SdlGpuRenderer::drawImposters(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, const Mat4& viewProjection, ImposterLayer layer, bool cutsFar) {
    if (gpu_->imposterDraws.empty() || !impostersShown_) {
        return;
    }
    const PassPipelines& set = cutsFar ? cutImposters_ : *drawing_;
    using Kind = scene::PaintedTerrain::ImposterPart::Kind;
    SDL_GPUBufferBinding vertices{gpu_->imposterVertices, 0};
    SDL_GPUBufferBinding indices{gpu_->imposterIndices, 0};
    struct PartUniforms {
        float tint[3];
        float cutoff, mode, light[3];
        float alpha, unused[3];
    };
    SDL_BindGPUIndexBuffer(pass, &indices, SDL_GPU_INDEXELEMENTSIZE_32BIT);
    SDL_GPUGraphicsPipeline* bound = nullptr;
    auto draw = [&](SDL_GPUGraphicsPipeline* pipeline, const ImposterDraw& d, SDL_GPUTexture* texture, SDL_GPUSampler* sampler,
                    float cutoff, float mode, float alpha = 1, SDL_GPUTexture* second = nullptr) {
        if (pipeline != bound) {
            SDL_BindGPUGraphicsPipeline(pass, pipeline);
            SDL_PushGPUVertexUniformData(cmd, 0, viewProjection.m.data(), 16 * sizeof(float));
            SDL_BindGPUVertexBuffers(pass, 0, &vertices, 1);
            bound = pipeline;
        }
        const PartUniforms u{{d.tint[0], d.tint[1], d.tint[2]}, cutoff, mode, {imposterLight_[0], imposterLight_[1], imposterLight_[2]}, alpha, {}};
        SDL_PushGPUFragmentUniformData(cmd, 0, &u, sizeof(u));
        const SDL_GPUTextureSamplerBinding bindings[2] = {{texture, sampler}, {second ? second : texture, sampler}};
        SDL_BindGPUFragmentSamplers(pass, 0, bindings, 2);
        SDL_DrawGPUIndexedPrimitives(pass, d.indexCount, 1, d.firstIndex, d.vertexOffset, 0);
    };
    if (layer == ImposterLayer::Ground) {
        for (const auto& d : gpu_->imposterDraws) {
            if (d.kind != Kind::Terrain || imposterLeftOut(d.lot) || boxOutside(viewProjection, d.low, d.high)) {
                continue;
            }
            if (d.lightMap) {
                draw(set.imposterLight, d, d.lightMap, sampler_, 0, 0);
            }
            if (gpu_->snow < 1) {  // in snow the neighborhood's shows instead (see PaintedTerrain::snow)
                draw(set.imposterTerrain, d, d.texture, clampedMips_, 0, 1);
            }
        }
        return;
    }
    // A fading imposter's walls, roofs and slices take its alpha, its terrain doesn't. Slices keep their
    // blend and depth writes, so their alpha test drops more of them as they fade.
    const bool snowy = gpu_->snow > 0 && gpu_->snowLayers.size() == 3;
    for (const auto& d : gpu_->imposterDraws) {
        if (d.kind == Kind::Terrain || imposterLeftOut(d.lot) || boxOutside(viewProjection, d.low, d.high)) {
            continue;
        }
        const float alpha = imposterAlpha(d.lot);
        switch (d.kind) {
        case Kind::Wall:
            draw(alpha < 1 ? set.imposterFadedWall : set.imposterWall, d, d.texture, pointSampler_, 64.0f / 255, 1, alpha);
            break;
        case Kind::Slice:
            draw(set.imposterWall, d, d.texture, pointSampler_, 127.0f / 255, 1, alpha);
            if (snowy) {
                draw(set.imposterSnow, d, gpu_->snowLayers[0], sampler_, -1, 4, alpha, gpu_->snowLayers[1]);
            }
            break;
        case Kind::Roof:
            draw(alpha < 1 ? set.imposterFadedRoof : set.imposterRoof, d, d.texture, clampedMips_, -1, 2, alpha);
            if (snowy) {
                draw(set.imposterFadedRoof, d, gpu_->snowLayers[2], sampler_, -1, 3, alpha);
            }
            break;
        case Kind::Terrain:
            break;
        }
    }
}

bool SdlGpuRenderer::draw(const Camera& camera) {
    keptShown_ = false;
    if (deviceLost_) {
        return false;
    }
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
    if (cmd == nullptr) {
        noteFrame(false);
        return false;
    }
    SDL_GPUTexture* target = nullptr;
    Uint32 width = 0, height = 0;
    // A swapchain that can't be had is a failed frame. One that gives no texture (a minimized window)
    // is not.
    if (!SDL_WaitAndAcquireGPUSwapchainTexture(cmd, window_, &target, &width, &height)) {
        diag::warnOnce(std::string("renderer: the window's picture couldn't be had: ") + SDL_GetError());
        SDL_CancelGPUCommandBuffer(cmd);
        noteFrame(false);
        return false;
    }
    if (target == nullptr) {
        submit(cmd);
        return false;
    }
    SDL_GPUTexture* kept = keepFrames_ ? keptTarget(width, height) : nullptr;
    const bool drawn = render(cmd, kept ? kept : target, width, height, camera);
    keptShown_ = drawn && kept;
    if (keptShown_) {
        showKept(cmd, target);
    }
    noteFrame(submit(cmd));
    return drawn;
}

bool SdlGpuRenderer::drawKept(const Camera& camera) {
    keptShown_ = false;
    int width = 0, height = 0;
    if (deviceLost_ || !keepFrames_ || !SDL_GetWindowSizeInPixels(window_, &width, &height) || width <= 0 || height <= 0) {
        return false;
    }
    SDL_GPUTexture* kept = keptTarget(static_cast<unsigned>(width), static_cast<unsigned>(height));
    SDL_GPUCommandBuffer* cmd = kept ? SDL_AcquireGPUCommandBuffer(device_) : nullptr;
    if (cmd == nullptr) {
        noteFrame(false);
        return false;
    }
    keptShown_ = render(cmd, kept, static_cast<unsigned>(width), static_cast<unsigned>(height), camera);
    noteFrame(submit(cmd));
    return keptShown_;
}

bool SdlGpuRenderer::holdView(const Camera& camera) {
    int width = 0, height = 0;
    if (deviceLost_ || !SDL_GetWindowSizeInPixels(window_, &width, &height) || width <= 0 || height <= 0) {
        return false;
    }
    const auto w = static_cast<unsigned>(width), h = static_cast<unsigned>(height);
    SDL_GPUTexture* target = sized(device_, nextHeld_, SDL_GetGPUSwapchainTextureFormat(device_, window_),
                                   SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER, w, h);
    SDL_GPUCommandBuffer* cmd = target ? SDL_AcquireGPUCommandBuffer(device_) : nullptr;
    if (cmd == nullptr) {
        return false;
    }
    const WithoutSprites without{sprites_};
    const bool drawn = render(cmd, target, w, h, camera);
    if (!submit(cmd) || !drawn) {
        return false;
    }
    std::swap(held_, nextHeld_);
    return true;
}

void SdlGpuRenderer::dropHeldView() {
    heldStrength_ = 0;
    for (DepthBuffer* view : {&held_, &nextHeld_}) {
        if (view->texture) {
            SDL_ReleaseGPUTexture(device_, view->texture);
        }
        *view = {};
    }
}

bool SdlGpuRenderer::showAgain() {
    if (!keptShown_) {
        return false;
    }
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
    if (cmd == nullptr) {
        return false;
    }
    SDL_GPUTexture* target = nullptr;
    Uint32 width = 0, height = 0;
    if (!SDL_WaitAndAcquireGPUSwapchainTexture(cmd, window_, &target, &width, &height)) {
        SDL_CancelGPUCommandBuffer(cmd);
        noteFrame(false);
        return false;
    }
    const bool shown = target != nullptr && width == kept_.width && height == kept_.height;
    if (shown) {
        showKept(cmd, target);
    }
    const bool submitted = submit(cmd);
    if (target != nullptr) {
        noteFrame(submitted);
    }
    return shown;
}

// A target of the window's size and format that can be copied from. Null when it can't be made.
namespace {

// A sampleable colour texture of the window's format and its depth texture, made again when the size
// changed. False when either couldn't be made, to be tried again next frame.
bool sizedPair(SDL_GPUDevice* device, SDL_GPUTextureFormat format, SDL_GPUTexture*& color, SDL_GPUTexture*& depth, unsigned& madeWidth,
               unsigned& madeHeight, unsigned width, unsigned height) {
    if (color == nullptr || depth == nullptr || madeWidth != width || madeHeight != height) {
        for (auto** t : {&color, &depth}) {
            if (*t) {
                SDL_ReleaseGPUTexture(device, *t);
                *t = nullptr;
            }
        }
        madeWidth = madeHeight = 0;
        color = makeTarget(device, format, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER, width, height);
        depth = makeTarget(device, SDL_GPU_TEXTUREFORMAT_D32_FLOAT, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET, width, height);
        if (color && depth) {
            madeWidth = width;
            madeHeight = height;
        }
    }
    return color && depth;
}

} // namespace

SDL_GPUTexture* SdlGpuRenderer::keptTarget(unsigned width, unsigned height) {
    return sized(device_, kept_, SDL_GetGPUSwapchainTextureFormat(device_, window_), SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
                 width, height);
}

void SdlGpuRenderer::showKept(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* screen) {
    SDL_GPUBlitInfo blit{};
    blit.source.texture = kept_.texture;
    blit.source.w = kept_.width;
    blit.source.h = kept_.height;
    blit.destination.texture = screen;
    blit.destination.w = kept_.width;
    blit.destination.h = kept_.height;
    blit.load_op = SDL_GPU_LOADOP_DONT_CARE;
    blit.filter = SDL_GPU_FILTER_NEAREST;
    SDL_BlitGPUTexture(cmd, &blit);
}

bool SdlGpuRenderer::drawToFile(const Camera& camera, unsigned width, unsigned height, const std::filesystem::path& path) {
    scene::Image image;
    if (!drawOffscreen(camera, width, height, image)) {
        return false;
    }
    SDL_Surface* surface = SDL_CreateSurfaceFrom(static_cast<int>(width), static_cast<int>(height), SDL_PIXELFORMAT_RGBA32,
                                                 image.rgba.data(), static_cast<int>(width * 4));
    const bool saved = surface != nullptr && SDL_SavePNG(surface, diag::utf8(path).c_str());
    SDL_DestroySurface(surface);
    return saved;
}

std::optional<scene::Image> SdlGpuRenderer::drawViewToImage(const Camera& camera, unsigned width, unsigned height) {
    const WithoutSprites without{sprites_};
    // A view being faded from belongs to the main view.
    struct WithoutHeldView {
        float& strength;
        float kept = std::exchange(strength, 0.0f);
        ~WithoutHeldView() { strength = kept; }
    };
    const WithoutHeldView withoutHeld{heldStrength_};
    scene::Image image;
    const bool drawn = drawOffscreen(camera, width, height, image);
    return drawn ? std::optional<scene::Image>(std::move(image)) : std::nullopt;
}

std::optional<scene::Image> SdlGpuRenderer::drawInstancesToImage(const Camera& camera, unsigned width, unsigned height,
                                                           std::optional<scene::ObjectLighting> lighting, bool gameAlpha) {
    // Back to the scene's own drawing afterwards, even if drawing throws.
    struct Restore {
        SdlGpuRenderer& r;
        std::optional<std::optional<scene::ObjectLighting>> lighting;
        ~Restore() {
            if (lighting) {
                r.objectLighting_ = std::move(*lighting);
            }
            r.instancesOnly_ = false;
            r.ownLights_ = false;
            r.gameAlpha_ = false;
        }
    } restore{*this, {}};
    if (lighting) {
        restore.lighting = std::exchange(objectLighting_, std::move(lighting));
        ownLights_ = true;
    }
    instancesOnly_ = true;
    gameAlpha_ = gameAlpha;
    scene::Image image;
    const bool drawn = drawOffscreen(camera, width, height, image);
    return drawn ? std::optional<scene::Image>(std::move(image)) : std::nullopt;
}

SdlGpuRenderer::GpuPictures::~GpuPictures() {
    // The GPU is done with a buffer once the fence is, so one let go earlier waits for it here. Buffers
    // the GPU may still be writing (no fence, or one that never came) are released instead of kept for
    // the next pictures: SDL frees them once the GPU is done.
    const bool done = fence != nullptr && waitForFence(device, fence);
    if (fence != nullptr) {
        SDL_ReleaseGPUFence(device, fence);
    }
    for (auto& t : targets) {
        if (t.transfer == nullptr) {
            continue;
        }
        if (done) {
            pool->giveBack(t.side, t.transfer);
        } else {
            SDL_ReleaseGPUTransferBuffer(device, t.transfer);
        }
    }
}

SDL_GPUTransferBuffer* SdlGpuRenderer::TransferPool::take(unsigned side) {
    {
        std::lock_guard held(lock);
        if (auto& kept = free[side]; !kept.empty()) {
            SDL_GPUTransferBuffer* buffer = kept.back();
            kept.pop_back();
            return buffer;
        }
    }
    SDL_GPUTransferBufferCreateInfo info{};
    info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    info.size = side * side * 4;
    return SDL_CreateGPUTransferBuffer(device, &info);
}

void SdlGpuRenderer::TransferPool::giveBack(unsigned side, SDL_GPUTransferBuffer* buffer) {
    // As many as are drawn at once are kept of each side.
    constexpr std::size_t kMostKept = 16;
    std::lock_guard held(lock);
    if (device == nullptr) {
        return;
    }
    if (auto& kept = free[side]; kept.size() < kMostKept) {
        kept.push_back(buffer);
        return;
    }
    SDL_ReleaseGPUTransferBuffer(device, buffer);
}

void SdlGpuRenderer::TransferPool::releaseAll(bool forever) {
    std::lock_guard held(lock);
    for (auto& [side, kept] : free) {
        for (auto* buffer : kept) {
            SDL_ReleaseGPUTransferBuffer(device, buffer);
        }
    }
    free.clear();
    if (forever) {
        device = nullptr;
    }
}

void SdlGpuRenderer::releasePictureTargets() {
    // SDL frees what a frame in flight still uses once that frame is done.
    for (auto& [side, square] : pictureTargets_) {
        SDL_ReleaseGPUTexture(device_, square.color);
        SDL_ReleaseGPUTexture(device_, square.depth.texture);
    }
    pictureTargets_.clear();
    transferPool_->releaseAll(false);
}

bool SdlGpuRenderer::makePreparedLevels(Prepared& prepared, std::size_t textures) {
    auto* p = dynamic_cast<GpuPrepared*>(prepared.get());
    if (p == nullptr || p->withMips.empty()) {
        return true;
    }
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
    if (cmd == nullptr) {
        return false;
    }
    // SDL makes mip levels with pipelines it keeps without a lock: only here, on the drawing thread.
    const std::size_t count = std::min(textures, p->withMips.size());
    for (std::size_t i = 0; i < count; ++i) {
        SDL_GenerateMipmapsForGPUTexture(cmd, p->withMips[p->withMips.size() - 1 - i]);
    }
    p->withMips.resize(p->withMips.size() - count);
    submit(cmd);
    return p->withMips.empty();
}

IRenderer::Pictures SdlGpuRenderer::startPreparedImages(Prepared& prepared, const std::vector<PreparedShot>& shots) {
    auto* p = dynamic_cast<GpuPrepared*>(prepared.get());
    const SDL_GPUTextureFormat format = SDL_GetGPUSwapchainTextureFormat(device_, window_);
    // The pipelines draw in the window's format. Only 8-bit RGBA or BGRA can be read back as bytes.
    if (p == nullptr || !p->gpu || p->device != device_ ||
        (format != SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM && format != SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM)) {
        return {};
    }
    auto pictures = std::make_unique<GpuPictures>();
    pictures->device = device_;
    pictures->pool = transferPool_;
    pictures->swapRedBlue = format == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM;
    pictures->targets.resize(shots.size());
    pictureScene_ = p->serial;
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
    if (cmd == nullptr) {
        return {};
    }
    // SDL makes mip levels with pipelines it keeps without a lock: only here, on the drawing thread.
    for (auto* t : p->withMips) {
        SDL_GenerateMipmapsForGPUTexture(cmd, t);
    }
    p->withMips.clear();
    // The prepared scene is drawn in place of the drawn one, which is put back as it was even if
    // drawing throws.
    struct Lend {
        SdlGpuRenderer& r;
        GpuPrepared& p;
        InstanceState kept;
        std::vector<ParticleBatch> particles;  // the drawn scene's, which pictures leave out
        Lend(SdlGpuRenderer& renderer, GpuPrepared& prepared) : r(renderer), p(prepared) {
            swap();
            r.instancesOnly_ = true;
            r.picturing_ = true;
            std::swap(r.particleBatches_, particles);
        }
        ~Lend() {
            std::swap(r.particleBatches_, particles);
            r.picturing_ = false;
            r.instancesOnly_ = false;
            r.pictureDepth_ = nullptr;
            r.picturePools_ = nullptr;
            swap();
        }
        Lend(const Lend&) = delete;
        Lend& operator=(const Lend&) = delete;
        void swap() {
            std::swap(r.gpu_, p.gpu);
            r.lendScene(p, kept);
        }
    } lend(*this, *p);
    try {
        for (std::size_t i = 0; i < shots.size(); ++i) {
            const auto& shot = shots[i];
            auto& target = pictures->targets[i];
            if (shot.width == 0 || shot.height == 0 || shot.width > kMaxOffscreen || shot.height > kMaxOffscreen) {
                continue;
            }
            // Drawn into the top left of a kept square target, the view widened to the square so that the
            // shot's pixels are its own.
            unsigned side = 64;
            while (side < shot.width || side < shot.height) {
                side *= 2;
            }
            auto& square = pictureTargets_[side];
            if (square.color == nullptr) {
                SDL_GPUTextureCreateInfo info{};
                info.type = SDL_GPU_TEXTURETYPE_2D;
                info.format = format;
                info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
                info.width = side;
                info.height = side;
                info.layer_count_or_depth = 1;
                info.num_levels = 1;
                square.color = SDL_CreateGPUTexture(device_, &info);
            }
            Camera camera = shot.camera;
            if (camera.orthographic[1] != camera.orthographic[0]) {
                auto& o = camera.orthographic;
                o[1] = o[0] + (o[1] - o[0]) * static_cast<float>(side) / static_cast<float>(shot.width);
                o[2] = o[3] - (o[3] - o[2]) * static_cast<float>(side) / static_cast<float>(shot.height);
            }
            target.side = side;
            target.transfer = transferPool_->take(side);
            pictureDepth_ = &square.depth;
            picturePools_ = shot.pools.empty() ? nullptr : &shot.pools;
            show(shot.shown);
            if (square.color == nullptr || target.transfer == nullptr || !render(cmd, square.color, side, side, camera)) {
                if (target.transfer != nullptr) {
                    transferPool_->giveBack(side, target.transfer);
                }
                target = {};
                continue;
            }
            target.width = shot.width;
            target.height = shot.height;
            SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
            SDL_GPUTextureRegion from{};
            from.texture = square.color;
            from.w = shot.width;
            from.h = shot.height;
            from.d = 1;
            SDL_GPUTextureTransferInfo to{};
            to.transfer_buffer = target.transfer;
            to.pixels_per_row = shot.width;
            to.rows_per_layer = shot.height;
            SDL_DownloadFromGPUTexture(copy, &from, &to);
            SDL_EndGPUCopyPass(copy);
        }
    } catch (...) {
        SDL_CancelGPUCommandBuffer(cmd);
        throw;
    }
    pictures->fence = submitWithFence(cmd);
    if (pictures->fence == nullptr) {
        return {};  // its buffers are released, not kept, as no fence tells when the GPU is done with them
    }
    return pictures;
}

std::optional<std::vector<scene::Image>> SdlGpuRenderer::takePreparedImages(PicturesBase& given) {
    auto* pictures = dynamic_cast<GpuPictures*>(&given);
    if (pictures == nullptr || pictures->fence == nullptr) {
        return std::vector<scene::Image>{};
    }
    if (!SDL_QueryGPUFence(device_, pictures->fence)) {
        return std::nullopt;
    }
    std::vector<scene::Image> out(pictures->targets.size());
    for (std::size_t i = 0; i < out.size(); ++i) {
        const auto& target = pictures->targets[i];
        if (target.transfer == nullptr) {
            continue;
        }
        const auto* pixels = static_cast<const std::uint8_t*>(SDL_MapGPUTransferBuffer(device_, target.transfer, false));
        if (pixels == nullptr) {
            continue;
        }
        auto& image = out[i];
        image.width = target.width;
        image.height = target.height;
        image.rgba.assign(pixels, pixels + std::size_t{image.width} * image.height * 4);
        SDL_UnmapGPUTransferBuffer(device_, target.transfer);
        if (pictures->swapRedBlue) {
            for (std::size_t k = 0; k + 3 < image.rgba.size(); k += 4) {
                std::swap(image.rgba[k], image.rgba[k + 2]);
            }
        }
    }
    return out;
}

bool SdlGpuRenderer::drawOffscreen(const Camera& camera, unsigned width, unsigned height, scene::Image& out) {
    if (width == 0 || height == 0 || width > kMaxOffscreen || height > kMaxOffscreen) {
        return false;
    }
    const SDL_GPUTextureFormat format = SDL_GetGPUSwapchainTextureFormat(device_, window_);
    // The pipelines draw in the window's format. Only 8-bit RGBA or BGRA can be read back as bytes.
    if (format != SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM && format != SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM) {
        return false;
    }
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = format;
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = width;
    info.height = height;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    SDL_GPUTexture* target = SDL_CreateGPUTexture(device_, &info);
    SDL_GPUTransferBufferCreateInfo transferInfo{};
    transferInfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    transferInfo.size = width * height * 4;
    SDL_GPUTransferBuffer* transfer = SDL_CreateGPUTransferBuffer(device_, &transferInfo);
    SDL_GPUCommandBuffer* cmd = target && transfer ? SDL_AcquireGPUCommandBuffer(device_) : nullptr;
    if (cmd == nullptr) {
        SDL_ReleaseGPUTransferBuffer(device_, transfer);
        SDL_ReleaseGPUTexture(device_, target);
        return false;
    }
    if (!render(cmd, target, width, height, camera)) {
        SDL_CancelGPUCommandBuffer(cmd);
        SDL_ReleaseGPUTransferBuffer(device_, transfer);
        SDL_ReleaseGPUTexture(device_, target);
        return false;
    }
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureRegion from{};
    from.texture = target;
    from.w = width;
    from.h = height;
    from.d = 1;
    SDL_GPUTextureTransferInfo to{};
    to.transfer_buffer = transfer;
    to.pixels_per_row = width;
    to.rows_per_layer = height;
    SDL_DownloadFromGPUTexture(copy, &from, &to);
    SDL_EndGPUCopyPass(copy);
    SDL_GPUFence* fence = submitWithFence(cmd);
    if (fence == nullptr) {
        SDL_ReleaseGPUTransferBuffer(device_, transfer);
        SDL_ReleaseGPUTexture(device_, target);
        return false;
    }
    const bool done = waitForFence(device_, fence);
    SDL_ReleaseGPUFence(device_, fence);
    if (!done) {
        SDL_ReleaseGPUTransferBuffer(device_, transfer);
        SDL_ReleaseGPUTexture(device_, target);
        return false;
    }

    const auto* pixels = static_cast<const std::uint8_t*>(SDL_MapGPUTransferBuffer(device_, transfer, false));
    if (pixels != nullptr) {
        out.width = width;
        out.height = height;
        out.rgba.assign(pixels, pixels + std::size_t{width} * height * 4);
        if (format == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM) {
            for (std::size_t i = 0; i + 3 < out.rgba.size(); i += 4) {
                std::swap(out.rgba[i], out.rgba[i + 2]);
            }
        }
        SDL_UnmapGPUTransferBuffer(device_, transfer);
    }
    SDL_ReleaseGPUTransferBuffer(device_, transfer);
    SDL_ReleaseGPUTexture(device_, target);
    return pixels != nullptr;
}

SDL_GPUTexture* SdlGpuRenderer::depthFor(DepthBuffer& depth, unsigned width, unsigned height) {
    return sized(device_, depth, SDL_GPU_TEXTUREFORMAT_D32_FLOAT, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET, width, height);
}

// A multisampled target for the main view. Null when it can't be made (out of video memory).
SDL_GPUTexture* SdlGpuRenderer::smoothTarget(DepthBuffer& buffer, bool isDepth, unsigned width, unsigned height) {
    const SDL_GPUSampleCount samples = smoothSamples_ >= 8 ? SDL_GPU_SAMPLECOUNT_8 : smoothSamples_ >= 4 ? SDL_GPU_SAMPLECOUNT_4 : SDL_GPU_SAMPLECOUNT_2;
    return isDepth ? sized(device_, buffer, SDL_GPU_TEXTUREFORMAT_D32_FLOAT, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET, width, height, samples)
                   : sized(device_, buffer, SDL_GetGPUSwapchainTextureFormat(device_, window_), SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, width, height, samples);
}

bool SdlGpuRenderer::render(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* target, unsigned width, unsigned height,
                      const Camera& camera) {
    diag::Timer timer("record frame");
    // Everything before the main view's pass is drawn with one sample.
    drawing_ = &single_;
    occlusionBound_ = noOcclusion_;
    bool smooth = smoothSamples_ > 1 && !instancesOnly_ && !camera.cutsFar;
    if (smooth && (smoothTarget(smoothColor_, false, width, height) == nullptr || smoothTarget(smoothDepth_, true, width, height) == nullptr)) {
        diag::warnOnce("smooth edges: no video memory for its targets, so edges stay as they are");
        smooth = false;
    }
    SDL_GPUTexture* depthTexture = smooth ? smoothDepth_.texture
                                          : depthFor(pictureDepth_ != nullptr ? *pictureDepth_ : instancesOnly_ ? portraitDepth_ : windowDepth_, width, height);
    if (depthTexture == nullptr) {
        return false;
    }

    uploadSpriteVertices(cmd, width, height);
    uploadParticleVertices(cmd);
    uploadJoints(cmd);

    Frame f;
    static_cast<FrameView&>(f) = FrameView::make(camera, width, height);
    f.cmd = cmd;
    f.width = width;
    f.height = height;
    f.extras = drawScene_ && !instancesOnly_;
    f.water = f.extras && gpu_->terrainIndexCount > 0 && gpu_->waterIndexCount > 0 && reflectionReady(width, height);

    if (!picturing_ && !instancesOnly_) {
        FramePlan::refreshInstanceBlocks(*this, *this);
    }
    ShadowUniforms shadows = frameShadows(f);

    if (picturePools_ != nullptr) {
        drawPictureCaustics(f, shadows);
    }
    // Kept between frames to reuse their storage.
    thread_local std::vector<Draw> opaque, layers, blended;
    opaque.clear();
    layers.clear();
    blended.clear();
    FramePlan::collectDraws(*this, *this, f, opaque, layers, blended);
    const Draw* pool = f.extras || picturePools_ != nullptr ? FramePlan::poolWater(blended) : nullptr;
    const Draw* sea = f.extras ? FramePlan::skirtSea(blended) : nullptr;
    // A beach sea with the pools' caustics (not in the original game) plays them where no pool does.
    const Draw* caustics = pool != nullptr ? pool : sea != nullptr && sea->material->causticsImage >= 0 ? sea : nullptr;
    if (picturePools_ == nullptr) {
        poolCaustics_ = caustics != nullptr && drawPoolCaustics(f, *caustics, shadows);
        // A picture drawn next draws its own again.
        pictureCausticsScene_ = poolCaustics_ ? 0 : pictureCausticsScene_;
    }
    drawNeighborPoolShadows(f, blended);
    pushShadows(f, shadows);
    if (f.water) {
        drawReflection(f);
    }
    drawWaterMirrors(f, pool, sea, blended);
    // Mirror images only with the Reflections option on, as in the game. A lot picture's mirrors show
    // grey (see scene::kMirrorPictureGrey).
    shownGlasses_.clear();
    if (f.extras && reflections_ && !picturing_ && picturePools_ == nullptr && single_.mirror != nullptr) {
        drawMirrorImages(f, {opaque, layers});
    }

    // Bounce light is darkened in corners even with the Ambient Occlusion option off.
    if (f.extras && bounceOcclusion_ != (occlusionStrength_ <= 0 && shadows_.litGround != nullptr)) {
        bounceOcclusion_ = !bounceOcclusion_;
        syncOcclusionPipelines();
    }
    const bool occluded = f.extras && !camera.cutsFar && occlusionReady(width, height);
    thread_local std::vector<DrawUniforms> opaqueUniforms;
    thread_local std::vector<RepeatedDraw> repeated;
    prepareOpaque(f, opaque, opaqueUniforms, repeated);
    if (camera.cutsFar) {
        repeated.clear();  // Surfaces drawn in runs have no pipelines that cut.
    }
    const bool overDepth = occluded && drawOcclusionPasses(f, opaque, opaqueUniforms, repeated, shadows, smooth);

    // The filming cheats need a depth texture for the UI's pass, which the smooth-edge one can't be.
    SDL_GPUTexture* const uiDepth = f.extras && !picturing_ && !camera.cutsFar && filmReady(width, height) ? depthFor(windowDepth_, width, height) : nullptr;
    const bool film = uiDepth != nullptr;
    const bool censored = f.extras && !picturing_ && collectCensor(f, {0, 0, static_cast<int>(width), static_cast<int>(height), 0});
    drawMainPass(f, film ? film_.scene : target, depthTexture, camera, {opaque, layers, blended, opaqueUniforms, repeated}, shadows,
                 {smooth, occluded, overDepth, kDepthRepeats && smooth && (lampsSeen_ || sunSeen_), film, censored});
    if (film) {
        drawFilm(cmd, target);
        drawSpritesOver(f, target, uiDepth);
    }
    return true;
}

// The frame's shadow data, which stays with the command buffer for every scene draw after it.
ShadowUniforms SdlGpuRenderer::frameShadows(Frame& f) {
    if (f.extras) {
        updateObjectShadows(f);
        updateLitGround(f);
        updateSimBalls(f);
    }
    ShadowUniforms sun{};
    sunSeen_ = f.extras && !picturing_ && drawSunMap(f, sun);
    lampValues_ = {};
    simLampValues_ = {};
    lampsSeen_ = f.extras && !picturing_ && drawLampMap(f, lampValues_);
    ShadowUniforms shadows = FramePlan::shadowUniforms(*this, f.extras ? drawShadows(f) : 0);
    if (f.extras) {
        std::copy(objectGridArea_.begin(), objectGridArea_.end(), shadows.objectGrid);
        std::copy(objectFloorsArea_.begin(), objectFloorsArea_.begin() + 12, &shadows.objectFloorsToLot[0][0]);
        std::copy(objectFloorsArea_.begin() + 12, objectFloorsArea_.end(), shadows.objectFloors);
        std::copy(litGroundArea_.begin(), litGroundArea_.begin() + 12, &shadows.litGroundToLot[0][0]);
        std::copy(litGroundArea_.begin() + 12, litGroundArea_.end(), &shadows.litGround[0][0]);
    }
    if (sunSeen_) {
        std::copy(std::begin(sun.sunMap), std::end(sun.sunMap), shadows.sunMap);
        std::copy(std::begin(sun.sunMapToSun), std::end(sun.sunMapToSun), shadows.sunMapToSun);
        std::copy(std::begin(sun.sunMapSize), std::end(sun.sunMapSize), shadows.sunMapSize);
        std::fill(std::begin(shadows.objectGrid), std::end(shadows.objectGrid), 0.0f);
    }
    // A picture of some instances stands apart from the neighborhood, so its water doesn't darken or haze them.
    if (gpu_ && gpu_->terrainVertices && !instancesOnly_) {
        std::copy(gpu_->underwater.begin(), gpu_->underwater.end(), shadows.underwater);
        shadows.seaLevel[0] = gpu_->seaLevel;
        shadows.seaLevel[1] = gpu_->seaCover ? gpu_->seaCoverSize[0] : 0;
        shadows.seaLevel[2] = gpu_->seaCover ? gpu_->seaCoverSize[1] : 0;
        shadows.seaLevel[3] = gpu_->seaLight;
        shadows.seaTile[0] = gpu_->seaTile;
        for (std::size_t r = 0; r < kUnderwaterRows; ++r) {
            std::copy(gpu_->underwaterRows[r].begin(), gpu_->underwaterRows[r].end(), shadows.underwaterGradient[r]);
        }
    }
    return shadows;
}

// A picture's pools light floors and walls with their caustics even when the shot doesn't show the
// water, as the game's bake does. The caustics need only the water's instance and material.
void SdlGpuRenderer::drawPictureCaustics(const Frame& f, ShadowUniforms& shadows) {
    poolCaustics_ = false;
    const auto& meshes = gpu_->meshes;
    for (std::size_t i = 0; i < instances_.size() && i < picturePools_->size() && !poolCaustics_; ++i) {
        const auto& instance = instances_[i];
        if (!instance.poolWater || !(*picturePools_)[i] || instance.mesh < 0 || static_cast<std::size_t>(instance.mesh) >= meshes.size()) {
            continue;
        }
        for (const auto& primitive : meshes[static_cast<std::size_t>(instance.mesh)].primitives) {
            if (primitive.material >= 0 && static_cast<std::size_t>(primitive.material) < materials_.size() &&
                materials_[static_cast<std::size_t>(primitive.material)].poolSurface) {
                const Draw water{&primitive, &instance, &materials_[static_cast<std::size_t>(primitive.material)], 0, 0, 1};
                poolCaustics_ = drawPoolCaustics(f, water, shadows, pictureCausticsScene_ != pictureScene_);
                pictureCausticsScene_ = poolCaustics_ ? pictureScene_ : pictureCausticsScene_;
                break;
            }
        }
    }
}

// The mirror images the pools' water and the beach sea show, drawn before the main view.
void SdlGpuRenderer::drawWaterMirrors(const Frame& f, const Draw* pool, const Draw* sea, const std::vector<Draw>& blended) {
    poolReflected_ = false;
    if (pool != nullptr && single_.pool != nullptr && mirrorReady(poolReflection_, f.width, f.height)) {
        const float mirrorHeight = pool->instance->transform.m[11] + pool->primitive->low[2] - kPoolMirrorDrop;
        if (picturePools_ != nullptr) {
            // A picture's mirror image shows the sky and the lot with its walls up over the whole
            // view, as the game's bake draws it.
            auto shown = std::exchange(visible_, *picturePools_);
            drawMirror(f, {0, 0, 1, -mirrorHeight}, pool->instance->poolMirrorKeep, poolReflection_, Mirrored::Pool, {-1, 1, -1, 1});
            visible_ = std::move(shown);
        } else if (reflections_) {
            drawMirror(f, {0, 0, 1, -mirrorHeight}, pool->instance->poolMirrorKeep, poolReflection_, Mirrored::Pool,
                       poolMirrorArea(f, blended, f.width, f.height));
        } else {
            clearMirror(f, poolReflection_);
        }
        poolReflected_ = true;
    }
    // The beach sea's mirror image, at the sea's own height. The game redraws it only when the
    // camera moves, which shows the same picture.
    seaReflected_ = false;
    // A neighborhood's pool-style sea (not in the original game) shows the water sheet's reflection.
    const bool hoodSea = gpu_ && gpu_->poolStyleSea;
    seaFromWater_ = hoodSea && f.water && openWaterReflects() && sea != nullptr && single_.sea != nullptr;
    seaReflected_ = seaFromWater_;
    if (!hoodSea && openWaterReflects() && seaReflections_ && sea != nullptr && single_.sea != nullptr && mirrorReady(seaReflection_, f.width, f.height)) {
        if (const auto area = seaMirrorArea(f, blended, f.width, f.height)) {
            drawMirror(f, {0, 0, 1, -(sea->instance->transform.m[11] + sea->primitive->low[2])}, 0, seaReflection_, Mirrored::Sea, *area);
        }
        seaReflected_ = true;
    }
}

void SdlGpuRenderer::prepareOpaque(const Frame& f, const std::vector<Draw>& opaque, std::vector<DrawUniforms>& uniforms,
                                   std::vector<RepeatedDraw>& repeated) {
    uniforms.clear();
    uniforms.reserve(opaque.size());
    for (const Draw& d : opaque) {
        uniforms.push_back(FramePlan::uniformsFor(*this, *this, f, d, 0));
    }
    repeated.clear();
    // Lot pictures blend with the game's alpha, whose pipelines draw one place at a time.
    if (!f.extras || picturing_ || gameAlpha_) {
        return;
    }
    thread_local std::vector<Place> places;
    FramePlan::repeatedDraws(opaque, uniforms, repeated, places);
    if (!uploadPlaces(f.cmd, places)) {
        repeated.clear();
    }
}

void SdlGpuRenderer::bindPlaces(SDL_GPURenderPass* pass, const RepeatedDraw& repeated) {
    const SDL_GPUBufferBinding places{placeBuffer_, static_cast<Uint32>(repeated.place * sizeof(Place))};
    SDL_BindGPUVertexBuffers(pass, 2, &places, 1);
}

// Occlusion's depth pass and its blur, and the objects' bounce light after it. True when the main
// view can start from that pass's depth.
bool SdlGpuRenderer::drawOcclusionPasses(const Frame& f, const std::vector<Draw>& opaque, const std::vector<DrawUniforms>& opaqueUniforms,
                                         const std::vector<RepeatedDraw>& repeated, ShadowUniforms& shadows, bool smooth) {
    drawOcclusion(f, opaque, opaqueUniforms, repeated);
    occlusionBound_ = occlusion_.blurred;
    if (drawObjectBounce(f)) {
        occlusionBound_ = occlusion_.bounceView;
        shadows.ambientOcclusion[2] = 1;
    }
    // With one sample the main view starts from occlusion's depth. That needs every opaque surface to
    // leave the same pixels as in the main view, which water, the ground cut away under neighbors'
    // houses and deep snow open round the cursor don't.
    const bool overDepth = kDepthRepeats && !smooth && !picturing_ && pictureDepth_ == nullptr && shadows.neighborGrounds[0] == 0 &&
                std::none_of(opaque.begin(), opaque.end(), [this](const Draw& d) {
                    return (d.material && (d.material->pondWater || d.material->poolSurface || d.material->skirtSea)) ||
                           (snowCursor_ && d.instance->snow.byCursor == scene::SnowCover::ByCursor::Solid);
                });
    shadows.ambientOcclusion[occlusionStrength_ > 0 ? 0 : 1] = 1;
    pushShadows(f, shadows);
    return overDepth;
}

// The main view: the sky, the opaque surfaces, the neighborhood's ground, the layered and blended
// surfaces, and the UI's sprites over them.
void SdlGpuRenderer::drawMainPass(Frame& f, SDL_GPUTexture* target, SDL_GPUTexture* depthTexture, const Camera& camera, const FrameLists& lists,
                                  ShadowUniforms& shadows, const MainPass& how) {
    SDL_GPUColorTargetInfo color{};
    SDL_GPUTexture* const drawn = how.censored ? censorScene_.texture : target;
    color.texture = how.smooth ? smoothColor_.texture : drawn;
    color.resolve_texture = how.smooth ? drawn : nullptr;
    color.clear_color = instancesOnly_ ? SDL_FColor{0, 0, 0, 0} : SDL_FColor{clear_[0], clear_[1], clear_[2], 1.0f};
    color.load_op = SDL_GPU_LOADOP_CLEAR;
    color.store_op = !how.smooth ? SDL_GPU_STOREOP_STORE : how.censored ? SDL_GPU_STOREOP_RESOLVE_AND_STORE : SDL_GPU_STOREOP_RESOLVE;
    SDL_GPUDepthStencilTargetInfo depth{};
    depth.texture = how.overDepth ? occlusion_.depth : depthTexture;
    depth.clear_depth = 0;
    depth.load_op = how.overDepth ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_CLEAR;
    // The main view's depth stays in its buffer after the pass, for tools that read it, such as ReShade.
    depth.store_op = instancesOnly_ ? SDL_GPU_STOREOP_DONT_CARE : SDL_GPU_STOREOP_STORE;
    depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    drawing_ = how.smooth ? &smooth_ : picturing_ || gameAlpha_ ? &picture_ : &single_;
    f.pass = SDL_BeginGPURenderPass(f.cmd, &color, 1, &depth);
    // The sky behind everything, as the game's skybox screen effects draw it: a lot's own, or in the
    // neighborhood the sky its sky effect gives, which its water reflects too.
    SDL_GPUTexture* const sky = gpu_->skybox != nullptr ? gpu_->skybox : gpu_->terrainIndexCount > 0 ? gpu_->skyCube : nullptr;
    if (f.extras && sky != nullptr && camera.orthographic[1] <= camera.orthographic[0]) {
        drawSky(f, f.pass, sky, skyCamera(f, 1));
    }

    if (how.depthFirst) {
        drawDepth(f, f.pass, lists.opaque, lists.opaqueUniforms, lists.repeated, smooth_.depthFirst[0], smooth_.depthFirst[1], true);
    }
    drawList(f, lists.opaque, 0, lists.opaqueUniforms, how.overDepth || how.depthFirst, lists.repeated);
    if (f.extras && gpu_->terrainVertices) {
        if (gpu_->terrainIndexCount > 0) {
            drawTerrain(f, f.pass, f.viewProjection, false);
        }
        drawImposters(f.cmd, f.pass, f.viewProjection, ImposterLayer::Ground, camera.cutsFar);
        if (gpu_->roadIndexCount > 0) {
            drawRoads(f);
        }
        drawImposters(f.cmd, f.pass, f.viewProjection, ImposterLayer::Building, camera.cutsFar);
    }
    drawList(f, lists.layers, 1);
    // What is blended over the surfaces wasn't in the occlusion's depth pass.
    if (how.occluded) {
        shadows.ambientOcclusion[0] = shadows.ambientOcclusion[1] = shadows.ambientOcclusion[2] = 0;
        pushShadows(f, shadows);
    }
    std::size_t under = 0;
    if (f.water && !(gpu_ && gpu_->poolStyleSea)) {
        under = FramePlan::endOfLayer(lists.blended, 0, -1);
        drawList(f, std::span(lists.blended).first(under), 1);
        drawWater(f);
    }
    const auto over = std::span<const Draw>(lists.blended).subspan(under);
    if (f.extras) {
        drawBlended(f, over);
    } else {
        drawList(f, over, 1);
    }
    if (how.censored) {
        SDL_EndGPURenderPass(f.pass);
        drawCensored(f, target, depth.texture, how);
        return;
    }
    if (!how.film && !instancesOnly_ && spritesReady()) {
        drawSprites(f);
    }
    SDL_EndGPURenderPass(f.pass);
}

// Makes the water's reflection textures at the size drawn at. False when they couldn't be made (out of
// video memory), to be tried again next frame.
bool SdlGpuRenderer::reflectionReady(unsigned width, unsigned height) {
    return sizedPair(device_, SDL_GetGPUSwapchainTextureFormat(device_, window_), reflection_, reflectionDepth_, reflectionWidth_, reflectionHeight_, width, height);
}

// The neighborhood water's reflection. With the Reflections option off the game's water shows only
// the sky.
void SdlGpuRenderer::drawReflection(const Frame& f) {
    const MirrorTarget target{reflection_, reflectionDepth_, reflectionWidth_, reflectionHeight_};
    if (openWaterReflects()) {
        drawMirror(f, {0, 0, 1, -gpu_->waterLevel}, 0, target, Mirrored::Neighborhood, {-1, 1, -1, 1});
        return;
    }
    SDL_GPUColorTargetInfo color{};
    color.texture = reflection_;
    color.load_op = SDL_GPU_LOADOP_CLEAR;
    color.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPUDepthStencilTargetInfo depth{};
    depth.texture = reflectionDepth_;
    depth.clear_depth = 0;
    depth.load_op = SDL_GPU_LOADOP_CLEAR;
    depth.store_op = SDL_GPU_STOREOP_DONT_CARE;
    depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    SDL_GPURenderPass* mirror = SDL_BeginGPURenderPass(f.cmd, &color, 1, &depth);
    drawSky(f, mirror, gpu_->skyCube, mirroredSkyCamera(f));
    SDL_EndGPURenderPass(mirror);
}

// Makes a mirror image's textures at the size drawn at.
bool SdlGpuRenderer::mirrorReady(MirrorTarget& target, unsigned width, unsigned height) {
    return sizedPair(device_, SDL_GetGPUSwapchainTextureFormat(device_, window_), target.color, target.depth, target.width, target.height, width, height);
}

// A mirror image with nothing in it, for water with the Reflections option off.
void SdlGpuRenderer::clearMirror(const Frame& f, const MirrorTarget& target) {
    SDL_GPUColorTargetInfo color{};
    color.texture = target.color;
    color.load_op = SDL_GPU_LOADOP_CLEAR;
    color.store_op = SDL_GPU_STOREOP_STORE;
    SDL_EndGPURenderPass(SDL_BeginGPURenderPass(f.cmd, &color, 1, nullptr));
}

// Draws the scene mirrored in water, the sky and what lies above `plane`, as the game's reflections do.
// A pool's leaves out the pools' and ponds' water. The beach sea's shows only the skirt's ground and
// sand, the lot's terrain and the neighborhood's plants (see scene::Instance::seaReflected). The
// neighborhood water's shows terrain, roads, plants, decorations, bridges and effects. A mirror's
// glass shows the lot without the mirrors themselves, as the game marks out only the one glass. None
// shows lot imposters. Only `area` is drawn (see poolMirrorArea).
void SdlGpuRenderer::drawMirror(const Frame& f, const std::array<float, 4>& plane, float keepBelow, const MirrorTarget& target, Mirrored what,
                                const std::array<float, 4>& area, bool clear) {
    const Vec3 normal{plane[0], plane[1], plane[2]};
    const auto across = [&](const Vec3& p) { return sub(p, scale(normal, 2 * (dot(normal, p) + plane[3]))); };
    Camera mirrored = *f.camera;
    mirrored.eye = across(f.camera->eye);
    mirrored.target = across(f.camera->target);
    mirrored.up = sub(f.camera->up, scale(normal, 2 * dot(normal, f.camera->up)));
    Frame r = f;
    r.camera = &mirrored;
    r.viewProjection = planeMirror(f.viewProjection, plane, keepBelow);
    r.depthClip = true;

    thread_local std::vector<Draw> opaque, layers, blended;
    opaque.clear();
    layers.clear();
    blended.clear();
    Frame culled = r;
    culled.viewProjection = narrowedTo(r.viewProjection, area);
    FramePlan::collectDraws(*this, *this, culled, opaque, layers, blended);
    for (auto* list : {&opaque, &layers, &blended}) {
        if (what == Mirrored::Glass) {
            // The water surfaces are drawn their own ways, which don't clip at the glass.
            std::erase_if(*list, [](const Draw& d) {
                return d.instance->noReflection || d.instance->poolWater || (d.material && (d.material->mirror || d.material->pondWater || d.material->poolSurface || d.material->skirtSea));
            });
        } else if (what != Mirrored::Pool) {
            std::erase_if(*list, [](const Draw& d) { return !d.instance->seaReflected; });
        } else {
            // The Buy and Build grids show on the water, not in it.
            std::erase_if(*list, [](const Draw& d) {
                const auto part = d.instance->part;
                return d.instance->noReflection || d.instance->poolWater || (d.material && d.material->pondWater) || part == scene::Part::Grid ||
                       part == scene::Part::UpperGrid || part == scene::Part::ActiveGrid;
            });
        }
    }

    SDL_GPUColorTargetInfo color{};
    color.texture = target.color;
    color.clear_color = SDL_FColor{0, 0, 0, 1};
    color.load_op = clear ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
    color.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPUDepthStencilTargetInfo depth{};
    depth.texture = target.depth;
    depth.clear_depth = 0;
    depth.load_op = SDL_GPU_LOADOP_CLEAR;
    const bool censored = what == Mirrored::Glass && !censorBoxes_.empty();
    depth.store_op = censored ? SDL_GPU_STOREOP_STORE : SDL_GPU_STOREOP_DONT_CARE;
    depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    r.pass = SDL_BeginGPURenderPass(f.cmd, &color, 1, &depth);
    // Clip space y runs up, the target's rows down.
    const auto pixel = [](float at, unsigned size) { return std::clamp(static_cast<int>((at + 1) / 2 * static_cast<float>(size)), 0, static_cast<int>(size)); };
    const int left = pixel(area[0], f.width), right = pixel(area[1], f.width) + 1, top = static_cast<int>(f.height) - pixel(area[3], f.height) - 1,
              bottom = static_cast<int>(f.height) - pixel(area[2], f.height);
    const SDL_Rect scissor{std::max(left, 0), std::max(top, 0), std::min(right, static_cast<int>(f.width)) - std::max(left, 0),
                           std::min(bottom, static_cast<int>(f.height)) - std::max(top, 0)};
    SDL_SetGPUScissor(r.pass, &scissor);
    // A lot's show its own sky (the game's $skyboxCubeMap in lot view), the neighborhood's its sky cube.
    SDL_GPUTexture* sky = what == Mirrored::Neighborhood ? gpu_->skyCube : gpu_->skybox;
    if (sky != nullptr) {
        drawSky(r, r.pass, sky, mirroredSkyCamera(f, plane));
    }
    drawList(r, opaque, 0);
    if (what == Mirrored::Neighborhood) {
        drawTerrain(r, r.pass, r.viewProjection, true);
        if (gpu_->roadIndexCount > 0) {
            drawRoads(r);
        }
    }
    drawList(r, layers, 1);
    if (what == Mirrored::Neighborhood) {
        drawBlended(r, blended);
    } else {
        drawList(r, blended, 1);
    }
    SDL_EndGPURenderPass(r.pass);
    if (censored) {
        censorMirror(r, target, {scissor.x, scissor.y, scissor.x + scissor.w, scissor.y + scissor.h, 0});
    }
}

void SdlGpuRenderer::drawMirrorImages(const Frame& f, std::initializer_list<std::span<const Draw>> lists) {
    thread_local std::vector<const Draw*> glasses;
    thread_local std::vector<MirrorGlass> inView;
    thread_local std::vector<int> glassImage;
    glasses.clear();
    inView.clear();
    for (const auto& list : lists) {
        for (const Draw& d : list) {
            if (const auto glass = mirrorGlass(f, d, FramePlan::glassPlace(*this, d), f.width, f.height)) {
                glasses.push_back(&d);
                inView.push_back(*glass);
            }
        }
    }
    if (glasses.empty()) {
        return;
    }
    const auto images = planMirrors(inView, kMirrorTargets, glassImage);
    std::array<bool, kMirrorTargets> cleared{};
    std::array<bool, kMirrorTargets> ready{};
    for (int t = 0; t < kMirrorTargets; ++t) {
        ready[static_cast<std::size_t>(t)] = std::any_of(images.begin(), images.end(), [t](const MirrorImage& m) { return m.target == t; }) &&
                                             mirrorReady(mirrorTargets_[static_cast<std::size_t>(t)], f.width, f.height);
    }
    for (const MirrorImage& image : images) {
        const auto t = static_cast<std::size_t>(image.target);
        if (image.target < 0 || !ready[t]) {
            continue;
        }
        drawMirror(f, image.plane, 0, mirrorTargets_[t], Mirrored::Glass, image.area, !cleared[t]);
        cleared[t] = true;
    }
    for (std::size_t i = 0; i < glasses.size(); ++i) {
        const int image = glassImage[i];
        if (image >= 0 && ready[static_cast<std::size_t>(images[static_cast<std::size_t>(image)].target)]) {
            shownGlasses_.push_back({glasses[i]->primitive, glasses[i]->instance, images[static_cast<std::size_t>(image)].target});
        }
    }
}

// Each stream is bound where the primitive's own part starts, so draws give no first vertex.
void SdlGpuRenderer::bindVertices(SDL_GPURenderPass* pass, const MeshBuffers& buffers, const GpuPrimitive& p, bool skinned) {
    const SDL_GPUBufferBinding streams[3] = {
        {buffers.vertices, p.firstVertex * kGpuVertexBytes}, {buffers.extras, p.firstExtra * kGpuExtraBytes}, {buffers.skin, p.firstSkin}};
    SDL_BindGPUVertexBuffers(pass, 0, streams, skinned ? 3 : 2);
}

// A mirror's glass over its mirror image (see mirror.frag.hlsl).
void SdlGpuRenderer::drawMirrorGlass(const Frame& f, const Draw& d, int target) {
    const MeshBuffers& buffers = gpu_->meshBuffers[d.primitive->buffers];
    const MirrorUniforms u = FramePlan::mirrorUniformsFor(f, FramePlan::glassPlace(*this, d));
    SDL_BindGPUGraphicsPipeline(f.pass, drawing_->mirror);
    SDL_PushGPUVertexUniformData(f.cmd, 0, &u, sizeof(u));
    const SDL_GPUTextureSamplerBinding image{mirrorTargets_[static_cast<std::size_t>(target)].color, clampedSampler_};
    SDL_BindGPUFragmentSamplers(f.pass, 0, &image, 1);
    const auto& p = *d.primitive;
    bindVertices(f.pass, buffers, p, false);
    SDL_DrawGPUIndexedPrimitives(f.pass, p.count, 1, p.firstIndex, 0, 0);
}

bool SdlGpuRenderer::drawPoolCaustics(const Frame& f, const Draw& pool, ShadowUniforms& shadows, bool passes) {
    const int flipbook = pool.material->causticsImage;
    if (!objectLighting_ || objectLighting_->lights.empty() || flipbook < 0 || !hasImage(flipbook)) {
        return false;
    }
    const auto& t = pool.instance->transform.m;
    const std::array<float, 12> place{t[0], t[1], t[2], t[3], t[4], t[5], t[6], t[7], t[8], t[9], t[10], t[11]};
    const Vec3 toSun = normalize(objectLighting_->lights.front().direction);
    const PoolLight light = poolLight(place, pool.instance->poolBox, toSun);
    if (!passes) {
        std::copy(light.texture.m.begin(), light.texture.m.end(), shadows.poolShadow);
        std::copy(light.toLot.m.begin(), light.toLot.m.end(), shadows.toLot);
        std::copy(toSun.begin(), toSun.end(), shadows.poolSun);
        shadows.poolSun[3] = time_;
        return true;
    }

    // The tile: this frame of the flipbook, at the time of day's brightness.
    SDL_GPUColorTargetInfo tile{};
    tile.texture = causticsTile_;
    tile.load_op = SDL_GPU_LOADOP_DONT_CARE;
    tile.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(f.cmd, &tile, 1, nullptr);
    SDL_BindGPUGraphicsPipeline(pass, causticsPipeline_);
    const CausticsUniforms frame = causticsFrame(time_, pool.instance->poolNight);
    SDL_PushGPUFragmentUniformData(f.cmd, 0, &frame, sizeof(frame));
    const SDL_GPUTextureSamplerBinding book{textureFor({TextureRef::Kind::Image, flipbook}), sampler_};
    SDL_BindGPUFragmentSamplers(pass, 0, &book, 1);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
    SDL_GenerateMipmapsForGPUTexture(f.cmd, causticsTile_);

    drawPoolShadow(f, light, poolShadow_);

    std::copy(light.texture.m.begin(), light.texture.m.end(), shadows.poolShadow);
    std::copy(light.toLot.m.begin(), light.toLot.m.end(), shadows.toLot);
    std::copy(toSun.begin(), toSun.end(), shadows.poolSun);
    shadows.poolSun[3] = time_;
    return true;
}

// A pool's shadow map: what the game draws into its pool render target, seen from the sun.
void SdlGpuRenderer::drawPoolShadow(const Frame& f, const PoolLight& light, SDL_GPUTexture* map) {
    thread_local std::vector<Draw> casters;
    casters.clear();
    FramePlan::poolCasters(*this, *this, light.clip, casters);
    SDL_GPUColorTargetInfo color{};
    color.texture = map;
    color.clear_color = SDL_FColor{1, 1, 1, 1};
    color.load_op = SDL_GPU_LOADOP_CLEAR;
    color.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPUDepthStencilTargetInfo depth{};
    depth.texture = poolShadowDepth_;
    depth.clear_depth = 1;
    depth.load_op = SDL_GPU_LOADOP_CLEAR;
    depth.store_op = SDL_GPU_STOREOP_DONT_CARE;
    depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(f.cmd, &color, 1, &depth);
    SDL_GPUGraphicsPipeline* bound = nullptr;
    for (const auto& d : casters) {
        const MeshBuffers& buffers = gpu_->meshBuffers[d.primitive->buffers];
        if (buffers.vertices == nullptr || buffers.indices == nullptr) {
            continue;
        }
        const bool skinned = d.primitive->skinned;
        SDL_GPUGraphicsPipeline* pipeline = skinned ? poolShadowSkinnedPipeline_ : poolShadowPipeline_;
        if (pipeline != bound) {
            SDL_BindGPUGraphicsPipeline(pass, pipeline);
            bound = pipeline;
            if (skinned) {
                SDL_BindGPUVertexStorageBuffers(pass, 0, &jointBuffer_, 1);
            }
        }
        SkinnedUniforms u{};
        std::copy(light.clip.m.begin(), light.clip.m.end(), u.frame.viewProjection);
        const auto& m = d.instance->transform.m;
        const float model[16] = {m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8], m[9], m[10], m[11], 0, 0, 0, 1};
        std::copy(std::begin(model), std::end(model), u.frame.model);
        const auto& p = *d.primitive;
        const SDL_GPUBufferBinding indices{buffers.indices, 0};
        SDL_BindGPUIndexBuffer(pass, &indices, SDL_GPU_INDEXELEMENTSIZE_32BIT);
        if (skinned) {
            u.jointBase = static_cast<std::uint32_t>(jointBase_[static_cast<std::size_t>(d.instance - instances_.data())]);
            u.morphRow = morphRow(static_cast<std::size_t>(d.instance - instances_.data()));
            SDL_PushGPUVertexUniformData(f.cmd, 0, &u, sizeof(u));
            bindSkinStorage(pass, buffers);
        } else {
            SDL_PushGPUVertexUniformData(f.cmd, 0, &u.frame, sizeof(u.frame));
        }
        bindVertices(pass, buffers, p, skinned);
        SDL_DrawGPUIndexedPrimitives(pass, p.count, 1, p.firstIndex, 0, 0);
    }
    SDL_EndGPURenderPass(pass);
}

// Not in the original game, which shows no neighbor's pool in lot view: the nearest of them get shadow
// maps of their own. Each is kept until the sun has moved a little or the scene has changed.
void SdlGpuRenderer::drawNeighborPoolShadows(const Frame& f, const std::vector<Draw>& blended) {
    constexpr std::size_t kMost = 6;
    constexpr float kSameSun = 0.999994f;  // the cosine of a fifth of a degree
    neighborPoolsShown_ = 0;
    if (!poolCaustics_ || !objectLighting_ || objectLighting_->lights.empty()) {
        return;
    }
    const Vec3 toSun = normalize(objectLighting_->lights.front().direction);
    // `blended` runs from the farthest to the nearest.
    for (auto d = blended.rbegin(); d != blended.rend() && neighborPoolsShown_ < kMost; ++d) {
        if (!d->instance->neighborHouse || !d->instance->poolWater || !d->material || !d->material->poolSurface) {
            continue;
        }
        const auto& t = d->instance->transform.m;
        const auto& box = d->instance->poolBox;
        constexpr float kAround = 1;  // the pool's own floor and walls lie within this of its box
        std::array<float, 4> area{};
        for (std::size_t axis = 0; axis < 2; ++axis) {
            const float* row = &t[axis * 4];
            const float a = row[0] * box[0] + row[1] * box[1], b = row[0] * box[3] + row[1] * box[4];
            area[axis] = std::min(a, b) + row[3] - kAround;
            area[axis + 2] = std::max(a, b) + row[3] + kAround;
        }
        const auto shown = neighborPools_.begin() + static_cast<std::ptrdiff_t>(neighborPoolsShown_);
        if (std::any_of(neighborPools_.begin(), shown, [&](const NeighborPool& p) { return p.area == area; })) {
            continue;
        }
        auto pool = std::find_if(shown, neighborPools_.end(), [&](const NeighborPool& p) { return p.area == area; });
        if (pool == neighborPools_.end()) {
            if (neighborPools_.size() < kMost) {
                SDL_GPUTextureCreateInfo info{};
                info.type = SDL_GPU_TEXTURETYPE_2D;
                info.format = SDL_GPU_TEXTUREFORMAT_R32_FLOAT;
                info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
                info.width = info.height = kPoolShadowMap;
                info.layer_count_or_depth = info.num_levels = 1;
                SDL_GPUTexture* map = SDL_CreateGPUTexture(device_, &info);
                if (map == nullptr) {
                    return;
                }
                neighborPools_.push_back({.map = map});
            }
            pool = neighborPools_.end() - 1;
            pool->area = area;
            pool->scene = 0;
        }
        if (pool->scene != geometryScene_ || pool->instances != instances_.size() || dot(pool->toSun, toSun) < kSameSun) {
            const std::array<float, 12> place{t[0], t[1], t[2], t[3], t[4], t[5], t[6], t[7], t[8], t[9], t[10], t[11]};
            pool->light = poolLight(place, box, toSun);
            pool->scene = geometryScene_;
            pool->instances = instances_.size();
            pool->toSun = toSun;
            drawPoolShadow(f, pool->light, pool->map);
        }
        std::iter_swap(neighborPools_.begin() + static_cast<std::ptrdiff_t>(neighborPoolsShown_++), pool);
    }
}

// The neighbor's pool a floor or wall belongs to, null for the played lot's.
const NeighborPool* SdlGpuRenderer::neighborPoolOf(const Draw& d) const {
    if (!d.instance->neighborHouse || !d.material || d.material->caustics == 0 || !d.primitive->hasBox) {
        return nullptr;
    }
    const auto& t = d.instance->transform.m;
    const auto& low = d.primitive->low;
    const auto& high = d.primitive->high;
    std::array<float, 2> mid{};
    for (std::size_t axis = 0; axis < 2; ++axis) {
        mid[axis] = t[axis * 4 + 3];
        for (std::size_t k = 0; k < 3; ++k) {
            mid[axis] += t[axis * 4 + k] * (low[k] + high[k]) / 2;
        }
    }
    for (std::size_t i = 0; i < neighborPoolsShown_; ++i) {
        const auto& area = neighborPools_[i].area;
        if (mid[0] > area[0] && mid[1] > area[1] && mid[0] < area[2] && mid[1] < area[3]) {
            return &neighborPools_[i];
        }
    }
    return nullptr;
}

void SdlGpuRenderer::pushShadows(const Frame& f, const ShadowUniforms& shadows) {
    shadowsPushed_ = shadows;
    SDL_PushGPUFragmentUniformData(f.cmd, 1, &shadows, sizeof(shadows));
    SDL_PushGPUFragmentUniformData(f.cmd, 2, &lampValues_, sizeof(lampValues_));
    SDL_PushGPUFragmentUniformData(f.cmd, 3, &simLampValues_, sizeof(simLampValues_));
}

// A pool's water surface over the pool's reflection (see pool.vert.hlsl).
void SdlGpuRenderer::drawPoolSurface(const Frame& f, const Draw& d) {
    const MeshBuffers& buffers = gpu_->meshBuffers[d.primitive->buffers];
    const PoolUniforms u = FramePlan::poolUniformsFor(*this, f, d);
    SDL_BindGPUGraphicsPipeline(f.pass, drawing_->pool);
    SDL_PushGPUVertexUniformData(f.cmd, 0, &u, sizeof(u));
    const SDL_GPUTextureSamplerBinding samplers[2] = {{poolReflection_.color, clampedSampler_},
                                                      {textureFor({TextureRef::Kind::Image, d.material->normalMap}), sampler_}};
    SDL_BindGPUFragmentSamplers(f.pass, 0, samplers, 2);
    const auto& p = *d.primitive;
    bindVertices(f.pass, buffers, p, false);
    SDL_DrawGPUIndexedPrimitives(f.pass, p.count, 1, p.firstIndex, 0, 0);
}

// A beach lot's sea over its mirror image (see sea.vert.hlsl).
void SdlGpuRenderer::drawSkirtSea(const Frame& f, const Draw& d) {
    const MeshBuffers& buffers = gpu_->meshBuffers[d.primitive->buffers];
    SeaUniforms u = FramePlan::seaUniformsFor(*this, f, d);
    // A neighborhood's pool-style sea (not in the original game) is made a little clearer than lot
    // view's, so its haze shows what lies under it fading with depth, and its mirror image darkened
    // toward a calm grey teal. Its waves still show as its opacity changes with them, and they shift
    // and blur its mirror image as murky ponds drawn like pools do.
    // A lot's pool there (see scene::Material::seaPoolWater) adds no opacity, so its own colour and
    // tiles show through.
    constexpr float kHoodSea[4] = {0.56f, 0.63f, 0.6f, -0.06f};
    // A lot's pool-style sea takes the neighborhood's colour and clearness over its own mirror image.
    if (!seaFromWater_ && d.instance && d.instance->poolWater) {
        std::copy(kHoodSea, kHoodSea + 4, u.scale);
        std::fill(u.tint, u.tint + 3, 0.0f);
    }
    if (seaFromWater_) {
        constexpr float kHoodPool[4] = {0.8f, 1.0f, 1.0f, 0.0f};
        // The lots' ponds a little bluer than the sea, as their imposters' own water under them is green.
        constexpr float kHoodPond[4] = {0.48f, 0.66f, 0.9f, 0.2f};
        const bool pool = d.material && d.material->seaPoolWater;
        const bool pond = !pool && d.instance && d.instance->name == scene::kNeighborhoodPondsName;
        const float* scale = pool ? kHoodPool : pond ? kHoodPond : kHoodSea;
        std::copy(scale, scale + 4, u.scale);
        std::fill(u.tint, u.tint + 3, 0.0f);
        u.time[1] = 1;
    }
    SDL_BindGPUGraphicsPipeline(f.pass, drawing_->sea);
    SDL_PushGPUVertexUniformData(f.cmd, 0, &u, sizeof(u));
    const SDL_GPUTextureSamplerBinding samplers[2] = {{seaFromWater_ ? reflection_ : seaReflection_.color, clampedSampler_},
                                                      {textureFor({TextureRef::Kind::Image, d.material->normalMap}), sampler_}};
    SDL_BindGPUFragmentSamplers(f.pass, 0, samplers, 2);
    const auto& p = *d.primitive;
    bindVertices(f.pass, buffers, p, false);
    SDL_DrawGPUIndexedPrimitives(f.pass, p.count, 1, p.firstIndex, 0, 0);
}

// The water in a lot's ponds (see pond.vert.hlsl).
void SdlGpuRenderer::drawPondWater(const Frame& f, const Draw& d) {
    const MeshBuffers& buffers = gpu_->meshBuffers[d.primitive->buffers];
    const PondUniforms u = FramePlan::pondUniformsFor(*this, f, d);
    // A picture keeps its alpha, so it takes the game's two passes one after the other (see pond.frag.hlsl).
    const bool passes = drawing_ == &picture_;
    const bool ice = d.material->pondIce;
    PondFragmentUniforms forFragment{};
    std::ranges::copy(u.light, forFragment.light);
    std::ranges::copy(u.moonlight, forFragment.moonlight);
    forFragment.light[3] = ice ? (passes ? 5.f : 4.f) : passes ? 2.f : 1.f;
    SDL_BindGPUGraphicsPipeline(f.pass, drawing_->pond);
    SDL_PushGPUVertexUniformData(f.cmd, 0, &u, sizeof(u));
    SDL_PushGPUFragmentUniformData(f.cmd, 0, &forFragment, sizeof(forFragment));
    const scene::Material& m = *d.material;
    const SDL_GPUTextureSamplerBinding samplers[3] = {{textureFor({TextureRef::Kind::EnvCube, m.envCube}), clampedSampler_},
                                                      {textureFor({TextureRef::Kind::Image, m.ripples[0]}), sampler_},
                                                      {textureFor({TextureRef::Kind::Image, m.ripples[1]}), sampler_}};
    SDL_BindGPUFragmentSamplers(f.pass, 0, samplers, 3);
    const auto& p = *d.primitive;
    bindVertices(f.pass, buffers, p, false);
    SDL_DrawGPUIndexedPrimitives(f.pass, p.count, 1, p.firstIndex, 0, 0);
    if (passes && !ice) {
        forFragment.light[3] = 3;
        SDL_PushGPUFragmentUniformData(f.cmd, 0, &forFragment, sizeof(forFragment));
        SDL_DrawGPUIndexedPrimitives(f.pass, p.count, 1, p.firstIndex, 0, 0);
    }
}

// A sky cube map behind everything, looked up by each pixel's ray (see skyCamera).
void SdlGpuRenderer::drawSky(const Frame& f, SDL_GPURenderPass* on, SDL_GPUTexture* cube, const std::array<float, 12>& camera) {
    SDL_BindGPUGraphicsPipeline(on, drawing_->sky);
    SDL_PushGPUFragmentUniformData(f.cmd, 0, camera.data(), sizeof(camera));
    SDL_GPUTextureSamplerBinding skyBinding{cube, sampler_};
    SDL_BindGPUFragmentSamplers(on, 0, &skyBinding, 1);
    SDL_DrawGPUPrimitives(on, 3, 1, 0, 0);
}

void SdlGpuRenderer::drawTerrain(const Frame& f, SDL_GPURenderPass* on, const Mat4& viewProjection, bool reflected) {
    SDL_BindGPUGraphicsPipeline(on, drawing_->terrain);
    SDL_PushGPUVertexUniformData(f.cmd, 0, viewProjection.m.data(), 16 * sizeof(float));
    TerrainUniforms u = gpu_->terrainUniforms;
    if (terrainTiles_ > 0) {
        u.textureRepeat = terrainTiles_;
        u.breakTiling = 1;
    }
    u.reflected = reflected ? 1.0f : 0.0f;
    SDL_PushGPUFragmentUniformData(f.cmd, 0, &u, sizeof(u));
    // The light map wraps: the game's lighting stage sets no addressing, leaving D3D's default.
    SDL_GPUTextureSamplerBinding bindings[5] = {{gpu_->terrainPaints, sampler_},      {gpu_->terrainAlphas, spriteSampler_},
                                                {gpu_->terrainCells, spriteSampler_}, {gpu_->terrainLight, sampler_},
                                                {gpu_->terrainGradient, spriteSampler_}};
    SDL_BindGPUFragmentSamplers(on, 0, bindings, 5);
    SDL_GPUBufferBinding vertices{gpu_->terrainVertices, 0};
    SDL_BindGPUVertexBuffers(on, 0, &vertices, 1);
    SDL_GPUBufferBinding indices{gpu_->terrainIndices, 0};
    SDL_BindGPUIndexBuffer(on, &indices, SDL_GPU_INDEXELEMENTSIZE_32BIT);
    SDL_DrawGPUIndexedPrimitives(on, gpu_->terrainIndexCount, 1, 0, 0, 0);
}

// Draws primitives with the scene pipelines (`blend` 1 for the blending ones).
void SdlGpuRenderer::drawList(const Frame& f, std::span<const Draw> list, int blend, std::span<const DrawUniforms> ready, bool overDepth,
                              std::span<const RepeatedDraw> repeated) {
    // Each binding SDL is given takes new GPU descriptors, so textures and joints are bound only when
    // they change (and again after a pipeline switch).
    SDL_GPUGraphicsPipeline* bound = nullptr;
    std::array<SDL_GPUTextureSamplerBinding, 16> boundSamplers{};
    bool jointsBound = false;
    const MeshBuffers* boundBuffers = nullptr;
    DrawUniforms made;
    auto next = repeated.begin();
    for (std::size_t i = 0, step = 1; i < list.size(); i += step) {
        const RepeatedDraw* const run = next != repeated.end() && next->first == i ? &*next++ : nullptr;
        step = run ? run->count : 1;
        const Draw& d = list[i];
        const MeshBuffers& buffers = gpu_->meshBuffers[d.primitive->buffers];
        if (buffers.vertices == nullptr || buffers.indices == nullptr) {
            continue;
        }
        if (&buffers != boundBuffers) {
            const SDL_GPUBufferBinding indices{buffers.indices, 0};
            SDL_BindGPUIndexBuffer(f.pass, &indices, SDL_GPU_INDEXELEMENTSIZE_32BIT);
            boundBuffers = &buffers;
        }
        const scene::Material* m = d.material;
        if (m && m->pondWater) {
            if (f.pass != nullptr && hasEnvCube(m->envCube) && hasImage(m->ripples[0]) && hasImage(m->ripples[1])) {
                drawPondWater(f, d);
                bound = nullptr;
                boundSamplers = {};
                jointsBound = false;
            }
            continue;
        }
        // Without its mirror image the beach sea is drawn as below, with its sky cube.
        if (m && m->skirtSea && seaReflected_ && f.pass != nullptr && m->normalMap >= 0 && hasImage(m->normalMap)) {
            drawSkirtSea(f, d);
            bound = nullptr;
            boundSamplers = {};
            jointsBound = false;
            continue;
        }
        // A glass showing its mirror image in the main view. Elsewhere it is drawn in its grey.
        if (m && m->mirror && f.pass != nullptr && !f.depthClip && !shownGlasses_.empty()) {
            const auto shown = std::find_if(shownGlasses_.begin(), shownGlasses_.end(),
                                            [&](const ShownGlass& g) { return g.primitive == d.primitive && g.instance == d.instance; });
            if (shown != shownGlasses_.end()) {
                drawMirrorGlass(f, d, shown->target);
                bound = nullptr;
                boundSamplers = {};
                jointsBound = false;
                continue;
            }
        }
        if (m && m->poolSurface) {
            if (poolReflected_ && f.pass != nullptr && m->normalMap >= 0 && hasImage(m->normalMap)) {
                drawPoolSurface(f, d);
                bound = nullptr;
                boundSamplers = {};
                jointsBound = false;
            }
            continue;
        }
        const bool skinned = d.primitive->skinned;
        const bool covered = overDepth && (drawing_ != &smooth_ || ready.empty() || FramePlan::depthFirst(d, ready[i]));
        const int kind = m && m->wireframe                     ? (m->wireframeBehind ? kWireframeBehind : kWireframe)
                         : m && m->depthTestOff && blend         ? kNoDepthTest
                         : m && m->overSurface && blend          ? kOverSurface
                         : covered                               ? kOpaqueOverDepth
                         : blend && FramePlan::addsForLook(d)    ? (m && m->blendedHair ? kAddsWritesDepth : 2)
                         : !blend || !m                          ? blend
                         : m->alpha == scene::AlphaMode::Add ? 2
                         : m->alpha == scene::AlphaMode::Sum ? 3
                         : m->alpha == scene::AlphaMode::Brighten ? kBrighten
                         : m->blendedHair || m->blendWritesDepth ? 4
                                                             : blend;
        const auto& set = f.depthClip || f.camera->cutsFar ? (skinned ? clippedSkinnedPipelines_ : clippedPipelines_) : (skinned ? drawing_->skinnedScene : drawing_->scene);
        SDL_GPUGraphicsPipeline* pipeline = run ? drawing_->repeatedScene[m && m->doubleSided ? 1 : 0][covered ? 1 : 0] : set[m && m->doubleSided ? 1 : 0][kind];
        if (pipeline != bound) {
            SDL_BindGPUGraphicsPipeline(f.pass, pipeline);
            bound = pipeline;
            boundSamplers = {};
            jointsBound = false;
        }
        if (skinned && !jointsBound) {
            SDL_BindGPUVertexStorageBuffers(f.pass, 0, &jointBuffer_, 1);
            jointsBound = true;
        }
        // A glass in the water's reflections and in lot pictures shows the darker grey.
        const bool pictureGlass = m && m->mirror && (f.depthClip || picturing_);
        if (ready.empty() || pictureGlass) {
            made = ready.empty() ? FramePlan::uniformsFor(*this, *this, f, d, blend) : ready[i];
            if (pictureGlass) {
                std::fill_n(made.fragment.color, 3, scene::kMirrorPictureGrey);
            }
        }
        const DrawUniforms& u = ready.empty() || pictureGlass ? made : ready[i];
        std::array<SDL_GPUTextureSamplerBinding, 16> samplers;
        for (std::size_t k = 0; k < u.samplers.size(); ++k) {
            samplers[k] = {textureFor(u.samplers[k].texture), samplerFor(u.samplers[k].sampler)};
        }
        samplers[u.samplers.size()] = {shadowBlurred_, shadowSampler_};
        samplers[u.samplers.size() + 1] = sunSeen_ ? SDL_GPUTextureSamplerBinding{sunMap_.depth, shadowPoint_} : SDL_GPUTextureSamplerBinding{objectPictures_, shadowSampler_};
        samplers[u.samplers.size() + 2] = {objectPlaces_, shadowPoint_};
        samplers[u.samplers.size() + 3] = {objectGrid_, shadowPoint_};
        // Only a pool-style sea, not in the original game, reads the tile's smaller levels.
        samplers[u.samplers.size() + 4] = {causticsTile_, m && m->caustics == 4 ? sampler_ : causticsSampler_};
        const NeighborPool* const pool = neighborPoolOf(d);
        // The lamps' map takes the pools' place on anything without caustics.
        samplers[u.samplers.size() + 5] = {pool ? pool->map : lampsSeen_ && u.fragment.wallMask[3] > 0 ? lampMap_.depth : poolShadow_, shadowPoint_};
        if (pool) {
            ShadowUniforms own = shadowsPushed_;
            std::copy(pool->light.texture.m.begin(), pool->light.texture.m.end(), own.poolShadow);
            std::copy(pool->light.toLot.m.begin(), pool->light.toLot.m.end(), own.toLot);
            SDL_PushGPUFragmentUniformData(f.cmd, 1, &own, sizeof(own));
        }
        samplers[u.samplers.size() + 6] = {occlusionBound_, shadowPoint_};
        samplers[u.samplers.size() + 7] = {objectFloors_, shadowPoint_};
        if (skinned) {
            SDL_PushGPUVertexUniformData(f.cmd, 0, &u.vertex, sizeof(u.vertex));
        } else {
            SDL_PushGPUVertexUniformData(f.cmd, 0, &u.vertex.frame, sizeof(u.vertex.frame));
        }
        SDL_PushGPUFragmentUniformData(f.cmd, 0, &u.fragment, sizeof(u.fragment));
        const auto same = [](const SDL_GPUTextureSamplerBinding& a, const SDL_GPUTextureSamplerBinding& b) {
            return a.texture == b.texture && a.sampler == b.sampler;
        };
        if (!std::equal(samplers.begin(), samplers.end(), boundSamplers.begin(), same)) {
            SDL_BindGPUFragmentSamplers(f.pass, 0, samplers.data(), static_cast<Uint32>(samplers.size()));
            // The sea's cover and the lot's lit ground, or stand-ins the shader leaves unread.
            SDL_GPUBuffer* const storage[2] = {gpu_ && gpu_->seaCover ? gpu_->seaCover : noMorphs_, litGroundBuffer_ ? litGroundBuffer_ : noMorphs_};
            SDL_BindGPUFragmentStorageBuffers(f.pass, 0, storage, 2);
            boundSamplers = samplers;
        }
        const auto& p = *d.primitive;
        bindVertices(f.pass, buffers, p, skinned);
        if (skinned) {
            bindSkinStorage(f.pass, buffers);
        }
        // A cel-shaded outline goes first, under the shape (see scene::CelShade).
        if (m && m->cel && m->cel->outlineWidth > 0 && (kind == 0 || kind == kOpaqueOverDepth)) {
            DrawUniforms outline = u;
            FramePlan::makeCelOutline(outline, *m->cel, f.nearZ);
            SDL_BindGPUGraphicsPipeline(f.pass, set[0][kCelOutline]);
            if (skinned) {
                SDL_PushGPUVertexUniformData(f.cmd, 0, &outline.vertex, sizeof(outline.vertex));
            } else {
                SDL_PushGPUVertexUniformData(f.cmd, 0, &outline.vertex.frame, sizeof(outline.vertex.frame));
            }
            SDL_PushGPUFragmentUniformData(f.cmd, 0, &outline.fragment, sizeof(outline.fragment));
            SDL_DrawGPUIndexedPrimitives(f.pass, d.count(), 1, d.firstIndex(), 0, 0);
            SDL_BindGPUGraphicsPipeline(f.pass, pipeline);
            if (skinned) {
                SDL_PushGPUVertexUniformData(f.cmd, 0, &u.vertex, sizeof(u.vertex));
            } else {
                SDL_PushGPUVertexUniformData(f.cmd, 0, &u.vertex.frame, sizeof(u.vertex.frame));
            }
            SDL_PushGPUFragmentUniformData(f.cmd, 0, &u.fragment, sizeof(u.fragment));
        }
        // Shape-coloured surfaces may first write their depth alone (see FramePlan::writesDepthFirst).
        if (blend == 1 && FramePlan::writesDepthFirst(d)) {
            FragmentUniforms own = u.fragment;
            own.alphaCutoff = FramePlan::depthFirstCutoff(d, u);
            SDL_PushGPUFragmentUniformData(f.cmd, 0, &own, sizeof(own));
            SDL_BindGPUGraphicsPipeline(f.pass, set[m && m->doubleSided ? 1 : 0][kDepthOnly]);
            SDL_DrawGPUIndexedPrimitives(f.pass, d.count(), 1, d.firstIndex(), 0, 0);
            SDL_BindGPUGraphicsPipeline(f.pass, pipeline);
            SDL_PushGPUFragmentUniformData(f.cmd, 0, &u.fragment, sizeof(u.fragment));
        }
        if (run) {
            bindPlaces(f.pass, *run);
        }
        SDL_DrawGPUIndexedPrimitives(f.pass, d.count(), static_cast<Uint32>(step), d.firstIndex(), 0, 0);
        if (pool) {
            SDL_PushGPUFragmentUniformData(f.cmd, 1, &shadowsPushed_, sizeof(shadowsPushed_));
        }
    }
}

// How a particle draws among the other blended surfaces of its layer is not known yet, so they go after them.
void SdlGpuRenderer::drawBlended(const Frame& f, std::span<const Draw> all) {
    std::size_t done = 0;
    for (const ParticleBatch& batch : particleBatches_) {
        const std::size_t end = FramePlan::endOfLayer(all, done, batch.layer);
        drawList(f, all.subspan(done, end - done), 1);
        done = end;
        drawParticles(f, batch);
    }
    drawList(f, all.subspan(done), 1);
}

void SdlGpuRenderer::drawParticles(const Frame& f, const ParticleBatch& batch) {
    const auto drawn = static_cast<std::uint64_t>(batch.firstVertex) + batch.vertices;
    if (particleBuffer_ == nullptr || !hasImage(batch.image) || drawn > particleVertices_.size() || batch.draw >= drawing_->particles.size()) {
        return;
    }
    SDL_BindGPUGraphicsPipeline(f.pass, drawing_->particles[batch.draw]);
    SDL_PushGPUVertexUniformData(f.cmd, 0, f.viewProjection.m.data(), sizeof(f.viewProjection.m));
    const float reference[4] = {FramePlan::particleAlphaReference(batch.draw), 0, 0, 0};
    SDL_PushGPUFragmentUniformData(f.cmd, 0, reference, sizeof(reference));
    const SDL_GPUBufferBinding vertices{particleBuffer_, 0};
    SDL_BindGPUVertexBuffers(f.pass, 0, &vertices, 1);
    const SDL_GPUTextureSamplerBinding binding{textureFor({TextureRef::Kind::Image, batch.image}), samplerFor(SamplerKind::Clamped)};
    SDL_BindGPUFragmentSamplers(f.pass, 0, &binding, 1);
    SDL_DrawGPUPrimitives(f.pass, batch.vertices, 1, batch.firstVertex, 0);
}

std::size_t SdlGpuRenderer::drawShadows(const Frame& f) {
    const auto casters = FramePlan::shadowCasters(*this, *this);
    if (casters.empty()) {
        return 0;
    }
    constexpr float kSide = scene::simshadows::kResolution;
    SDL_GPUColorTargetInfo pictures{};
    pictures.texture = shadowPictures_;
    pictures.clear_color = SDL_FColor{1, 1, 1, 0};
    pictures.load_op = SDL_GPU_LOADOP_CLEAR;
    pictures.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(f.cmd, &pictures, 1, nullptr);
    SDL_GPUGraphicsPipeline* bound = nullptr;
    for (std::size_t c = 0; c < casters.size(); ++c) {
        const SDL_GPUViewport tile{static_cast<float>(c % kShadowTilesAcross) * kSide, static_cast<float>(c / kShadowTilesAcross) * kSide, kSide, kSide, 0, 1};
        SDL_SetGPUViewport(pass, &tile);
        for (const auto& d : casters[c]) {
            const MeshBuffers& buffers = gpu_->meshBuffers[d.primitive->buffers];
            const bool skinned = d.primitive->skinned;
            if (buffers.vertices == nullptr || buffers.indices == nullptr || (skinned && buffers.skin == nullptr)) {
                continue;
            }
            auto* wanted = skinned ? shadowCasterPipeline_ : objectCasterPipeline_;
            if (bound != wanted) {
                bound = wanted;
                SDL_BindGPUGraphicsPipeline(pass, bound);
                if (skinned) {
                    SDL_BindGPUVertexStorageBuffers(pass, 0, &jointBuffer_, 1);
                }
            }
            const SkinnedUniforms u = FramePlan::shadowCasterUniforms(*this, d, c);
            if (skinned) {
                SDL_PushGPUVertexUniformData(f.cmd, 0, &u, sizeof(u));
            } else {
                SDL_PushGPUVertexUniformData(f.cmd, 0, &u.frame, sizeof(u.frame));
            }
            const SDL_GPUBufferBinding indices{buffers.indices, 0};
            SDL_BindGPUIndexBuffer(pass, &indices, SDL_GPU_INDEXELEMENTSIZE_32BIT);
            const auto& p = *d.primitive;
            bindVertices(pass, buffers, p, skinned);
            if (skinned) {
                bindSkinStorage(pass, buffers);
            }
            SDL_DrawGPUIndexedPrimitives(pass, p.count, 1, p.firstIndex, 0, 0);
        }
    }
    SDL_EndGPURenderPass(pass);

    // Only the rows of tiles in use are blurred.
    SDL_GPUColorTargetInfo blurred{};
    blurred.texture = shadowBlurred_;
    blurred.load_op = SDL_GPU_LOADOP_DONT_CARE;
    blurred.store_op = SDL_GPU_STOREOP_STORE;
    pass = SDL_BeginGPURenderPass(f.cmd, &blurred, 1, nullptr);
    const std::size_t rows = (casters.size() + kShadowTilesAcross - 1) / kShadowTilesAcross;
    const SDL_GPUViewport used{0, 0, kSide * kShadowTilesAcross, kSide * static_cast<float>(rows), 0, 1};
    SDL_SetGPUViewport(pass, &used);
    SDL_BindGPUGraphicsPipeline(pass, shadowBlurPipeline_);
    const ShadowBlurUniforms weights = FramePlan::shadowBlurUniforms(*this);
    SDL_PushGPUFragmentUniformData(f.cmd, 0, &weights, sizeof(weights));
    const SDL_GPUTextureSamplerBinding source{shadowPictures_, shadowPoint_};
    SDL_BindGPUFragmentSamplers(pass, 0, &source, 1);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
    return casters.size();
}

bool SdlGpuRenderer::hasImage(int index) const {
    return index >= 0 && static_cast<std::size_t>(index) < gpu_->textures.size() && gpu_->textures[static_cast<std::size_t>(index)] != nullptr;
}

bool SdlGpuRenderer::hasEnvCube(int index) const {
    return index >= 0 && static_cast<std::size_t>(index) < gpu_->envCubes.size() && gpu_->envCubes[static_cast<std::size_t>(index)] != nullptr;
}

bool SdlGpuRenderer::hasFadeFrom(int index) const {
    const auto from = gpu_->fadingFrom.find(index);
    return from != gpu_->fadingFrom.end() && from->second != nullptr;
}

void SdlGpuRenderer::bindSkinStorage(SDL_GPURenderPass* pass, const MeshBuffers& buffers) {
    SDL_GPUBuffer* const storage[2] = {jointBuffer_, buffers.morphs != nullptr ? buffers.morphs : noMorphs_};
    SDL_BindGPUVertexStorageBuffers(pass, 0, storage, 2);
}

bool SdlGpuRenderer::skinReady(std::uint32_t buffers) const {
    return jointBuffer_ != nullptr && gpu_->meshBuffers[buffers].skin != nullptr;
}

SDL_GPUTexture* SdlGpuRenderer::textureFor(const TextureRef& ref) const {
    const auto at = static_cast<std::size_t>(ref.index);
    switch (ref.kind) {
    case TextureRef::Kind::Image:
        return gpu_->textures[at];
    case TextureRef::Kind::BlackCube:
        return gpu_->blackCube;
    case TextureRef::Kind::EnvCube:
        return gpu_->envCubes[at];
    case TextureRef::Kind::FadeFrom:
        return gpu_->fadingFrom.at(ref.index);
    case TextureRef::Kind::White:
        break;
    }
    return gpu_->white;
}

void SdlGpuRenderer::drawRoads(const Frame& f) {
    SDL_BindGPUGraphicsPipeline(f.pass, drawing_->road);
    SDL_PushGPUVertexUniformData(f.cmd, 0, f.viewProjection.m.data(), 16 * sizeof(float));
    const float road[4] = {gpu_->lightMapSize, 0, 0, 0};
    SDL_PushGPUFragmentUniformData(f.cmd, 0, road, sizeof(road));
    SDL_GPUTextureSamplerBinding bindings[2] = {{gpu_->roadTextures, clampedMips_}, {gpu_->terrainLight, sampler_}};
    SDL_BindGPUFragmentSamplers(f.pass, 0, bindings, 2);
    SDL_GPUBufferBinding vertices{gpu_->roadVertices, 0};
    SDL_BindGPUVertexBuffers(f.pass, 0, &vertices, 1);
    SDL_GPUBufferBinding indices{gpu_->roadIndices, 0};
    SDL_BindGPUIndexBuffer(f.pass, &indices, SDL_GPU_INDEXELEMENTSIZE_32BIT);
    SDL_DrawGPUIndexedPrimitives(f.pass, gpu_->roadIndexCount, 1, 0, 0, 0);
}

void SdlGpuRenderer::drawWater(const Frame& f) {
    SDL_BindGPUGraphicsPipeline(f.pass, drawing_->water);
    SDL_PushGPUVertexUniformData(f.cmd, 0, f.viewProjection.m.data(), 16 * sizeof(float));
    WaterUniforms w = gpu_->waterUniforms;
    w.screen[0] = static_cast<float>(f.width);
    w.screen[1] = static_cast<float>(f.height);
    w.time = time_;
    // The game's water material without a reflection: the sky at this tint and strength, unrippled.
    if (!openWaterReflects()) {
        w.tint[0] = 0.4f;
        w.tint[1] = 0.6f;
        w.tint[2] = 0.9f;
        w.tint[3] = 0.6f;
        w.offset = 0;
    }
    SDL_PushGPUFragmentUniformData(f.cmd, 0, &w, sizeof(w));
    SDL_GPUTextureSamplerBinding bindings[2] = {{reflection_, spriteSampler_}, {gpu_->ripples, sampler_}};
    SDL_BindGPUFragmentSamplers(f.pass, 0, bindings, 2);
    SDL_GPUBufferBinding vertices{gpu_->waterVertices, 0};
    SDL_BindGPUVertexBuffers(f.pass, 0, &vertices, 1);
    SDL_GPUBufferBinding indices{gpu_->waterIndices, 0};
    SDL_BindGPUIndexBuffer(f.pass, &indices, SDL_GPU_INDEXELEMENTSIZE_32BIT);
    SDL_DrawGPUIndexedPrimitives(f.pass, gpu_->waterIndexCount, 1, 0, 0, 0);
}

void SdlGpuRenderer::drawSpritesOver(Frame& f, SDL_GPUTexture* target, SDL_GPUTexture* depthTexture) {
    if (!spritesReady()) {
        return;
    }
    SDL_GPUColorTargetInfo color{};
    color.texture = target;
    color.load_op = SDL_GPU_LOADOP_LOAD;
    color.store_op = SDL_GPU_STOREOP_STORE;
    // The sprites don't test depth, but their pipeline is made for a pass that has it.
    SDL_GPUDepthStencilTargetInfo depth{};
    depth.texture = depthTexture;
    depth.load_op = SDL_GPU_LOADOP_LOAD;
    depth.store_op = SDL_GPU_STOREOP_STORE;
    depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    drawing_ = &single_;
    f.pass = SDL_BeginGPURenderPass(f.cmd, &color, 1, &depth);
    drawSprites(f);
    SDL_EndGPURenderPass(f.pass);
}

// The held view, then the sprites in order, one draw per run of the same texture.
void SdlGpuRenderer::drawSprites(const Frame& f) {
    SDL_BindGPUGraphicsPipeline(f.pass, drawing_->sprite);
    const float screen[4] = {static_cast<float>(f.width), static_cast<float>(f.height), 0, 0};
    SDL_PushGPUVertexUniformData(f.cmd, 0, screen, sizeof(screen));
    SDL_GPUBufferBinding vertices{spriteVertices_, 0};
    SDL_BindGPUVertexBuffers(f.pass, 0, &vertices, 1);
    if (holdsView()) {
        const SDL_GPUTextureSamplerBinding view{held_.texture, spriteSampler_};
        SDL_BindGPUFragmentSamplers(f.pass, 0, &view, 1);
        const float picture[4] = {static_cast<float>(held_.width), static_cast<float>(held_.height), 1, -1};
        SDL_PushGPUFragmentUniformData(f.cmd, 0, picture, sizeof(picture));
        SDL_DrawGPUPrimitives(f.pass, 6, 1, static_cast<Uint32>(sprites_.size() * 6), 0);
    }
    for (std::size_t i = 0; i < sprites_.size();) {
        const int t = sprites_[i].texture;
        std::size_t j = i;
        while (j < sprites_.size() && sprites_[j].texture == t && sprites_[j].moving == sprites_[i].moving) {
            ++j;
        }
        if (t == kInsetTexture) {
            if (inset_.picture.texture != nullptr) {
                const SDL_GPUTextureSamplerBinding view{inset_.picture.texture, spriteSampler_};
                SDL_BindGPUFragmentSamplers(f.pass, 0, &view, 1);
                const float picture[4] = {static_cast<float>(inset_.picture.width), static_cast<float>(inset_.picture.height), 1, -1};
                SDL_PushGPUFragmentUniformData(f.cmd, 0, picture, sizeof(picture));
                SDL_DrawGPUPrimitives(f.pass, static_cast<Uint32>((j - i) * 6), 1, static_cast<Uint32>(i * 6), 0);
            }
            i = j;
            continue;
        }
        const bool has = t >= 0 && static_cast<std::size_t>(t) < spriteTextures_.size() && spriteTextures_[static_cast<std::size_t>(t)];
        if (!has && !gpu_->white) {
            i = j;
            continue;
        }
        SDL_GPUTextureSamplerBinding binding{has ? spriteTextures_[static_cast<std::size_t>(t)] : gpu_->white, spriteSampler_};
        SDL_BindGPUFragmentSamplers(f.pass, 0, &binding, 1);
        const auto size = has ? spriteSizes_[static_cast<std::size_t>(t)] : std::array<unsigned, 2>{1, 1};
        const float picture[4] = {static_cast<float>(size[0]), static_cast<float>(size[1]), spriteScale_, sprites_[i].moving ? 1.0f : 0.0f};
        SDL_PushGPUFragmentUniformData(f.cmd, 0, picture, sizeof(picture));
        SDL_DrawGPUPrimitives(f.pass, static_cast<Uint32>((j - i) * 6), 1, static_cast<Uint32>(i * 6), 0);
        i = j;
    }
}

} // namespace ts2::render
