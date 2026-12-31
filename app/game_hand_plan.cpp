#include "game.hpp"
#include "floor_tool.hpp"
#include "game_shared.hpp"

#include "content/floor_edit.hpp"
#include "content/terrain_edit.hpp"
#include "sim/floor_support.hpp"
#include "sim/street_placement.hpp"

#include <SDL3/SDL_stdinc.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <string>
#include <utility>

// What an object in the hand does to the lot's ground, walls and floors. It goes back when the hand moves on,
// and stays as one undo step when the object is put down.
namespace app {

namespace {

constexpr float kFixed = 65536.0f;

ts2::sim::SnapTarget targetOf(const LotLife::HandSpot& spot) {
    return {static_cast<std::int32_t>(std::lround(spot.x * kFixed)), static_cast<std::int32_t>(std::lround(spot.y * kFixed)), spot.storey, spot.facing};
}

// Object data 8: the floor under the object goes, or a platform's floor comes with it.
constexpr std::size_t kFlagsField = 8;
constexpr std::uint16_t kOpensFloor = 0x1000, kBringsFloor = 0x2000, kChangesFloor = kOpensFloor | kBringsFloor;

bool hasFlag(const ts2::sim::SimObject* object, std::uint16_t bits) {
    return object != nullptr && (static_cast<std::uint16_t>(object->data[kFlagsField]) & bits) != 0;
}

std::array<ts2::content::TerrainCorner, 4> cornersOf(const ts2::content::TerrainCorner& t) {
    return {{t, {t.x + 1, t.y, t.level}, {t.x, t.y + 1, t.level}, {t.x + 1, t.y + 1, t.level}}};
}

ts2::content::TerrainCorner tileOf(const ts2::sim::PartSpot& part) {
    constexpr std::int32_t kTile = 65536;
    return {part.y / kTile, part.x / kTile, part.level - 1};
}

bool sameHeights(const std::vector<ts2::content::TerrainChanges::Height>& a, const std::vector<ts2::content::TerrainChanges::Height>& b) {
    return std::ranges::equal(a, b, [](const auto& p, const auto& q) { return p.corner == q.corner && p.after == q.after; });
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

// `last` are the floors of the plan it takes the place of.
void Game::handPlanShown(bool walls, bool ground, const HandFloors& last) {
    std::set<std::int32_t> levels;
    if (!(last == handFloors_)) {
        for (const auto* floors : {&last.after, &std::as_const(handFloors_).after}) {
            for (const auto& q : *floors) {
                levels.insert(q.level);
            }
        }
    }
    const bool raised = ground && (last.raised || handFloors_.raised);
    if (walls) {
        wallsChanged();
    } else if (raised) {
        redrawLotWalls();
    }
    if (raised) {
        redrawFloors();
    } else if (!levels.empty()) {
        redrawFloors(levels);
    }
    if (ground) {
        groundChanged();
    }
    if ((walls || ground || !levels.empty()) && lotLife_) {
        takeLotHeights();
        lotLife_->simulation().lotPlanned(*lotContent_);
    }
}

bool Game::planHand(std::uint32_t object, const LotLife::HandSpot& spot) {
    const auto* o = lotLife_ ? lotLife_->simulation().world().find(static_cast<std::int16_t>(object)) : nullptr;
    const auto parts = o != nullptr ? ts2::sim::partsAt(lotLife_->simulation().world(), *o, targetOf(spot)) : std::vector<ts2::sim::PartSpot>{};
    const auto anyPart = [&](const auto& test) {
        return std::ranges::any_of(parts, [&](const auto& p) { return test(lotLife_->simulation().world().find(p.id)); });
    };
    const bool floors = anyPart([](const auto* p) { return hasFlag(p, kChangesFloor); });
    const bool raises = anyPart([this](const auto* p) { return raisesStorey(p); });
    const auto wall = o != nullptr ? ts2::sim::broughtWall(lotLife_->simulation().world(), *o, targetOf(spot)) : std::nullopt;
    const bool levels = o != nullptr && ts2::sim::levelsGround(*o);
    const auto tub = o != nullptr ? ts2::sim::raisedSunkenTub(lotLife_->simulation().world(), *o, targetOf(spot)) : std::nullopt;
    if (!lotContent_ || !lot_.lotWalls || !lot_.lightMaps || (!wall && !levels && !tub && !floors && !raises)) {
        dropHandPlan();
        return false;
    }
    startWallManager();
    if (anyPart([](const auto* p) { return hasFlag(p, kBringsFloor); }) && (!gridSupport_ || liveColumns() != supportColumns_)) {
        supportChanged();
    }
    // It must not stand in its own way.
    if (wall || levels || tub || floors) {
        lotLife_->handLeaveLot(object);
    }
    const bool wallsBefore = !wallPlanned_.empty();
    const auto heightsBefore = wallPlanGround_.heights();
    takeOutPlannedWalls();
    wallPlanGround_.toggle(*lotContent_);
    wallPlanGround_ = {};
    const HandFloors last = std::exchange(handFloors_, {});
    ts2::content::setFloors(*lotContent_, last.before);
    if (wall) {
        constexpr std::uint32_t kPlainWall = 1;
        // The wall tool's x and y are the lot's, the wall graph's the other way round.
        const WallTool::Corner start{static_cast<int>(wall->ay), static_cast<int>(wall->ax), wall->level + 1};
        std::vector<ts2::content::TerrainRefusal> refusals;
        (void)layWallPlan(WallTool::line(start, wall->by, wall->bx), start, kPlainWall, refusals);
    }
    if (floors || raises) {
        planUnderParts(object, parts, floors);
    }
    if (levels) {
        auto edit = levelEdit(wallPlanGround_);
        for (const auto& tile : ts2::sim::tilesAt(lotLife_->simulation().world(), *o, targetOf(spot))) {
            const ts2::content::TerrainCorner t{tile.y, tile.x, tile.level - 1};
            for (const auto& c : cornersOf(t)) {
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
    handPlanShown(wallsBefore || !wallPlanned_.empty(), !sameHeights(heightsBefore, wallPlanGround_.heights()), last);
    return wall || levels || !wallPlanGround_.empty() || !handFloors_.before.empty();
}

bool Game::raisesStorey(const ts2::sim::SimObject* part) {
    constexpr int kColumn = 5, kType10 = 10;
    const int type = part != nullptr ? part->definition.field(ts2::objd::field::kType) : 0;
    return type == kType10 || (type == kColumn && !hasPostTrans(*part));
}

void Game::planUnderParts(std::uint32_t object, const std::vector<ts2::sim::PartSpot>& parts, bool floors) {
    const auto objects = floors ? floorObjects() : ts2::sim::FloorObjects{};
    const auto rules = floorRules(objects, gridSupport_ ? &*gridSupport_ : nullptr);
    auto edit = levelEdit(wallPlanGround_);
    for (const auto& part : parts) {
        const auto* o = lotLife_->simulation().world().find(part.id);
        if (hasFlag(o, kChangesFloor)) {
            planHandFloor(*o, part, rules);
        }
        if (raisesStorey(o)) {
            raiseOverColumn(object, part, edit);
        }
    }
}

void Game::planHandFloor(const ts2::sim::SimObject& part, const ts2::sim::PartSpot& spot, const ts2::sim::FloorRules& rules) {
    constexpr std::int32_t kFoundation = 0;
    const auto& platforms = assets_.get()->buildScripts().platformFloors;
    const auto plywood = platforms.find(kFoundation);
    const std::int32_t ground = ts2::content::groundGridLevel(*lotContent_);
    const auto bounds = lotContent_->worldBounds.value_or(ts2::content::WorldBounds{});
    const auto tile = tileOf(spot);
    const std::int32_t level = tile.level + ground;
    // Each half of a tile that a diagonal wall crosses is asked about by itself.
    const int diagonal = wallManager_->partingDiagonal(tile.x, tile.y, tile.level);
    const std::uint8_t half = diagonal == 0 ? ts2::sim::FloorTile::kWhole : diagonal == 1 ? std::uint8_t{0xC} : std::uint8_t{0x9};
    const auto otherHalf = static_cast<std::uint8_t>(ts2::sim::FloorTile::kWhole & ~half);
    for (const std::uint8_t quarters : {half, otherHalf}) {
        const ts2::sim::FloorTile under{level, tile.x - bounds.minX, tile.y - bounds.minY, quarters};
        if (quarters == 0) {
            continue;
        }
        if (hasFlag(&part, kOpensFloor) && wholeFloor(*lotContent_, under) && !floorTakeUpRefusal(rules, under)) {
            setHandFloor(under, {});
        }
        if (hasFlag(&part, kBringsFloor) && plywood != platforms.end() && level != ground && !wholeFloor(*lotContent_, under) &&
            !floorLayRefusal(rules, under)) {
            setHandFloor(under, plywood->second);
        }
    }
}

void Game::setHandFloor(const ts2::sim::FloorTile& tile, const std::string& pattern) {
    std::vector<ts2::content::FloorQuarter> quarters;
    for (int q = 0; q < 4; ++q) {
        if ((tile.quarters >> q & 1) != 0) {
            quarters.push_back({tile.level, tile.x, tile.y, q, pattern, 1});
        }
    }
    for (auto& was : ts2::content::setFloors(*lotContent_, quarters)) {
        auto now = was;
        now.pattern = pattern;
        now.turn = 1;
        const auto known = std::ranges::find_if(handFloors_.after, [&](const auto& q) {
            return q.level == was.level && q.x == was.x && q.y == was.y && q.quarter == was.quarter;
        });
        if (known != handFloors_.after.end()) {
            *known = std::move(now);
            continue;
        }
        handFloors_.after.push_back(std::move(now));
        handFloors_.before.push_back(std::move(was));
    }
}

void Game::raiseOverColumn(std::uint32_t object, const ts2::sim::PartSpot& spot, ts2::content::TerrainEdit& edit) {
    constexpr float kFullStorey = 3.0f, kSlack = 0.001f;
    for (const auto& c : cornersOf(tileOf(spot))) {
        const ts2::content::TerrainCorner above{c.x, c.y, c.level + 1};
        if (!edit.cornerOnLot(c) || !edit.cornerOnLot(above) || edit.height(above) - edit.height(c) + kSlack >= kFullStorey) {
            continue;
        }
        if (const auto* held = lotLife_->simulation().world().find(static_cast<std::int16_t>(object)); held != nullptr && held->tile) {
            lotLife_->handLeaveLot(object);
        }
        const float h = edit.height(c) + kFullStorey;
        if (edit.check(above, h, ts2::content::TerrainEdit::kWallFlags, nullptr)) {
            edit.putCorner(above, h);
            handFloors_.raised = true;
        }
    }
}

void Game::refuseHandPlan() {
    if (!wallPlanned_.empty()) {
        takeOutPlannedWalls();
        handPlanShown(true, false, handFloors_);
    }
}

void Game::dropHandPlan() {
    if (!lotContent_ || (wallPlanned_.empty() && wallPlanGround_.empty() && handFloors_.before.empty())) {
        return;
    }
    const bool walls = !wallPlanned_.empty(), ground = !wallPlanGround_.empty();
    takeOutPlannedWalls();
    wallPlanGround_.toggle(*lotContent_);
    wallPlanGround_ = {};
    const HandFloors last = std::exchange(handFloors_, {});
    ts2::content::setFloors(*lotContent_, last.before);
    handPlanShown(walls, ground, last);
}

} // namespace app
