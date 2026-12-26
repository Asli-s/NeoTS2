// The game's filming cheats: bloom, vignette, letterBox and filmGrain. The view is drawn into a texture of its
// own, the effects into the frame from there, and the UI over them, so it stays sharp.

#include "render/film_grain.hpp"
#include "render/renderer.hpp"
#include "render/renderer_internals.hpp"
#include "diag/log.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <exception>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ts2::render {

using namespace render_detail;

namespace {

constexpr unsigned kBloomSide = 256, kVignetteSide = 128;
// The weights from three steps away to the middle sample. The vignette's sum to 0.98, so its blur is a
// touch darker.
constexpr std::array<float, 4> kBloomWeights{0.025089606f, 0.143369176f, 0.215053763f, 0.23297491f};
constexpr std::array<float, 4> kVignetteWeights{0.14f, 0.14f, 0.14f, 0.14f};
// The blurs' steps, as shares of the picture.
constexpr float kBloomStep = 1.0f / 512, kVignetteStep = 1.0f / 256;

struct BlurUniforms {
    float weights[4];
    float step[2];
    float texel[2];
};
struct BloomUniforms {
    float bloom[4];
    float texel[2];
    float unused[2];
};
struct ViewUniforms {
    float center[2];
    float vignette;
    float bars;
    float texel[2];
    float grain;
    float second;
};
struct CoverUniforms {
    float color[4];
    float texel[2];
    float pictured;
    float unused;
};
static_assert(sizeof(CoverUniforms) % 16 == 0 && sizeof(BlurUniforms) % 16 == 0 && sizeof(BloomUniforms) % 16 == 0 && sizeof(ViewUniforms) % 16 == 0);

SDL_GPUTexture* filledTexture(SDL_GPUDevice* device, const std::vector<std::uint8_t>& pixels, SDL_GPUTextureFormat format, unsigned width, unsigned height) {
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = format;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = width;
    info.height = height;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    SDL_GPUTransferBufferCreateInfo transferInfo{};
    transferInfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    transferInfo.size = static_cast<Uint32>(pixels.size());
    SDL_GPUTransferBuffer* transfer = SDL_CreateGPUTransferBuffer(device, &transferInfo);
    void* mapped = transfer != nullptr ? SDL_MapGPUTransferBuffer(device, transfer, false) : nullptr;
    if (mapped != nullptr) {
        std::memcpy(mapped, pixels.data(), pixels.size());
        SDL_UnmapGPUTransferBuffer(device, transfer);
    }
    SDL_GPUTexture* texture = mapped != nullptr ? SDL_CreateGPUTexture(device, &info) : nullptr;
    SDL_GPUCommandBuffer* cmd = texture != nullptr ? SDL_AcquireGPUCommandBuffer(device) : nullptr;
    SDL_GPUTexture* filled = nullptr;
    if (cmd != nullptr) {
        SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
        SDL_GPUTextureTransferInfo from{};
        from.transfer_buffer = transfer;
        from.pixels_per_row = width;
        from.rows_per_layer = height;
        SDL_GPUTextureRegion to{};
        to.texture = texture;
        to.w = width;
        to.h = height;
        to.d = 1;
        SDL_UploadToGPUTexture(copy, &from, &to, false);
        SDL_EndGPUCopyPass(copy);
        if (SDL_SubmitGPUCommandBuffer(cmd)) {
            filled = std::exchange(texture, nullptr);
        }
    }
    if (texture != nullptr) {
        SDL_ReleaseGPUTexture(device, texture);
    }
    if (transfer != nullptr) {
        SDL_ReleaseGPUTransferBuffer(device, transfer);
    }
    return filled;
}

} // namespace

void SdlGpuRenderer::releaseFilm() {
    for (auto* p : {film_.blur, film_.bloom, film_.view}) {
        if (p) {
            SDL_ReleaseGPUGraphicsPipeline(device_, p);
        }
    }
    for (auto* t : {film_.scene, film_.bloomScratch, film_.bloomBlur, film_.vignetteScratch, film_.vignetteBlur, film_.noise}) {
        if (t) {
            SDL_ReleaseGPUTexture(device_, t);
        }
    }
    for (auto* p : film_.covers) {
        if (p) {
            SDL_ReleaseGPUGraphicsPipeline(device_, p);
        }
    }
    for (const auto& [picture, texture] : film_.pictures) {
        if (texture) {
            SDL_ReleaseGPUTexture(device_, texture);
        }
    }
    film_ = {};
}

void SdlGpuRenderer::setFilmEffects(const std::optional<FilmEffects>& effects) {
    filmEffects_ = effects;
    if (!effects) {
        releaseFilm();
        filmFailed_ = false;
    }
}

bool SdlGpuRenderer::filmReady(unsigned width, unsigned height) {
    if (!filmEffects_ || filmFailed_) {
        return false;
    }
    try {
        if (film_.blur == nullptr) {
            makeFilmPipelines();
        }
    } catch (const std::exception& error) {
        diag::warnOnce(std::string("filming effects: ") + error.what());
        releaseFilm();
        filmFailed_ = true;
        return false;
    }
    if (film_.scene != nullptr && (film_.width != width || film_.height != height)) {
        SDL_ReleaseGPUTexture(device_, film_.scene);
        film_.scene = nullptr;
    }
    const auto make = [&](SDL_GPUTexture*& texture, SDL_GPUTextureFormat format, unsigned w, unsigned h) {
        if (texture == nullptr) {
            SDL_GPUTextureCreateInfo info{};
            info.type = SDL_GPU_TEXTURETYPE_2D;
            info.format = format;
            info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
            info.width = w;
            info.height = h;
            info.layer_count_or_depth = 1;
            info.num_levels = 1;
            texture = SDL_CreateGPUTexture(device_, &info);
        }
        return texture != nullptr;
    };
    film_.width = width;
    film_.height = height;
    return make(film_.scene, SDL_GetGPUSwapchainTextureFormat(device_, window_), width, height) &&
           make(film_.bloomScratch, kFilmBlurFormat, kBloomSide, kBloomSide) && make(film_.bloomBlur, kFilmBlurFormat, kBloomSide, kBloomSide) &&
           make(film_.vignetteScratch, kFilmBlurFormat, kVignetteSide, kVignetteSide) &&
           make(film_.vignetteBlur, kFilmBlurFormat, kVignetteSide, kVignetteSide);
}

bool SdlGpuRenderer::makeFilmNoise() {
    if (!std::exchange(film_.noiseTried, true)) {
        film_.noise = filledTexture(device_, filmGrainNoise(), SDL_GPU_TEXTUREFORMAT_R8_UNORM, kFilmGrainSide, kFilmGrainSide);
    }
    return film_.noise != nullptr;
}

SDL_GPUTexture* SdlGpuRenderer::filmPicture(const std::shared_ptr<const tga::Pixels>& picture) {
    const auto known = std::ranges::find(film_.pictures, picture, [](const auto& p) { return p.first; });
    if (known != film_.pictures.end()) {
        return known->second;
    }
    std::erase_if(film_.pictures, [this](const auto& p) {
        if (p.first.use_count() > 1) {
            return false;
        }
        if (p.second != nullptr) {
            SDL_ReleaseGPUTexture(device_, p.second);
        }
        return true;
    });
    constexpr std::uint32_t kLargestSide = 4096;
    const bool sound = picture->width > 0 && picture->height > 0 && picture->width <= kLargestSide && picture->height <= kLargestSide &&
                       picture->rgba.size() == std::size_t{picture->width} * picture->height * 4;
    SDL_GPUTexture* texture = sound ? filledTexture(device_, picture->rgba, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, picture->width, picture->height) : nullptr;
    film_.pictures.emplace_back(picture, texture);
    return texture;
}

void SdlGpuRenderer::drawFilm(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* target) {
    const FilmEffects& effects = *filmEffects_;
    const auto cover = [&](SDL_GPUTexture* into, bool keep, SDL_GPUGraphicsPipeline* pipeline, std::initializer_list<SDL_GPUTextureSamplerBinding> textures,
                           const auto& uniforms) {
        SDL_GPUColorTargetInfo color{};
        color.texture = into;
        color.load_op = keep ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_DONT_CARE;
        color.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, &color, 1, nullptr);
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        SDL_BindGPUFragmentSamplers(pass, 0, textures.begin(), static_cast<Uint32>(textures.size()));
        SDL_PushGPUFragmentUniformData(cmd, 0, &uniforms, sizeof(uniforms));
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);
    };
    const auto blur = [&](SDL_GPUTexture* scratch, SDL_GPUTexture* blurred, unsigned side, const std::array<float, 4>& weights, float step) {
        const float texel = 1.0f / static_cast<float>(side);
        BlurUniforms across{{weights[0], weights[1], weights[2], weights[3]}, {step, 0}, {texel, texel}};
        cover(scratch, false, film_.blur, {{film_.scene, clampedSampler_}}, across);
        BlurUniforms down = across;
        down.step[0] = 0;
        down.step[1] = step;
        cover(blurred, false, film_.blur, {{scratch, clampedSampler_}}, down);
    };
    const float texel[2] = {1.0f / static_cast<float>(film_.width), 1.0f / static_cast<float>(film_.height)};
    for (const FilmCover& over : effects.covers) {
        SDL_GPUTexture* picture = over.picture ? filmPicture(over.picture) : nullptr;
        if (over.picture && picture == nullptr) {
            continue;
        }
        cover(film_.scene, true, film_.covers[static_cast<std::size_t>(over.mode)], {{picture != nullptr ? picture : film_.bloomBlur, clampedSampler_}},
              CoverUniforms{{over.color[0], over.color[1], over.color[2], over.color[3]}, {texel[0], texel[1]}, picture != nullptr ? 1.0f : 0.0f, 0});
    }
    const auto& b = effects.bloom;
    if (b != FilmEffects{}.bloom) {
        blur(film_.bloomScratch, film_.bloomBlur, kBloomSide, kBloomWeights, kBloomStep);
        cover(film_.scene, true, film_.bloom, {{film_.bloomBlur, clampedSampler_}}, BloomUniforms{{b[0], b[1], b[2], b[3]}, {texel[0], texel[1]}, {}});
    }
    // Without a vignette the blurred copy has no share in the view, so it isn't drawn and may hold anything.
    if (effects.vignette[2] > 0) {
        blur(film_.vignetteScratch, film_.vignetteBlur, kVignetteSide, kVignetteWeights, kVignetteStep);
    }
    const bool grain = effects.grain > 0 && makeFilmNoise();
    cover(target, false, film_.view,
          {{film_.scene, clampedSampler_}, {effects.vignette[2] > 0 ? film_.vignetteBlur : film_.scene, clampedSampler_}, {grain ? film_.noise : film_.scene, sampler_}},
          ViewUniforms{{effects.vignette[0], effects.vignette[1]}, effects.vignette[2], effects.letterBox, {texel[0], texel[1]}, grain ? effects.grain : 0,
                       effects.seconds - std::floor(effects.seconds)});
}

} // namespace ts2::render
