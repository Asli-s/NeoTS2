#include "game.hpp"
#include "floor_tool.hpp"
#include "game_shared.hpp"

#include "content/floor_edit.hpp"
#include "content/terrain_edit.hpp"
#include "sim/floor_support.hpp"
#include "sim/street_placement.hpp"

#include <SDL3/SDL_stdinc.h>

#include <cmath>
#include <string>

// What a driveway or garage door in the hand does to the lot. It turns to the road, a driveway levels the
// ground under it, a garage door brings its wall along and the ground makes room for a sunken hot tub on
// a deck. All of it goes back when the hand moves on, and stays, for one undo step, when the object is
// put down.
namespace app {

namespace {

constexpr float kFixed = 65536.0f;

ts2::sim::SnapTarget targetOf(const LotLife::HandSpot& spot) {
    return {static_cast<std::int32_t>(std::lround(spot.x * kFixed)), static_cast<std::int32_t>(std::lround(spot.y * kFixed)), spot.storey, spot.facing};
}

} // namespace

app::BuyHand::LotPlan Game::handPlan() {
    const auto held = [this](std::uint32_t object) {
        return lotLife_ && lotContent_ ? lotLife_->simulation().world().find(static_cast<std::int16_t>(object)) : nullptr;
    };
    BuyHand::LotPlan plan;
    plan.facing = [this, held](std::uint32_t object) -> std::optional<std::int16_t> {
        const auto* o = held(object);
        if (o == nullptr || !ts2::sim::facesRoad(*o)) {
            return std::nullopt;
        }
        const std::int32_t ground = ts2::content::groundGridLevel(*lotContent_);
        return ts2::sim::roadFacing(lotLife_->simulation().world(), [&](std::int32_t x, std::int32_t y) {
            const std::string floor = ts2::content::floorPatternAt(*lotContent_, ground, y, x, 0);
            return SDL_strncasecmp(floor.c_str(), "road_", 5) == 0 || SDL_strncasecmp(floor.c_str(), "sidewalk", 8) == 0;
        });
    };
    plan.pull = [this, held](std::uint32_t object, LotLife::HandSpot& spot) {
        const auto* o = held(object);
        if (o == nullptr) {
            return;
        }
        const auto from = targetOf(spot);
        const auto pulled = ts2::sim::pulledToRoad(lotLife_->simulation().world(), *o, from);
        if (pulled.x != from.x) {
            spot.x = static_cast<float>(pulled.x) / kFixed;
        }
        if (pulled.y != from.y) {
            spot.y = static_cast<float>(pulled.y) / kFixed;
        }
    };
    plan.show = [this](std::uint32_t object, const LotLife::HandSpot& spot) { return planHand(object, spot); };
    plan.refused = [this] { refuseHandPlan(); };
    plan.drop = [this] { dropHandPlan(); };
    plan.keep = [this] {
        const std::uint32_t id = keepWallPlan();
        supportChanged();
        lotShapeChanged();
        return id;
    };
    return plan;
}

// Draws the lot with the plan in it, or without it again, and lets the placement test see it.
void Game::handPlanShown(bool walls, bool ground) {
    if (walls) {
        wallsChanged();
    }
    if (ground) {
        groundChanged();
    }
    if ((walls || ground) && lotLife_) {
        takeLotHeights();
        lotLife_->simulation().lotPlanned(*lotContent_);
    }
}

bool Game::planHand(std::uint32_t object, const LotLife::HandSpot& spot) {
    const auto* o = lotLife_ ? lotLife_->simulation().world().find(static_cast<std::int16_t>(object)) : nullptr;
    const auto wall = o != nullptr ? ts2::sim::broughtWall(lotLife_->simulation().world(), *o, targetOf(spot)) : std::nullopt;
    const bool levels = o != nullptr && ts2::sim::levelsGround(*o);
    const auto tub = o != nullptr ? ts2::sim::raisedSunkenTub(lotLife_->simulation().world(), *o, targetOf(spot)) : std::nullopt;
    if (!lotContent_ || !lot_.lotWalls || !lot_.lightMaps || (!wall && !levels && !tub)) {
        dropHandPlan();
        return false;
    }
    startWallManager();
    // It must not stand in its own way.
    lotLife_->handLeaveLot(object);
    const bool wallsBefore = !wallPlanned_.empty(), groundBefore = !wallPlanGround_.empty();
    takeOutPlannedWalls();
    wallPlanGround_.toggle(*lotContent_);
    wallPlanGround_ = {};
    if (wall) {
        constexpr std::uint32_t kPlainWall = 1;
        // The wall tool's x and y are the lot's, the wall graph's the other way round.
        const WallTool::Corner start{static_cast<int>(wall->ay), static_cast<int>(wall->ax), wall->level + 1};
        std::vector<ts2::content::TerrainRefusal> refusals;
        (void)layWallPlan(WallTool::line(start, wall->by, wall->bx), start, kPlainWall, refusals);
    }
    if (levels) {
        auto edit = levelEdit(wallPlanGround_);
        for (const auto& tile : ts2::sim::tilesAt(lotLife_->simulation().world(), *o, targetOf(spot))) {
            const ts2::content::TerrainCorner t{tile.y, tile.x, tile.level - 1};
            for (const auto& c : {t, ts2::content::TerrainCorner{t.x + 1, t.y, t.level}, ts2::content::TerrainCorner{t.x, t.y + 1, t.level},
                                  ts2::content::TerrainCorner{t.x + 1, t.y + 1, t.level}}) {
                if (!edit.tileLocked(t) && edit.check(c, 0, ts2::content::TerrainEdit::kDrivewayFlags, nullptr)) {
                    edit.putCorner(c, 0);
                }
            }
        }
    }
    if (tub) {
        const auto support = floorSupport(*lotContent_, *assets_.get());
        const auto bounds = lotContent_->worldBounds.value_or(ts2::content::WorldBounds{});
        const std::int32_t ground = ts2::content::groundGridLevel(*lotContent_);
        auto edit = levelEdit(wallPlanGround_);
        edit.setFloorAllowed([&](const ts2::content::TerrainCorner& t) { return support.allowed(t.level + ground, t.x - bounds.minX, t.y - bounds.minY); });
        edit.sinkUnderTub({tub->y, tub->x, 0});
    }
    handPlanShown(wallsBefore || !wallPlanned_.empty(), groundBefore || !wallPlanGround_.empty());
    return wall || levels || !wallPlanGround_.empty();
}

void Game::refuseHandPlan() {
    if (!wallPlanned_.empty()) {
        takeOutPlannedWalls();
        handPlanShown(true, false);
    }
}

void Game::dropHandPlan() {
    if (!lotContent_ || (wallPlanned_.empty() && wallPlanGround_.empty())) {
        return;
    }
    const bool walls = !wallPlanned_.empty(), ground = !wallPlanGround_.empty();
    takeOutPlannedWalls();
    wallPlanGround_.toggle(*lotContent_);
    wallPlanGround_ = {};
    handPlanShown(walls, ground);
}

} // namespace app
