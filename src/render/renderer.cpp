#include "render/gpu_report.hpp"
#include "render/make_renderer.hpp"
#include "render/renderer.hpp"
#include "render/renderer_internals.hpp"

#include "diag/log.hpp"
#include "diag/timing.hpp"
#include "platform/platform.hpp"

#include <SDL3/SDL.h>

#include <format>
#include <stdexcept>
#include <string>

namespace ts2::render {

void SdlGpuRenderer::setWaitForScreen(bool on) {
    // Without waiting, a frame replaces the one not shown yet where the system can do that, which doesn't tear.
    SDL_GPUPresentMode mode = SDL_GPU_PRESENTMODE_VSYNC;
    if (!on && SDL_WindowSupportsGPUPresentMode(device_, window_, SDL_GPU_PRESENTMODE_MAILBOX)) {
        mode = SDL_GPU_PRESENTMODE_MAILBOX;
    } else if (!on && SDL_WindowSupportsGPUPresentMode(device_, window_, SDL_GPU_PRESENTMODE_IMMEDIATE)) {
        mode = SDL_GPU_PRESENTMODE_IMMEDIATE;
    }
    SDL_SetGPUSwapchainParameters(device_, window_, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, mode);
}

double SdlGpuRenderer::screenRefreshRate() const {
    const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window_));
    if (mode == nullptr) {
        return 0;
    }
    if (mode->refresh_rate_denominator > 0) {
        return static_cast<double>(mode->refresh_rate_numerator) / mode->refresh_rate_denominator;
    }
    return mode->refresh_rate;
}

void SdlGpuRenderer::setKeepFrames(bool on) {
    keepFrames_ = on;
    keptShown_ = false;
    if (!on && kept_.texture) {
        SDL_ReleaseGPUTexture(device_, kept_.texture);
        kept_ = {};
    }
}

using namespace render_detail;

SdlGpuRenderer::SdlGpuRenderer(SDL_Window* window, const std::filesystem::path& shaderFolder) : window_(window) {
    const Uint64 started = SDL_GetTicksNS();
    device_ = SDL_CreateGPUDevice(kShaderFormat, debugChecks(), nullptr);
    transferPool_->device = device_;
    if (device_ == nullptr) {
        // SDL's own reason goes to the log only: it means little to players.
        diag::error(std::string("no GPU device: ") + SDL_GetError());
        throw std::runtime_error(std::string("NeoTS2 needs a graphics card and driver that support ") + kGraphicsApi +
                                 ", and none was found.\n\n"
                                 "Update your graphics driver and try again. NeoTS2 can't run over Remote Desktop or in "
                                 "most virtual machines.");
    }
    if (!SDL_ClaimWindowForGPUDevice(device_, window_)) {
        const auto error = sdlError("can't draw to the window");
        SDL_DestroyGPUDevice(device_);
        device_ = nullptr;
        throw error;
    }
    // One frame in flight: each frame waits for the screen before it starts, so frames start an even
    // screen refresh apart. With two, they came in pairs a few milliseconds apart, and Sims posed at
    // those uneven times trembled when shown at the screen's even pace.
    SDL_SetGPUAllowedFramesInFlight(device_, 1);
    const Uint64 deviceMade = SDL_GetTicksNS();
    logGraphicsCards(device_);
    if (const auto data = platform::prefPath("NeoTS2"); !data.empty()) {
        rememberBatchSize(data / "gpu-uploads.txt", device());
    }
    const Uint64 shadersStarted = SDL_GetTicksNS();
    // The destructor doesn't run when the constructor throws, so what was made is released here.
    try {
        create(shaderFolder);
    } catch (...) {
        destroy();
        throw;
    }
    // Some drivers take minutes to prepare the shaders the first time.
    diag::info(std::format("renderer: the GPU device took {:.1f} s and the shaders and pipelines {:.1f} s{}",
                           static_cast<double>(deviceMade - started) / 1e9, static_cast<double>(SDL_GetTicksNS() - shadersStarted) / 1e9,
                           debugChecks() ? ", with the GPU's own checks on" : ""));
}

SdlGpuRenderer::~SdlGpuRenderer() {
    destroy();
}

void SdlGpuRenderer::destroy() {
    if (device_ == nullptr) {
        return;
    }
    release();
    releaseSprites();
    if (uploadFence_) {
        SDL_ReleaseGPUFence(device_, uploadFence_);
        uploadFence_ = nullptr;
    }
    if (spriteVertices_) {
        SDL_ReleaseGPUBuffer(device_, spriteVertices_);
    }
    if (particleBuffer_) {
        SDL_ReleaseGPUBuffer(device_, particleBuffer_);
    }
    if (placeBuffer_) {
        SDL_ReleaseGPUBuffer(device_, placeBuffer_);
    }
    if (censorVertices_) {
        SDL_ReleaseGPUBuffer(device_, censorVertices_);
    }
    for (const StreamUpload* stream : {&jointUpload_, &spriteUpload_, &particleUpload_, &censorUpload_, &placeUpload_, &simBallUpload_}) {
        if (stream->buffer) {
            SDL_ReleaseGPUTransferBuffer(device_, stream->buffer);
        }
    }
    releasePassPipelines(single_);
    releasePassPipelines(smooth_);
    releasePassPipelines(picture_);
    releasePassPipelines(cutImposters_);
    dropInset();
    releaseOcclusion();
    releaseFilm();
    releaseSunMap();
    releaseLampMap();
    for (auto* s : {clampedMips_, pointSampler_, causticsSampler_, clampedSampler_, shadowSampler_, shadowPoint_, smoothNear_, smoothFar_}) {
        if (s) {
            SDL_ReleaseGPUSampler(device_, s);
        }
    }
    for (auto* p : {shadowCasterPipeline_, shadowBlurPipeline_, objectCasterPipeline_, objectBlurPipeline_, causticsPipeline_, poolShadowPipeline_, poolShadowSkinnedPipeline_}) {
        if (p) {
            SDL_ReleaseGPUGraphicsPipeline(device_, p);
        }
    }
    for (const NeighborPool& pool : neighborPools_) {
        SDL_ReleaseGPUTexture(device_, pool.map);
    }
    for (auto* t : {noOcclusion_, reflection_, reflectionDepth_, poolReflection_.color, poolReflection_.depth, seaReflection_.color, seaReflection_.depth, causticsTile_, poolShadow_, poolShadowDepth_, shadowPictures_, shadowBlurred_, objectScratch_, objectPictures_, objectPlaces_, objectGrid_, objectFloors_}) {
        if (t) {
            SDL_ReleaseGPUTexture(device_, t);
        }
    }
    for (auto& target : mirrorTargets_) {
        for (auto* t : {target.color, target.depth}) {
            if (t) {
                SDL_ReleaseGPUTexture(device_, t);
            }
        }
        target = {};
    }
    if (spriteSampler_) {
        SDL_ReleaseGPUSampler(device_, spriteSampler_);
    }
    for (auto* set : {&clippedPipelines_, &clippedSkinnedPipelines_}) {
        for (auto& row : *set) {
            for (auto* p : row) {
                if (p) {
                    SDL_ReleaseGPUGraphicsPipeline(device_, p);
                }
            }
        }
    }
    if (jointBuffer_) {
        SDL_ReleaseGPUBuffer(device_, jointBuffer_);
    }
    for (auto* b : {gridBuffer_, simBallBuffer_, litGroundBuffer_}) {
        if (b) {
            SDL_ReleaseGPUBuffer(device_, b);
        }
    }
    if (noMorphs_) {
        SDL_ReleaseGPUBuffer(device_, noMorphs_);
    }
    if (sampler_) {
        SDL_ReleaseGPUSampler(device_, sampler_);
    }
    for (const DepthBuffer* d : {&windowDepth_, &portraitDepth_, &smoothColor_, &smoothDepth_, &kept_, &held_, &nextHeld_, &censorScene_}) {
        if (d->texture) {
            SDL_ReleaseGPUTexture(device_, d->texture);
        }
    }
    for (auto& [side, square] : pictureTargets_) {
        SDL_ReleaseGPUTexture(device_, square.color);
        SDL_ReleaseGPUTexture(device_, square.depth.texture);
    }
    pictureTargets_.clear();
    transferPool_->releaseAll(true);
    SDL_ReleaseWindowFromGPUDevice(device_, window_);
    SDL_DestroyGPUDevice(device_);
    device_ = nullptr;
}

std::string SdlGpuRenderer::backend() const {
    const char* name = SDL_GetGPUDeviceDriver(device_);
    return name ? name : "";
}

std::string SdlGpuRenderer::device() const {
    const SDL_PropertiesID properties = SDL_GetGPUDeviceProperties(device_);
    const char* name = SDL_GetStringProperty(properties, SDL_PROP_GPU_DEVICE_NAME_STRING, "unknown card");
    const char* driver = SDL_GetStringProperty(properties, SDL_PROP_GPU_DEVICE_DRIVER_VERSION_STRING, "unknown");
    return std::format("{}, driver {} ({})", name, driver, backend());
}

void SdlGpuRenderer::benchmark(const Camera& camera, unsigned width, unsigned height, int frames) {
    if (width == 0 || height == 0 || width > kMaxOffscreen || height > kMaxOffscreen) {
        return;
    }
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GetGPUSwapchainTextureFormat(device_, window_);
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    info.width = width;
    info.height = height;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    SDL_GPUTexture* target = SDL_CreateGPUTexture(device_, &info);
    if (target == nullptr) {
        return;
    }
    const bool wasOn = diag::timingsOn();
    // The first frames warm caches up and aren't counted.
    for (int f = -10; f < frames; ++f) {
        diag::setTimings(f >= 0);
        diag::Timer timer("gpu frame");
        SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
        if (cmd == nullptr) {
            break;
        }
        if (!render(cmd, target, width, height, camera)) {
            SDL_CancelGPUCommandBuffer(cmd);
            break;
        }
        if (SDL_GPUFence* fence = submitWithFence(cmd)) {
            const bool done = waitForFence(device_, fence);
            SDL_ReleaseGPUFence(device_, fence);
            if (!done) {
                break;
            }
        }
    }
    diag::setTimings(wasOn);
    SDL_ReleaseGPUTexture(device_, target);
}

void SdlGpuRenderer::release() {
    gpu_->release(device_);
}

void SdlGpuRenderer::noteFrame(bool worked) {
    // A device that has gone away fails every frame from then on. A run of failures this long, about
    // half a second of frames, is taken as that, while a single failure is a lost frame.
    constexpr int kMostFailedFrames = 30;
    if (worked) {
        failedFrames_ = 0;
        return;
    }
    if (++failedFrames_ >= kMostFailedFrames && !deviceLost_) {
        deviceLost_ = true;
        diag::error(std::format("renderer: the graphics device stopped taking work after {} failed frames in a row: {}", failedFrames_, SDL_GetError()));
    }
}

bool SdlGpuRenderer::submit(SDL_GPUCommandBuffer* cmd) const {
    if (SDL_SubmitGPUCommandBuffer(cmd)) {
        return true;
    }
    diag::warnOnce(std::string("renderer: commands couldn't be submitted: ") + SDL_GetError());
    return false;
}

SDL_GPUFence* SdlGpuRenderer::submitWithFence(SDL_GPUCommandBuffer* cmd) const {
    SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    if (fence == nullptr) {
        diag::warnOnce(std::string("renderer: commands couldn't be submitted: ") + SDL_GetError());
    }
    return fence;
}

} // namespace ts2::render
