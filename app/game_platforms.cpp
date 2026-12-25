#include "game.hpp"

#include "floor_tool.hpp"
#include "placement_errors.hpp"
#include "platform_area.hpp"

#include "content/floor_edit.hpp"
#include "content/round_pool_corner.hpp"
#include "content/terrain_edit.hpp"
#include "sim/floor_support.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <functional>
#include <limits>
#include <map>
#include <set>
#include <tuple>
#include <optional>
#include <utility>

namespace app {

namespace {

using PlatformKind = ts2::content::BuildScripts::Platform::Kind;
constexpr int kQuarters = 4;
constexpr std::int32_t kNoPlatform = -1;
constexpr std::size_t kRegionCellSize = 16;  // four 32-bit product ids per tile
// All four quarter bits of a tile.
constexpr std::uint8_t kWholeTile = 0x0F;

ts2::array3d::Array3D* regionGrid(ts2::content::Lot& lot) {
    const auto found = lot.grids.find(ts2::content::kPlatformRegionGridInstance);
    return found != lot.grids.end() && found->second.elementSize == kRegionCellSize ? &found->second : nullptr;
}

std::int32_t readRegion(const ts2::array3d::Array3D& grid, std::int32_t level, std::int32_t x, std::int32_t y, int quarter) {
    if (!grid.contains(level, x, y)) {
        return kNoPlatform;
    }
    std::int32_t v = kNoPlatform;
    std::memcpy(&v, grid.at(level, x, y).data() + static_cast<std::size_t>(quarter) * sizeof v, sizeof v);
    return v;
}

void writeRegion(ts2::array3d::Array3D& grid, std::int32_t level, std::int32_t x, std::int32_t y, int quarter, std::int32_t v) {
    if (grid.contains(level, x, y)) {
        std::memcpy(grid.at(level, x, y).data() + static_cast<std::size_t>(quarter) * sizeof v, &v, sizeof v);
    }
}

// The product the quarters in `mask` share, none (-1) when they differ, have none or are off the grid.
std::int32_t sharedRegion(const ts2::array3d::Array3D& grid, std::int32_t level, std::int32_t x, std::int32_t y, std::uint8_t mask) {
    std::optional<std::int32_t> shared;
    for (int q = 0; q < kQuarters; ++q) {
        if ((mask & (1u << q)) == 0) {
            continue;
        }
        const std::int32_t v = readRegion(grid, level, x, y, q);
        if (shared && *shared != v) {
            return kNoPlatform;
        }
        shared = v;
    }
    return shared.value_or(kNoPlatform);
}

// Opens the ground over a quarter (0) or closes it (1), and notes the change.
void setSurface(ts2::content::Lot& lot, std::int32_t level, std::int32_t x, std::int32_t y, int quarter, std::uint8_t v) {
    const auto grid = lot.grids.find(ts2::content::kSurfaceGridInstance);
    if (grid != lot.grids.end() && grid->second.elementSize == kQuarters && grid->second.contains(level, x, y)) {
        grid->second.at(level, x, y)[static_cast<std::size_t>(quarter)] = v;
    }
}

std::uint8_t surfaceAt(const ts2::content::Lot& lot, std::int32_t level, std::int32_t x, std::int32_t y, int quarter) {
    const auto grid = lot.grids.find(ts2::content::kSurfaceGridInstance);
    const bool there = grid != lot.grids.end() && grid->second.elementSize == kQuarters && grid->second.contains(level, x, y);
    return there ? grid->second.at(level, x, y)[static_cast<std::size_t>(quarter)] : std::uint8_t{1};
}

// Both pool products count as one platform when the game compares the sides of a wall.
std::int32_t sameKind(std::int32_t product) {
    constexpr std::int32_t kPool = 3, kOtherPool = 5;
    return product == kOtherPool ? kPool : product;
}

// A step along a platform's outline: its start corner and its direction, a unit step along x or y,
// with the platform on its left.
struct OutlineStep {
    std::int32_t x = 0, y = 0, dx = 0, dy = 0;
};

// The platform tile on the left of a step.
std::array<std::int32_t, 2> tileLeftOf(const OutlineStep& s) {
    const float mx = static_cast<float>(s.x) + 0.5f * static_cast<float>(s.dx - s.dy);
    const float my = static_cast<float>(s.y) + 0.5f * static_cast<float>(s.dy + s.dx);
    return {static_cast<std::int32_t>(std::floor(mx)), static_cast<std::int32_t>(std::floor(my))};
}

// Where the outline turns from `in` to `out`, the tile a column goes on: one step from the corner
// across the turn, on the platform's side. At an outside corner that is the corner tile, at an
// inside corner the tile beside the hole one row back.
std::array<std::int32_t, 2> cornerTile(const OutlineStep& in, const OutlineStep& out) {
    const float sx = static_cast<float>(in.dx + out.dx), sy = static_cast<float>(in.dy + out.dy);
    const float length = std::hypot(sx, sy);
    const float cx = static_cast<float>(out.x) - sy / length, cy = static_cast<float>(out.y) + sx / length;
    return {static_cast<std::int32_t>(std::floor(cx)), static_cast<std::int32_t>(std::floor(cy))};
}

// The closed outline of the platform tiles `inRegion` takes, starting at the step along `edge` on the
// side of tile (tx, ty). Empty when that tile has no outline there.
std::vector<OutlineStep> outlineFrom(const std::function<bool(std::int32_t, std::int32_t)>& inRegion, std::int32_t tx, std::int32_t ty,
                                     const ts2::content::WallSegment& edge) {
    // Every outline step of the platform, by its start corner.
    std::map<std::pair<std::int32_t, std::int32_t>, std::vector<OutlineStep>> steps;
    std::set<std::pair<std::int32_t, std::int32_t>> seen;
    std::vector<std::pair<std::int32_t, std::int32_t>> open{{tx, ty}};
    // A platform has at most the lot's tiles, so the flood stops at a lot's size.
    constexpr std::size_t kMostTiles = 256 * 256;
    while (!open.empty() && seen.size() < kMostTiles) {
        const auto [x, y] = open.back();
        open.pop_back();
        if (!inRegion(x, y) || !seen.insert({x, y}).second) {
            continue;
        }
        const auto add = [&](bool outside, OutlineStep s) {
            if (outside) {
                steps[{s.x, s.y}].push_back(s);
            }
        };
        add(!inRegion(x, y - 1), {x, y, 1, 0});
        add(!inRegion(x + 1, y), {x + 1, y, 0, 1});
        add(!inRegion(x, y + 1), {x + 1, y + 1, -1, 0});
        add(!inRegion(x - 1, y), {x, y + 1, 0, -1});
        open.insert(open.end(), {{x + 1, y}, {x - 1, y}, {x, y + 1}, {x, y - 1}});
    }
    // The first step lies along the edge.
    std::optional<OutlineStep> first;
    for (const auto& [corner, list] : steps) {
        for (const auto& s : list) {
            const float ax = static_cast<float>(s.x), ay = static_cast<float>(s.y);
            const float bx = ax + static_cast<float>(s.dx), by = ay + static_cast<float>(s.dy);
            if ((ax == edge.ax && ay == edge.ay && bx == edge.bx && by == edge.by) || (ax == edge.bx && ay == edge.by && bx == edge.ax && by == edge.ay)) {
                first = s;
            }
        }
    }
    std::vector<OutlineStep> outline;
    if (!first) {
        return outline;
    }
    // Where two outline steps leave one corner (tiles touching only there), the left turn is taken.
    OutlineStep at = *first;
    do {
        outline.push_back(at);
        const auto next = steps.find({at.x + at.dx, at.y + at.dy});
        if (next == steps.end() || next->second.empty()) {
            return {};
        }
        const auto turn = [&](const OutlineStep& s) { return s.dx == -at.dy && s.dy == at.dx ? 0 : s.dx == at.dx && s.dy == at.dy ? 1 : 2; };
        at = *std::min_element(next->second.begin(), next->second.end(), [&](const auto& a, const auto& b) { return turn(a) < turn(b); });
    } while ((at.x != first->x || at.y != first->y || at.dx != first->dx || at.dy != first->dy) && outline.size() <= kMostTiles * 4);
    return outline;
}

} // namespace

bool Game::smashPlatform(std::int32_t level, std::int32_t x, std::int32_t y) {
    auto* grid = lotContent_ ? regionGrid(*lotContent_) : nullptr;
    if (!lotLife_ || grid == nullptr) {
        return false;
    }
    const auto& scripts = assets_.get()->buildScripts();
    const std::int32_t ground = ts2::content::groundGridLevel(*lotContent_);
    const std::int32_t below = level - 1;
    // A foundation stands only on the ground storey, a deck on any, each a storey under its top. A
    // stage is on its own storey and is tested after them.
    const auto found = below >= ground ? scripts.platforms.find(sharedRegion(*grid, below, x, y, kWholeTile)) : scripts.platforms.end();
    const bool held = found != scripts.platforms.end() &&
                      ((found->second.kind == PlatformKind::Foundation && below == ground) || found->second.kind == PlatformKind::Deck);
    bool stage = false;
    for (int q = 0; q < kQuarters && !held && level >= ground; ++q) {
        const auto on = scripts.platforms.find(readRegion(*grid, level, x, y, q));
        stage = stage || (on != scripts.platforms.end() && on->second.kind == PlatformKind::Stage);
    }
    if (!held && !stage) {
        return false;
    }
    const std::int32_t storey = stage ? level - ground : below - ground;
    // A stage tile its check keeps stays without a message.
    if (stage && stageRemovalRefusal(storey, x, y, kWholeTile)) {
        return true;
    }
    // The platform tool's demolish of the one tile, which says why when refused.
    tellPlatformSmashed(demolishPlatform(PlatformArea::square(x, y, x + 1, y + 1), storey, stage ? PlatformKind::Stage : found->second.kind), x, y,
                        storey + 1);
    return true;
}

bool Game::smashPool(std::int32_t level, std::int32_t x, std::int32_t y, std::uint8_t mask) {
    auto* grid = lotContent_ ? regionGrid(*lotContent_) : nullptr;
    if (!lotLife_ || grid == nullptr) {
        return false;
    }
    const auto& platforms = assets_.get()->buildScripts().platforms;
    const std::int32_t storey = level - ts2::content::groundGridLevel(*lotContent_);
    const auto on = platforms.find(sharedRegion(*grid, level, x, y, mask));
    if (storey >= 0 || on == platforms.end() || on->second.kind != PlatformKind::Pool) {
        return false;
    }
    const auto round = ts2::content::curvedPoolOnTile(*lotContent_, x, y);
    auto refused = round ? roundCornerStays(*round) : poolTileRefusal(storey, x, y);
    const auto area = round ? PlatformArea::square(round->x - 1, round->y - 1, round->x + 1, round->y + 1) : PlatformArea::square(x, y, x + 1, y + 1);
    // Whatever keeps a side, the message is that the wall can't be taken out.
    constexpr int kSideStays = 0x83;
    if (!refused && demolishPlatform(area, storey, PlatformKind::Pool, round ? &*round : nullptr)) {
        refused = kSideStays;
    }
    tellPlatformSmashed(refused, x, y, 1);
    return true;
}

std::optional<int> Game::poolTileRefusal(int storey, std::int32_t x, std::int32_t y) {
    constexpr int kSimInTheWay = 0x2D, kPoolObjectInTheWay = 0x2E;
    constexpr std::int32_t kPoolSubsort = 0x40;
    for (const auto& o : terrainObjects(x, y, storey)) {
        if (o.sim) {
            return kSimInTheWay;
        }
        if (o.buildSubsort == kPoolSubsort) {
            return kPoolObjectInTheWay;
        }
    }
    return std::nullopt;
}

void Game::tellPlatformSmashed(std::optional<int> refused, std::int32_t x, std::int32_t y, int level) {
    if (refused) {
        constexpr std::uint32_t kUiText = 0x7FA7DC7C;  // string id, leakcheck: ok
        const std::string text = app::placementErrorText(
            [&](std::uint32_t table, std::uint32_t line) { return screen_.data().text(kUiText, table << 16 | line); }, *refused, 0, 0);
        if (!text.empty()) {
            showWorldTip(text, lotLife_->scenePointAt(static_cast<float>(y) + 0.5f, static_cast<float>(x) + 0.5f, level, lot_));
        }
        if (audio_) {
            (void)audio_->playUi("ui_error");
        }
        return;
    }
    if (audio_) {
        (void)audio_->playUi("ui_object_sell");
    }
}

std::optional<std::uint32_t> Game::columnOn(std::int32_t x, std::int32_t y, std::int32_t storey) {
    // A column is any object of OBJD type 5 standing on the tile.
    constexpr std::int32_t kColumnType = 5;
    std::optional<std::uint32_t> found;
    lotLife_->simulation().world().nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const ts2::sim::SimObject& o) {
        // The simulation's tiles run the other way round from the floor grid.
        if (o.removed || !o.tile || o.tile->y != x || o.tile->x != y || o.tile->level - 1 != storey ||
            o.definition.field(ts2::objd::field::kType) != kColumnType) {
            return false;
        }
        found = static_cast<std::uint32_t>(o.id);
        return true;
    });
    return found;
}

void Game::relayColumns(const std::vector<ts2::content::WallSegment>& edges, std::int32_t level, SmashedPlatform& smashed) {
    auto* grid = regionGrid(*lotContent_);
    const auto& scripts = assets_.get()->buildScripts();
    const std::int32_t storey = level - ts2::content::groundGridLevel(*lotContent_);
    std::set<std::tuple<std::int32_t, std::int32_t, std::int32_t, std::int32_t>> walked;
    for (const auto& edge : edges) {
        if (grid == nullptr || !wallManager_->has(edge)) {
            continue;
        }
        for (const auto& side : sidesOf(edge)) {
            const std::int32_t product = sharedRegion(*grid, level, side.x, side.y, kWholeTile);
            const auto found = scripts.platforms.find(product);
            // Only corner columns are done. No catalog deck fills its edges or inside with columns.
            if (found == scripts.platforms.end() || (found->second.supportLayout & ts2::content::BuildScripts::Platform::kCorners) == 0) {
                continue;
            }
            const auto inRegion = [&](std::int32_t tx, std::int32_t ty) { return sharedRegion(*grid, level, tx, ty, kWholeTile) == product; };
            const auto outline = outlineFrom(inRegion, side.x, side.y, edge);
            // An outline is walked once, from whichever of its edges reaches it first.
            if (outline.empty() || walked.contains({outline.front().x, outline.front().y, outline.front().dx, outline.front().dy})) {
                continue;
            }
            for (const auto& step : outline) {
                walked.insert({step.x, step.y, step.dx, step.dy});
            }
            // The columns on the outline's tiles go, then each corner tile gets one.
            std::vector<std::array<std::int32_t, 2>> along, corners;
            for (std::size_t i = 0; i < outline.size(); ++i) {
                const auto& e = outline[i];
                const auto& next = outline[(i + 1) % outline.size()];
                along.push_back(tileLeftOf(e));
                if (next.dx != e.dx || next.dy != e.dy) {
                    corners.push_back(cornerTile(e, next));
                }
            }
            for (const auto* list : {&along, &corners}) {
                for (const auto& [tx, ty] : *list) {
                    if (!inRegion(tx, ty)) {
                        continue;
                    }
                    // A deck's columns come and go with it for nothing.
                    if (const auto column = columnOn(tx, ty, storey)) {
                        if (const auto value = sellWithWall(*column)) {
                            smashed.sold.push_back({*column, *value});
                        }
                    }
                }
            }
            const std::uint32_t guid = storey > 0 && found->second.supportObjectUpper != 0 ? found->second.supportObjectUpper : found->second.supportObject;
            std::set<std::array<std::int32_t, 2>> placed;
            for (const auto& tile : corners) {
                if (!inRegion(tile[0], tile[1]) || !placed.insert(tile).second) {
                    continue;
                }
                const auto made = lotLife_->handCreate(guid);
                if (!made) {
                    continue;
                }
                // At the tile's centre, facing 0. The lot's route x and y are the floor grid's y and
                // x. A column that doesn't fit there is left out without a word.
                const LotLife::HandSpot spot{static_cast<float>(tile[1]) + 0.5f, static_cast<float>(tile[0]) + 0.5f, storey + 1, 0};
                lotLife_->handMove(*made, spot);
                if (!lotLife_->handFits(*made, spot)) {
                    lotLife_->handDrop(*made);
                    continue;
                }
                smashed.columns.push_back(*made);
                lotLife_->stretchPost(*made);
            }
        }
    }
}

bool Game::smashPlatformSide(const ts2::content::WallSegment& segment) {
    constexpr std::uint32_t kFoundationSide = 23, kDeckSide = 16, kPoolSide = 29;
    const auto style = wallManager_ ? wallManager_->styleOn(segment) : std::nullopt;
    const bool stageSide = wallManager_ && wallManager_->stageSideOn(segment);
    auto* grid = lotContent_ ? regionGrid(*lotContent_) : nullptr;
    if ((!stageSide && (!style || (*style != kFoundationSide && *style != kDeckSide && *style != kPoolSide))) || grid == nullptr) {
        return false;
    }
    // The side stands where a platform meets no platform, so one side has it.
    const auto& scripts = assets_.get()->buildScripts();
    const std::int32_t level = segment.level + ts2::content::groundGridLevel(*lotContent_);
    if (!stageSide && *style == kPoolSide) {
        const auto sides = sidesOf(segment);
        return std::any_of(sides.begin(), sides.end(), [&](const Side& side) { return smashPool(level, side.x, side.y, side.mask); });
    }
    for (const auto& side : sidesOf(segment)) {
        const auto found = scripts.platforms.find(sharedRegion(*grid, level, side.x, side.y, side.mask));
        if (found == scripts.platforms.end()) {
            continue;
        }
        const auto kind = found->second.kind;
        if (stageSide ? kind == PlatformKind::Stage : kind == PlatformKind::Foundation || kind == PlatformKind::Deck) {
            smashPlatform(stageSide ? level : level + 1, side.x, side.y);
            return true;
        }
    }
    return false;
}

void Game::togglePlatform(std::uint32_t id, bool in) {
    if (!lotContent_ || id >= platformsSmashed_.size()) {
        return;
    }
    auto* grid = regionGrid(*lotContent_);
    if (grid == nullptr) {
        return;
    }
    startWallManager();
    stopFloorTool();
    auto& smashed = platformsSmashed_[id];
    if (const auto& gone = in ? smashed.roundRemoved : smashed.roundAdded) {
        ts2::content::removeCurvedPool(*lotContent_, *gone);
    }
    if (const auto& back = in ? smashed.roundAdded : smashed.roundRemoved) {
        ts2::content::addCurvedPool(*lotContent_, *back);
    }
    // An undo goes from the last change to the first, a redo the other way.
    if (!in) {
        for (auto it = smashed.columns.rbegin(); it != smashed.columns.rend(); ++it) {
            lotLife_->handKeep(*it, 0);
        }
        smashed.heights.toggle(*lotContent_);
        for (auto it = smashed.stageSidesAdded.rbegin(); it != smashed.stageSidesAdded.rend(); ++it) {
            wallManager_->removeStageSide(it->segment);
        }
        for (auto it = smashed.stageSidesRemoved.rbegin(); it != smashed.stageSidesRemoved.rend(); ++it) {
            wallManager_->addStageSide(it->segment, it->left, it->right);
        }
        for (auto it = smashed.wallsAdded.rbegin(); it != smashed.wallsAdded.rend(); ++it) {
            wallManager_->remove(it->segment);
        }
        for (auto it = smashed.wallsRemoved.rbegin(); it != smashed.wallsRemoved.rend(); ++it) {
            wallManager_->add(it->style, it->left, it->right, it->segment);
        }
        for (const auto& [object, value] : smashed.sold) {
            lotLife_->handRestore(object, 0);
        }
        ts2::content::setFloors(*lotContent_, smashed.floorsBefore);
        for (const auto& s : smashed.surfaces) {
            setSurface(*lotContent_, s.level, s.x, s.y, s.quarter, s.before);
        }
        for (const auto& r : smashed.regions) {
            writeRegion(*grid, r.level, r.x, r.y, r.quarter, r.before);
        }
    } else {
        for (const auto& r : smashed.regions) {
            writeRegion(*grid, r.level, r.x, r.y, r.quarter, r.after);
        }
        for (const auto& s : smashed.surfaces) {
            setSurface(*lotContent_, s.level, s.x, s.y, s.quarter, s.after);
        }
        ts2::content::setFloors(*lotContent_, smashed.floorsAfter);
        for (const auto& [object, value] : smashed.sold) {
            lotLife_->handKeep(object, 0);
        }
        for (const auto& w : smashed.wallsRemoved) {
            wallManager_->remove(w.segment);
        }
        for (const auto& w : smashed.wallsAdded) {
            wallManager_->add(w.style, w.left, w.right, w.segment);
        }
        for (const auto& w : smashed.stageSidesRemoved) {
            wallManager_->removeStageSide(w.segment);
        }
        for (const auto& w : smashed.stageSidesAdded) {
            wallManager_->addStageSide(w.segment, w.left, w.right);
        }
        smashed.heights.toggle(*lotContent_);
        for (const std::uint32_t column : smashed.columns) {
            lotLife_->handRestore(column, 0);
        }
    }
    floorBlocked_.clear();
    wallsChanged();
    if (!smashed.surfaces.empty() || smashed.roundAdded || smashed.roundRemoved) {
        poolsChanged();
    }
    floorsChanged();
}

namespace {

// The walls on `storey` with both ends in the area or on its edge.
std::vector<ts2::content::WallSegment> wallsWithin(const ts2::content::WallManager& walls, const PlatformArea& area, std::int32_t storey) {
    const auto [x0, y0, x1, y1] = area.bounds();
    std::vector<ts2::content::WallSegment> within;
    for (std::int32_t cx = x0; cx <= x1; ++cx) {
        for (std::int32_t cy = y0; cy <= y1; ++cy) {
            if (!area.contains(static_cast<float>(cx), static_cast<float>(cy))) {
                continue;
            }
            for (const auto& w : walls.wallsAt(static_cast<float>(cx), static_cast<float>(cy), storey)) {
                const auto& s = w.segment;
                const bool known = std::any_of(within.begin(), within.end(), [&](const auto& o) {
                    return (o.ax == s.ax && o.ay == s.ay && o.bx == s.bx && o.by == s.by) || (o.ax == s.bx && o.ay == s.by && o.bx == s.ax && o.by == s.ay);
                });
                if (!known && area.contains(s.ax, s.ay) && area.contains(s.bx, s.by)) {
                    within.push_back(s);
                }
            }
        }
    }
    return within;
}

// The stage sides on `storey` with both ends in the area or on its edge.
std::vector<ts2::content::WallSegment> stageSidesWithin(const ts2::content::WallManager& walls, const PlatformArea& area, std::int32_t storey) {
    const auto [x0, y0, x1, y1] = area.bounds();
    std::vector<ts2::content::WallSegment> within;
    const auto consider = [&](float ax, float ay, float bx, float by) {
        const ts2::content::WallSegment s{ax, ay, bx, by, storey};
        if (area.contains(ax, ay) && area.contains(bx, by) && walls.stageSideOn(s)) {
            within.push_back(s);
        }
    };
    for (std::int32_t x = x0; x <= x1; ++x) {
        for (std::int32_t y = y0; y <= y1; ++y) {
            const float fx = static_cast<float>(x), fy = static_cast<float>(y);
            if (x < x1) {
                consider(fx, fy, fx + 1, fy);
            }
            if (y < y1) {
                consider(fx, fy, fx, fy + 1);
            }
            if (x < x1 && y < y1) {
                consider(fx, fy, fx + 1, fy + 1);
                consider(fx, fy + 1, fx + 1, fy);
            }
        }
    }
    return within;
}

} // namespace

void Game::buildPlatform(std::int32_t product, const PlatformArea& area, int storey, float top, std::int32_t cost,
                         const ts2::content::CurvedPoolCorner* round) {
    auto* grid = lotContent_ ? regionGrid(*lotContent_) : nullptr;
    const auto& scripts = assets_.get()->buildScripts();
    const auto built = scripts.platforms.find(product);
    if (!lotLife_ || grid == nullptr || built == scripts.platforms.end()) {
        return;
    }
    startWallManager();
    stopFloorTool();
    const std::int32_t ground = ts2::content::groundGridLevel(*lotContent_);
    const std::int32_t level = ground + storey;
    const auto platformOf = [&](std::int32_t id) {
        const auto found = scripts.platforms.find(id);
        return found != scripts.platforms.end() ? &found->second : nullptr;
    };
    const auto isFoundation = [&](std::int32_t id) {
        const auto* p = platformOf(id);
        return p != nullptr && p->kind == PlatformKind::Foundation;
    };
    const auto isStage = [&](std::int32_t id) {
        const auto* p = platformOf(id);
        return p != nullptr && p->kind == PlatformKind::Stage;
    };
    // A stage's top, sides and floor are on its own storey. A foundation's or deck's top and floor are a
    // storey up. A pool is on the storey below its rim and has its floor there.
    const bool stage = built->second.kind == PlatformKind::Stage;
    const bool pool = built->second.kind == PlatformKind::Pool;
    const int topStorey = stage ? storey : storey + 1;
    const std::int32_t floorLevel = stage || pool ? level : level + 1;
    SmashedPlatform change;

    if (round != nullptr) {
        change.roundAdded = ts2::content::addCurvedPool(*lotContent_, *round);
    }

    // Every quarter of the area takes the product.
    const auto quarters = area.quarters();
    for (const auto& [x, y, q] : quarters) {
        const std::int32_t was = readRegion(*grid, level, x, y, q);
        if (was != product) {
            writeRegion(*grid, level, x, y, q, product);
            change.regions.push_back({level, x, y, q, was, product});
        }
    }

    // The corners of the top's storey round the area go to the top's height, where the game's check
    // allows.
    {
        const auto bounds = lotContent_->worldBounds.value_or(ts2::content::WorldBounds{});
        ts2::content::TerrainEdit edit(*lotContent_, *wallManager_, scripts,
                                       [this](std::int32_t tx, std::int32_t ty, std::int32_t l) { return terrainObjects(tx, ty, l); },
                                       change.heights, lotLife_->simulation().world().lotShape().beachSide);
        for (const auto& [cx, cy] : area.topCorners()) {
            edit.platformAdded({cx + bounds.minX, cy + bounds.minY, topStorey}, top, pool);
        }
    }
    // The ground opens over a pool. The round corner's product leaves it closed.
    constexpr std::int32_t kStraightPool = 3;
    if (product == kStraightPool) {
        for (const auto& [x, y, q] : quarters) {
            if (const std::uint8_t was = surfaceAt(*lotContent_, level + 1, x, y, q); was != 0) {
                setSurface(*lotContent_, level + 1, x, y, q, 0);
                change.surfaces.push_back({level + 1, x, y, q, was, 0});
            }
        }
    }

    // Platform sides standing on or inside the area come out where they no longer belong: both sides
    // are now the same platform, a platform meets open ground with another platform's side style, or
    // a foundation is built against a foundation of another product. A stage counts as no platform.
    const auto regionBeside = [&](const Side& side, bool stagesCount) {
        const std::int32_t id = sharedRegion(*grid, level, side.x, side.y, side.mask);
        const auto* p = platformOf(id);
        return !stagesCount && p != nullptr && p->kind == PlatformKind::Stage ? kNoPlatform : id;
    };
    // A stage takes out only stage sides with a stage on both sides, which have no checks.
    if (stage) {
        for (const auto& s : stageSidesWithin(*wallManager_, area, storey)) {
            const auto sides = sidesOf(s);
            const std::int32_t left = sharedRegion(*grid, level, sides[0].x, sides[0].y, sides[0].mask);
            const std::int32_t right = sharedRegion(*grid, level, sides[1].x, sides[1].y, sides[1].mask);
            if (isStage(left) && isStage(right)) {
                if (const auto kept = wallManager_->removeStageSide(s)) {
                    change.stageSidesRemoved.push_back({kept->segment, kept->style, kept->left, kept->right});
                }
            }
        }
    }
    std::vector<PlacedWall> removed;
    std::vector<std::pair<std::uint32_t, std::int32_t>> sold;
    bool refused = false;
    for (const auto& s : stage ? std::vector<ts2::content::WallSegment>{} : wallsWithin(*wallManager_, area, storey)) {
        const auto wall = wallManager_->keptOn(s);
        if (!wall) {
            continue;
        }
        const auto sides = sidesOf(s);
        const std::int32_t left = regionBeside(sides[0], false), right = regionBeside(sides[1], false);
        bool goes = false;
        if (sameKind(left) == sameKind(right)) {
            goes = left != kNoPlatform;
        } else if (left == kNoPlatform || right == kNoPlatform) {
            const auto* p = platformOf(left != kNoPlatform ? left : right);
            goes = p == nullptr || wall->style != p->wallStyle;
        } else {
            goes = built->second.kind == PlatformKind::Foundation && (isFoundation(left) || isFoundation(right));
        }
        const auto style = scripts.wallStyles.find(wall->style);
        if (!goes || style == scripts.wallStyles.end() || (style->second.deleteTools & ts2::content::WallStyle::kDeleteLevelRoom) == 0) {
            continue;
        }
        std::vector<std::uint32_t> hung;
        if (!demolishRefusals(wall->segment, hung).empty()) {
            refused = true;
            break;
        }
        if (!wallManager_->remove(wall->segment)) {
            continue;
        }
        removed.push_back({wall->segment, wall->style, wall->left, wall->right});
        for (const std::uint32_t object : hung) {
            if (std::none_of(sold.begin(), sold.end(), [&](const auto& done) { return done.first == object; })) {
                if (const auto value = sellWithWall(object)) {
                    sold.push_back({object, *value});
                }
            }
        }
    }
    // A side the wall checks won't take out keeps every side in place, and the build goes on.
    if (refused) {
        for (const auto& [object, value] : sold) {
            lotLife_->handRestore(object, 0);
        }
        for (auto it = removed.rbegin(); it != removed.rend(); ++it) {
            wallManager_->add(it->style, it->left, it->right, it->segment);
        }
    } else {
        change.wallsRemoved = std::move(removed);
        change.sold = std::move(sold);
    }

    // Each edge of the outline between two different platforms, or a platform and open ground, gets a
    // side. It is the built product's side, or a foundation's beside it. A stage side goes where none
    // stands, even on a wall, and any other where no wall stands.
    for (const auto& edge : area.outline(storey)) {
        const auto sides = sidesOf(edge);
        const std::int32_t left = regionBeside(sides[0], true), right = regionBeside(sides[1], true);
        if (sameKind(left) == sameKind(right)) {
            continue;
        }
        std::uint32_t styleId = built->second.wallStyle;
        bool stageSide = stage;
        for (const std::int32_t id : {left, right}) {
            if (isFoundation(id)) {
                styleId = platformOf(id)->wallStyle;
                stageSide = false;
            }
        }
        const auto style = scripts.wallStyles.find(styleId);
        const std::string pattern = style != scripts.wallStyles.end() ? style->second.defaultPattern : std::string();
        if (stageSide) {
            if (!wallManager_->stageSideOn(edge) && wallManager_->addStageSide(edge, pattern, pattern)) {
                change.stageSidesAdded.push_back({edge, styleId, pattern, pattern});
            }
        } else if (!wallManager_->has(edge) && wallManager_->add(styleId, pattern, pattern, edge)) {
            change.wallsAdded.push_back({edge, styleId, pattern, pattern});
        }
    }
    wallManager_->save();
    // The floor check reads the walls the lot keeps, so it sees the new sides.
    ts2::content::refreshRoomWalls(*lotContent_);

    // The top gets the product's floor on every quarter a floor may go, over any floor there.
    if (const auto floor = scripts.platformFloors.find(product); floor != scripts.platformFloors.end()) {
        floorBlocked_.clear();
        const auto support = app::floorSupport(*lotContent_, *assets_.get(), &lotLife_->simulation().world());
        for (const auto& [x, y, q] : quarters) {
            if (!(floorLevel <= ground || support.allowed(floorLevel, x, y)) || floorObjectsBlock(floorLevel, x, y)) {
                continue;
            }
            if (ts2::content::floorPatternAt(*lotContent_, floorLevel, x, y, q) != floor->second) {
                change.floorsAfter.push_back({floorLevel, x, y, q, floor->second, 1});
            }
        }
        change.floorsBefore = ts2::content::setFloors(*lotContent_, change.floorsAfter);
    }

    // A deck laid out with corner columns gets them along its outline.
    if (!stage && !pool) {
        relayColumns(area.outline(storey), level, change);
    }

    platformsSmashed_.push_back(std::move(change));
    if (pool) {
        poolsChanged();
    }
    const std::int32_t charged = buildFree() ? 0 : cost;
    buyHand_.recordPlatform(static_cast<std::uint32_t>(platformsSmashed_.size() - 1), charged);
    lotLife_->handPay(charged);
    if (charged != 0) {
        moneyText_.show(screen_, charged, lotMouseUi_[0], lotMouseUi_[1]);
    }
    floorBlocked_.clear();
    wallsChanged();
    floorsChanged();
}

std::optional<int> Game::demolishPlatform(const PlatformArea& area, int storey, PlatformKind taken,
                                          const ts2::content::CurvedPoolCorner* round) {
    const bool stage = taken == PlatformKind::Stage, pool = taken == PlatformKind::Pool;
    auto* grid = lotContent_ ? regionGrid(*lotContent_) : nullptr;
    if (!lotLife_ || grid == nullptr) {
        return std::nullopt;
    }
    startWallManager();
    stopFloorTool();
    const auto& scripts = assets_.get()->buildScripts();
    const std::int32_t ground = ts2::content::groundGridLevel(*lotContent_);
    const std::int32_t level = ground + storey;
    const auto platformOf = [&](std::int32_t id) {
        const auto found = scripts.platforms.find(id);
        return found != scripts.platforms.end() ? &found->second : nullptr;
    };
    constexpr float kSellBack = 0.8f;
    const auto isStage = [&](std::int32_t id) {
        const auto* p = platformOf(id);
        return p != nullptr && p->kind == PlatformKind::Stage;
    };
    // As in buildPlatform.
    const int topStorey = stage ? storey : storey + 1;
    const std::int32_t floorLevel = stage || pool ? level : level + 1;
    SmashedPlatform change;
    float cost = 0;

    // Every quarter of the area gives its platform back for four fifths of a quarter of its price.
    const auto quarters = area.quarters();
    std::vector<std::array<std::int32_t, 2>> deckTiles;
    for (const auto& [x, y, q] : quarters) {
        const std::int32_t was = readRegion(*grid, level, x, y, q);
        if (was == kNoPlatform) {
            continue;
        }
        const auto* p = platformOf(was);
        if (p != nullptr && p->kind == PlatformKind::Deck && std::find(deckTiles.begin(), deckTiles.end(), std::array{x, y}) == deckTiles.end()) {
            deckTiles.push_back({x, y});
        }
        writeRegion(*grid, level, x, y, q, kNoPlatform);
        change.regions.push_back({level, x, y, q, was, kNoPlatform});
        cost -= std::floor(static_cast<float>(lotUi_.platformPrice(was)) * kSellBack) * 0.25f;
    }
    // A deck's support column under each of its tiles is sold.
    for (const auto& [x, y] : deckTiles) {
        if (const auto column = columnOn(x, y, storey)) {
            if (const auto value = sellWithWall(*column)) {
                change.sold.push_back({*column, *value});
            }
        }
    }

    // The floor on top goes, but where an object on the tile without object data 0x2A bit 0x200 (on the
    // ground storey bit 0x2) keeps it. A stage's floor goes only where the stage was, and over a
    // foundation, deck or pool a storey down that platform's own floor comes back.
    constexpr std::uint16_t kGroundFloorFree = 0x2, kUpperFloorFree = 0x200;
    const std::uint16_t floorFree = floorLevel == ground ? kGroundFloorFree : kUpperFloorFree;
    for (const auto& [x, y, q] : quarters) {
        if (stage && std::none_of(change.regions.begin(), change.regions.end(), [&](const auto& r) {
                return r.x == x && r.y == y && r.quarter == q && isStage(r.before);
            })) {
            continue;
        }
        const auto objects = terrainObjects(x, y, floorLevel - ground);
        if (std::any_of(objects.begin(), objects.end(), [&](const ts2::content::TerrainObject& o) { return (o.placement & floorFree) == 0; })) {
            continue;
        }
        std::string pattern;
        if (stage) {
            const auto* below = platformOf(readRegion(*grid, level - 1, x, y, q));
            const auto floor = below != nullptr && below->kind != PlatformKind::Stage ? scripts.platformFloors.find(readRegion(*grid, level - 1, x, y, q))
                                                                                     : scripts.platformFloors.end();
            pattern = floor != scripts.platformFloors.end() ? floor->second : std::string();
        }
        if (ts2::content::floorPatternAt(*lotContent_, floorLevel, x, y, q) != pattern) {
            change.floorsAfter.push_back({floorLevel, x, y, q, pattern, 1});
        }
    }
    cost += app::floorStrokeCost(*lotContent_, change.floorsAfter, app::FloorStroke::Remove,
                                 [&](const std::string& name) { return lotUi_.floorPrice(name); });
    change.floorsBefore = ts2::content::setFloors(*lotContent_, change.floorsAfter);

    // Sides on or inside the area whose two sides are now the same come out with the wall tool's
    // checks. A stage counts as no platform.
    const auto regionBeside = [&](const Side& side, bool stagesCount) {
        const std::int32_t id = sharedRegion(*grid, level, side.x, side.y, side.mask);
        const auto* p = platformOf(id);
        return !stagesCount && p != nullptr && p->kind == PlatformKind::Stage ? kNoPlatform : sameKind(id);
    };
    // Taking out stages, stage sides with no stage on either side go, with no checks.
    if (stage) {
        for (const auto& s : stageSidesWithin(*wallManager_, area, storey)) {
            const auto sides = sidesOf(s);
            const std::int32_t left = sharedRegion(*grid, level, sides[0].x, sides[0].y, sides[0].mask);
            const std::int32_t right = sharedRegion(*grid, level, sides[1].x, sides[1].y, sides[1].mask);
            if (!isStage(left) && !isStage(right)) {
                if (const auto kept = wallManager_->removeStageSide(s)) {
                    change.stageSidesRemoved.push_back({kept->segment, kept->style, kept->left, kept->right});
                    cost -= std::trunc(static_cast<float>(lotUi_.wallStylePrice(kept->style)) * kSellBack);
                }
            }
        }
    }
    std::optional<int> refused;
    for (const auto& s : stage ? std::vector<ts2::content::WallSegment>{} : wallsWithin(*wallManager_, area, storey)) {
        const auto wall = wallManager_->keptOn(s);
        const auto sides = sidesOf(s);
        if (!wall || regionBeside(sides[0], false) != regionBeside(sides[1], false)) {
            continue;
        }
        const auto style = scripts.wallStyles.find(wall->style);
        if (style == scripts.wallStyles.end() || (style->second.deleteTools & ts2::content::WallStyle::kDeleteLevelRoom) == 0) {
            continue;
        }
        std::vector<std::uint32_t> hung;
        if (const auto why = demolishRefusals(wall->segment, hung); !why.empty()) {
            refused = why.front();
            break;
        }
        if (!wallManager_->remove(wall->segment)) {
            continue;
        }
        change.wallsRemoved.push_back({wall->segment, wall->style, wall->left, wall->right});
        cost -= std::trunc(static_cast<float>(lotUi_.wallStylePrice(wall->style)) * kSellBack);
        for (const std::uint32_t object : hung) {
            if (std::none_of(change.sold.begin(), change.sold.end(), [&](const auto& done) { return done.first == object; })) {
                if (const auto value = sellWithWall(object)) {
                    change.sold.push_back({object, *value});
                    cost -= static_cast<float>(*value);
                }
            }
        }
    }
    if (refused) {
        // The whole change is undone.
        for (const auto& [object, value] : change.sold) {
            lotLife_->handRestore(object, 0);
        }
        for (auto it = change.wallsRemoved.rbegin(); it != change.wallsRemoved.rend(); ++it) {
            wallManager_->add(it->style, it->left, it->right, it->segment);
        }
        ts2::content::setFloors(*lotContent_, change.floorsBefore);
        for (const auto& r : change.regions) {
            writeRegion(*grid, r.level, r.x, r.y, r.quarter, r.before);
        }
        return refused;
    }
    if (round != nullptr) {
        ts2::content::removeCurvedPool(*lotContent_, *round);
        change.roundRemoved = *round;
        // Built for the price of one tile, it gives back a quarter of what its four would.
        cost /= 4;
    }

    // Each edge of the outline between the hole and a platform still standing gets that platform's
    // side, unless a wall stands there.
    const auto outline = area.outline(storey);
    for (const auto& edge : outline) {
        const auto sides = sidesOf(edge);
        const std::int32_t left = sharedRegion(*grid, level, sides[0].x, sides[0].y, sides[0].mask);
        const std::int32_t right = sharedRegion(*grid, level, sides[1].x, sides[1].y, sides[1].mask);
        if (sameKind(left) == sameKind(right) || wallManager_->has(edge)) {
            continue;
        }
        const auto* beside = platformOf(left != kNoPlatform ? left : right);
        if (beside == nullptr) {
            continue;
        }
        const auto style = scripts.wallStyles.find(beside->wallStyle);
        const std::string pattern = style != scripts.wallStyles.end() ? style->second.defaultPattern : std::string();
        if (beside->kind == PlatformKind::Stage) {
            if (!wallManager_->stageSideOn(edge) && wallManager_->addStageSide(edge, pattern, pattern)) {
                change.stageSidesAdded.push_back({edge, beside->wallStyle, pattern, pattern});
            }
        } else if (wallManager_->add(beside->wallStyle, pattern, pattern, edge)) {
            change.wallsAdded.push_back({edge, beside->wallStyle, pattern, pattern});
        }
    }
    wallManager_->save();

    // The ground closes where the pool was.
    if (pool) {
        for (const auto& r : change.regions) {
            if (const std::uint8_t was = surfaceAt(*lotContent_, level + 1, r.x, r.y, r.quarter); was != 1) {
                setSurface(*lotContent_, level + 1, r.x, r.y, r.quarter, 1);
                change.surfaces.push_back({level + 1, r.x, r.y, r.quarter, was, 1});
            }
        }
    }

    // The corners of the storey that was the top go back to a storey above the corners under them
    // where the game's check allows.
    {
        const auto support = app::floorSupport(*lotContent_, *assets_.get());
        const auto bounds = lotContent_->worldBounds.value_or(ts2::content::WorldBounds{});
        ts2::content::TerrainEdit edit(*lotContent_, *wallManager_, scripts,
                                       [this](std::int32_t tx, std::int32_t ty, std::int32_t l) { return terrainObjects(tx, ty, l); },
                                       change.heights, lotLife_->simulation().world().lotShape().beachSide);
        edit.setFloorAllowed([&](const ts2::content::TerrainCorner& t) { return support.allowed(t.level + ground, t.x - bounds.minX, t.y - bounds.minY); });
        for (const auto& [cx, cy] : area.topCorners()) {
            edit.platformRemoved({cx + bounds.minX, cy + bounds.minY, topStorey}, pool);
        }
    }

    // A stage or a pool has no columns.
    if (!stage && !pool) {
        relayColumns(outline, level, change);
    }

    platformsSmashed_.push_back(std::move(change));
    if (pool) {
        poolsChanged();
    }
    const auto charged = buildFree() ? 0 : static_cast<std::int32_t>(cost);
    buyHand_.recordPlatform(static_cast<std::uint32_t>(platformsSmashed_.size() - 1), charged);
    lotLife_->handPay(charged);
    if (charged != 0) {
        moneyText_.show(screen_, charged, lotMouseUi_[0], lotMouseUi_[1]);
    }
    floorBlocked_.clear();
    wallsChanged();
    floorsChanged();
    return std::nullopt;
}

} // namespace app
