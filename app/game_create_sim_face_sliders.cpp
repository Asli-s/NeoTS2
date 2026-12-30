// Create a Sim's face part sliders and presets.
#include "game.hpp"

#include <algorithm>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kLookChanged = 1;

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
        items.push_back({s->family, s->negativeLimit, s->positiveLimit, s->images, ts2::scene::sliderValueOf(look.faceSteps(), s->family), true,
                         lotLife_->faceSliderTips(sliders->part(), *s)});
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

void Game::pickCreateSimFacePreset(const std::string& family, bool nudge) {
    auto* presets = createSim_->window.hair().facePresets();
    if (presets == nullptr || !lotLife_ || !createSim_->editing) {
        return;
    }
    auto& editing = *createSim_->editing;
    auto steps = editing.now.look.faceSteps();
    if (!addPresetPick(steps, family, presets->regions(), nudge)) {
        return;
    }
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

// Only the face on screen follows a drag. The whole Sim is built again as it is let go.
void Game::dragCreateSimFace(const FaceSliderComponent::Change& change) {
    if (!lotLife_ || !createSim_ || !createSim_->editing) {
        return;
    }
    const auto& editing = *createSim_->editing;
    auto& drag = createSim_->faceDrag;
    const auto actor = std::ranges::find_if(lot_.actors, [&](const auto& a) { return a.object == static_cast<std::uint32_t>(editing.sim.object); });
    if (actor == lot_.actors.end()) {
        return;
    }
    const bool far = showsFarFace(lot_, *actor);
    if (!drag) {
        auto start = lotLife_->editedFaceVertices(editing.now.look, editing.now.look.faceSteps(), far);
        if (!start) {
            return;
        }
        drag = FaceDrag::begin(lot_, *actor, std::move(*start));
        if (!drag) {
            return;
        }
    }
    auto steps = editing.now.look.faceSteps();
    ts2::scene::addSliderStep(steps, change.family, change.value - ts2::scene::sliderValueOf(steps, change.family));
    const auto face = lotLife_->editedFaceVertices(editing.now.look, steps, far);
    if (const std::uint32_t moved = face ? drag->move(lot_, *face) : 0; moved > 0) {
        renderer_.updateMeshVertices(lot_, drag->mesh(), {{0, moved}});
    }
}

} // namespace app
