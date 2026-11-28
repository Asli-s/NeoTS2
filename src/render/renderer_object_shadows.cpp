// The lot objects' shadows from the sun (see scene::objectshadow): their pictures drawn into the
// atlas, and the places' list and grid the scene's fragment shader reads.

#include "render/renderer.hpp"
#include "render/renderer_internals.hpp"

#include "diag/log.hpp"
#include "scene/sim_shadows.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace ts2::render {

using namespace render_detail;

namespace {

constexpr float kSide = scene::simshadows::kResolution;
constexpr float kAtlas = kSide * kObjectTilesAcross;

} // namespace

void SdlGpuRenderer::updateObjectShadows(const Frame& f) {
    if (shadows_.objects == objectLayout_) {
        return;
    }
    objectGridArea_ = {};
    objectFloorsArea_ = {};
    // The pictures wait for their models to reach the GPU (the scene's meshes upload in the background).
    if (shadows_.objects) {
        for (const auto& picture : shadows_.objects->pictures) {
            if (picture.mesh >= 0 && static_cast<std::size_t>(picture.mesh) >= meshes().size()) {
                return;
            }
        }
    }
    if (shadows_.objects && !uploadObjectPlaces(f, *shadows_.objects)) {
        return;
    }
    objectLayout_ = shadows_.objects;
    if (objectLayout_) {
        drawObjectPictures(f, *objectLayout_);
    }
}

namespace {

// A new storage buffer in `buffer` (the old one released) holding `size` bytes of `data`, made a
// whole number of four-float rows as the shaders read it. Whether it was made and filled.
bool uploadStorage(SDL_GPUDevice* device, SDL_GPUCommandBuffer* cmd, SDL_GPUBuffer*& buffer, const void* data, Uint32 size) {
    if (buffer) {
        SDL_ReleaseGPUBuffer(device, buffer);
    }
    SDL_GPUBufferCreateInfo info{};
    info.usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ;
    info.size = (size + 15) / 16 * 16;
    buffer = SDL_CreateGPUBuffer(device, &info);
    if (buffer == nullptr) {
        return false;
    }
    UploadPass pass(device, cmd);
    const SDL_GPUTransferBufferLocation at = pass.stage(data, size);
    if (at.transfer_buffer == nullptr) {
        pass.end();
        return false;
    }
    SDL_GPUBufferRegion to{};
    to.buffer = buffer;
    to.size = size;
    SDL_UploadToGPUBuffer(pass.copy(), &at, &to, false);
    pass.end();
    return true;
}

} // namespace

// The lot's lit ground sent to its buffer when it changed, and the objects' grid to its own when
// that did. Off (no levels) until they are there.
void SdlGpuRenderer::updateLitGround(const Frame& f) {
    if (shadows_.litGround != litGroundSent_) {
        std::fill(litGroundArea_.begin(), litGroundArea_.begin() + 20, 0.0f);
        litGroundSent_ = shadows_.litGround;
        const auto& lit = litGroundSent_;
        const std::size_t wallTexels = lit ? static_cast<std::size_t>(lit->width / scene::LitGround::kPerTile + 1) *
                                                 static_cast<std::size_t>(lit->height / scene::LitGround::kPerTile + 1) * 2 *
                                                 static_cast<std::size_t>(std::max(lit->levels, 0)) * scene::LitGround::kWallTexels
                                           : 0;
        if (lit && lit->levels > 0 && !lit->texels.empty() && lit->rest.size() == lit->texels.size() && lit->average.size() == lit->texels.size() &&
            lit->texels.size() == static_cast<std::size_t>(lit->width) * static_cast<std::size_t>(lit->height) * static_cast<std::size_t>(lit->levels) &&
            (lit->walls.empty() || lit->walls.size() == wallTexels)) {
            // The sun's part, the rest, their average, then the walls.
            std::vector<std::array<float, 4>> all(lit->texels);
            all.insert(all.end(), lit->rest.begin(), lit->rest.end());
            all.insert(all.end(), lit->average.begin(), lit->average.end());
            all.insert(all.end(), lit->walls.begin(), lit->walls.end());
            if (uploadStorage(device_, f.cmd, litGroundBuffer_, all.data(), static_cast<Uint32>(all.size() * sizeof(all[0])))) {
                std::copy(lit->toLot.begin(), lit->toLot.end(), litGroundArea_.begin());
                litGroundArea_[12] = static_cast<float>(lit->width);
                litGroundArea_[13] = static_cast<float>(lit->height);
                litGroundArea_[14] = static_cast<float>(lit->levels);
                litGroundArea_[15] = lit->strength;
                litGroundArea_[16] = static_cast<float>(shadows_.groundLevel);
                litGroundArea_[17] = lit->walls.empty() ? 0.0f : 1.0f;
            }
        }
    }
    const auto grid = litGroundSent_ && litGroundArea_[14] > 0 ? litGroundSent_->grid : nullptr;
    if (grid == gridSent_) {
        return;
    }
    std::fill(litGroundArea_.begin() + 20, litGroundArea_.end(), 0.0f);
    gridSent_ = grid;
    if (!grid) {
        return;
    }
    // The grid, when its levels hold the values they should.
    const auto& g = *grid;
    std::size_t values = 0;
    for (int level = 0, nx = g.nx, ny = g.ny, nz = g.nz; level < g.levels; ++level, nx = (nx + 1) / 2, ny = (ny + 1) / 2, nz = (nz + 1) / 2) {
        values += static_cast<std::size_t>(nx) * static_cast<std::size_t>(ny) * static_cast<std::size_t>(nz) * 6;
    }
    if (g.levels <= 0 || g.nx <= 0 || g.ny <= 0 || g.nz <= 0 || g.cells.size() != values ||
        !uploadStorage(device_, f.cmd, gridBuffer_, g.cells.data(), static_cast<Uint32>(values * sizeof(std::uint32_t)))) {
        return;
    }
    litGroundArea_[20] = g.origin[0];
    litGroundArea_[21] = g.origin[1];
    litGroundArea_[22] = g.origin[2];
    litGroundArea_[23] = g.cell;
    litGroundArea_[24] = static_cast<float>(g.nx);
    litGroundArea_[25] = static_cast<float>(g.ny);
    litGroundArea_[26] = static_cast<float>(g.nz);
    litGroundArea_[27] = static_cast<float>(g.levels);
}

void SdlGpuRenderer::updateSimBalls(const Frame& f) {
    // The buffer holds the most balls simBalls gives, three rows each.
    constexpr std::size_t kMostRows = 512 * 3;
    const auto& balls = shadows_.simBalls;
    if (balls == simBallsSent_) {
        return;
    }
    simBallsSent_ = balls;
    simBallCount_ = 0;
    const std::size_t rows = std::min(balls.size() / 3 * 3, kMostRows);
    if (rows == 0) {
        return;
    }
    if (simBallBuffer_ == nullptr) {
        SDL_GPUBufferCreateInfo info{};
        info.usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ;
        info.size = static_cast<Uint32>(kMostRows * sizeof(balls[0]));
        simBallBuffer_ = SDL_CreateGPUBuffer(device_, &info);
        if (simBallBuffer_ == nullptr) {
            return;
        }
    }
    const auto bytes = static_cast<Uint32>(rows * sizeof(balls[0]));
    void* mapped = mapStream(device_, simBallUpload_, bytes);
    if (mapped == nullptr) {
        return;
    }
    std::memcpy(mapped, balls.data(), bytes);
    SDL_UnmapGPUTransferBuffer(device_, simBallUpload_.buffer);
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(f.cmd);
    SDL_GPUTransferBufferLocation from{simBallUpload_.buffer, 0};
    SDL_GPUBufferRegion to{simBallBuffer_, 0, bytes};
    SDL_UploadToGPUBuffer(copy, &from, &to, true);
    SDL_EndGPUCopyPass(copy);
    simBallCount_ = static_cast<int>(rows / 3);
}

// Each picture: the model drawn flat into the scratch picture, then blurred into its tile.
void SdlGpuRenderer::drawObjectPictures(const Frame& f, const scene::objectshadow::Layout& layout) {
    const auto& gpuMeshes = meshes();
    ObjectBlurUniforms blur{};
    const auto weights = FramePlan::outdoorBlurWeights();
    for (std::size_t i = 0; i < weights.size(); ++i) {
        std::copy(weights[i].begin(), weights[i].end(), blur.weights[i]);
    }
    const std::size_t count = std::min(layout.pictures.size(), kMaxObjectPictures);
    for (std::size_t i = 0; i < count; ++i) {
        const auto& picture = layout.pictures[i];
        SDL_GPUColorTargetInfo scratch{};
        scratch.texture = objectScratch_;
        scratch.clear_color = SDL_FColor{1, 1, 1, 0};
        scratch.load_op = SDL_GPU_LOADOP_CLEAR;
        scratch.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(f.cmd, &scratch, 1, nullptr);
        if (picture.mesh >= 0 && static_cast<std::size_t>(picture.mesh) < gpuMeshes.size()) {
            const SDL_GPUViewport whole{0, 0, kSide, kSide, 0, 1};
            SDL_SetGPUViewport(pass, &whole);
            SDL_BindGPUGraphicsPipeline(pass, objectCasterPipeline_);
            VertexUniforms u{};
            std::copy(picture.camera.begin(), picture.camera.end(), u.viewProjection);
            const double a = picture.facing * 3.14159265358979323846 / 4;
            const float c = static_cast<float>(std::cos(a)), s = static_cast<float>(std::sin(a));
            const float turn[16] = {c, -s, 0, 0, s, c, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
            std::copy(std::begin(turn), std::end(turn), u.model);
            SDL_PushGPUVertexUniformData(f.cmd, 0, &u, sizeof(u));
            for (const auto& p : gpuMeshes[static_cast<std::size_t>(picture.mesh)].primitives) {
                // The game switches the shadow groups off in the model it draws.
                if (p.skinned || p.shadowGroup || p.buffers >= gpu_->meshBuffers.size()) {
                    continue;
                }
                const MeshBuffers& buffers = gpu_->meshBuffers[p.buffers];
                if (buffers.vertices == nullptr || buffers.indices == nullptr) {
                    continue;
                }
                const SDL_GPUBufferBinding indices{buffers.indices, 0};
                SDL_BindGPUIndexBuffer(pass, &indices, SDL_GPU_INDEXELEMENTSIZE_32BIT);
                const SDL_GPUBufferBinding vertices{buffers.vertices, 0};
                SDL_BindGPUVertexBuffers(pass, 0, &vertices, 1);
                SDL_DrawGPUIndexedPrimitives(pass, p.count, 1, p.firstIndex, static_cast<Sint32>(p.firstVertex), 0);
            }
        }
        SDL_EndGPURenderPass(pass);

        SDL_GPUColorTargetInfo atlas{};
        atlas.texture = objectPictures_;
        atlas.clear_color = SDL_FColor{0, 0, 0, 0};
        atlas.load_op = i == 0 ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
        atlas.store_op = SDL_GPU_STOREOP_STORE;
        pass = SDL_BeginGPURenderPass(f.cmd, &atlas, 1, nullptr);
        const float x = static_cast<float>(i % kObjectTilesAcross) * kSide, y = static_cast<float>(i / kObjectTilesAcross) * kSide;
        const float size = static_cast<float>(picture.size);
        const SDL_GPUViewport tile{x, y, size, size, 0, 1};
        SDL_SetGPUViewport(pass, &tile);
        SDL_BindGPUGraphicsPipeline(pass, objectBlurPipeline_);
        blur.tile[0] = x;
        blur.tile[1] = y;
        blur.tile[2] = size;
        SDL_PushGPUFragmentUniformData(f.cmd, 0, &blur, sizeof(blur));
        const SDL_GPUTextureSamplerBinding source{objectScratch_, shadowSampler_};
        SDL_BindGPUFragmentSamplers(pass, 0, &source, 1);
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);
    }
    if (layout.pictures.size() > kMaxObjectPictures) {
        diag::warnOnce("object shadows: pictures past 256 are not drawn");
    }
}

// The places' list (a row each) and the grid over the tiles they reach.
bool SdlGpuRenderer::uploadObjectPlaces(const Frame& f, const scene::objectshadow::Layout& layout) {
    std::vector<float> places;
    std::vector<std::array<float, 4>> rects;
    for (const auto& place : layout.places) {
        if (place.picture >= std::min(layout.pictures.size(), kMaxObjectPictures) || rects.size() >= kMaxObjectPlaces) {
            continue;
        }
        const auto& picture = layout.pictures[place.picture];
        places.insert(places.end(), place.camera.begin(), place.camera.begin() + 12);
        places.push_back(static_cast<float>(place.picture % kObjectTilesAcross) * kSide / kAtlas);
        places.push_back(static_cast<float>(place.picture / kObjectTilesAcross) * kSide / kAtlas);
        places.push_back(static_cast<float>(picture.size) / kAtlas);
        places.push_back(static_cast<float>(place.level));
        places.insert(places.end(), place.rect.begin(), place.rect.end());
        rects.push_back(place.rect);
    }
    if (rects.empty()) {
        return true;
    }
    float low[2] = {rects[0][0], rects[0][2]}, high[2] = {rects[0][1], rects[0][3]};
    for (const auto& r : rects) {
        low[0] = std::min(low[0], r[0]);
        high[0] = std::max(high[0], r[1]);
        low[1] = std::min(low[1], r[2]);
        high[1] = std::max(high[1], r[3]);
    }
    if (!std::isfinite(low[0]) || !std::isfinite(low[1]) || !std::isfinite(high[0]) || !std::isfinite(high[1])) {
        return true;
    }
    const int x0 = static_cast<int>(std::floor(low[0])), y0 = static_cast<int>(std::floor(low[1]));
    const int width = std::clamp(static_cast<int>(std::floor(high[0])) - x0 + 1, 1, kMaxObjectGrid);
    const int height = std::clamp(static_cast<int>(std::floor(high[1])) - y0 + 1, 1, kMaxObjectGrid);
    std::vector<float> grid(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 2 * 4, -1.0f);
    std::vector<int> filled(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 0);
    for (std::size_t i = 0; i < rects.size(); ++i) {
        const auto& r = rects[i];
        const int ax = std::max(static_cast<int>(std::floor(r[0])) - x0, 0), bx = std::min(static_cast<int>(std::floor(r[1])) - x0, width - 1);
        const int ay = std::max(static_cast<int>(std::floor(r[2])) - y0, 0), by = std::min(static_cast<int>(std::floor(r[3])) - y0, height - 1);
        for (int ty = ay; ty <= by; ++ty) {
            for (int tx = ax; tx <= bx; ++tx) {
                const std::size_t t = static_cast<std::size_t>(ty) * static_cast<std::size_t>(width) + static_cast<std::size_t>(tx);
                if (filled[t] >= kObjectGridSlots) {
                    diag::warnOnce("object shadows: more than 8 objects reaching one tile, the rest cast none there");
                    continue;
                }
                grid[t * 8 + static_cast<std::size_t>(filled[t]++)] = static_cast<float>(i);
            }
        }
    }
    UploadPass pass(device_, f.cmd);
    auto upload = [&](SDL_GPUTexture* texture, const std::vector<float>& data, Uint32 w, Uint32 h) {
        const SDL_GPUTransferBufferLocation at = pass.stage(data.data(), static_cast<Uint32>(data.size() * sizeof(float)));
        if (at.transfer_buffer == nullptr) {
            return false;
        }
        SDL_GPUTextureTransferInfo from{};
        from.transfer_buffer = at.transfer_buffer;
        from.offset = at.offset;
        from.pixels_per_row = w;
        from.rows_per_layer = h;
        SDL_GPUTextureRegion to{};
        to.texture = texture;
        to.w = w;
        to.h = h;
        to.d = 1;
        SDL_UploadToGPUTexture(pass.copy(), &from, &to, false);
        return true;
    };
    bool done = upload(objectPlaces_, places, kObjectPlaceTexels, static_cast<Uint32>(rects.size())) &&
                upload(objectGrid_, grid, static_cast<Uint32>(2 * width), static_cast<Uint32>(height));
    // The outdoor floor mask, a channel per quarter. A mask too big for its texture (never from the
    // layout) is left out, and every floor takes the pictures.
    const auto& floors = layout.floors;
    const bool fits = floors.levels > 0 && floors.width > 0 && floors.height > 0 && floors.width <= kMaxObjectFloorTiles &&
                      floors.height <= kMaxObjectFloorTiles && floors.levels <= kMaxObjectFloorLevels &&
                      floors.quarters.size() == static_cast<std::size_t>(floors.width) * static_cast<std::size_t>(floors.height) * static_cast<std::size_t>(floors.levels);
    if (done && fits) {
        std::vector<std::uint8_t> texels(floors.quarters.size() * 4);
        for (std::size_t i = 0; i < floors.quarters.size(); ++i) {
            for (std::size_t q = 0; q < 4; ++q) {
                texels[i * 4 + q] = (floors.quarters[i] >> q) & 1 ? 255 : 0;
            }
        }
        const SDL_GPUTransferBufferLocation at = pass.stage(texels.data(), static_cast<Uint32>(texels.size()));
        done = at.transfer_buffer != nullptr;
        if (done) {
            SDL_GPUTextureTransferInfo from{};
            from.transfer_buffer = at.transfer_buffer;
            from.offset = at.offset;
            from.pixels_per_row = static_cast<Uint32>(floors.width);
            from.rows_per_layer = static_cast<Uint32>(floors.height * floors.levels);
            SDL_GPUTextureRegion to{};
            to.texture = objectFloors_;
            to.w = static_cast<Uint32>(floors.width);
            to.h = static_cast<Uint32>(floors.height * floors.levels);
            to.d = 1;
            SDL_UploadToGPUTexture(pass.copy(), &from, &to, false);
        }
    }
    pass.end();
    if (done) {
        objectGridArea_ = {static_cast<float>(x0), static_cast<float>(y0), static_cast<float>(width), static_cast<float>(height)};
        if (fits) {
            std::copy(floors.toLot.begin(), floors.toLot.end(), objectFloorsArea_.begin());
            objectFloorsArea_[12] = static_cast<float>(floors.width);
            objectFloorsArea_[13] = static_cast<float>(floors.height);
            objectFloorsArea_[14] = static_cast<float>(floors.firstLevel);
            objectFloorsArea_[15] = static_cast<float>(floors.levels);
        }
    }
    return done;
}

} // namespace ts2::render
