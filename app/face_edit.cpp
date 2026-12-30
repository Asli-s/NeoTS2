#include "face_edit.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace app {

float presetWeight(const std::vector<ts2::scene::FaceStep>& steps, const std::string& family, const std::string& regions) {
    return !steps.empty() && !steps.back().slider && steps.back().family == family && steps.back().regions == regions ? steps.back().weight : 0.0f;
}

bool addPresetPick(std::vector<ts2::scene::FaceStep>& steps, const std::string& family, const std::string& regions, bool nudge) {
    const float weight = presetWeight(steps, family, regions);
    const float target = nudge ? std::min(1.0f, std::round((weight + 0.1f) * 100) / 100) : 1.0f;
    if (weight >= 1 || target <= weight) {
        return false;
    }
    ts2::scene::addPresetStep(steps, family, regions, target - weight);
    return true;
}

namespace {

// The made face's vertex at each drawn vertex's texture coordinates, -1 for none. Where several share
// them, as on the two sides of the nose and mouth, the one whose normal is closest wins.
std::vector<int> matchFace(const ts2::scene::Primitive& p, const std::vector<float>& faceUvs, const std::vector<float>& faceNormals) {
    constexpr float kSameUv = 0.0001f;
    std::vector<std::pair<float, int>> byU;
    for (std::size_t v = 0; v * 2 + 1 < faceUvs.size(); ++v) {
        byU.emplace_back(faceUvs[v * 2], static_cast<int>(v));
    }
    std::sort(byU.begin(), byU.end());
    std::vector<int> match(p.positions.size() / 3, -1);
    for (std::size_t i = 0; i < match.size() && i * 2 + 1 < p.uvs.size(); ++i) {
        const float u = p.uvs[i * 2], v = p.uvs[i * 2 + 1];
        float best = -2;
        for (auto it = std::lower_bound(byU.begin(), byU.end(), std::pair{u - kSameUv, -1}); it != byU.end() && it->first <= u + kSameUv; ++it) {
            const auto f = static_cast<std::size_t>(it->second);
            if (std::fabs(faceUvs[f * 2 + 1] - v) >= kSameUv) {
                continue;
            }
            float alike = 0;
            if (i * 3 + 2 < p.normals.size() && f * 3 + 2 < faceNormals.size()) {
                for (std::size_t c = 0; c < 3; ++c) {
                    alike += p.normals[i * 3 + c] * faceNormals[f * 3 + c];
                }
            }
            if (alike > best) {
                best = alike;
                match[i] = it->second;
            }
        }
    }
    return match;
}

} // namespace

bool showsFarFace(const ts2::scene::Scene& scene, const ts2::scene::Actor& actor) {
    return std::ranges::any_of(actor.skinned, [&](const auto& s) {
        const int m = s.part == ts2::scene::kFacePart && s.instance < scene.instances.size() ? scene.instances[s.instance].mesh : -1;
        const auto* recipe = m >= 0 && static_cast<std::size_t>(m) < scene.meshes.size() ? scene.meshes[static_cast<std::size_t>(m)].recipe.get() : nullptr;
        return recipe != nullptr && recipe->drawnCoarse();
    });
}

std::optional<FaceDrag> FaceDrag::begin(const ts2::scene::Scene& scene, const ts2::scene::Actor& actor, ts2::scene::NewbornFaceVertices start) {
    for (const auto& s : actor.skinned) {
        const int m = s.part == ts2::scene::kFacePart && s.instance < scene.instances.size() ? scene.instances[s.instance].mesh : -1;
        if (m < 0 || static_cast<std::size_t>(m) >= scene.meshes.size()) {
            continue;
        }
        FaceDrag made;
        made.mesh_ = static_cast<std::size_t>(m);
        for (const auto& p : scene.meshes[made.mesh_].primitives) {
            made.positions_.push_back(p.positions);
            made.normals_.push_back(p.normals);
            auto follow = p.beforeSmoothing ? ts2::scene::smoothFollow(*p.beforeSmoothing) : nullptr;
            if (follow && ts2::scene::smoothedVertices(*follow) * 3 != p.positions.size()) {
                follow.reset();
            }
            made.match_.push_back(matchFace(follow ? *p.beforeSmoothing : p, start.uvs, start.normals));
            made.follow_.push_back(std::move(follow));
        }
        made.start_ = std::move(start.positions);
        return made;
    }
    return std::nullopt;
}

std::uint32_t FaceDrag::move(ts2::scene::Scene& scene, const ts2::scene::NewbornFaceVertices& face) const {
    if (face.positions.size() != start_.size() || face.normals.size() != start_.size() || mesh_ >= scene.meshes.size()) {
        return 0;
    }
    auto& primitives = scene.meshes[mesh_].primitives;
    std::uint32_t moved = 0;
    for (std::size_t k = 0; k < primitives.size() && k < match_.size(); ++k) {
        auto& p = primitives[k];
        const auto& match = match_[k];
        const auto& follow = follow_[k];
        // A smoothed face moves by its unsmoothed copy.
        if (follow && !p.beforeSmoothing) {
            continue;
        }
        std::vector<float> moves(match.size() * 3, 0.0f);
        std::vector<float> normals = follow ? p.beforeSmoothing->normals : normals_[k];
        if (normals.size() != moves.size()) {
            continue;
        }
        for (std::size_t i = 0; i < match.size(); ++i) {
            if (match[i] < 0) {
                continue;
            }
            const auto f = static_cast<std::size_t>(match[i]) * 3;
            for (std::size_t c = 0; c < 3; ++c) {
                moves[i * 3 + c] = face.positions[f + c] - start_[f + c];
                normals[i * 3 + c] = face.normals[f + c];
            }
        }
        auto positions = positions_[k];
        if (follow) {
            auto smoothedNormals = normals_[k];
            if (!ts2::scene::followSmoothing(*follow, moves, normals, positions, smoothedNormals)) {
                continue;
            }
            normals = std::move(smoothedNormals);
        } else {
            for (std::size_t i = 0; i < moves.size() && i < positions.size(); ++i) {
                positions[i] += moves[i];
            }
        }
        if (positions.size() != p.positions.size() || normals.size() != p.normals.size()) {
            continue;
        }
        p.positions = std::move(positions);
        p.normals = std::move(normals);
        moved = std::max(moved, static_cast<std::uint32_t>(p.positions.size() / 3));
    }
    return moved;
}

} // namespace app
