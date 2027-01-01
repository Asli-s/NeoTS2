#include "game.hpp"
#include "sims_in_view.hpp"

#include "content/cameras.hpp"
#include "diag/log.hpp"
#include "scene/create_sim_camera.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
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
    if (audio_ && options_.shot.empty()) {
        audio_->enterMusic(ts2::audio::Music::CreateASim);
    }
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
    lotLife_->simulation().setMode(ts2::sim::LotSimulation::Mode::CreateASim);
    lotLife_->setPaused(false);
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
                known = create.cameras.emplace(create.asked->camera, ts2::content::findCamera(lotUi_.products(), create.asked->camera, options_.user)).first;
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
    // The game's cameras give the width a 4:3 screen shows. A wider screen shows the height a 4:3
    // one would, so the Sim isn't cut off. While the pages show, that view sits at the screen's left.
    constexpr float kGameAspect = 4.0f / 3.0f;
    if (width_ > 0 && height_ > 0) {
        const float aspect = static_cast<float>(width_) / static_cast<float>(height_);
        if (aspect > kGameAspect) {
            c.fovY = 2 * std::atan(std::tan(c.fovX / 2) / kGameAspect);
            c.fovX = 0;
            c.shiftX = createSim_->editing || createSim_->members.empty() ? kGameAspect / aspect - 1 : 0;
        }
    }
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
            if (audio_ && options_.shot.empty()) {
                audio_->enterMusic(ts2::audio::Music::Neighborhood);
            }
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
    createSim_->window.open(screen_, uiWidth_, uiHeight_, createSim_->college, (installedPacks_ & (1u << kPetsPack)) != 0,
                            (installedPacks_ & (1u << kNightlifePack)) != 0, lotLife_->simulation().world().wantDefinitions());
    createSim_->window.fit(screen_, uiWidth_, uiHeight_);
    loadCreateSimOptions();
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
    if (createSim_->window.fit(screen_, uiWidth_, uiHeight_)) {
        createSim_->faceListsFor.reset();
        createSim_->clothesListsFor.reset();
        createSim_->hairShownFor.reset();
        createSim_->headsFor.reset();
        createSim_->simBinFor.reset();
        createSim_->skinBinFor.reset();
        if (createSim_->editing) {
            showCreateSimSim();
        }
    }
    createSimOptions_.fit(width_, height_, uiWidth_, uiHeight_);
    createSim_->window.tick(screen_);
    updateCreateSimCollections();
    createSim_->packageBreed.tick();
    createSim_->turnOns.tick(screen_);
    if (createSimOptions_.tick(ts2::platform::ticksNs() / 1'000'000) == app::CreateSimOptions::Result::GraphicsChanged) {
        createSimOptionChanged(app::CreateSimOptions::Result::GraphicsChanged);
    }
    if (lotLife_) {
        updateCreateSimSim();
        lotLife_->markOnScreen(simsInView(lot_, renderer_, camera, width_, height_));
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

bool Game::createSimCheatEvent(const pf::Event& e) {
    bool took = false;
    if (e.type == pf::Event::Type::KeyDown && !e.repeat && !createSim_->packageBreed.isOpen() && !createSim_->collections.windowOpen()) {
        const auto binding = keyBinding(e);
        if (binding && binding->command == app::command::kToggleCheatWindow) {
            cheatConsole_.toggle(screen_, uiWidth_);
            took = true;
        }
    }
    took = took || cheatConsoleEvent(e);
    if (took && cheatConsole_.takesKeys() && (e.type == pf::Event::Type::KeyDown || e.type == pf::Event::Type::MouseDown)) {
        createSim_->window.leaveNames(screen_);
        pf::startTextInput();
    }
    return took;
}

void Game::createSimEvent(const pf::Event& e) {
    if (e.type == pf::Event::Type::Quit) {
        askToCloseWindow();
        return;
    }
    if (!createSim_->window.isOpen() || customStationsEvent(e) || createSimCheatEvent(e)) {
        return;
    }
    if (e.type == pf::Event::Type::KeyDown && quitBox_.isOpen()) {
        if (e.key == pf::Key::Escape && !e.repeat) {
            closeQuitBox();
        }
        return;
    }
    if (e.type == pf::Event::Type::KeyDown && createSimAsk_.isOpen()) {
        if ((e.key == pf::Key::Return || e.key == pf::Key::Escape) && !e.repeat && !e.shift && !e.ctrl && !e.alt && mouseHeld_ == 0) {
            answerCreateSimAsk(e.key == pf::Key::Return);
        }
        return;
    }
    if (e.type == pf::Event::Type::KeyDown && createSim_->familyTree.isOpen() && !createSimAsk_.isOpen() && !createSimMessage_.isOpen()) {
        if ((e.key == pf::Key::Return || e.key == pf::Key::Escape) && !e.repeat && !e.shift && !e.ctrl && !e.alt && mouseHeld_ == 0) {
            using Result = app::CreateSimFamilyTree::Result;
            if (const auto result = createSim_->familyTree.key(screen_, e.key == pf::Key::Return); result != Result::None) {
                closeCreateSimFamilyTree(result == Result::Accept);
            }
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
    const bool turning = createSim_->dragX.has_value();
    if (createSim_->packageBreed.isOpen()) {
        if (!quitBox_.isOpen()) {
            answerCreateSimPackageBreed(createSim_->packageBreed.event(e, ux, uy));
        }
    } else if (createSim_->collections.windowOpen()) {
        if (!createSimAsk_.isOpen() && !quitBox_.isOpen()) {
            createSim_->collections.event(e, ux, uy);
        }
    } else if (createSim_->familyTree.isOpen()) {
        if (createSim_->familyTree.mouseEvent(screen_, e, ux, uy)) {
            return;
        }
    } else if (createSim_->turnOns.isOpen()) {
        if (createSim_->turnOns.mouseEvent(screen_, e, ux, uy)) {
            return;
        }
    } else if (createSim_->makeChild.isOpen()) {
        if (!createSimAsk_.isOpen() && createSimMakeChildMouse(e, ux, uy, x, y)) {
            return;
        }
    } else if (!createSimAsk_.isOpen() && !createSimMessage_.isOpen() && !quitBox_.isOpen()) {
        const bool optionsTook = createSimOptions_.mouseEvent(e, ux, uy);
        if (createSimOptions_.takeAudioChanged()) {
            createSimOptionChanged(app::CreateSimOptions::Result::AudioChanged);
        }
        if (optionsTook) {
            return;
        }
        if (createSim_->window.nameEvent(screen_, e, ux, uy)) {
            return;
        }
        const bool held = createSim_->window.personality().mouseEvent(e, ux, uy);
        followCreateSimSliders();
        const bool faceHeld = createSim_->window.petPages().mouseEvent(screen_, e, ux, uy) ||
                              createSim_->window.headBin().mouseEvent(screen_, e, ux, uy) ||
                              createSim_->window.simBin().mouseEvent(screen_, e, ux, uy) ||
                              createSim_->window.skinBin().mouseEvent(screen_, e, ux, uy) ||
                              createSim_->window.hair().mouseEvent(screen_, e, ux, uy) ||
                              createSim_->window.clothes().mouseEvent(screen_, e, ux, uy) ||
                              createSim_->window.cosmetics().mouseEvent(screen_, e, ux, uy);
        if (const auto drag = createSim_->window.hair().takeFaceDrag()) {
            dragCreateSimFace(*drag);
        }
        if (const auto change = createSim_->window.hair().takeFaceChange()) {
            editCreateSimFace(*change);
        }
        if (const auto nudge = createSim_->window.hair().takePresetNudge()) {
            pickCreateSimFacePreset(*nudge, true);
        }
        if (held || faceHeld) {
            return;
        }
    }
    if (e.type == pf::Event::Type::MouseWheel && e.wheel != 0 && !createSim_->makeChild.isOpen() && createSim_->window.turnsAt(screen_, ux, uy)) {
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
            const bool turns = createSim_->editing && !createSim_->makeChild.isOpen() && createSim_->window.turnsAt(screen_, ux, uy);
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
        if (down_ && createSim_->editing && !createSim_->makeChild.isOpen() && createSim_->window.turnsAt(screen_, ux, uy)) {
            createSim_->dragX = static_cast<float>(ux);
            createSim_->dragFrom = {x, y};
            pf::hideCursor();
        }
    }
    // The hidden pointer of a turn doesn't light the buttons or play their sound.
    if (turning) {
        return;
    }
    if (const auto clicked = screen_.mouse(ux, uy, down_, static_cast<double>(ts2::platform::ticksNs()) / 1e9)) {
        createSimClicked(*clicked);
    }
}

void Game::loadCreateSimOptions() {
    createSimOptions_.load(createSim_->window.root(), createSim_->window.puck());
    createSimOptions_.gameOptions().takeSettings(lotUi_.gameOptions());
    createSimOptions_.graphicsOptions().takeSettings(lotUi_.graphicsOptions());
    createSimOptions_.audioOptions().takeSettings(lotUi_.audioOptions());
    createSimOptions_.cameraOptions().takeSettings(lotUi_.cameraOptions());
    createSimOptions_.gameTips().takeTips(lotUi_.gameTips());
    createSimOptions_.credits().takeCredits(lotUi_.credits());
    createSimOptions_.audioOptions().setMusic(audio_.get());
    createSimOptions_.credits().setMusic(audio_.get());
    createSimOptions_.graphicsOptions().setWindowSize(width_, height_);
    createSimOptions_.graphicsOptions().setScreenRefreshRate(refreshRate_);
}

void Game::createSimOptionChanged(app::CreateSimOptions::Result result) {
    using Result = app::CreateSimOptions::Result;
    if (result == Result::GraphicsChanged) {
        lotUi_.graphicsOptions().takeSettings(createSimOptions_.graphicsOptions());
        hoodUi_.graphicsOptions().takeSettings(createSimOptions_.graphicsOptions());
        applyGraphicsOptions();
        if (createSimOptions_.graphicsOptions().takeDisplayChanged()) {
            applyDisplay(createSimOptions_.graphicsOptions().display());
        }
    } else if (result == Result::AudioChanged) {
        lotUi_.audioOptions().takeSettings(createSimOptions_.audioOptions());
        hoodUi_.audioOptions().takeSettings(createSimOptions_.audioOptions());
        applyAudioOptions();
    } else if (result == Result::GameChanged) {
        lotUi_.gameOptions().takeSettings(createSimOptions_.gameOptions());
        hoodUi_.gameOptions().takeSettings(createSimOptions_.gameOptions());
        applyCustomContent();
        applyLotViewOptions();
        sims1Turn_ = lotUi_.gameOptions().flag("rotateCameraSims1Mode", sims1Turn_);
    } else if (result == Result::CameraChanged) {
        lotUi_.cameraOptions().takeSettings(createSimOptions_.cameraOptions());
        hoodUi_.cameraOptions().takeSettings(createSimOptions_.cameraOptions());
        hoodDrift_ = lotUi_.cameraOptions().flag(app::CameraOptionsPanel::kDrift, true) ? hood_.drift : std::nullopt;
        if (lotLife_) {
            lotLife_->simulation().globals()[ts2::sim::global::kEventCameras] = lotUi_.cameraOptions().flag(app::CameraOptionsPanel::kEventCameras, true) ? 1 : 0;
        }
    }
}

void Game::askToQuitCreateSim() {
    endCameraDrag();
    quitBox_.open(screen_, data_, uiWidth_, uiHeight_, false, false, false, true);
}

void Game::createSimClicked(int window) {
    if (quitBox_.isOpen()) {
        if (const auto answer = quitBox_.clicked(screen_, window)) {
            closeQuitBox();
            if (*answer == app::QuitBox::Answer::Yes) {
                ts2::diag::step("quitting (Create a Sim)");
                running_ = false;
            }
        }
        return;
    }
    if (const auto button = createSimAsk_.clicked(screen_, window)) {
        answerCreateSimAsk(*button == kYesButton);
        return;
    }
    if (createSim_->packageBreed.isOpen()) {
        answerCreateSimPackageBreed(createSim_->packageBreed.clicked(window));
        return;
    }
    if (createSim_->collections.windowOpen()) {
        createSimCollectionWindowClicked(window);
        return;
    }
    if (createSimMessage_.isOpen()) {
        if (createSimMessage_.clicked(screen_, window)) {
            closeCreateSimMessage();
        }
        return;
    }
    if (createSim_->makeChild.isOpen()) {
        createSimMakeChildClicked(createSim_->makeChild.clicked(screen_, window));
        return;
    }
    if (createSim_->familyTree.isOpen()) {
        using Result = app::CreateSimFamilyTree::Result;
        if (const auto result = createSim_->familyTree.clicked(screen_, window); result != Result::None) {
            closeCreateSimFamilyTree(result == Result::Accept);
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
    if (askCreateSimItemDelete(window) || createSimStripClicked(window)) {
        return;
    }
    bool handled = false;
    if (const auto result = createSimOptions_.clicked(window, handled); handled) {
        if (result == app::CreateSimOptions::Result::Quit) {
            askToQuitCreateSim();
        } else {
            createSimOptionChanged(result);
        }
        return;
    }
    using Action = app::CreateSimWindow::Action;
    const auto click = createSim_->window.clicked(screen_, window);
    if (click.action == Action::Options) {
        createSimOptions_.toggle();
        createSim_->window.setOptionsShown(screen_, createSimOptions_.shown());
    } else if (click.action == Action::Relationships) {
        // Its button and Options are lit one at a time, so the options menu closes.
        createSimOptions_.hide();
        createSim_->window.setOptionsShown(screen_, false);
        openCreateSimFamilyTree();
    } else if (click.action == Action::CancelHousehold || click.action == Action::CancelSim) {
        askCreateSimCancel(click.action == Action::CancelSim);
    } else if (click.action != Action::None) {
        editCreateSimSim(click);
    }
}

void Game::askCreateSimCancel(bool sim) {
    constexpr std::uint32_t kFamilyTexts = 0x7F549C7F, kCollegeTexts = 0x7F2128D7;
    constexpr std::uint32_t kFamilyTitle = 0x008C0014, kFamilyQuestion = 0x008C0013, kCollegeTitle = 0x00C80008, kCollegeQuestion = 0x00C80009;  // string ids, leakcheck: ok
    constexpr std::uint32_t kSimTitle = 0x00830002, kSimQuestion = 0x0083000E;  // string ids, leakcheck: ok
    constexpr std::uint32_t kPetTitle = 0x00960016, kPetQuestion = 0x00960009;  // string ids, leakcheck: ok
    const bool pet = sim && createSim_->editing && createSim_->editing->now.pet;
    const bool college = createSim_->college;
    askCreateSim(sim ? CreateSim::Asking::CancelSim : CreateSim::Asking::CancelHousehold, college && !sim ? kCollegeTexts : kFamilyTexts,
                 pet ? kPetTitle : sim ? kSimTitle : college ? kCollegeTitle : kFamilyTitle,
                 pet ? kPetQuestion : sim ? kSimQuestion : college ? kCollegeQuestion : kFamilyQuestion);
}

void Game::askCreateSim(CreateSim::Asking asking, std::uint32_t texts, std::uint32_t title, std::uint32_t question) {
    constexpr std::uint32_t kUiText = 0x7FA7DC7C, kYesText = 0x008E0003, kNoText = 0x008E0004;  // string ids, leakcheck: ok
    createSim_->asking = asking;
    createSim_->window.leaveNames(screen_);
    createSimAsk_.open(screen_, uiWidth_, uiHeight_, data_.text(texts, title), data_.text(texts, question),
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
    case CreateSim::Asking::DeleteItem: deleteCreateSimItem(); break;
    case CreateSim::Asking::DeleteCollection: deleteCreateSimCollection(); break;
    case CreateSim::Asking::TakeFromCollection: takeFromCreateSimCollection(); break;
    case CreateSim::Asking::DeletePetLook: deleteCreateSimPetLook(); break;
    case CreateSim::Asking::CancelHousehold: leaveFor(std::nullopt); break;
    }
}

void Game::closeCreateSim() {
    if (!createSim_) {
        return;
    }
    createSimAsk_.close(screen_);
    createSimMessage_.close(screen_);
    if (createSim_->flash >= 0) {
        screen_.remove(std::exchange(createSim_->flash, -1));
    }
    createSim_->turnOns.close(screen_);
    createSim_->familyTree.close(screen_);
    createSim_->collections.close();
    createSim_->packageBreed.close();
    closeCreateSimMakeChild();
    createSimOptions_.remove();
    createSim_->window.close(screen_);
    createSim_.reset();
}

} // namespace app
