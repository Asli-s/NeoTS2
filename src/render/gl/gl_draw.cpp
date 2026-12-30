#include "diag/timing.hpp"
#include "render/censor_cells.hpp"
#include "render/gl/gl_renderer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace ts2::render {

namespace {

constexpr GLsizei kVertexBytes = static_cast<GLsizei>(kVertexFloats * sizeof(float));
constexpr unsigned kSceneAttributes = (1u << 0) | (1u << 1) | (1u << 2) | (1u << 3) | (1u << 6) | (1u << 7) | (1u << 8);
constexpr unsigned kSpriteAttributes = (1u << 0) | (1u << 1) | (1u << 2);
constexpr unsigned kSpriteFloats = 8;  // position, texture coordinates, color

const void* offset(std::size_t bytes) {
    return reinterpret_cast<const void*>(bytes);
}

} // namespace

void GlRenderer::invalidateState() {
    program_ = ~0u;
    attributeMask_ = ~0u;
    state_.reset();
    arrayBuffer_ = elementBuffer_ = ~0u;
    bound_ = {};
}

void GlRenderer::useProgram(const Program& program) {
    if (program_ != program.id) {
        gl_.UseProgram(program.id);
        program_ = program.id;
    }
}

void GlRenderer::setAttributes(unsigned mask) {
    const bool unknown = attributeMask_ == ~0u;
    for (unsigned i = 0; i < 12; ++i) {
        const bool want = (mask >> i) & 1u, have = !unknown && ((attributeMask_ >> i) & 1u);
        if (want && (unknown || !have)) {
            gl_.EnableVertexAttribArray(i);
        } else if (!want && (unknown || have)) {
            gl_.DisableVertexAttribArray(i);
        }
    }
    attributeMask_ = mask;
}

// Sets what a draw needs of the GL state that isn't what the last draw left, as the SDL GPU
// renderer's pipelines have it.
void GlRenderer::setState(const State& want) {
    const State& have = state_.value_or(State{});
    const bool unknown = !state_.has_value();
    // A picture drawn with gameAlpha blends alpha by the colour's factors.
    const auto blendFuncs = [&](GLenum colourFrom, GLenum colourTo, GLenum alphaFrom, GLenum alphaTo) {
        gl_.BlendFuncSeparate(colourFrom, colourTo, gameAlpha_ ? colourFrom : alphaFrom, gameAlpha_ ? colourTo : alphaTo);
    };
    if (unknown || have.blend != want.blend) {
        switch (want.blend) {
        case 0:
            gl_.Disable(GL_BLEND);
            break;
        case 1:  // over
            gl_.Enable(GL_BLEND);
            blendFuncs(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            break;
        case 2:  // added
            gl_.Enable(GL_BLEND);
            blendFuncs(GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_ONE);
            break;
        case 3:  // multiplied into what is there
            gl_.Enable(GL_BLEND);
            blendFuncs(GL_DST_COLOR, GL_ONE_MINUS_SRC_ALPHA, GL_DST_COLOR, GL_ONE_MINUS_SRC_ALPHA);
            break;
        case 4:  // over, the colour already multiplied by its alpha
            gl_.Enable(GL_BLEND);
            blendFuncs(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            break;
        case 6:  // added whatever its alpha
            gl_.Enable(GL_BLEND);
            blendFuncs(GL_ONE, GL_ONE, GL_ZERO, GL_ONE);
            break;
        case 8:  // added to what is there times its alpha
            gl_.Enable(GL_BLEND);
            blendFuncs(GL_ONE, GL_SRC_ALPHA, GL_ZERO, GL_ONE);
            break;
        case 7:  // what is there multiplied by it
            gl_.Enable(GL_BLEND);
            blendFuncs(GL_DST_COLOR, GL_ZERO, GL_ZERO, GL_ONE);
            break;
        default:  // summed
            gl_.Enable(GL_BLEND);
            blendFuncs(GL_ONE, GL_ONE, GL_ONE, GL_ONE);
            break;
        }
    }
    if (unknown || have.cull != want.cull) {
        if (want.cull) {
            gl_.Enable(GL_CULL_FACE);
        } else {
            gl_.Disable(GL_CULL_FACE);
        }
    }
    if (unknown || have.lines != want.lines) {
        gl_.PolygonMode(GL_FRONT_AND_BACK, want.lines ? GL_LINE : GL_FILL);
    }
    if (unknown || have.nearer != want.nearer || have.behind != want.behind || have.lines != want.lines) {
        // Depth runs from 1 at the near plane to 0 at the far one, so nearer is a positive offset. The
        // values are the other renderer's kLinesSlope, kOverSurfaceBias, kBehindSlope and kBehindBias.
        if (want.nearer) {
            gl_.PolygonOffset(want.lines ? 1.0f : 0.0f, 2.0f);
        } else if (want.behind) {
            gl_.PolygonOffset(-1.0f, -2.0f);
        }
        const bool offset = want.nearer || want.behind;
        if (offset && !want.lines) {
            gl_.Enable(GL_POLYGON_OFFSET_FILL);
        } else {
            gl_.Disable(GL_POLYGON_OFFSET_FILL);
        }
        if (offset && want.lines) {
            gl_.Enable(GL_POLYGON_OFFSET_LINE);
        } else {
            gl_.Disable(GL_POLYGON_OFFSET_LINE);
        }
    }
    if (unknown || have.depthTest != want.depthTest) {
        if (want.depthTest) {
            gl_.Enable(GL_DEPTH_TEST);
        } else {
            gl_.Disable(GL_DEPTH_TEST);
        }
    }
    if (unknown || have.depthWrite != want.depthWrite) {
        gl_.DepthMask(want.depthWrite ? GL_TRUE : GL_FALSE);
    }
    if (unknown || have.depthFunc != want.depthFunc) {
        gl_.DepthFunc(want.depthFunc);
    }
    if (unknown || have.colorWrite != want.colorWrite) {
        const GLboolean on = want.colorWrite ? GL_TRUE : GL_FALSE;
        gl_.ColorMask(on, on, on, on);
    }
    state_ = want;
}

// Points an attribute at its place in the bound vertex buffer.
void GlRenderer::attributes(unsigned location, int size, GLsizei stride, std::size_t at) {
    gl_.VertexAttribPointer(location, size, GL_FLOAT, GL_FALSE, stride, offset(at));
}

void GlRenderer::bindTexture(unsigned unit, Texture& texture, GLint wrap, Filter filter) {
    const GLint how = wrap + static_cast<GLint>(filter) * 0x10000;
    if (bound_[unit].first == texture.id && bound_[unit].second == how) {
        return;
    }
    gl_.ActiveTexture(GL_TEXTURE0 + unit);
    gl_.BindTexture(texture.target, texture.id);
    if (texture.target == GL_TEXTURE_2D) {
        if (texture.wrap != wrap) {
            gl_.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
            gl_.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
            texture.wrap = wrap;
        }
        if (texture.filter != filter) {
            const bool nearest = filter == Filter::Nearest, mips = filter == Filter::Mips && texture.mips;
            const bool sharpFar = nearest || filter == Filter::SmoothNear, sharpNear = nearest || filter == Filter::SmoothFar;
            gl_.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, sharpFar ? GL_NEAREST : mips ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
            gl_.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, sharpNear ? GL_NEAREST : GL_LINEAR);
            texture.filter = filter;
        }
    }
    bound_[unit] = {texture.id, how};
    // Another unit with this texture could now see another way of sampling it than it was told of.
    for (unsigned u = 0; u < bound_.size(); ++u) {
        if (u != unit && bound_[u].first == texture.id) {
            bound_[u].second = -1;
        }
    }
}

GlRenderer::Texture& GlRenderer::textureFor(const TextureRef& ref) {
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

// The vertices of a skinned primitive as its morphs and joints pose them, in the model's space: each
// is moved by its morphs, then follows up to four joints, by their weights (see skinned.vert.hlsl,
// which does the same on the GPU).
void GlRenderer::poseSkinned(const GpuPrimitive& p, const MeshBuffers& buffers, std::size_t instance) {
    scratch_.resize(static_cast<std::size_t>(p.vertices) * kVertexFloats);
    const float* source = &buffers.cpuVertices[static_cast<std::size_t>(p.firstVertex) * kVertexFloats];
    const std::uint8_t* skin = &buffers.cpuSkin[p.firstSkin];
    const float* joints = jointData_.data();
    // The joint ids are the mesh file's: one past the joints there are is skipped, as 255 is.
    const std::size_t jointTotal = jointData_.size() / 12;
    const std::size_t base = instance < jointBase_.size() && jointBase_[instance] >= 0 ? static_cast<std::size_t>(jointBase_[instance]) : jointTotal;
    const std::uint32_t morphs = morphRow(instance);
    const std::array<float, 4> eyes = eyesOf(instance);
    const std::size_t morphVertices = buffers.cpuMorphs.size() / kMorphVertexFloats;
    for (std::size_t v = 0; v < p.vertices; ++v) {
        float* out = &scratch_[v * kVertexFloats];
        std::copy_n(source + v * kVertexFloats, kVertexFloats, out);
        const std::uint8_t* ids = skin + v * kSkinBytes;
        std::uint32_t morphVertex = kNoMorphVertex;
        std::memcpy(&morphVertex, ids + 4 + 4 * sizeof(float), sizeof morphVertex);
        if (morphVertex < morphVertices && morphs != kNoMorphWeights) {
            const float* m = &buffers.cpuMorphs[static_cast<std::size_t>(morphVertex) * kMorphVertexFloats];
            for (std::size_t s = 0; s < scene::Primitive::kMorphStreams; ++s) {
                const std::size_t at = static_cast<std::size_t>(morphs) * 4 + static_cast<std::size_t>(m[s * 4 + 3]);
                const float weight = at < jointData_.size() ? jointData_[at] : 0.0f;
                for (int r = 0; r < 3; ++r) {
                    out[r] += weight * m[s * 4 + r];
                    out[3 + r] += weight * m[(scene::Primitive::kMorphStreams + s) * 4 + r];
                }
            }
        }
        // A face's eye moves its texture coordinates (see eyeShift in skinned.vert.hlsl).
        float eyeUv[2];
        std::memcpy(eyeUv, ids + kSkinEyeOffset, sizeof eyeUv);
        if (eyeUv[0] != 0) {
            const float s = eyeUv[1] - 1;
            const float stretch = s < 0 ? eyes[3] : eyes[2];
            out[6] += (eyes[0] + std::abs(s) * stretch) * eyeUv[0];
            out[7] += -eyes[1] * eyeUv[0];
        }
        const float* in = out;
        float weights[4];
        std::memcpy(weights, ids + 4, sizeof(weights));
        float position[3] = {}, normal[3] = {}, tangent[3] = {};
        for (int k = 0; k < 4; ++k) {
            if (ids[k] == 255 || !(weights[k] > 0) || base + ids[k] >= jointTotal) {
                continue;
            }
            const float* m = joints + (base + ids[k]) * 12;
            for (int r = 0; r < 3; ++r) {
                const float* row = m + r * 4;
                position[r] += weights[k] * (row[0] * in[0] + row[1] * in[1] + row[2] * in[2] + row[3]);
                normal[r] += weights[k] * (row[0] * in[3] + row[1] * in[4] + row[2] * in[5]);
                tangent[r] += weights[k] * (row[0] * in[14] + row[1] * in[15] + row[2] * in[16]);
            }
        }
        const float length = std::sqrt(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
        for (int r = 0; r < 3; ++r) {
            out[r] = position[r];
            out[3 + r] = length > 0 ? normal[r] / length : normal[r];
            out[14 + r] = tangent[r];
        }
    }
    const auto bytes = static_cast<GLsizeiptr>(scratch_.size() * sizeof(float));
    gl_.BindBuffer(GL_ARRAY_BUFFER, streamVertices_);
    arrayBuffer_ = streamVertices_;
    // Orphaned first, so the driver needn't wait for the draws still reading the last one, then filled.
    gl_.BufferData(GL_ARRAY_BUFFER, bytes, nullptr, GL_STREAM_DRAW);
    gl_.BufferSubData(GL_ARRAY_BUFFER, 0, bytes, scratch_.data());
}

// Draws primitives with the scene program (`blend` 1 for the blending ones). Cel-shaded materials are
// drawn without their outline here.
void GlRenderer::drawList(const FrameView& f, std::span<const Draw> list, int blend) {
    useProgram(scene_);
    setAttributes(kSceneAttributes);
    for (const auto& d : list) {
        const MeshBuffers& buffers = gpu_->meshBuffers[d.primitive->buffers];
        if (buffers.vertices == 0 || buffers.indices == 0) {
            continue;
        }
        const auto& p = *d.primitive;
        const scene::Material* m = d.material;
        // A pool's water surface needs the lot's reflection, which this renderer doesn't draw, and the
        // ponds' water has no shader here yet.
        if (m && (m->poolSurface || m->pondWater)) {
            continue;
        }
        State state;
        state.blend = blend && FramePlan::addsForLook(d)    ? 2
                      : !blend || !m                          ? blend
                      : m->alpha == scene::AlphaMode::Add ? 2
                      : m->alpha == scene::AlphaMode::Sum ? 6
                      : m->alpha == scene::AlphaMode::Brighten ? 8
                                                          : blend;
        state.cull = !(m && (m->doubleSided || m->wireframe));
        state.lines = m && m->wireframe;
        state.behind = state.lines && m->wireframeBehind;
        if (state.lines) {
            state.blend = 0;
        }
        state.nearer = (blend != 0 && m && m->overSurface) || (state.lines && !state.behind);
        state.depthWrite = !state.lines && (blend == 0 || state.nearer || (m && (m->blendedHair || m->blendWritesDepth)));
        if (blend != 0 && m && m->depthTestOff) {
            state.depthTest = false;
            state.depthWrite = false;
        }
        setState(state);
        const DrawUniforms u = FramePlan::uniformsFor(*this, *this, f, d, blend);
        gl_.Uniform4fv(scene_.vertex, static_cast<GLsizei>(sizeof(VertexUniforms) / 16), reinterpret_cast<const GLfloat*>(&u.vertex.frame));
        gl_.Uniform4fv(scene_.fragment, static_cast<GLsizei>(sizeof(FragmentUniforms) / 16), reinterpret_cast<const GLfloat*>(&u.fragment));
        for (unsigned k = 0; k < u.samplers.size(); ++k) {
            const SamplerKind kind = u.samplers[k].sampler;
            bindTexture(k, textureFor(u.samplers[k].texture), kind == SamplerKind::Repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE,
                        kind == SamplerKind::Point        ? Filter::Nearest
                        : kind == SamplerKind::Smooth     ? Filter::FullSize
                        : kind == SamplerKind::SmoothNear ? Filter::SmoothNear
                        : kind == SamplerKind::SmoothFar  ? Filter::SmoothFar
                                                          : Filter::Mips);
        }
        // A posed primitive's vertices are its own; the others start at theirs in the shared buffer. OpenGL 2
        // has no base vertex to draw with, so the attributes start there.
        std::size_t start = 0;
        if (p.skinned) {
            poseSkinned(p, buffers, static_cast<std::size_t>(d.instance - instances_.data()));
        } else {
            start = static_cast<std::size_t>(p.firstVertex) * kVertexBytes;
            if (arrayBuffer_ != buffers.vertices) {
                gl_.BindBuffer(GL_ARRAY_BUFFER, buffers.vertices);
                arrayBuffer_ = buffers.vertices;
            }
        }
        gl_.VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, kVertexBytes, offset(start));
        gl_.VertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, kVertexBytes, offset(start + 3 * sizeof(float)));
        gl_.VertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, kVertexBytes, offset(start + 6 * sizeof(float)));
        gl_.VertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, kVertexBytes, offset(start + 8 * sizeof(float)));
        gl_.VertexAttribPointer(6, 2, GL_FLOAT, GL_FALSE, kVertexBytes, offset(start + 9 * sizeof(float)));
        gl_.VertexAttribPointer(7, 3, GL_FLOAT, GL_FALSE, kVertexBytes, offset(start + 11 * sizeof(float)));
        gl_.VertexAttribPointer(8, 3, GL_FLOAT, GL_FALSE, kVertexBytes, offset(start + 14 * sizeof(float)));
        if (elementBuffer_ != buffers.indices) {
            gl_.BindBuffer(GL_ELEMENT_ARRAY_BUFFER, buffers.indices);
            elementBuffer_ = buffers.indices;
        }
        // Shape-coloured surfaces may first write their depth alone (see FramePlan::writesDepthFirst).
        if (blend == 1 && FramePlan::writesDepthFirst(d)) {
            State depth = state;
            depth.blend = 0;
            depth.depthWrite = true;
            depth.colorWrite = false;
            setState(depth);
            const auto push = [&](const FragmentUniforms& fragment) {
                gl_.Uniform4fv(scene_.fragment, static_cast<GLsizei>(sizeof(FragmentUniforms) / 16), reinterpret_cast<const GLfloat*>(&fragment));
            };
            FragmentUniforms own = u.fragment;
            own.alphaCutoff = FramePlan::depthFirstCutoff(d, u);
            push(own);
            gl_.DrawElements(GL_TRIANGLES, static_cast<GLsizei>(d.count()), GL_UNSIGNED_INT, offset(static_cast<std::size_t>(d.firstIndex()) * 4));
            push(u.fragment);
            setState(state);
        }
        gl_.DrawElements(GL_TRIANGLES, static_cast<GLsizei>(d.count()), GL_UNSIGNED_INT, offset(static_cast<std::size_t>(d.firstIndex()) * 4));
    }
}

void GlRenderer::drawSprites(unsigned width, unsigned height) {
    std::vector<float>& v = scratch_;
    v.clear();
    v.reserve(sprites_.size() * 6 * kSpriteFloats);
    for (Sprite s : sprites_) {
        if (s.texture == kInsetTexture) {
            std::swap(s.v0, s.v1);  // its rows run from the bottom up
        }
        const float corners[6][4] = {{s.x0, s.y0, s.u0, s.v0}, {s.x1, s.y0, s.u1, s.v0}, {s.x1, s.y1, s.u1, s.v1},
                                     {s.x0, s.y0, s.u0, s.v0}, {s.x1, s.y1, s.u1, s.v1}, {s.x0, s.y1, s.u0, s.v1}};
        for (const auto& c : corners) {
            v.insert(v.end(), {c[0], c[1], c[2], c[3], s.color[0], s.color[1], s.color[2], s.color[3]});
        }
    }
    useProgram(ui_);
    const float screen[4] = {static_cast<float>(width), static_cast<float>(height), 0, 0};
    gl_.Uniform4fv(ui_.vertex, 1, screen);
    gl_.BindBuffer(GL_ARRAY_BUFFER, spriteVertices_);
    arrayBuffer_ = spriteVertices_;
    gl_.BufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(v.size() * sizeof(float)), v.data(), GL_STREAM_DRAW);
    setAttributes(kSpriteAttributes);
    constexpr GLsizei stride = kSpriteFloats * sizeof(float);
    gl_.VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, stride, offset(0));
    gl_.VertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, stride, offset(2 * sizeof(float)));
    gl_.VertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, stride, offset(4 * sizeof(float)));
    State sprites;
    sprites.blend = 1;
    sprites.depthTest = false;
    sprites.depthWrite = false;
    setState(sprites);
    for (std::size_t i = 0; i < sprites_.size();) {
        const int t = sprites_[i].texture;
        std::size_t j = i;
        while (j < sprites_.size() && sprites_[j].texture == t && sprites_[j].moving == sprites_[i].moving) {
            ++j;
        }
        if (t == kInsetTexture) {
            if (inset_.picture.id != 0) {
                bindTexture(0, inset_.picture, GL_CLAMP_TO_EDGE);
                const float picture[4] = {static_cast<float>(inset_.width), static_cast<float>(inset_.height), 1, -1};
                gl_.Uniform4fv(ui_.fragment, 1, picture);
                gl_.DrawArrays(GL_TRIANGLES, static_cast<GLint>(i * 6), static_cast<GLsizei>((j - i) * 6));
            }
            i = j;
            continue;
        }
        const bool has = t >= 0 && static_cast<std::size_t>(t) < spriteTextures_.size() && spriteTextures_[static_cast<std::size_t>(t)].id != 0;
        if (!has && gpu_->white.id == 0) {
            i = j;
            continue;
        }
        bindTexture(0, has ? spriteTextures_[static_cast<std::size_t>(t)] : gpu_->white, GL_CLAMP_TO_EDGE);
        const auto size = has ? spriteSizes_[static_cast<std::size_t>(t)] : std::array<unsigned, 2>{1, 1};
        const float picture[4] = {static_cast<float>(size[0]), static_cast<float>(size[1]), spriteScale_, sprites_[i].moving ? 1.0f : 0.0f};
        gl_.Uniform4fv(ui_.fragment, 1, picture);
        gl_.DrawArrays(GL_TRIANGLES, static_cast<GLint>(i * 6), static_cast<GLsizei>((j - i) * 6));
        i = j;
    }
}

// How a particle draws among the other blended surfaces of its layer is not known yet, so they go after them.
void GlRenderer::drawBlended(const FrameView& f, std::span<const Draw> all) {
    std::size_t done = 0;
    for (const ParticleBatch& batch : particleBatches_) {
        const std::size_t end = FramePlan::endOfLayer(all, done, batch.layer);
        drawList(f, all.subspan(done, end - done), 1);
        done = end;
        drawParticles(f, batch);
    }
    drawList(f, all.subspan(done), 1);
}

void GlRenderer::drawParticles(const FrameView& f, const ParticleBatch& batch) {
    using Block = effects::ParticleBlock;
    const auto drawn = static_cast<std::uint64_t>(batch.firstVertex) + batch.vertices;
    if (!hasImage(batch.image) || drawn > particleVertices_.size()) {
        return;
    }
    useProgram(particle_);
    gl_.Uniform4fv(particle_.vertex, 4, f.viewProjection.m.data());
    const float reference[4] = {FramePlan::particleAlphaReference(batch.draw), 0, 0, 0};
    gl_.Uniform4fv(particle_.fragment, 1, reference);
    gl_.BindBuffer(GL_ARRAY_BUFFER, spriteVertices_);
    arrayBuffer_ = spriteVertices_;
    gl_.BufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(batch.vertices * sizeof(scene::ParticleVertex)), particleVertices_.data() + batch.firstVertex, GL_STREAM_DRAW);
    setAttributes(kSpriteAttributes);
    constexpr GLsizei stride = sizeof(scene::ParticleVertex);
    gl_.VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, offset(offsetof(scene::ParticleVertex, position)));
    gl_.VertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, stride, offset(offsetof(scene::ParticleVertex, uv)));
    gl_.VertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, offset(offsetof(scene::ParticleVertex, colour)));
    const bool added = batch.draw == Block::Additive || batch.draw == Block::AdditiveInvertDepth || batch.draw == Block::AdditiveIgnoreDepth;
    const bool inverted = batch.draw == Block::DecalInvertDepth || batch.draw == Block::AdditiveInvertDepth;
    State state;
    state.blend = batch.draw == Block::Modulate ? 7 : added ? 2 : 1;
    state.cull = false;
    state.depthTest = batch.draw != Block::DecalIgnoreDepth && batch.draw != Block::AdditiveIgnoreDepth;
    state.depthWrite = batch.draw == Block::DepthDecal;
    state.depthFunc = inverted ? GL_LESS : GL_GEQUAL;
    setState(state);
    bindTexture(0, textureFor({TextureRef::Kind::Image, batch.image}), GL_CLAMP_TO_EDGE);
    gl_.DrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(batch.vertices));
}

void GlRenderer::drawCensor(const FrameView& f, unsigned width, unsigned height) {
    if (width > static_cast<unsigned>(gl_.maxTextureSize) || height > static_cast<unsigned>(gl_.maxTextureSize)) {
        return;
    }
    censorCells_.clear();
    const CensorArea whole{0, 0, static_cast<int>(width), static_cast<int>(height), 0};
    // A framebuffer's first row is its lowest.
    collectCensorCells(censorBoxes_, visible_, f.viewProjection, width, height, whole, true, censorCells_);
    if (censorCells_.empty()) {
        return;
    }
    if (censorScene_.id == 0) {
        gl_.GenTextures(1, &censorScene_.id);
    }
    bindTexture(0, censorScene_, GL_CLAMP_TO_EDGE, Filter::Nearest);
    gl_.ActiveTexture(GL_TEXTURE0);
    gl_.CopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 0, 0, static_cast<GLsizei>(width), static_cast<GLsizei>(height), 0);
    useProgram(particle_);
    const Mat4 asGiven;  // the corners are in clip space already
    gl_.Uniform4fv(particle_.vertex, 4, asGiven.m.data());
    const float reference[4] = {};
    gl_.Uniform4fv(particle_.fragment, 1, reference);
    gl_.BindBuffer(GL_ARRAY_BUFFER, spriteVertices_);
    arrayBuffer_ = spriteVertices_;
    gl_.BufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(censorCells_.size() * sizeof(scene::ParticleVertex)), censorCells_.data(), GL_STREAM_DRAW);
    setAttributes(kSpriteAttributes);
    constexpr GLsizei stride = sizeof(scene::ParticleVertex);
    gl_.VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, offset(offsetof(scene::ParticleVertex, position)));
    gl_.VertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, stride, offset(offsetof(scene::ParticleVertex, uv)));
    gl_.VertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, offset(offsetof(scene::ParticleVertex, colour)));
    State state;
    state.depthWrite = false;
    setState(state);
    gl_.DrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(censorCells_.size()));
}

// Draws one frame into the framebuffer bound now.
bool GlRenderer::render(unsigned width, unsigned height, const Camera& camera) {
    diag::Timer timer("record frame");
    collectGarbage();
    invalidateState();
    const FrameView f = FrameView::make(camera, width, height);
    // The neighborhood's water and its reflection, drawn first into a target of its own.
    const bool extras = drawScene_ && !instancesOnly_;
    const bool water = extras && gpu_->terrainIndexCount > 0 && gpu_->waterIndexCount > 0 && reflectionReady(width, height);
    if (water) {
        drawReflection(f, width, height);
    }
    gl_.Viewport(0, 0, static_cast<GLsizei>(width), static_cast<GLsizei>(height));
    gl_.ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    gl_.DepthMask(GL_TRUE);
    gl_.ClearColor(instancesOnly_ ? 0.0f : clear_[0], instancesOnly_ ? 0.0f : clear_[1], instancesOnly_ ? 0.0f : clear_[2],
                   instancesOnly_ ? 0.0f : 1.0f);
    // Depth runs from 1 at the near plane to 0 at the far one (see Mat4::perspective).
    gl_.ClearDepth(0.0);
    // Only the part drawn to is cleared, as a picture drawn in a corner of the window (see drawOffscreen) leaves the rest alone.
    gl_.Enable(GL_SCISSOR_TEST);
    gl_.Scissor(0, 0, static_cast<GLsizei>(width), static_cast<GLsizei>(height));
    gl_.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    gl_.Disable(GL_SCISSOR_TEST);
    gl_.DepthRange(0.0, 1.0);
    gl_.FrontFace(GL_CCW);
    gl_.CullFace(GL_BACK);

    // The sky, the terrain, roads and imposters. A portrait shows its
    // instances alone, over a transparent background.
    // The lot's own sky, or in the neighborhood the sky its water reflects.
    const Texture& sky = gpu_->skybox.id != 0 || gpu_->terrainIndexCount == 0 ? gpu_->skybox : gpu_->skyCube;
    if (extras && sky.id != 0 && camera.orthographic[1] <= camera.orthographic[0]) {
        drawSky(f, sky, 1);
    }
    std::vector<Draw> opaque, layers, blended;
    FramePlan::collectDraws(*this, *this, f, opaque, layers, blended);
    drawList(f, opaque, 0);
    if (extras && gpu_->terrainVertices != 0) {
        if (gpu_->terrainIndexCount > 0) {
            drawTerrain(f, f.viewProjection, false);
        }
        drawImposters(f, ImposterLayer::Ground);
        if (!gpu_->roadRuns.empty()) {
            drawRoads(f);
        }
        drawImposters(f, ImposterLayer::Building);
    }
    drawList(f, layers, 1);
    std::size_t under = 0;
    if (water) {
        under = FramePlan::endOfLayer(blended, 0, -1);
        drawList(f, std::span(blended).first(under), 1);
        drawWater(f, width, height);
    }
    const auto over = std::span<const Draw>(blended).subspan(under);
    if (extras) {
        drawBlended(f, over);
    } else {
        drawList(f, over, 1);
    }
    if (extras && !censorBoxes_.empty()) {
        drawCensor(f, width, height);
    }
    if (!instancesOnly_ && !sprites_.empty()) {
        drawSprites(width, height);
    }
    return true;
}

} // namespace ts2::render
