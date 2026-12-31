// The app's end of the sound system: one system for the whole game, fed by the lot's events, the
// UI's buttons and the live-mode keys.
#include "game.hpp"

#include "audio/manager.hpp"
#include "placement_errors.hpp"
#include "scene/object_fade.hpp"
#include "scene/storey_cover.hpp"
#include "sim/clock.hpp"
#include "sim/sound_words.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <thread>
#include <vector>

namespace app {

namespace {

constexpr std::size_t kRoom = 0x1D;         // object data 0x1D, the room the object is in

// What the name modifiers read from the event's object. `shoe` is the shoe a Sim wears, 0 for none.
ts2::audio::NameInputs nameInputs(ts2::sim::LotSimulation& simulation, std::int16_t id, std::uint32_t shoe) {
    ts2::audio::NameInputs inputs;
    const ts2::sim::SimObject* object = simulation.world().find(id);
    if (object == nullptr) {
        return inputs;
    }
    const ts2::sim::SoundWords words = ts2::sim::soundWords(simulation.world(), simulation.code(), *object);
    inputs.destSurface = words.destSurface;
    inputs.sourceSurface = words.sourceSurface;
    inputs.quality = words.quality;
    inputs.voice = words.voice;
    inputs.destOnGround = words.onGround;
    if (object->isPerson()) {
        const auto& pd = object->personData;
        inputs.speaker = ts2::audio::Speaker{pd[0x3A], pd[0x41], pd[0x44], pd[0x58], pd[0xAF], pd[0xBA]};
        constexpr std::size_t kFirstSkill = 9;
        std::copy_n(pd.begin() + kFirstSkill, 10, inputs.skills.emplace().begin());
        inputs.destFootstep = simulation.footstepSurface(*object);
        inputs.sourceFootstep = simulation.footstepShoe(*object, shoe);
    }
    return inputs;
}

} // namespace

void Game::ensureAudio() {
    if (audio_ || options_.noAudio) {
        return;
    }
    audio_ = std::make_unique<ts2::audio::System>();
    audio_->addInstall(install_);
    audio_->setMusicFolder(options_.user / "Music");
    lotUi_.audioOptions().setMusic(audio_.get());
    hoodUi_.audioOptions().setMusic(audio_.get());
    lotUi_.credits().setMusic(audio_.get());
    hoodUi_.credits().setMusic(audio_.get());
    // --mute leaves the mixer running, so the options' levels still apply behind it.
    audio_->setMuted(options_.mute);
    applyAudioOptions();
}

void Game::waitForAudioIndex() {
    // About 30 s at most, so a broken install still gets its picture.
    for (int i = 0; audio_ && !audio_->ready() && i < 1500; ++i) {
        audio_->update();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
}

void Game::applyAudioOptions() {
    if (!audio_) {
        return;
    }
    using ts2::audio::Group;
    const app::AudioOptionsPanel& panel = openAudioOptions();
    const auto volumes = panel.volumes();
    const auto mutes = panel.mutes();
    audio_->setPerformanceLevel(panel.quality() - 1);
    // Each option covers more groups than its name says, as in the game. The effects level and box
    // also set UI, TV and Stitcher, and music also sets Stereo. The voices box also mutes Cinematic,
    // but the voices level leaves it alone.
    const std::array<std::vector<Group>, 4> levels{{{Group::Voice},
                                                    {Group::Sfx, Group::Ui, Group::Television, Group::Stitcher},
                                                    {Group::Music, Group::Stereo},
                                                    {Group::Ambience}}};
    const std::array<std::vector<Group>, 4> boxes{{{Group::Voice, Group::Cinematic},
                                                   {Group::Sfx, Group::Ui, Group::Television, Group::Stitcher},
                                                   {Group::Music, Group::Stereo},
                                                   {Group::Ambience}}};
    for (std::size_t i = 0; i < volumes.size(); ++i) {
        for (const Group group : levels[i]) {
            audio_->setGroupVolume(group, volumes[i]);
        }
        for (const Group group : boxes[i]) {
            audio_->setGroupMuted(group, mutes[i]);
        }
    }
}

std::optional<ts2::audio::Vec3> Game::soundPlace(std::int16_t id) const {
    if (!lotLife_) {
        return std::nullopt;
    }
    const ts2::sim::SimObject* object = lotLife_->simulation().world().find(id);
    if (object == nullptr) {
        return std::nullopt;
    }
    if (object->isPerson()) {
        if (const auto root = simRoot(id, "root_rot")) {
            return ts2::audio::Vec3{(*root)[0], (*root)[1], (*root)[2]};
        }
        return std::nullopt;
    }
    return floorPlace(*object);
}

void Game::showMovedMoney(double seconds) {
    for (app::MoneyText& text : movedMoney_) {
        text.update(screen_, seconds);
    }
    for (const auto& moved : lotLife_->simulation().world().takeMoneyShown()) {
        const auto place = soundPlace(moved.object);
        if (!place || width_ <= 0 || height_ <= 0) {
            continue;
        }
        const auto at = app::screenPoint(viewCamera(), width_, height_, *place);
        const auto [x, y] = toUi(at[0], at[1]);
        auto text = std::ranges::find_if(movedMoney_, [](const app::MoneyText& t) { return !t.shown(); });
        if (text == movedMoney_.end()) {
            text = movedMoney_.emplace(movedMoney_.end());
        }
        text->show(screen_, -moved.amount, x, y);
    }
}

std::optional<ts2::audio::Vec3> Game::floorPlace(const ts2::sim::SimObject& object) const {
    if (object.x == ts2::sim::kOffLot || !lot_.floorHeight) {
        return std::nullopt;
    }
    // The object's own place (in 1/65536 tiles) at its storey's floor, not its lead tile's. The lot's x
    // and y are the position's y and x.
    const float x = static_cast<float>(object.y) / 65536.0f;
    const float y = static_cast<float>(object.x) / 65536.0f;
    float at[3] = {x, y, lot_.floorHeight(object.level, x, y)};
    lotPlace_.apply(at, true);
    return ts2::audio::Vec3{at[0], at[1], at[2]};
}

void Game::onSoundEvent(const ts2::sim::SoundEvent& event) {
    if (!audio_ || !lotLife_) {
        return;
    }
    ts2::audio::Event sound;
    sound.name = event.name;
    sound.object = event.source;
    sound.stop = event.stop;
    if (!event.stop) {
        const auto actor = std::ranges::find(lot_.actors, static_cast<std::uint32_t>(event.source), &ts2::scene::Actor::object);
        sound.inputs = nameInputs(lotLife_->simulation(), event.source, actor != lot_.actors.end() ? actor->shoe : 0);
        sound.position = soundPlace(event.source);
        if (const ts2::sim::SimObject* object = lotLife_->simulation().world().find(event.source)) {
            // A swimming Sim's sound never starts below height 0 of the lot.
            if (sound.position && object->isPerson() && object->personData[ts2::sim::kSwimmingPersonData] != 0) {
                float* const at = sound.position->data();
                lotPlace_.rigidInverse().apply(at, true);
                at[2] = std::max(at[2], 0.0f);
                lotPlace_.apply(at, true);
            }
            sound.room = object->data[kRoom];
            sound.level = object->level;
            sound.hipass = ts2::sim::musicHighPass(lotLife_->simulation().code(), *object);
        }
    }
    audio_->play(sound);
}

void Game::onAnimationSound(std::int16_t object, const std::string& name) {
    if (!lotLife_) {
        return;
    }
    if (const ts2::sim::SimObject* found = lotLife_->simulation().world().find(object);
        found != nullptr && ts2::sim::soundMuted(*found, name)) {
        return;
    }
    if (audio_ && !ts2::audio::animationSoundPlays(name, audio_->performanceLevel())) {
        return;
    }
    onSoundEvent({name, object, false});
}

void Game::playPressSound(int window) {
    if (audio_) {
        (void)audio_->playUiId(screen_.clickSound(window));
    }
}

void Game::playKeySound(app::LotUi::Action action, bool wasPaused) {
    if (!audio_ || !lotLife_) {
        return;
    }
    using Action = app::LotUi::Action;
    const auto speedSound = [this] {
        switch (lotLife_->speed()) {
        case ts2::sim::Speed::High: return "ui_button_fw";
        case ts2::sim::Speed::Ultra: return "ui_button_ffw";
        default: return "ui_button_play";
        }
    };
    const bool paused = lotLife_->paused();
    if (action == Action::Pause) {
        // Only a change makes a sound: pausing plays the pause sound, going on the speed's.
        if (paused != wasPaused) {
            (void)audio_->playUi(paused ? "ui_button_pause" : speedSound());
        }
    } else if ((action == Action::Normal || action == Action::High || action == Action::Ultra) && !paused) {
        (void)audio_->playUi(speedSound());
    }
}

// Selling for nothing shows no text and makes no sound.
void Game::sellHeld() {
    if (!lotLife_) {
        return;
    }
    const auto sold = buyHand_.sell(*lotLife_);
    if (sold.refusal != 0) {
        refusedHand({app::BuyHand::Paid::What::Refused, 0, sold.refusal, sold.refusedAt});
    }
    if (sold.done && sold.money != 0) {
        recutPending_ = true;
        if (audio_) {
            (void)audio_->playUi("ui_object_sell");
        }
        moneyText_.show(screen_, -sold.money, lotMouseUi_[0], lotMouseUi_[1]);
    }
    if (!buyHand_.carrying()) {
        cursors_.show(app::Cursors::kArrow);
    }
}

void Game::undoHand(bool redo) {
    if (!lotLife_ || groundPaint_.held || sculptHeld_) {
        return;
    }
    if (lotUi_.cartTab()) {
        if (!buildBuyBlocked_) {
            redo ? lotLife_->cart().redo() : lotLife_->cart().undo();
            lotUi_.selectNoReward();
        }
        return;
    }
    cancelTool();
    if (redo ? buyHand_.redo(*lotLife_) : buyHand_.undo(*lotLife_)) {
        recutPending_ = true;
        if (audio_) {
            (void)audio_->playUi(redo ? "ui_redo" : "ui_undo");
        }
    }
}

void Game::paidHand(const app::BuyHand::Paid& paid) {
    using What = app::BuyHand::Paid::What;
    if (paid.what == What::PutDown || paid.what == What::Bought || paid.what == What::Placed) {
        recutPending_ = true;
    }
    if (paid.what == What::Refused) {
        refusedHand(paid);
    } else if (paid.what == What::PutDown || paid.what == What::Placed) {
        if (audio_) {
            (void)audio_->playUiId(paid.sound);
        }
    } else if (paid.what == What::Lifted) {
        if (audio_) {
            (void)audio_->playUi("ui_object_pickup");
        }
    } else if (paid.what == What::CantAfford) {
        if (audio_) {
            (void)audio_->playUi("ui_error");
        }
    } else if (paid.what == What::Bought) {
        if (audio_) {
            (void)audio_->playUiId(paid.sound);
        }
    }
    if (paid.what == What::Bought && paid.cost != 0) {
        if (audio_) {
            (void)audio_->playUi("ui_object_buy");
        }
        moneyText_.show(screen_, paid.cost, lotMouseUi_[0], lotMouseUi_[1]);
    }
}

// A refused lift or put-down says why in a balloon, with the error sound. A lift's points at the
// object, a put-down's at the spot the test refused.
void Game::refusedHand(const app::BuyHand::Paid& paid) {
    constexpr std::uint32_t kUiText = 0x7FA7DC7C;  // string id, leakcheck: ok
    if (audio_) {
        (void)audio_->playUi("ui_error");
    }
    if (!lotLife_) {
        return;
    }
    const auto flags = lotLife_->handPlacementFlags(paid.refusedAt);
    const std::string text = app::placementErrorText(
        [&](std::uint32_t table, std::uint32_t line) { return screen_.data().text(kUiText, table << 16 | line); }, paid.refusal, flags[0], flags[1]);
    const auto at = paid.spot ? std::optional(lotLife_->scenePointAt(paid.spot->x, paid.spot->y, paid.spot->level, lot_))
                              : lotLife_->handScenePoint(paid.refusedAt, lot_);
    if (at && !text.empty()) {
        showWorldTip(text, *at);
    }
}

void Game::settleHand(bool keepHistory, bool asEscape) {
    if (!lotLife_) {
        return;
    }
    if (plotStart_) {
        endPlotDrag();  // the plots it hides are not sold yet
    }
    if (awningStart_) {
        endAwningDrag(false);
    }
    if (buyHand_.carrying()) {
        // What the game does with an inventory item or a reward not put down yet as its panel
        // closes is not known yet. It is let go of as Esc does.
        if (asEscape || buyHand_.badSpot() || buyHand_.buying() || buyHand_.takingOut()) {
            buyHand_.cancel(*lotLife_);
        } else {
            buyHand_.click(*lotLife_, 0);
            if (buyHand_.carrying()) {
                buyHand_.cancel(*lotLife_);
            }
        }
    }
    if (!keepHistory) {
        buyHand_.clearHistory(*lotLife_);
    }
}

void Game::pickBuyTool(app::LotUi::Tool tool) {
    if (!lotLife_ || (buyHand_.carrying() && !buyHand_.buying())) {
        return;
    }
    using Tool = app::LotUi::Tool;
    if ((tool == Tool::Eyedropper || tool == Tool::Sledgehammer) && lotLife_->limits().dorm) {
        return;
    }
    if (buyHand_.buying()) {
        buyHand_.cancel(*lotLife_);
    }
    buyTool_ = tool;
    cursors_.show(buyToolCursor());
}

std::uint32_t Game::buyToolCursor() const {
    using Tool = app::LotUi::Tool;
    switch (buyTool_) {
    case Tool::Design: return app::Cursors::kDesignTool;
    case Tool::Eyedropper: return app::Cursors::kEyedropper;
    case Tool::Sledgehammer: return app::Cursors::kSledgehammer;
    case Tool::ForSale: return app::Cursors::kForSale;
    case Tool::Hand:
    case Tool::Wall: break;  // the wall tool shows its marker at the corner, with the arrow
    case Tool::Floor: break;  // the game's floor tool cursor is not known yet
    case Tool::WallPaint: break;  // nor the wall paint tool's
    case Tool::Stairs: break;     // nor the stairs tool's
    case Tool::Railing: break;
    case Tool::Platform: break;   // nor the platform tool's
    case Tool::GardenPlot: break;  // nor the garden plot tool's
    case Tool::Awning: break;     // nor the awning tool's
    case Tool::Roof: break;       // nor the Roof tool's
    case Tool::RoofPattern: break;  // nor the roof pattern tool's
    case Tool::AutoRoof: break;     // nor Auto Roof's
    case Tool::RoofAngle: return app::Cursors::kRoofAngle;
    case Tool::Level: break;      // nor the level terrain tool's
    case Tool::Sculpt: break;     // the brushes name terrain_dig_cursor, which is not drawn yet
    case Tool::GroundPaint: break;  // the terrain paint tool's is not known yet
    }
    return app::Cursors::kArrow;
}

void Game::toggleDayNight() {
    using ts2::sim::TimeOfDay;
    if (!lotLife_) {
        return;
    }
    const auto globals = lotLife_->simulation().globals();
    if (globals.size() <= ts2::sim::global::kTimeOfDay) {
        return;
    }
    auto& timeOfDay = globals[ts2::sim::global::kTimeOfDay];
    const auto now = static_cast<TimeOfDay>(timeOfDay);
    if (now == TimeOfDay::Evening || now == TimeOfDay::Night) {
        timeOfDay = static_cast<std::int16_t>(TimeOfDay::Day);
    } else if (now == TimeOfDay::Day || now == TimeOfDay::Morning) {
        timeOfDay = static_cast<std::int16_t>(TimeOfDay::Night);
    }
}

void Game::setLotCamera(LotCamera camera) {
    if (camera == lotCamera_ || !orbit_.rig) {
        return;
    }
    auto& left = lotCameras_[static_cast<std::size_t>(lotCamera_)];
    left.rig = orbit_.rig;
    left.distance = orbit_.distance;
    left.distanceGoal = orbit_.distanceGoal;
    left.pitchBlend = orbit_.pitchBlend;
    left.pitchBlendGoal = orbit_.pitchBlendGoal;
    left.minDistance = orbit_.minDistance;
    left.maxDistance = orbit_.maxDistance;
    left.pivotHeight = orbit_.pivotHeight;
    left.used = true;
    auto& next = lotCameras_[static_cast<std::size_t>(camera)];
    if (!next.used) {
        // The first time on, a camera starts at its first zoom level and its least pitch.
        next.rig = ts2::content::findCamera(install_, camera == LotCamera::TopDown ? "Build" : "Ceiling", options_.user);
        if (!next.rig || next.rig->levels.empty()) {
            return;
        }
        next.maxDistance = next.rig->levels.front().distance;
        next.minDistance = next.rig->levels.back().distance;
        next.pivotHeight = next.rig->param("pivotheightabovefloor", 0);
        next.distance = next.distanceGoal = next.maxDistance;
        next.used = true;
    }
    if (!next.rig || next.rig->levels.empty()) {
        return;
    }
    if (camera == LotCamera::TopDown) {
        next.distanceGoal = next.rig->levels.front().distance;
    }
    orbit_.rig = next.rig;
    orbit_.minDistance = next.minDistance;
    orbit_.maxDistance = next.maxDistance;
    orbit_.pivotHeight = next.pivotHeight;
    orbit_.pitchBlend = next.pitchBlend;
    orbit_.pitchBlendGoal = next.pitchBlendGoal;
    orbit_.zoomTo(next.distance);
    orbit_.distanceGoal = next.distanceGoal;
    orbit_.freeZoom = false;
    orbit_.useRigEasing();
    // The Build camera keeps its goal a tile inside the lot and ignores the camera file's
    // constraintwidth, which the Live camera reads.
    orbit_.limitGoal = keepNearLot(camera == LotCamera::TopDown ? 1.0f : orbit_.rig->param("constraintwidth", 0));
    lotCamera_ = camera;
}

void Game::toggleLotCamera(LotCamera camera) {
    const LotCamera to = lotCamera_ == camera ? LotCamera::Live : camera;
    setLotCamera(to);
    if (lotCamera_ == to) {
        buyCamera_ = to;
    }
}

void Game::useBuyTool(std::uint32_t object) {
    using Tool = app::LotUi::Tool;
    if (lotLife_ && object != 0 && buyTool_ == Tool::Eyedropper && eyedropStaircase(object)) {
        return;
    }
    if (!lotLife_ || object == 0 || !lotLife_->toolTakes(object, buyTool_ == Tool::Sledgehammer)) {
        return;
    }
    if (buyTool_ == Tool::Eyedropper) {
        // The hand takes a copy of the object's catalog item, with the object's colours, as if picked
        // from the catalog.
        if (const auto guid = lotLife_->eyedropGuid(object)) {
            const bool plot = *guid == kGardenPlotGuid;
            if (!plot) {
                buyHand_.buy(*lotLife_, *guid, lotLife_->eyedropColours(object));
            }
            // A Build catalog item (one with a build type, OBJD 0x45) opens Build mode on it, any
            // other Buy mode. Going between the two keeps the copy in the hand.
            constexpr std::size_t kBuildType = 0x45;
            const auto* type = lotLife_->simulation().code().objectType(*guid);
            lotUi_.eyedropItem(*guid, type != nullptr && type->definition.field(kBuildType) != 0);
            handMode_ = lotUi_.mode();
            buyTool_ = plot ? Tool::GardenPlot : Tool::Hand;
            lotLife_->setDesignHovered(0);
            cursors_.show(buyHand_.carrying() ? app::Cursors::kHandHolding : app::Cursors::kArrow);
        }
    } else if (buyTool_ == Tool::Sledgehammer) {
        smashObject(object);
    }
}

// The eyedropper on a staircase piece (OBJD type 11 or 12) hands the stairs tool the piece's catalog
// item, which is the top step's for the top step. A step or bottom step names its staircase through
// the staircase lists that hold it. When several do, which one the game picks is not known yet, and
// the first listed is taken.
bool Game::eyedropStaircase(std::uint32_t object) {
    using Tool = app::LotUi::Tool;
    static constexpr int kStairTypes[] = {11, 12};
    const auto* piece = lotLife_->simulation().world().find(static_cast<std::int16_t>(object));
    if (piece == nullptr ||
        std::find(std::begin(kStairTypes), std::end(kStairTypes), piece->definition.field(ts2::objd::field::kType)) == std::end(kStairTypes) ||
        lotLife_->partOfBuilding(object)) {
        return false;
    }
    const auto guid = lotLife_->eyedropGuid(object);
    if (!guid) {
        return false;
    }
    const auto& staircases = assets_.get()->buildScripts().staircases;
    const auto named = [&](const auto& s) { return s.inCatalog && s.topStep == *guid; };
    const auto holds = [&](const auto& s) { return s.inCatalog && (s.step == *guid || s.bottomStep == *guid); };
    auto found = std::find_if(staircases.begin(), staircases.end(), [&](const auto& e) { return named(e.second); });
    if (found == staircases.end()) {
        found = std::find_if(staircases.begin(), staircases.end(), [&](const auto& e) { return holds(e.second); });
    }
    if (found == staircases.end()) {
        return false;
    }
    lotUi_.eyedropStaircase(found->first, found->second.topStep);
    buyTool_ = Tool::Hand;
    lotLife_->setDesignHovered(0);
    return true;
}

void Game::smashObject(std::uint32_t object) {
    // All the elevators of a shaft go together, or none of them when one can't.
    const auto sold = buyHand_.smash(*lotLife_, lotLife_->smashedWith(object));
    if (sold.refusal != 0) {
        refusedHand({app::BuyHand::Paid::What::Refused, 0, sold.refusal, sold.refusedAt});
    }
    if (sold.done) {
        // A door or window smashed leaves no hole in its wall.
        recutPending_ = true;
        if (audio_) {
            (void)audio_->playUi("ui_object_sell");
        }
        moneyText_.show(screen_, -sold.money, lotMouseUi_[0], lotMouseUi_[1]);
    }
}

void Game::showWorldTip(const std::string& text, const std::array<float, 3>& point) {
    hideWorldTip();
    worldTipPoint_ = point;
    worldTipShown_ = ts2::platform::ticksNs();
    screen_.setWorldTip(text);
}

void Game::hideWorldTip() {
    worldTipShown_.reset();
    screen_.setWorldTip({});
}

void Game::answerDesign(bool accepted) {
    const auto colours = lotUi_.designedColours(), replaced = lotUi_.designedColours(true);
    lotUi_.designDialog().close(screen_);
    // The colours tried on the object go, and Accept gives it the ones picked. Accepting the colours
    // the object has already changes nothing and costs nothing.
    if (lotLife_) {
        lotLife_->designRestore();
    }
    if (accepted && lotLife_) {
        lotLife_->leaveOutUnsaved(designObject_, lotUi_.unsavedTakenOff());
        payDesign(designObject_, colours, replaced);
    }
    designObject_ = 0;
    designPressed_ = 0;
    cursors_.show(buyToolCursor());
}

void Game::payDesign(std::uint32_t object, const std::vector<ts2::content::RecolourChoice>& colours, const std::vector<ts2::content::RecolourChoice>& replaced) {
    if (colours.empty()) {
        return;
    }
    lotLife_->handRecolour(object, colours);
    lotLife_->handPay(kDesignCost);
    buyHand_.recordRecolour(object, replaced, colours, kDesignCost);
    if (audio_) {
        (void)audio_->playUi("ui_object_buy");
    }
    moneyText_.show(screen_, kDesignCost, lotMouseUi_[0], lotMouseUi_[1]);
}

void Game::previewDesign() {
    if (lotLife_) {
        lotLife_->designRestore();
        lotLife_->handRecolour(designObject_, lotUi_.designedColours());
    }
}

void Game::dragTurnHand(float x, float y) {
    static constexpr std::uint32_t kCursors[4] = {app::Cursors::kRotateNorthEast, app::Cursors::kRotateNorthWest, app::Cursors::kRotateSouthWest,
                                                  app::Cursors::kRotateSouthEast};
    if (!buyDragFrom_ || !lotLife_ || !buyHand_.carrying()) {
        return;
    }
    // A facing's front as the simulation steps it (see the front tile of Create New Object Instance),
    // seen from the camera at the held object.
    const auto front = [&](std::int16_t facing) -> std::array<float, 2> {
        const float angle = static_cast<float>(2 - facing) * kPi / 4;
        const auto d = lotLife_->sceneDirection(std::cos(angle), -std::sin(angle));
        const auto& c = orbit_.camera();
        const auto a = app::screenPoint(c, width_, height_, buyFloor_);
        const auto b = app::screenPoint(c, width_, height_, {buyFloor_[0] + d[0], buyFloor_[1] + d[1], buyFloor_[2] + d[2]});
        return {b[0] - a[0], b[1] - a[1]};
    };
    const auto turn = app::BuyHand::dragTurn(static_cast<int>(x - (*buyDragFrom_)[0]), static_cast<int>(y - (*buyDragFrom_)[1]), front);
    if (!turn) {
        return;
    }
    const std::int16_t before = lotLife_->handFacing(buyHand_.carried());
    buyHand_.face(*lotLife_, turn->facing);
    if (audio_ && lotLife_->handFacing(buyHand_.carried()) != before) {
        (void)audio_->playUi("ui_object_rotate");
    }
    buyDragCursor_ = kCursors[turn->quarter];
    buyDragLifted_ = false;
    cursors_.show(*buyDragCursor_);
}

void Game::playPuckSounds(bool zoomIn, bool zoomOut, bool turning) {
    if (!audio_) {
        return;
    }
    if (zoomIn && !puckZoomIn_) {
        (void)audio_->playUi("ui_button_zoom_in");
    }
    if (zoomOut && !puckZoomOut_) {
        (void)audio_->playUi("ui_button_zoom_out");
    }
    puckZoomIn_ = zoomIn;
    puckZoomOut_ = zoomOut;
    if (turning && puckTurnSound_ == 0) {
        puckTurnSound_ = audio_->playUi("ui_button_rotate_lp");
    } else if (!turning && puckTurnSound_ != 0) {
        audio_->stop(puckTurnSound_);
        puckTurnSound_ = 0;
    }
}

// Buy and Build mode have music of their own, and in the Options screen the music rests.
void Game::followMusic() {
    if (createSim_ || !options_.shot.empty()) {
        return;
    }
    const auto mode = lotUi_.mode();
    if (mode == musicMode_) {
        return;
    }
    musicMode_ = mode;
    using Mode = app::LotUi::Mode;
    using ts2::audio::Music;
    audio_->enterMusic(mode == Mode::Buy       ? Music::Buy
                       : mode == Mode::Build   ? Music::Build
                       : mode == Mode::Options ? Music::None
                                               : Music::Live);
}

void Game::followHeldSounds() {
    const auto held = screen_.takeHeldSounds();
    std::erase_if(heldSounds_, [&](const auto& playing) {
        const bool stops = std::ranges::find(held, playing.first, &ts2::ui::Screen::HeldSound::window) == held.end();
        if (stops) {
            audio_->stop(playing.second);
        }
        return stops;
    });
    for (const auto& sound : held) {
        if (!heldSounds_.contains(sound.window)) {
            heldSounds_[sound.window] = audio_->playUi(sound.name);
        }
    }
}

void Game::updateListeners() {
    const bool onLot = inLot_ && lotLife_;
    if (!onLot && !inNeighborhood_) {
        listenersOf_.reset();
        return;
    }
    const std::uint64_t now = ts2::platform::ticksNs();
    const float ms = std::min(static_cast<float>(now - listenersMovedNs_) / 1e6f, 1000.0f);
    listenersMovedNs_ = now;
    if (const void* place = onLot ? lotLife_.get() : nullptr; listenersOf_ != place) {
        listenersOf_ = place;
        listeners_.reset();
    }
    const auto camera = viewCamera();
    const auto& tuning = audio_->tuning();
    float height = tuning.listenerMinHeight;
    std::optional<app::Vec3> sim;
    if (onLot) {
        const bool live = !freeCam_ && !cutsceneCamera_ && !createSim_;
        if (live && orbit_.rig && !orbit_.rig->levels.empty()) {
            const auto [nearest, farthest] = std::minmax(orbit_.rig->levels.back().distance, orbit_.rig->levels.front().distance);
            height += tuning.listenerHeightScale * (std::clamp(orbit_.distance, nearest, farthest) - nearest);
        }
        const auto* selected = lotLife_->simulation().world().find(lotLife_->selected());
        sim = selected != nullptr && width_ > 0 && height_ > 0 ? floorPlace(*selected) : std::nullopt;
        if (sim) {
            const auto [x, y] = app::screenPoint(camera, width_, height_, *sim);
            if (!(x >= 0 && y >= 0 && x <= static_cast<float>(width_) && y <= static_cast<float>(height_))) {
                sim.reset();
            }
        }
    }
    listeners_.follow(tuning, ts2::audio::listenerPlace(camera.eye, camera.target, height, tuning.listenerToCameraOffset), sim, ms);
    audio_->setListener(camera.eye, camera.target, camera.up, listeners_.first(), listeners_.second());
}

bool Game::coveredFromView(std::int16_t id) const {
    namespace objectfade = ts2::scene::objectfade;
    const ts2::sim::SimObject* object = lotLife_ ? lotLife_->simulation().world().find(id) : nullptr;
    if (object == nullptr) {
        return false;
    }
    const auto is = [id](const auto& placed) { return static_cast<std::int16_t>(placed.object) == id; };
    std::optional<ts2::scene::propfade::Box> box;
    if (const auto sim = std::ranges::find_if(lot_.actors, is); sim != lot_.actors.end()) {
        box = objectfade::drawnBox(lot_, lotPose_, *sim);
    } else if (const auto placed = std::ranges::find_if(lot_.placedObjects, is); placed != lot_.placedObjects.end()) {
        box = objectfade::drawnBox(lot_, lotPose_, placed->instance);
    }
    if (!box) {
        return false;
    }
    std::array<float, 3> eye = viewCamera().eye, middle{};
    for (std::size_t k = 0; k < 3; ++k) {
        middle[k] = (box->low[k] + box->high[k]) / 2;
    }
    if (ts2::scene::wallOrRoofBetween(lot_, lotPicker_, lotVisible_, eye, middle)) {
        return true;
    }
    const auto toLot = lotPlace_.rigidInverse();
    toLot.apply(eye.data(), true);
    toLot.apply(middle.data(), true);
    const ts2::array3d::Array3D* surface = nullptr;
    if (lotContent_) {
        const auto grid = lotContent_->grids.find(ts2::content::kSurfaceGridInstance);
        surface = grid != lotContent_->grids.end() ? &grid->second : nullptr;
    }
    return ts2::scene::floorBetween(lot_, surface, eye, middle, object->level, lotView_.view.level - lotView_.ground + 1);
}

void Game::followWindowFocus() {
    const bool inFront = ts2::platform::firstWindowFocused() && !ts2::platform::firstWindowMinimized();
    // Some systems never say which window has the keyboard, so sound waits only after it was in front once.
    wasInFront_ = wasInFront_ || inFront;
    if (audio_) {
        audio_->setAway(wasInFront_ && !inFront);
    }
}

void Game::updateAudio() {
    for (const std::string& sound : screen_.takeSounds()) {
        if (audio_) {
            (void)audio_->playUi(sound);
        }
    }
    if (!audio_) {
        (void)screen_.takeHeldSounds();
        return;
    }
    followHeldSounds();
    updateListeners();
    if (inLot_ && lotLife_) {
        audio_->setViewedLevel(lotView_.view.level - lotView_.ground + 1);
        audio_->setPaused(lotLife_->paused());
        audio_->setSpeed(static_cast<int>(lotLife_->speed()));
        followMusic();
        const auto& world = lotLife_->simulation().world();
        audio_->updatePositions([this, &world](std::int16_t id) -> std::optional<ts2::audio::Vec3> {
            // A removed object's sounds end with it.
            if (world.find(id) == nullptr) {
                audio_->stopObject(id);
                return std::nullopt;
            }
            return soundPlace(id);
        });
        audio_->updateRooms([&world](std::int16_t id) -> std::optional<ts2::audio::System::RoomAndLevel> {
            if (const ts2::sim::SimObject* object = world.find(id)) {
                return ts2::audio::System::RoomAndLevel{object->data[kRoom], object->level};
            }
            return std::nullopt;
        });
        audio_->updateCovered([this](std::int16_t id) { return coveredFromView(id); });
    } else if (inNeighborhood_) {
        audio_->setViewedLevel(std::nullopt);
        audio_->setPaused(false);
        audio_->setSpeed(static_cast<int>(ts2::sim::Speed::Normal));
    }
    updateAmbience();
    audio_->update();
    // An instrument's scripts wait for its music to start by this attribute.
    constexpr std::size_t kMusicCue = 25;
    for (const std::int16_t id : audio_->takeMusicCues()) {
        ts2::sim::SimObject* object = lotLife_ ? lotLife_->simulation().world().find(id) : nullptr;
        if (object != nullptr && object->attributes.size() > kMusicCue) {
            object->attributes[kMusicCue] = 1;
        }
    }
}

} // namespace app
