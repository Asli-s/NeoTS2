// Sun Shadows at Realistic, not in the original game: the played lot is drawn from the sun, as depth
// alone, and the scene's shader takes the sun's light away from what it doesn't see.

#include "render/renderer.hpp"
#include "render/renderer_internals.hpp"

#include "diag/log.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <exception>
#include <string>
#include <vector>

namespace ts2::render {

using namespace render_detail;

void SdlGpuRenderer::releaseSunCeilings() {
    for (auto* buffer : {sunMap_.ceilingVertices, sunMap_.ceilingExtras}) {
        if (buffer) {
            SDL_ReleaseGPUBuffer(device_, buffer);
        }
    }
    sunMap_.ceilingVertices = sunMap_.ceilingExtras = nullptr;
    sunMap_.ceilingCount = 0;
    sunMap_.ceilings.reset();
}

void SdlGpuRenderer::updateSunCeilings(const Frame& f) {
    if (sunMap_.ceilings == shadows_.ceilings) {
        return;
    }
    releaseSunCeilings();
    sunMap_.ceilings = shadows_.ceilings;
    if (!sunMap_.ceilings || sunMap_.ceilings->empty()) {
        return;
    }
    // Only their places matter to the sun's view.
    const std::size_t count = sunMap_.ceilings->size();
    std::vector<std::uint8_t> vertices(count * kGpuVertexBytes), extras(count * kGpuExtraBytes);
    for (std::size_t i = 0; i < count; ++i) {
        std::memcpy(vertices.data() + i * kGpuVertexBytes, (*sunMap_.ceilings)[i].data(), sizeof(float) * 3);
    }
    UploadPass pass(device_, f.cmd, 0);
    try {
        sunMap_.ceilingVertices = filledBuffer(device_, pass, SDL_GPU_BUFFERUSAGE_VERTEX, vertices.data(), static_cast<Uint32>(vertices.size()));
        sunMap_.ceilingExtras = filledBuffer(device_, pass, SDL_GPU_BUFFERUSAGE_VERTEX, extras.data(), static_cast<Uint32>(extras.size()));
        sunMap_.ceilingCount = static_cast<Uint32>(count);
    } catch (const std::exception& error) {
        diag::warnOnce(std::string("sun shadows: ") + error.what());
    }
    pass.end();
}

void SdlGpuRenderer::releaseSunMap() {
    releaseSunCeilings();
    for (auto* p : {sunMap_.pipeline, sunMap_.skinnedPipeline}) {
        if (p) {
            SDL_ReleaseGPUGraphicsPipeline(device_, p);
        }
    }
    if (sunMap_.depth) {
        SDL_ReleaseGPUTexture(device_, sunMap_.depth);
    }
    sunMap_ = {};
}

bool SdlGpuRenderer::sunMapReady() {
    if (sunMap_.depth != nullptr || sunMap_.failed) {
        return !sunMap_.failed;
    }
    try {
        makeSunMap();
    } catch (const std::exception& error) {
        diag::warnOnce(std::string("sun shadows: ") + error.what());
        releaseSunMap();
        sunMap_.failed = true;
    }
    return !sunMap_.failed;
}

void SdlGpuRenderer::drawCaster(const Frame& f, SDL_GPURenderPass* pass, const CasterPipelines& pipelines, const Mat4& clip, const Draw& d,
                                SDL_GPUGraphicsPipeline*& bound, bool holes, bool throughHair) {
    const MeshBuffers& buffers = gpu_->meshBuffers[d.primitive->buffers];
    if (buffers.vertices == nullptr || buffers.indices == nullptr) {
        return;
    }
    const bool skinned = d.primitive->skinned;
    SDL_GPUGraphicsPipeline* pipeline = skinned ? pipelines.skinned : pipelines.plain;
    if (pipeline != bound) {
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        bound = pipeline;
        if (skinned) {
            SDL_BindGPUVertexStorageBuffers(pass, 0, &jointBuffer_, 1);
        }
    }
    SkinnedUniforms u{};
    std::copy(clip.m.begin(), clip.m.end(), u.frame.viewProjection);
    std::copy_n(d.instance->transform.m.begin(), 12, u.frame.model);
    u.frame.model[15] = 1;
    if (skinned) {
        const auto instance = static_cast<std::size_t>(d.instance - instances_.data());
        u.jointBase = static_cast<std::uint32_t>(jointBase_[instance]);
        u.morphRow = morphRow(instance);
        SDL_PushGPUVertexUniformData(f.cmd, 0, &u, sizeof(u));
        bindSkinStorage(pass, buffers);
    } else {
        SDL_PushGPUVertexUniformData(f.cmd, 0, &u.frame, sizeof(u.frame));
    }
    SunCasterUniforms cut = FramePlan::sunCasterUniforms(*this, *this, d, holes);
    cut.cut[3] = throughHair && d.material && d.material->blendedHair ? 1.0f : 0.0f;
    SDL_PushGPUFragmentUniformData(f.cmd, 0, &cut, sizeof(cut));
    const scene::Material* m = d.material;
    const auto image = [&](int index) { return textureFor(index >= 0 && hasImage(index) ? TextureRef{TextureRef::Kind::Image, index} : TextureRef{}); };
    const SDL_GPUTextureSamplerBinding textures[2] = {{image(m ? m->image : -1), m && m->clamp ? clampedSampler_ : sampler_},
                                                      {image(m ? m->mask : -1), clampedSampler_}};
    SDL_BindGPUFragmentSamplers(pass, 0, textures, 2);
    const SDL_GPUBufferBinding indices{buffers.indices, 0};
    SDL_BindGPUIndexBuffer(pass, &indices, SDL_GPU_INDEXELEMENTSIZE_32BIT);
    bindVertices(pass, buffers, *d.primitive, skinned);
    SDL_DrawGPUIndexedPrimitives(pass, d.primitive->count, 1, d.primitive->firstIndex, 0, 0);
}

bool SdlGpuRenderer::drawSunMap(const Frame& f, ShadowUniforms& shadows) {
    if (!shadows_.sunLight) {
        if (sunMap_.depth != nullptr) {
            releaseSunMap();
        }
        return false;
    }
    const auto view = FramePlan::lotSunView(*this, *this);
    if (!view || !sunMapReady()) {
        return false;
    }
    thread_local std::vector<Draw> casters;
    casters.clear();
    FramePlan::sunCasters(*this, *this, view->clip, casters);
    std::stable_sort(casters.begin(), casters.end(), [](const Draw& a, const Draw& b) { return a.primitive->skinned < b.primitive->skinned; });

    updateSunCeilings(f);

    SDL_GPUDepthStencilTargetInfo depth{};
    depth.texture = sunMap_.depth;
    depth.clear_depth = 1;
    depth.load_op = SDL_GPU_LOADOP_CLEAR;
    depth.store_op = SDL_GPU_STOREOP_STORE;
    depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(f.cmd, nullptr, 0, &depth);
    SDL_GPUGraphicsPipeline* bound = nullptr;
    for (const auto& d : casters) {
        drawCaster(f, pass, {sunMap_.pipeline, sunMap_.skinnedPipeline}, view->clip, d, bound);
    }
    if (sunMap_.ceilingCount > 0) {
        SDL_BindGPUGraphicsPipeline(pass, sunMap_.pipeline);
        SkinnedUniforms u{};
        std::copy(view->clip.m.begin(), view->clip.m.end(), u.frame.viewProjection);
        std::copy_n(shadows_.ceilingPlace.m.begin(), 12, u.frame.model);
        u.frame.model[15] = 1;
        SDL_PushGPUVertexUniformData(f.cmd, 0, &u.frame, sizeof(u.frame));
        const SunCasterUniforms whole{};
        SDL_PushGPUFragmentUniformData(f.cmd, 0, &whole, sizeof(whole));
        const SDL_GPUTextureSamplerBinding none{textureFor(TextureRef{}), clampedSampler_};
        const SDL_GPUTextureSamplerBinding textures[2] = {none, none};
        SDL_BindGPUFragmentSamplers(pass, 0, textures, 2);
        const SDL_GPUBufferBinding streams[2] = {{sunMap_.ceilingVertices, 0}, {sunMap_.ceilingExtras, 0}};
        SDL_BindGPUVertexBuffers(pass, 0, streams, 2);
        SDL_DrawGPUPrimitives(pass, sunMap_.ceilingCount, 1, 0, 0);
    }
    SDL_EndGPURenderPass(pass);

    std::copy(view->texture.m.begin(), view->texture.m.end(), shadows.sunMap);
    std::copy(view->toSun.begin(), view->toSun.end(), shadows.sunMapToSun);
    // The soft edge looks four texels to each side.
    shadows.sunMapSize[0] = static_cast<float>(kSunMap);
    shadows.sunMapSize[1] = view->texel * 4;
    shadows.sunMapSize[2] = view->texel;
    return true;
}

} // namespace ts2::render
