// Ambient occlusion, not in the original game: the Graphics panel's setting darkens corners and contacts. The
// opaque surfaces are drawn into a depth texture of their own, as the main view's may be multisampled and
// can't be read, with their normals beside it. How open each pixel is comes from those, and the main
// view's opaque surfaces and layers are multiplied by it as they are drawn, so glass, water and
// particles aren't darkened. With the option off, bounce light still uses it to darken only
// itself, in corners and contacts.

#include "render/renderer.hpp"
#include "render/renderer_internals.hpp"
#include "diag/log.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <exception>
#include <string>
#include <tuple>

namespace ts2::render {

using namespace render_detail;

namespace {

// How far around a point counts, in tiles.
constexpr float kRadius = 0.6f;
// The objects' bounce light is traced for one pixel of each 4 by 4 of the view's.
constexpr unsigned kBounceScale = 4;

// What bounce.frag is given, field for field.
struct BounceUniforms {
    float clipToWorld[16];
    float eye[4];
    float size[4];
    float litGround[28];  // the scene shader's litGroundToLot, then its litGround
    float sims[4];        // x: the Sims' balls in their buffer
};
static_assert(sizeof(BounceUniforms) % 16 == 0);
// How dark corners make bounce light with the Ambient Occlusion option off, the option's middle step.
constexpr float kBounceStrength = 1.4f;

// What ao.frag is given, field for field.
struct OcclusionUniforms {
    float clipToWorld[16];
    float worldToClip[16];
    float eye[4];
    float size[4];
    float radius;
    float strength;
    float unused[2];
};
static_assert(sizeof(OcclusionUniforms) % 16 == 0);

} // namespace

void SdlGpuRenderer::releaseOcclusion() {
    for (auto* rows : {occlusion_.depthPipelines, occlusion_.solidPipelines}) {
        for (int kind = 0; kind < 3; ++kind) {
            for (auto* p : rows[kind]) {
                if (p) {
                    SDL_ReleaseGPUGraphicsPipeline(device_, p);
                }
            }
        }
    }
    for (auto* p : {occlusion_.occlusionPipeline, occlusion_.blurPipeline, occlusion_.upsamplePipeline, occlusion_.halfDepthPipeline, occlusion_.bouncePipeline,
                    occlusion_.bounceUpPipeline}) {
        if (p) {
            SDL_ReleaseGPUGraphicsPipeline(device_, p);
        }
    }
    for (auto* t : {occlusion_.depth, occlusion_.normals, occlusion_.halfDepth, occlusion_.raw, occlusion_.soft, occlusion_.blurred, occlusion_.bounceLow,
                    occlusion_.bounceView}) {
        if (t) {
            SDL_ReleaseGPUTexture(device_, t);
        }
    }
    occlusion_ = {};
}

void SdlGpuRenderer::setAmbientOcclusion(float strength) {
    occlusionStrength_ = strength;
    syncOcclusionPipelines();
}

void SdlGpuRenderer::syncOcclusionPipelines() {
    const bool on = occlusionStrength_ > 0 || bounceOcclusion_;
    if (on == (occlusion_.occlusionPipeline != nullptr)) {
        return;
    }
    releaseOcclusion();
    if (on) {
        try {
            makeOcclusionPipelines();
        } catch (const std::exception& error) {
            diag::warnOnce(std::string("ambient occlusion: ") + error.what());
            releaseOcclusion();
        }
    }
}

void SdlGpuRenderer::setAmbientOcclusionHalfSize(bool half) {
    occlusionHalf_ = half;
}

bool SdlGpuRenderer::occlusionReady(unsigned width, unsigned height) {
    if (occlusion_.occlusionPipeline == nullptr) {
        return false;
    }
    const bool halfMissing = occlusionHalf_ && (occlusion_.halfDepth == nullptr || occlusion_.soft == nullptr);
    if (occlusion_.depth == nullptr || occlusion_.normals == nullptr || occlusion_.raw == nullptr || halfMissing || occlusion_.blurred == nullptr || occlusion_.width != width ||
        occlusion_.height != height || occlusion_.half != occlusionHalf_) {
        for (auto** t : {&occlusion_.depth, &occlusion_.normals, &occlusion_.halfDepth, &occlusion_.raw, &occlusion_.soft, &occlusion_.blurred, &occlusion_.bounceLow,
                         &occlusion_.bounceView}) {
            if (*t) {
                SDL_ReleaseGPUTexture(device_, *t);
                *t = nullptr;
            }
        }
        SDL_GPUTextureCreateInfo info{};
        info.type = SDL_GPU_TEXTURETYPE_2D;
        info.format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
        info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        info.width = width;
        info.height = height;
        info.layer_count_or_depth = 1;
        info.num_levels = 1;
        occlusion_.depth = SDL_CreateGPUTexture(device_, &info);
        info.format = kOcclusionNormalFormat;
        info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        occlusion_.normals = SDL_CreateGPUTexture(device_, &info);
        info.format = kOcclusionFormat;
        occlusion_.blurred = SDL_CreateGPUTexture(device_, &info);
        const unsigned scale = occlusionHalf_ ? 2 : 1;
        info.width = (width + scale - 1) / scale;
        info.height = (height + scale - 1) / scale;
        occlusion_.raw = SDL_CreateGPUTexture(device_, &info);
        occlusion_.soft = occlusionHalf_ ? SDL_CreateGPUTexture(device_, &info) : nullptr;
        info.format = kHalfDepthFormat;
        occlusion_.halfDepth = occlusionHalf_ ? SDL_CreateGPUTexture(device_, &info) : nullptr;
        // The objects' bounce light: a quarter of the view's size, then the view's. Without them it is
        // left out and the rest still works.
        info.format = kBounceFormat;
        info.width = (width + kBounceScale - 1) / kBounceScale;
        info.height = (height + kBounceScale - 1) / kBounceScale;
        occlusion_.bounceLow = SDL_CreateGPUTexture(device_, &info);
        info.width = width;
        info.height = height;
        occlusion_.bounceView = SDL_CreateGPUTexture(device_, &info);
        occlusion_.width = width;
        occlusion_.height = height;
        occlusion_.half = occlusionHalf_;
        if (occlusion_.depth == nullptr || occlusion_.normals == nullptr || occlusion_.raw == nullptr || (occlusionHalf_ && (occlusion_.halfDepth == nullptr || occlusion_.soft == nullptr)) ||
            occlusion_.blurred == nullptr) {
            diag::warnOnce("ambient occlusion: no video memory for its targets, so it is left out");
            occlusion_.width = occlusion_.height = 0;
            return false;
        }
    }
    return true;
}

void SdlGpuRenderer::drawDepth(const Frame& f, SDL_GPURenderPass* pass, std::span<const Draw> opaque, std::span<const DrawUniforms> uniforms,
                               std::span<const RepeatedDraw> repeated, const DepthPipelines& solid, const DepthPipelines& holes, bool leaveOut) {
    SDL_GPUGraphicsPipeline* bound = nullptr;
    const MeshBuffers* boundBuffers = nullptr;
    auto next = repeated.begin();
    for (std::size_t i = 0, step = 1; i < opaque.size(); i += step) {
        const RepeatedDraw* const run = next != repeated.end() && next->first == i ? &*next++ : nullptr;
        step = run ? run->count : 1;
        const Draw& d = opaque[i];
        const MeshBuffers& buffers = gpu_->meshBuffers[d.primitive->buffers];
        if (buffers.vertices == nullptr || buffers.indices == nullptr) {
            continue;
        }
        if (&buffers != boundBuffers) {
            const SDL_GPUBufferBinding indices{buffers.indices, 0};
            SDL_BindGPUIndexBuffer(pass, &indices, SDL_GPU_INDEXELEMENTSIZE_32BIT);
            boundBuffers = &buffers;
        }
        const bool skinned = d.primitive->skinned;
        const DrawUniforms& u = uniforms[i];
        if (leaveOut && !FramePlan::depthFirst(d, u)) {
            continue;
        }
        // The same tests as ao_depth.frag's: a surface that can't leave a hole skips the texture reads.
        // Sims take it too, as it marks them for bounce light.
        const bool open = u.fragment.wallMask[0] > 0.5f || u.fragment.alphaCutoff > 0 || u.fragment.simLighting > 0.5f;
        SDL_GPUGraphicsPipeline* pipeline = (open ? holes : solid)[run ? 2 : skinned ? 1 : 0][d.material && d.material->doubleSided ? 1 : 0];
        if (pipeline != bound) {
            SDL_BindGPUGraphicsPipeline(pass, pipeline);
            bound = pipeline;
            if (skinned) {
                SDL_BindGPUVertexStorageBuffers(pass, 0, &jointBuffer_, 1);
            }
        }
        if (skinned) {
            SDL_PushGPUVertexUniformData(f.cmd, 0, &u.vertex, sizeof(u.vertex));
        } else {
            SDL_PushGPUVertexUniformData(f.cmd, 0, &u.vertex.frame, sizeof(u.vertex.frame));
        }
        if (open) {
            SDL_PushGPUFragmentUniformData(f.cmd, 0, &u.fragment, sizeof(u.fragment));
            const SDL_GPUTextureSamplerBinding cut[2] = {{textureFor(u.samplers[0].texture), samplerFor(u.samplers[0].sampler)},
                                                         {textureFor(u.samplers[6].texture), samplerFor(u.samplers[6].sampler)}};
            SDL_BindGPUFragmentSamplers(pass, 0, cut, 2);
        }
        const auto& p = *d.primitive;
        bindVertices(pass, buffers, p, skinned);
        if (skinned) {
            bindSkinStorage(pass, buffers);
        }
        if (run) {
            bindPlaces(pass, *run);
        }
        SDL_DrawGPUIndexedPrimitives(pass, d.count(), static_cast<Uint32>(step), d.firstIndex(), 0, 0);
    }
}

// `uniforms` are the main pass's, one for each of `opaque`.
void SdlGpuRenderer::drawOcclusion(const Frame& f, std::span<const Draw> opaque, std::span<const DrawUniforms> uniforms,
                                   std::span<const RepeatedDraw> repeated) {
    SDL_GPUDepthStencilTargetInfo depth{};
    depth.texture = occlusion_.depth;
    depth.clear_depth = 0;
    depth.load_op = SDL_GPU_LOADOP_CLEAR;
    depth.store_op = SDL_GPU_STOREOP_STORE;
    depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    // Alpha 0 where nothing is drawn.
    SDL_GPUColorTargetInfo normals{};
    normals.texture = occlusion_.normals;
    normals.load_op = SDL_GPU_LOADOP_CLEAR;
    normals.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(f.cmd, &normals, 1, &depth);
    drawDepth(f, pass, opaque, uniforms, repeated, occlusion_.solidPipelines, occlusion_.depthPipelines, false);
    SDL_EndGPURenderPass(pass);

    OcclusionUniforms u{};
    const Mat4 toWorld = f.viewProjection.inverse();
    std::copy(toWorld.m.begin(), toWorld.m.end(), u.clipToWorld);
    std::copy(f.viewProjection.m.begin(), f.viewProjection.m.end(), u.worldToClip);
    u.eye[0] = f.camera->eye[0];
    u.eye[1] = f.camera->eye[1];
    u.eye[2] = f.camera->eye[2];
    const unsigned scale = occlusion_.half ? 2 : 1;
    u.size[0] = static_cast<float>((occlusion_.width + scale - 1) / scale);
    u.size[1] = static_cast<float>((occlusion_.height + scale - 1) / scale);
    u.size[2] = static_cast<float>(occlusion_.width);
    u.size[3] = static_cast<float>(occlusion_.height);
    u.radius = kRadius;
    u.strength = occlusionStrength_ > 0 ? occlusionStrength_ : kBounceStrength;
    // At half size the blur reads the depths the occlusion worked on.
    SDL_GPUTexture* depthRead = occlusion_.half ? occlusion_.halfDepth : occlusion_.depth;
    if (occlusion_.half) {
        SDL_GPUColorTargetInfo halfDepth{};
        halfDepth.texture = occlusion_.halfDepth;
        halfDepth.load_op = SDL_GPU_LOADOP_DONT_CARE;
        halfDepth.store_op = SDL_GPU_STOREOP_STORE;
        pass = SDL_BeginGPURenderPass(f.cmd, &halfDepth, 1, nullptr);
        SDL_BindGPUGraphicsPipeline(pass, occlusion_.halfDepthPipeline);
        const SDL_GPUTextureSamplerBinding full{occlusion_.depth, shadowPoint_};
        SDL_BindGPUFragmentSamplers(pass, 0, &full, 1);
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);
    }
    SDL_GPUColorTargetInfo raw{};
    raw.texture = occlusion_.raw;
    raw.load_op = SDL_GPU_LOADOP_DONT_CARE;
    raw.store_op = SDL_GPU_STOREOP_STORE;
    pass = SDL_BeginGPURenderPass(f.cmd, &raw, 1, nullptr);
    SDL_BindGPUGraphicsPipeline(pass, occlusion_.occlusionPipeline);
    SDL_PushGPUFragmentUniformData(f.cmd, 0, &u, sizeof(u));
    const SDL_GPUTextureSamplerBinding depthAndNormals[2] = {{occlusion_.depth, shadowPoint_}, {occlusion_.normals, shadowPoint_}};
    SDL_BindGPUFragmentSamplers(pass, 0, depthAndNormals, 2);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);

    // The blur, then at half size the result brought up to the view's size.
    const std::tuple<SDL_GPUTexture*, SDL_GPUGraphicsPipeline*, std::array<SDL_GPUTexture*, 3>> steps[2] = {
        {occlusion_.half ? occlusion_.soft : occlusion_.blurred, occlusion_.blurPipeline, {occlusion_.raw, depthRead, nullptr}},
        {occlusion_.blurred, occlusion_.upsamplePipeline, {occlusion_.soft, occlusion_.halfDepth, occlusion_.depth}}};
    for (int i = 0; i < (occlusion_.half ? 2 : 1); ++i) {
        const auto& [to, pipeline, from] = steps[i];
        SDL_GPUColorTargetInfo target{};
        target.texture = to;
        target.load_op = SDL_GPU_LOADOP_DONT_CARE;
        target.store_op = SDL_GPU_STOREOP_STORE;
        pass = SDL_BeginGPURenderPass(f.cmd, &target, 1, nullptr);
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        SDL_GPUTextureSamplerBinding samplers[3]{};
        const Uint32 count = from[2] != nullptr ? 3 : 2;
        for (Uint32 k = 0; k < count; ++k) {
            samplers[k] = {from[k], shadowPoint_};
        }
        SDL_BindGPUFragmentSamplers(pass, 0, samplers, count);
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);
    }
}

bool SdlGpuRenderer::drawObjectBounce(const Frame& f) {
    // Only with a lit ground and the objects' grid (litGroundArea_[27], its levels).
    if (occlusion_.bouncePipeline == nullptr || occlusion_.bounceUpPipeline == nullptr || occlusion_.bounceLow == nullptr || occlusion_.bounceView == nullptr ||
        gridBuffer_ == nullptr || litGroundArea_[27] <= 0) {
        return false;
    }
    BounceUniforms u{};
    const Mat4 toWorld = f.viewProjection.inverse();
    std::copy(toWorld.m.begin(), toWorld.m.end(), u.clipToWorld);
    u.eye[0] = f.camera->eye[0];
    u.eye[1] = f.camera->eye[1];
    u.eye[2] = f.camera->eye[2];
    u.size[0] = static_cast<float>((occlusion_.width + kBounceScale - 1) / kBounceScale);
    u.size[1] = static_cast<float>((occlusion_.height + kBounceScale - 1) / kBounceScale);
    u.size[2] = static_cast<float>(occlusion_.width);
    u.size[3] = static_cast<float>(occlusion_.height);
    std::copy(litGroundArea_.begin(), litGroundArea_.end(), u.litGround);
    u.sims[0] = simBallBuffer_ ? static_cast<float>(simBallCount_) : 0.0f;

    SDL_GPUColorTargetInfo low{};
    low.texture = occlusion_.bounceLow;
    low.load_op = SDL_GPU_LOADOP_DONT_CARE;
    low.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(f.cmd, &low, 1, nullptr);
    SDL_BindGPUGraphicsPipeline(pass, occlusion_.bouncePipeline);
    SDL_PushGPUFragmentUniformData(f.cmd, 0, &u, sizeof(u));
    const SDL_GPUTextureSamplerBinding depthAndNormals[2] = {{occlusion_.depth, shadowPoint_}, {occlusion_.normals, shadowPoint_}};
    SDL_BindGPUFragmentSamplers(pass, 0, depthAndNormals, 2);
    SDL_GPUBuffer* const storage[3] = {gridBuffer_, simBallBuffer_ ? simBallBuffer_ : gridBuffer_, litGroundBuffer_ ? litGroundBuffer_ : gridBuffer_};
    SDL_BindGPUFragmentStorageBuffers(pass, 0, storage, 3);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);

    SDL_GPUColorTargetInfo view{};
    view.texture = occlusion_.bounceView;
    view.load_op = SDL_GPU_LOADOP_DONT_CARE;
    view.store_op = SDL_GPU_STOREOP_STORE;
    pass = SDL_BeginGPURenderPass(f.cmd, &view, 1, nullptr);
    SDL_BindGPUGraphicsPipeline(pass, occlusion_.bounceUpPipeline);
    const SDL_GPUTextureSamplerBinding from[4] = {
        {occlusion_.bounceLow, shadowPoint_}, {occlusion_.depth, shadowPoint_}, {occlusion_.blurred, shadowPoint_}, {occlusion_.normals, shadowPoint_}};
    SDL_BindGPUFragmentSamplers(pass, 0, from, 4);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
    return true;
}

} // namespace ts2::render
