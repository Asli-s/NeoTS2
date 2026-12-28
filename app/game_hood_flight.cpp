#include "game.hpp"
#include "game_shared.hpp"

#include "content/user_props.hpp"
#include "scene/hood_flight.hpp"

#include <algorithm>
#include <cmath>

namespace app {

namespace pf = ts2::platform;

namespace {

ts2::render::Camera seenBy(const ts2::render::Camera& own, const ts2::scene::EffectView& view) {
    auto camera = own;
    if (view.eye) {
        const Vec3 ahead = ts2::render::normalize(ts2::render::sub(camera.target, camera.eye));
        for (std::size_t k = 0; k < 3; ++k) {
            camera.eye[k] = (*view.eye)[k];
            camera.target[k] = camera.eye[k] + ahead[k];
        }
    }
    if (view.forward && view.up) {
        for (std::size_t k = 0; k < 3; ++k) {
            camera.target[k] = camera.eye[k] + (*view.forward)[k];
            camera.up[k] = (*view.up)[k];
        }
    }
    // In radians and units. They guard against broken files.
    constexpr float kNarrowest = 0.01f, kWidest = 3.0f, kNearest = 0.01f, kFarthest = 10000.0f;
    if (view.fov) {
        camera.fovX = std::clamp(*view.fov, kNarrowest, kWidest);
    }
    if (view.nearPlane) {
        camera.nearPlane = std::clamp(*view.nearPlane, kNearest, kFarthest / 2);
    }
    if (view.farPlane) {
        camera.farPlane = *view.farPlane;
    }
    camera.farPlane = std::clamp(camera.farPlane, camera.nearPlane * 2, kFarthest);
    const auto finite = [](const Vec3& v) { return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]); };
    const bool sound = finite(camera.eye) && finite(camera.target) && finite(camera.up) && std::isfinite(camera.fovX) &&
                       std::isfinite(camera.nearPlane) && std::isfinite(camera.farPlane);
    return sound ? camera : own;
}

} // namespace

bool Game::startHoodFlight() {
    constexpr const char* kSetting = "CameraNeighborhoodFlythroughEnabled";
    const auto cheat = cheats_.value(kSetting);
    const bool on = cheat && std::holds_alternative<bool>(*cheat) ? std::get<bool>(*cheat)
                                                                  : ts2::content::readUserProps(options_.user).flag(kSetting).value_or(true);
    const bool scripted = !options_.shot.empty() || options_.lot > 0 || options_.createSim || options_.clickX >= 0 || options_.cardX >= 0 || !options_.bin.empty();
    if (!on || scripted || !hoodEffectPlayer_) {
        return false;
    }
    hoodEffectPlayer_->letMoveView();
    hoodFlight_ = hoodEffectPlayer_->create(ts2::scene::flightEffect(openName_));
    if (!hoodFlight_) {
        return false;
    }
    const float x = static_cast<float>(hood_.stats.width) * 5, y = static_cast<float>(hood_.stats.height) * 5;
    float height = hood_.stats.seaLevel;
    if (hoodEffectTerrain_.height) {
        height = std::max(height, hoodEffectTerrain_.height(x, y));
    }
    ts2::diag::step("neighborhood flight");
    hoodFlight_->place(ts2::scene::EmitterPlace::at({x, y, height}));
    hoodFlight_->start(false);
    constexpr float kFirstStep = 0.001f;
    hoodEffectPlayer_->update(kFirstStep, kFirstStep);
    showHoodFlight();
    hoodUi_.hideAll(true);
    pf::hideCursor();
    return true;
}

void Game::showHoodFlight() {
    if (!hoodEffectPlayer_) {
        return;
    }
    if (const auto held = hoodEffectPlayer_->takeHeldView()) {
        if (held->eye) {
            hoodViewHeld_ = renderer_.holdView(seenBy(orbit_.camera(), *held)) || hoodViewHeld_;
        }
    }
    if (hoodViewHeld_) {
        if (const float strength = hoodEffectPlayer_->heldViewStrength(); strength > 0) {
            renderer_.setHeldView(strength);
        } else if (hoodFlight_) {
            renderer_.setHeldView(0);
        } else {
            dropHoodFade();
        }
    }
    if (hoodFlight_) {
        hoodFlightCamera_ = seenBy(orbit_.camera(), hoodEffectPlayer_->view());
    }
}

void Game::dropHoodFade() {
    if (std::exchange(hoodViewHeld_, false)) {
        renderer_.dropHeldView();
    }
}

void Game::endHoodFlight() {
    if (!hoodFlight_) {
        return;
    }
    if (hoodFlight_->running()) {
        hoodFlight_->stop(true);
        dropHoodFade();
    }
    hoodFlight_.reset();
    hoodFlightCamera_.reset();
    hoodUi_.hideAll(false);
    pf::showCursor();
    openFirstVisitWindows();
}

bool Game::hoodFlightEvent(const pf::Event& e) {
    using Type = pf::Event::Type;
    if (flightClick_ && e.type == Type::MouseUp && e.button == *flightClick_) {
        flightClick_.reset();
        return true;
    }
    if (!hoodFlight_) {
        return false;
    }
    if (e.type == Type::MouseMotion) {
        return true;
    }
    endHoodFlight();
    if (e.type == Type::MouseDown) {
        flightClick_ = e.button;
    }
    return e.type == Type::MouseDown || e.type == Type::MouseUp || e.type == Type::MouseWheel;
}

} // namespace app
