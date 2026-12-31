#include "render/renderer.hpp"
#include "render/renderer_internals.hpp"
#include "diag/log.hpp"
#include "scene/sim_shadows.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <bit>
#include <exception>
#include <fstream>
#include <string>
#include <stdexcept>

namespace ts2::render {

using namespace render_detail;

namespace {

std::vector<std::uint8_t> readFile(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("can't read " + diag::utf8(path));
    }
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// A compiled shader, released once its pipelines are made or making them throws. Pipelines keep what
// they need of it.
class Shader {
public:
    Shader(SDL_GPUDevice* device, SDL_GPUShader* shader) : device_(device), shader_(shader) {}
    Shader(const Shader&) = delete;
    Shader& operator=(const Shader&) = delete;
    ~Shader() { SDL_ReleaseGPUShader(device_, shader_); }
    operator SDL_GPUShader*() const { return shader_; }

private:
    SDL_GPUDevice* device_;
    SDL_GPUShader* shader_;
};

// A compiled shader from the shader folder, named without its extension. Throws when it can't be read or made.
Shader loadShader(SDL_GPUDevice* device, const std::filesystem::path& folder, const char* file, SDL_GPUShaderStage stage,
                  Uint32 samplers, Uint32 uniforms = 1, Uint32 storageBuffers = 0) {
    const auto code = readFile(folder / (std::string(file) + kShaderExtension));
    SDL_GPUShaderCreateInfo info{};
    info.code_size = code.size();
    info.code = code.data();
    info.entrypoint = kShaderEntrypoint;
    info.format = kShaderFormat;
    info.stage = stage;
    info.num_samplers = samplers;
    info.num_uniform_buffers = uniforms;
    info.num_storage_buffers = storageBuffers;
    return {device, made(SDL_CreateGPUShader(device, &info), file)};
}

// Blending on: colour and alpha are each source times its factor plus destination times its factor.
SDL_GPUColorTargetBlendState blendBy(SDL_GPUBlendFactor source, SDL_GPUBlendFactor destination, SDL_GPUBlendFactor sourceAlpha,
                                     SDL_GPUBlendFactor destinationAlpha) {
    SDL_GPUColorTargetBlendState blend{};
    blend.enable_blend = true;
    blend.src_color_blendfactor = source;
    blend.dst_color_blendfactor = destination;
    blend.color_blend_op = SDL_GPU_BLENDOP_ADD;
    blend.src_alpha_blendfactor = sourceAlpha;
    blend.dst_alpha_blendfactor = destinationAlpha;
    blend.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
    return blend;
}

// The settings most pipelines share: filled triangles, both sides drawn, a 32-bit float depth target
// tested and written where the nearer (larger) depth wins, and one colour target. Each pipeline then
// sets only what differs.
SDL_GPUGraphicsPipelineCreateInfo pipelineInfo(SDL_GPUShader* vertex, SDL_GPUShader* fragment, const SDL_GPUVertexBufferDescription* buffers,
                                               Uint32 bufferCount, const SDL_GPUVertexAttribute* attributes, Uint32 attributeCount,
                                               const SDL_GPUColorTargetDescription* color, SDL_GPUSampleCount samples) {
    SDL_GPUGraphicsPipelineCreateInfo info{};
    info.vertex_shader = vertex;
    info.fragment_shader = fragment;
    info.vertex_input_state.vertex_buffer_descriptions = buffers;
    info.vertex_input_state.num_vertex_buffers = bufferCount;
    info.vertex_input_state.vertex_attributes = attributes;
    info.vertex_input_state.num_vertex_attributes = attributeCount;
    info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    info.depth_stencil_state.enable_depth_test = true;
    info.depth_stencil_state.enable_depth_write = true;
    info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_GREATER_OR_EQUAL;
    info.target_info.color_target_descriptions = color;
    info.target_info.num_color_targets = 1;
    info.multisample_state.sample_count = samples;
    info.target_info.depth_stencil_format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    info.target_info.has_depth_stencil_target = true;
    return info;
}

// The scene's vertex layout: each vertex's base part in slot 0, its extra part (light-map
// coordinates, color and tangent) in slot 1, and a skinned primitive's joints, weights, place in the
// morph data and eye coordinates in slot 2. The first seven attributes are the unskinned ones.
void sceneVertexLayout(SDL_GPUVertexBufferDescription (&buffers)[3], SDL_GPUVertexAttribute (&attributes)[11]) {
    const Uint32 pitches[3] = {kGpuVertexBytes, kGpuExtraBytes, kSkinBytes};
    for (Uint32 i = 0; i < 3; ++i) {
        buffers[i].slot = i;
        buffers[i].pitch = pitches[i];
        buffers[i].input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
    }
    attributes[0] = {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, 0};
    attributes[1] = {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_HALF4, kGpuNormalOffset};
    attributes[2] = {2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, kGpuUvOffset};
    attributes[3] = {3, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT, kGpuAlphaOffset};
    attributes[4] = {6, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, kGpuLightUvOffset};
    attributes[5] = {7, 1, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, kGpuColorOffset};
    attributes[6] = {8, 1, SDL_GPU_VERTEXELEMENTFORMAT_HALF4, kGpuTangentOffset};
    attributes[7] = {4, 2, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4, 0};
    attributes[8] = {5, 2, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 4};
    attributes[9] = {9, 2, SDL_GPU_VERTEXELEMENTFORMAT_UINT, 4 + 4 * sizeof(float)};
    attributes[10] = {10, 2, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, kSkinEyeOffset};
}

// The unskinned layout, with the rows of each instance's place in slot 2 (see Place).
constexpr Uint32 kRepeatedAttributes = 10;
void repeatedVertexLayout(SDL_GPUVertexBufferDescription (&buffers)[3], SDL_GPUVertexAttribute (&attributes)[11]) {
    sceneVertexLayout(buffers, attributes);
    buffers[2].pitch = sizeof(Place);
    buffers[2].input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE;
    attributes[7] = {4, 2, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 0};
    attributes[8] = {5, 2, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 4 * sizeof(float)};
    attributes[9] = {9, 2, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 8 * sizeof(float)};
}

SDL_GPUSampleCount sampleCount(int samples) {
    return samples >= 8 ? SDL_GPU_SAMPLECOUNT_8 : samples >= 4 ? SDL_GPU_SAMPLECOUNT_4 : samples >= 2 ? SDL_GPU_SAMPLECOUNT_2 : SDL_GPU_SAMPLECOUNT_1;
}

} // namespace

void SdlGpuRenderer::create(const std::filesystem::path& shaderFolder) {
    SDL_GPUBufferCreateInfo none{};
    none.usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ;
    none.size = 16;
    noMorphs_ = SDL_CreateGPUBuffer(device_, &none);
    if (noMorphs_ == nullptr) {
        throw sdlError("GPU buffer");
    }
    shaderFolder_ = shaderFolder;
    mostSmoothSamples_ = askMostSmoothEdgeSamples();
    makeSamplers();
    makePassPipelines(single_, 1);
    makeScenePipelines(shaderFolder_, picture_, 1, true);
    makePoolPipeline(shaderFolder_, picture_, 1, true);
    makePondPipeline(shaderFolder_, picture_, 1, true);
    makeImposterPipelines(shaderFolder_, cutImposters_, 1, true);
    makeCausticsPipelines(shaderFolder);
    makeShadowPipelines(shaderFolder);
    SDL_GPUTextureCreateInfo blank{};
    blank.type = SDL_GPU_TEXTURETYPE_2D;
    blank.format = kOcclusionFormat;
    blank.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    blank.width = blank.height = 1;
    blank.layer_count_or_depth = 1;
    blank.num_levels = 1;
    noOcclusion_ = SDL_CreateGPUTexture(device_, &blank);
    if (noOcclusion_ == nullptr) {
        throw sdlError("GPU texture");
    }
}

void SdlGpuRenderer::makePassPipelines(PassPipelines& out, int samples) {
    const std::filesystem::path& shaders = shaderFolder_;
    makeScenePipelines(shaders, out, samples);
    makeSpritePipeline(shaders, out, samples);
    makeParticlePipelines(shaders, out, samples);
    makeTerrainPipeline(shaders, out, samples);
    makeRoadPipeline(shaders, out, samples);
    makeImposterPipelines(shaders, out, samples);
    makeSkyPipeline(shaders, out, samples);
    makeWaterPipeline(shaders, out, samples);
    makePoolPipeline(shaders, out, samples);
    makeSeaPipeline(shaders, out, samples);
    makePondPipeline(shaders, out, samples);
    makeMirrorPipeline(shaders, out, samples);
}

void SdlGpuRenderer::releasePassPipelines(PassPipelines& pipelines) {
    const auto release = [&](SDL_GPUGraphicsPipeline* p) {
        if (p) {
            SDL_ReleaseGPUGraphicsPipeline(device_, p);
        }
    };
    for (auto* set : {&pipelines.scene, &pipelines.skinnedScene}) {
        for (auto& row : *set) {
            std::for_each(std::begin(row), std::end(row), release);
        }
    }
    for (auto& row : pipelines.repeatedScene) {
        std::for_each(std::begin(row), std::end(row), release);
    }
    for (auto& holes : pipelines.depthFirst) {
        for (auto& row : holes) {
            std::for_each(std::begin(row), std::end(row), release);
        }
    }
    std::for_each(pipelines.particles.begin(), pipelines.particles.end(), release);
    for (auto* p : {pipelines.sprite, pipelines.censor, pipelines.terrain, pipelines.road, pipelines.imposterLight, pipelines.imposterTerrain, pipelines.imposterWall, pipelines.imposterRoof,
                    pipelines.imposterFadedWall, pipelines.imposterFadedRoof, pipelines.imposterSnow, pipelines.sky, pipelines.water, pipelines.pond, pipelines.pool, pipelines.sea, pipelines.mirror}) {
        release(p);
    }
    pipelines = {};
}

int SdlGpuRenderer::askMostSmoothEdgeSamples() const {
    const SDL_GPUTextureFormat color = SDL_GetGPUSwapchainTextureFormat(device_, window_);
    int most = 1;
    for (const int samples : {2, 4, 8}) {
        if (SDL_GPUTextureSupportsSampleCount(device_, color, sampleCount(samples)) && SDL_GPUTextureSupportsSampleCount(device_, SDL_GPU_TEXTUREFORMAT_D32_FLOAT, sampleCount(samples))) {
            most = samples;
        }
    }
    return most;
}

void SdlGpuRenderer::setSmoothEdges(int samples) {
    // A card with fewer samples than a saved choice takes what it has.
    const int most = std::min(samples, mostSmoothSamples_);
    const int wanted = most >= 8 ? 8 : most >= 4 ? 4 : most >= 2 ? 2 : 1;
    if (wanted == smoothSamples_) {
        return;
    }
    dropInset();
    releasePassPipelines(smooth_);
    for (DepthBuffer* buffer : {&smoothColor_, &smoothDepth_}) {
        if (buffer->texture) {
            SDL_ReleaseGPUTexture(device_, buffer->texture);
        }
        *buffer = {};
    }
    smoothSamples_ = 1;
    if (wanted == 1) {
        return;
    }
    try {
        makePassPipelines(smooth_, wanted);
        smoothSamples_ = wanted;
    } catch (const std::exception& error) {
        diag::warnOnce(std::string("smooth edges: ") + error.what());
        releasePassPipelines(smooth_);
    }
}

// The scene's pipelines, by skinned, two-sided and blending, and again clipping depth for the pools'
// reflection (see poolMirror).
void SdlGpuRenderer::makeScenePipelines(const std::filesystem::path& shaders, PassPipelines& out, int samples, bool gameAlpha) {
    const Shader vertex = loadShader(device_, shaders, "scene.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0);
    const Shader skinnedVertex = loadShader(device_, shaders, "skinned.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0, 1, 2);
    const Shader repeatedVertex = loadShader(device_, shaders, "scene_repeated.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0);
    const Shader fragment = loadShader(device_, shaders, "scene.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 16, 4, 2);

    if (kDepthRepeats && samples > 1) {
        const Shader holes = loadShader(device_, shaders, "ao_depth.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 2);
        const Shader solid = loadShader(device_, shaders, "ao_solid.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 0);
        SDL_GPUVertexBufferDescription buffers[3]{};
        SDL_GPUVertexAttribute attributes[11]{};
        SDL_GPUColorTargetDescription color{};
        color.format = SDL_GetGPUSwapchainTextureFormat(device_, window_);
        color.blend_state.enable_color_write_mask = true;
        color.blend_state.color_write_mask = 0;
        for (int kind = 0; kind < 3; ++kind) {
            kind == 2 ? repeatedVertexLayout(buffers, attributes) : sceneVertexLayout(buffers, attributes);
            for (int open = 0; open < 2; ++open) {
                for (int twoSided = 0; twoSided < 2; ++twoSided) {
                    SDL_GPUGraphicsPipelineCreateInfo info =
                        pipelineInfo(kind == 2 ? repeatedVertex : kind == 1 ? skinnedVertex : vertex, open ? holes : solid, buffers, kind > 0 ? 3 : 2, attributes,
                                     kind == 2 ? kRepeatedAttributes : kind == 1 ? 11 : 7, &color, sampleCount(samples));
                    info.rasterizer_state.cull_mode = twoSided ? SDL_GPU_CULLMODE_NONE : SDL_GPU_CULLMODE_BACK;
                    info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
                    out.depthFirst[open][kind][twoSided] = SDL_CreateGPUGraphicsPipeline(device_, &info);
                    if (out.depthFirst[open][kind][twoSided] == nullptr) {
                        throw sdlError("pipeline");
                    }
                }
            }
        }
    }
    // Only mirror images and views that cut at the far plane clip depth, always with one sample.
    for (int clip = 0; clip < (samples > 1 || gameAlpha ? 1 : 2); ++clip)
    for (int skinned = 0; skinned < 2; ++skinned)
    for (int twoSided = 0; twoSided < 2; ++twoSided) {
        for (int blend = 0; blend <= kAddsWritesDepth; ++blend) {
            const bool lines = blend == kWireframe || blend == kWireframeBehind;
            if (blend == kOpaqueOverDepth && (clip != 0 || gameAlpha)) {
                continue;
            }
            SDL_GPUVertexBufferDescription buffers[3]{};
            SDL_GPUVertexAttribute attributes[11]{};
            sceneVertexLayout(buffers, attributes);

            SDL_GPUColorTargetDescription color{};
            color.format = SDL_GetGPUSwapchainTextureFormat(device_, window_);
            if (blend == kDepthOnly) {
                color.blend_state.enable_color_write_mask = true;
                color.blend_state.color_write_mask = 0;
            } else if (blend && blend != kOpaqueOverDepth && blend != kCelOutline && !lines) {
                color.blend_state.enable_blend = true;
                const bool adds = blend == 2 || blend == 3 || blend == kAddsWritesDepth;
                color.blend_state.src_color_blendfactor = blend == 3 ? SDL_GPU_BLENDFACTOR_ONE : SDL_GPU_BLENDFACTOR_SRC_ALPHA;
                color.blend_state.dst_color_blendfactor = adds ? SDL_GPU_BLENDFACTOR_ONE : SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
                color.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
                color.blend_state.src_alpha_blendfactor = adds ? SDL_GPU_BLENDFACTOR_ZERO : SDL_GPU_BLENDFACTOR_ONE;
                color.blend_state.dst_alpha_blendfactor = adds ? SDL_GPU_BLENDFACTOR_ONE : SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
                color.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
                if (blend == kBrighten) {
                    color.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
                    color.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
                    color.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
                    color.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
                }
                if (gameAlpha) {
                    color.blend_state.src_alpha_blendfactor = color.blend_state.src_color_blendfactor;
                    color.blend_state.dst_alpha_blendfactor = color.blend_state.dst_color_blendfactor;
                }
            }

            SDL_GPUGraphicsPipelineCreateInfo info = pipelineInfo(skinned ? skinnedVertex : vertex, fragment, buffers, skinned ? 3 : 2, attributes, skinned ? 11 : 7, &color, sampleCount(samples));
            info.rasterizer_state.fill_mode = lines ? SDL_GPU_FILLMODE_LINE : SDL_GPU_FILLMODE_FILL;
            info.rasterizer_state.cull_mode = blend == kCelOutline ? SDL_GPU_CULLMODE_FRONT : twoSided || lines ? SDL_GPU_CULLMODE_NONE : SDL_GPU_CULLMODE_BACK;
            info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
            info.rasterizer_state.enable_depth_clip = clip != 0;
            info.depth_stencil_state.enable_depth_test = blend != kNoDepthTest;
            info.depth_stencil_state.enable_depth_write = blend == 0 || blend == 4 || blend == kDepthOnly || blend == kOverSurface ||
                                                          blend == kCelOutline || blend == kAddsWritesDepth;
            // Depth runs from 1 at the near plane to 0 at the far one, so a larger depth is nearer.
            if (blend == kOverSurface || blend == kWireframe) {
                info.rasterizer_state.enable_depth_bias = true;
                info.rasterizer_state.depth_bias_constant_factor = kOverSurfaceBias;
                info.rasterizer_state.depth_bias_slope_factor = blend == kWireframe ? kLinesSlope : 0.0f;
            } else if (blend == kWireframeBehind) {
                info.rasterizer_state.enable_depth_bias = true;
                info.rasterizer_state.depth_bias_constant_factor = kBehindBias;
                info.rasterizer_state.depth_bias_slope_factor = kBehindSlope;
            }
            auto& pipeline = (clip ? (skinned ? clippedSkinnedPipelines_ : clippedPipelines_) : (skinned ? out.skinnedScene : out.scene))[twoSided][blend];
            pipeline = SDL_CreateGPUGraphicsPipeline(device_, &info);
            if (pipeline == nullptr) {
                throw sdlError("pipeline");
            }
            if (!clip && !skinned && !gameAlpha && (blend == 0 || blend == kOpaqueOverDepth)) {
                repeatedVertexLayout(buffers, attributes);
                info.vertex_shader = repeatedVertex;
                info.vertex_input_state.num_vertex_buffers = 3;
                info.vertex_input_state.num_vertex_attributes = kRepeatedAttributes;
                auto& repeated = out.repeatedScene[twoSided][blend == 0 ? 0 : 1];
                repeated = SDL_CreateGPUGraphicsPipeline(device_, &info);
                if (repeated == nullptr) {
                    throw sdlError("pipeline");
                }
            }
        }
    }
}

// Particles, one pipeline for each way the effect script's draw keyword asks for. Depth runs from 1 at the
// near plane to 0 at the far one, so the game's inverted test keeps what is farther than the depth drawn.
void SdlGpuRenderer::makeParticlePipelines(const std::filesystem::path& shaders, PassPipelines& out, int samples) {
    using Block = effects::ParticleBlock;
    const Shader vertex = loadShader(device_, shaders, "particle.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0);
    const Shader fragment = loadShader(device_, shaders, "particle.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 1);
    SDL_GPUVertexBufferDescription buffer{};
    buffer.slot = 0;
    buffer.pitch = sizeof(scene::ParticleVertex);
    buffer.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
    SDL_GPUVertexAttribute attributes[3]{};
    attributes[0] = {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(scene::ParticleVertex, position)};
    attributes[1] = {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(scene::ParticleVertex, uv)};
    attributes[2] = {2, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, offsetof(scene::ParticleVertex, colour)};
    for (int draw = 0; draw < static_cast<int>(out.particles.size()); ++draw) {
        const bool added = draw == Block::Additive || draw == Block::AdditiveInvertDepth || draw == Block::AdditiveIgnoreDepth;
        const bool inverted = draw == Block::DecalInvertDepth || draw == Block::AdditiveInvertDepth;
        const bool ignores = draw == Block::DecalIgnoreDepth || draw == Block::AdditiveIgnoreDepth;
        SDL_GPUColorTargetDescription color{};
        color.format = SDL_GetGPUSwapchainTextureFormat(device_, window_);
        color.blend_state.enable_blend = true;
        color.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
        color.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
        if (draw == Block::Modulate) {
            color.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_DST_COLOR;
            color.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
            color.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
            color.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        } else {
            color.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
            color.blend_state.dst_color_blendfactor = added ? SDL_GPU_BLENDFACTOR_ONE : SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
            color.blend_state.src_alpha_blendfactor = added ? SDL_GPU_BLENDFACTOR_ZERO : SDL_GPU_BLENDFACTOR_ONE;
            color.blend_state.dst_alpha_blendfactor = added ? SDL_GPU_BLENDFACTOR_ONE : SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        }
        SDL_GPUGraphicsPipelineCreateInfo info = pipelineInfo(vertex, fragment, &buffer, 1, attributes, 3, &color, sampleCount(samples));
        info.rasterizer_state.enable_depth_clip = true;
        info.depth_stencil_state.enable_depth_test = !ignores;
        info.depth_stencil_state.enable_depth_write = draw == Block::DepthDecal;
        info.depth_stencil_state.compare_op = inverted ? SDL_GPU_COMPAREOP_LESS : SDL_GPU_COMPAREOP_GREATER_OR_EQUAL;
        out.particles[static_cast<std::size_t>(draw)] = SDL_CreateGPUGraphicsPipeline(device_, &info);
        if (out.particles[static_cast<std::size_t>(draw)] == nullptr) {
            throw sdlError("particle pipeline");
        }
    }
    // The blocks over naked Sims are particle corners too. They replace what is behind them, so the
    // scene's own alpha can't let the Sim show through.
    SDL_GPUColorTargetDescription solid{};
    solid.format = SDL_GetGPUSwapchainTextureFormat(device_, window_);
    SDL_GPUGraphicsPipelineCreateInfo info = pipelineInfo(vertex, fragment, &buffer, 1, attributes, 3, &solid, sampleCount(samples));
    info.depth_stencil_state.enable_depth_write = false;
    out.censor = SDL_CreateGPUGraphicsPipeline(device_, &info);
    if (out.censor == nullptr) {
        throw sdlError("censor pipeline");
    }
}

// Sprites: blended over everything, without depth.
void SdlGpuRenderer::makeSpritePipeline(const std::filesystem::path& shaders, PassPipelines& out, int samples) {
    const Shader spriteVertex = loadShader(device_, shaders, "ui.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0);
    const Shader spriteFragment = loadShader(device_, shaders, "ui.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 1);
    SDL_GPUVertexBufferDescription buffer{};
    buffer.slot = 0;
    buffer.pitch = kSpriteFloats * sizeof(float);
    buffer.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
    SDL_GPUVertexAttribute attributes[3]{};
    attributes[0] = {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, 0};
    attributes[1] = {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, 2 * sizeof(float)};
    attributes[2] = {2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 4 * sizeof(float)};
    SDL_GPUColorTargetDescription color{};
    color.format = SDL_GetGPUSwapchainTextureFormat(device_, window_);
    color.blend_state = blendBy(SDL_GPU_BLENDFACTOR_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA);
    SDL_GPUGraphicsPipelineCreateInfo info = pipelineInfo(spriteVertex, spriteFragment, &buffer, 1, attributes, 3, &color, sampleCount(samples));
    info.depth_stencil_state.enable_depth_test = false;
    info.depth_stencil_state.enable_depth_write = false;
    info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_INVALID;
    out.sprite = SDL_CreateGPUGraphicsPipeline(device_, &info);
    if (out.sprite == nullptr) {
        throw sdlError("sprite pipeline");
    }
}

// The samplers of scene textures: repeating, and clamped at the edges.
void SdlGpuRenderer::makeSamplers() {
    SDL_GPUSamplerCreateInfo sampler{};
    sampler.min_filter = SDL_GPU_FILTER_LINEAR;
    sampler.mag_filter = SDL_GPU_FILTER_LINEAR;
    sampler.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
    sampler.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
    sampler.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
    sampler.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
    sampler.max_lod = 1000;
    sampler.enable_anisotropy = true;
    sampler.max_anisotropy = 8;
    sampler_ = made(SDL_CreateGPUSampler(device_, &sampler), "GPU sampler");
    // The same without smaller levels, for the pools' caustics tile.
    sampler.max_lod = 0;
    causticsSampler_ = made(SDL_CreateGPUSampler(device_, &sampler), "GPU sampler");
    sampler.max_lod = 1000;
    // The same as the first, clamped at the edges (materials whose textures don't repeat).
    sampler.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sampler.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sampler.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    clampedSampler_ = made(SDL_CreateGPUSampler(device_, &sampler), "GPU sampler");
    // Sprites, drawn whole.
    SDL_GPUSamplerCreateInfo clamped{};
    clamped.min_filter = SDL_GPU_FILTER_LINEAR;
    clamped.mag_filter = SDL_GPU_FILTER_LINEAR;
    clamped.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    clamped.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    clamped.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    clamped.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    spriteSampler_ = made(SDL_CreateGPUSampler(device_, &clamped), "GPU sampler");
    // Road textures, the same with mip levels.
    clamped.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
    clamped.max_lod = 1000;
    clampedMips_ = made(SDL_CreateGPUSampler(device_, &clamped), "GPU sampler");
    // Imposter walls and slices.
    SDL_GPUSamplerCreateInfo point{};
    point.min_filter = SDL_GPU_FILTER_NEAREST;
    point.mag_filter = SDL_GPU_FILTER_NEAREST;
    point.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    point.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
    point.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
    point.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
    pointSampler_ = made(SDL_CreateGPUSampler(device_, &point), "GPU sampler");
}

// Neighborhood terrain: opaque, both sides (as the game draws it).
void SdlGpuRenderer::makeTerrainPipeline(const std::filesystem::path& shaders, PassPipelines& out, int samples) {
    const Shader terrainVertex = loadShader(device_, shaders, "terrain.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0);
    const Shader terrainFragment = loadShader(device_, shaders, "terrain.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 5);
    SDL_GPUVertexBufferDescription buffer{};
    buffer.slot = 0;
    buffer.pitch = 8 * sizeof(float);
    buffer.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
    SDL_GPUVertexAttribute attributes[3]{};
    attributes[0] = {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, 0};
    attributes[1] = {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, 3 * sizeof(float)};
    attributes[2] = {2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, 6 * sizeof(float)};
    SDL_GPUColorTargetDescription color{};
    color.format = SDL_GetGPUSwapchainTextureFormat(device_, window_);
    SDL_GPUGraphicsPipelineCreateInfo info = pipelineInfo(terrainVertex, terrainFragment, &buffer, 1, attributes, 3, &color, sampleCount(samples));
    out.terrain = SDL_CreateGPUGraphicsPipeline(device_, &info);
    if (out.terrain == nullptr) {
        throw sdlError("terrain pipeline");
    }
}

// Neighborhood roads: blended over the terrain they lie on.
void SdlGpuRenderer::makeRoadPipeline(const std::filesystem::path& shaders, PassPipelines& out, int samples) {
    const Shader roadVertex = loadShader(device_, shaders, "road.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0);
    const Shader roadFragment = loadShader(device_, shaders, "road.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 2);
    SDL_GPUVertexBufferDescription buffer{};
    buffer.slot = 0;
    buffer.pitch = 6 * sizeof(float);
    buffer.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
    SDL_GPUVertexAttribute attributes[3]{};
    attributes[0] = {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, 0};
    attributes[1] = {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, 3 * sizeof(float)};
    attributes[2] = {2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT, 5 * sizeof(float)};
    SDL_GPUColorTargetDescription color{};
    color.format = SDL_GetGPUSwapchainTextureFormat(device_, window_);
    color.blend_state = blendBy(SDL_GPU_BLENDFACTOR_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA);
    SDL_GPUGraphicsPipelineCreateInfo info = pipelineInfo(roadVertex, roadFragment, &buffer, 1, attributes, 3, &color, sampleCount(samples));
    out.road = SDL_CreateGPUGraphicsPipeline(device_, &info);
    if (out.road == nullptr) {
        throw sdlError("road pipeline");
    }
}

// Neighborhood lot imposters: one vertex layout, five ways of blending.
void SdlGpuRenderer::makeImposterPipelines(const std::filesystem::path& shaders, PassPipelines& out, int samples, bool cutsFar) {
    const Shader imposterVertex = loadShader(device_, shaders, "imposter.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0);
    const Shader imposterFragment = loadShader(device_, shaders, "imposter.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 2);
    SDL_GPUVertexBufferDescription buffer{};
    buffer.slot = 0;
    buffer.pitch = 7 * sizeof(float);
    buffer.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
    SDL_GPUVertexAttribute attributes[3]{};
    attributes[0] = {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, 0};
    attributes[1] = {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, 3 * sizeof(float)};
    attributes[2] = {2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, 5 * sizeof(float)};
    auto make = [&](bool blend, SDL_GPUBlendFactor source, bool depthWrite, bool cull, bool sameDepth = false) {
        SDL_GPUColorTargetDescription color{};
        color.format = SDL_GetGPUSwapchainTextureFormat(device_, window_);
        color.blend_state = blendBy(source, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, source, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA);
        color.blend_state.enable_blend = blend;
        SDL_GPUGraphicsPipelineCreateInfo info = pipelineInfo(imposterVertex, imposterFragment, &buffer, 1, attributes, 3, &color, sampleCount(samples));
        info.rasterizer_state.cull_mode = cull ? SDL_GPU_CULLMODE_BACK : SDL_GPU_CULLMODE_NONE;
        info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
        info.rasterizer_state.enable_depth_clip = cutsFar;
        info.depth_stencil_state.enable_depth_write = depthWrite;
        if (sameDepth) {
            info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_EQUAL;
        }
        SDL_GPUGraphicsPipeline* p = SDL_CreateGPUGraphicsPipeline(device_, &info);
        if (p == nullptr) {
            throw sdlError("imposter pipeline");
        }
        return p;
    };
    // Terrain: its light map multiplies what is under it, then its texture (alpha premultiplied)
    // goes over. Neither writes depth. Walls and slices: premultiplied, writing depth. Roofs:
    // opaque and two-sided. A fading imposter's walls and roofs blend by their alpha without
    // writing depth, as the game's imposter scripts draw them with a shape colour.
    out.imposterLight = make(true, SDL_GPU_BLENDFACTOR_DST_COLOR, false, true);
    out.imposterTerrain = make(true, SDL_GPU_BLENDFACTOR_ONE, false, true);
    out.imposterWall = make(true, SDL_GPU_BLENDFACTOR_ONE, true, true);
    out.imposterRoof = make(false, SDL_GPU_BLENDFACTOR_ONE, true, false);
    out.imposterFadedWall = make(true, SDL_GPU_BLENDFACTOR_SRC_ALPHA, false, true);
    out.imposterFadedRoof = make(true, SDL_GPU_BLENDFACTOR_SRC_ALPHA, false, false);
    out.imposterSnow = make(true, SDL_GPU_BLENDFACTOR_SRC_ALPHA, false, true, true);
}

// The sky seen in the neighborhood water: behind everything, no depth.
void SdlGpuRenderer::makeSkyPipeline(const std::filesystem::path& shaders, PassPipelines& out, int samples) {
    const Shader skyVertex = loadShader(device_, shaders, "sky.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
    const Shader skyFragment = loadShader(device_, shaders, "sky.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 1);
    SDL_GPUColorTargetDescription color{};
    color.format = SDL_GetGPUSwapchainTextureFormat(device_, window_);
    SDL_GPUGraphicsPipelineCreateInfo info = pipelineInfo(skyVertex, skyFragment, nullptr, 0, nullptr, 0, &color, sampleCount(samples));
    info.depth_stencil_state.enable_depth_test = false;
    info.depth_stencil_state.enable_depth_write = false;
    info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_INVALID;
    out.sky = SDL_CreateGPUGraphicsPipeline(device_, &info);
    if (out.sky == nullptr) {
        throw sdlError("sky pipeline");
    }
}

// The neighborhood water sheet: blended over what is below, testing depth without writing it.
void SdlGpuRenderer::makeWaterPipeline(const std::filesystem::path& shaders, PassPipelines& out, int samples) {
    const Shader waterVertex = loadShader(device_, shaders, "water.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0);
    const Shader waterFragment = loadShader(device_, shaders, "water.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 2);
    SDL_GPUVertexBufferDescription buffer{};
    buffer.slot = 0;
    buffer.pitch = 5 * sizeof(float);
    buffer.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
    SDL_GPUVertexAttribute attributes[2]{};
    attributes[0] = {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, 0};
    attributes[1] = {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, 3 * sizeof(float)};
    SDL_GPUColorTargetDescription color{};
    color.format = SDL_GetGPUSwapchainTextureFormat(device_, window_);
    color.blend_state = blendBy(SDL_GPU_BLENDFACTOR_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA);
    SDL_GPUGraphicsPipelineCreateInfo info = pipelineInfo(waterVertex, waterFragment, &buffer, 1, attributes, 2, &color, sampleCount(samples));
    info.depth_stencil_state.enable_depth_write = false;
    out.water = SDL_CreateGPUGraphicsPipeline(device_, &info);
    if (out.water == nullptr) {
        throw sdlError("water pipeline");
    }
}

// The water in a lot's ponds: the scene's positions, normals, texture coordinates and alphas,
// blended (premultiplied) over what is below and writing depth, as the game's first water pass does.
void SdlGpuRenderer::makePondPipeline(const std::filesystem::path& shaders, PassPipelines& out, int samples, bool gameAlpha) {
    const Shader vertex = loadShader(device_, shaders, "pond.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0);
    const Shader fragment = loadShader(device_, shaders, "pond.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 3, 1);
    SDL_GPUVertexBufferDescription buffers[3]{};
    SDL_GPUVertexAttribute attributes[11]{};
    sceneVertexLayout(buffers, attributes);
    SDL_GPUColorTargetDescription color{};
    color.format = SDL_GetGPUSwapchainTextureFormat(device_, window_);
    color.blend_state.enable_blend = true;
    // With `gameAlpha` each of the game's two passes is drawn by itself, blended by its alpha.
    const SDL_GPUBlendFactor source = gameAlpha ? SDL_GPU_BLENDFACTOR_SRC_ALPHA : SDL_GPU_BLENDFACTOR_ONE;
    color.blend_state.src_color_blendfactor = source;
    color.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    color.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
    color.blend_state.src_alpha_blendfactor = source;
    color.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    color.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
    SDL_GPUGraphicsPipelineCreateInfo info = pipelineInfo(vertex, fragment, buffers, 1, attributes, 4, &color, sampleCount(samples));
    out.pond = SDL_CreateGPUGraphicsPipeline(device_, &info);
    if (out.pond == nullptr) {
        throw sdlError("pond pipeline");
    }
}

// A pool's water surface: the scene's positions and normals, blended over what is below, testing
// depth without writing it, as the game's pool water material does.
void SdlGpuRenderer::makePoolPipeline(const std::filesystem::path& shaders, PassPipelines& out, int samples, bool gameAlpha) {
    const Shader vertex = loadShader(device_, shaders, "pool.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0);
    const Shader fragment = loadShader(device_, shaders, "pool.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 0);
    SDL_GPUVertexBufferDescription buffers[3]{};
    SDL_GPUVertexAttribute attributes[11]{};
    sceneVertexLayout(buffers, attributes);
    SDL_GPUColorTargetDescription color{};
    color.format = SDL_GetGPUSwapchainTextureFormat(device_, window_);
    color.blend_state = blendBy(SDL_GPU_BLENDFACTOR_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, gameAlpha ? SDL_GPU_BLENDFACTOR_SRC_ALPHA : SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA);
    SDL_GPUGraphicsPipelineCreateInfo info = pipelineInfo(vertex, fragment, buffers, 1, attributes, 2, &color, sampleCount(samples));
    info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_BACK;
    info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
    info.depth_stencil_state.enable_depth_write = false;
    out.pool = SDL_CreateGPUGraphicsPipeline(device_, &info);
    if (out.pool == nullptr) {
        throw sdlError("pool pipeline");
    }
}

// A mirror's glass: the scene's positions, opaque, testing and writing depth as the scene's opaque
// surfaces do.
void SdlGpuRenderer::makeMirrorPipeline(const std::filesystem::path& shaders, PassPipelines& out, int samples) {
    const Shader vertex = loadShader(device_, shaders, "mirror.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0);
    const Shader fragment = loadShader(device_, shaders, "mirror.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0);
    SDL_GPUVertexBufferDescription buffers[3]{};
    SDL_GPUVertexAttribute attributes[11]{};
    sceneVertexLayout(buffers, attributes);
    SDL_GPUColorTargetDescription color{};
    color.format = SDL_GetGPUSwapchainTextureFormat(device_, window_);
    SDL_GPUGraphicsPipelineCreateInfo info = pipelineInfo(vertex, fragment, buffers, 1, attributes, 1, &color, sampleCount(samples));
    info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_BACK;
    info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
    out.mirror = SDL_CreateGPUGraphicsPipeline(device_, &info);
    if (out.mirror == nullptr) {
        throw sdlError("mirror pipeline");
    }
}

// A beach lot's sea: the scene's positions, normals, texture coordinates and alphas, blended over
// what is below, testing depth without writing it, as the game's lotSkirtSea material does.
void SdlGpuRenderer::makeSeaPipeline(const std::filesystem::path& shaders, PassPipelines& out, int samples) {
    const Shader vertex = loadShader(device_, shaders, "sea.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0);
    const Shader fragment = loadShader(device_, shaders, "sea.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 0);
    SDL_GPUVertexBufferDescription buffers[3]{};
    SDL_GPUVertexAttribute attributes[11]{};
    sceneVertexLayout(buffers, attributes);
    SDL_GPUColorTargetDescription color{};
    color.format = SDL_GetGPUSwapchainTextureFormat(device_, window_);
    color.blend_state = blendBy(SDL_GPU_BLENDFACTOR_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA);
    SDL_GPUGraphicsPipelineCreateInfo info = pipelineInfo(vertex, fragment, buffers, 1, attributes, 4, &color, sampleCount(samples));
    info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_BACK;
    info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
    info.depth_stencil_state.enable_depth_write = false;
    out.sea = SDL_CreateGPUGraphicsPipeline(device_, &info);
    if (out.sea == nullptr) {
        throw sdlError("sea pipeline");
    }
}

// Ambient occlusion: its depth pass, then how open each pixel is and its blur, over the whole target.
void SdlGpuRenderer::makeOcclusionPipelines() {
    const std::filesystem::path& shaders = shaderFolder_;
    const Shader vertex = loadShader(device_, shaders, "scene.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0);
    const Shader skinnedVertex = loadShader(device_, shaders, "skinned.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0, 1, 2);
    const Shader repeatedVertex = loadShader(device_, shaders, "scene_repeated.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0);
    const Shader depthFragment = loadShader(device_, shaders, "ao_depth.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 2);
    const Shader solidFragment = loadShader(device_, shaders, "ao_solid.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 0);
    const Shader screenVertex = loadShader(device_, shaders, "sky.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
    const Shader occlusionFragment = loadShader(device_, shaders, "ao.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 2);
    const Shader blurFragment = loadShader(device_, shaders, "ao_blur.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 0);
    const Shader upsampleFragment = loadShader(device_, shaders, "ao_upsample.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 3, 0);
    const Shader halfDepthFragment = loadShader(device_, shaders, "ao_halfdepth.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0);
    const Shader bounceFragment = loadShader(device_, shaders, "bounce.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 1, 3);
    const Shader bounceUpFragment = loadShader(device_, shaders, "bounce_up.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 4, 0);

    SDL_GPUVertexBufferDescription buffers[3]{};
    SDL_GPUVertexAttribute attributes[11]{};
    SDL_GPUColorTargetDescription normals{};
    normals.format = kOcclusionNormalFormat;
    for (int kind = 0; kind < 3; ++kind) {
        const bool skinned = kind == 1, repeated = kind == 2;
        repeated ? repeatedVertexLayout(buffers, attributes) : sceneVertexLayout(buffers, attributes);
        for (int twoSided = 0; twoSided < 2; ++twoSided) {
            SDL_GPUGraphicsPipelineCreateInfo info = pipelineInfo(repeated ? repeatedVertex : skinned ? skinnedVertex : vertex, depthFragment, buffers, kind > 0 ? 3 : 2,
                                                                  attributes, repeated ? kRepeatedAttributes : skinned ? 11 : 7, &normals, SDL_GPU_SAMPLECOUNT_1);
            info.rasterizer_state.cull_mode = twoSided ? SDL_GPU_CULLMODE_NONE : SDL_GPU_CULLMODE_BACK;
            info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
            occlusion_.depthPipelines[kind][twoSided] = SDL_CreateGPUGraphicsPipeline(device_, &info);
            info.fragment_shader = solidFragment;
            occlusion_.solidPipelines[kind][twoSided] = SDL_CreateGPUGraphicsPipeline(device_, &info);
        }
    }
    SDL_GPUColorTargetDescription color{};
    color.format = kOcclusionFormat;
    SDL_GPUGraphicsPipelineCreateInfo info = pipelineInfo(screenVertex, occlusionFragment, nullptr, 0, nullptr, 0, &color, SDL_GPU_SAMPLECOUNT_1);
    info.depth_stencil_state.enable_depth_test = false;
    info.depth_stencil_state.enable_depth_write = false;
    info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_INVALID;
    info.target_info.depth_stencil_format = SDL_GPU_TEXTUREFORMAT_INVALID;
    info.target_info.has_depth_stencil_target = false;
    occlusion_.occlusionPipeline = SDL_CreateGPUGraphicsPipeline(device_, &info);
    info.fragment_shader = blurFragment;
    occlusion_.blurPipeline = SDL_CreateGPUGraphicsPipeline(device_, &info);
    info.fragment_shader = upsampleFragment;
    occlusion_.upsamplePipeline = SDL_CreateGPUGraphicsPipeline(device_, &info);
    color.format = kHalfDepthFormat;
    info.fragment_shader = halfDepthFragment;
    occlusion_.halfDepthPipeline = SDL_CreateGPUGraphicsPipeline(device_, &info);
    color.format = kBounceFormat;
    info.fragment_shader = bounceFragment;
    occlusion_.bouncePipeline = SDL_CreateGPUGraphicsPipeline(device_, &info);
    info.fragment_shader = bounceUpFragment;
    occlusion_.bounceUpPipeline = SDL_CreateGPUGraphicsPipeline(device_, &info);
    bool all = occlusion_.occlusionPipeline != nullptr && occlusion_.blurPipeline != nullptr && occlusion_.upsamplePipeline != nullptr &&
               occlusion_.halfDepthPipeline != nullptr && occlusion_.bouncePipeline != nullptr && occlusion_.bounceUpPipeline != nullptr;
    for (auto* rows : {occlusion_.depthPipelines, occlusion_.solidPipelines}) {
        for (int kind = 0; kind < 3; ++kind) {
            all = all && rows[kind][0] != nullptr && rows[kind][1] != nullptr;
        }
    }
    if (!all) {
        throw sdlError("ambient occlusion pipeline");
    }
}

// The filming cheats: their blur, the bloom blended over the view, and the view drawn into the frame.
void SdlGpuRenderer::makeFilmPipelines() {
    const Shader vertex = loadShader(device_, shaderFolder_, "sky.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
    const Shader blur = loadShader(device_, shaderFolder_, "film_blur.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 1);
    const Shader bloom = loadShader(device_, shaderFolder_, "film_bloom.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 1);
    const Shader view = loadShader(device_, shaderFolder_, "film_view.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 3);
    SDL_GPUColorTargetDescription color{};
    color.format = kFilmBlurFormat;
    SDL_GPUGraphicsPipelineCreateInfo info = pipelineInfo(vertex, blur, nullptr, 0, nullptr, 0, &color, SDL_GPU_SAMPLECOUNT_1);
    info.depth_stencil_state.enable_depth_test = false;
    info.depth_stencil_state.enable_depth_write = false;
    info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_INVALID;
    info.target_info.depth_stencil_format = SDL_GPU_TEXTUREFORMAT_INVALID;
    info.target_info.has_depth_stencil_target = false;
    film_.blur = SDL_CreateGPUGraphicsPipeline(device_, &info);
    color.format = SDL_GetGPUSwapchainTextureFormat(device_, window_);
    info.fragment_shader = view;
    film_.view = SDL_CreateGPUGraphicsPipeline(device_, &info);
    info.fragment_shader = bloom;
    color.blend_state = blendBy(SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ZERO, SDL_GPU_BLENDFACTOR_ONE);
    film_.bloom = SDL_CreateGPUGraphicsPipeline(device_, &info);
    const Shader cover = loadShader(device_, shaderFolder_, "film_cover.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 1);
    info.fragment_shader = cover;
    constexpr std::array<std::pair<SDL_GPUBlendFactor, SDL_GPUBlendFactor>, 4> kModes{{{SDL_GPU_BLENDFACTOR_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ONE},
                                                                                       {SDL_GPU_BLENDFACTOR_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA},
                                                                                       {SDL_GPU_BLENDFACTOR_DST_COLOR, SDL_GPU_BLENDFACTOR_ZERO},
                                                                                       {SDL_GPU_BLENDFACTOR_DST_COLOR, SDL_GPU_BLENDFACTOR_ONE}}};
    for (std::size_t mode = 0; mode < kModes.size(); ++mode) {
        color.blend_state = blendBy(kModes[mode].first, kModes[mode].second, SDL_GPU_BLENDFACTOR_ZERO, SDL_GPU_BLENDFACTOR_ONE);
        film_.covers[mode] = SDL_CreateGPUGraphicsPipeline(device_, &info);
    }
    if (film_.blur == nullptr || film_.view == nullptr || film_.bloom == nullptr || std::ranges::count(film_.covers, nullptr) != 0) {
        throw sdlError("filming effects pipeline");
    }
}

// The pools' caustics: the tile drawn over its whole target, and the shadow map, where the nearest
// depth along the sun wins.
void SdlGpuRenderer::makeCausticsPipelines(const std::filesystem::path& shaders) {
    constexpr SDL_GPUTextureFormat kTile = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, kDepth = SDL_GPU_TEXTUREFORMAT_R32_FLOAT;
    const Shader tileVertex = loadShader(device_, shaders, "sky.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
    const Shader tileFragment = loadShader(device_, shaders, "caustics.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 1);
    SDL_GPUColorTargetDescription tile{};
    tile.format = kTile;
    SDL_GPUGraphicsPipelineCreateInfo info = pipelineInfo(tileVertex, tileFragment, nullptr, 0, nullptr, 0, &tile, SDL_GPU_SAMPLECOUNT_1);
    info.depth_stencil_state.enable_depth_test = false;
    info.depth_stencil_state.enable_depth_write = false;
    info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_INVALID;
    info.target_info.depth_stencil_format = SDL_GPU_TEXTUREFORMAT_INVALID;
    info.target_info.has_depth_stencil_target = false;
    causticsPipeline_ = SDL_CreateGPUGraphicsPipeline(device_, &info);

    const Shader vertex = loadShader(device_, shaders, "scene.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0);
    const Shader skinnedVertex = loadShader(device_, shaders, "skinned.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0, 1, 2);
    const Shader depthFragment = loadShader(device_, shaders, "pool_shadow.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 0);
    SDL_GPUColorTargetDescription depth{};
    depth.format = kDepth;
    SDL_GPUVertexBufferDescription buffers[3]{};
    SDL_GPUVertexAttribute attributes[11]{};
    sceneVertexLayout(buffers, attributes);
    for (int skinned = 0; skinned < 2; ++skinned) {
        info = {};
        info.vertex_shader = skinned ? skinnedVertex : vertex;
        info.fragment_shader = depthFragment;
        info.vertex_input_state.vertex_buffer_descriptions = buffers;
        info.vertex_input_state.num_vertex_buffers = skinned ? 3 : 2;
        info.vertex_input_state.vertex_attributes = attributes;
        info.vertex_input_state.num_vertex_attributes = skinned ? 11 : 7;
        info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        info.rasterizer_state.enable_depth_clip = true;
        info.depth_stencil_state.enable_depth_test = true;
        info.depth_stencil_state.enable_depth_write = true;
        info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS;
        info.target_info.color_target_descriptions = &depth;
        info.target_info.num_color_targets = 1;
        info.target_info.depth_stencil_format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
        info.target_info.has_depth_stencil_target = true;
        (skinned ? poolShadowSkinnedPipeline_ : poolShadowPipeline_) = SDL_CreateGPUGraphicsPipeline(device_, &info);
    }
    if (causticsPipeline_ == nullptr || poolShadowPipeline_ == nullptr || poolShadowSkinnedPipeline_ == nullptr) {
        throw sdlError("caustics pipeline");
    }
    SDL_GPUTextureCreateInfo texture{};
    texture.type = SDL_GPU_TEXTURETYPE_2D;
    texture.layer_count_or_depth = 1;
    texture.num_levels = 1;
    texture.format = kTile;
    texture.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    texture.width = texture.height = kCausticsTile;
    texture.num_levels = static_cast<Uint32>(std::bit_width(kCausticsTile));
    causticsTile_ = SDL_CreateGPUTexture(device_, &texture);
    texture.num_levels = 1;
    texture.format = kDepth;
    texture.width = texture.height = kPoolShadowMap;
    poolShadow_ = SDL_CreateGPUTexture(device_, &texture);
    texture.format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    texture.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    poolShadowDepth_ = SDL_CreateGPUTexture(device_, &texture);
    if (causticsTile_ == nullptr || poolShadow_ == nullptr || poolShadowDepth_ == nullptr) {
        throw sdlError("caustics textures");
    }
}

SdlGpuRenderer::CasterPipelines SdlGpuRenderer::makeCasterPipelines(bool keepNearer, bool smallDepth) {
    CasterPipelines out;
    const Shader vertex = loadShader(device_, shaderFolder_, "scene.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0);
    const Shader skinnedVertex = loadShader(device_, shaderFolder_, "skinned.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0, 1, 2);
    const Shader fragment = loadShader(device_, shaderFolder_, "sun_caster.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 2);
    SDL_GPUVertexBufferDescription buffers[3]{};
    SDL_GPUVertexAttribute attributes[11]{};
    sceneVertexLayout(buffers, attributes);
    for (const bool skinned : {false, true}) {
        SDL_GPUGraphicsPipelineCreateInfo info{};
        info.vertex_shader = skinned ? skinnedVertex : vertex;
        info.fragment_shader = fragment;
        info.vertex_input_state.vertex_buffer_descriptions = buffers;
        info.vertex_input_state.num_vertex_buffers = skinned ? 3 : 2;
        info.vertex_input_state.vertex_attributes = attributes;
        info.vertex_input_state.num_vertex_attributes = skinned ? 11 : 7;
        info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        info.rasterizer_state.enable_depth_clip = !keepNearer;
        info.depth_stencil_state.enable_depth_test = true;
        info.depth_stencil_state.enable_depth_write = true;
        info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS;
        info.target_info.depth_stencil_format = smallDepth ? SDL_GPU_TEXTUREFORMAT_D16_UNORM : SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
        info.target_info.has_depth_stencil_target = true;
        (skinned ? out.skinned : out.plain) = SDL_CreateGPUGraphicsPipeline(device_, &info);
    }
    return out;
}

void SdlGpuRenderer::makeLampMap(const LampLayout& layout) {
    constexpr SDL_GPUTextureFormat kDepth = SDL_GPU_TEXTUREFORMAT_D16_UNORM;
    SDL_GPUTextureCreateInfo texture{};
    texture.type = SDL_GPU_TEXTURETYPE_2D;
    texture.format = kDepth;
    texture.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    texture.width = layout.width();
    texture.height = layout.height();
    texture.layer_count_or_depth = 1;
    texture.num_levels = 1;
    lampMap_.depth = SDL_CreateGPUTexture(device_, &texture);
    if (lampMap_.depth == nullptr) {
        throw sdlError("lamp shadow texture");
    }
    lampMap_.layout = layout;
    lampMap_.drawn = {};
    lampMap_.simDrawn = {};
    if (lampMap_.wipe != nullptr) {
        return;
    }
    lampMap_.pipelines = makeCasterPipelines(false, true);
    const Shader wholeView = loadShader(device_, shaderFolder_, "sky.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
    const Shader nothing = loadShader(device_, shaderFolder_, "shadow_caster.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 0);
    SDL_GPUGraphicsPipelineCreateInfo wipe{};
    wipe.vertex_shader = wholeView;
    wipe.fragment_shader = nothing;
    wipe.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    wipe.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    wipe.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    wipe.rasterizer_state.enable_depth_clip = true;
    wipe.depth_stencil_state.enable_depth_test = true;
    wipe.depth_stencil_state.enable_depth_write = true;
    wipe.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_ALWAYS;
    wipe.target_info.depth_stencil_format = kDepth;
    wipe.target_info.has_depth_stencil_target = true;
    lampMap_.wipe = SDL_CreateGPUGraphicsPipeline(device_, &wipe);
    if (lampMap_.pipelines.plain == nullptr || lampMap_.pipelines.skinned == nullptr || lampMap_.wipe == nullptr) {
        throw sdlError("lamp shadow pipeline");
    }
}

void SdlGpuRenderer::makeSunMap() {
    const CasterPipelines made = makeCasterPipelines(true, false);
    sunMap_.pipeline = made.plain;
    sunMap_.skinnedPipeline = made.skinned;
    if (sunMap_.pipeline == nullptr || sunMap_.skinnedPipeline == nullptr) {
        throw sdlError("sun shadow pipeline");
    }
    SDL_GPUTextureCreateInfo texture{};
    texture.type = SDL_GPU_TEXTURETYPE_2D;
    texture.format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    texture.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    texture.width = texture.height = kSunMap;
    texture.layer_count_or_depth = 1;
    texture.num_levels = 1;
    sunMap_.depth = SDL_CreateGPUTexture(device_, &texture);
    if (sunMap_.depth == nullptr) {
        throw sdlError("sun shadow texture");
    }
}

// The Sims' shadow pictures: each Sim drawn flat into its tile without depth, then the tiles blurred
// into a second atlas. The atlases are made once.
void SdlGpuRenderer::makeShadowPipelines(const std::filesystem::path& shaders) {
    constexpr SDL_GPUTextureFormat kFormat = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    const Shader casterVertex = loadShader(device_, shaders, "skinned.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0, 1, 2);
    const Shader casterFragment = loadShader(device_, shaders, "shadow_caster.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 0);
    const Shader blurVertex = loadShader(device_, shaders, "sky.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
    const Shader blurFragment = loadShader(device_, shaders, "shadow_blur.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 1);
    SDL_GPUColorTargetDescription color{};
    color.format = kFormat;
    SDL_GPUVertexBufferDescription buffers[3]{};
    SDL_GPUVertexAttribute attributes[11]{};
    sceneVertexLayout(buffers, attributes);
    SDL_GPUGraphicsPipelineCreateInfo info = pipelineInfo(casterVertex, casterFragment, buffers, 3, attributes, 11, &color, SDL_GPU_SAMPLECOUNT_1);
    info.depth_stencil_state.enable_depth_test = false;
    info.depth_stencil_state.enable_depth_write = false;
    info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_INVALID;
    info.target_info.depth_stencil_format = SDL_GPU_TEXTUREFORMAT_INVALID;
    info.target_info.has_depth_stencil_target = false;
    shadowCasterPipeline_ = SDL_CreateGPUGraphicsPipeline(device_, &info);
    info = {};
    info.vertex_shader = blurVertex;
    info.fragment_shader = blurFragment;
    info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    info.target_info.color_target_descriptions = &color;
    info.target_info.num_color_targets = 1;
    shadowBlurPipeline_ = SDL_CreateGPUGraphicsPipeline(device_, &info);
    if (shadowCasterPipeline_ == nullptr || shadowBlurPipeline_ == nullptr) {
        throw sdlError("shadow pipeline");
    }
    SDL_GPUTextureCreateInfo texture{};
    texture.type = SDL_GPU_TEXTURETYPE_2D;
    texture.format = kFormat;
    texture.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    // shadow_blur.frag and scene.frag are written for this size: 4 tiles across of 128 texels.
    static_assert(scene::simshadows::kResolution == 128 && kShadowTilesAcross == 4);
    texture.width = texture.height = scene::simshadows::kResolution * kShadowTilesAcross;
    texture.layer_count_or_depth = 1;
    texture.num_levels = 1;
    shadowPictures_ = SDL_CreateGPUTexture(device_, &texture);
    shadowBlurred_ = SDL_CreateGPUTexture(device_, &texture);
    SDL_GPUSamplerCreateInfo sampler{};
    sampler.min_filter = SDL_GPU_FILTER_LINEAR;
    sampler.mag_filter = SDL_GPU_FILTER_LINEAR;
    sampler.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    sampler.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sampler.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sampler.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    shadowSampler_ = SDL_CreateGPUSampler(device_, &sampler);
    sampler.min_filter = SDL_GPU_FILTER_NEAREST;
    sampler.mag_filter = SDL_GPU_FILTER_NEAREST;
    shadowPoint_ = SDL_CreateGPUSampler(device_, &sampler);
    sampler.mag_filter = SDL_GPU_FILTER_LINEAR;
    smoothNear_ = SDL_CreateGPUSampler(device_, &sampler);
    sampler.min_filter = SDL_GPU_FILTER_LINEAR;
    sampler.mag_filter = SDL_GPU_FILTER_NEAREST;
    smoothFar_ = SDL_CreateGPUSampler(device_, &sampler);
    if (shadowPictures_ == nullptr || shadowBlurred_ == nullptr || shadowSampler_ == nullptr || shadowPoint_ == nullptr || smoothNear_ == nullptr ||
        smoothFar_ == nullptr) {
        throw sdlError("shadow pictures");
    }
    makeObjectShadowPipelines(shaders);
}

// The lot objects' pictures from the sun: their models drawn flat into a scratch picture, then
// blurred into the atlas, and the list and grid the scene's fragment shader reads.
void SdlGpuRenderer::makeObjectShadowPipelines(const std::filesystem::path& shaders) {
    constexpr SDL_GPUTextureFormat kFormat = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    const Shader casterVertex = loadShader(device_, shaders, "scene.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0);
    const Shader casterFragment = loadShader(device_, shaders, "shadow_caster.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 0);
    const Shader blurVertex = loadShader(device_, shaders, "sky.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
    const Shader blurFragment = loadShader(device_, shaders, "object_blur.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1);
    SDL_GPUColorTargetDescription color{};
    color.format = kFormat;
    SDL_GPUVertexBufferDescription buffers[3]{};
    SDL_GPUVertexAttribute attributes[11]{};
    sceneVertexLayout(buffers, attributes);
    SDL_GPUGraphicsPipelineCreateInfo info = pipelineInfo(casterVertex, casterFragment, buffers, 2, attributes, 7, &color, SDL_GPU_SAMPLECOUNT_1);
    info.depth_stencil_state.enable_depth_test = false;
    info.depth_stencil_state.enable_depth_write = false;
    info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_INVALID;
    info.target_info.depth_stencil_format = SDL_GPU_TEXTUREFORMAT_INVALID;
    info.target_info.has_depth_stencil_target = false;
    objectCasterPipeline_ = SDL_CreateGPUGraphicsPipeline(device_, &info);
    info = {};
    info.vertex_shader = blurVertex;
    info.fragment_shader = blurFragment;
    info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    info.target_info.color_target_descriptions = &color;
    info.target_info.num_color_targets = 1;
    objectBlurPipeline_ = SDL_CreateGPUGraphicsPipeline(device_, &info);
    if (objectCasterPipeline_ == nullptr || objectBlurPipeline_ == nullptr) {
        throw sdlError("object shadow pipeline");
    }
    SDL_GPUTextureCreateInfo texture{};
    texture.type = SDL_GPU_TEXTURETYPE_2D;
    texture.format = kFormat;
    texture.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    texture.layer_count_or_depth = 1;
    texture.num_levels = 1;
    texture.width = texture.height = scene::simshadows::kResolution;
    objectScratch_ = SDL_CreateGPUTexture(device_, &texture);
    // object_blur.frag and scene.frag are written for this size: 2048 texels square.
    static_assert(scene::simshadows::kResolution * kObjectTilesAcross == 2048);
    texture.width = texture.height = scene::simshadows::kResolution * kObjectTilesAcross;
    objectPictures_ = SDL_CreateGPUTexture(device_, &texture);
    texture.format = SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT;
    texture.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    texture.width = kObjectPlaceTexels;
    texture.height = static_cast<Uint32>(kMaxObjectPlaces);
    objectPlaces_ = SDL_CreateGPUTexture(device_, &texture);
    texture.width = kObjectGridTexels * kMaxObjectGrid;
    texture.height = kMaxObjectGrid;
    objectGrid_ = SDL_CreateGPUTexture(device_, &texture);
    texture.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    texture.width = kMaxObjectFloorTiles;
    texture.height = kMaxObjectFloorTiles * kMaxObjectFloorLevels;
    objectFloors_ = SDL_CreateGPUTexture(device_, &texture);
    if (objectScratch_ == nullptr || objectPictures_ == nullptr || objectPlaces_ == nullptr || objectGrid_ == nullptr || objectFloors_ == nullptr) {
        throw sdlError("object shadow pictures");
    }
}

} // namespace ts2::render
