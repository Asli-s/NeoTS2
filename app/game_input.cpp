#include "game.hpp"

#include "game_shared.hpp"
#include "cursors.hpp"
#include "key_commands.hpp"
#include "lot_ui.hpp"
#include "lot_view.hpp"
#include "neighborhood_ui.hpp"
#include "orbit.hpp"
#include "pie_menu_ui.hpp"
#include "quit_box.hpp"

#include "content/neighborhood.hpp"
#include "diag/log.hpp"
#include "sim/selection.hpp"
#include "sim/sim_cheats.hpp"
#include "sim/want_refill.hpp"
#include "platform/platform.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <format>
#include <functional>
#include <optional>
#include <string>
#include <utility>

namespace pf = ts2::platform;

namespace app {

namespace {

constexpr std::uint32_t kUiScripts = 0xA99D8A11, kPressMark = 0xFFFF8000;
constexpr std::uint32_t kUiText = 0x7FA7DC7C, kNotDesignable = 0x008D0010, kNoFunds = 0x008D000F;  // string ids, leakcheck: ok
// The mark where a camera turn started. The neighborhood's has no tilt arrows.
constexpr std::uint32_t kTurnMarkGroup = 0x499DB772, kTurnMark = 0xCF092010, kTurnMarkSides = 0xCF092011;

// The key's Windows virtual-key code, which the game's key tables bind.
std::uint16_t virtualKey(const pf::Event& e) {
    if (e.systemKey != 0) {
        return e.systemKey;
    }
    using K = pf::Key;
    switch (e.key) {
    case K::A: return 'A';
    case K::C: return 'C';
    case K::D: return 'D';
    case K::E: return 'E';
    case K::F: return 'F';
    case K::G: return 'G';
    case K::H: return 'H';
    case K::I: return 'I';
    case K::J: return 'J';
    case K::L: return 'L';
    case K::N: return 'N';
    case K::P: return 'P';
    case K::Q: return 'Q';
    case K::R: return 'R';
    case K::S: return 'S';
    case K::T: return 'T';
    case K::U: return 'U';
    case K::W: return 'W';
    case K::X: return 'X';
    case K::Y: return 'Y';
    case K::Z: return 'Z';
    case K::Num1: return '1';
    case K::Num2: return '2';
    case K::Num3: return '3';
    case K::Num4: return '4';
    case K::Num5: return '5';
    case K::Num6: return '6';
    case K::Num7: return '7';
    case K::Num8: return '8';
    case K::Num9: return '9';
    case K::Pad0: return 0x60;
    case K::Pad1: return 0x61;
    case K::Pad2: return 0x62;
    case K::Pad3: return 0x63;
    case K::PadPlus: return 0x6B;
    case K::PadMinus: return 0x6D;
    case K::Comma: return 0xBC;
    case K::Period: return 0xBE;
    case K::OpenBracket: return 0xDB;
    case K::Backslash: return 0xDC;
    case K::CloseBracket: return 0xDD;
    case K::Minus: return 0xBD;
    case K::Equals: return 0xBB;
    case K::Grave: return 0xC0;
    case K::Tab: return 0x09;
    case K::Escape: return 0x1B;
    case K::Pause: return 0x13;
    case K::Backspace: return 0x08;
    case K::Delete: return 0x2E;
    case K::Return: return 0x0D;
    case K::PageUp: return 0x21;
    case K::PageDown: return 0x22;
    case K::Home: return 0x24;
    case K::End: return 0x23;
    case K::F1: return 0x70;
    case K::F2: return 0x71;
    case K::F3: return 0x72;
    case K::F5: return 0x74;
    case K::F6: return 0x75;
    case K::F7: return 0x76;
    case K::F8: return 0x77;
    case K::F9: return 0x78;
    case K::F10: return 0x79;
    case K::Up: return 0x26;
    case K::Down: return 0x28;
    case K::Left: return 0x25;
    case K::Right: return 0x27;
    case K::Space: return 0x20;
    case K::Shift: return 0x10;
    case K::Unknown: return 0;
    }
    return 0;
}

} // namespace

std::optional<ts2::ui::Accelerators::Binding> Game::keyBinding(const pf::Event& e) const {
    if (padCommand_) {
        return padCommand_;
    }
    const std::uint16_t key = virtualKey(e);
    const bool released = e.type == pf::Event::Type::KeyUp;
    // Which table the game asks first is not known yet. It matters for C and V.
    std::array<const ts2::ui::Accelerators*, 3> tables{};
    if (inLot_) {
        tables = {turnsHeld() ? &objectKeys_ : nullptr, &lotKeys_, &mostModesKeys_};
    } else if (inNeighborhood_) {
        tables = {turnsHeld() ? &objectKeys_ : nullptr, &hoodKeys_, &mostModesKeys_};
    }
    for (const ts2::ui::Accelerators* table : tables) {
        if (table == nullptr) {
            continue;
        }
        if (const auto binding = table->find(key, e.shift, e.ctrl, e.alt, released)) {
            return binding;
        }
    }
    return std::nullopt;
}

// Reward tabs drop a reward not put down yet and refuse a lifted object. The inventory tab sells
// what is held.
void Game::deleteInInventoryHand() {
    constexpr int kNoDeleteHere = 0x93;
    if (lotUi_.rewardsInventoryTab()) {
        sellHeld();
        if (!buyHand_.carrying()) {
            lotUi_.inventoryItemSold();
        }
    } else if (buyHand_.takingOut()) {
        buyHand_.cancel(*lotLife_);
        cursors_.show(app::Cursors::kArrow);
    } else {
        refusedHand({app::BuyHand::Paid::What::Refused, 0, kNoDeleteHere, buyHand_.carried()});
    }
}

app::LotUi::Action Game::lotKey(const ts2::ui::Accelerators::Binding& binding) {
    using Action = app::LotUi::Action;
    switch (binding.command) {
    case app::command::kPause: return Action::Pause;
    case app::command::kSpeed:
        return binding.param == 0 ? Action::Normal : binding.param == 1 ? Action::High : binding.param == 2 ? Action::Ultra : Action::None;
    case app::command::kSetMode:
        if (lotUi_.panelsHidden()) {
            return Action::None;
        }
        switch (binding.param) {
        case 0: return lotUi_.modeKey(app::LotUi::Mode::Live);
        case 1: return lotUi_.modeKey(app::LotUi::Mode::Buy);
        case 2: return lotUi_.modeKey(app::LotUi::Mode::Build);
        case 4: return lotUi_.modeKey(app::LotUi::Mode::Options);
        default: return Action::None;
        }
    case app::command::kQuit: return Action::Quit;
    default: return Action::None;
    }
}

void Game::pressScriptButtons() {
    if (const auto press = lotLife_->simulation().world().takeButtonPress()) {
        if (const int window = lotUi_.scriptWindow(press->top, press->button); window >= 0) {
            lotAction(lotUi_.clicked(window));
        }
    }
}

void Game::lotAction(app::LotUi::Action action) {
    using Action = app::LotUi::Action;
    if (action == Action::Neighborhood) {
        askToLeaveLot();
        return;
    }
    if (action == Action::ReturnToNeighborhood) {
        returnToMainNeighborhood();
        return;
    }
    if (action == Action::MainMenu) {
        showChooser();
        return;
    }
    if (action == Action::CollegeChooser || action == Action::DowntownChooser || action == Action::ShoppingChooser || action == Action::VacationChooser) {
        openCollegeChooser(action == Action::DowntownChooser   ? 3
                           : action == Action::ShoppingChooser ? 4
                           : action == Action::VacationChooser ? 5
                                                                : 2);
        return;
    }
    if (action == Action::Quit) {
        askToQuitLot();
        return;
    }
    if (action == Action::Save) {
        if (!savingPopup_.isOpen()) {
            saveLotShown([](const std::string& problem) {
                if (!problem.empty()) {
                    ts2::diag::error("the lot could not be saved: " + problem);
                }
            }, false);
        }
        return;
    }
    if (action == Action::FloorUp || action == Action::FloorDown) {
        lotView_.stepLevel(action == Action::FloorUp ? 1 : -1, orbit_);
        return;
    }
    if (action == Action::WallMode) {
        lotView_.setWallMode(lotUi_.pickedWallMode());
        return;
    }
    if (action == Action::Snapshot) {
        takeAlbumSnapshot();
        return;
    }
    if (action == Action::StoryEditor) {
        openStoryEditor();
        return;
    }
    if (action == Action::ToggleCeiling) {
        lotView_.view.ceilings = !lotView_.view.ceilings;
        ts2::diag::step(lotView_.view.ceilings ? "view: ceilings on" : "view: ceilings off");
        return;
    }
    if (!lotLife_) {
        return;
    }
    const auto setSpeed = [this](ts2::sim::Speed speed) {
        lotLife_->setSpeed(speed);
        playerPaused_ = false;
        if (!lotUi_.liveMode()) {
            pausedBeforeOptions_ = false;
            lotLife_->setPaused(true);
        }
    };
    switch (action) {
    // Buy, Build and the options menu keep the game paused. The pause and speed keys only end the
    // player's own pause there, so the game goes on once live mode is back.
    case Action::Pause:
        if (lotUi_.liveMode()) {
            lotLife_->setPaused(!lotLife_->paused());
            playerPaused_ = lotLife_->paused();
        } else {
            pausedBeforeOptions_ = playerPaused_ = false;
        }
        break;
    // The pause sign resumes without a sound.
    case Action::Resume:
        lotLife_->setPaused(false);
        playerPaused_ = false;
        break;
    case Action::Normal: setSpeed(ts2::sim::Speed::Normal); break;
    case Action::High: setSpeed(ts2::sim::Speed::High); break;
    case Action::Ultra: setSpeed(ts2::sim::Speed::Ultra); break;
    case Action::LeftLiveMode:
        pausedBeforeOptions_ = lotLife_->paused();
        lotLife_->setPaused(true);
        break;
    case Action::BackToLiveMode:
        if (lotContent_) {
            // What is held or only planned must not count in the lot's value.
            // Plans go first, as settling the hand sells for good what a planned demolish put aside.
            stopPlans();
            settleHand();
            lotLife_->simulation().enterLiveMode(*lotContent_);
        }
        lotLife_->setPaused(pausedBeforeOptions_);
        break;
    case Action::GraphicsOptionChanged:
        hoodUi_.graphicsOptions().takeSettings(lotUi_.graphicsOptions());
        applyGraphicsOptions();
        applyDisplayOptions();
        break;
    case Action::AudioOptionChanged:
        hoodUi_.audioOptions().takeSettings(lotUi_.audioOptions());
        applyAudioOptions();
        break;
    case Action::GameOptionChanged:
        sims1Turn_ = lotUi_.gameOptions().flag("rotateCameraSims1Mode", sims1Turn_);
        hoodUi_.gameOptions().takeSettings(lotUi_.gameOptions());
        applyCustomContent();
        applyLotViewOptions();
        applyNeighborHouses();
        renderer_.show(lotShown());
        if (const auto freeWill = lotUi_.takeFreeWill(); freeWill && lotLife_) {
            lotLife_->simulation().globals()[ts2::sim::global::kFreeWill] = *freeWill ? 1 : 0;
        }
        break;
    case Action::CameraOptionChanged:
        hoodUi_.cameraOptions().takeSettings(lotUi_.cameraOptions());
        if (lotLife_) {
            lotLife_->simulation().globals()[ts2::sim::global::kEventCameras] = lotUi_.cameraOptions().flag(app::CameraOptionsPanel::kEventCameras, true) ? 1 : 0;
        }
        break;
    case Action::RewardsOpened:
        pausedBeforeRewards_ = lotLife_->paused();
        lotLife_->setPaused(true);
        break;
    case Action::RewardsClosed: lotLife_->setPaused(pausedBeforeRewards_); break;
    case Action::SelectSim:
        if (lotUi_.clickedSim() == lotLife_->selected()) {
            orbit_.subject = nullptr;
            centreOnSim(lotUi_.clickedSim());
        } else {
            lotLife_->select(lotUi_.clickedSim());
        }
        break;
    case Action::TrackSim: trackSim(lotUi_.clickedSim()); break;
    case Action::CloseNotification: lotUi_.closeClickedNotification(*lotLife_); break;
    case Action::SellHeld: sellHeld(); break;
    case Action::HandTool:
        if (lotLife_ && buyHand_.buying()) {
            buyHand_.cancel(*lotLife_);
        }
        buyTool_ = app::LotUi::Tool::Hand;
        cursors_.show(app::Cursors::kArrow);
        break;
    case Action::DesignTool: pickBuyTool(app::LotUi::Tool::Design); break;
    case Action::EyedropperTool: pickBuyTool(app::LotUi::Tool::Eyedropper); break;
    case Action::SledgehammerTool: pickBuyTool(app::LotUi::Tool::Sledgehammer); break;
    case Action::DayNight: toggleDayNight(); break;
    case Action::TopDownView: toggleLotCamera(LotCamera::TopDown); break;
    case Action::CeilingView: toggleLotCamera(LotCamera::Ceiling); break;
    case Action::Undo: undoHand(false); break;
    case Action::Redo: undoHand(true); break;
    case Action::CentreOnNeighbor:
        if (const auto sim = lotLife_->simulation().world().neighborData(lotUi_.clickedNeighbor(), 0); sim && *sim > 0) {
            orbit_.subject = nullptr;
            centreOnSim(*sim);
        }
        break;
    case Action::FulfilWant:
        lotLife_->fulfilWant(lotLife_->neighborId(lotLife_->selected()), lotUi_.clickedWant().index, lotUi_.clickedWant().fear);
        break;
    case Action::FulfilDateWant: lotLife_->fulfilWant(lotUi_.datePartner(), lotUi_.clickedWant().index, lotUi_.clickedWant().fear); break;
    case Action::NewDateWants: ts2::sim::queueWantRefill(lotLife_->simulation().world(), lotUi_.datePartner(), 0); break;
    case Action::CentreOnObject:
        if (const auto [object, type] = lotUi_.clickedObject(); !centreOnObject(object)) {
            centreOnObject(lotLife_->simulation().world().firstWithGuid(type, false));
        }
        break;
    default: break;
    }
}

// The floor, ground or pool water under a click, which passes through everything else in front.
std::optional<ts2::scene::Picker::Hit> Game::pickGround(float x, float y) {
    const auto ray = screenRay(orbit_.camera(), width_, height_, x, y);
    return lotPicker_.pickAmong(lot_, lotVisible_, orbit_.camera().eye, ray, [](const ts2::scene::Instance& i) {
        return i.object == 0 && i.underside == ts2::scene::Underside::None && (i.part == ts2::scene::Part::Floor || i.name == "terrain");
    });
}

app::LotLife::GroundMenu Game::groundMenu(float x, float y) {
    const auto ray = screenRay(orbit_.camera(), width_, height_, x, y);
    const auto& eye = orbit_.camera().eye;
    const auto hit = pickGround(x, y);
    if (!hit || !lotLife_) {
        return {};
    }
    const auto& instance = lot_.instances[hit->instance];
    const bool water = instance.name == "pool water";
    const bool terrain = instance.name == "terrain";
    constexpr int kPoolStorey = 0;
    const int storey = water ? kPoolStorey : terrain ? 1 : instance.level - lot_.groundLevel + 1;
    const std::array<float, 3> at{eye[0] + ray[0] * hit->distance, eye[1] + ray[1] * hit->distance, eye[2] + ray[2] * hit->distance};
    return lotLife_->groundPieMenu(at, storey);
}

bool Game::openGroundMenu(float x, float y) {
    auto ground = groundMenu(x, y);
    if (ground.choices.empty()) {
        return false;
    }
    pieObject_ = ground.object;
    const auto [ux, uy] = toUi(x, y);
    pieMenu_.open(std::move(ground.choices), ux, uy, uiWidth_, uiHeight_);
    return true;
}

// Says that the selected Sim can do nothing with the object, or opens the floor's menu for a rug. An object
// with actions gets here only when the Sim takes no orders, and then nothing is said.
void Game::clickWithoutActions(std::uint32_t object, float x, float y) {
    constexpr std::uint32_t kNoActions = 0x009F0001, kActiveSim = 0x009F0002;  // string ids, leakcheck: ok
    if (lotLife_->hoverable(object, mouseShift_)) {
        return;
    }
    if (lotLife_->showsFloorMenu(object)) {
        if (openGroundMenu(x, y)) {
            showPieCursor();
        }
        return;
    }
    const bool self = object == static_cast<std::uint32_t>(lotLife_->selected());
    showWorldTip(screen_.data().text(kUiText, self ? kActiveSim : kNoActions), hoveredPoint_);
}

// The right button drags the camera. Within 8 pixels of the press it doesn't move yet.
void Game::cameraDrag(const pf::Event& e, float x, float y) {
    // The middle button turns the camera, the pointer hidden and held where it was pressed.
    const auto [ux, uy] = toUi(x, y);
    if (e.type == pf::Event::Type::MouseDown && e.button == pf::MouseButton::Middle && !pieMenu_.isOpen() && !turnFrom_ && !screen_.over(ux, uy)) {
        // Some systems put the pointer back only to a whole pixel.
        turnFrom_ = {std::floor(e.x), std::floor(e.y)};
        orbit_.turnSeen = {e.x, e.y};
        ts2::ui::Window mark;
        // The mark's magenta shows in the game too.
        const std::uint32_t markImage = inLot_ ? kTurnMark : kTurnMarkSides;
        mark.attributes = {{"iid", "IGZWinBMP"}, {"paint", "yes"}, {"area", "(0,0,1,1)"}, {"winflag_visible", "yes"}, {"winflag_pbufftrans", "yes"},
                           {"image", std::format("{{{:08x},{:08x}}}", kTurnMarkGroup, markImage)}};
        turnMark_ = screen_.addWindows({mark}, 0, 0);
        screen_.setPassive(turnMark_);
        if (const auto image = data_.image(kTurnMarkGroup, markImage)) {
            screen_.resize(turnMark_, static_cast<int>(image->width), static_cast<int>(image->height));
        }
        screen_.move(turnMark_, ux - screen_.width(turnMark_) / 2, uy - screen_.height(turnMark_) / 2);
        pf::hideCursor();
        return;
    }
    if (e.type == pf::Event::Type::MouseUp && e.button == pf::MouseButton::Middle && turnFrom_) {
        pf::showCursor();
        turnFrom_.reset();
        screen_.remove(turnMark_);
        turnMark_ = -1;
        return;
    }
    // Putting the pointer back causes a move that turns nothing.
    if (e.type == pf::Event::Type::MouseMotion && turnFrom_) {
        const auto [dx, dy] = orbit_.turnMoved(e.x, e.y, *turnFrom_);
        if (dx != 0 || dy != 0) {
            const float turn = sims1Turn_ ? -dx : dx;
            if (lotUi_.gameOptions().smoothCamera()) {
                orbit_.turnWithMouse(turn, dy);
            } else {
                orbit_.turnMove[0] += turn;
                orbit_.turnMove[1] += dy;
            }
            if (pf::Window* window = pf::mouseFocus()) {
                window->warpMouse((*turnFrom_)[0], (*turnFrom_)[1]);
            }
        }
        return;
    }
    if (e.type == pf::Event::Type::MouseDown && e.button == pf::MouseButton::Right && !pieMenu_.isOpen() && !screen_.over(ux, uy)) {
        dragFrom_ = {x, y};
        dragMoved_ = false;
        screen_.remove(pressMark_);
        pressMark_ = screen_.load(kUiScripts, kPressMark, 0, 0);
        screen_.setPassive(pressMark_);
        screen_.move(pressMark_, ux - screen_.width(pressMark_) / 2, uy - screen_.height(pressMark_) / 2);
    } else if (e.type == pf::Event::Type::MouseUp && e.button == pf::MouseButton::Right && dragFrom_) {
        dragFrom_.reset();
        orbit_.dragSpeed = {0, 0};
        screen_.remove(pressMark_);
        pressMark_ = -1;
        hoverAt_ = {x, y};  // the live cursor again, for what is under the mouse now
        if (inLot_ && !dragMoved_) {
            centreOnClicked(x, y);
        }
    } else if (e.type == pf::Event::Type::MouseMotion && dragFrom_) {
        const float dx = x - (*dragFrom_)[0], dy = y - (*dragFrom_)[1];
        // Even a move within the 8 pixels ends tracking.
        const bool dragging = std::max(std::abs(dx), std::abs(dy)) > 8;
        dragMoved_ = dragMoved_ || dragging;
        orbit_.scrollBy(dragging ? dx * 0.25f : 0.0f, dragging ? dy * 0.25f : 0.0f, width_, height_);
        if (dragging) {
            cursors_.showDragArrow(-std::atan2(dy, dx));
        } else {
            cursors_.show(inLot_ ? liveCursor_ : hoodCursor_);
        }
    }
}

// A right press on a Sim in Live mode selects it when the player can, and never drags the camera.
bool Game::selectPressedSim(const pf::Event& e, float x, float y) {
    const auto [ux, uy] = toUi(x, y);
    if (e.type != pf::Event::Type::MouseDown || e.button != pf::MouseButton::Right || e.shift || e.ctrl || e.alt || !lotLife_ || !lotUi_.liveMode() ||
        pieMenu_.isOpen() || screen_.over(ux, uy)) {
        return false;
    }
    const auto hit = lotPicker_.pick(lot_, lotVisible_, orbit_.camera().eye, screenRay(orbit_.camera(), width_, height_, x, y), &lotPose_);
    if (!hit || !lotLife_->isSim(hit->object)) {
        return false;
    }
    const auto id = static_cast<std::int16_t>(hit->object);
    if (const auto* sim = lotLife_->simulation().world().find(id); sim != nullptr && ts2::sim::isSelectable(*sim) && !ts2::sim::passedOver(*sim)) {
        lotLife_->select(id);
    }
    return true;
}

// Brings the camera to the object under a right click, or to the point hit on anything else.
void Game::centreOnClicked(float x, float y) {
    const auto ray = screenRay(orbit_.camera(), width_, height_, x, y);
    const auto& eye = orbit_.camera().eye;
    const auto hit = lotPicker_.pick(lot_, lotVisible_, eye, ray, &lotPose_);
    if (!hit) {
        return;
    }
    std::optional<std::array<float, 3>> at;
    if (lotLife_ && hit->object != 0) {
        at = lotLife_->isSim(hit->object) ? simRoot(static_cast<std::int16_t>(hit->object)) : lotLife_->handScenePoint(hit->object, lot_);
    }
    orbit_.centreOn(at ? *at : std::array<float, 3>{eye[0] + ray[0] * hit->distance, eye[1] + ray[1] * hit->distance, eye[2] + ray[2] * hit->distance});
}

void Game::endCameraDrag() {
    dragFrom_.reset();
    orbit_.dragSpeed = {0, 0};
    screen_.remove(pressMark_);
    pressMark_ = -1;
    if (turnFrom_) {
        turnFrom_.reset();
        screen_.remove(turnMark_);
        turnMark_ = -1;
        pf::showCursor();
    }
}

void Game::showPieCursor() {
    hoverAt_.reset();
    cursors_.show(app::Cursors::kArrow);
}

// Keeps a point between the lot's edges moved in by `inset`, which may be negative. The far edge
// wins when they cross.
std::function<void(app::Vec3&)> Game::keepNearLot(float inset) const {
    if (lot_.lotSize[0] <= 0 || lot_.lotSize[1] <= 0) {
        return {};
    }
    return [place = lotPlace_, size = lot_.lotSize, inset](app::Vec3& goal) {
        float at[3] = {goal[0], goal[1], goal[2]};
        place.rigidInverse().apply(at, true);
        for (std::size_t k = 0; k < 2; ++k) {
            at[k] = std::min(std::max(at[k], inset), size[k] - inset);
        }
        place.apply(at, true);
        goal = {at[0], at[1], goal[2]};
    };
}

// On a lot the lot camera takes over from the free camera's view. The neighborhood camera comes
// back where it was.
void Game::toggleFreeCamera() {
    if (freeCam_ && hoodOrbitBefore_) {
        freeCam_.reset();
        freeMouse_.reset();
        orbit_ = std::move(*hoodOrbitBefore_);
        hoodOrbitBefore_.reset();
        hoodUi_.hideForFreeCamera(false);
        pf::showCursor();
        return;
    }
    if (!freeCam_ && inNeighborhood_) {
        if (!hoodFreeRig_ || !orbit_.rig) {
            return;
        }
        endCameraDrag();
        orbit_.letGoOfKeys();
        hoodOrbitBefore_ = orbit_;
        freeCam_.emplace(*hoodFreeRig_);
        freeCam_->enter(orbit_);
        hoodUi_.showTag(0, 0, 0);
        hoodUi_.hideForFreeCamera(true);
        pf::hideCursor();
        return;
    }
    if (freeCam_) {
        auto toLot = [this](const app::Vec3& p) {
            float at[3] = {p[0], p[1], p[2]};
            lotPlace_.rigidInverse().apply(at, true);
            return app::Vec3{at[0], at[1], at[2]};
        };
        auto fromLot = [this](const app::Vec3& p) {
            float at[3] = {p[0], p[1], p[2]};
            lotPlace_.apply(at, true);
            return app::Vec3{at[0], at[1], at[2]};
        };
        freeCam_->leave(orbit_, toLot, fromLot);
        lotFreeAngles_[0] = freeCam_->angle();
        lotFreeAnglesNew_[0] = true;
        freeCam_.reset();
        freeMouse_.reset();
        lotUi_.hideForFreeCamera(false);
        pf::showCursor();
        return;
    }
    if (!freeRig_ || !orbit_.rig) {
        return;
    }
    pieMenu_.close();
    endCameraDrag();
    // The free camera takes the mouse, so the tools would never see the button let go.
    if (groundPaint_.held) {
        groundPaintButton(false);
    }
    if (sculptHeld_) {
        sculptButton(false);
    }
    freeCam_.emplace(*freeRig_);
    freeCam_->enter(orbit_);
    hovered_ = 0;
    hoveredSim_ = false;
    spotTipObject_ = 0;
    spotTipShown_.reset();
    screen_.setSpotTip({});
    hideWorldTip();
    // The game leaves only the pause frame.
    lotUi_.hideForFreeCamera(true);
    pf::hideCursor();
}

// The terrain or the water above it, kept between -200 and 10000.
std::function<float(float, float, std::array<float, 4>&, unsigned&)> Game::hoodFreeGround() const {
    return [this](float x, float y, std::array<float, 4>&, unsigned&) {
        const float terrain = hoodEffectTerrain_.height ? hoodEffectTerrain_.height(x, y) : hoodEffectTerrain_.waterLevel;
        return std::clamp(std::max(terrain, hoodEffectTerrain_.waterLevel), -200.0f, 10000.0f);
    };
}

std::function<void(app::Vec3&)> Game::hoodFreeBounds() const {
    const float width = static_cast<float>(hood_.stats.width) * 10, depth = static_cast<float>(hood_.stats.height) * 10;
    return [width, depth](app::Vec3& goal) {
        goal[0] = std::clamp(goal[0], 0.0f, width);
        goal[1] = std::clamp(goal[1], 0.0f, depth);
    };
}

void Game::freeCameraMouse(const pf::Event& e, float x, float y) {
    if (e.type != pf::Event::Type::MouseMotion && e.button == pf::MouseButton::Left) {
        down_ = e.type == pf::Event::Type::MouseDown;
    }
    if (!dialogOpen()) {
        if (e.type == pf::Event::Type::MouseMotion) {
            freeMouse_ = std::array<float, 2>{e.x, e.y};
        }
        return;
    }
    const auto [ux, uy] = toUi(x, y);
    if (inLot_) {
        lotDialogMouse(e, ux, uy);
    } else if (const auto clicked = clickAt(ux, uy)) {
        windowClicked(*clicked);
    }
}

bool Game::dialogHoldsFreeCamera() {
    const bool open = dialogOpen();
    if (open == freeCam_->held) {
        return open;
    }
    freeCam_->held = open;
    freeMouse_.reset();
    if (open) {
        pf::showCursor();
        return true;
    }
    freeCam_->finishMove();
    pf::hideCursor();
    if (pf::Window* window = pf::mouseFocus()) {
        int w = 0, h = 0;
        window->size(w, h);
        window->warpMouse(static_cast<float>(w / 2), static_cast<float>(h / 2));
    }
    return false;
}

void Game::freeCameraLook() {
    pf::Window* window = pf::mouseFocus();
    if (!freeMouse_ || !window) {
        freeMouse_.reset();
        return;
    }
    int w = 0, h = 0;
    window->size(w, h);
    const float cx = static_cast<float>(w / 2), cy = static_cast<float>(h / 2);
    const float dx = (*freeMouse_)[0] - cx, dy = (*freeMouse_)[1] - cy;
    freeMouse_.reset();
    if (dx != 0 || dy != 0) {
        freeCam_->look(dx, dy);
        window->warpMouse(cx, cy);
    }
}

std::optional<int> Game::clickAt(int x, int y) {
    return screen_.mouse(x, y, down_, static_cast<double>(ts2::platform::ticksNs()) / 1e9);
}

template <typename Dialog>
std::optional<bool> Game::simViewMouse(Dialog& dialog, const pf::Event& e, int ix, int iy) {
    const bool left = e.type != pf::Event::Type::MouseMotion && e.button == pf::MouseButton::Left;
    if (dialog.turning()) {
        if (e.type == pf::Event::Type::MouseMotion) {
            dialog.turnTo(ix);
        } else if (left && e.type == pf::Event::Type::MouseUp) {
            const auto [cx, cy] = dialog.endTurn(screen_);
            pf::showCursor();
            if (pf::Window* window = pf::mouseFocus()) {
                window->warpMouse(static_cast<float>(cx) * uiScale_, static_cast<float>(cy) * uiScale_);
            }
        }
        return std::nullopt;
    }
    const bool overView = dialog.overSimView(screen_, ix, iy);
    if (overView && left && e.type == pf::Event::Type::MouseDown) {
        dialog.startTurn(ix);
        pf::hideCursor();
        return std::nullopt;
    }
    cursors_.show(overView ? app::Cursors::kSimsRotate : app::Cursors::kArrow);
    const auto clicked = clickAt(ix, iy);
    return clicked ? dialog.clicked(screen_, *clicked) : std::nullopt;
}

bool Game::lotDialogMouse(const pf::Event& e, int ix, int iy) {
    if (neighborLotAsk_.isOpen() && !quitBox_.isOpen()) {
        cursors_.show(app::Cursors::kArrow);
        if (const auto clicked = clickAt(ix, iy)) {
            if (const auto button = neighborLotAsk_.clicked(screen_, *clicked)) {
                answerNeighborLot(*button);
            }
        }
        return true;
    }
    if (babyNames_.isOpen() && !quitBox_.isOpen()) {
        cursors_.show(app::Cursors::kArrow);
        if (e.type == pf::Event::Type::MouseDown && e.button == pf::MouseButton::Left) {
            babyNames_.mouseDown(screen_, ix, iy);
        } else if (e.type == pf::Event::Type::MouseUp && e.button == pf::MouseButton::Left) {
            babyNames_.mouseUp();
        } else if (e.type == pf::Event::Type::MouseMotion) {
            babyNames_.mouseMoved(screen_, ix, iy);
        }
        if (const auto clicked = clickAt(ix, iy)) {
            if (const auto ok = babyNames_.clicked(screen_, *clicked)) {
                answerBabyNames(*ok);
            }
        }
        return true;
    }
    if (quitBox_.isOpen() || errorBox_.isOpen() || flattenAsk_.isOpen() || deleteHoodAsk_.isOpen() || colleges_.isOpen() || seasonChooser_.isOpen() || giftCodes_.isOpen() || storyEditor_.isOpen()) {
        cursors_.show(app::Cursors::kArrow);
        if (const auto clicked = clickAt(ix, iy)) {
            windowClicked(*clicked);
        }
        return true;
    }
    if (familyTree_.isOpen()) {
        cursors_.show(app::Cursors::kArrow);
        if (familyTree_.mouse(screen_, ix, iy, down_)) {
            return true;
        }
        if (const auto clicked = clickAt(ix, iy)) {
            familyTreeClicked(*clicked);
        }
        return true;
    }
    if (lifetimeBenefits_.isOpen()) {
        cursors_.show(app::Cursors::kArrow);
        if (secondaryAspiration_.isOpen()) {
            secondaryAspiration_.mouseAt(screen_, ix, iy);
        } else {
            lifetimeBenefits_.mouseAt(screen_, ix, iy);
        }
        if (const auto clicked = clickAt(ix, iy)) {
            lifetimeBenefitsClicked(*clicked);
        }
        return true;
    }
    if (phoneBook_.isOpen()) {
        cursors_.show(app::Cursors::kArrow);
        std::optional<std::int16_t> picked;
        if (const auto clicked = clickAt(ix, iy); clicked && phoneBook_.clicked(screen_, *clicked, picked)) {
            answerPhoneBook(picked);
        }
        return true;
    }
    if (messageBox_.isOpen()) {
        cursors_.show(app::Cursors::kArrow);
        if (const auto clicked = clickAt(ix, iy)) {
            if (const auto button = messageBox_.clicked(screen_, *clicked)) {
                answerMessage(static_cast<std::uint8_t>(*button - 2));
            }
        }
        return true;
    }
    if (customDeleteMouse(ix, iy)) {
        return true;
    }
    if (lotUi_.collectionWindowOpen()) {
        cursors_.show(app::Cursors::kArrow);
        lotUi_.collectionWindowEvent(e, ix, iy);
        if (const auto clicked = clickAt(ix, iy); clicked && lotLife_) {
            lotUi_.collectionWindowClicked(*clicked, *lotLife_);
        }
        return true;
    }
    if (lotUi_.designDialog().isOpen() && !recolour_.window.isOpen()) {
        using Hold = DesignDialog::Hold;
        const Hold hold = lotUi_.designDialog().drag(screen_, e, ix, iy);
        cursors_.show(hold == Hold::Held ? Cursors::kHandHolding : hold == Hold::Over ? Cursors::kHandOpen : Cursors::kArrow);
        bool accepted = false;
        if (const auto clicked = clickAt(ix, iy); clicked && lotUi_.designDialog().clicked(screen_, *clicked, accepted)) {
            answerDesign(accepted);
        } else if (lotUi_.designDialog().takeBrush()) {
            if (lotLife_ && !openRecolour(designObject_, false)) {
                lotUi_.designDialog().refuseBrush(screen_, screen_.data().text(kUiText, kNotDesignable));
                previewDesign();
            }
        } else if (const auto edited = lotUi_.designDialog().takeEdit(); edited && lotLife_) {
            (void)lotUi_.designDialog().takePicked();
            const auto file = lotUi_.pickWholeRecolour(*lotLife_, *edited);
            lotUi_.checkDesignColours(*lotLife_);
            previewDesign();
            if (openRecolour(designObject_, false)) {
                recolour_.window.edit(screen_, file);
            }
        } else if (const auto strip = lotUi_.designDialog().takeDelete()) {
            if (lotLife_ && lotUi_.takeOffUnsaved(*lotLife_, *strip)) {
                lotUi_.checkDesignColours(*lotLife_);
                previewDesign();
            } else {
                lotUi_.askDeleteColour(*strip);
            }
        } else if (lotUi_.designDialog().takePicked()) {
            if (lotLife_) {
                lotUi_.checkDesignColours(*lotLife_);
            }
            previewDesign();
        }
        return true;
    }
    if (destination_.isOpen()) {
        cursors_.show(app::Cursors::kArrow);
        if (const auto clicked = clickAt(ix, iy); clicked && destinationNotice_.isOpen()) {
            if (destinationNotice_.clicked(screen_, *clicked)) {
                destinationNotice_.close(screen_);
            }
        } else if (clicked) {
            destinationClicked(*clicked);
        }
        return true;
    }
    if (tripPlanner_.isOpen()) {
        cursors_.show(app::Cursors::kArrow);
        std::optional<app::TripPlannerDialog::Plan> plan;
        if (const auto clicked = clickAt(ix, iy); clicked && tripPlanner_.clicked(screen_, *clicked, plan)) {
            answerTripPlan(std::move(plan));
        }
        return true;
    }
    if (price_.isOpen()) {
        return priceEvent(e, ix, iy);
    }
    if (purchase_.isOpen()) {
        return purchaseEvent(e, ix, iy);
    }
    if (gift_.isOpen()) {
        return giftEvent(e, ix, iy);
    }
    if (hire_.isOpen() || jobOffer_.isOpen()) {
        return hiringEvent(e, ix, iy);
    }
    if (stock_.isOpen()) {
        return stockEvent(e, ix, iy);
    }
    if (naming_.isOpen()) {
        return namingEvent(e, ix, iy);
    }
    if (groupDialog_.isOpen()) {
        return groupsEvent(e, ix, iy);
    }
    if (roommates_.isOpen()) {
        return roommatesEvent(e, ix, iy);
    }
    if (customClothing_.isOpen()) {
        return customClothingEvent(ix, iy);
    }
    if (petLook_.window.isOpen()) {
        if (petLook_.window.mouseEvent(screen_, e, ix, iy)) {
            cursors_.show(app::Cursors::kArrow);
        } else if (const auto ok = simViewMouse(petLook_.window, e, ix, iy)) {
            answerPetLook(*ok);
        }
        return true;
    }
    if (breedDialog_.isOpen()) {
        return breedEvent(e, ix, iy);
    }
    if (cagePetDialog_.isOpen()) {
        return cagePetEvent(e, ix, iy);
    }
    if (adoption_.isOpen()) {
        return adoptionEvent(e, ix, iy);
    }
    if (photoOrganizer_.isOpen()) {
        return photoOrderEvent(e, ix, iy);
    }
    if (photoAlbum_.isOpen()) {
        return photoAlbumEvent(ix, iy);
    }
    if (customPicture_.isOpen()) {
        return customPictureEvent(e, ix, iy);
    }
    if (novel_.isOpen()) {
        return novelEvent(ix, iy);
    }
    if (bugBox_.isOpen()) {
        return bugBoxEvent(ix, iy);
    }
    if (song_.isOpen()) {
        return songEvent(e, ix, iy);
    }
    if (spellbook_.isOpen()) {
        return spellbookEvent(ix, iy);
    }
    if (lotUi_.businessWindowOpen()) {
        return businessInfoEvent(ix, iy);
    }
    if (rack_.isOpen()) {
        return rackEvent(e, ix, iy);
    }
    if (leftovers_.isOpen()) {
        cursors_.show(app::Cursors::kArrow);
        if (const auto clicked = clickAt(ix, iy)) {
            leftoversClicked(*clicked);
        }
        return true;
    }
    if (major_.isOpen()) {
        cursors_.show(app::Cursors::kArrow);
        if (const auto clicked = clickAt(ix, iy)) {
            majorClicked(*clicked);
        }
        return true;
    }
    if (aspiration_.isOpen()) {
        cursors_.show(app::Cursors::kArrow);
        if (aspiration_.chooser().isOpen() && aspiration_.chooser().mouseEvent(screen_, e, ix, iy)) {
            return true;
        }
        if (const auto clicked = clickAt(ix, iy)) {
            aspirationClicked(*clicked);
        }
        return true;
    }
    if (vacationMementos_.isOpen()) {
        cursors_.show(app::Cursors::kArrow);
        if (const auto clicked = clickAt(ix, iy)) {
            vacationMementos_.clicked(screen_, *clicked);
        }
        return true;
    }
    if (vacationBenefits_.isOpen()) {
        cursors_.show(app::Cursors::kArrow);
        if (e.type == pf::Event::Type::MouseMotion && !vacationBenefitsAsk_.isOpen()) {
            vacationBenefits_.mouseAt(screen_, ix, iy);
        }
        if (const auto clicked = clickAt(ix, iy)) {
            vacationBenefitsClicked(*clicked);
        }
        return true;
    }
    if (simPicker_.isOpen()) {
        cursors_.show(app::Cursors::kArrow);
        std::optional<std::vector<std::int16_t>> picked;
        if (const auto clicked = clickAt(ix, iy); clicked && simPicker_.clicked(screen_, *clicked, picked)) {
            answerSimPicker(std::move(picked));
        }
        return true;
    }
    if (typePicker_.isOpen()) {
        cursors_.show(app::Cursors::kArrow);
        std::optional<std::uint32_t> picked;
        if (const auto clicked = clickAt(ix, iy); clicked && typePicker_.clicked(screen_, *clicked, picked)) {
            answerTypePicker(picked);
        }
        return true;
    }
    if (changeAppearance_.isOpen()) {
        if (const auto ok = simViewMouse(changeAppearance_, e, ix, iy)) {
            answerChangeAppearance(*ok);
        }
        return true;
    }
    if (auto& window = surgery_.window; window.isOpen()) {
        if (window.mouseEvent(screen_, e, ix, iy)) {
            return true;
        }
        if (const auto ok = simViewMouse(window, e, ix, iy)) {
            answerSurgery(*ok);
        }
        return true;
    }
    if (planOutfit_.isOpen()) {
        if (const auto ok = simViewMouse(planOutfit_, e, ix, iy)) {
            answerPlanOutfit(*ok);
        }
        return true;
    }
    if (auto& window = businessOutfit_.window; window.isOpen()) {
        if (window.mouseEvent(screen_, e, ix, iy)) {
            return true;
        }
        if (const auto ok = simViewMouse(window, e, ix, iy)) {
            answerBusinessOutfit(*ok);
        }
        return true;
    }
    if (shopWindow().isOpen()) {
        if (shopWindow().mouseEvent(screen_, e, ix, iy)) {
            return true;
        }
        if (const auto ok = simViewMouse(shopWindow(), e, ix, iy)) {
            answerBuyClothes(*ok);
        }
        return true;
    }
    if (hoodMessage_.isOpen()) {
        cursors_.show(app::Cursors::kArrow);
        if (const auto clicked = clickAt(ix, iy); clicked && hoodMessage_.clicked(screen_, *clicked)) {
            hoodMessage_.close(screen_);
        }
        return true;
    }
    // Last, as the lot goes on behind it and a script can open any of the others over it.
    if (lotUi_.businessPerks().isOpen()) {
        cursors_.show(app::Cursors::kArrow);
        lotUi_.businessPerks().mouseAt(screen_, ix, iy);
        bool accepted = false;
        if (const auto clicked = clickAt(ix, iy); clicked && lotUi_.businessPerks().clicked(screen_, *clicked, accepted) && lotLife_) {
            answerBusinessPerks(accepted);
        }
        return true;
    }
    return false;
}

bool Game::pieMenuMouse(const pf::Event& e, float x, float y) {
    const auto [ix, iy] = toUi(x, y);
    if (pieMenu_.isOpen()) {
        using Mouse = app::PieMenuUi::Mouse;
        const bool leftButton = e.type != pf::Event::Type::MouseMotion && e.button == pf::MouseButton::Left;
        const bool right = e.type == pf::Event::Type::MouseDown && e.button == pf::MouseButton::Right;
        const Mouse what = right ? Mouse::RightDown
                           : leftButton ? (e.type == pf::Event::Type::MouseDown ? Mouse::LeftDown : Mouse::LeftUp)
                                        : Mouse::Move;
        if (const auto picked = pieMenu_.mouse(ix, iy, what); picked && lotLife_) {
            if (const auto queued = lotLife_->choose(pieObject_, *picked)) {
                lotUi_.actionChosen(*queued, static_cast<int>(ix), static_cast<int>(iy));
            }
        }
        if (!pieMenu_.isOpen()) {
            hoverAt_ = {x, y};  // the live cursor again, for what is under the mouse now
        }
        return true;
    }
    return false;
}

// A press starts turning the held object, and letting go puts it down.
bool Game::heldTurnMouse(const pf::Event& e, float x, float y) {
    if (buyDragFrom_ && lotLife_) {
        if (e.type == pf::Event::Type::MouseMotion) {
            dragTurnHand(x, y);
            return true;
        }
        if (e.type == pf::Event::Type::MouseUp && e.button == pf::MouseButton::Left) {
            const bool putDown = !buyDragLifted_;
            buyDragFrom_.reset();
            buyDragCursor_.reset();
            buyDragLifted_ = false;
            if (putDown) {
                paidHand(buyHand_.click(*lotLife_, 0));
            }
            cursors_.show(buyHand_.carrying() ? app::Cursors::kHandHolding : app::Cursors::kArrow);
            return true;
        }
    }
    return false;
}

bool Game::toolMouse(const pf::Event& e, float x, float y, std::optional<std::array<float, 2>>& mouse, bool held,
                     void (Game::*button)(bool)) {
    const auto [ix, iy] = toUi(x, y);
    const bool over = screen_.over(ix, iy);
    const bool left = e.button == pf::MouseButton::Left;
    if (!over || held) {
        mouse = std::array<float, 2>{x, y};
    } else {
        mouse.reset();
    }
    if (left && e.type == pf::Event::Type::MouseDown && !over) {
        (this->*button)(true);
        return true;
    }
    if (left && e.type == pf::Event::Type::MouseUp && held) {
        (this->*button)(false);
        return true;
    }
    return false;
}

bool Game::buildToolMouse(const pf::Event& e, float x, float y) {
    using Tool = app::LotUi::Tool;
    // Buy mode's collections hand out the floor and wall paint tools.
    const bool painting = lotUi_.mode() == app::LotUi::Mode::Buy && (buyTool_ == Tool::Floor || buyTool_ == Tool::WallPaint);
    if (!lotLife_ || (lotUi_.mode() != app::LotUi::Mode::Build && !painting)) {
        return false;
    }
    const auto [ix, iy] = toUi(x, y);
    switch (buyTool_) {
    case Tool::Wall: return toolMouse(e, x, y, wallMouse_, wallPressed_, &Game::wallButton);
    case Tool::WallPaint: return toolMouse(e, x, y, paintMouse_, paintHeld_, &Game::paintButton);
    case Tool::Stairs:
        if (e.type == pf::Event::Type::MouseMotion && (!screen_.over(ix, iy) || stairsHeld_)) {
            stairsMouseMoved_ = true;
        }
        return toolMouse(e, x, y, stairsMouse_, stairsHeld_, &Game::stairsButton);
    case Tool::Railing:
        railingDue_ = railingDue_ || e.type == pf::Event::Type::MouseMotion;
        return toolMouse(e, x, y, railingMouse_, railingHeld_, &Game::railingButton);
    case Tool::Platform: return toolMouse(e, x, y, platformMouse_, platformStart_.has_value(), &Game::platformButton);
    case Tool::GardenPlot: return toolMouse(e, x, y, plotMouse_, plotStart_.has_value(), &Game::plotButton);
    case Tool::Awning: return toolMouse(e, x, y, awningMouse_, awningStart_.has_value(), &Game::awningButton);
    case Tool::Roof: return toolMouse(e, x, y, roofMouse_, roofStart_.has_value(), &Game::roofButton);
    case Tool::RoofAngle: return toolMouse(e, x, y, roofMouse_, roofAnglePressed_, &Game::roofAngleButton);
    case Tool::Sculpt: return toolMouse(e, x, y, sculptScreenMouse_, sculptHeld_, &Game::sculptButton);
    case Tool::GroundPaint: return toolMouse(e, x, y, groundPaint_.mouse, groundPaint_.held, &Game::groundPaintButton);
    case Tool::Level: return toolMouse(e, x, y, levelScreenMouse_, levelStart_.has_value(), &Game::levelButton);
    case Tool::Floor: return toolMouse(e, x, y, floorMouse_, floorStart_.has_value(), &Game::floorButton);
    default: return false;
    }
}

void Game::tellNotDesigned(const ts2::scene::Picker::Hit& hit, const std::array<float, 3>& ray, bool noFunds) {
    const auto& eye = orbit_.camera().eye;
    showWorldTip(screen_.data().text(kUiText, noFunds ? kNoFunds : kNotDesignable),
                 {eye[0] + ray[0] * hit.distance, eye[1] + ray[1] * hit.distance, eye[2] + ray[2] * hit.distance});
}

bool Game::designToolMouse(const pf::Event& e, float x, float y) {
    const auto [ix, iy] = toUi(x, y);
    const bool leftDown = e.type == pf::Event::Type::MouseDown && e.button == pf::MouseButton::Left;
    // Press and release must be on the same object.
    if (lotLife_ && buyTool_ == app::LotUi::Tool::Design && lotUi_.buyOrBuild() && !screen_.over(ix, iy) && e.button == pf::MouseButton::Left &&
        e.type != pf::Event::Type::MouseMotion) {
        const auto ray = screenRay(orbit_.camera(), width_, height_, x, y);
        const auto hit = lotPicker_.pick(lot_, lotVisible_, orbit_.camera().eye, ray, &lotPose_);
        const std::uint32_t object = hit && canDesign(hit->object) ? hit->object : 0;
        const std::uint32_t pressed = std::exchange(designPressed_, 0);
        if (leftDown) {
            recolour_.next = recolour_.next == object ? object : 0;
            designPressed_ = object != 0 && lotLife_->canPay(kDesignCost) ? object : 0;
            if (hit && designPressed_ == 0) {
                tellNotDesigned(*hit, ray, object != 0);
            }
        } else if (object != 0 && object == pressed && lotUi_.openDesign(*lotLife_, object, ix, iy, kDesignCost)) {
            designObject_ = object;
            lotLife_->designKeep(object);
            lotLife_->setDesignHovered(0);
            cursors_.show(app::Cursors::kArrow);
            if (std::exchange(recolour_.next, 0) == object) {
                openRecolour(object, false);
            }
        } else if (object != 0 && object == pressed) {
            lotLife_->setDesignHovered(0);
            if (!openRecolour(object, true)) {
                tellNotDesigned(*hit, ray, false);
            }
        }
        return true;
    }
    return false;
}

bool Game::pickToolMouse(const pf::Event& e, float x, float y) {
    const auto [ix, iy] = toUi(x, y);
    const bool leftDown = e.type == pf::Event::Type::MouseDown && e.button == pf::MouseButton::Left;
    // These act as the button is let go.
    if (lotLife_ && (buyTool_ == app::LotUi::Tool::Eyedropper || buyTool_ == app::LotUi::Tool::Sledgehammer) &&
        lotUi_.buyOrBuild() && !screen_.over(ix, iy) && e.button == pf::MouseButton::Left &&
        e.type != pf::Event::Type::MouseMotion) {
        if (!leftDown) {
            const auto ray = screenRay(orbit_.camera(), width_, height_, x, y);
            const auto& eye = orbit_.camera().eye;
            const auto hit = pickForTool(lotVisible_, eye, ray);
            const std::array<float, 3> point = hit ? std::array<float, 3>{eye[0] + ray[0] * hit->distance, eye[1] + ray[1] * hit->distance,
                                                                          eye[2] + ray[2] * hit->distance}
                                                   : std::array<float, 3>{};
            const auto* covering = hit && buyTool_ == app::LotUi::Tool::Eyedropper ? eyedropCovering(*hit, point) : nullptr;
            const auto* hitObject = hit && hit->object != 0 && lotLife_ ? lotLife_->simulation().world().find(static_cast<std::int16_t>(hit->object)) : nullptr;
            const bool stairPiece = hitObject != nullptr && hitObject->staircase >= 0;
            // An apartment building keeps its walls, floors, fences and roofs.
            const bool built = !lotLife_->limits().apartments();
            // The sledgehammer takes walls, floors and platforms in Buy mode too.
            if (hit && (hit->object == 0 || stairPiece) && buyTool_ == app::LotUi::Tool::Sledgehammer) {
                if (built) {
                    smashBuilt(*hit, point);
                }
                smashLit_.reset();
            } else if (const auto fence = built && hit && buyTool_ == app::LotUi::Tool::Eyedropper ? fenceAt(*hit, point) : std::nullopt) {
                showEyedropTip({}, point);
                smashLit_.reset();
                lotLife_->setDesignHovered(0);
                lotUi_.eyedropFence(fence->style);
            } else if (const auto awning = built && hit && buyTool_ == app::LotUi::Tool::Eyedropper ? awningAt(*hit, point) : std::nullopt) {
                showEyedropTip({}, point);
                smashLit_.reset();
                lotLife_->setDesignHovered(0);
                lotUi_.eyedropAwning(*awning);
            } else if (covering != nullptr) {
                showEyedropTip({}, point);
                smashLit_.reset();
                lotLife_->setDesignHovered(0);
                lotUi_.eyedropCovering(*covering);
            } else {
                useBuyTool(hit ? hit->object : 0);
            }
        }
        return true;
    }
    return false;
}

void Game::handClick(float x, float y) {
    const auto ray = screenRay(orbit_.camera(), width_, height_, x, y);
    const auto& eye = orbit_.camera().eye;
    const auto hit = lotPicker_.pick(lot_, lotVisible_, eye, ray, &lotPose_);
    const bool lifting = !buyHand_.carrying();
    paidHand(buyHand_.click(*lotLife_, hit ? hit->object : 0));
    buyGrab_.reset();
    if (const auto base = lifting && hit && buyHand_.carrying() ? lotLife_->handScenePoint(buyHand_.carried(), lot_) : std::nullopt) {
        const std::array<float, 3> grabbed{eye[0] + ray[0] * hit->distance, eye[1] + ray[1] * hit->distance, eye[2] + ray[2] * hit->distance};
        buyGrab_ = std::array<float, 3>{grabbed[0] - (*base)[0], grabbed[1] - (*base)[1], grabbed[2] - (*base)[2]};
        const auto at = app::screenPoint(orbit_.camera(), width_, height_, *base);
        buyGrabScreen_ = {at[0] - x, at[1] - y};
        buyFloor_ = *base;
    }
    // The press that lifts an object can turn it too.
    if (lifting && buyHand_.carrying()) {
        buyDragFrom_ = std::array<float, 2>{x, y};
        buyDragLifted_ = true;
    }
    cursors_.show(buyHand_.carrying() ? app::Cursors::kHandHolding : app::Cursors::kArrow);
}

// The order matters: dialogs, pie menu, tools, objects, ground, then panels and camera.
void Game::lotMouse(const pf::Event& e, float x, float y) {
    const auto [ix, iy] = toUi(x, y);
    lotMouseUi_ = {ix, iy};
    if (e.type == pf::Event::Type::MouseMotion || e.type == pf::Event::Type::MouseDown) {
        mouseShift_ = e.shift;
    }
    if (lotDialogMouse(e, ix, iy) || pieMenuMouse(e, x, y) || pictureMouse(e, ix, iy)) {
        return;
    }
    const bool leftDown = e.type == pf::Event::Type::MouseDown && e.button == pf::MouseButton::Left;
    if (heldTurnMouse(e, x, y) || buildToolMouse(e, x, y)) {
        return;
    }
    if (leftDown && lotUi_.handOff() && !screen_.over(ix, iy)) {
        return;
    }
    if (lotLife_ && leftDown && lotUi_.handMode() && !screen_.over(ix, iy) && buyHand_.carrying()) {
        buyDragFrom_ = std::array<float, 2>{x, y};
        return;
    }
    if (designToolMouse(e, x, y) || pickToolMouse(e, x, y) || forSaleToolMouse(e, x, y)) {
        return;
    }
    // Ctrl with a catalog door or window in hand deletes the door or window clicked.
    if (lotLife_ && leftDown && lotUi_.buyOrBuild() && !screen_.over(ix, iy) && buyHand_.stashed()) {
        if (buyHovered_ != 0) {
            smashObject(buyHovered_);
        }
        return;
    }
    if (lotLife_ && leftDown && lotUi_.handMode() && !screen_.over(ix, iy)) {
        handClick(x, y);
        return;
    }
    // Ctrl and Alt clicks belong to other tools in Live mode, so they open no menu.
    const bool menuPress = leftDown && !(lotUi_.liveMode() && (e.ctrl || e.alt));
    // The selected Sim may have changed since the mouse last moved.
    if (lotLife_ && hovered_ == 0 && spotTipObject_ != 0 && menuPress && lotUi_.liveMode() && !screen_.over(ix, iy) && lotLife_->takesOrders() &&
        lotLife_->hoverable(spotTipObject_, mouseShift_)) {
        hovered_ = spotTipObject_;
        hoveredSim_ = lotLife_->isSim(hovered_);
    }
    if (lotLife_ && hovered_ != 0 && menuPress && !screen_.over(ix, iy)) {
        const std::uint32_t part = lotLife_->partAt(hovered_, hoveredPoint_, lot_);
        auto choices = lotLife_->pieMenu(part, mouseShift_);
        if (lotUi_.liveMode() && lotLife_->showsFloorMenu(part)) {
            auto ground = groundMenu(x, y);
            for (auto& choice : ground.choices) {
                choice.object = ground.object;
                choices.push_back(std::move(choice));
            }
        }
        if (!choices.empty()) {
            pieObject_ = part;
            pieMenu_.open(std::move(choices), ix, iy, uiWidth_, uiHeight_);
            showPieCursor();
            return;
        }
    }
    if (lotLife_ && hovered_ == 0 && spotTipObject_ != 0 && menuPress && lotUi_.liveMode() && !screen_.over(ix, iy)) {
        clickWithoutActions(spotTipObject_, x, y);
        return;
    }
    if (lotLife_ && hovered_ == 0 && menuPress && lotUi_.liveMode() && !screen_.over(ix, iy) && openGroundMenu(x, y)) {
        showPieCursor();
        return;
    }
    if (lotLife_ && hovered_ == 0 && menuPress && lotUi_.liveMode() && !screen_.over(ix, iy) && clickNeighborLot(x, y)) {
        return;
    }
    lotUi_.mouseMoved(ix, iy);
    if (lotLife_ && e.type == pf::Event::Type::MouseWheel && e.wheel != 0 && lotUi_.wheel(ix, iy, e.wheel < 0 ? -1 : 1)) {
        return;
    }
    if (e.type != pf::Event::Type::MouseMotion && e.button == pf::MouseButton::Left && lotLife_) {
        lotUi_.mouseButton(ix, iy, e.type == pf::Event::Type::MouseDown, *lotLife_);
    }
    if (e.type == pf::Event::Type::MouseDown && lotLife_ && (e.button == pf::MouseButton::Left || e.button == pf::MouseButton::Right) &&
        lotUi_.portraitAt(ix, iy)) {
        lotAction(e.button == pf::MouseButton::Left ? app::LotUi::Action::SelectSim : app::LotUi::Action::TrackSim);
        return;
    }
    if (rightClicked_ && lotLife_) {
        lotAction(lotUi_.rightClicked(*rightClicked_, *lotLife_, e.ctrl));
    }
    if (!screen_.over(ix, iy)) {
        app::orbitEvent(orbit_, e);
        const bool smashing = buyTool_ == app::LotUi::Tool::Sledgehammer;
        if (e.type == pf::Event::Type::MouseMotion && (!down_ || smashing) && !dragFrom_ && buyTool_ != app::LotUi::Tool::ForSale) {
            hoverAt_ = {x, y};
        }
    } else {
        const auto over = screen_.buttonAt(ix, iy);
        cursors_.show(over && pictureWindow_.isHandle(*over) ? app::Cursors::kHandHolding : app::Cursors::kArrow);
    }
    if (const auto clicked = clickAt(ix, iy)) {
        if (pictureClicked(*clicked)) {
            return;
        }
        if (chooserOpen()) {
            menuClicked(*clicked, screen_.id(*clicked));
        } else {
            lotAction(lotUi_.clicked(*clicked));
        }
    }
}

bool Game::blockedWhileLoading(const pf::Event& e) {
    if (e.type != pf::Event::Type::MouseDown && e.type != pf::Event::Type::MouseUp) {
        return false;
    }
    return loadingGate_.drops(e.type == pf::Event::Type::MouseDown, static_cast<unsigned>(e.button), loadingScene());
}

bool Game::openListEvent(const pf::Event& e) {
    std::vector<app::ListBoxRows*> lists;
    if (tripPlanner_.isOpen()) {
        lists = tripPlanner_.lists();
    } else if (spellbook_.isOpen()) {
        lists.push_back(&spellbook_.list());
    } else if (vacationBenefits_.isOpen()) {
        lists.push_back(&vacationBenefits_.list());
    } else if (simPicker_.isOpen() || sendToCollege_.isOpen() || destination_.isOpen()) {
        const auto both = simPicker_.isOpen() ? simPicker_.lists() : sendToCollege_.isOpen() ? sendToCollege_.lists() : destination_.lists();
        lists.assign(both.begin(), both.end());
    } else if (app::ListBoxRows* list = phoneBook_.isOpen()     ? &phoneBook_.list()
                                        : typePicker_.isOpen()  ? &typePicker_.list()
                                        : subHoods_.isOpen()    ? subHoods_.list()
                                                                : colleges_.list()) {
        lists.push_back(list);
    }
    if (phoneBook_.isOpen()) {
        const auto [ux, uy] = mouseOnUi();
        if (phoneBook_.mouseEvent(screen_, e, ux, uy, ts2::platform::ticksNs() / 1'000'000)) {
            return true;
        }
    }
    for (app::ListBoxRows* list : lists) {
        const auto [ux, uy] = mouseOnUi();
        if (e.type == pf::Event::Type::MouseMotion) {
            const bool held = list->holdsMouse();
            list->mouseMove(ux, uy);
            if (held) {
                return true;
            }
        }
        if (list->holdsMouse() && e.type == pf::Event::Type::MouseUp) {
            list->mouseUp(ux, uy);
            return true;
        }
        if (e.type == pf::Event::Type::MouseDown && e.button == pf::MouseButton::Left &&
            list->mouseDown(ux, uy, ts2::platform::ticksNs() / 1'000'000)) {
            return true;
        }
        if (e.type == pf::Event::Type::MouseWheel && e.wheel != 0 && list->wheel(ux, uy, e.wheel < 0 ? -1 : 1)) {
            return true;
        }
    }
    return false;
}

bool Game::hoodPanelEvent(const pf::Event& e) {
    if (inNeighborhood_ && !inLot_) {
        const auto [ux, uy] = scriptedMouse_ ? toUi(e.x, e.y) : mouseOnUi();
        if (e.type == pf::Event::Type::MouseMotion && hoodUi_.mouseMove(ux, uy)) {
            return true;
        }
        if (((e.type == pf::Event::Type::MouseDown && e.button == pf::MouseButton::Left) || e.type == pf::Event::Type::MouseUp) &&
            hoodUi_.mouseButton(ux, uy, e.type == pf::Event::Type::MouseDown)) {
            return true;
        }
    }
    return false;
}

bool Game::optionsPanelEvent(const pf::Event& e) {
    if (inLot_ || inNeighborhood_) {
        const auto [ux, uy] = mouseOnUi();
        auto& graphics = openGraphicsOptions();
        auto& audio = openAudioOptions();
        const auto audioChanged = [&] {
            if (audio.takeChanged()) {
                (inLot_ ? hoodUi_.audioOptions() : lotUi_.audioOptions()).takeSettings(audio);
                applyAudioOptions();
            }
        };
        if ((inLot_ ? lotUi_.credits() : hoodUi_.credits()).mouseEvent(e, ux, uy, ts2::platform::ticksNs() / 1'000'000)) {
            return true;
        }
        if (e.type == pf::Event::Type::MouseMotion) {
            const bool audioHeld = audio.holdsMouse();
            const bool held = graphics.holdsMouse();
            graphics.mouseMove(ux, uy);
            audio.mouseMove(ux, uy);
            audioChanged();
            if (held || audioHeld) {
                return true;
            }
        }
        if (audio.holdsMouse() && e.type == pf::Event::Type::MouseUp) {
            audio.mouseUp(ux, uy);
            return true;
        }
        if (graphics.holdsMouse() && e.type == pf::Event::Type::MouseUp) {
            graphics.mouseUp(ux, uy);
            return true;
        }
        if (e.type == pf::Event::Type::MouseDown && e.button == pf::MouseButton::Left && audio.mouseDown(ux, uy)) {
            audioChanged();
            return true;
        }
        if (e.type == pf::Event::Type::MouseDown && e.button == pf::MouseButton::Left && graphics.mouseDown(ux, uy)) {
            return true;
        }
        if (e.type == pf::Event::Type::MouseWheel && e.wheel != 0 && (graphics.wheel(ux, uy, e.wheel < 0 ? -1 : 1) || audio.wheel(ux, uy, e.wheel < 0 ? -1 : 1))) {
            return true;
        }
    }
    return false;
}

bool Game::cheatConsoleEvent(const pf::Event& e) {
    // A press outside the cheat window's text field takes the keyboard from it.
    if ((e.type == pf::Event::Type::MouseMotion || e.type == pf::Event::Type::MouseUp) && cheatConsole_.holdsMouse()) {
        const auto [ux, uy] = mouseOnUi();
        if (e.type == pf::Event::Type::MouseMotion) {
            cheatConsole_.mouseMove(screen_, ux, uy);
        } else {
            cheatConsole_.mouseUp(screen_, ux, uy);
        }
        return true;
    }
    if (e.type == pf::Event::Type::MouseDown && cheatConsole_.isOpen()) {
        const auto [ux, uy] = mouseOnUi();
        const bool onBar = cheatConsole_.mouseDown(screen_, ux, uy, e.button == pf::MouseButton::Left, ts2::platform::ticksNs() / 1'000'000, e.shift);
        keepBabyNameTyping();
        if (onBar) {
            return true;
        }
    }
    if (e.type == pf::Event::Type::MouseWheel && cheatConsole_.isOpen()) {
        const auto [ux, uy] = mouseOnUi();
        if (cheatConsole_.scroll(screen_, ux, uy, static_cast<int>(std::lround(e.wheel * 120)) / 100)) {
            return true;
        }
    }
    if (cheatConsole_.takesKeys() && (e.type == pf::Event::Type::Text || e.type == pf::Event::Type::KeyDown || e.type == pf::Event::Type::KeyUp)) {
        if (e.type == pf::Event::Type::Text) {
            cheatConsole_.text(screen_, e.text);
        } else if (e.type == pf::Event::Type::KeyDown) {
            std::optional<ts2::sim::CheatLot> lot;
            if (lotLife_ && !createSim_) {
                lot.emplace(ts2::sim::cheatLot(lotLife_->simulation()));
                using Mode = ts2::sim::CheatLot::Mode;
                lot->mode = lotUi_.mode() == app::LotUi::Mode::Build ? Mode::Build : lotUi_.mode() == app::LotUi::Mode::Buy ? Mode::Buy : Mode::Other;
            }
            cheatConsole_.key(screen_, e.key, lot ? &*lot : nullptr, e.shift, e.ctrl);
            for (const auto& asked : cheatConsole_.takeAsked()) {
                if (asked.familyFunds) {
                    changeFundsInNeighborhood(*asked.familyFunds);
                }
                if (asked.terrainType) {
                    changeTerrainType(*asked.terrainType);
                }
                if (asked.request && !createSim_) {
                    runLotCheat(*asked.request);
                }
            }
            keepBabyNameTyping();
        } else {
            cheatConsole_.keyUp(screen_, e.key, e.shift);
            if (freeCam_) {
                freeCam_->key(e.scancode, false);
            }
        }
        return true;
    }
    return false;
}

bool Game::previewEvent(const pf::Event& e) {
    if (screen_.visible(preview_) && !subHoods_.isOpen() && !quitBox_.isOpen() && !deleteHoodAsk_.isOpen()) {
        const auto [ux, uy] = mouseOnUi();
        const bool left = e.button == pf::MouseButton::Left;
        if (e.type == pf::Event::Type::MouseDown && left && description_.mouseDown(screen_, ux, uy, ts2::platform::ticksNs() / 1'000'000, e.shift)) {
            return true;
        }
        if (e.type == pf::Event::Type::MouseMotion) {
            const bool held = description_.holdsMouse();
            description_.mouseMove(screen_, ux, uy);
            if (held) {
                return true;
            }
        }
        if (e.type == pf::Event::Type::MouseUp && left) {
            description_.mouseUp(screen_, ux, uy);
        }
        if (e.type == pf::Event::Type::MouseWheel && description_.wheel(screen_, ux, uy, static_cast<int>(std::lround(e.wheel * 120)))) {
            return true;
        }
        if (e.type == pf::Event::Type::KeyDown && !e.repeat && (e.key == pf::Key::Return || e.key == pf::Key::Escape)) {
            const std::uint32_t id = e.key == pf::Key::Return ? kPreviewPlay : kPreviewClose;
            menuClicked(screen_.findShown(preview_, id), id);
            return true;
        }
        if (description_.focused() && (e.type == pf::Event::Type::Text || e.type == pf::Event::Type::KeyDown)) {
            if (e.type == pf::Event::Type::Text) {
                description_.type(screen_, e.text);
            } else {
                description_.key(screen_, e.key, e.shift, e.ctrl);
            }
            return true;
        }
    }
    return false;
}

bool Game::newNeighborhoodEvent(const pf::Event& e) {
    if (!newNeighborhood_.isOpen() || quitBox_.isOpen()) {
        return false;
    }
    const auto [ux, uy] = mouseOnUi();
    app::NewNeighborhoodDialogs::Answer answer;
    const bool taken = newNeighborhood_.event(screen_, e, ux, uy, answer);
    newNeighborhoodAnswer(answer);
    return taken;
}

bool Game::collegePreviewEvent(const pf::Event& e) {
    if (auto* box = deleteHoodAsk_.isOpen() ? nullptr : colleges_.previewDescription()) {
        const auto [ux, uy] = mouseOnUi();
        const bool left = e.button == pf::MouseButton::Left;
        if (e.type == pf::Event::Type::MouseDown && left && box->mouseDown(screen_, ux, uy, ts2::platform::ticksNs() / 1'000'000, e.shift)) {
            return true;
        }
        if (e.type == pf::Event::Type::MouseMotion) {
            const bool held = box->holdsMouse();
            box->mouseMove(screen_, ux, uy);
            if (held) {
                return true;
            }
        }
        if (e.type == pf::Event::Type::MouseUp && left) {
            box->mouseUp(screen_, ux, uy);
        }
        if (e.type == pf::Event::Type::MouseWheel && box->wheel(screen_, ux, uy, static_cast<int>(std::lround(e.wheel * 120)))) {
            return true;
        }
        if (e.type == pf::Event::Type::KeyDown && !e.repeat && (e.key == pf::Key::Return || e.key == pf::Key::Escape)) {
            collegeAnswer(colleges_.previewKey(screen_, e.key == pf::Key::Return));
            return true;
        }
    }
    return false;
}

bool Game::packageLotEvent(const pf::Event& e) {
    if (inNeighborhood_ && packageLotDialog_.isOpen() && !hoodMessage_.isOpen() && !quitBox_.isOpen() && e.type == pf::Event::Type::KeyDown) {
        answerPackageLot(app::PackageLotDialog::key(e));
        return true;
    }
    return false;
}

bool Game::placeLotDialogEvent(const pf::Event& e) {
    if (inNeighborhood_ && placeLotDialog_.isOpen() && !hoodMessage_.isOpen() && !quitBox_.isOpen()) {
        const auto [ux, uy] = mouseOnUi();
        const bool left = e.button == pf::MouseButton::Left;
        if (e.type == pf::Event::Type::MouseDown && left && placeLotDialog_.mouseDown(screen_, ux, uy, ts2::platform::ticksNs() / 1'000'000, e.shift)) {
            return true;
        }
        if (e.type == pf::Event::Type::MouseMotion) {
            placeLotDialog_.mouseMove(screen_, ux, uy);
        }
        if (e.type == pf::Event::Type::MouseUp && left) {
            placeLotDialog_.mouseUp(screen_, ux, uy);
        }
        if (e.type == pf::Event::Type::Text) {
            answerPlaceLotDialog(placeLotDialog_.type(screen_, e.text));
            return true;
        }
        if (e.type == pf::Event::Type::KeyDown) {
            answerPlaceLotDialog(placeLotDialog_.key(screen_, e));
            return true;
        }
    }
    return false;
}

bool Game::bioEvent(const pf::Event& e) {
    if (quitBox_.isOpen()) {
        return false;
    }
    if (auto* bio = inNeighborhood_ ? hoodUi_.textBox() : nullptr) {
        const auto [ux, uy] = scriptedMouse_ ? toUi(e.x, e.y) : mouseOnUi();
        const bool taken = textBoxEvent(*bio, e, ux, uy);
        hoodUi_.followTypedText();
        if (taken) {
            return true;
        }
    }
    if (auto* bio = inLot_ ? lotUi_.textBox() : nullptr) {
        const auto [ux, uy] = scriptedMouse_ ? toUi(e.x, e.y) : mouseOnUi();
        return textBoxEvent(*bio, e, ux, uy);
    }
    auto& build = lotUi_.buildPanel();
    if (auto* angle = inLot_ ? build.angleBox() : nullptr) {
        const auto [ux, uy] = scriptedMouse_ ? toUi(e.x, e.y) : mouseOnUi();
        const bool keys = angle->focused() && (e.type == pf::Event::Type::Text || e.type == pf::Event::Type::KeyDown);
        const bool taken = textBoxEvent(*angle, e, ux, uy);
        if (keys) {
            build.angleTyped(e.type == pf::Event::Type::KeyDown && e.key == pf::Key::Return);
        }
        return taken;
    }
    return false;
}

bool Game::textBoxEvent(app::DescriptionBox& box, const pf::Event& e, int ux, int uy) {
    const bool left = e.button == pf::MouseButton::Left;
    if (e.type == pf::Event::Type::MouseDown && left) {
        if (box.mouseDown(screen_, ux, uy, ts2::platform::ticksNs() / 1'000'000, e.shift)) {
            return true;
        }
        box.unfocus(screen_);
    }
    if (e.type == pf::Event::Type::MouseMotion) {
        const bool held = box.holdsMouse();
        box.mouseMove(screen_, ux, uy);
        if (held) {
            return true;
        }
    }
    if (e.type == pf::Event::Type::MouseUp && left) {
        box.mouseUp(screen_, ux, uy);
    }
    if (e.type == pf::Event::Type::MouseWheel && box.wheel(screen_, ux, uy, static_cast<int>(std::lround(e.wheel * 120)))) {
        return true;
    }
    if (box.focused() && (e.type == pf::Event::Type::Text || e.type == pf::Event::Type::KeyDown)) {
        if (e.type == pf::Event::Type::Text) {
            box.type(screen_, e.text);
        } else {
            box.key(screen_, e.key, e.shift, e.ctrl);
        }
        return true;
    }
    return false;
}

bool Game::tileNamesEvent(const pf::Event& e) {
    if (menu_ >= 0 && screen_.visible(menu_) && !screen_.visible(preview_) && !quitBox_.isOpen()) {
        const auto [ux, uy] = mouseOnUi();
        const bool left = e.button == pf::MouseButton::Left;
        if (e.type == pf::Event::Type::MouseDown && left) {
            for (auto& name : tileNames_) {
                if (name.mouseDown(screen_, ux, uy, ts2::platform::ticksNs() / 1'000'000, e.shift)) {
                    for (std::size_t other = 0; other < tileNames_.size(); ++other) {
                        if (&tileNames_[other] != &name) {
                            leaveTileName(other);
                        }
                    }
                    // Unfocusing one box stops the keyboard for all, so it goes first.
                    if (name.focused()) {
                        ts2::platform::startTextInput();
                    }
                    return true;
                }
            }
        }
        for (auto& name : tileNames_) {
            if (e.type == pf::Event::Type::MouseMotion && name.holdsMouse()) {
                name.mouseMove(screen_, ux, uy);
                return true;
            }
            if (e.type == pf::Event::Type::MouseUp && left && name.holdsMouse()) {
                name.mouseUp(screen_, ux, uy);
                return true;
            }
            if (name.focused() && e.type == pf::Event::Type::Text) {
                name.type(screen_, e.text);
                return true;
            }
            if (name.focused() && e.type == pf::Event::Type::KeyDown && e.key == pf::Key::Return) {
                leaveTileNames();
                return true;
            }
            if (name.focused() && e.type == pf::Event::Type::KeyDown && e.key != pf::Key::Escape) {
                name.key(screen_, e.key, e.shift, e.ctrl);
                return true;
            }
        }
    }
    return false;
}

bool Game::babyNamesEvent(const pf::Event& e) {
    // Keys let go are handled above, so no camera move goes on after the dialog.
    if (babyNames_.isOpen() && e.type != pf::Event::Type::Quit && e.type != pf::Event::Type::MouseMotion &&
        e.type != pf::Event::Type::MouseDown && e.type != pf::Event::Type::MouseUp && e.type != pf::Event::Type::MouseWheel) {
        if (e.type == pf::Event::Type::Text) {
            babyNames_.text(screen_, e.text);
        } else if (e.type == pf::Event::Type::KeyDown && e.key == pf::Key::Return) {
            if (babyNames_.takesNames()) {
                answerBabyNames(true);
            }
        } else if (e.type == pf::Event::Type::KeyDown) {
            babyNames_.key(screen_, e.key, e.ctrl);
        } else if (e.type == pf::Event::Type::KeyUp && freeCam_) {
            freeCam_->key(e.scancode, false);
        }
        return true;
    }
    return false;
}

bool Game::collectionKeys(const pf::Event& e) {
    using Type = pf::Event::Type;
    if (customDeleteKeys(e)) {
        return true;
    }
    if (!lotUi_.collectionWindowOpen() || quitBox_.isOpen() || (e.type != Type::Text && e.type != Type::KeyDown)) {
        return false;
    }
    if (lotUi_.collectionQuestionOpen()) {
        const bool yes = e.key == pf::Key::Return;
        if (e.type == Type::KeyDown && !e.repeat && lotLife_ && (yes || e.key == pf::Key::Escape)) {
            lotUi_.answerCollectionQuestion(yes, *lotLife_);
        }
        return true;
    }
    const auto [x, y] = mouseOnUi();
    lotUi_.collectionWindowEvent(e, x, y);
    return true;
}

bool Game::questionKey(const pf::Event& e) {
    // Only a fresh press with no modifier or mouse button answers.
    const bool fresh = !e.repeat && !e.shift && !e.ctrl && !e.alt && mouseHeld_ == 0;
    const bool yes = e.key == pf::Key::Return;
    const bool answers = fresh && (yes || e.key == pf::Key::Escape);
    if (quitBox_.isOpen()) {
        if (fresh && e.key == pf::Key::Escape) {
            closeQuitBox();
        }
    } else if (inNeighborhood_ && decorationDeleteAsk_.isOpen()) {
        if (answers) {
            answerDecorationDelete(yes);
        }
    } else if (inNeighborhood_ && bulldozeAsk_.isOpen()) {
        if (answers) {
            answerBulldoze(yes);
        }
    } else if (inNeighborhood_ && apartmentChoice_.isOpen()) {
        if (answers) {
            apartmentAnswer(apartmentChoice_.key(screen_, e.key));
        }
    } else if (inNeighborhood_ && moveHouseAsk_.isOpen()) {
        if (answers) {
            answerMoveHouse(yes);
        }
    } else if (inNeighborhood_ && visitedLotAsk_.isOpen()) {
        if (answers) {
            answerVisitedLot(yes);
        }
    } else if (inNeighborhood_ && moveOutAsk_.isOpen()) {
        if (answers) {
            answerMoveOut(yes);
        }
    } else if (inNeighborhood_ && moveInAsk_.isOpen()) {
        if (answers) {
            answerMoveIn(yes);
        }
    } else if (deleteHoodAsk_.isOpen()) {
        if (answers) {
            answerDeleteNeighborhood(yes);
        }
    } else if (flattenAsk_.isOpen()) {
        if (answers) {
            answerFlattenLot(yes);
        }
    } else if (hoodMessage_.isOpen()) {
        if (answers) {
            hoodMessage_.close(screen_);
        }
    } else if (neighborLotAsk_.isOpen()) {
        if (answers) {
            answerNeighborLot(yes ? kYesButton : kDialogCancel);
        }
    } else {
        return false;
    }
    return true;
}

void Game::keyPressed(const pf::Event& e, const std::optional<ts2::ui::Accelerators::Binding>& binding) {
    const std::uint32_t command = binding ? binding->command : 0;
    if (familyScreen_) {
        return;
    }
    if (questionKey(e) || snapshotKey(e)) {
        return;
    }
    if (inNeighborhood_ && !e.repeat && command == app::command::kCancel &&
        (hoodUi_.tool() != app::NeighborhoodUi::Tool::None || hoodUi_.movingFamily() != nullptr) && !bulldozingPopup_.isOpen() &&
        !combiningPopup_.isOpen() && !movingOutPopup_.isOpen() && !movingHousePopup_.isOpen()) {
        hoodUi_.setTool(app::NeighborhoodUi::Tool::None);
        return;
    }
    if (inLot_ && messageBox_.isOpen() && lotLife_ && (e.key == pf::Key::Return || e.key == pf::Key::Escape) && !e.repeat) {
        const auto* asked = lotLife_->simulation().world().messageAsked();
        answerMessage(e.key == pf::Key::Return || asked == nullptr ? 0 : static_cast<std::uint8_t>(asked->buttons.size() - 1));
        return;
    }
    if (inLot_ && pieMenu_.isOpen()) {
        // Tab shows the next page, Shift does nothing and any other key closes the menu.
        if (e.key == pf::Key::Tab) {
            pieMenu_.tab();
        } else if (e.key != pf::Key::Shift) {
            pieMenu_.close();
        }
        return;
    }
    if (binding && !e.repeat && cameraAngleKey(*binding)) {
        return;
    }
    if (!hoodKey(e, binding) && inLot_ && binding) {
        lotKeyPressed(e, *binding);
    }
}

// Brings back the storey and wall mode an angle was saved with, when the lot has that storey.
void Game::showAngleView(int storey, int wallMode) {
    if (!inLot_ || storey < 0 || wallMode < 0) {
        return;
    }
    if (storey <= lotView_.top - lotView_.ground) {
        lotView_.changeLevel(lotView_.ground + storey - lotView_.view.level, orbit_);
    }
    if (wallMode <= 3) {
        lotView_.setWallMode(wallMode);
    }
}

bool Game::cameraAngleKey(const ts2::ui::Accelerators::Binding& binding) {
    namespace cmd = app::command;
    const bool save = binding.command == cmd::kSaveCamera, snap = binding.command == cmd::kSnapToCamera;
    if (!save && !snap && binding.command != cmd::kRestoreCamera) {
        return false;
    }
    if (dialogOpen() || (inNeighborhood_ && neighborhoodCovered()) || !(inLot_ || inNeighborhood_) || binding.param < 0 ||
        binding.param + 1 >= static_cast<int>(ts2::savedcamera::kSlots)) {
        return true;
    }
    const auto slot = static_cast<std::size_t>(binding.param) + 1;
    const int storey = inLot_ ? lotView_.view.level - lotView_.ground : -1, wallMode = inLot_ ? lotView_.wallMode() : -1;
    if (freeCam_) {
        auto& kept = (inLot_ ? lotFreeAngles_ : hoodFreeAngles_)[slot];
        if (save) {
            kept = freeCam_->angle();
            kept->storey = storey;
            kept->wallMode = wallMode;
            if (inLot_) {
                lotFreeAnglesNew_[slot] = true;
            }
        } else if (!snap && kept) {
            // The free camera has no snap.
            freeCam_->returnTo(*kept);
            showAngleView(kept->storey, kept->wallMode);
        }
        return true;
    }
    if (!orbit_.rig || !orbit_.goal) {
        return true;
    }
    auto& kept = (inLot_ ? lotAngles_[static_cast<std::size_t>(lotCamera_)] : hoodAngles_)[slot];
    if (save) {
        kept = app::angleOf(orbit_);
        kept->storey = storey;
        kept->wallMode = wallMode;
        if (inLot_ && lotCamera_ == LotCamera::Live) {
            liveAnglesNew_[slot] = true;
        }
        return true;
    }
    if (kept) {
        app::returnTo(orbit_, *kept);
        showAngleView(kept->storey, kept->wallMode);
    }
    // Snap finishes a move under way even when the key has no angle.
    if (snap) {
        app::finishMove(orbit_);
    }
    return true;
}

bool Game::hoodKey(const pf::Event& e, const std::optional<ts2::ui::Accelerators::Binding>& binding) {
    if (!inNeighborhood_) {
        return false;
    }
    const std::uint32_t command = binding ? binding->command : 0;
    const bool press = !e.repeat && !neighborhoodCovered();
    if (!binding && pickedGroundKey(virtualKey(e))) {
        return true;
    }
    if (press && hoodUi_.tool() == app::NeighborhoodUi::Tool::Decorate && decorating_.holding() && !dialogOpen() &&
        objectKeys_.find(virtualKey(e), e.shift, e.ctrl, e.alt).value_or(ts2::ui::Accelerators::Binding{}).command == app::command::kDeleteObject) {
        // Whether the game's Delete key works here is not known yet.
        deleteHeldDecoration();
    } else if (command == app::command::kRotateObject) {
        turnCarriedLot(binding->param);
    } else if (press && (command == app::command::kEyedropperTool || command == app::command::kHandTool) && !dialogOpen()) {
        hoodUi_.decorationToolKey(command == app::command::kEyedropperTool);
    } else if (press && command == app::command::kHoodTab && !dialogOpen()) {
        hoodUi_.tabKey(binding->param);
        drawMissingBinPictures();
    } else if (press && command == app::command::kQuit) {
        openQuitBox();
    } else if (press && command == app::command::kHoodDayNight) {
        toggleNight();
    } else if (press && command == app::command::kNeighborhoodStory && !dialogOpen()) {
        openStoryAlbum();
    } else if (press && command == app::command::kTakeSnapshot && !dialogOpen()) {
        takeAlbumSnapshot();
    } else if (!neighborhoodCovered() && binding && app::LotView::isTurnOrZoom(command) && !dialogOpen()) {
        if (!e.repeat || !app::LotView::isTurn(command)) {
            lotView_.command(*binding, orbit_, sims1Turn_);
        }
    } else {
        return false;
    }
    return true;
}

void Game::toggleXRayCursor() {
    constexpr const char* kSetting = app::GameOptionsPanel::kXRayCursor;
    const bool on = !lotUi_.gameOptions().flag(kSetting, true);
    lotUi_.gameOptions().setFlag(kSetting, on);
    hoodUi_.gameOptions().takeSettings(lotUi_.gameOptions());
    if (!on) {
        clearSnowByCursor(std::nullopt);
    }
}

void Game::lotKeyPressed(const pf::Event& e, const ts2::ui::Accelerators::Binding& binding) {
    using Action = app::LotUi::Action;
    namespace cmd = app::command;
    const std::uint32_t command = binding.command;
    const bool tools = lotLife_ && !dialogOpen();
    if (command == cmd::kBusinessTab || command == cmd::kCollapseBusiness) {
        if (!e.repeat && tools) {
            auto& panel = lotUi_.businessPanel();
            command == cmd::kBusinessTab ? panel.tabKey(static_cast<int>(binding.param)) : panel.toggleExpanded();
        }
    } else if (command == cmd::kHidePanels) {
        if (!e.repeat && tools && !chooserOpen()) {
            lotUi_.togglePanels();
        }
    } else if (command == cmd::kXRayCursor) {
        if (!e.repeat && tools && !chooserOpen()) {
            toggleXRayCursor();
        }
    } else if (const auto action = lotKey(binding); action != Action::None) {
        // As in the game, only the speed keys are off then. The panel's speed buttons still work.
        const bool speedKey = action == Action::Pause || action == Action::Normal || action == Action::High || action == Action::Ultra;
        if (!(speedKey && (phoneBook_.isOpen() || messageBox_.isOpen() || (lotLife_ && !playableSimHere())))) {
            const bool wasPaused = lotLife_ && lotLife_->paused();
            lotAction(action);
            playKeySound(action, wasPaused);
        }
    } else if (command == cmd::kNextSim && tools) {
        lotLife_->selectNext();
        centreOnSim(lotLife_->selected());
    } else if (command == cmd::kCenterOnSim && !e.repeat && tools && lotUi_.liveMode()) {
        centreOnSim(lotLife_->selected());
    } else if (command == cmd::kCancel && tools && (lotUi_.buyOrBuild() || (buyHand_.carrying() && lotUi_.handMode()))) {
        cancelTool();
    } else if (command == cmd::kCatalogPage && tools && lotUi_.buyOrBuild()) {
        lotUi_.turnCatalogPage(static_cast<int>(binding.param));
    } else if ((command == cmd::kRaiseObject || command == cmd::kLowerObject) && tools && buyHand_.carrying() && lotUi_.handMode()) {
        buyHand_.raise(*lotLife_, command == cmd::kRaiseObject ? 1 : -1);
    } else if (command == cmd::kNextSlot && tools && buyHand_.carrying() && lotUi_.handMode()) {
        buyHand_.nextSlot(*lotLife_);
    } else if (command == cmd::kCancel && tools && lotUi_.inventoryHand()) {
        lotUi_.selectNoReward();
    } else if (command == cmd::kDeleteObject && !e.repeat && tools && buyHand_.carrying() && lotUi_.buyOrBuild()) {
        sellHeld();
    } else if (command == cmd::kInsertInInventory && !e.repeat && tools && lotUi_.inventoryHand()) {
        inventoryKey_ = true;
    } else if (command == cmd::kDeleteObject && !e.repeat && tools && buyHand_.carrying() && lotUi_.inventoryHand()) {
        deleteInInventoryHand();
    } else if (!e.repeat && tools && wallKey(binding)) {
    } else if (command == cmd::kHandTool && !e.repeat && tools && lotUi_.buyOrBuild()) {
        lotAction(app::LotUi::Action::HandTool);
    } else if (command == cmd::kTakeSnapshot && !e.repeat && tools) {
        takeAlbumSnapshot();
    } else if (command == cmd::kStoryEditor && !e.repeat && tools) {
        openStoryEditor();
    } else if (command == cmd::kLotDayNight && !e.repeat && tools && lotUi_.buyOrBuild()) {
        toggleDayNight();
    } else if ((command == cmd::kTopDownView || command == cmd::kCeilingView) && !e.repeat && tools && lotUi_.buyOrBuild()) {
        toggleLotCamera(command == cmd::kTopDownView ? LotCamera::TopDown : LotCamera::Ceiling);
    } else if ((command == cmd::kDesignTool || command == cmd::kEyedropperTool || command == cmd::kSledgehammer) && !e.repeat && tools &&
               lotUi_.buyOrBuild()) {
        pickBuyTool(command == cmd::kDesignTool       ? app::LotUi::Tool::Design
                    : command == cmd::kEyedropperTool ? app::LotUi::Tool::Eyedropper
                                                      : app::LotUi::Tool::Sledgehammer);
    } else if (command == cmd::kForSaleTool && !e.repeat && tools && shopFrom_ && lotUi_.buyOrBuild()) {
        pickBuyTool(app::LotUi::Tool::ForSale);
    } else if ((command == cmd::kUndo || command == cmd::kRedo) && tools && (lotUi_.buyOrBuild() || lotUi_.inventoryHand())) {
        undoHand(command == cmd::kRedo);
    } else if (command == cmd::kQuarterTileToggle && !e.repeat && tools && lotUi_.buyOrBuild() && buyTool_ == app::LotUi::Tool::Floor) {
        quarterTiles_ = !quarterTiles_;
    } else if (command == cmd::kQuarterTileToggle && !e.repeat && tools && lotUi_.buyOrBuild() && buyTool_ == app::LotUi::Tool::Hand) {
        handQuarterTiles_ = !handQuarterTiles_;
    } else if (command == cmd::kRotateObject && tools && dormerPicked()) {
        // Both keys turn a dormer the same way.
        if (!e.repeat) {
            turnDormer(1);
        }
    } else if (command == cmd::kRotateObject && tools && roundCornerPicked()) {
        if (!e.repeat) {
            turnRoundCorner((binding.param < 0 ? -1 : 1) * (sims1Turn_ ? -1 : 1));
        }
    } else if (command == cmd::kRotateObject && tools && buyHand_.carrying() && lotUi_.handMode()) {
        // With an object in hand "," and "." turn it, once a press. Sims 1 Style turns the
        // other way.
        if (!e.repeat) {
            buyHand_.turn(*lotLife_, ((binding.param < 0) != sims1Turn_ ? -1 : 1) * (cheats_.eighthTurns() ? 1 : 2));
            if (audio_) {
                (void)audio_->playUi("ui_object_rotate");
            }
        }
    } else if (dialogOpen() && app::LotView::isTurnOrZoom(command)) {
    } else if (!e.repeat || !app::LotView::isTurn(command)) {
        lotView_.command(binding, orbit_, sims1Turn_);
    }
}

void Game::handleEvent(const pf::Event& e) {
    if ((e.type == pf::Event::Type::MouseDown || e.type == pf::Event::Type::MouseUp) && e.button != pf::MouseButton::Other) {
        const auto bit = static_cast<std::uint8_t>(1u << static_cast<unsigned>(e.button));
        mouseHeld_ = e.type == pf::Event::Type::MouseDown ? mouseHeld_ | bit : mouseHeld_ & ~bit;
        toolCancelled_ = toolCancelled_ && e.button != pf::MouseButton::Left;
    }
    if (blockedWhileLoading(e)) {
        return;
    }
    rightClicked_.reset();
    const bool pressed = e.type == pf::Event::Type::MouseDown && !watchingCutscene();
    if ((pressed || e.type == pf::Event::Type::MouseUp) && e.button == pf::MouseButton::Right) {
        const auto [ux, uy] = scriptedMouse_ ? toUi(e.x, e.y) : mouseOnUi();
        rightClicked_ = screen_.rightMouse(ux, uy, pressed);
    }
    if (createSim_) {
        orbit_.letGoOfKeys();
        createSimEvent(e);
        return;
    }
    if (watchingCutscene() && e.type != pf::Event::Type::Quit) {
        return;
    }
    // Any input ends the neighborhood camera's drift.
    const bool input = e.type == pf::Event::Type::MouseMotion || e.type == pf::Event::Type::MouseDown || e.type == pf::Event::Type::MouseUp ||
                       e.type == pf::Event::Type::MouseWheel || e.type == pf::Event::Type::KeyDown || e.type == pf::Event::Type::KeyUp;
    if (inNeighborhood_ && hoodDrift_ && input) {
        hoodDrift_->interrupt();
    }
    if (hoodFlightEvent(e)) {
        return;
    }
    const auto binding = e.type == pf::Event::Type::KeyDown || e.type == pf::Event::Type::KeyUp ? keyBinding(e) : std::nullopt;
    const std::uint32_t command = binding ? binding->command : 0;
    if (command == app::command::kStopRotateLeft || command == app::command::kStopRotateRight || command == app::command::kRotateObjectStop) {
        orbit_.turnKey = 0;
    } else if (command == app::command::kStopZoomIn || command == app::command::kStopZoomOut) {
        orbit_.zoomKey = 0;
    }
    if (e.type == pf::Event::Type::KeyDown && e.repeat) {
        app::repeatScroll(orbit_, e);
    }
    if (e.type == pf::Event::Type::KeyDown && !e.repeat && command == app::command::kToggleCheatWindow && (inLot_ || inNeighborhood_) && !recolour_.window.isOpen()) {
        cheatConsole_.toggle(screen_, uiWidth_);
        keepBabyNameTyping();
        return;
    }
    // The order matters: the first to take the event keeps it from the rest.
    if (customStationsEvent(e) || recolourEvent(e) || giftCodesEvent(e) || storyEditorEvent(e) || priceKeys(e) || namingKeys(e) || customPictureKeys(e) || adoptionKeys(e) || roommatesWheel(e) || hiringWheel(e) || breedKeys(e) || cagePetKeys(e) || groupsKeys(e) || photoWindowKeys(e) || songKeys(e) || collectionKeys(e) || sendToCollegeEvent(e) || newNeighborhoodEvent(e) || openListEvent(e) || hoodPanelEvent(e) || optionsPanelEvent(e) || cheatConsoleEvent(e)) {
        return;
    }
    if (errorBox_.isOpen() && e.type == pf::Event::Type::KeyDown && !e.repeat && e.key == pf::Key::Escape) {
        resetObjectInError();
        return;
    }
    if (familyTree_.isOpen() && e.type == pf::Event::Type::KeyDown && !e.repeat && e.key == pf::Key::Escape) {
        closeFamilyTree();
        return;
    }
    if (subHoods_.isOpen() && !quitBox_.isOpen()) {
        if (e.type == pf::Event::Type::KeyDown && !e.repeat && (e.key == pf::Key::Return || e.key == pf::Key::Escape)) {
            subHoodAnswer(subHoods_.key(screen_, e.key == pf::Key::Return));
            return;
        }
    }
    if (previewEvent(e) || collegePreviewEvent(e) || packageLotEvent(e) || placeLotDialogEvent(e) || bioEvent(e) || tileNamesEvent(e) ||
        babyNamesEvent(e)) {
        return;
    }
    const bool cameraKey = command == app::command::kCycleCameraController || (freeCam_ && command == app::command::kCancel);
    const bool freeToggle = e.type == pf::Event::Type::KeyDown && !e.repeat && !quitBox_.isOpen() && cameraKey &&
                            (inLot_ || (inNeighborhood_ && !neighborhoodCovered() && (freeCam_ || !dialogOpen())));
    if (freeToggle) {
        toggleFreeCamera();
    } else if (freeCam_ && ((e.type == pf::Event::Type::KeyDown && !dialogOpen()) || e.type == pf::Event::Type::KeyUp) &&
               (e.repeat || freeCam_->key(e.scancode, e.type == pf::Event::Type::KeyDown))) {
    } else if (e.type == pf::Event::Type::KeyDown) {
        keyPressed(e, binding);
    } else if (e.type == pf::Event::Type::Quit) {
        askToCloseWindow();
    } else if (e.type == pf::Event::Type::MouseWheel && (inNeighborhood_ || inLot_) && !neighborhoodCovered() && !(inNeighborhood_ && freeCam_) &&
               !dialogOpen()) {
        app::orbitEvent(orbit_, e);
    } else if (e.type == pf::Event::Type::MouseMotion || e.type == pf::Event::Type::MouseDown || e.type == pf::Event::Type::MouseUp) {
        mouseEvent(e);
    }
}

void Game::mouseEvent(const pf::Event& e) {
    float x = 0, y = 0;
    pf::mousePosition(x, y);
    // A scripted event's own position counts, not the mouse's.
    if (scriptedMouse_) {
        x = e.x;
        y = e.y;
    }
    if (inNeighborhood_ && freeCam_) {
        freeCameraMouse(e, x, y);
        return;
    }
    if (inNeighborhood_ && cheats_.modifyNeighborhoodTerrain) {
        const auto ray = screenRay(orbit_.camera(), width_, height_, x, y);
        const auto [ux, uy] = toUi(x, y);
        pickGroundMouse(e, {ray[0], ray[1], ray[2]}, lotAt(orbit_.camera(), width_, height_, x, y, hood_.stats.lotFootprints), screen_.over(ux, uy));
    }
    if (inNeighborhood_ && hoodUi_.tool() == app::NeighborhoodUi::Tool::MoveLot) {
        const auto ray = screenRay(orbit_.camera(), width_, height_, x, y);
        moveLotMouse(e, x, y, {ray[0], ray[1], ray[2]}, lotAt(orbit_.camera(), width_, height_, x, y, hood_.stats.lotFootprints));
    }
    if (inNeighborhood_ && hoodUi_.tool() == app::NeighborhoodUi::Tool::PlaceLot) {
        const auto ray = screenRay(orbit_.camera(), width_, height_, x, y);
        const auto [ux, uy] = toUi(x, y);
        placeLotMouse(e, x, y, {ray[0], ray[1], ray[2]}, screen_.over(ux, uy));
    }
    if (inNeighborhood_ && hoodUi_.tool() == app::NeighborhoodUi::Tool::Decorate) {
        const auto ray = screenRay(orbit_.camera(), width_, height_, x, y);
        const auto [ux, uy] = toUi(x, y);
        decorationMouse(e, {ray[0], ray[1], ray[2]}, screen_.over(ux, uy));
    }
    if (e.type == pf::Event::Type::MouseDown && e.button == pf::MouseButton::Left) {
        down_ = true;
        downX_ = x;
        downY_ = y;
    } else if (e.type == pf::Event::Type::MouseUp && e.button == pf::MouseButton::Left) {
        down_ = false;
        const auto [ux, uy] = toUi(x, y);
        if (inNeighborhood_ && !neighborhoodCovered() && !hoodMessage_.isOpen() && !sendToCollege_.isOpen() && !welcome_.isOpen() && !storyAlbum_.isOpen() && !bulldozeAsk_.isOpen() &&
            !moveInAsk_.isOpen() && !moveOutAsk_.isOpen() && !visitedLotAsk_.isOpen() && !movingOutPopup_.isOpen() && !moveHouseAsk_.isOpen() && !movingHousePopup_.isOpen() && !apartmentChoice_.isOpen() && !bulldozingPopup_.isOpen() && !combiningPopup_.isOpen() && !colleges_.isOpen() && !collegeMaking_.valid() &&
            !lotSaveRunning() && !lotBuilding_.valid() && !loading(lotSimBuilding_) && !hoodRefreshing_.valid() && std::abs(x - downX_) < 4 && std::abs(y - downY_) < 4 &&
            !screen_.over(ux, uy)) {
            if (hoodUi_.tool() == app::NeighborhoodUi::Tool::MoveFamily) {
                moveFamilyClicked(lotAt(orbit_.camera(), width_, height_, x, y, hood_.stats.lotFootprints));
            } else if (hoodUi_.tool() == app::NeighborhoodUi::Tool::MoveHouse) {
                moveHouseClicked(lotAt(orbit_.camera(), width_, height_, x, y, hood_.stats.lotFootprints));
            } else if (hoodUi_.tool() == app::NeighborhoodUi::Tool::Bulldoze) {
                bulldozeClicked(lotAt(orbit_.camera(), width_, height_, x, y, hood_.stats.lotFootprints));
            } else if (hoodUi_.tool() != app::NeighborhoodUi::Tool::MoveLot && hoodUi_.tool() != app::NeighborhoodUi::Tool::PlaceLot &&
                       (hoodUi_.tool() != app::NeighborhoodUi::Tool::Decorate || (!decorating_.holding() && decorating_.hovered < 0))) {
                lotClicked(x, y);
            }
        }
    }
    if (inLot_ && freeCam_) {
        freeCameraMouse(e, x, y);
        return;
    }
    if (inLot_) {
        if (!dialogOpen() && !selectPressedSim(e, x, y)) {
            cameraDrag(e, x, y);
        }
        lotMouse(e, x, y);
        return;
    }
    if (inNeighborhood_ && !neighborhoodCovered() && !dialogOpen()) {
        cameraDrag(e, x, y);
    }
    if (const auto [ux, uy] = toUi(x, y); const auto clicked = screen_.mouse(ux, uy, down_, static_cast<double>(ts2::platform::ticksNs()) / 1e9)) {
        windowClicked(*clicked);
    }
}

void Game::windowClicked(int window) {
    if (createSim_) {
        createSimClicked(window);
        return;
    }
    if (newNeighborhood_.isOpen()) {
        newNeighborhoodAnswer(newNeighborhood_.clicked(screen_, window));
        return;
    }
    if (deleteHoodAsk_.isOpen()) {
        if (const auto button = deleteHoodAsk_.clicked(screen_, window)) {
            answerDeleteNeighborhood(*button == kYesButton);
        }
        return;
    }
    // It says what is wrong with the city picked in the chooser under it.
    if (colleges_.isOpen() && hoodMessage_.isOpen()) {
        if (hoodMessage_.clicked(screen_, window)) {
            hoodMessage_.close(screen_);
        }
        return;
    }
    if (colleges_.isOpen()) {
        collegeClicked(window);
        return;
    }
    if (seasonChooser_.isOpen()) {
        seasonChooserClicked(window);
        return;
    }
    if (sendToCollege_.isOpen() && !hoodMessage_.isOpen()) {
        sendToCollegeClicked(window);
        return;
    }
    if (giftCodes_.isOpen() && !quitBox_.isOpen()) {
        giftCodes_.clicked(screen_, window);
        return;
    }
    if (storyEditor_.isOpen() && !quitBox_.isOpen()) {
        if (storyEditor_.clicked(screen_, window)) {
            saveAndCloseStoryEditor();
        }
        return;
    }
    if (welcome_.clicked(screen_, window)) {
        welcome_.close(screen_);
        openFirstStoryAlbum();
        return;
    }
    if (storyAlbum_.isOpen()) {
        if (storyAlbum_.clicked(screen_, window)) {
            openStoryEditor();
        }
        if (!storyAlbum_.isOpen()) {
            hoodUi_.hideAll(false);
            hoodUi_.setStoryOpen(false);
        }
        return;
    }
    if (hoodMessage_.clicked(screen_, window)) {
        hoodMessage_.close(screen_);
        return;
    }
    if (placeLotDialog_.isOpen()) {
        answerPlaceLotDialog(placeLotDialog_.clicked(screen_, window));
        return;
    }
    if (packageLotDialog_.isOpen()) {
        answerPackageLot(packageLotDialog_.clicked(screen_, window));
        return;
    }
    if (const auto button = decorationDeleteAsk_.clicked(screen_, window)) {
        answerDecorationDelete(*button == kYesButton);
        return;
    }
    if (const auto button = bulldozeAsk_.clicked(screen_, window)) {
        answerBulldoze(*button == kYesButton);
        return;
    }
    if (apartmentChoice_.isOpen()) {
        apartmentAnswer(apartmentChoice_.clicked(screen_, window));
        return;
    }
    if (const auto button = moveHouseAsk_.clicked(screen_, window)) {
        answerMoveHouse(*button == kYesButton);
        return;
    }
    if (const auto button = visitedLotAsk_.clicked(screen_, window)) {
        answerVisitedLot(*button == kYesButton);
        return;
    }
    if (const auto button = moveOutAsk_.clicked(screen_, window)) {
        answerMoveOut(*button == kYesButton);
        return;
    }
    if (const auto button = moveInAsk_.clicked(screen_, window)) {
        answerMoveIn(*button == kYesButton);
        return;
    }
    if (const auto button = flattenAsk_.clicked(screen_, window)) {
        answerFlattenLot(*button == kYesButton);
        return;
    }
    if (const auto button = errorBox_.clicked(screen_, window)) {
        answerObjectError(*button);
        return;
    }
    if (const auto answer = quitBox_.clicked(screen_, window)) {
        // On the save question No quits too.
        const bool quit = *answer == app::QuitBox::Answer::Yes || (*answer == app::QuitBox::Answer::No && quitBox_.asksSave());
        const bool leaving = quitBox_.leaving();
        const bool saving = *answer == app::QuitBox::Answer::Yes && quitBox_.asksSave();
        closeQuitBox();
        const auto finish = [this, quit, leaving] {
            if (leaving) {
                if (quit && inLot_) {
                    leaveFor(leaveTo_);
                } else {
                    leaveToCollege_.reset();
                    collegesAfterLot_.clear();
                }
                leaveTo_.reset();
                return;
            }
            if (quit) {
                ts2::diag::step("quitting (quit box)");
                running_ = false;
            }
        };
        // A failed save stays on the lot, so nothing is lost silently.
        if (saving && inLot_) {
            saveLotShown([this, finish](const std::string& problem) {
                if (!problem.empty()) {
                    ts2::diag::error("the lot could not be saved: " + problem);
                    leaveTo_.reset();
                    leaveToCollege_.reset();
                    collegesAfterLot_.clear();
                    return;
                }
                finish();
            }, true, leaving);
            return;
        }
        finish();
        return;
    }
    const std::uint32_t id = screen_.id(window);
    ts2::diag::info(std::format("clicked 0x{:08x}", id));
    if (inNeighborhood_ && !screen_.visible(menu_)) {
        const auto action = hoodUi_.clicked(window);
        drawMissingBinPictures();
        if (action == app::NeighborhoodUi::Action::Quit) {
            openQuitBox();
        } else if (action == app::NeighborhoodUi::Action::DayNight) {
            toggleNight();
        } else if (action == app::NeighborhoodUi::Action::GraphicsOptionChanged) {
            lotUi_.graphicsOptions().takeSettings(hoodUi_.graphicsOptions());
            applyGraphicsOptions();
            applyDisplayOptions();
        } else if (action == app::NeighborhoodUi::Action::AudioOptionChanged) {
            lotUi_.audioOptions().takeSettings(hoodUi_.audioOptions());
            applyAudioOptions();
        } else if (action == app::NeighborhoodUi::Action::CameraOptionChanged) {
            lotUi_.cameraOptions().takeSettings(hoodUi_.cameraOptions());
            hoodDrift_ = lotUi_.cameraOptions().flag(app::CameraOptionsPanel::kDrift, true) ? hood_.drift : std::nullopt;
        } else if (action == app::NeighborhoodUi::Action::GameOptionChanged) {
            lotUi_.gameOptions().takeSettings(hoodUi_.gameOptions());
            applyCustomContent();
            sims1Turn_ = lotUi_.gameOptions().flag("rotateCameraSims1Mode", sims1Turn_);
            if (hoodHighImposters() != highImposters_) {
                startImposterBaker(!highImposters_);
            }
        } else if (action == app::NeighborhoodUi::Action::MainMenu && !lotBuilding_.valid()) {
            // The chooser waits while a lot loads, as loading reads this neighborhood. Decorations are
            // saved here for now, as when the game writes them is not known yet.
            saveDecorations();
            showChooser();
        } else if (action == app::NeighborhoodUi::Action::ReturnToMain && !collegeMaking_.valid() && !hoodRefreshing_.valid() &&
                   openHood_ < hoods_.size()) {
            // Only the decorations can be unsaved here.
            saveDecorations();
            chosen_ = openHood_;
            openNeighborhood();
        } else if (action == app::NeighborhoodUi::Action::CollegeChooser && !collegeMaking_.valid()) {
            openCollegeChooser();
        } else if (action == app::NeighborhoodUi::Action::DowntownChooser && !collegeMaking_.valid()) {
            openCollegeChooser(3);
        } else if (action == app::NeighborhoodUi::Action::ShoppingChooser && !collegeMaking_.valid()) {
            openCollegeChooser(4);
        } else if (action == app::NeighborhoodUi::Action::VacationChooser && !collegeMaking_.valid()) {
            openCollegeChooser(5);
        } else if (action == app::NeighborhoodUi::Action::SeasonChooser) {
            openSeasonChooser();
        } else if (action == app::NeighborhoodUi::Action::Story) {
            openStoryAlbum();
        } else if (action == app::NeighborhoodUi::Action::Snapshot) {
            takeAlbumSnapshot();
        } else if (action == app::NeighborhoodUi::Action::CreateFamily && !lotSaveRunning() && !lotBuilding_.valid() && !loading(lotSimBuilding_) && !hoodRefreshing_.valid() &&
                   !collegeMaking_.valid()) {
            enterCreateSim();
        } else if (action == app::NeighborhoodUi::Action::EnterLot && !lotSaveRunning() && !lotBuilding_.valid() && !loading(lotSimBuilding_) && !hoodRefreshing_.valid() &&
                   !collegeMaking_.valid()) {
            enterFromCard();
        } else if (action == app::NeighborhoodUi::Action::SendToCollege && !lotBuilding_.valid() && !loading(lotSimBuilding_) && !hoodRefreshing_.valid() &&
                   !collegeMaking_.valid()) {
            openSendToCollege();
        } else if (action == app::NeighborhoodUi::Action::JoinTenant) {
            joinTenantClicked();
        } else if (action == app::NeighborhoodUi::Action::MoveTenant) {
            moveTenantClicked();
        } else if (action == app::NeighborhoodUi::Action::RenameLot) {
            startRenamingLot();
        } else if (action == app::NeighborhoodUi::Action::PackageLot) {
            startPackagingLot();
        }
    } else {
        menuClicked(window, id);
    }
}

void Game::clickPanels() {
    for (const auto& [wx, wy, right] : options_.uiClicks) {
        const auto [cx, cy] = toUi(static_cast<float>(wx), static_cast<float>(wy));
        if (right == 2) {
            // A second early, so a tip that shows late and hides after 3 s is in the picture.
            screen_.mouse(cx, cy, false, static_cast<double>(ts2::platform::ticksNs()) / 1e9 - 1.0);
            lotUi_.mouseMoved(cx, cy);
            lifetimeBenefits_.mouseAt(screen_, cx, cy);
            secondaryAspiration_.mouseAt(screen_, cx, cy);
            lotUi_.businessPerks().mouseAt(screen_, cx, cy);
        } else if (right != 0) {
            if (const auto button = screen_.buttonAt(cx, cy); button && lotLife_) {
                lotAction(lotUi_.rightClicked(*button, *lotLife_, false));
            }
        } else {
            leftClickPanel(cx, cy);
        }
        // The picture comes before the next frame's puck update.
        lotUi_.showStoreyLimits(lotView_.canGoUp(), lotView_.canGoDown());
        lotUi_.showCeilings(lotView_.view.ceilings);
        if (lotLife_) {
            lotUi_.showLife(*lotLife_);
        }
    }
}

void Game::leftClickPanel(int cx, int cy) {
    // The mouse moves there and presses first, as a real one does.
    if (lotLife_) {
        lotUi_.mouseMoved(cx, cy);
        lotUi_.mouseButton(cx, cy, true, *lotLife_);
    }
    if (const auto clicked = screen_.click(cx, cy)) {
        if (surgery_.window.isOpen()) {
            if (const auto ok = surgery_.window.clicked(screen_, *clicked)) {
                answerSurgery(*ok);
            }
            return;
        }
        if (changeAppearance_.isOpen()) {
            if (const auto ok = changeAppearance_.clicked(screen_, *clicked)) {
                answerChangeAppearance(*ok);
            }
            return;
        }
        if (planOutfit_.isOpen()) {
            if (const auto ok = planOutfit_.clicked(screen_, *clicked)) {
                answerPlanOutfit(*ok);
            }
            return;
        }
        if (businessOutfit_.window.isOpen()) {
            if (const auto ok = businessOutfit_.window.clicked(screen_, *clicked)) {
                answerBusinessOutfit(*ok);
            }
            return;
        }
        if (shopWindow().isOpen()) {
            if (const auto ok = shopWindow().clicked(screen_, *clicked)) {
                answerBuyClothes(*ok);
            }
            return;
        }
        if (lifetimeBenefits_.isOpen()) {
            lifetimeBenefitsClicked(*clicked);
            return;
        }
        if (lotUi_.businessPerks().isOpen() && lotLife_) {
            bool accepted = false;
            if (lotUi_.businessPerks().clicked(screen_, *clicked, accepted)) {
                answerBusinessPerks(accepted);
            }
            return;
        }
        if (familyTree_.isOpen()) {
            familyTreeClicked(*clicked);
            return;
        }
        if (quitBox_.isOpen() || colleges_.isOpen() || inNeighborhood_) {
            windowClicked(*clicked);
        } else if (pictureClicked(*clicked)) {
            return;
        } else if (chooserOpen()) {
            menuClicked(*clicked, screen_.id(*clicked));
        } else {
            lotAction(lotUi_.clicked(*clicked));
            if (lotUi_.takeLifetimeTreeClicked()) {
                openLifetimeBenefits();
            }
            if (lotUi_.takeFamilyTreeClicked()) {
                openFamilyTree();
            }
        }
    }
    if (lotLife_) {
        lotUi_.mouseButton(cx, cy, false, *lotLife_);
    }
}

} // namespace app
