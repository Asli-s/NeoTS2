// The Graphics options panel's settings put into effect, and the frame rate limit.
#include "game.hpp"

#include "diag/log.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace app {

namespace {

constexpr std::string_view kReflections = "reflectionWithExtraViewer", kWaterReflections = "nhoodWaterReflection";
constexpr std::string_view kWaitForScreen = "deviceVsynch", kSimInBackground = "simInBackground";
constexpr std::string_view kLandAround = "lotSkirtSizeIncrease", kLotImposters = "enableLotImpostersInLot",
                           kHoodObjects = "enableNeighborhoodOccupantsInLot";

} // namespace

bool Game::sharedOption(std::string_view property, bool chosen) {
    const auto [known, first] = panelChoices_.try_emplace(std::string(property), chosen);
    if (first ? !cheats_.isSet(property) : known->second != chosen) {
        known->second = chosen;
        cheats_.set(property, chosen);
    }
    return cheats_.get(property);
}

int Game::sharedNumber(std::string_view property, int chosen, int least, int most) {
    const auto [known, first] = panelNumbers_.try_emplace(std::string(property), chosen);
    if (first ? !cheats_.isSet(property) : known->second != chosen) {
        known->second = chosen;
        cheats_.setValue(property, static_cast<std::uint32_t>(std::max(chosen, 0)));
    }
    const auto value = cheats_.value(property);
    const double number = value ? std::visit([](auto v) { return static_cast<double>(v); }, *value) : chosen;
    return std::isfinite(number) ? static_cast<int>(std::clamp<double>(number, least, most)) : chosen;
}

GameOptionsPanel::LotView Game::lotView(const GameOptionsPanel& panel) {
    auto view = panel.lotView();
    if (view.skirtMargin) {
        view.skirtMargin = sharedNumber(kLandAround, *view.skirtMargin, 1, GameOptionsPanel::kMaxSkirtMargin);
    }
    view.neighbors = sharedOption(kLotImposters, view.neighbors);
    view.decorations = sharedOption(kHoodObjects, view.decorations);
    view.realHouses = view.realHouses && view.neighbors;
    if (view.realHouses) {
        view.fadeSquared = 0;
    }
    return view;
}

void Game::applyTypedOptions() {
    simInBackground_ = sharedOption(kSimInBackground, lotUi_.gameOptions().flag(std::string(kSimInBackground), false));
    renderer_.setReflections(cheats_.get(kReflections));
    renderer_.setWaterReflections(cheats_.get(kWaterReflections));
    if (cheats_.get(kWaitForScreen) != waitForScreen_) {
        applyFrameLimit();
    }
    const auto typed = [this] { return std::array{cheats_.value(kLandAround), cheats_.value(kLotImposters), cheats_.value(kHoodObjects)}; };
    if (inLot_ && typed() != typedLotView_) {
        applyLotViewOptions();
        applyNeighborHouses();
        renderer_.show(lotShown());
        typedLotView_ = typed();
    }
}

// The keep-these-settings box counts down wherever it is open, and may put the settings back. A
// held press on a list's scroll bar repeats.
void Game::tickGraphicsOptions(std::uint64_t ms) {
    auto& lot = lotUi_.graphicsOptions();
    auto& hood = hoodUi_.graphicsOptions();
    lot.tick(ms);
    hood.tick(ms);
    lotUi_.audioOptions().tick(ms);
    hoodUi_.audioOptions().tick(ms);
    lotUi_.credits().tick(ms);
    hoodUi_.credits().tick(ms);
    if (lot.takeChanged()) {
        hood.takeSettings(lot);
        applyGraphicsOptions();
        applyDisplayOptions();
    }
    if (hood.takeChanged()) {
        lot.takeSettings(hood);
        applyGraphicsOptions();
        applyDisplayOptions();
    }
}

// Puts the display choices in force to work, once after they change.
void Game::applyDisplayOptions() {
    auto& lot = lotUi_.graphicsOptions();
    auto& hood = hoodUi_.graphicsOptions();
    const bool lotChanged = lot.takeDisplayChanged(), hoodChanged = hood.takeDisplayChanged();
    if (!lotChanged && !hoodChanged) {
        return;
    }
    applyDisplay((lotChanged ? lot : hood).display());
}

void Game::applyDisplay(const app::GraphicsOptionsPanel::Display& display) {
    windowSize_.gameSized(ts2::platform::ticksNs());
    const bool wasFullscreen = ts2::platform::firstWindowFullscreen();
    ts2::platform::setFirstWindowFullscreen(display.fullscreen);
    // Resizing also centres the window and ends its being maximized.
    if (!display.fullscreen && (wasFullscreen || display.width != width_ || display.height != height_)) {
        ts2::platform::resizeFirstWindow(display.width, display.height);
    }
    // A new UI Size lays the UI out again even when the window keeps its size.
    // A new Water shows on the open lot's ponds from the next lot built: building the open lot again
    // from its file would undo what happened on it since it opened. The sea and the neighborhood are
    // put to work at once.
    const bool ponds = display.realisticWater || options_.poolStylePonds;
    const bool sea = display.realisticWater || options_.poolStyleSea;
    if (ponds != realisticPonds_ || sea != realisticSea_) {
        realisticPonds_ = ponds;
        realisticSea_ = sea;
        applySeaWater();
    }
    // Skies read from now on, such as the next time of day's, take the Sky chosen.
    realisticSky_ = display.realisticSky;
    assets_.get()->setRealisticSky(realisticSky_);
    const bool newUiSize = display.uiScale != uiPercent_;
    uiPercent_ = display.uiScale;
    takeWindowSize(newUiSize);
    frameLimit_ = display.frameLimit;
    backgroundRate_ = display.backgroundRate;
    applyFrameLimit();
    renderer_.setSmoothEdges(display.smoothEdges);
    renderer_.setAmbientOcclusion(ts2::content::kAmbientOcclusionStrengths[static_cast<std::size_t>(display.ambientOcclusion)]);
    renderer_.setAmbientOcclusionHalfSize(display.occlusionHalfSize);
    renderer_.setTerrainTiles(app::GraphicsOptionsPanel::terrainTiles(display.terrainDetail));
    renderer_.setDetailedTrees(display.detailedTrees);
    if (display.realisticShadows != realisticShadows_ || display.lampShadows != lampShadows_) {
        realisticShadows_ = display.realisticShadows;
        lampShadows_ = display.lampShadows;
        applyGraphicsOptions();
    }
}

// Picks how frames are paced under the Frame Rate chosen. Half, Third and a rate that divides the
// screen's (60 on a 120 Hz screen) wait for the screen and show each frame for the same number of
// refreshes. Where the system counts refreshes, each frame is held for its own (see showHeldFrame).
// Elsewhere the clock keeps the share, and a frame may stay up a refresh more or less. Any other rate
// is kept by the clock alone.
void Game::applyFrameLimit() {
    using Panel = app::GraphicsOptionsPanel;
    refreshRate_ = renderer_.screenRefreshRate();
    for (auto* panel : {&lotUi_.graphicsOptions(), &hoodUi_.graphicsOptions()}) {
        panel->setScreenRefreshRate(refreshRate_);
    }
    refreshesPerFrame_ = 0;
    clockRate_ = frameLimit_ > 0 ? frameLimit_ : 0;
    const int screenShare = frameLimit_ == Panel::kHalfScreen ? 2 : frameLimit_ == Panel::kThirdScreen ? 3 : 0;
    if (screenShare > 0) {
        refreshesPerFrame_ = refreshRate_ > 0 ? screenShare : 0;
        // A screen whose rate isn't known is taken as 60 Hz.
        clockRate_ = 60 / screenShare;
    } else if (frameLimit_ > 0 && refreshRate_ > 0) {
        // Screens run a little off their round rates, as 119.88 Hz for 120.
        const double ratio = refreshRate_ / frameLimit_;
        const long whole = std::lround(ratio);
        if (whole >= 1 && std::abs(ratio - static_cast<double>(whole)) < 0.02 * static_cast<double>(whole)) {
            refreshesPerFrame_ = static_cast<int>(whole);
        }
    }
    waitForScreen_ = sharedOption(kWaitForScreen, frameLimit_ == Panel::kWaitForScreen || refreshesPerFrame_ > 0);
    if (!waitForScreen_ && refreshesPerFrame_ > 0) {
        clockRate_ = std::max(1, static_cast<int>(std::lround(refreshRate_ / refreshesPerFrame_)));
        refreshesPerFrame_ = 0;
    }
    renderer_.setWaitForScreen(waitForScreen_);
    // The system's count must be this screen's. It isn't on a second screen of another rate.
    const auto counted = ts2::platform::screenRefreshes();
    heldFrames_ = refreshesPerFrame_ > 1 && renderer_.capabilities().keptFrames && counted &&
                  std::abs(counted->rate - refreshRate_) < 0.02 * refreshRate_;
    renderer_.setKeepFrames(heldFrames_);
    frameRefresh_ = 0;
}

bool Game::restInBackground() {
    if (backgroundRate_ <= 0 || !windowShown_ || !options_.shot.empty() || ts2::platform::firstWindowFocused()) {
        backgroundDueNs_ = 0;
        return false;
    }
    const std::uint64_t now = ts2::platform::ticksNs();
    const std::uint64_t period = 1'000'000'000ull / static_cast<std::uint64_t>(backgroundRate_);
    if (!ts2::platform::firstWindowUnseen() && now >= backgroundDueNs_) {
        // A frame drawn late doesn't make the next ones come sooner.
        backgroundDueNs_ = backgroundDueNs_ + period > now ? backgroundDueNs_ + period : now + period;
        return false;
    }
    // A window that can't be seen draws nothing, and the simulation still runs this often.
    if (backgroundDueNs_ <= now) {
        backgroundDueNs_ = now + period;
    }
    ts2::platform::waitForEvent(static_cast<int>(std::max<std::uint64_t>(1, (backgroundDueNs_ - now) / 1'000'000)));
    return true;
}

// Shows the frame drawn with drawKept for its share of refreshes. It goes out just after the refresh
// before the one it is due at, so each frame gets all its refreshes to be made in and lands on the
// same beat. False when the system stopped counting refreshes. The frame is then shown at once and
// the clock paces from here on.
bool Game::showHeldFrame() {
    const auto counted = ts2::platform::screenRefreshes();
    if (!counted) {
        (void)renderer_.showAgain();
        heldFrames_ = false;
        renderer_.setKeepFrames(false);
        return false;
    }
    const auto share = static_cast<std::uint64_t>(refreshesPerFrame_);
    const std::uint64_t began = frameRefresh_ != 0 ? frameRefresh_ : counted->count;
    // The system's count can read one behind just after a refresh, so the waits are counted here.
    std::uint64_t now = std::max(began, counted->count);
    // False when the system can't wait any more.
    const auto waitFor = [&](std::uint64_t refresh) {
        while (now < refresh) {
            if (!ts2::platform::waitForScreenRefresh()) {
                return false;
            }
            ++now;
        }
        return true;
    };
    const bool waited = waitFor(began + share - 1);
    (void)renderer_.showAgain();
    heldFrames_ = waited && waitFor(began + share);
    if (!heldFrames_) {
        renderer_.setKeepFrames(false);
    }
    frameRefresh_ = now;
    return true;
}

// The time a frame's motion is worked out for. A frame that waits for the screen stays up for whole
// refreshes, so the time since the last frame is rounded to whole refreshes and motion stays even.
// The clock is taken as it is in the background and while frames don't keep the screen's beat. The time
// never goes back, as a step back would read as a long frame.
std::uint64_t Game::frameTime(std::uint64_t clock) {
    // A gap this long is a pause, not a frame.
    constexpr std::uint64_t kLongestFrameNs = 250'000'000;
    constexpr double kFramesAveraged = 64;
    const std::uint64_t took = clock - std::min(clock, std::exchange(lastClock_, clock));
    const double refresh = refreshRate_ > 0 ? 1e9 / refreshRate_ : 0;
    if (took <= kLongestFrameNs && refresh > 0) {
        const double shown = static_cast<double>(took) / refresh;
        const double off = shown - std::round(shown);
        beatDrift_ += (off - beatDrift_) / kFramesAveraged;
        beatDistance_ += (std::abs(off) - beatDistance_) / kFramesAveraged;
    }
    if (clock <= lastFrame_) {
        return lastFrame_;
    }
    const bool waitsForScreen = waitForScreen_ && backgroundDueNs_ == 0;
    if (!waitsForScreen || refreshRate_ <= 0 || clock - lastFrame_ > kLongestFrameNs) {
        return clock;
    }
    // A frame limit just below the refresh rate is off to the same side each time. Uneven work averages out.
    constexpr double kMostDrift = 0.02, kMostDistance = 0.25;
    if (std::abs(beatDrift_) > kMostDrift || beatDistance_ > kMostDistance) {
        return clock;
    }
    const double refreshes = std::max(1.0, std::round(static_cast<double>(clock - lastFrame_) / refresh));
    return lastFrame_ + static_cast<std::uint64_t>(refreshes * refresh);
}

// Waits out what is left of the frame under a frame rate limit.
void Game::paceFrame() {
    if (frameLimit_ == app::GraphicsOptionsPanel::kWaitForScreen || frameLimit_ == app::GraphicsOptionsPanel::kNoLimit) {
        return;
    }
    // The window may have moved to a screen with another refresh rate.
    if (renderer_.screenRefreshRate() != refreshRate_) {
        applyFrameLimit();
    }
    if (heldFrames_ && showHeldFrame()) {
        frameDueNs_ = 0;
        return;
    }
    // A frame for every refresh is paced by the wait for the screen alone.
    const double rate = refreshesPerFrame_ > 1 ? refreshRate_ / refreshesPerFrame_ : refreshesPerFrame_ == 1 ? 0 : clockRate_;
    if (rate <= 0) {
        frameDueNs_ = 0;
        return;
    }
    const std::uint64_t now = ts2::platform::ticksNs();
    if (frameDueNs_ > now) {
        // The last millisecond is waited in a spin, as a sleep may overshoot it.
        const std::uint64_t left = frameDueNs_ - now;
        if (left > 2'000'000) {
            ts2::platform::delayMs(static_cast<std::uint32_t>(left / 1'000'000 - 1));
        }
        while (ts2::platform::ticksNs() < frameDueNs_) {
        }
    }
    frameDueNs_ = std::max(frameDueNs_, now) + static_cast<std::uint64_t>(1e9 / rate);
}

// Graphic Effects: which of an effect's versions play, and how many particles they try to stay under.
void Game::applyEffectOptions() {
    constexpr int kHighestLevel = 3, kMostParticles = 10000;
    const auto& graphics = lotUi_.graphicsOptions();
    for (auto* player : {lotEffectPlayer_.get(), hoodEffectPlayer_.get()}) {
        if (player) {
            player->setLevel(static_cast<std::uint16_t>(std::max(graphics.propNumber("EffectsQuality", "effectPriorityLevel", kHighestLevel), 0)));
            player->setParticleTarget(static_cast<std::uint32_t>(std::max(graphics.propNumber("EffectsQuality", "maxParticlesTarget", kMostParticles), 0)));
        }
    }
}

// The Graphics options in force, unless the command line turned a feature off.
void Game::applyGraphicsOptions() {
    const auto& graphics = lotUi_.graphicsOptions();
    applyEffectOptions();
    const int level = graphics.propNumber("ObjectDetail", "lodOverride", 0);
    const auto detailBefore = ts2::scene::modelDetail();
    ts2::scene::setModelDetail({static_cast<std::uint32_t>(std::max(level, 0)), level > 0 && graphics.propOn("ObjectDetail", "reduceBoneWeights")});
    if (lotLife_ && ts2::scene::modelDetail() != detailBefore) {
        lotLife_->showNewDetail();
        // The light is kept by a mesh's groups, which another level can have in another order.
        if (lotDaylight_) {
            lotDaylight_->lightAgain();
        }
    }
    objectHiding_ = graphics.propNumber("ObjectHiding", "renderInsideVisibleObjects", 0) != 0;
    renderer_.setBumpMapping(options_.bumpMapping);
    renderer_.setMaterialDetailBumps(graphics.propOn("MaterialDetail", "bumpMapping"));
    renderer_.setFloorAndWallNormalMapping(options_.wallBumps && graphics.propOn("LightingQuality", "floorAndWallNormalMapping"));
    renderer_.setSpecularHighlights(graphics.propOn("LightingQuality", "specHighlights"));
    renderer_.setSoftSkinLight(options_.softSkinLight);
    renderer_.setSnowShimmer(options_.snowShimmer);
    renderer_.setShadowOptions({graphics.propOn("Shadows", "simShadows"), graphics.propOn("Shadows", "objectShadows"), graphics.propOn("Shadows", "guob")});
    renderer_.setReflections(sharedOption(kReflections, graphics.propOn("Reflection", kReflections)));
    renderer_.setWaterReflections(sharedOption(kWaterReflections, graphics.propOn("Reflection", kWaterReflections)));
    const app::LotLightOptions light{graphics.propOn("Shadows", "heightMapShadows"), graphics.propOn("LightingQuality", "portalLighting"),
                                     realisticShadows_ && renderer_.capabilities().projectedShadows,
                                     lampShadows_ && renderer_.capabilities().projectedShadows && graphics.propOn("Shadows", "heightMapShadows")};
    if (light != lotLight_) {
        lotLight_ = light;
        app::setLotLightOptions(light);
        if (lotDaylight_) {
            lotDaylight_->lightAgain();
        }
    }
}

} // namespace app
