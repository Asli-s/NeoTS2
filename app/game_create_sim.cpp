#include "game.hpp"
#include "sims_in_view.hpp"

#include "content/cameras.hpp"
#include "diag/log.hpp"
#include "scene/create_sim_camera.hpp"

#include <algorithm>
#include <chrono>
#include <format>
#include <future>

namespace app {

namespace pf = ts2::platform;

namespace {

constexpr std::uint32_t kVideo = 0x8DA3ADEC, kFamilyIcon = 0x8DA3ADF0, kStudentsIcon = 0x8DA3ADF5;
constexpr std::size_t kVideoSweep = 101;  // the frame the closing sweep starts at
constexpr std::uint32_t kLoadingTexts = 0x7FA7DC7C, kCreateFamilyText = 0x00070003, kCreateStudentsText = 0x00C80002;  // string ids, leakcheck: ok
constexpr std::uint32_t kYesButton = 0x5301814C, kNoButton = 0x53018149;

} // namespace

void Game::enterCreateSim() {
    const std::string lot = hoodUi_.collegeOpen() ? "YACAS!" : "CAS!";
    const auto file = ts2::content::globalLot(install_, lot);
    if (!file) {
        ts2::diag::error(std::format("Create a Sim can't open: the game's lot {} is missing", lot));
        return;
    }
    if (freeCam_ && hoodOrbitBefore_) {
        toggleFreeCamera();
    }
    endCameraDrag();
    ts2::diag::step("opening Create a Sim");
    createSim_.emplace();
    createSim_->college = hoodUi_.collegeOpen();
    enteredLot_ = 0;
    hoodSavedInLot_ = false;
    lotFile_.clear();  // never written back to the game's lot
    buildLot(0, *file, std::nullopt, openPackage_);
    loadingScreen_.open(screen_, uiWidth_, uiHeight_,
                        {kVideo, createSim_->college ? kStudentsIcon : kFamilyIcon, {},
                         data_.text(kLoadingTexts, createSim_->college ? kCreateStudentsText : kCreateFamilyText), kVideoSweep},
                        lotLoadStarted_);
}

// The scripts run from the start, as nothing in Create a Sim pauses.
void Game::startCreateSim() {
    constexpr int kLoadTicks = 10;
    pickCreateSimFamily();
    for (int i = 0; i < kLoadTicks; ++i) {
        lotLife_->simulation().tick();
    }
    lotLife_->setPaused(false);
    if (audio_ && options_.shot.empty()) {
        audio_->startMusic("cas");
    }
    ts2::diag::step(std::format("Create a Sim is ready after {:.1f} s", static_cast<double>(ts2::platform::ticksNs() - lotLoadStarted_) / 1e9));
}

bool Game::createSimEffect(const ts2::sim::EffectCommand& c) {
    const ts2::effects::File* file = effectsFiles_ ? effectsFiles_->all() : nullptr;
    const std::string camera = file != nullptr ? ts2::scene::effectCameraName(*file, c.name) : std::string{};
    if (camera.empty()) {
        return false;
    }
    if (c.what == ts2::sim::EffectCommand::Do::Start || c.what == ts2::sim::EffectCommand::Do::StartOnce) {
        createSim_->asked = CreateSim::Asked{camera, c.object, c.bone};
    }
    return true;
}

// Goes to the view the scripts asked for last, once the bone it stands on is drawn.
void Game::moveCreateSimCamera(float milliseconds) {
    CreateSim& create = *createSim_;
    if (create.asked) {
        const auto where = effectPlaces()(create.asked->object, create.asked->bone);
        using State = ts2::scene::ObjectEffects::Where::State;
        if (where.state == State::Here) {
            auto known = create.cameras.find(create.asked->camera);
            if (known == create.cameras.end()) {
                known = create.cameras.emplace(create.asked->camera, ts2::content::findCamera(install_, create.asked->camera)).first;
            }
            if (!known->second || !create.camera.go(*known->second, where.place.position, where.place.rotation)) {
                ts2::diag::warnOnce("Create a Sim: the camera " + create.asked->camera + " is missing or broken");
            }
            create.asked.reset();
        } else if (where.state != State::NotReady) {
            ts2::diag::warnOnce("Create a Sim: no bone " + create.asked->bone + " for the camera " + create.asked->camera);
            create.asked.reset();
        }
    }
    create.camera.step(milliseconds);
}

std::optional<ts2::render::Camera> Game::createSimView() const {
    const auto view = createSim_ ? createSim_->camera.view() : std::nullopt;
    if (!view) {
        return std::nullopt;
    }
    ts2::render::Camera c;
    const auto forward = view->forward();
    c.eye = view->eye;
    c.target = {view->eye[0] + forward[0], view->eye[1] + forward[1], view->eye[2] + forward[2]};
    c.up = view->up();
    c.fovX = view->fov * kPi / 180;
    c.nearPlane = view->nearClip;
    c.farPlane = view->farClip;
    return c;
}

// The window opens when the loading video has ended.
void Game::updateCreateSimLoading(std::uint64_t now) {
    if (!createSim_ || createSim_->window.isOpen() || createSim_->failed) {
        return;
    }
    const bool lotFailed = !inLot_ && !lotBuilding_.valid();
    const bool simulationFailed = inLot_ && !lotLife_ && !lotSimBuilding_.valid();
    if (lotFailed || simulationFailed) {
        createSim_->failed = true;
        ts2::diag::error("Create a Sim could not be opened");
        loadingScreen_.close(screen_);
        if (inLot_) {
            leaveFor(std::nullopt);
        } else {
            closeCreateSim();
        }
        return;
    }
    // Without the game's cameras or effects no view comes, and the room opens in the lot's own view.
    constexpr double kMostViewWait = 10;
    const bool viewReady = createSim_->camera.view() || (lotLife_ && lotRealSeconds_ > kMostViewWait);
    const bool clothesReady = lotLife_ && lotLife_->outfitCatalog().wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    if (!createSim_->closing && clothesReady && viewReady && renderer_.uploaded()) {
        createSim_->closing = true;
        loadingScreen_.finish(screen_);
    }
    if (!createSim_->closing || !loadingScreen_.ended()) {
        loadingScreen_.tick(screen_, now);
        return;
    }
    loadingScreen_.close(screen_);
    constexpr std::uint32_t kNightlifePack = 2, kPetsPack = 6;
    createSim_->window.open(screen_, uiHeight_, createSim_->college, (installedPacks_ & (1u << kPetsPack)) != 0,
                            (installedPacks_ & (1u << kNightlifePack)) != 0, lotLife_->simulation().world().wantDefinitions());
    createSim_->window.fit(screen_, uiWidth_, uiHeight_, options_.createSimRight);
    cursors_.show(app::Cursors::kArrow);
}

void Game::updateCreateSim(std::uint64_t now) {
    const double ms = std::min(100.0, static_cast<double>(now - lastFrame_) / 1e6);
    if (!lotLife_ && !stepTaken_) {
        startLotLife();
    }
    if (lotLife_) {
        moveCreateSimCamera(static_cast<float>(ms));
    }
    const auto camera = viewCamera();
    createSim_->window.fit(screen_, uiWidth_, uiHeight_, options_.createSimRight);
    createSim_->window.tick(screen_);
    createSim_->turnOns.tick(screen_);
    if (lotLife_) {
        updateCreateSimSim();
        lotLife_->markOnScreen(simsInView(lot_, camera, width_, height_));
    }
    float eye[3] = {camera.eye[0], camera.eye[1], camera.eye[2]};
    lotPlace_.rigidInverse().apply(eye, true);
    lotView_.view.eyeHeight = eye[2];
    lotView_.view.eye = std::array<float, 2>{camera.eye[0], camera.eye[1]};
    lotVisible_ = lotShown();
    renderer_.show(lotVisible_);
    if (lotLife_) {
        lotLife_->setCamera(camera.eye);
        lotLife_->update(ms, lot_);
        if (lotDaylight_) {
            lotDaylight_->update(ms / 1000, lotLife_->simulation().globals(), *assets_.get(), lot_, renderer_, *lotLife_);
        }
    }
    app::animateActors(lot_, lotLife_ ? lotLife_->seconds() : 0.0, renderer_, lotPose_);
    updateLotEffects(static_cast<float>(ms / 1000));
    lotRealSeconds_ += ms / 1000;
    renderer_.setTime(static_cast<float>(lotRealSeconds_));
    if (lotLife_) {
        sendLotChanges();
    }
}

void Game::createSimEvent(const pf::Event& e) {
    if (e.type == pf::Event::Type::Quit) {
        ts2::diag::step("window closed");
        running_ = false;
        return;
    }
    if (!createSim_->window.isOpen()) {
        return;
    }
    if (e.type == pf::Event::Type::KeyDown && createSimAsk_.isOpen()) {
        if ((e.key == pf::Key::Return || e.key == pf::Key::Escape) && !e.repeat && !e.shift && !e.ctrl && !e.alt && mouseHeld_ == 0) {
            answerCreateSimAsk(e.key == pf::Key::Return);
        }
        return;
    }
    if (e.type == pf::Event::Type::KeyDown && createSimMessage_.isOpen()) {
        if ((e.key == pf::Key::Return || e.key == pf::Key::Escape) && !e.repeat && !e.shift && !e.ctrl && !e.alt && mouseHeld_ == 0) {
            closeCreateSimMessage();
        }
        return;
    }
    if (e.type != pf::Event::Type::MouseMotion && e.type != pf::Event::Type::MouseDown && e.type != pf::Event::Type::MouseUp &&
        e.type != pf::Event::Type::MouseWheel && e.type != pf::Event::Type::KeyDown && e.type != pf::Event::Type::Text) {
        return;
    }
    float x = 0, y = 0;
    pf::mousePosition(x, y);
    if (scriptedMouse_) {
        x = e.x;
        y = e.y;
    }
    if ((e.type == pf::Event::Type::MouseDown || e.type == pf::Event::Type::MouseUp) && e.button == pf::MouseButton::Left) {
        down_ = e.type == pf::Event::Type::MouseDown;
    }
    const auto [ux, uy] = toUi(x, y);
    if (createSim_->turnOns.isOpen()) {
        if (createSim_->turnOns.mouseEvent(screen_, e, ux, uy)) {
            return;
        }
    } else if (!createSimAsk_.isOpen() && !createSimMessage_.isOpen()) {
        if (createSim_->window.nameEvent(screen_, e, ux, uy)) {
            return;
        }
        const bool held = createSim_->window.personality().mouseEvent(e, ux, uy);
        followCreateSimSliders();
        if (held) {
            return;
        }
    }
    if (e.type == pf::Event::Type::MouseWheel && e.wheel != 0 && createSim_->window.turnsAt(screen_, ux, uy)) {
        createSim_->camera.wheel(e.wheel);
    }
    if (e.type == pf::Event::Type::KeyDown || e.type == pf::Event::Type::Text || e.type == pf::Event::Type::MouseWheel) {
        return;
    }
    if (e.type == pf::Event::Type::MouseMotion) {
        if (createSim_->dragX && createSim_->editing && lotLife_) {
            constexpr float kTurnPerPixel = 0.01f, kMostPixels = 10000;
            const float moved = std::clamp(static_cast<float>(ux) - *createSim_->dragX, -kMostPixels, kMostPixels);
            const auto* sim = lotLife_->simulation().world().find(createSim_->editing->sim.object);
            constexpr std::size_t kContainer = 2;
            if (moved != 0 && sim != nullptr && sim->data[kContainer] > 0) {
                lotLife_->turnPlatform(sim->data[kContainer], moved * kTurnPerPixel);
                createSim_->dragged = true;
            }
            createSim_->dragX = static_cast<float>(ux);
        } else {
            const bool turns = createSim_->editing && createSim_->window.turnsAt(screen_, ux, uy);
            cursors_.show(turns ? app::Cursors::kSimsRotate : app::Cursors::kArrow);
        }
    } else if (e.button == pf::MouseButton::Left) {
        // Turning hides the pointer, and letting go puts it back where the drag began.
        if (std::exchange(createSim_->dragX, std::nullopt)) {
            pf::showCursor();
            if (pf::Window* window = pf::mouseFocus()) {
                window->warpMouse(createSim_->dragFrom.first, createSim_->dragFrom.second);
            }
        }
        if (down_ && createSim_->editing && createSim_->window.turnsAt(screen_, ux, uy)) {
            createSim_->dragX = static_cast<float>(ux);
            createSim_->dragFrom = {x, y};
            pf::hideCursor();
        }
    }
    if (const auto clicked = screen_.mouse(ux, uy, down_, static_cast<double>(ts2::platform::ticksNs()) / 1e9)) {
        createSimClicked(*clicked);
    }
}

void Game::createSimClicked(int window) {
    if (const auto button = createSimAsk_.clicked(screen_, window)) {
        answerCreateSimAsk(*button == kYesButton);
        return;
    }
    if (createSimMessage_.isOpen()) {
        if (createSimMessage_.clicked(screen_, window)) {
            closeCreateSimMessage();
        }
        return;
    }
    if (createSim_->turnOns.isOpen()) {
        if (const auto number = createSim_->turnOns.clicked(screen_, window)) {
            pickCreateSimTurnOn(*number);
        }
        return;
    }
    keepCreateSimNames();
    using Action = app::CreateSimWindow::Action;
    const auto click = createSim_->window.clicked(screen_, window);
    if (click.action == Action::CancelHousehold || click.action == Action::CancelSim) {
        askCreateSimCancel(click.action == Action::CancelSim);
    } else if (click.action != Action::None) {
        editCreateSimSim(click);
    }
}

void Game::askCreateSimCancel(bool sim) {
    constexpr std::uint32_t kFamilyTexts = 0x7F549C7F, kCollegeTexts = 0x7F2128D7, kUiText = 0x7FA7DC7C;
    constexpr std::uint32_t kFamilyTitle = 0x008C0014, kFamilyQuestion = 0x008C0013, kCollegeTitle = 0x00C80008, kCollegeQuestion = 0x00C80009;  // string ids, leakcheck: ok
    constexpr std::uint32_t kSimTitle = 0x00830002, kSimQuestion = 0x0083000E;  // string ids, leakcheck: ok
    constexpr std::uint32_t kYesText = 0x008E0003, kNoText = 0x008E0004;  // string ids, leakcheck: ok
    const bool college = createSim_->college;
    const std::uint32_t texts = college && !sim ? kCollegeTexts : kFamilyTexts;
    createSim_->asking = sim ? CreateSim::Asking::CancelSim : CreateSim::Asking::CancelHousehold;
    createSim_->window.leaveNames(screen_);
    createSimAsk_.open(screen_, uiWidth_, uiHeight_, data_.text(texts, sim ? kSimTitle : college ? kCollegeTitle : kFamilyTitle),
                       data_.text(texts, sim ? kSimQuestion : college ? kCollegeQuestion : kFamilyQuestion),
                       {{kYesButton, data_.text(kUiText, kYesText)}, {kNoButton, data_.text(kUiText, kNoText)}});
}

void Game::answerCreateSimAsk(bool yes) {
    createSimAsk_.close(screen_);
    if (!yes) {
        return;
    }
    switch (createSim_->asking) {
    case CreateSim::Asking::CancelSim: cancelCreateSimSim(); break;
    case CreateSim::Asking::DeleteSim: deleteCreateSimMember(); break;
    case CreateSim::Asking::CancelHousehold: leaveFor(std::nullopt); break;
    }
}

void Game::closeCreateSim() {
    if (!createSim_) {
        return;
    }
    if (audio_) {
        audio_->fadeOutMusic("cas", 0);
    }
    createSimAsk_.close(screen_);
    createSimMessage_.close(screen_);
    createSim_->turnOns.close(screen_);
    createSim_->window.close(screen_);
    createSim_.reset();
}

} // namespace app
