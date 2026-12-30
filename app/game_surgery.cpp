#include "game.hpp"

#include "lot_life.hpp"
#include "portraits.hpp"

#include "diag/log.hpp"
#include "platform/platform.hpp"
#include "scene/portrait.hpp"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace app {

// True while the kit's window is the one asked for.
bool Game::updateSurgery() {
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.changeAppearanceAsked();
    if (asked == nullptr || !asked->surgery) {
        closeSurgery();
        return false;
    }
    if (surgery_.window.isOpen() && surgery_.sim != asked->asker) {
        closeSurgery();
    }
    if (surgery_.window.isOpen()) {
        surgery_.window.update(screen_, surgery_.shown && tickViewSim(*surgery_.shown));
        return true;
    }
    closeChangeAppearance();
    const std::int16_t asker = asked->asker;
    const auto sim = std::make_shared<const LotLife::AppearanceHairs>(lotLife_->appearanceHairs(asker));
    const auto start = lotLife_->wornFaceShape(*sim);
    if (!start) {
        ts2::diag::warning("Perform Plastic Surgery: the Sim has no face shape to change");
        world.answerChangeAppearance(false);
        return true;
    }
    SurgeryDialog::Source source;
    source.sliders = [this, sim](int part) {
        std::vector<FaceSliderComponent::Item> items;
        for (const auto* s : lotLife_->faceSliders(part, sim->age, sim->gender)) {
            items.push_back({s->family, s->negativeLimit, s->positiveLimit, s->images, 0, true, lotLife_->faceSliderTips(part, *s)});
        }
        return items;
    };
    source.presets = [this, sim](const std::string& list) {
        std::vector<std::string> families;
        for (const auto* p : lotLife_->facePresets(list, sim->age, sim->gender)) {
            families.push_back(p->family);
        }
        return families;
    };
    source.presetPicture = [this, sim](const std::string& family, const std::string& region) -> std::optional<ts2::tga::Pixels> {
        const auto view = lotLife_->presetPictureView(sim->age, region);
        const auto actor = view ? lotLife_->addPresetPictureSim(lot_, sim->age, sim->gender, family) : std::nullopt;
        return actor ? drawCasPicture(sim->age, *actor, *view) : std::nullopt;
    };
    source.reshaped = [this, sim, start](const SurgeryDialog::Steps& steps) { return lotLife_->reshapedFace(*sim, *start, steps); };
    source.drag = [this, sim, start](const SurgeryDialog::Steps& steps) { dragSurgeryFace(*sim, *start, steps); };
    source.simView = [this, sim](const SurgeryDialog::Shape& face, unsigned width, unsigned height, float turn, float away) {
        return drawSurgeryView(*sim, face, width, height, turn, away);
    };
    surgery_.sim = asker;
    if (!surgery_.window.open(screen_, uiWidth_, uiHeight_, std::move(source), start)) {
        ts2::diag::warnOnce("Perform Plastic Surgery: its UI script is missing, the face is left as it is");
        surgery_.sim.reset();
        world.answerChangeAppearance(false);
        return true;
    }
    endCameraDrag();
    surgery_.pausedBefore = lotLife_->paused();
    lotLife_->setPaused(true);
    return true;
}

std::optional<ts2::tga::Pixels> Game::drawSurgeryView(const LotLife::AppearanceHairs& sim, const SurgeryDialog::Shape& face, unsigned width,
                                                      unsigned height, float turn, float away) {
    if (!surgery_.shown || surgery_.shownFace != face) {
        dropSurgerySim();
        ts2::scene::AppearanceLook look;
        look.hairs = sim.slots;
        look.hairTone = sim.tone;
        look.faceFamilies = lotLife_->appearanceWornOverlays(sim);
        look.faceTone = lotLife_->wornFaceTone(sim);
        look.jewelry = ts2::scene::jewelryLists(sim.data);
        look.faceShape = face;
        auto built = lotLife_->addSimViewSim(lot_, sim, look);
        if (!built) {
            return std::nullopt;
        }
        surgery_.shown = keepViewSim(std::move(*built));
        surgery_.shownFace = face;
    }
    auto& shown = *surgery_.shown;
    shown.hair.seconds += std::exchange(shown.frame, 0);
    auto view = app::drawSimView(lot_, renderer_, lotLife_->animations(), shown.actor, ts2::scene::simViewPose(shown.actor.age), width, height,
                                 turn, shown.hair, away);
    renderer_.show(lotShown());
    return view;
}

void Game::dragSurgeryFace(const LotLife::AppearanceHairs& sim, const ts2::faceshape::FaceShape& start, const SurgeryDialog::Steps& steps) {
    if (!surgery_.shown) {
        return;
    }
    const bool far = showsFarFace(lot_, surgery_.shown->actor);
    if (!surgery_.drag) {
        auto shown = surgery_.shownFace ? lotLife_->reshapedFaceVertices(sim, *surgery_.shownFace, {}, far) : std::nullopt;
        surgery_.drag = shown ? FaceDrag::begin(lot_, surgery_.shown->actor, std::move(*shown)) : std::nullopt;
        if (!surgery_.drag) {
            return;
        }
    }
    const auto face = lotLife_->reshapedFaceVertices(sim, start, steps, far);
    if (const std::uint32_t moved = face ? surgery_.drag->move(lot_, *face) : 0; moved > 0) {
        renderer_.updateMeshVertices(lot_, surgery_.drag->mesh(), {{0, moved}});
    }
}

void Game::answerSurgery(bool ok) {
    if (lotLife_) {
        auto& world = lotLife_->simulation().world();
        if (const auto* asked = world.changeAppearanceAsked(); ok && asked != nullptr && surgery_.sim == asked->asker) {
            if (lotLife_->wearReshapedFace(asked->asker, surgery_.window.face(), false)) {
                portraitRedraw_ = asked->asker;
            }
        }
        world.answerChangeAppearance(ok);
    }
    closeSurgery();
}

void Game::dropSurgerySim() {
    if (surgery_.shown) {
        dropViewSim(*surgery_.shown);
    }
    surgery_.shown.reset();
    surgery_.shownFace.reset();
    surgery_.drag.reset();
}

void Game::closeSurgery() {
    if (surgery_.window.turning()) {
        ts2::platform::showCursor();
    }
    if (lotLife_ && surgery_.pausedBefore) {
        lotLife_->setPaused(*surgery_.pausedBefore);
    }
    surgery_.pausedBefore.reset();
    surgery_.sim.reset();
    dropSurgerySim();
    surgery_.window.close(screen_);
}

} // namespace app
