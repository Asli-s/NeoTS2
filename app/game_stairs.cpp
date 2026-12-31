#include "game.hpp"
#include "placement_errors.hpp"
#include "platform/platform.hpp"
#include "scene/lot_parts.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>

namespace app {

namespace {

constexpr std::size_t kRegionCellSize = 16;  // four 32-bit region ids per tile
constexpr std::int32_t kStageRegion = 4;
constexpr std::array<std::int32_t, 2> kPoolRegions{3, 5};

// The floor and region grids' quarter for one of the stairs tool's edge bits. The grids run along the
// tool's y and x, so the tool's -x quarter is the grid's -y one.
std::size_t gridQuarter(std::uint8_t edge) {
    switch (edge) {
    case 1: return 3;
    case 2: return 2;
    case 4: return 1;
    default: return 0;
    }
}

} // namespace

ts2::content::StairWorld Game::stairWorld(ts2::content::TerrainEdit& edit) {
    using ts2::content::StairPoint;
    using ts2::content::StairTile;
    auto& lot = *lotContent_;
    const auto bounds = lot.worldBounds.value_or(ts2::content::WorldBounds{});
    ts2::content::StairWorld w;
    // The tool's x and y are the grids' and walls' y and x.
    const auto corner = [bounds](const StairTile& c) { return ts2::content::TerrainCorner{c.y + bounds.minX, c.x + bounds.minY, c.level}; };
    w.lowestLevel = bounds.minLevel;
    w.tileInLot = [bounds](const StairTile& t) {
        return t.x >= bounds.minY && t.x <= bounds.maxY && t.y >= bounds.minX && t.y <= bounds.maxX && t.level >= bounds.minLevel &&
               t.level <= bounds.maxLevel;
    };
    w.cornerInLot = [bounds](const StairTile& c) {
        return c.x >= bounds.minY && c.x <= bounds.maxY + 1 && c.y >= bounds.minX && c.y <= bounds.maxX + 1 && c.level >= bounds.minLevel &&
               c.level <= bounds.maxLevel;
    };
    w.hasFloor = [this, &lot](const StairTile& t) {
        if (t.level == 0) {
            return true;
        }
        const std::int32_t level = ts2::content::gridIndex(lot, t.level);
        for (int q = 0; q < 4; ++q) {
            if (ts2::content::floorPatternAt(lot, level, t.y, t.x, q).empty() || !app::floorSurfaceAt(lot, {level, t.y, t.x, q})) {
                return false;
            }
        }
        return true;
    };
    w.cornerHeight = [&edit, corner](const StairTile& c) { return edit.height(corner(c)); };
    // The floor's height at a point, from its storey's corners: blended between the tile's four (a
    // corner's own on whole numbers). Off the lot, the nearest corner of the lot's edge, and off the
    // storeys the grid has, a storey's height (3) from the next one.
    w.floorHeight = [w, bounds](const StairPoint& p) {
        const std::function<float(const StairPoint&)> at = [&](const StairPoint& q) -> float {
            if (q.level < bounds.minLevel) {
                return at({q.x, q.y, q.level + 1}) - kStorey;
            }
            if (q.level > bounds.maxLevel) {
                return at({q.x, q.y, q.level - 1}) + kStorey;
            }
            const StairTile t{static_cast<std::int32_t>(std::floor(q.x)), static_cast<std::int32_t>(std::floor(q.y)), q.level};
            if (!w.tileInLot(t)) {
                const StairTile c{std::clamp(t.x, bounds.minY, bounds.maxY + 1), std::clamp(t.y, bounds.minX, bounds.maxX + 1), t.level};
                return w.cornerInLot(c) ? w.cornerHeight(c) : 0.0f;
            }
            const float fx = q.x - static_cast<float>(t.x), fy = q.y - static_cast<float>(t.y);
            const float h00 = w.cornerHeight(t), h10 = w.cornerHeight({t.x + 1, t.y, t.level});
            const float h01 = w.cornerHeight({t.x, t.y + 1, t.level}), h11 = w.cornerHeight({t.x + 1, t.y + 1, t.level});
            const float low = h00 + (h10 - h00) * fx, high = h01 + (h11 - h01) * fx;
            return low + (high - low) * fy;
        };
        return at(p);
    };
    w.cornerWet = [this, &edit, bounds](std::int32_t x, std::int32_t y) {
        const auto water = lotContent_->flatGrids.find(ts2::content::kWaterHeightGridInstance);
        if (water == lotContent_->flatGrids.end()) {
            return false;
        }
        const auto level = water->second.f32(y, x);
        return level && edit.height({y + bounds.minX, x + bounds.minY, 0}) < *level;
    };
    const auto region = [&lot](const StairTile& t, std::size_t quarter) -> std::optional<std::int32_t> {
        const auto grid = lot.grids.find(ts2::content::kPlatformRegionGridInstance);
        const std::int32_t level = ts2::content::gridIndex(lot, t.level);
        if (grid == lot.grids.end() || grid->second.elementSize != kRegionCellSize || level < 0 || !grid->second.contains(level, t.y, t.x)) {
            return std::nullopt;
        }
        return static_cast<std::int32_t>(grid->second.u32(level, t.y, t.x, quarter));
    };
    w.stageQuarter = [region](const StairTile& t, std::uint8_t edge) { return region(t, gridQuarter(edge)) == kStageRegion; };
    w.stageTile = [region](const StairTile& t) {
        for (std::size_t q = 0; q < 4; ++q) {
            if (region(t, q) == kStageRegion) {
                return true;
            }
        }
        return false;
    };
    w.stageCorner = [region, w](const StairTile& c) {
        const std::array<std::pair<StairTile, std::array<std::uint8_t, 2>>, 4> around{{{{c.x - 1, c.y - 1, c.level}, {2, 4}},
                                                                                      {{c.x, c.y - 1, c.level}, {1, 2}},
                                                                                      {{c.x, c.y, c.level}, {1, 8}},
                                                                                      {{c.x - 1, c.y, c.level}, {4, 8}}}};
        for (const auto& [t, edges] : around) {
            if (!w.tileInLot(t)) {
                continue;
            }
            for (const std::uint8_t e : edges) {
                if (region(t, gridQuarter(e)) == kStageRegion) {
                    return true;
                }
            }
        }
        return false;
    };
    w.poolBelow = [region, w](const StairTile& t) {
        const StairTile below{t.x, t.y, t.level - 1};
        if (!w.tileInLot(below)) {
            return false;
        }
        const auto first = region(below, 0);
        for (std::size_t q = 1; q < 4; ++q) {
            if (region(below, q) != first) {
                return false;
            }
        }
        return first && std::find(kPoolRegions.begin(), kPoolRegions.end(), *first) != kPoolRegions.end();
    };
    w.pieceBlocked = [this](std::uint32_t guid, const StairTile& t, int facing) {
        return lotLife_->stairPieceBlocked(guid, static_cast<float>(t.x) + 0.5f, static_cast<float>(t.y) + 0.5f, t.level + 1,
                                           static_cast<std::int16_t>((facing + 4) % 8));
    };
    startWallManager();
    w.wallOn = [this](float ax, float ay, float bx, float by, std::int32_t level) {
        return wallManager_->has({ay, ax, by, bx, level});
    };
    w.roomWalls = [this]() {
        std::vector<ts2::content::StairWorld::Wall> walls;
        if (lotContent_->roomGraph) {
            const auto& graph = *lotContent_->roomGraph;
            for (const auto& wall : graph.walls) {
                const auto* a = graph.point(wall.from);
                const auto* b = graph.point(wall.to);
                // The room graph also holds a stage's edges with no wall on them, which stairs go over
                // onto the stage.
                const bool bareStageSide = a != nullptr && b != nullptr && wallManager_->stageSideOn({a->x, a->y, b->x, b->y, a->level}) &&
                                           !wallManager_->has({a->x, a->y, b->x, b->y, a->level});
                if (a != nullptr && b != nullptr && !bareStageSide) {
                    walls.push_back({a->y, a->x, b->y, b->x, a->level});
                }
            }
        }
        return walls;
    };
    w.cornerMay = [&edit, corner](const StairTile& c, float h) {
        return edit.check(corner(c), h, ts2::content::TerrainEdit::kWallFlags, nullptr);
    };
    w.setCorner = [&edit, corner](const StairTile& c, float h) { edit.putCorner(corner(c), h); };
    return w;
}

void Game::updateStairsTool(const std::optional<std::array<float, 3>>& ray) {
    using Tool = app::LotUi::Tool;
    if (!lotLife_ || !lotContent_ || buyTool_ != Tool::Stairs || lotUi_.mode() != app::LotUi::Mode::Build || !lotUi_.staircaseChoice()) {
        stairsHover_.reset();
        hideStairsPreview();
        return;
    }
    stairsRay_ = ray;
    stairsHover_.reset();
    if (!ray || freeCam_) {
        return;
    }
    // The point under the mouse as every Build tool finds it: on the floors, storey grids or ground the
    // ray meets first, so on a porch or foundation it is on its raised top.
    if (const auto floor = app::BuyHand::floorPoint(lot_, lotVisible_, lotPicker_, orbit_.camera().eye, *ray, lot_.groundLevel, lotContent_.get(), true)) {
        const auto at = lotLife_->routePoint(floor->point);
        stairsHover_ = ts2::content::StairPoint{at[0], at[1], floor->storey - 1};
    }
    // Picking the tool or moving the mouse starts a quarter second wait when none is running, and
    // later moves do not restart it. So while the mouse moves, the staircase a click would build is
    // shown four times a second. The camera moving starts no wait.
    constexpr auto kWait = std::chrono::milliseconds(250);
    const auto now = std::chrono::steady_clock::now();
    if (std::exchange(stairsMouseMoved_, false) && !stairsPreviewDue_) {
        stairsMovedAt_ = now;
        stairsPreviewDue_ = true;
    }
    if (stairsPreviewDue_ && !stairsHeld_ && now - stairsMovedAt_ >= kWait) {
        stairsPreviewDue_ = false;
        if (stairsHover_) {
            previewStairs(*stairsHover_);
        }
    }
}

std::optional<ts2::content::StairProduct> Game::stairProduct() {
    const auto choice = lotUi_.staircaseChoice();
    if (!choice) {
        return std::nullopt;
    }
    const auto& scripts = assets_.get()->buildScripts();
    const auto staircase = scripts.staircases.find(*choice);
    if (staircase == scripts.staircases.end()) {
        return std::nullopt;
    }
    const auto& s = staircase->second;
    ts2::content::StairProduct product{s.landing, s.placeholder, s.step, s.topStep, s.bottomStep, 0};
    product.stepPrice = buildFree() ? 0 : lotUi_.staircasePrice(*choice).value_or(0);
    return product;
}

void Game::hideStairsPreview() {
    if (lotLife_) {
        lotLife_->setToolMarkers({});
    }
    stairsLabels_.hide(screen_);
}

void Game::previewStairs(const ts2::content::StairPoint& p) {
    hideStairsPreview();
    const auto product = stairProduct();
    if (!product) {
        return;
    }
    const ts2::content::StairTile tile{static_cast<std::int32_t>(std::floor(p.x)), static_cast<std::int32_t>(std::floor(p.y)), p.level};
    ts2::content::TerrainChanges levelled;
    startWallManager();
    ts2::content::TerrainEdit edit(*lotContent_, *wallManager_, assets_.get()->buildScripts(),
                                   [this](std::int32_t x, std::int32_t y, std::int32_t level) { return terrainObjects(x, y, level); }, levelled,
                                   lotLife_->simulation().world().lotShape().beachSide);
    const auto world = stairWorld(edit);
    const float fx = p.x - static_cast<float>(tile.x), fy = p.y - static_cast<float>(tile.y);
    const std::uint8_t edge = ts2::content::pickStairEdge(world, tile, ts2::content::stairEdgeUnder(fx, fy), fx, fy);
    std::vector<ts2::content::StairError> errors;
    const auto bottom = ts2::content::findStairBottom(world, *product, tile, edge, true, errors);
    const bool ok = bottom && ts2::content::buildStairs(world, *product, tile, edge, false, *bottom, true, nullptr, errors);
    // The ground the preview would level goes back at once. Showing it levelled is not done yet.
    levelled.toggle(*lotContent_);
    lotLife_->dropStairTesters();
    const int facing = edge == 1 ? 2 : edge == 2 ? 0 : edge == 4 ? 6 : 4;
    const bool stage = world.stageTile(tile);
    // The models the game shows, each at its tile's middle and raised on a stage: the placement icon
    // at the top tile, red where no staircase goes, else green with the preview staircase there, and
    // the target icon at the end tile. The game turns a model by its facing (eighth turns from +y),
    // which is an object turned to direction facing + 4. The target icon is never turned.
    std::vector<LotLife::ToolMarker> markers;
    const auto marker = [&](const char* model, const ts2::content::StairTile& t, bool onStage, int turn) {
        markers.push_back({model, static_cast<float>(t.x) + 0.5f, static_cast<float>(t.y) + 0.5f, t.level + 1, onStage ? 0.75f : 0.0f,
                           static_cast<std::int16_t>((turn + 4) % 8)});
    };
    if (!ok) {
        marker("objectPlacementIconBad", tile, stage, facing);
        lotLife_->setToolMarkers(std::move(markers));
        stairsEndTile_.reset();
        return;
    }
    marker("objectPlacementIconGood", tile, stage, facing);
    marker("modularStairsPreview", tile, stage, facing);
    // The end tile: just past the foot of the run, towards the edge it goes down over.
    constexpr float kNudge = 0.251f;
    const ts2::content::StairTile end{static_cast<std::int32_t>(std::floor(bottom->x + (edge == 1 ? -kNudge : edge == 4 ? kNudge : 0.0f))),
                                      static_cast<std::int32_t>(std::floor(bottom->y + (edge == 8 ? -kNudge : edge == 2 ? kNudge : 0.0f))),
                                      bottom->level};
    if (!(end == tile)) {
        marker("modularStairsTargetIconGood", end, world.stageTile(end), 0);
    }
    lotLife_->setToolMarkers(std::move(markers));
    if (stairsEndTile_ != end && audio_) {
        (void)audio_->playUi("ui_build_stair_green");
    }
    stairsEndTile_ = end;
    // What the tool shows it costs: the steps from the top tile to the foot, whole tiles of them.
    const float d = std::max(std::abs(bottom->x - (static_cast<float>(tile.x) + 0.5f)), std::abs(bottom->y - (static_cast<float>(tile.y) + 0.5f)));
    const int steps = (static_cast<int>(std::nearbyint((d - 0.5f) * 4.0f)) + 3) / 4 * 4;
    const std::int32_t cost = product->stepPrice * steps;
    stairsLabels_.show(screen_, cost, !lotLife_->canPay(cost), std::string(), lotMouseUi_[0], lotMouseUi_[1]);
}

void Game::stairsButton(bool down) {
    // With Ctrl, a press and a release on the same staircase take it away.
    if (ts2::platform::ctrlHeld()) {
        std::optional<std::int32_t> under;
        if (stairsRay_ && lotLife_) {
            const auto eye = orbit_.camera().eye;
            if (const auto hit = lotPicker_.pick(lot_, lotVisible_, eye, *stairsRay_, &lotPose_); hit && hit->object != 0) {
                if (const auto* o = lotLife_->simulation().world().find(static_cast<std::int16_t>(hit->object)); o != nullptr && o->staircase >= 0) {
                    under = o->staircase;
                    stairsPressedObject_ = hit->object;
                }
            }
        }
        if (down) {
            hideStairsPreview();
            stairsPressedNumber_ = under;
            stairsHeld_ = true;
            return;
        }
        stairsHeld_ = false;
        if (const auto pressed = std::exchange(stairsPressedNumber_, std::nullopt); under && under == pressed) {
            (void)deleteStaircase(stairsPressedObject_, true);
        }
        return;
    }
    if (down) {
        hideStairsPreview();
        stairsPressedNumber_.reset();
        stairsHeld_ = stairsHover_.has_value();
        stairsPress_ = stairsHover_;
        return;
    }
    const bool held = std::exchange(stairsHeld_, false);
    const auto choice = lotUi_.staircaseChoice();
    if (!held || !stairsPress_ || !choice || !lotLife_ || !lotContent_) {
        return;
    }
    const auto& scripts = assets_.get()->buildScripts();
    const auto chosen = stairProduct();
    if (!chosen) {
        return;
    }
    const auto& product = *chosen;
    // A click builds the staircase down from the tile pressed, over the edge the tool picks there.
    const auto& p = *stairsPress_;
    const ts2::content::StairTile tile{static_cast<std::int32_t>(std::floor(p.x)), static_cast<std::int32_t>(std::floor(p.y)), p.level};
    ts2::content::TerrainChanges levelled;
    startWallManager();
    ts2::content::TerrainEdit edit(*lotContent_, *wallManager_, scripts,
                                   [this](std::int32_t x, std::int32_t y, std::int32_t level) { return terrainObjects(x, y, level); }, levelled,
                                   lotLife_->simulation().world().lotShape().beachSide);
    const auto world = stairWorld(edit);
    const float fx = p.x - static_cast<float>(tile.x), fy = p.y - static_cast<float>(tile.y);
    const std::uint8_t edge = ts2::content::pickStairEdge(world, tile, ts2::content::stairEdgeUnder(fx, fy), fx, fy);
    std::vector<std::uint32_t> made, steps;
    std::int32_t cost = 0;
    const ts2::content::AddStairPiece add = [&](const ts2::content::StairPiece& piece) {
        const auto id = lotLife_->addStairPiece({piece.guid, piece.at.x, piece.at.y, piece.at.level + 1,
                                                 static_cast<std::int16_t>((piece.facing + 4) % 8), piece.height,
                                                 static_cast<std::int16_t>(piece.price), piece.step, piece.wallFlags});
        if (!id) {
            return false;
        }
        made.push_back(*id);
        if (piece.step) {
            steps.push_back(*id);
            cost += piece.price;
        }
        return true;
    };
    // The funds are tested against the cost the tool shows for the run up to the mouse, whole tiles of
    // steps, which a click on the top tile makes nothing.
    const float d = std::max(std::abs(p.x - (static_cast<float>(tile.x) + 0.5f)), std::abs(p.y - (static_cast<float>(tile.y) + 0.5f)));
    const int shownSteps = (static_cast<int>(std::nearbyint((d - 0.5f) * 4.0f)) + 3) / 4 * 4;
    const bool affords = lotLife_->canPay(std::int64_t{product.stepPrice} * shownSteps);
    std::vector<ts2::content::StairError> errors;
    const bool built = affords && ts2::content::buildStairsDown(world, product, tile, edge, true, &add, errors);
    lotLife_->dropStairTesters();
    if (!built) {
        // The whole staircase is undone and the game says why.
        for (const std::uint32_t m : made) {
            lotLife_->handDrop(m);
        }
        levelled.toggle(*lotContent_);
        if (!errors.empty()) {
            constexpr std::uint32_t kUiText = 0x7FA7DC7C;  // string id, leakcheck: ok
            const auto& e = errors.front();
            const std::string text = app::placementErrorText(
                [&](std::uint32_t table, std::uint32_t line) { return screen_.data().text(kUiText, table << 16 | line); }, e.code, 0, 0);
            if (!text.empty()) {
                showWorldTip(text, lotLife_->scenePointAt(e.at.x, e.at.y, e.at.level + 1, lot_));
            }
        }
        if (audio_) {
            (void)audio_->playUi("ui_error");
        }
        return;
    }
    lotLife_->finishStaircase(made, steps);
    // A lot with no family and no Sim selected builds free.
    const std::int32_t charged = buildFree() ? 0 : cost;
    lotLife_->handPay(charged);
    if (!levelled.empty()) {
        stairsLevelled_ = true;
        wallsChanged();
    }
    const auto* first = made.empty() ? nullptr : lotLife_->simulation().world().find(static_cast<std::int16_t>(made.front()));
    BuiltStairs record = listedStairs(first != nullptr ? first->staircase : -1);
    record.pieces = made;
    record.levelled = std::move(levelled);
    stairsBuilt_.push_back(std::move(record));
    buyHand_.recordStairs(static_cast<std::uint32_t>(stairsBuilt_.size() - 1), charged);
    if (audio_) {
        (void)audio_->playUi("ui_build_stair_plop");
        // As every change the game keeps in its undo history, by what it cost.
        if (cost != 0) {
            (void)audio_->playUi(cost > 0 ? "ui_object_buy" : "ui_object_sell");
        }
    }
}

std::optional<LotLife::HandRefusal> Game::staircaseRefusal(std::int32_t number, const std::vector<std::uint32_t>& pieces) {
    std::vector<std::uint32_t> tested;
    for (const std::int16_t id : listedStairs(number).listed) {
        // A save's list can name objects that are gone, whose ids other objects may have now.
        if (const auto* o = lotLife_->simulation().world().find(id); o != nullptr && !o->removed && o->staircase == number) {
            tested.push_back(static_cast<std::uint32_t>(id));
        }
    }
    std::optional<LotLife::HandRefusal> lowest;
    for (const std::uint32_t piece : tested.empty() ? pieces : tested) {
        if (const int code = lotLife_->deleteRefusal(piece); code != 0 && (!lowest || code < lowest->code)) {
            lowest = LotLife::HandRefusal{code, piece};
        }
    }
    return lowest;
}

void Game::sayStaircaseStays(const LotLife::HandRefusal& refusal) {
    app::BuyHand::Paid refused;
    refused.what = app::BuyHand::Paid::What::Refused;
    refused.refusal = refusal.code;
    refused.refusedAt = refusal.at;
    // The landings have no model to point at.
    if (!lotLife_->handScenePoint(refusal.at, lot_)) {
        if (const auto at = lotLife_->handSpotOf(refusal.at)) {
            refused.spot = ts2::sim::LotSimulation::PlaceRefusal{static_cast<std::int16_t>(refusal.code), at->x, at->y, at->storey};
        }
    }
    refusedHand(refused);
}

bool Game::deleteStaircase(std::uint32_t object, bool stairsTool) {
    constexpr std::size_t kValueField = 0x29;
    const auto* piece = lotLife_ ? lotLife_->simulation().world().find(static_cast<std::int16_t>(object)) : nullptr;
    if (piece == nullptr || piece->staircase < 0) {
        return false;
    }
    // Every piece of the staircase, each multi-tile one by its lead. The game gives back what the steps
    // were bought for.
    const std::int32_t number = piece->staircase;
    const auto pieces = staircasePieces(number);
    std::int32_t refund = 0;
    for (const std::uint32_t p : pieces) {
        if (const auto* o = lotLife_->simulation().world().find(static_cast<std::int16_t>(p))) {
            refund += o->data[kValueField];
        }
    }
    if (const auto refusal = staircaseRefusal(number, pieces)) {
        if (!stairsTool) {
            sayStaircaseStays(*refusal);
        }
        return true;
    }
    const std::uint32_t taken = takeStaircase(number, pieces);
    const std::int32_t given = buildFree() ? 0 : refund;
    lotLife_->handPay(-given);
    buyHand_.recordStairs(taken, -given);
    if (audio_) {
        if (stairsTool) {
            (void)audio_->playUi("ui_build_stair_plop");
        }
        if (given != 0) {
            (void)audio_->playUi("ui_object_sell");
        }
    }
    return true;
}

std::vector<std::uint32_t> Game::staircasePieces(std::int32_t number) {
    std::vector<std::uint32_t> pieces;
    for (const std::int16_t id : lotLife_->simulation().world().idsIncludingRemoved(
             [&](const ts2::sim::SimObject& o) { return !o.removed && o.staircase == number; })) {
        if (const auto piece = static_cast<std::uint32_t>(id); lotLife_->handLead(piece) == piece) {
            pieces.push_back(piece);
        }
    }
    return pieces;
}

std::uint32_t Game::takeStaircase(std::int32_t number, const std::vector<std::uint32_t>& pieces) {
    for (const std::uint32_t piece : pieces) {
        (void)lotLife_->handKeep(piece, 0);
    }
    BuiltStairs record = listedStairs(number);
    record.pieces = pieces;
    record.removed = true;
    lotLife_->simulation().world().staircases.erase(number);
    stairsBuilt_.push_back(std::move(record));
    return static_cast<std::uint32_t>(stairsBuilt_.size() - 1);
}

Game::BuiltStairs Game::listedStairs(std::int32_t number) {
    BuiltStairs record;
    const auto& staircases = lotLife_->simulation().world().staircases;
    if (const auto entry = staircases.find(number); entry != staircases.end()) {
        record.number = number;
        record.listed = entry->second;
    }
    return record;
}

void Game::toggleStairs(std::uint32_t id, bool in) {
    if (!lotLife_ || !lotContent_ || id >= stairsBuilt_.size()) {
        return;
    }
    auto& built = stairsBuilt_[id];
    const bool standing = in != built.removed;
    for (const std::uint32_t piece : built.pieces) {
        (void)(standing ? lotLife_->handRestore(piece, 0) : lotLife_->handKeep(piece, 0));
    }
    if (built.number >= 0) {
        auto& staircases = lotLife_->simulation().world().staircases;
        if (standing) {
            staircases[built.number] = built.listed;
        } else {
            staircases.erase(built.number);
        }
    }
    if (!built.levelled.empty()) {
        built.levelled.toggle(*lotContent_);
        wallsChanged();
    }
}

} // namespace app
