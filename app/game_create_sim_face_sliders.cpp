// Create a Sim's face part sliders and presets.
#include "game.hpp"

#include "scene/sim_subdivide.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kLookChanged = 1;

// The last step's weight when it is this preset within these regions, else 0.
float presetWeight(const std::vector<ts2::scene::FaceStep>& steps, const std::string& family, const std::string& regions) {
    return !steps.empty() && !steps.back().slider && steps.back().family == family && steps.back().regions == regions ? steps.back().weight : 0.0f;
}

} // namespace

void Game::showCreateSimFaceSliders() {
    if (!lotLife_ || !createSim_ || !createSim_->editing) {
        return;
    }
    auto* sliders = createSim_->window.hair().faceSliders();
    if (sliders == nullptr) {
        return;
    }
    const auto& look = createSim_->editing->now.look;
    std::vector<FaceSliderComponent::Item> items;
    for (const auto* s : lotLife_->faceSliders(sliders->part(), look.age(), look.gender())) {
        items.push_back({s->family, s->negativeLimit, s->positiveLimit, s->images, ts2::scene::sliderValueOf(look.faceSteps(), s->family)});
    }
    sliders->setItems(screen_, std::move(items));
    showCreateSimFacePresets();
}

void Game::showCreateSimFacePresets() {
    auto* presets = createSim_->window.hair().facePresets();
    if (presets == nullptr || !lotLife_ || !createSim_->editing) {
        return;
    }
    const auto& look = createSim_->editing->now.look;
    std::vector<FacePresetComponent::Item> items;
    for (const auto* p : lotLife_->facePresets(presets->list(), look.age(), look.gender())) {
        items.push_back({p->family, presetWeight(look.faceSteps(), p->family, presets->regions())});
    }
    auto pictureOf = [this, age = look.age(), gender = look.gender(), region = presets->pictureRegion()](const std::string& family) {
        const auto view = lotLife_ ? lotLife_->presetPictureView(age, region) : std::nullopt;
        const auto actor = view ? lotLife_->addPresetPictureSim(lot_, age, gender, family) : std::nullopt;
        return actor ? drawCasPicture(age, *actor, *view) : std::nullopt;
    };
    presets->setItems(screen_, std::move(items), std::move(pictureOf));
}

// A pick blends the rest of the way to the preset, a nudge a tenth of the way more, with the weight
// kept in hundredths.
void Game::pickCreateSimFacePreset(const std::string& family, bool nudge) {
    auto* presets = createSim_->window.hair().facePresets();
    if (presets == nullptr || !lotLife_ || !createSim_->editing) {
        return;
    }
    auto& editing = *createSim_->editing;
    auto steps = editing.now.look.faceSteps();
    const float weight = presetWeight(steps, family, presets->regions());
    const float target = nudge ? std::min(1.0f, std::round((weight + 0.1f) * 100) / 100) : 1.0f;
    if (weight >= 1 || target <= weight) {
        return;
    }
    ts2::scene::addPresetStep(steps, family, presets->regions(), target - weight);
    auto face = lotLife_->editedFace(editing.now.look, steps);
    if (!face) {
        return;
    }
    createSim_->faceDrag.reset();
    editing.now.look.setEditedFace(std::move(steps), std::move(face));
    editing.history.push(editing.now, kLookChanged);
    redrawCreateSimSim(kLookChanged);
    showCreateSimFaceSliders();
}

void Game::editCreateSimFace(const FaceSliderComponent::Change& change) {
    if (!lotLife_ || !createSim_ || !createSim_->editing) {
        return;
    }
    createSim_->faceDrag.reset();
    auto& editing = *createSim_->editing;
    auto steps = editing.now.look.faceSteps();
    const float delta = change.value - ts2::scene::sliderValueOf(steps, change.family);
    if (delta == 0) {
        return;
    }
    ts2::scene::addSliderStep(steps, change.family, delta);
    auto face = lotLife_->editedFace(editing.now.look, steps);
    if (!face) {
        showCreateSimFaceSliders();
        return;
    }
    editing.now.look.setEditedFace(std::move(steps), std::move(face));
    editing.history.push(editing.now, kLookChanged);
    redrawCreateSimSim(kLookChanged);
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

// Only the face on screen follows a drag. The whole Sim is built again as it is let go.
void Game::dragCreateSimFace(const FaceSliderComponent::Change& change) {
    if (!lotLife_ || !createSim_ || !createSim_->editing) {
        return;
    }
    const auto& editing = *createSim_->editing;
    auto& drag = createSim_->faceDrag;
    if (!drag) {
        const auto actor = std::ranges::find_if(lot_.actors, [&](const auto& a) { return a.object == static_cast<std::uint32_t>(editing.sim.object); });
        const auto start = lotLife_->editedFaceVertices(editing.now.look, editing.now.look.faceSteps());
        if (!start || actor == lot_.actors.end()) {
            return;
        }
        for (const auto& s : actor->skinned) {
            const int m = s.part == ts2::scene::kFacePart && s.instance < lot_.instances.size() ? lot_.instances[s.instance].mesh : -1;
            if (m < 0 || static_cast<std::size_t>(m) >= lot_.meshes.size()) {
                continue;
            }
            Game::CreateSim::FaceDrag made{static_cast<std::size_t>(m), {}, {}, {}, {}, start->positions};
            for (const auto& p : lot_.meshes[static_cast<std::size_t>(m)].primitives) {
                made.positions.push_back(p.positions);
                made.normals.push_back(p.normals);
                auto follow = p.beforeSmoothing ? ts2::scene::smoothFollow(*p.beforeSmoothing) : nullptr;
                if (follow && ts2::scene::smoothedVertices(*follow) * 3 != p.positions.size()) {
                    follow.reset();
                }
                made.match.push_back(matchFace(follow ? *p.beforeSmoothing : p, start->uvs, start->normals));
                made.follow.push_back(std::move(follow));
            }
            drag = std::move(made);
            break;
        }
        if (!drag) {
            return;
        }
    }
    auto steps = editing.now.look.faceSteps();
    ts2::scene::addSliderStep(steps, change.family, change.value - ts2::scene::sliderValueOf(steps, change.family));
    const auto face = lotLife_->editedFaceVertices(editing.now.look, steps);
    if (!face || face->positions.size() != drag->face.size() || face->normals.size() != drag->face.size() || drag->mesh >= lot_.meshes.size()) {
        return;
    }
    auto& primitives = lot_.meshes[drag->mesh].primitives;
    std::uint32_t moved = 0;
    for (std::size_t k = 0; k < primitives.size() && k < drag->match.size(); ++k) {
        auto& p = primitives[k];
        const auto& match = drag->match[k];
        const auto& follow = drag->follow[k];
        // A smoothed face moves by its unsmoothed copy.
        if (follow && !p.beforeSmoothing) {
            continue;
        }
        std::vector<float> moves(match.size() * 3, 0.0f);
        std::vector<float> normals = follow ? p.beforeSmoothing->normals : drag->normals[k];
        if (normals.size() != moves.size()) {
            continue;
        }
        for (std::size_t i = 0; i < match.size(); ++i) {
            if (match[i] < 0) {
                continue;
            }
            const auto f = static_cast<std::size_t>(match[i]) * 3;
            for (std::size_t c = 0; c < 3; ++c) {
                moves[i * 3 + c] = face->positions[f + c] - drag->face[f + c];
                normals[i * 3 + c] = face->normals[f + c];
            }
        }
        auto positions = drag->positions[k];
        if (follow) {
            auto smoothedNormals = drag->normals[k];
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
    if (moved > 0) {
        renderer_.updateMeshVertices(lot_, drag->mesh, {{0, moved}});
    }
}

} // namespace app
