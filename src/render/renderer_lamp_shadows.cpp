// Lamp Shadows, not in the original game: what the picked lamps see is drawn as depth alone, and the
// scene's shader takes a lamp's light away from what it doesn't see. Where the building itself is in the
// way, the light a floor or wall has came around it, so nothing is taken there. A lamp lights its own room
// only, so walls have no holes here. What it throws through a window is added, from a view with the
// windows open.

#include "render/lamp_shadows.hpp"
#include "render/renderer.hpp"
#include "render/renderer_internals.hpp"

#include "diag/log.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ts2::render {

using namespace render_detail;

namespace {

float apartSquared(const Vec3& p, const Vec3& low, const Vec3& high) {
    float sum = 0;
    for (std::size_t k = 0; k < 3; ++k) {
        const float d = std::max({low[k] - p[k], p[k] - high[k], 0.0f});
        sum += d * d;
    }
    return sum;
}

class Signature {
public:
    void add(std::uint64_t bits) {
        hash_ = (hash_ ^ bits) * 0x9E3779B97F4A7C15ULL;
        hash_ ^= hash_ >> 32;
    }
    void add(const void* address) { add(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(address))); }
    void add(const float* values, std::size_t count) {
        for (std::size_t i = 0; i < count; i += 2) {
            std::uint64_t bits = 0;
            std::memcpy(&bits, values + i, sizeof(float) * std::min<std::size_t>(count - i, 2));
            add(bits);
        }
    }
    [[nodiscard]] std::uint64_t value() const { return hash_ | 1; }  // never 0

private:
    std::uint64_t hash_ = 0xCBF29CE484222325ULL;
};

} // namespace

void SdlGpuRenderer::releaseLampMap() {
    for (auto* p : {lampMap_.pipelines.plain, lampMap_.pipelines.skinned, lampMap_.wipe}) {
        if (p) {
            SDL_ReleaseGPUGraphicsPipeline(device_, p);
        }
    }
    if (lampMap_.depth) {
        SDL_ReleaseGPUTexture(device_, lampMap_.depth);
    }
    lampMap_ = {};
}

bool SdlGpuRenderer::lampMapReady(std::size_t lamps) {
    if (lampMap_.failed || (lampMap_.depth != nullptr && lampMap_.layout.lamps() >= std::min(lamps, kShadowLamps))) {
        return !lampMap_.failed;
    }
    if (lampMap_.depth != nullptr) {
        SDL_ReleaseGPUTexture(device_, std::exchange(lampMap_.depth, nullptr));
    }
    try {
        makeLampMap(lampLayout(lamps));
    } catch (const std::exception& error) {
        diag::warnOnce(std::string("lamp shadows: ") + error.what());
        releaseLampMap();
        lampMap_.failed = true;
    }
    return !lampMap_.failed;
}

bool SdlGpuRenderer::drawLampMap(const Frame& f, LampUniforms& values) {
    if (!shadows_.lamps) {
        lampPicks_.clear();
        shadowSims_.clear();
        if (lampMap_.depth != nullptr) {
            releaseLampMap();
        }
        return false;
    }
    const std::uint64_t now = SDL_GetTicksNS();
    const float seconds = static_cast<float>(now - std::exchange(lampMap_.lastTime, now)) / 1e9f;
    const Camera& camera = *f.camera;
    lampPicks_.update(*shadows_.lamps, f.viewProjection, camera.eye, normalize(sub(camera.target, camera.eye)), seconds);
    if (!lampPicks_.any() || !lampMapReady(std::max(shadows_.lamps->size(), lampPicks_.slotsNeeded()))) {
        return false;
    }
    thread_local std::vector<FramePlan::LampCaster> casters;
    casters.clear();
    FramePlan::lampCasters(*this, *this, casters);
    // A lit lamp shines itself, so it casts no shadow in another's light, nor in its own.
    std::erase_if(casters, [&](const auto& c) {
        return !c.building && std::any_of(shadows_.lamps->begin(), shadows_.lamps->end(), [&](const ShadowLamp& lamp) { return lamp.object == c.draw.instance->object; });
    });
    std::stable_sort(casters.begin(), casters.end(),
                     [](const auto& a, const auto& b) { return a.draw.primitive->skinned < b.draw.primitive->skinned; });

    thread_local std::vector<std::uint64_t> states;
    states.assign(casters.size(), 0);
    const auto stateOf = [&](std::size_t c) {
        if (states[c] == 0) {
            const Draw& d = casters[c].draw;
            Signature state;
            state.add(gpu_->meshBuffers[d.primitive->buffers].vertices);
            state.add(std::uint64_t{d.primitive->firstIndex} << 32 | d.primitive->count);
            state.add(d.material);
            state.add(d.instance->transform.m.data(), 12);
            const SunCasterUniforms cut = FramePlan::sunCasterUniforms(*this, *this, d, false);
            state.add(cut.uvTile, 4);
            state.add(cut.cut, 4);
            state.add(cut.mask, 4);
            const auto at = static_cast<std::size_t>(d.instance - instances_.data());
            if (d.primitive->skinned && at < jointBase_.size() && jointBase_[at] >= 0) {
                const auto start = static_cast<std::size_t>(jointBase_[at]) * 12, count = static_cast<std::size_t>(std::max(jointCount_[at], 0)) * 12;
                if (start + count <= jointData_.size()) {
                    state.add(jointData_.data() + start, count);
                }
            }
            states[c] = state.value();
        }
        return states[c];
    };

    struct View {
        Mat4 clip;
        LampLayout::Place place;
        std::size_t first, count;
        bool ofSim;
        std::optional<Vec3> windowsFrom;  // the lamp, with its windows open
    };
    thread_local std::vector<View> views;
    thread_local std::vector<std::size_t> seen;
    thread_local std::array<std::vector<std::size_t>, LampLayout::kViews> inView;
    views.clear();
    seen.clear();
    // One view in turn is drawn again even when nothing seems to have changed in it.
    const std::size_t frame = lampMap_.frames++, turn = frame % (kShadowLamps * inView.size());
    // Lamps new in view are drawn a few a frame and those out of it one a frame, so that none is a pause.
    int newInView = 4, newOutOfView = 1;
    const auto firstSkinned = std::find_if(casters.begin(), casters.end(), [](const auto& c) { return c.draw.primitive->skinned; });
    const auto& slots = lampPicks_.slots();
    const LampLayout& layout = lampMap_.layout;
    for (std::size_t i = 0; i < std::min(slots.size(), layout.lamps()); ++i) {
        const LampPicks::Slot& slot = slots[i];
        if (!slot.used) {
            continue;
        }
        ShadowLamp lamp = slot.lamp;
        const float lit = lamp.range;
        lamp.range = kLampReach;
        bool lookedAt = lampMap_.drawn[i][0] == 0 || lampMap_.places[i] != lamp.position;
        if (!slot.ready) {
            lookedAt = slot.weight >= 1 || (slot.inView ? newInView-- : newOutOfView--) > 0;
        } else if (!lookedAt && slot.inView) {
            const bool besideSim = std::any_of(firstSkinned, casters.end(), [&](const auto& c) {
                                   return apartSquared(lamp.position, c.low, c.high) < kLampReach * kLampReach;
                               });
            lookedAt = (frame + i) % (slot.close ? 2 : besideSim ? 3 : 8) == 0 || turn / inView.size() == i;
        }
        if (!slot.ready && !lookedAt) {
            continue;
        }
        if (!slot.ready) {
            lampMap_.drawn[i] = {};
        }
        lampMap_.places[i] = lamp.position;
        for (auto& list : inView) {
            list.clear();
        }
        auto& windows = lampMap_.windows[i];
        if (lookedAt) {
            windows = {};
            for (const auto& c : casters) {
                if (!c.letsThrough(lamp.position) || apartSquared(lamp.position, c.low, c.high) >= kLampReach * kLampReach) {
                    continue;
                }
                for (std::size_t view = 0; view < kWindowViews; ++view) {
                    const int face = static_cast<int>(view);
                    windows[view] = lampFaces(lamp, face, c.low, c.high) ? windowsInView(windows[view], lamp, face, c.low, c.high) : windows[view];
                }
            }
        }
        for (std::size_t c = 0; lookedAt && c < casters.size(); ++c) {
            const auto& caster = casters[c];
            // Things on the storey above reach a little through its floor.
            constexpr float kUnderCeiling = 2.5f;
            const float floor = lamp.position[2] - lamp.above;
            if (apartSquared(lamp.position, caster.low, caster.high) >= lamp.range * lamp.range ||
                (!caster.building && lamp.above < kUnderCeiling + 0.5f && caster.low[2] > floor + kUnderCeiling)) {
                continue;
            }
            for (int face = 0; face < 6; ++face) {
                if (lampFaces(lamp, face, caster.low, caster.high)) {
                    const auto view = static_cast<std::size_t>(face);
                    inView[caster.building ? view : view + 6].push_back(c);
                    if (caster.building && view < kWindowViews && windows[view] != 0) {
                        inView[view + 12].push_back(c);
                    }
                }
            }
        }
        for (std::size_t tile = 0; lookedAt && tile < inView.size(); ++tile) {
            Signature state;
            state.add(lamp.position.data(), lamp.position.size());
            for (const std::size_t c : inView[tile]) {
                state.add(stateOf(c));
            }
            auto& drawn = lampMap_.drawn[i][tile];
            if (drawn != state.value() || turn == i * inView.size() + tile) {
                drawn = state.value();
                views.push_back({lampView(lamp, static_cast<int>(tile % 6)), layout.place(i, tile), seen.size(), inView[tile].size(), false, tile >= 12 ? std::optional(lamp.position) : std::nullopt});
                seen.insert(seen.end(), inView[tile].begin(), inView[tile].end());
            }
        }
        if (lookedAt && !slot.ready) {
            lampPicks_.setReady(i);
        }
        std::copy(lamp.position.begin(), lamp.position.end(), values.lampPlaces[i]);
        values.lampPlaces[i][3] = lamp.position[2] - lamp.above;
        std::copy(lamp.color.begin(), lamp.color.end(), values.lampColors[i]);
        values.lampColors[i][3] = lamp.falloff;
        std::copy(lamp.direction.begin(), lamp.direction.end(), values.lampAxes[i]);
        values.lampAxes[i][3] = lamp.coneOuter;
        const float width = lamp.coneInner - lamp.coneOuter;
        values.lampCones[i][0] = width > 1e-6f ? 1 / width : 1e6f;
        const auto sum = [](const std::array<float, 3>& c) { return c[0] + c[1] + c[2]; };
        if (lamp.spot) {
            const float onFloor = std::clamp(sum(lamp.floorColor) / std::max(sum(lamp.color), 1e-4f), 1e-3f, 1e3f);
            for (float& axis : values.lampAxes[i]) {
                axis *= onFloor;
            }
            values.lampCones[i][0] /= onFloor;
        } else {
            std::copy(lamp.floorColor.begin(), lamp.floorColor.end(), values.lampAxes[i]);
            values.lampAxes[i][3] = lamp.floorFade;
            values.lampCones[i][0] = lamp.floorRest;
        }
        values.lampCones[i][1] = (lamp.spot ? 1.0f : 0.0f) + (std::any_of(windows.begin(), windows.end(), [](std::uint32_t part) { return part != 0; }) ? 2.0f : 0.0f);
        std::copy(windows.begin(), windows.end(), values.lampWindows[i]);
        values.lampCones[i][2] = slot.weight;
        values.lampCones[i][3] = lit;
    }
    thread_local std::vector<ShadowSims::Sim> sims;
    thread_local std::vector<std::pair<Vec3, Vec3>> wholes;
    sims.clear();
    wholes.clear();
    shadowSimKeys_.assign(instances_.size(), 0);
    const scene::Instance* last = nullptr;
    float smallest = 0;
    for (std::size_t i = 0; i < instances_.size(); ++i) {
        const auto& instance = instances_[i];
        if (instance.lightGroup != scene::LightGroup::Sims || i >= sunCasters_.size() || !sunCasters_[i]) {
            continue;
        }
        const auto box = FramePlan::posedPartBox(*this, *this, i);
        if (!box) {
            continue;
        }
        // A Sim's parts follow each other and stand at the same place. The smallest is about its head.
        const bool samePlace = last && last->transform.m == instance.transform.m;
        last = &instance;
        const Vec3 size = sub(box->high, box->low);
        const float across = dot(size, size);
        if (!samePlace) {
            sims.push_back({static_cast<std::uint32_t>(i + 1), box->low, box->high, instance.lightSet, false});
            wholes.emplace_back(box->low, box->high);
        } else {
            for (std::size_t k = 0; k < 3; ++k) {
                wholes.back().first[k] = std::min(wholes.back().first[k], box->low[k]);
                wholes.back().second[k] = std::max(wholes.back().second[k], box->high[k]);
            }
            if (across < smallest) {
                sims.back().low = box->low;
                sims.back().high = box->high;
            }
        }
        smallest = samePlace ? std::min(smallest, across) : across;
        ShadowSims::Sim& sim = sims.back();
        sim.lightSet = sim.lightSet < 0 ? instance.lightSet : sim.lightSet;
        shadowSimKeys_[i] = sim.key;
    }
    // Room for longer hair and the shoulders, and for the chest, which the head's shadow falls on.
    constexpr float kAroundHead = 0.12f, kMostAcross = 1, kToChest = 0.35f;
    for (std::size_t s = 0; s < sims.size(); ++s) {
        ShadowSims::Sim& sim = sims[s];
        const Vec3 middle = scale(add(sim.low, sim.high), 0.5f), body = sub(scale(add(wholes[s].first, wholes[s].second), 0.5f), middle);
        const float along = std::sqrt(dot(body, body));
        for (std::size_t k = 0; k < 3; ++k) {
            const float half = std::min((sim.high[k] - sim.low[k]) / 2 + kAroundHead, kMostAcross / 2);
            const float chest = along > 0 ? body[k] * std::min(kToChest / along, 1.0f) : 0;
            sim.low[k] = middle[k] - half + std::min(chest, 0.0f);
            sim.high[k] = middle[k] + half + std::max(chest, 0.0f);
        }
    }
    const auto& m = f.viewProjection.m;
    const float perTile = std::sqrt(m[4] * m[4] + m[5] * m[5] + m[6] * m[6]) * static_cast<float>(f.height) / 2;
    for (auto& sim : sims) {
        // A smaller head shows no more than the lamps' ordinary views give it.
        constexpr float kHead = 0.25f, kFewestPixels = 28;
        const Vec3 middle = scale(add(sim.low, sim.high), 0.5f);
        const float ahead = m[12] * middle[0] + m[13] * middle[1] + m[14] * middle[2] + m[15];
        sim.inView = !boxOutside(f.viewProjection, sim.low, sim.high) && kHead * perTile > kFewestPixels * ahead;
    }
    shadowSims_.update(sims);
    for (std::size_t p = 0; p < kShadowSims; ++p) {
        const ShadowSims::Sim& sim = shadowSims_.places()[p];
        if (sim.key == 0 || !sim.inView || sim.lightSet < 0 || static_cast<std::size_t>(sim.lightSet) >= lightSets_.size()) {
            continue;
        }
        const auto& lights = lightSets_[static_cast<std::size_t>(sim.lightSet)].lights;
        const Vec3 middle = scale(add(sim.low, sim.high), 0.5f);
        std::vector<std::pair<float, std::size_t>> best;
        for (std::size_t i = 0; i < slots.size(); ++i) {
            const ShadowLamp& lamp = slots[i].lamp;
            const Vec3 apart = sub(lamp.position, middle);
            if (slots[i].used && slots[i].ready && dot(apart, apart) < kLampReach * kLampReach &&
                std::any_of(lights.begin(), lights.end(), [&](const auto& light) {
                    const Vec3 off = sub(light.position, lamp.position);
                    return light.point && dot(off, off) < 1e-4f;
                })) {
                best.emplace_back(dot(lamp.color, {1, 1, 1}) / (1 + lamp.falloff * dot(apart, apart)), i);
            }
        }
        std::sort(best.begin(), best.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        for (std::size_t k = 0; k < std::min(best.size(), kSimLamps); ++k) {
            const std::size_t i = best[k].second, at = p * kSimLamps + k;
            ShadowLamp lamp = slots[i].lamp;
            lamp.range = kLampReach;
            const auto view = closeView(lamp, sim.low, sim.high);
            if (!view) {
                continue;
            }
            const Vec3 half = scale(sub(sim.high, sim.low), 0.5f);
            const float behind = std::sqrt(dot(sub(middle, lamp.position), sub(middle, lamp.position))) + std::sqrt(dot(half, half));
            const std::size_t first = seen.size();
            for (std::size_t c = 0; c < casters.size(); ++c) {
                const auto& caster = casters[c];
                if (!caster.building &&
                    apartSquared(lamp.position, caster.low, caster.high) < behind * behind && !boxOutside(view->clip, caster.low, caster.high)) {
                    seen.push_back(c);
                }
            }
            Signature state;
            state.add(view->clip.m.data(), view->clip.m.size());
            for (std::size_t c = first; c < seen.size(); ++c) {
                state.add(stateOf(seen[c]));
            }
            if (lampMap_.simDrawn[at] != state.value()) {
                lampMap_.simDrawn[at] = state.value();
                views.push_back({view->clip, layout.simPlace(at), first, seen.size() - first, true, std::nullopt});
            } else {
                seen.resize(first);
            }
            auto& rows = simLampValues_.views[at];
            for (std::size_t row = 0; row < 3; ++row) {
                std::copy(view->rows[row].begin(), view->rows[row].end(), rows[row]);
            }
            rows[0][3] = static_cast<float>(i + 1);
        }
    }
    simLampValues_.simMap[0] = static_cast<float>(LampLayout::kSimTile);
    simLampValues_.simMap[1] = static_cast<float>(layout.tile * layout.rows);
    simLampValues_.simMap[2] = static_cast<float>(layout.width());
    simLampValues_.simMap[3] = static_cast<float>(layout.height());
    if (!views.empty()) {
        SDL_GPUDepthStencilTargetInfo depth{};
        depth.texture = lampMap_.depth;
        depth.load_op = SDL_GPU_LOADOP_LOAD;
        depth.store_op = SDL_GPU_STOREOP_STORE;
        depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
        depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
        SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(f.cmd, nullptr, 0, &depth);
        for (const View& v : views) {
            const LampLayout::Place& place = v.place;
            SDL_GPUViewport tile{};
            tile.x = static_cast<float>(place.x);
            tile.y = static_cast<float>(place.y);
            tile.w = tile.h = static_cast<float>(place.side);
            tile.max_depth = 1;
            SDL_SetGPUViewport(pass, &tile);
            const SDL_Rect inside{static_cast<int>(place.x), static_cast<int>(place.y), static_cast<int>(place.side), static_cast<int>(place.side)};
            SDL_SetGPUScissor(pass, &inside);
            SDL_BindGPUGraphicsPipeline(pass, lampMap_.wipe);
            SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
            SDL_GPUGraphicsPipeline* bound = nullptr;
            for (std::size_t k = 0; k < v.count; ++k) {
                const auto& caster = casters[seen[v.first + k]];
                drawCaster(f, pass, lampMap_.pipelines, v.clip, caster.draw, bound, v.windowsFrom && caster.letsThrough(*v.windowsFrom), v.ofSim);
            }
        }
        SDL_EndGPURenderPass(pass);
    }
    values.lampMap[0] = static_cast<float>(layout.tile);
    values.lampMap[1] = kLampReach;
    values.lampMap[2] = static_cast<float>(layout.rows);
    values.lampMap[3] = static_cast<float>(layout.blocks);
    return true;
}

} // namespace ts2::render
