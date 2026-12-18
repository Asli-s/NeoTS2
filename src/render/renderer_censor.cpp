// The coarse blocks that cover naked Sims. The view is drawn into a picture of its own first, and each
// block takes its colour from there, so overlapping blocks don't read each other.

#include "render/renderer.hpp"
#include "render/renderer_internals.hpp"
#include "diag/log.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstring>

namespace ts2::render {

using namespace render_detail;

bool SdlGpuRenderer::collectCensor(const Frame& f, const CensorArea& within) {
    censorCells_.clear();
    if (censorBoxes_.empty()) {
        return false;
    }
    collectCensorCells(censorBoxes_, visible_, f.viewProjection, f.width, f.height, within, false, censorCells_);
    if (censorCells_.empty()) {
        return false;
    }
    const auto count = static_cast<std::uint32_t>(censorCells_.size());
    if (count > censorCapacity_) {
        if (censorVertices_) {
            SDL_ReleaseGPUBuffer(device_, censorVertices_);
        }
        censorCapacity_ = std::max(count, censorCapacity_ * 2);
        SDL_GPUBufferCreateInfo info{};
        info.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
        info.size = censorCapacity_ * static_cast<Uint32>(sizeof(scene::ParticleVertex));
        censorVertices_ = SDL_CreateGPUBuffer(device_, &info);
        if (censorVertices_ == nullptr) {
            censorCapacity_ = 0;
        }
    }
    if (censorScene_.texture == nullptr || censorScene_.width != f.width || censorScene_.height != f.height) {
        if (censorScene_.texture) {
            SDL_ReleaseGPUTexture(device_, censorScene_.texture);
        }
        SDL_GPUTextureCreateInfo info{};
        info.type = SDL_GPU_TEXTURETYPE_2D;
        info.format = SDL_GetGPUSwapchainTextureFormat(device_, window_);
        info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        info.width = f.width;
        info.height = f.height;
        info.layer_count_or_depth = 1;
        info.num_levels = 1;
        censorScene_ = {SDL_CreateGPUTexture(device_, &info), f.width, f.height};
    }
    const auto bytes = count * static_cast<Uint32>(sizeof(scene::ParticleVertex));
    void* mapped = censorVertices_ && censorScene_.texture ? mapStream(device_, censorUpload_, bytes) : nullptr;
    if (mapped == nullptr) {
        diag::warnOnce("censor blocks: no video memory for them");
        return false;
    }
    std::memcpy(mapped, censorCells_.data(), bytes);
    SDL_UnmapGPUTransferBuffer(device_, censorUpload_.buffer);
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(f.cmd);
    const SDL_GPUTransferBufferLocation from{censorUpload_.buffer, 0};
    const SDL_GPUBufferRegion to{censorVertices_, 0, bytes};
    SDL_UploadToGPUBuffer(copy, &from, &to, false);
    SDL_EndGPUCopyPass(copy);
    return true;
}

void SdlGpuRenderer::drawCensorCells(const Frame& f, SDL_GPUGraphicsPipeline* pipeline, SDL_GPUTexture* seen) {
    SDL_BindGPUGraphicsPipeline(f.pass, pipeline);
    const Mat4 asGiven;  // the corners are in clip space already
    SDL_PushGPUVertexUniformData(f.cmd, 0, asGiven.m.data(), sizeof(asGiven.m));
    const float reference[4] = {};
    SDL_PushGPUFragmentUniformData(f.cmd, 0, reference, sizeof(reference));
    const SDL_GPUBufferBinding vertices{censorVertices_, 0};
    SDL_BindGPUVertexBuffers(f.pass, 0, &vertices, 1);
    const SDL_GPUTextureSamplerBinding picture{seen, spriteSampler_};
    SDL_BindGPUFragmentSamplers(f.pass, 0, &picture, 1);
    SDL_DrawGPUPrimitives(f.pass, static_cast<Uint32>(censorCells_.size()), 1, 0, 0);
}

void SdlGpuRenderer::drawCensored(Frame& f, SDL_GPUTexture* target, SDL_GPUTexture* depthTexture, const MainPass& how) {
    if (!how.smooth) {
        SDL_GPUBlitInfo blit{};
        blit.source.texture = censorScene_.texture;
        blit.source.w = blit.destination.w = f.width;
        blit.source.h = blit.destination.h = f.height;
        blit.destination.texture = target;
        blit.load_op = SDL_GPU_LOADOP_DONT_CARE;
        blit.filter = SDL_GPU_FILTER_NEAREST;
        SDL_BlitGPUTexture(f.cmd, &blit);
    }
    SDL_GPUColorTargetInfo color{};
    color.texture = how.smooth ? smoothColor_.texture : target;
    color.resolve_texture = how.smooth ? target : nullptr;
    color.load_op = SDL_GPU_LOADOP_LOAD;
    color.store_op = how.smooth ? SDL_GPU_STOREOP_RESOLVE : SDL_GPU_STOREOP_STORE;
    SDL_GPUDepthStencilTargetInfo depth{};
    depth.texture = depthTexture;
    depth.load_op = SDL_GPU_LOADOP_LOAD;
    depth.store_op = SDL_GPU_STOREOP_STORE;
    depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    f.pass = SDL_BeginGPURenderPass(f.cmd, &color, 1, &depth);
    drawCensorCells(f, (how.smooth ? smooth_ : single_).censor, censorScene_.texture);
    if (!how.film && !sprites_.empty() && spriteVertices_) {
        drawSprites(f);
    }
    SDL_EndGPURenderPass(f.pass);
}

void SdlGpuRenderer::censorMirror(Frame& mirror, const MirrorTarget& target, const CensorArea& area) {
    if (area.x0 >= area.x1 || area.y0 >= area.y1 || !collectCensor(mirror, area)) {
        return;
    }
    SDL_GPUBlitInfo blit{};
    blit.source.texture = target.color;
    blit.source.w = blit.destination.w = mirror.width;
    blit.source.h = blit.destination.h = mirror.height;
    blit.destination.texture = censorScene_.texture;
    blit.load_op = SDL_GPU_LOADOP_DONT_CARE;
    blit.filter = SDL_GPU_FILTER_NEAREST;
    SDL_BlitGPUTexture(mirror.cmd, &blit);
    SDL_GPUColorTargetInfo color{};
    color.texture = target.color;
    color.load_op = SDL_GPU_LOADOP_LOAD;
    color.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPUDepthStencilTargetInfo depth{};
    depth.texture = target.depth;
    depth.load_op = SDL_GPU_LOADOP_LOAD;
    depth.store_op = SDL_GPU_STOREOP_DONT_CARE;
    depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    mirror.pass = SDL_BeginGPURenderPass(mirror.cmd, &color, 1, &depth);
    const SDL_Rect scissor{area.x0, area.y0, area.x1 - area.x0, area.y1 - area.y0};
    SDL_SetGPUScissor(mirror.pass, &scissor);
    drawCensorCells(mirror, single_.censor, censorScene_.texture);
    SDL_EndGPURenderPass(mirror.pass);
}

} // namespace ts2::render
