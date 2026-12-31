#include "game.hpp"

#include "floor_tool.hpp"
#include "placement_errors.hpp"

#include "content/floor_edit.hpp"
#include "content/storeys.hpp"
#include "content/terrain_edit.hpp"
#include "diag/timing.hpp"
#include "platform/platform.hpp"
#include "scene/auto_roof.hpp"
#include "scene/lot_scene.hpp"
#include "scene/roof_plan.hpp"
#include "sim/placement_roofs.hpp"
#include "sim/world.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <memory>
#include <tuple>
#include <utility>

namespace app {

namespace {

using ts2::content::WallSegment;

constexpr float kStoreyHeight = 3.0f;
// What the household gets back for a roof it takes down.
constexpr float kSellBack = 0.8f;
constexpr std::uint32_t kMansard = 6, kSpire = 9;
constexpr int kRoofWallMode = 3;  // walls up with the roofs
// Placement errors (UI text table 0x89, see placement_errors.cpp).
constexpr int kTooHigh = 0x06, kOnGreenhouse = 0x0C, kCornersNotLevel = 0x0F, kTooLarge = 0x10, kCantAfford = 0x16, kNoSize = 0x7C, kOverPool = 0x1C,
              kOffLot = 0x7F, kObjectTooTall = 0x80;

bool sameEdge(const WallSegment& a, const WallSegment& b) {
    const auto is = [&](const WallSegment& c) { return a.ax == c.ax && a.ay == c.ay && a.bx == c.bx && a.by == c.by; };
    return a.level == b.level && (is(b) || is(b.reversed()));
}

} // namespace

void Game::showRoofMarker(const std::string& name) {
    if (!lotEffectPlayer_ || name == roofMarkerName_) {
        return;
    }
    if (roofMarker_) {
        roofMarker_->stop(true);
    }
    roofMarkerName_ = name;
    roofMarker_ = lotEffectPlayer_->create(name);
    if (roofMarker_) {
        roofMarker_->start(false);
    }
}

void Game::stopRoofTool() {
    if (roofMarker_) {
        roofMarker_->stop(true);
        roofMarker_.reset();
    }
    roofMarkerName_.clear();
    roofCorner_.reset();
    endRoofDrag();
}

void Game::updateToolView() {
    using Tool = app::LotUi::Tool;
    constexpr int kWallsUp = 2;
    std::optional<int> wanted;
    if (lotLife_ && lotContent_ && lotUi_.mode() == app::LotUi::Mode::Build) {
        if (buyTool_ == Tool::Roof || buyTool_ == Tool::RoofPattern || buyTool_ == Tool::AutoRoof) {
            wanted = kRoofWallMode;
        } else if (buyTool_ == Tool::Awning) {
            wanted = kWallsUp;
        }
    }
    if (toolView_ && toolView_->mode != wanted) {
        // Unless the player changed the view meanwhile.
        if (lotView_.wallMode() == toolView_->mode) {
            lotView_.setWallMode(toolView_->before);
        }
        toolView_.reset();
    }
    if (wanted && !toolView_) {
        toolView_ = ToolView{*wanted, lotView_.wallMode()};
        lotView_.setWallMode(*wanted);
    }
}

void Game::endRoofDrag() {
    roofStart_.reset();
    roofPlanned_.reset();
    dormerShown_.reset();
    showRoofPreview(std::nullopt);
    roofLabels_.hide(screen_);
    if (roofTipShown_) {
        hideWorldTip();
        roofTipShown_ = false;
    }
}

void Game::updateRoofTool(std::span<const std::uint8_t> shown, const std::optional<std::array<float, 3>>& ray) {
    updateToolView();
    if (!lotLife_ || !lotContent_ || buyTool_ != app::LotUi::Tool::Roof || lotUi_.mode() != app::LotUi::Mode::Build || !lotUi_.roofChoice()) {
        if (roofCorner_ || roofMarker_) {
            stopRoofTool();
        }
        return;
    }
    const auto choice = lotUi_.roofChoice();
    const bool dormer = dormerPicked();
    if (!dormer) {
        hideDormer();
    }
    // A dormer stays where the button went down.
    if (ray && !freeCam_ && !(dormer && roofStart_)) {
        roofRay_ = *ray;
        if (const auto floor = app::BuyHand::floorPoint(lot_, shown, lotPicker_, orbit_.camera().eye, *ray, lot_.groundLevel, lotContent_.get(), true)) {
            const auto at = lotLife_->routePoint(floor->point);
            // A drag keeps the storey it started on.
            roofCorner_ = PlatformCorner{static_cast<std::int32_t>(std::floor(at[0] + 0.5f)), static_cast<std::int32_t>(std::floor(at[1] + 0.5f)),
                                         roofStart_ ? roofStart_->level : floor->storey - 1};
            // A diagonal roof's drag ends where diagonals from its start can meet.
            if (const auto type = ts2::scene::roofTypeFor(lotUi_.roofChoice()->style, 0, 0);
                roofStart_ && type && ts2::scene::DiagonalRoof::hasType(*type)) {
                const auto reach = app::WallTool::diagonalEnd({roofStart_->x, roofStart_->y}, at[0], at[1]);
                roofCorner_->x = reach.x;
                roofCorner_->y = reach.y;
            }
        }
    }
    if (!roofCorner_) {
        return;
    }
    if (dormer) {
        updateDormer(*choice);
        return;
    }
    // Ctrl picks the demolish mode, and with Alt the mode for the individualRoofSlopeAngle cheat, whose
    // marker is the same. A drag keeps its mode until it ends.
    if (!roofStart_) {
        roofDemolish_ = ts2::platform::ctrlHeld();
        roofSlopes_ = roofDemolish_ && ts2::platform::altHeld();
    }
    showRoofMarker(std::string(roofDemolish_ ? "roofDrawDemolish" : "roofDrawCreate") + (roofStart_ ? "Active" : ""));
    if (roofMarker_) {
        roofMarker_->place(ts2::scene::EmitterPlace::at(roofScenePoint(*roofCorner_)));
    }
    if (!roofStart_ || roofDemolish_) {
        roofLabels_.hide(screen_);
        return;
    }
    if (roofPlanned_ != roofCorner_) {
        roofPlanned_ = roofCorner_;
        roofPlaceable_ = planRoof(false);
        showRoofPreview(roofPlan_);
    }
    if (roofPlaceable_) {
        roofLabels_.show(screen_, roofCost_, !lotLife_->canPay(roofCost_), {}, lotMouseUi_[0], lotMouseUi_[1]);
    } else {
        roofLabels_.hide(screen_);
    }
}

std::array<float, 3> Game::roofScenePoint(const PlatformCorner& corner) const {
    return lotLife_->scenePointAt(static_cast<float>(corner.x), static_cast<float>(corner.y), corner.level + 1, lot_);
}

void Game::showRoofError(int code, const std::array<float, 3>& at) {
    constexpr std::uint32_t kUiText = 0x7FA7DC7C;  // string id, leakcheck: ok
    const std::string text =
        app::placementErrorText([&](std::uint32_t table, std::uint32_t line) { return screen_.data().text(kUiText, table << 16 | line); }, code, 0, 0);
    if (!text.empty()) {
        showWorldTip(text, at);
        roofTipShown_ = true;
    }
}

ts2::content::TerrainEdit Game::roofTerrain(ts2::content::TerrainChanges& unused) {
    startWallManager();
    ts2::content::TerrainEdit edit(*lotContent_, *wallManager_, assets_.get()->buildScripts(),
                                   [this](std::int32_t x, std::int32_t y, std::int32_t l) { return terrainObjects(x, y, l); }, unused,
                                   lotLife_->simulation().world().lotShape().beachSide);
    const auto bounds = lotContent_->worldBounds.value_or(ts2::content::WorldBounds{});
    const auto support = std::make_shared<ts2::sim::FloorSupport>(app::floorSupport(*lotContent_, *assets_.get(), &lotLife_->simulation().world()));
    edit.setHeldUp([this, bounds, support](const ts2::content::TileQuarter& q) {
        return support->heldUp(ts2::content::gridIndex(*lotContent_, q.level), q.x - bounds.minX, q.y - bounds.minY, std::countr_zero(q.mask));
    });
    return edit;
}

bool Game::planRoof(bool release) {
    roofPlan_.reset();
    roofCost_ = 0;
    if (roofTipShown_) {
        hideWorldTip();
        roofTipShown_ = false;
    }
    const auto choice = lotUi_.roofChoice();
    if (!choice || !roofStart_ || !roofCorner_) {
        return false;
    }
    auto& lot = *lotContent_;
    const auto& start = *roofStart_;
    const auto& end = *roofCorner_;
    const auto refuse = [&](int code, const std::array<float, 3>& at) {
        showRoofError(code, at);
        return false;
    };
    // Roofs are kept in the wall graph's axes, the tool's y and x.
    ts2::roofs::Roof roof;
    roof.x0 = static_cast<float>(start.y);
    roof.y0 = static_cast<float>(start.x);
    roof.x1 = static_cast<float>(end.y);
    roof.y1 = static_cast<float>(end.x);
    roof.level0 = roof.level1 = start.level;
    const float dx = std::abs(roof.x1 - roof.x0), dy = std::abs(roof.y1 - roof.y0), area = dx * dy;
    const auto type = ts2::scene::roofTypeFor(choice->style, dx, dy);
    if (!type) {
        return false;
    }
    roof.type = *type;
    if (roof.type == kSpire) {
        // The game saves a spire from its low corner to its high one.
        std::tie(roof.x0, roof.x1) = std::pair(std::minmax({roof.x0, roof.x1}));
        std::tie(roof.y0, roof.y1) = std::pair(std::minmax({roof.y0, roof.y1}));
    }
    roof.slope = choice->slope.value_or(ts2::scene::kNewRoofSlope);
    roof.extra = choice->style;
    roof.pattern = roofPattern_;
    if (area >= ts2::scene::kMostRoofArea) {
        return refuse(kTooLarge, roofScenePoint(end));
    }
    ts2::content::TerrainChanges unused;
    const auto edit = roofTerrain(unused);
    const auto bounds = lot.worldBounds.value_or(ts2::content::WorldBounds{});
    const auto terrainCorner = [&](const PlatformCorner& c) { return ts2::content::TerrainCorner{c.y + bounds.minX, c.x + bounds.minY, c.level}; };
    for (const auto& c : {start, end}) {
        if (!edit.cornerClear(terrainCorner(c))) {
            return refuse(kOffLot, roofScenePoint(c));
        }
    }
    const ts2::scene::RoofHeights roofs(lot, assets_.get()->pagodaTuning());
    const auto shape = roofs.shape(roof);
    const bool diagonal = shape && shape->diagonal;
    if (diagonal && !std::ranges::all_of(shape->diagonal->walls, [&](const auto& c) {
            return edit.cornerClear({static_cast<std::int32_t>(c[0]) + bounds.minX, static_cast<std::int32_t>(c[1]) + bounds.minY, start.level});
        })) {
        return refuse(kOffLot, roofScenePoint(end));
    }
    if (shape && ts2::scene::overlapsGreenhouse(roof, *shape, roofs.all())) {
        return refuse(kOnGreenhouse, roofScenePoint(end));
    }
    if (diagonal && start == end) {
        return release ? refuse(kNoSize, roofScenePoint(start)) : false;
    }
    // BUGFIX: the original builds a diagonal roof with no width when the corners are on one diagonal,
    // though it shows none while dragging. It is refused here, as a straight one is.
    if (diagonal ? dx == dy : area < 1) {
        return false;
    }
    // BUGFIX: the original shows a round roof while dragging only when it is square, though it builds any.
    // Here every one shows.
    if (!shape || (release && !roofClearsObjects(*shape, roofs, edit))) {
        return false;
    }
    if (start.level < 0 || edit.poolBelow(terrainCorner(start))) {
        return refuse(kOverPool, roofScenePoint(start));
    }
    // Each open end without a wall must take one. The game never finds fault with a diagonal roof's, and
    // leaves out the walls that can't go.
    const auto rules = wallRules(*assets_.get(), assets_.get()->buildScripts(), ts2::scene::kAtticWallStyle);
    for (const auto& edge : diagonal ? std::vector<WallSegment>{} : openRoofEnds(*shape, roofs)) {
        std::vector<ts2::content::TerrainRefusal> reasons;
        if (!wallManager_->has(edge) && !edit.checkWall(edge, rules, reasons)) {
            return refuse(reasons.empty() ? 0 : reasons.front().code, lotLife_->scenePointAt(edge.ay, edge.ax, edge.level + 1, lot_));
        }
    }
    if (release) {
        if (edit.height(terrainCorner(start)) != edit.height(terrainCorner(end))) {
            return refuse(kCornersNotLevel, roofScenePoint(end));
        }
        // A flat top opens a storey of its own.
        if (roof.type == kMansard && roof.level0 > cheats_.highestLevel) {
            return refuse(kTooHigh, roofScenePoint(start));
        }
    }
    // The attic walls have no price of their own.
    if (!buildFree()) {
        roofCost_ = static_cast<std::int32_t>(area) * choice->price;
        if (roof.type == kMansard) {
            constexpr float kAround = 2 * ts2::scene::kMansardMargin;
            roofCost_ += static_cast<std::int32_t>((dx - kAround) * (dy - kAround)) * lotUi_.floorPrice(choice->floorPattern).value_or(0);
        }
    }
    roofPlan_ = roof;
    return true;
}

bool Game::roofClearsObjects(const ts2::scene::LotRoof& roof, const ts2::scene::RoofHeights& roofs, const ts2::content::TerrainEdit& edit) {
    constexpr std::size_t kHiddenField = 0x22, kPlacementField = 0x2A;
    const ts2::sim::PlacementRoofs room(*lotContent_);
    const auto bounds = lotContent_->worldBounds.value_or(ts2::content::WorldBounds{});
    std::optional<PlatformCorner> blocked;
    lotLife_->simulation().world().nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const ts2::sim::SimObject& o) {
        if (o.removed || !o.tile || o.tile->level - 1 != roof.level || o.data[kHiddenField] != 0 || o.data[kPlacementField] < 0) {
            return false;
        }
        // The simulation's tiles run the other way round from the wall graph.
        const float x = static_cast<float>(o.tile->y) + 0.5f, y = static_cast<float>(o.tile->x) + 0.5f;
        // Where a roof over it already leaves no room, another one changes nothing.
        if (!roof.overTile(o.tile->y, o.tile->x) || (roofs.covers(x, y, roof.level) && room.tooLow(x, y, roof.level))) {
            return false;
        }
        const float floor = edit.height({o.tile->y + bounds.minX, o.tile->x + bounds.minY, roof.level});
        if (floor + kStoreyHeight <= roof.heightFrom(x, y, roof.level)) {
            return false;
        }
        blocked = PlatformCorner{o.tile->x, o.tile->y, roof.level};
        return true;
    });
    if (blocked) {
        showRoofError(kObjectTooTall, roofScenePoint(*blocked));
    }
    return !blocked;
}

void Game::roofButton(bool down) {
    if (!lotLife_ || !lotContent_ || !roofCorner_) {
        return;
    }
    if (dormerPicked()) {
        dormerButton(down, *lotUi_.roofChoice());
        return;
    }
    const auto poof = [&](const PlatformCorner& at) {
        if (!lotEffectPlayer_) {
            return;
        }
        if (auto dust = lotEffectPlayer_->create("build_mode_tool_poof")) {
            dust->start(false);
            dust->place(ts2::scene::EmitterPlace::at(roofScenePoint(at)));
            wallPoofs_.push_back(std::move(dust));
        }
    };
    const auto sound = [&](const char* name) {
        if (audio_) {
            (void)audio_->playUi(name);
        }
    };
    if (down) {
        roofStart_ = roofCorner_;
        roofPlanned_.reset();
        if (!roofDemolish_) {
            poof(*roofStart_);
            sound("ui_build_roof_mdown");
        }
        return;
    }
    if (!roofStart_) {
        return;
    }
    const PlatformCorner start = *roofStart_;
    if (roofDemolish_) {
        endRoofDrag();
        poof(*roofCorner_);
        sound("ui_build_roof_mup");
        if (roofSlopes_) {
            slopeRoofAtMouse();
        } else {
            demolishRoofAtMouse();
        }
        return;
    }
    const bool placeable = planRoof(true);
    const auto roof = roofPlan_;
    // The reason for a refusal stays up after the drag ends.
    roofTipShown_ = false;
    endRoofDrag();
    if (!placeable || !roof) {
        return;
    }
    if (!lotLife_->canPay(roofCost_)) {
        showRoofError(kCantAfford, roofScenePoint(*roofCorner_));
        roofTipShown_ = false;
        return;
    }
    buildRoof(*roof, roofCost_, {});
    poof(start);
    sound("ui_build_roof_mup");
}

void Game::showRoofPreview(const std::optional<ts2::roofs::Roof>& roof) {
    if (!lotContent_ || (!roof && !roofPreviewShown_)) {
        return;
    }
    roofPreviewShown_ = roof.has_value();
    startRoofBuilder();
    if (roof) {
        ts2::scene::rebuildLotRoofs(*roofBuilder_, *lotContent_, &*roof);
    }
    uploadParts(app::putRebuiltRoofs(lot_, roofBuilder_->scene(), roofBuilder_->imageKeys(), sharedImages_, true));
    renderer_.show(lotShown());
}

void Game::startRoofBuilder() {
    // Kept for the lot, so the pattern's textures are read once.
    if (!roofBuilder_) {
        roofBuilder_ = std::make_unique<ts2::scene::SceneBuilder>(*assets_.get());
    }
    auto& built = roofBuilder_->scene();
    built.meshes.clear();
    built.instances.clear();
    roofBuilder_->forgetModels();
}

void Game::redrawLotRoofs() {
    ts2::diag::Timer timer("roofs: draw again");
    startRoofBuilder();
    ts2::scene::rebuildLotRoofs(*roofBuilder_, *lotContent_);
    uploadParts(app::putRebuiltRoofs(lot_, roofBuilder_->scene(), roofBuilder_->imageKeys(), sharedImages_, false));
    snow_.onRoofs.reset();
}

void Game::closeRoofEnds(const std::vector<WallSegment>& ends, RoofChange& change) {
    const auto& scripts = assets_.get()->buildScripts();
    const auto rules = wallRules(*assets_.get(), scripts, ts2::scene::kAtticWallStyle);
    const auto style = scripts.wallStyles.find(ts2::scene::kAtticWallStyle);
    const std::string pattern = style != scripts.wallStyles.end() ? style->second.defaultPattern : std::string();
    ts2::content::TerrainChanges unused;
    const auto edit = roofTerrain(unused);
    for (const auto& end : ends) {
        // An attic wall already there is made new.
        if (wallManager_->styleOn(end) == ts2::scene::kAtticWallStyle) {
            takeOutAtticWall(end, change);
        }
        std::vector<ts2::content::TerrainRefusal> reasons;
        if (edit.checkWall(end, rules, reasons) && wallManager_->add(ts2::scene::kAtticWallStyle, pattern, pattern, end)) {
            change.walls.push_back({{end, ts2::scene::kAtticWallStyle, pattern, pattern}, true});
        }
    }
}

void Game::takeOutAtticWall(const WallSegment& edge, RoofChange& change) {
    const auto kept = wallManager_->keptOn(edge);
    if (kept && wallManager_->remove(kept->segment)) {
        change.walls.push_back({{kept->segment, kept->style, kept->left, kept->right}, false});
    }
}

void Game::openStoreyForRoof(std::int32_t level) {
    if (ts2::content::openStoreysTo(*lotContent_, level, cheats_.highestLevel + 1)) {
        startWallManager();
        wallManager_->setHighestLevel(lotContent_->worldBounds->maxLevel);
        floorSupport_.reset();
        gridSupport_.reset();
        takeLotHeights();
    }
    const int top = lotView_.ground + level;
    lotView_.top = std::max(lotView_.top, top);
    if (lotView_.view.level < top) {
        lotView_.changeLevel(top - lotView_.view.level, orbit_);
    }
}

void Game::buildRoof(ts2::roofs::Roof roof, std::int32_t cost, RoofChange change) {
    auto& lot = *lotContent_;
    startWallManager();
    stopFloorTool();
    if (roof.type == kMansard) {
        openStoreyForRoof(roof.level0 + 1);
    }
    change.before = lot.roofs;
    roof.id = ts2::scene::unusedRoofId(lot.roofs);
    lot.roofs.push_back(roof);
    const ts2::scene::RoofHeights roofs(lot, assets_.get()->pagodaTuning());
    const auto* shape = roofs.find(roof.id);
    if (shape == nullptr) {
        putRoofChange(change, false);
        roofsChanged();
        return;
    }
    closeRoofEnds(openRoofEnds(*shape, roofs), change);
    // The floor check reads the walls the lot keeps, so it sees the new ones.
    wallManager_->save();
    ts2::content::refreshRoomWalls(lot);
    if (roof.type == kMansard && shape->grid) {
        layFlatTop(*shape->grid, change);
    }
    change.after = lot.roofs;
    keepRoofChange(std::move(change), cost);
}

// The floor a mansard's flat top is laid with, empty when the scripts name none.
std::string Game::flatTopPattern() const {
    const auto& kinds = assets_.get()->buildScripts().roofKinds;
    const auto style = ts2::scene::roofStyleOf(kMansard);
    const auto kind = style ? kinds.find(*style) : kinds.end();
    return kind != kinds.end() ? kind->second.floorPattern : std::string();
}

void Game::layFlatTop(const ts2::scene::RoofGrid& roof, RoofChange& change) {
    auto& lot = *lotContent_;
    const std::string pattern = flatTopPattern();
    if (pattern.empty()) {
        return;
    }
    const auto objects = floorObjects();
    const auto rules = floorRules(objects, nullptr);
    const auto support = app::floorSupport(lot, *assets_.get(), &lotLife_->simulation().world());
    const std::int32_t level = ts2::content::groundGridLevel(lot) + roof.level + 1;
    constexpr int kMargin = ts2::scene::kMansardMargin, kQuarters = 4;
    for (auto x = static_cast<std::int32_t>(roof.rectMinX) + kMargin; x < static_cast<std::int32_t>(roof.rectMaxX) - kMargin; ++x) {
        for (auto y = static_cast<std::int32_t>(roof.rectMinY) + kMargin; y < static_cast<std::int32_t>(roof.rectMaxY) - kMargin; ++y) {
            if (!support.allowed(level, x, y) || ts2::sim::floorObjectsBlock(rules, {level, x, y})) {
                continue;
            }
            for (int q = 0; q < kQuarters; ++q) {
                change.floorsAfter.push_back({level, x, y, q, pattern, 1});
            }
        }
    }
    change.floorsBefore = ts2::content::setFloors(lot, change.floorsAfter);
}

std::optional<std::array<float, 3>> Game::roofPointAtMouse(int& level) const {
    const auto eye = orbit_.camera().eye;
    const auto hit = lotPicker_.pickAmong(lot_, lotShown(), eye, roofRay_, [](const ts2::scene::Instance& part) {
        return part.part == ts2::scene::Part::Roof && !part.neighborHouse && !part.imposterLot;
    });
    if (!hit) {
        return std::nullopt;
    }
    std::array<float, 3> at{eye[0] + roofRay_[0] * hit->distance, eye[1] + roofRay_[1] * hit->distance, eye[2] + roofRay_[2] * hit->distance};
    const auto route = lotLife_->routePoint(at);
    lotPlace_.rigidInverse().apply(at.data(), true);
    // A roof is drawn with the storey under its eaves.
    level = lot_.instances[hit->instance].level + 1 - lotView_.ground;
    // The wall graph's x and y are the route position's y and x.
    return std::array<float, 3>{route[1], route[0], at[2]};
}

const ts2::scene::LotRoof* Game::roofAtMouse(const ts2::scene::RoofHeights& roofs, std::array<float, 3>& point) const {
    int level = 0;
    const auto hit = roofPointAtMouse(level);
    if (!hit) {
        return nullptr;
    }
    point = *hit;
    const ts2::scene::LotRoof* picked = nullptr;
    const auto off = [&](const ts2::scene::LotRoof& r) { return std::abs(r.heightFrom(point[0], point[1], r.level) - point[2]); };
    for (const auto& r : roofs.all()) {
        if (r.level == level && r.inGrid(point[0], point[1]) && (picked == nullptr || off(r) < off(*picked))) {
            picked = &r;
        }
    }
    return picked;
}

void Game::setRoofPattern(std::uint32_t pattern) {
    if (!lotLife_ || !lotContent_ ||
        (pattern == roofPattern_ && std::ranges::all_of(lotContent_->roofs, [&](const auto& r) { return r.pattern == pattern; }))) {
        return;
    }
    startWallManager();
    stopFloorTool();
    RoofChange change;
    change.before = lotContent_->roofs;
    change.pattern = {roofPattern_, pattern};
    roofPattern_ = pattern;
    for (auto& roof : lotContent_->roofs) {
        roof.pattern = pattern;
    }
    change.after = lotContent_->roofs;
    // The game asks nothing for a pattern, whatever the catalog says, nor for an angle.
    keepRoofChange(std::move(change), 0);
}

void Game::updateRoofAngleTool(const std::optional<std::array<float, 3>>& ray) {
    if (buyTool_ != app::LotUi::Tool::RoofAngle || lotUi_.mode() != app::LotUi::Mode::Build) {
        roofAnglePressed_ = false;
    } else if (ray && !freeCam_) {
        roofRay_ = *ray;
    }
}

void Game::roofAngleButton(bool down) {
    const bool pressed = std::exchange(roofAnglePressed_, down);
    if (down) {
        hideWorldTip();
        return;
    }
    if (!pressed || !lotLife_ || !lotContent_) {
        return;
    }
    auto& lot = *lotContent_;
    const ts2::scene::RoofHeights roofs(lot, assets_.get()->pagodaTuning());
    std::array<float, 3> point{};
    const auto* picked = roofAtMouse(roofs, point);
    const auto roof = picked != nullptr ? std::ranges::find(lot.roofs, picked->id, &ts2::roofs::Roof::id) : lot.roofs.end();
    if (roof == lot.roofs.end()) {
        return;
    }
    const int angle = lotUi_.roofAngle();
    if (const auto refusal = ts2::scene::roofAngleRefusal(roof->type, angle)) {
        constexpr std::uint32_t kBuildText = 0x7F606C7A, kAngleTexts = 0xCD0;  // string ids, leakcheck: ok
        std::string text = screen_.data().text(kBuildText, kAngleTexts << 16 | refusal->line);
        if (const auto at = text.find("%i"); at != std::string::npos) {
            text.replace(at, 2, std::to_string(refusal->limit));
        }
        if (!text.empty()) {
            auto shown = lotLife_->scenePointAt(point[1], point[0], picked->level + 1, lot_);
            // The height is the lot's own, as `point` has it.
            lotPlace_.rigidInverse().apply(shown.data(), true);
            shown[2] = point[2];
            lotPlace_.apply(shown.data(), true);
            showWorldTip(text, shown);
        }
        return;
    }
    startWallManager();
    stopFloorTool();
    RoofChange change;
    change.before = lot.roofs;
    roof->slope = ts2::scene::slopeForAngle(roof->type, static_cast<float>(angle));
    change.after = lot.roofs;
    keepRoofChange(std::move(change), 0);
}

void Game::demolishRoofAtMouse() {
    auto& lot = *lotContent_;
    startWallManager();
    stopFloorTool();
    const auto& tuning = assets_.get()->pagodaTuning();
    const ts2::scene::RoofHeights roofs(lot, tuning);
    std::array<float, 3> point{};
    const ts2::scene::LotRoof* picked = roofAtMouse(roofs, point);
    if (picked == nullptr) {
        return;
    }
    const float x = point[0], y = point[1];
    const int level = picked->level;
    // Every roof as high as that one there goes with it, on its storey and the ones beside it.
    const float height = picked->heightFrom(x, y, level);
    const std::optional<std::uint32_t> round = picked->round ? std::optional(picked->id) : std::nullopt;
    RoofChange change;
    change.before = lot.roofs;
    std::int32_t refund = 0;
    for (int l = level - 1; l <= level + 1; ++l) {
        // A round roof goes alone.
        const auto ids = !round ? roofs.at(x, y, l, height) : l == level ? std::vector{*round} : std::vector<std::uint32_t>{};
        if (const auto refusal = takeOutRoofs(roofs, ids, change, refund)) {
            showRoofError(*refusal, lotLife_->scenePointAt(y, x, l + 1, lot_));
            roofTipShown_ = false;
        }
    }
    if (lot.roofs.size() == change.before.size()) {
        return;
    }
    // The roofs left get attic walls where the ones gone had covered their open ends or shared a wall.
    const ts2::scene::RoofHeights left(lot, tuning);
    std::vector<WallSegment> open;
    for (const auto& r : left.all()) {
        const auto were = ts2::scene::openRoofEnds(*roofs.find(r.id), roofs);
        for (const auto& end : ts2::scene::openRoofEnds(r, left)) {
            const auto same = [&](const WallSegment& other) { return sameEdge(other, end); };
            const bool uncovered = std::ranges::none_of(were, same);
            const bool takenOut = std::ranges::any_of(change.walls, [&](const auto& w) { return same(w.wall.segment); });
            if ((uncovered || takenOut) && std::ranges::none_of(open, same)) {
                open.push_back(end);
            }
        }
    }
    closeRoofEnds(open, change);
    change.after = lot.roofs;
    keepRoofChange(std::move(change), buildFree() ? 0 : -refund);
}

std::optional<int> Game::takeOutRoofs(const ts2::scene::RoofHeights& roofs, const std::vector<std::uint32_t>& ids, RoofChange& change, std::int32_t& refund) {
    std::vector<WallSegment> walls;
    std::vector<std::uint32_t> hung;
    for (const std::uint32_t id : ids) {
        const auto* roof = roofs.find(id);
        if (roof == nullptr) {
            continue;
        }
        for (const auto& end : ts2::scene::roofEnds(*roof)) {
            if (wallManager_->styleOn(end) != ts2::scene::kAtticWallStyle ||
                std::ranges::any_of(walls, [&](const auto& w) { return sameEdge(w, end); })) {
                continue;
            }
            walls.push_back(end);
            if (const auto why = demolishRefusals(end, hung); !why.empty()) {
                return why.front();
            }
        }
    }
    for (const auto& wall : walls) {
        takeOutAtticWall(wall, change);
    }
    for (const std::uint32_t object : hung) {
        if (std::ranges::none_of(change.sold, [&](const auto& done) { return done.first == object; })) {
            if (const auto value = sellWithWall(object)) {
                change.sold.push_back({object, *value});
                refund += *value;
            }
        }
    }
    std::erase_if(lotContent_->roofs, [&](const auto& r) {
        if (std::ranges::find(ids, r.id) == ids.end()) {
            return false;
        }
        // A broken lot's roof can be of any size, and gives nothing back.
        if (const auto style = ts2::scene::roofStyleOf(r.type); style && ts2::scene::sensibleRoof(r)) {
            const auto tile = static_cast<std::int32_t>(static_cast<float>(lotUi_.roofPrice(*style)) * kSellBack);
            const std::int64_t sum = std::int64_t{refund} + ts2::scene::roofCost(r, tile);
            refund = static_cast<std::int32_t>(std::min<std::int64_t>(sum, std::numeric_limits<std::int32_t>::max()));
        }
        return true;
    });
    return std::nullopt;
}

void Game::buildAutoRoof(std::uint32_t kind, bool keep) {
    if (!lotLife_ || !lotContent_) {
        return;
    }
    auto& lot = *lotContent_;
    startWallManager();
    stopFloorTool();
    RoofChange change;
    change.before = lot.roofs;
    std::int32_t refund = 0;
    if (kind == 0 || !keep) {
        clearRoofs(change, refund);
    }
    const std::size_t kept = lot.roofs.size();
    float floorPrice = 0;
    std::int64_t roofPrice = 0;
    const std::int32_t highest = kind != 0 && lot.worldBounds ? lot.worldBounds->maxLevel : 0;
    for (std::int32_t level = 1; level <= highest; ++level) {
        if (kind == static_cast<std::uint32_t>(ts2::scene::AutoRoof::Floor)) {
            floorPrice += floorStorey(level, change);
        } else {
            roofPrice += roofStorey(kind, level, change);
        }
    }
    change.after = lot.roofs;
    // The same roofs built again still cost what new ones do.
    if (change.after == change.before && lot.roofs.size() == kept && change.floorsAfter.empty()) {
        // Nothing was made: the attic walls taken out on the way go back with what hung on them.
        if (!change.walls.empty() || !change.sold.empty()) {
            putRoofChange(change, false);
            roofsChanged();
        }
        return;
    }
    const std::int64_t total = roofPrice + static_cast<std::int32_t>(floorPrice) - refund;
    const std::int32_t cost =
        buildFree() ? 0 : static_cast<std::int32_t>(std::min<std::int64_t>(total, std::numeric_limits<std::int32_t>::max()));
    if (cost > 0 && !lotLife_->canPay(cost)) {
        putRoofChange(change, false);
        roofsChanged();
        if (!change.floorsAfter.empty()) {
            const auto& tile = change.floorsAfter.front();
            showRoofError(kCantAfford, lotLife_->scenePointAt(static_cast<float>(tile.y) + 0.5f, static_cast<float>(tile.x) + 0.5f,
                                                              tile.level - ts2::content::groundGridLevel(lot) + 1, lot_));
            roofTipShown_ = false;
        } else if (change.after.size() > kept) {
            const auto& roof = change.after[kept];
            showRoofError(kCantAfford, lotLife_->scenePointAt((roof.y0 + roof.y1) / 2, (roof.x0 + roof.x1) / 2, roof.level0 + 1, lot_));
            roofTipShown_ = false;
        }
        return;
    }
    keepRoofChange(std::move(change), cost);
}

void Game::clearRoofs(RoofChange& change, std::int32_t& refund) {
    const auto& lot = *lotContent_;
    // Greenhouse roofs stay, by their roofs.txt ids.
    constexpr std::uint32_t kFirstGreenhouse = 23, kLastGreenhouse = 25;
    std::vector<std::uint32_t> ids;
    for (const auto& r : lot.roofs) {
        if (r.extra < kFirstGreenhouse || r.extra > kLastGreenhouse) {
            ids.push_back(r.id);
        }
    }
    (void)takeOutRoofs({lot, assets_.get()->pagodaTuning()}, ids, change, refund);
}

std::int64_t Game::roofStorey(std::uint32_t kind, std::int32_t level, RoofChange& change) {
    auto& lot = *lotContent_;
    const auto& tuning = assets_.get()->pagodaTuning();
    ts2::roofs::Roof roof;
    roof.level0 = roof.level1 = level;
    roof.slope = ts2::scene::kNewRoofSlope;
    roof.extra = kind;
    roof.pattern = roofPattern_;
    const auto rects = ts2::scene::autoRoofRects(ts2::scene::openTiles(lot, ts2::scene::RoofHeights(lot, tuning), level));
    const std::size_t first = lot.roofs.size();
    std::int64_t price = 0;
    for (const auto& rect : rects) {
        roof.id = ts2::scene::unusedRoofId(lot.roofs);
        roof.x0 = static_cast<float>(rect.x0);
        roof.y0 = static_cast<float>(rect.y0);
        roof.x1 = static_cast<float>(rect.x1);
        roof.y1 = static_cast<float>(rect.y1);
        roof.type = ts2::scene::autoRoofType(static_cast<ts2::scene::AutoRoof>(kind), rect);
        lot.roofs.push_back(roof);
        if (const auto style = ts2::scene::roofStyleOf(roof.type)) {
            price += ts2::scene::roofCost(roof, lotUi_.roofPrice(*style));
        }
    }
    if (rects.empty()) {
        return 0;
    }
    const ts2::scene::RoofHeights roofs(lot, tuning);
    for (std::size_t i = first; i < lot.roofs.size(); ++i) {
        if (const auto* shape = roofs.find(lot.roofs[i].id)) {
            closeRoofEnds(openRoofEnds(*shape, roofs), change);
        }
    }
    // The storey above is looked at with the new walls.
    wallManager_->save();
    ts2::content::refreshRoomWalls(lot);
    return price;
}

float Game::floorStorey(std::int32_t level, RoofChange& change) {
    auto& lot = *lotContent_;
    const std::string pattern = flatTopPattern();
    if (pattern.empty()) {
        return 0;
    }
    const auto objects = floorObjects();
    const auto rules = floorRules(objects, nullptr);
    const auto support = app::floorSupport(lot, *assets_.get(), &lotLife_->simulation().world());
    const std::int32_t gridLevel = ts2::content::groundGridLevel(lot) + level;
    std::vector<ts2::content::FloorQuarter> laid;
    for (const auto& tile : ts2::scene::openTiles(lot, ts2::scene::RoofHeights(lot, assets_.get()->pagodaTuning()), level)) {
        if (!support.allowed(gridLevel, tile.x, tile.y) || ts2::sim::floorObjectsBlock(rules, {gridLevel, tile.x, tile.y})) {
            continue;
        }
        constexpr int kQuarters = 4;
        for (int q = 0; q < kQuarters; ++q) {
            if ((tile.quarters >> q & 1) != 0) {
                laid.push_back({gridLevel, tile.x, tile.y, q, pattern, 1});
            }
        }
    }
    const float price = app::floorStrokeCost(lot, laid, app::FloorStroke::Lay, [&](const std::string& name) { return lotUi_.floorPrice(name); });
    const auto before = ts2::content::setFloors(lot, laid);
    change.floorsBefore.insert(change.floorsBefore.end(), before.begin(), before.end());
    change.floorsAfter.insert(change.floorsAfter.end(), laid.begin(), laid.end());
    return price;
}

void Game::keepRoofChange(RoofChange change, std::int32_t cost) {
    roofsBuilt_.push_back(std::move(change));
    buyHand_.recordRoofs(static_cast<std::uint32_t>(roofsBuilt_.size() - 1), cost);
    lotLife_->handPay(cost);
    if (cost != 0) {
        moneyText_.show(screen_, cost, lotMouseUi_[0], lotMouseUi_[1]);
        if (audio_) {
            (void)audio_->playUi(cost > 0 ? "ui_object_buy" : "ui_object_sell");
        }
    }
    roofsChanged();
}

void Game::toggleRoofs(std::uint32_t id, bool in) {
    if (!lotContent_ || id >= roofsBuilt_.size()) {
        return;
    }
    startWallManager();
    stopFloorTool();
    putRoofChange(roofsBuilt_[id], in);
    roofsChanged();
}

void Game::putRoofChange(const RoofChange& change, bool in) {
    lotContent_->roofs = in ? change.after : change.before;
    if (change.pattern) {
        roofPattern_ = in ? change.pattern->second : change.pattern->first;
    }
    ts2::content::setFloors(*lotContent_, in ? change.floorsAfter : change.floorsBefore);
    // An undo goes from the last wall changed to the first, a redo the other way.
    const auto turn = [&](const RoofChange::Wall& w) {
        if (w.added == in) {
            wallManager_->add(w.wall.style, w.wall.left, w.wall.right, w.wall.segment);
        } else {
            wallManager_->remove(w.wall.segment);
        }
    };
    if (in) {
        std::for_each(change.walls.begin(), change.walls.end(), turn);
    } else {
        std::for_each(change.walls.rbegin(), change.walls.rend(), turn);
    }
    for (const auto& [object, value] : change.sold) {
        if (in) {
            lotLife_->handKeep(object, 0);
        } else {
            lotLife_->handRestore(object, 0);
        }
    }
}

void Game::roofsChanged() {
    redrawLotRoofs();
    wallsChanged(true);
    supportChanged();
    lotShapeChanged();
}

} // namespace app
