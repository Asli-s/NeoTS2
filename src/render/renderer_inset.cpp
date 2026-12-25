// The second view of the scene, drawn small for the picture-in-picture window (see drawInset).

#include "render/renderer.hpp"
#include "render/renderer_internals.hpp"

#include <SDL3/SDL.h>

#include <optional>
#include <utility>
#include <vector>

namespace ts2::render {

using namespace render_detail;

void SdlGpuRenderer::swapViewTargets() {
    std::swap(windowDepth_, inset_.depth);
    std::swap(smoothColor_, inset_.smoothColor);
    std::swap(smoothDepth_, inset_.smoothDepth);
    std::swap(censorScene_, inset_.censor);
    std::swap(reflection_, inset_.water.color);
    std::swap(reflectionDepth_, inset_.water.depth);
    std::swap(reflectionWidth_, inset_.water.width);
    std::swap(reflectionHeight_, inset_.water.height);
    std::swap(poolReflection_, inset_.pool);
    std::swap(seaReflection_, inset_.sea);
    std::swap(mirrorTargets_, inset_.mirrors);
    std::swap(static_cast<OcclusionTargets&>(occlusion_), inset_.occlusion);
    std::swap(lampMap_.frames, inset_.lampFrames);
}

bool SdlGpuRenderer::drawInset(const Camera& camera, unsigned width, unsigned height) {
    if (deviceLost_ || width == 0 || height == 0 || width > kMaxOffscreen || height > kMaxOffscreen) {
        return false;
    }
    SDL_GPUTexture* target = sized(device_, inset_.picture, SDL_GetGPUSwapchainTextureFormat(device_, window_),
                                   SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER, width, height);
    SDL_GPUCommandBuffer* cmd = target ? SDL_AcquireGPUCommandBuffer(device_) : nullptr;
    if (cmd == nullptr) {
        return false;
    }
    // The UI, the filming cheats and a view being faded from belong to the main view. Everything is
    // put back even if drawing throws.
    struct Own {
        SdlGpuRenderer& r;
        std::vector<Sprite> sprites = std::exchange(r.sprites_, {});
        std::optional<FilmEffects> film = std::exchange(r.filmEffects_, std::nullopt);
        float held = std::exchange(r.heldStrength_, 0.0f);
        explicit Own(SdlGpuRenderer& renderer) : r(renderer) { r.swapViewTargets(); }
        ~Own() {
            r.swapViewTargets();
            r.sprites_ = std::move(sprites);
            r.filmEffects_ = film;
            r.heldStrength_ = held;
        }
    } own(*this);
    const bool drawn = render(cmd, target, width, height, camera);
    return submit(cmd) && drawn;
}

void SdlGpuRenderer::dropInset() {
    const auto drop = [this](SDL_GPUTexture* texture) {
        if (texture) {
            SDL_ReleaseGPUTexture(device_, texture);
        }
    };
    for (const DepthBuffer* buffer : {&inset_.picture, &inset_.depth, &inset_.smoothColor, &inset_.smoothDepth, &inset_.censor}) {
        drop(buffer->texture);
    }
    for (const MirrorTarget* mirror : {&inset_.water, &inset_.pool, &inset_.sea}) {
        drop(mirror->color);
        drop(mirror->depth);
    }
    for (const MirrorTarget& mirror : inset_.mirrors) {
        drop(mirror.color);
        drop(mirror.depth);
    }
    const OcclusionTargets& o = inset_.occlusion;
    for (SDL_GPUTexture* texture : {o.bounceLow, o.bounceView, o.depth, o.normals, o.halfDepth, o.raw, o.soft, o.blurred}) {
        drop(texture);
    }
    inset_ = {};
}

} // namespace ts2::render
