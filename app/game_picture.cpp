// The picture-in-picture window: a second view of the lot a script opens to show what happens out
// of sight, and the camera moves scripts ask for.

#include "game.hpp"

#include "diag/log.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>

namespace app {

namespace {

namespace render = ts2::render;

constexpr float kOpenDistance = 15;          // tiles from the object as the window opens
constexpr float kFieldOfView = 0.4f;         // radians across
constexpr float kNear = 0.1f, kFar = 500;
// An object this close to the middle of the screen, in half screens, is seen already.
constexpr float kInViewShare = 0.7f;
constexpr std::size_t kHolderField = 2;  // object data: what carries the object or has it in a slot
constexpr int kMaxHolders = 32;  // a broken save can have objects hold each other in a circle

} // namespace

std::optional<render::Vec3> Game::pictureSpot(std::int16_t id) const {
    if (!lotLife_ || !lot_.floorHeight) {
        return std::nullopt;
    }
    const auto& world = lotLife_->simulation().world();
    const ts2::sim::SimObject* object = world.find(id);
    // What is carried or sits in a slot is shown with what holds it.
    for (int i = 0; object != nullptr && i < kMaxHolders; ++i) {
        const ts2::sim::SimObject* holder = world.find(object->data[kHolderField]);
        if (holder == nullptr) {
            break;
        }
        object = holder;
    }
    if (object == nullptr || object->x == ts2::sim::kOffLot || object->y == ts2::sim::kOffLot) {
        return std::nullopt;
    }
    // The lot's x and y are the position's y and x.
    const float x = static_cast<float>(object->y) / 65536.0f, y = static_cast<float>(object->x) / 65536.0f;
    float at[3] = {x, y, lot_.floorHeight(object->level, x, y)};
    lotPlace_.apply(at, true);
    return render::Vec3{at[0], at[1], at[2]};
}

bool Game::inViewAlready(std::int16_t id) const {
    std::optional<render::Vec3> at = pictureSpot(id);
    if (const auto* object = lotLife_->simulation().world().find(id); object != nullptr && object->isPerson()) {
        at = simRoot(id);
    }
    if (!at) {
        return false;
    }
    const auto point = app::screenPoint(viewCamera(), 2, 2, *at);
    // A point behind the camera comes back as (-1, -1), which is outside too.
    return std::abs(point[0] - 1) < kInViewShare && std::abs(point[1] - 1) < kInViewShare;
}

void Game::openPicture(std::int16_t object) {
    if (!lotUi_.cameraOptions().flag(app::CameraOptionsPanel::kLivePicture, true) || !pictureSpot(object) || inViewAlready(object)) {
        closePicture();
        return;
    }
    if (!pictureWindow_.open(screen_)) {
        return;
    }
    const render::Camera main = viewCamera();
    picture_ = Picture{};
    picture_->object = object;
    picture_->look = render::normalize(render::sub(main.target, main.eye));
    picture_->distance = kOpenDistance;
    picture_->nearPlane = kNear;
    picture_->farPlane = kFar;
    ts2::diag::step("picture-in-picture window opened");
}

void Game::closePicture() {
    if (!picture_) {
        return;
    }
    picture_.reset();
    pictureWindow_.show(false);
    renderer_.dropInset();
}

std::optional<render::Camera> Game::pictureCamera() const {
    if (!picture_ || !pictureWindow_.shown()) {
        return std::nullopt;
    }
    render::Camera c;
    c.target = picture_->target;
    for (std::size_t k = 0; k < 3; ++k) {
        c.eye[k] = c.target[k] - picture_->look[k] * picture_->distance;
    }
    c.fovX = kFieldOfView;
    c.nearPlane = picture_->nearPlane;
    c.farPlane = picture_->farPlane;
    return c;
}

void Game::updatePicture() {
    for (const ts2::sim::CameraCommand& command : lotLife_->simulation().world().takeCameraCommands()) {
        followCameraCommand(command);
    }
    if (!picture_) {
        return;
    }
    // After a swap it shows the point the view left, or the Sim tracked since.
    if (picture_->object == 0 && orbit_.subject) {
        picture_->object = trackedSim_;
    }
    if (picture_->object != 0) {
        const auto spot = pictureSpot(picture_->object);
        if (!spot) {
            closePicture();
            return;
        }
        picture_->target = *spot;
    }
    pictureWindow_.show(lotUi_.liveMode() && !freeCam_ && !watchingCutscene());
    pictureWindow_.place(uiWidth_, uiHeight_, lotUi_.livePanelCorner());
}

void Game::drawPicture() {
    const auto camera = pictureCamera();
    if (!camera || !inLot_) {
        return;
    }
    const auto side = static_cast<unsigned>(std::lround(static_cast<float>(pictureWindow_.side()) * uiScale_));
    if (side > 0) {
        (void)renderer_.drawInset(*camera, side, side);
    }
}

void Game::swapPicture() {
    const auto seen = pictureCamera();
    if (!seen || freeCam_ || !orbit_.rig) {
        return;
    }
    const render::Camera main = orbit_.camera();
    const float distance = orbit_.distance;
    const render::Vec3 look = picture_->look;
    orbit_.subject = nullptr;
    picture_->object = 0;
    picture_->target = main.target;
    picture_->look = render::normalize(render::sub(main.target, main.eye));
    picture_->distance = distance;
    picture_->nearPlane = main.nearPlane;
    picture_->farPlane = main.farPlane;
    app::FreeCamera::handOver(
        orbit_, seen->eye, look,
        [this](const app::Vec3& p) {
            float at[3] = {p[0], p[1], p[2]};
            lotPlace_.rigidInverse().apply(at, true);
            return app::Vec3{at[0], at[1], at[2]};
        },
        [this](const app::Vec3& p) {
            float at[3] = {p[0], p[1], p[2]};
            lotPlace_.apply(at, true);
            return app::Vec3{at[0], at[1], at[2]};
        });
}

bool Game::centreOnObject(std::int16_t id) {
    const auto* object = lotLife_ ? lotLife_->simulation().world().find(id) : nullptr;
    if (object == nullptr) {
        return false;
    }
    if (object->isPerson()) {
        orbit_.subject = nullptr;
        return centreOnSim(id);
    }
    const auto spot = pictureSpot(id);
    if (!spot) {
        return false;
    }
    orbit_.subject = nullptr;
    showSimStorey(*object);
    orbit_.centreOn(*spot);
    return true;
}

void Game::followCameraCommand(const ts2::sim::CameraCommand& command) {
    using What = ts2::sim::CameraCommand::What;
    if (command.what == What::Show) {
        openPicture(command.object);
        return;
    }
    if (command.what == What::Hide) {
        closePicture();
    } else {
        centreOnObject(command.object);
    }
    if (command.zoom && orbit_.rig && !orbit_.rig->levels.empty()) {
        using Zoom = ts2::sim::CameraCommand::Zoom;
        const auto& levels = orbit_.rig->levels;  // the farthest first
        const std::size_t level = *command.zoom == Zoom::Far ? 0 : *command.zoom == Zoom::Middle ? levels.size() / 2 : levels.size() - 1;
        orbit_.freeZoom = false;
        orbit_.distanceGoal = std::clamp(levels[level].distance, orbit_.minDistance, orbit_.maxDistance);
    }
}

bool Game::pictureMouse(const ts2::platform::Event& e, int x, int y) {
    if (!pictureWindow_.shown()) {
        return false;
    }
    const bool wasMoving = pictureWindow_.moving();
    pictureWindow_.mouse(e, x, y);
    if (wasMoving && e.type == ts2::platform::Event::Type::MouseMotion) {
        cursors_.show(app::Cursors::kHandHolding);
        return true;
    }
    const auto over = screen_.buttonAt(x, y);
    if (over && e.type == ts2::platform::Event::Type::MouseDown && e.button == ts2::platform::MouseButton::Right && pictureWindow_.isView(*over)) {
        if (picture_->object != 0) {
            centreOnObject(picture_->object);
        } else {
            orbit_.centreOn(picture_->target);
        }
        return true;
    }
    return false;
}

bool Game::pictureClicked(int window) {
    switch (pictureWindow_.clicked(window)) {
    case app::PictureWindow::Click::Close: closePicture(); return true;
    case app::PictureWindow::Click::View: swapPicture(); return true;
    case app::PictureWindow::Click::None: break;
    }
    return pictureWindow_.isHandle(window);
}

} // namespace app
