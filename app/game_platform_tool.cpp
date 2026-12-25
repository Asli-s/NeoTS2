#include "game.hpp"

#include "floor_tool.hpp"
#include "placement_errors.hpp"
#include "wall_tool.hpp"
#include "platform/platform.hpp"

#include "content/awnings.hpp"
#include "content/floor_edit.hpp"
#include "content/round_pool_corner.hpp"
#include "sim/world.hpp"
#include "content/terrain_edit.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <bit>
#include <cmath>
#include <cstring>
#include <map>

namespace app {

namespace {

using PlatformKind = ts2::content::BuildScripts::Platform::Kind;
constexpr std::size_t kRegionCellSize = 16;  // four 32-bit product ids per tile
constexpr std::int32_t kNoPlatform = -1;
// A foundation's top is 4 terrain steps of 0.1875 above the ground, and a deck above the ground
// storey is a storey of 3 above the floor it stands on.
constexpr float kTerrainStep = 0.1875f, kStoreyHeight = 3.0f;
// The preview's top stands this far above the height the top is levelled to.
constexpr float kPreviewLift = 0.02f;
// What the household gets back for a quarter it builds over or takes away.
constexpr float kSellBack = 0.8f;
// The corner check's flags for the corners a platform's top levels.
constexpr std::uint32_t kLevelFlags = 0x2BB7;
// Placement errors (UI text table 0x89, see placement_errors.cpp).
constexpr int kOffLot = 0x02, kFoundationUpstairs = 0x1A, kCornerUpstairs = 0x2F, kNoArea = 0x81, kCornerGround = 0x82, kSideRefused = 0x83,
              kStageOnBox = 0x9B;
// Stage refusals: an object in the way, a fence or half wall on the tile, a deck or foundation under it, a
// pool under it, ground not level, and taking one out: its side refused, a deck or foundation on the tile,
// an object that can't stay, a fence or half wall on it.
constexpr int kStageObject = 0x0C, kStageWall = 0x98, kStageOnPlatform = 0x99, kStageOverPool = 0x1C, kStageNotLevel = 0x12,
              kStageSideRefused = 0x21, kStagePlatformOnTile = 0x9C, kStageObjectStays = 0x96, kStageWallStays = 0x97;
// Pool refusals: a pool starts on the ground, and not on a foundation, deck or stage.
constexpr int kPoolUpstairs = 0x8B, kPoolNotHere = 0x87;
// A round corner goes only as a whole, with its own tool.
constexpr int kRoundCornerThere = 0x88;
// An awning's post in the way, which the game refuses without a message.
constexpr int kAwningPost = 0;
// A stage's top is drawn this far above the floor it stands on.
constexpr float kStageRise = 0.75f;

// The product on a quarter of a tile of the region grid (in its own axes), none (-1) off the grid.
std::int32_t regionAt(const ts2::content::Lot& lot, std::int32_t level, std::int32_t x, std::int32_t y, int quarter) {
    const auto found = lot.grids.find(ts2::content::kPlatformRegionGridInstance);
    if (found == lot.grids.end() || found->second.elementSize != kRegionCellSize || !found->second.contains(level, x, y)) {
        return kNoPlatform;
    }
    std::int32_t v = kNoPlatform;
    std::memcpy(&v, found->second.at(level, x, y).data() + static_cast<std::size_t>(quarter) * sizeof v, sizeof v);
    return v;
}

// Whether an object may stand where a stage goes or stays: windows, doors and the other building pieces,
// support columns and their parts, objects marked by object data 0x3B, 0x3F or 0x2A bit 0x1000, most
// wall-mounted objects and the walk-to helpers. A multi-tile object's part is tested as itself, which
// part the game tests is not known yet.
bool mayStandOnStage(const ts2::sim::SimObject& o) {
    namespace field = ts2::objd::field;
    constexpr std::int32_t kColumn = 5, kDoor = 8, kWindow = 9;
    constexpr std::uint16_t kSubsortNotOnStage = 8;  // OBJD 0x4A, meaning not known yet
    const auto type = static_cast<std::int32_t>(o.definition.field(field::kType));
    const bool subsortEight = o.definition.field(0x4A) == kSubsortNotOnStage;
    if (type == kWindow || (type == kDoor && !subsortEight)) {
        return true;
    }
    if (type == 10 || type == 11 || type == 12 || type == kColumn) {
        return true;
    }
    if (o.data[0x3B] == 8 || o.data[0x3F] == 8 || (static_cast<std::uint16_t>(o.data[0x2A]) & 0x1000) != 0) {
        return true;
    }
    // Wall-mounted: any of the wall placement bits in object data 0x0D.
    constexpr std::uint16_t kWallBits = 0x1 | 0x2 | 0x4 | 0x8 | 0x10 | 0x40;
    if ((static_cast<std::uint16_t>(o.data[0x0D]) & kWallBits) != 0) {
        static constexpr std::array<std::int16_t, 7> kRefused{1, 4, 5, 6, 28, 70, 148};
        constexpr std::uint32_t kRefusedGuid = 0xB0860D98;
        if (std::find(kRefused.begin(), kRefused.end(), o.data[0x3B]) != kRefused.end() || o.definition.guid() == kRefusedGuid) {
            return false;
        }
        if (!subsortEight) {
            return true;
        }
    }
    // Come And See, Go Here, Swim Here and the like.
    static constexpr std::array<std::uint32_t, 6> kHelpers{0x4C859106, 0xACC53DFF, 0xEC85F0F3, 0x000007C4, 0xECFEDB37, 0x6CD4A8BC};
    return std::find(kHelpers.begin(), kHelpers.end(), o.definition.guid()) != kHelpers.end();
}

} // namespace

void Game::showPlatformMarker(const std::string& name) {
    if (!lotEffectPlayer_ || name == platformMarkerName_) {
        return;
    }
    if (platformMarker_) {
        platformMarker_->stop(true);
    }
    platformMarkerName_ = name;
    platformMarker_ = lotEffectPlayer_->create(name);
    if (platformMarker_) {
        platformMarker_->start(false);
    }
}

void Game::stopPlatformTool() {
    if (platformMarker_) {
        platformMarker_->stop(true);
        platformMarker_.reset();
    }
    platformMarkerName_.clear();
    roundCornerShown_.reset();
    platformCorner_.reset();
    platformStart_.reset();
    platformPlanned_.reset();
    platformArea_.reset();
    platformLabels_.hide(screen_);
    if (lotLife_) {
        lotLife_->setToolBox(std::nullopt);
        lotLife_->setToolTiles({}, 1, true);
    }
    if (platformTipShown_) {
        hideWorldTip();
        platformTipShown_ = false;
    }
}

void Game::updatePlatformTool(std::span<const std::uint8_t> shown, const std::optional<std::array<float, 3>>& ray) {
    using Tool = app::LotUi::Tool;
    if (!lotLife_ || !lotContent_ || buyTool_ != Tool::Platform || lotUi_.mode() != app::LotUi::Mode::Build || !lotUi_.platformChoice()) {
        if (platformCorner_ || platformMarker_) {
            stopPlatformTool();
        }
        return;
    }
    if (ray && !freeCam_) {
        if (const auto floor = app::BuyHand::floorPoint(lot_, shown, lotPicker_, orbit_.camera().eye, *ray, lot_.groundLevel, lotContent_.get(), true)) {
            const auto at = lotLife_->routePoint(floor->point);
            if (roundCornerPicked()) {
                aimRoundCorner(at, floor->storey - 1);
                showRoundCorner();
                return;
            }
            // The tool snaps to the nearest tile corner, or while a diagonal kind is dragged to the end
            // of the tile edge nearest the mouse that a diagonal from the start can reach. A drag keeps
            // the storey it started on.
            PlatformCorner corner{static_cast<std::int32_t>(std::floor(at[0] + 0.5f)), static_cast<std::int32_t>(std::floor(at[1] + 0.5f)),
                                  platformStart_ ? platformStart_->level : floor->storey - 1};
            if (const auto choice = lotUi_.platformChoice(); platformStart_ && choice && choice->kind.variant == 1) {
                const auto reach = app::WallTool::diagonalEnd({platformStart_->x, platformStart_->y}, at[0], at[1]);
                corner.x = reach.x;
                corner.y = reach.y;
            }
            // Each corner the drag reaches says so, but for a pool.
            const bool pool = lotUi_.platformChoice()->kind.kind == PlatformKind::Pool;
            if (!pool && platformStart_ && platformCorner_ && corner != *platformCorner_ && audio_) {
                (void)audio_->playUi("ui_build_deck_section");
            }
            platformCorner_ = corner;
        }
    }
    if (roundCornerPicked()) {
        return;
    }
    roundCornerShown_.reset();
    if (!platformCorner_) {
        return;
    }
    // Ctrl picks the demolish mode, which a drag keeps until it ends. Pools have markers of their own,
    // the others all use the deck's, the active one while the button is held.
    if (!platformStart_) {
        platformDemolish_ = ts2::platform::ctrlHeld();
    }
    const std::string markers = lotUi_.platformChoice()->kind.kind == PlatformKind::Pool ? "poolDraw" : "deckDraw";
    showPlatformMarker(markers + (platformDemolish_ ? "Demolish" : "Create") + (platformStart_ ? "Active" : ""));
    const int storey = (platformStart_ ? platformStart_->level : platformCorner_->level) + 1;
    if (platformMarker_) {
        platformMarker_->place(ts2::scene::EmitterPlace::at(lotLife_->scenePointAt(static_cast<float>(platformCorner_->x), static_cast<float>(platformCorner_->y), storey, lot_)));
    }
    if (!platformStart_) {
        platformLabels_.hide(screen_);
        return;
    }
    if (platformPlanned_ != platformCorner_) {
        planPlatform();
    }
    platformLabels_.show(screen_, platformCost_, !lotLife_->canPay(platformCost_), platformSize_, lotMouseUi_[0], lotMouseUi_[1]);
}

void Game::planPlatform() {
    platformPlanned_ = platformCorner_;
    platformArea_.reset();
    const auto choice = lotUi_.platformChoice();
    if (!choice || !platformStart_ || !platformCorner_) {
        return;
    }
    auto& lot = *lotContent_;
    const auto& start = *platformStart_;
    const auto& end = *platformCorner_;
    const int level = start.level;
    const bool foundation = choice->kind.kind == PlatformKind::Foundation;
    const bool stage = choice->kind.kind == PlatformKind::Stage;
    const bool pool = choice->kind.kind == PlatformKind::Pool;
    // The storey its quarters and sides are on: a pool's is under the ground.
    const int own = pool ? level - 1 : level;
    const bool diagonal = choice->kind.variant == 1;
    const auto bounds = lot.worldBounds.value_or(ts2::content::WorldBounds{});
    // The plan works in the floor grid's axes, the tool's y and x. The terrain edit counts them from
    // the lot's world bounds.
    const auto corner = [&](std::int32_t gx, std::int32_t gy, int l) { return ts2::content::TerrainCorner{gx + bounds.minX, gy + bounds.minY, l}; };
    const std::array<std::int32_t, 2> s{start.y, start.x}, e{end.y, end.x};
    startWallManager();
    ts2::content::TerrainChanges unused;
    ts2::content::TerrainEdit edit(lot, *wallManager_, assets_.get()->buildScripts(),
                                   [this](std::int32_t x, std::int32_t y, std::int32_t l) { return terrainObjects(x, y, l); }, unused,
                                   lotLife_->simulation().world().lotShape().beachSide);
    const float ground = edit.height(corner(s[0], s[1], level));
    // A drag that starts at the corner of another platform keeps to that one's top, unless a stage is there
    // too.
    const auto besidePlatform = [&] {
        constexpr std::array<std::array<std::int32_t, 3>, 4> kRound{{{-1, -1, 0x6}, {0, -1, 0x3}, {0, 0, 0x9}, {-1, 0, 0xC}}};
        const auto& platforms = assets_.get()->buildScripts().platforms;
        bool other = false;
        for (const auto& [dx, dy, touching] : kRound) {
            // The tile counts when the quarters that touch the corner have one platform.
            std::optional<std::int32_t> shared;
            for (int q = 0; q < 4; ++q) {
                if ((touching >> q & 1) == 0) {
                    continue;
                }
                const std::int32_t id = regionAt(lot, ts2::content::groundGridLevel(lot) + level, s[0] + dx, s[1] + dy, q);
                if (const auto on = platforms.find(id); on != platforms.end() && on->second.kind == PlatformKind::Stage) {
                    return false;
                }
                shared = !shared || *shared == id ? id : kNoPlatform;
            }
            other = other || *shared != kNoPlatform;
        }
        return other;
    };
    // A stage's top is the floor it stands on, which it is drawn a little above, and a pool's rim the ground.
    if (stage) {
        platformTarget_ = ground;
    } else if (besidePlatform()) {
        platformTarget_ = edit.height(corner(s[0], s[1], level + 1));
    } else if (pool) {
        platformTarget_ = ground;
    } else {
        platformTarget_ = ground + (level == 0 ? 4.0f * kTerrainStep : kStoreyHeight);
    }
    // The storey whose corners the top levels.
    const int topLevel = stage || pool ? level : level + 1;
    // The first refusal, shown at its corner.
    std::optional<std::pair<int, PlatformCorner>> refusal;
    const auto refuse = [&](int code, std::int32_t gx, std::int32_t gy) {
        if (!refusal) {
            refusal = std::pair{code, PlatformCorner{gy, gx, level}};
        }
    };
    // A rectangle runs between the two corners. A diamond has them as its tips on its longer axis,
    // the lower one first (the drag's end on a tie), and needs some area: tips not on one diagonal.
    std::array<std::int32_t, 2> low = s, high = e;
    std::optional<PlatformArea> area;
    if (diagonal) {
        const std::size_t axis = std::abs(e[0] - s[0]) >= std::abs(e[1] - s[1]) ? 0 : 1;
        if (s[axis] >= e[axis]) {
            low = e, high = s;
        }
        const bool odd = (high[0] - low[1] - low[0] + high[1]) % 2 == 1;
        const bool line = low[0] + low[1] == high[0] + high[1] || low[0] - low[1] == high[0] - high[1];
        if (low != high && !odd && !line) {
            area = PlatformArea::diamond(low, high);
        }
    } else {
        low = {std::min(s[0], e[0]), std::min(s[1], e[1])};
        high = {std::max(s[0], e[0]), std::max(s[1], e[1])};
        if (high[0] > low[0] && high[1] > low[1]) {
            area = PlatformArea::square(low[0], low[1], high[0], high[1]);
        }
    }
    if (!area) {
        refuse(kNoArea, low[0], low[1]);
    }
    // A foundation stands only on the ground storey, and a pool is dug only from it.
    if (foundation && level > 0) {
        refuse(kFoundationUpstairs, low[0], low[1]);
    }
    if (pool && level > 0) {
        refuse(kPoolUpstairs, low[0], low[1]);
    }
    // Both corners on the lot.
    const std::int32_t gridGround = ts2::content::groundGridLevel(lot);
    const auto onLot = [&](const std::array<std::int32_t, 2>& c) {
        const auto found = lot.grids.find(ts2::content::kPlatformRegionGridInstance);
        return found != lot.grids.end() && c[0] >= 0 && c[1] >= 0 && static_cast<std::uint32_t>(c[0]) <= found->second.width &&
               static_cast<std::uint32_t>(c[1]) <= found->second.height;
    };
    if (!onLot(low) || !onLot(high)) {
        const auto& off = onLot(low) ? high : low;
        refuse(kOffLot, off[0], off[1]);
    }
    // Building, every corner the tool checks whose height differs from the top's must be one the
    // terrain check lets go to it.
    const auto& scripts = assets_.get()->buildScripts();
    if (area && !refusal && !platformDemolish_) {
        for (const auto& [gx, gy] : area->checkedCorners()) {
            const auto c = corner(gx, gy, topLevel);
            if (edit.height(c) != platformTarget_ && !edit.check(c, platformTarget_, kLevelFlags, nullptr)) {
                refuse(level == 0 ? kCornerGround : kCornerUpstairs, gx, gy);
            }
        }
        // No awning's post may stand on the tiles the corners belong to.
        if (const auto grid = lot.grids.find(ts2::content::kAwningGridInstance); grid != lot.grids.end() && !stage) {
            const ts2::content::Awnings awnings(grid->second, ts2::content::awningWalls(lot));
            const auto box = area->bounds();
            for (std::int32_t gx = box[0]; gx <= box[2]; ++gx) {
                for (std::int32_t gy = box[1]; gy <= box[3]; ++gy) {
                    const ts2::content::AwningTile tile{gx, gy, gridGround + level};
                    if (area->contains(static_cast<float>(gx), static_cast<float>(gy)) && awnings.awningAt(tile) != -1 && !awnings.posts(tile).empty()) {
                        refuse(kAwningPost, gx, gy);
                    }
                }
            }
        }
    }
    const auto quarters = area ? area->quarters() : std::vector<std::array<std::int32_t, 3>>{};
    // The quarters by tile.
    std::map<std::array<std::int32_t, 2>, std::uint8_t> byTile;
    for (const auto& [gx, gy, q] : quarters) {
        byTile[{gx, gy}] |= static_cast<std::uint8_t>(1u << q);
    }
    if (area && pool && !platformDemolish_ && level == 0) {
        for (const auto& [tile, mask] : byTile) {
            if (const auto why = refusal ? std::nullopt : edit.poolRefusal(corner(tile[0], tile[1], 0))) {
                refuse(*why, tile[0], tile[1]);
            }
        }
        // A drag from the corner of a foundation, deck or stage says so before anything else.
        if (scripts.platforms.contains(regionAt(lot, gridGround, s[0], s[1], 0))) {
            refusal = std::pair{kPoolNotHere, PlatformCorner{s[1], s[0], level}};
        }
    }
    const auto objectsOn = [&](std::int32_t gx, std::int32_t gy) {
        std::vector<const ts2::sim::SimObject*> on;
        lotLife_->simulation().world().nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const ts2::sim::SimObject& o) {
            // The simulation's tiles run the other way round from the floor grid.
            if (!o.removed && o.tile && o.tile->y == gx && o.tile->x == gy && o.tile->level - 1 == level) {
                on.push_back(&o);
            }
            return false;
        });
        return on;
    };
    const auto kindAt = [&](std::int32_t l, std::int32_t gx, std::int32_t gy, int q) -> std::optional<PlatformKind> {
        const auto found = scripts.platforms.find(regionAt(lot, gridGround + l, gx, gy, q));
        return found != scripts.platforms.end() ? std::optional(found->second.kind) : std::nullopt;
    };
    // A quarter's tile edge, and the tile's diagonal from that edge's second end.
    const auto quarterEdges = [&](std::int32_t gx, std::int32_t gy, int q, bool diagonalToo) {
        const float x = static_cast<float>(gx), y = static_cast<float>(gy);
        const std::array<std::array<float, 4>, 4> edges{{{x, y + 1, x, y}, {x + 1, y + 1, x, y + 1}, {x + 1, y, x + 1, y + 1}, {x, y, x + 1, y}}};
        const std::array<std::array<float, 4>, 4> diagonals{{{x, y, x + 1, y + 1}, {x, y + 1, x + 1, y}, {x + 1, y + 1, x, y}, {x + 1, y, x, y + 1}}};
        std::vector<ts2::content::WallSegment> out{{edges[q][0], edges[q][1], edges[q][2], edges[q][3], level}};
        if (diagonalToo) {
            out.push_back({diagonals[q][0], diagonals[q][1], diagonals[q][2], diagonals[q][3], level});
        }
        return out;
    };
    const auto fenceOn = [&](const ts2::content::WallSegment& e) {
        const auto style = wallManager_->styleOn(e);
        const auto* fence = style ? assets_.get()->fence(*style) : nullptr;
        return fence != nullptr && !fence->halfWall;
    };
    // Building a stage, every tile it covers: no object that can't stand on a stage, no fence or plain
    // half wall on a quarter's edge or the tile's diagonal, and on the ground storey no deck or
    // foundation, no pool under it and level corners.
    if (area && !refusal && stage && !platformDemolish_) {
        for (const auto& [tile, mask] : byTile) {
            const auto [gx, gy] = tile;
            for (const auto* o : objectsOn(gx, gy)) {
                constexpr std::int32_t kDoor = 8;
                if (!mayStandOnStage(*o) || static_cast<std::int32_t>(o->definition.field(ts2::objd::field::kType)) == kDoor) {
                    refuse(kStageObject, gx, gy);
                }
            }
            for (int q = 0; q < 4; ++q) {
                if ((mask >> q & 1) == 0) {
                    continue;
                }
                for (const auto& piece : quarterEdges(gx, gy, q, true)) {
                    if (wallManager_->halfWallOn(piece, false) || fenceOn(piece)) {
                        refuse(kStageWall, gx, gy);
                    }
                }
            }
            if (level == 0) {
                // The tile's common platform: quarters before the first one count for none, and a quarter
                // that differs after it leaves none.
                std::optional<std::int32_t> common;
                bool differ = false;
                for (int q = 0; q < 4; ++q) {
                    if ((mask >> q & 1) == 0) {
                        continue;
                    }
                    const std::int32_t id = regionAt(lot, gridGround, gx, gy, q);
                    if (!common || *common == kNoPlatform) {
                        common = id;
                    } else if (id != *common) {
                        differ = true;
                    }
                }
                if (common && !differ) {
                    const auto found = scripts.platforms.find(*common);
                    if (found != scripts.platforms.end() && (found->second.kind == PlatformKind::Deck || found->second.kind == PlatformKind::Foundation)) {
                        refuse(kStageOnPlatform, gx, gy);
                    }
                }
                for (int q = 0; q < 4; ++q) {
                    if ((mask >> q & 1) != 0 && kindAt(-1, gx, gy, q) == PlatformKind::Pool) {
                        refuse(kStageOverPool, gx, gy);
                        break;
                    }
                }
                const float h = edit.height(corner(gx, gy, 0));
                if (edit.height(corner(gx + 1, gy, 0)) != h || edit.height(corner(gx, gy + 1, 0)) != h || edit.height(corner(gx + 1, gy + 1, 0)) != h) {
                    refuse(kStageNotLevel, gx, gy);
                }
            }
        }
    }
    // Taking out, each edge of the outline with a platform on either side must take the product's
    // side as the wall tool checks it (one already there is fine), and no stage may stand on the area
    // or right above it.
    if (area && !refusal && platformDemolish_) {
        const auto chosen = scripts.platforms.find(choice->kind.product);
        const auto rules = wallRules(*assets_.get(), scripts, chosen != scripts.platforms.end() ? chosen->second.wallStyle : 0);
        const auto support = app::floorSupport(lot, *assets_.get());
        edit.setHeldUp([&](const ts2::content::TileQuarter& q) {
            return support.heldUp(ts2::content::gridIndex(lot, q.level), q.x - bounds.minX, q.y - bounds.minY, std::countr_zero(q.mask));
        });
        const auto platformOn = [&](const Side& side) {
            for (int q = 0; q < 4; ++q) {
                if ((side.mask >> q & 1) != 0 && regionAt(lot, gridGround + own, side.x, side.y, q) != kNoPlatform) {
                    return true;
                }
            }
            return false;
        };
        constexpr int kSharesEdge = 0x41;
        for (const auto& edge : area->outline(own)) {
            const auto sides = sidesOf(edge);
            if (!platformOn(sides[0]) && !platformOn(sides[1])) {
                continue;
            }
            std::vector<ts2::content::TerrainRefusal> reasons;
            if (!edit.checkWall(edge, rules, reasons) && !reasons.empty() && reasons.front().code != kSharesEdge) {
                refuse(stage ? kStageSideRefused : kSideRefused, static_cast<std::int32_t>(edge.ax), static_cast<std::int32_t>(edge.ay));
            }
        }
        for (const auto& [tile, mask] : pool ? byTile : std::map<std::array<std::int32_t, 2>, std::uint8_t>{}) {
            if (ts2::content::curvedPoolOnTile(lot, tile[0], tile[1])) {
                refuse(kRoundCornerThere, tile[0], tile[1]);
            } else if (const auto code = poolTileRefusal(own, tile[0], tile[1])) {
                refuse(*code, tile[0], tile[1]);
            }
        }
        if (!stage && !pool) {
            for (const auto& [gx, gy, q] : quarters) {
                for (int up = 0; up < 2; ++up) {
                    if (kindAt(level + up, gx, gy, q) == PlatformKind::Stage) {
                        refuse(kStageOnBox, gx, gy);
                    }
                }
            }
        }
        for (const auto& [tile, mask] : stage ? byTile : std::map<std::array<std::int32_t, 2>, std::uint8_t>{}) {
            if (const auto code = stageRemovalRefusal(level, tile[0], tile[1], mask)) {
                refuse(*code, tile[0], tile[1]);
            }
        }
    }
    // The price: each quarter that holds another product costs a quarter of the new product's price
    // less what the old one sells back for. Taking platforms out, the new product is none.
    float cost = 0;
    const auto price = [&](std::int32_t product, bool sell) {
        const float p = product == kNoPlatform ? 0.0f : static_cast<float>(lotUi_.platformPrice(product));
        return sell ? std::floor(p * kSellBack) : p;
    };
    const std::int32_t product = platformDemolish_ ? kNoPlatform : choice->kind.product;
    for (const auto& [gx, gy, q] : quarters) {
        const std::int32_t was = regionAt(lot, gridGround + own, gx, gy, q);
        if (was != product) {
            cost += (price(product, false) - price(was, true)) * 0.25f;
        }
    }
    platformCost_ = buildFree() ? 0 : static_cast<std::int32_t>(std::floor(cost));
    platformPlaceable_ = !refusal;
    // The preview box stands from the ground at the press corner to just above the top. One with no
    // area is flat along its line.
    const auto base = area ? area->base()
                           : std::array<float, 6>{static_cast<float>(std::min(start.x, end.x)), static_cast<float>(std::min(start.y, end.y)),
                                                  static_cast<float>(std::abs(end.x - start.x)), 0.0f, 0.0f, static_cast<float>(std::abs(end.y - start.y))};
    lotLife_->setToolBox(LotLife::ToolBox{base[0], base[1], base[2], base[3], base[4], base[5], ground,
                                          platformTarget_ + kPreviewLift + (stage ? kStageRise : 0.0f), level + 1,
                                          platformPlaceable_});
    // The quarters are lit at their tiles' corner heights: building, on the level they stand on, and
    // taking out, on the top where they have a floor (a rectangle's tile only where all four do). A
    // ground tile with no floor on any quarter is bare ground.
    std::vector<LotLife::ToolTile> tiles;
    const int tileLevel = platformDemolish_ && !stage && !pool ? level + 1 : level;
    if (tileLevel >= bounds.minLevel && tileLevel <= bounds.maxLevel) {
        std::map<std::array<std::int32_t, 2>, std::uint8_t> lit;
        for (const auto& [gx, gy, q] : quarters) {
            lit[{gx, gy}] |= static_cast<std::uint8_t>(1u << q);
        }
        for (auto [tile, mask] : lit) {
            const auto [gx, gy] = tile;
            const auto floored = [&](int q) { return !ts2::content::floorPatternAt(lot, gridGround + tileLevel, gx, gy, q).empty(); };
            if (platformDemolish_) {
                const bool whole = !area->isDiamond();
                std::uint8_t kept = 0;
                for (int q = 0; q < 4; ++q) {
                    if ((mask >> q & 1) != 0 && floored(q)) {
                        kept |= static_cast<std::uint8_t>(1u << q);
                    }
                }
                mask = whole && kept != 0x0F ? 0 : kept;
                if (mask == 0) {
                    continue;
                }
            }
            // In the tool's axes, the grid's y and x.
            const auto h = [&](std::int32_t dx, std::int32_t dy) { return edit.height(corner(gx + dy, gy + dx, tileLevel)); };
            const bool bare = tileLevel == 0 && !floored(0) && !floored(1) && !floored(2) && !floored(3);
            tiles.push_back({static_cast<float>(gy), static_cast<float>(gx), {h(0, 0), h(1, 0), h(0, 1), h(1, 1)}, bare, mask});
        }
    }
    lotLife_->setToolTiles(std::move(tiles), tileLevel + 1, platformPlaceable_);
    // The size beside the price, as the wall tool shows it, between the corners in the tool's axes.
    const app::WallTool::Corner from{low[1], low[0]}, to{high[1], high[0]};
    platformSize_ = app::WallTool::sizeText(from, app::WallTool::Plan{.end = to, .diagonal = diagonal});
    platformArea_ = area;
    // A box with no area says nothing.
    if (refusal && refusal->first != kNoArea && refusal->first != kAwningPost) {
        constexpr std::uint32_t kUiText = 0x7FA7DC7C;  // string id, leakcheck: ok
        const std::string text = app::placementErrorText(
            [&](std::uint32_t table, std::uint32_t line) { return screen_.data().text(kUiText, table << 16 | line); }, refusal->first, 0, 0);
        if (!text.empty()) {
            const auto& at = refusal->second;
            showWorldTip(text, lotLife_->scenePointAt(static_cast<float>(at.x), static_cast<float>(at.y), at.level + 1, lot_));
            platformTipShown_ = true;
        }
    } else if (platformTipShown_) {
        hideWorldTip();
        platformTipShown_ = false;
    }
}

// Taking a stage out: no deck or foundation on any quarter of the tile, and where the masked quarters
// are all one stage, no object that can't stay and no fence or half wall on a quarter's edge.
std::optional<int> Game::stageRemovalRefusal(int storey, std::int32_t gx, std::int32_t gy, std::uint8_t mask) {
    const auto& lot = *lotContent_;
    const auto& scripts = assets_.get()->buildScripts();
    const std::int32_t level = ts2::content::groundGridLevel(lot) + storey;
    const auto kindAt = [&](int q) -> std::optional<PlatformKind> {
        const auto found = scripts.platforms.find(regionAt(lot, level, gx, gy, q));
        return found != scripts.platforms.end() ? std::optional(found->second.kind) : std::nullopt;
    };
    for (int q = 0; q < 4; ++q) {
        const auto kind = kindAt(q);
        if (kind == PlatformKind::Deck || kind == PlatformKind::Foundation) {
            return kStagePlatformOnTile;
        }
    }
    std::optional<std::int32_t> shared;
    for (int q = 0; q < 4; ++q) {
        if ((mask >> q & 1) == 0) {
            continue;
        }
        const std::int32_t id = regionAt(lot, level, gx, gy, q);
        if (kindAt(q) != PlatformKind::Stage || (shared && *shared != id)) {
            return std::nullopt;
        }
        shared = id;
    }
    std::optional<int> refused;
    lotLife_->simulation().world().nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const ts2::sim::SimObject& o) {
        // The simulation's tiles run the other way round from the floor grid.
        if (!o.removed && o.tile && o.tile->y == gx && o.tile->x == gy && o.tile->level - 1 == storey && !mayStandOnStage(o)) {
            refused = kStageObjectStays;
            return true;
        }
        return false;
    });
    if (refused) {
        return refused;
    }
    startWallManager();
    const float x = static_cast<float>(gx), y = static_cast<float>(gy);
    const std::array<ts2::content::WallSegment, 4> edges{{{x, y + 1, x, y, storey}, {x + 1, y + 1, x, y + 1, storey},
                                                          {x + 1, y, x + 1, y + 1, storey}, {x, y, x + 1, y, storey}}};
    for (int q = 0; q < 4; ++q) {
        if ((mask >> q & 1) == 0) {
            continue;
        }
        const auto& piece = edges[static_cast<std::size_t>(q)];
        const auto style = wallManager_->styleOn(piece);
        const auto* fence = style ? assets_.get()->fence(*style) : nullptr;
        if (wallManager_->halfWallOn(piece, true) || wallManager_->halfWallOn(piece, false) || (fence != nullptr && !fence->halfWall)) {
            return kStageWallStays;
        }
    }
    return std::nullopt;
}

void Game::platformButton(bool down) {
    if (!lotLife_ || !lotContent_) {
        return;
    }
    if (roundCornerPicked()) {
        roundCornerButton(down);
        return;
    }
    if (down) {
        if (!platformCorner_) {
            return;
        }
        // A foundation or deck is drawn on the storey below the one the mouse is on, so its top is that
        // storey, except on the ground storey. A stage stands on the storey the mouse is on.
        PlatformCorner start = *platformCorner_;
        const auto choice = lotUi_.platformChoice();
        const bool pool = choice && choice->kind.kind == PlatformKind::Pool;
        if (pool) {
            start.level = std::max(start.level, 0);
        } else if (!(choice && choice->kind.kind == PlatformKind::Stage)) {
            start.level = std::max(start.level - 1, 0);
        }
        platformStart_ = start;
        platformCorner_ = start;
        if (!pool) {
            openStoreysTo(start.level + 1);
        }
        platformPlanned_.reset();
        if (lotEffectPlayer_) {
            if (auto poof = lotEffectPlayer_->create("build_mode_tool_poof")) {
                poof->start(false);
                poof->place(ts2::scene::EmitterPlace::at(lotLife_->scenePointAt(static_cast<float>(start.x), static_cast<float>(start.y), start.level + 1, lot_)));
                wallPoofs_.push_back(std::move(poof));
            }
        }
        if (audio_) {
            (void)audio_->playUi(pool ? "ui_build_pool_mdown" : "ui_build_deck_mdown");
        }
        return;
    }
    if (!platformStart_ || !platformCorner_) {
        return;
    }
    if (platformPlanned_ != platformCorner_) {
        planPlatform();
    }
    const auto choice = lotUi_.platformChoice();
    const PlatformCorner start = *platformStart_;
    const bool affordable = lotLife_->canPay(platformCost_);
    const bool planOk = choice && platformPlaceable_ && affordable;
    const bool pool = choice && choice->kind.kind == PlatformKind::Pool;
    const int own = pool ? start.level - 1 : start.level;
    if (planOk && platformArea_) {
        // The tool's demolish says nothing when the wall checks keep a side.
        if (platformDemolish_) {
            (void)demolishPlatform(*platformArea_, own, choice->kind.kind);
        } else {
            buildPlatform(choice->kind.product, *platformArea_, own, platformTarget_, platformCost_);
            // The view rises to the platform's top when it is lower: the storey above the ground
            // storey, or the platform's own storey higher up. A stage or pool leaves the view as it is.
            if (choice->kind.kind != PlatformKind::Stage && !pool) {
                const int top = lotView_.ground + (start.level == 0 ? 1 : start.level);
                if (lotView_.view.level < top) {
                    lotView_.changeLevel(std::min(top, lotView_.top) - lotView_.view.level, orbit_);
                }
            }
        }
    }
    // Every release puffs dust at the corner, and an accepted plan plays its sound.
    const auto at = lotLife_->scenePointAt(static_cast<float>(platformCorner_->x), static_cast<float>(platformCorner_->y), start.level + 1, lot_);
    if (lotEffectPlayer_) {
        if (auto poof = lotEffectPlayer_->create("build_mode_tool_poof")) {
            poof->start(false);
            poof->place(ts2::scene::EmitterPlace::at(at));
            wallPoofs_.push_back(std::move(poof));
        }
    }
    if (planOk && audio_) {
        (void)audio_->playUi(pool ? "ui_build_pool_mup" : "ui_build_deck_mup");
    }
    // A box that could go but costs more than the household has says so. A refused one already said why.
    const bool broke = choice && platformPlaceable_ && !affordable;
    platformStart_.reset();
    platformPlanned_.reset();
    platformArea_.reset();
    platformLabels_.hide(screen_);
    lotLife_->setToolBox(std::nullopt);
    lotLife_->setToolTiles({}, 1, true);
    if (platformTipShown_) {
        hideWorldTip();
        platformTipShown_ = false;
    }
    if (broke) {
        constexpr std::uint32_t kUiText = 0x7FA7DC7C;  // string id, leakcheck: ok
        constexpr int kCantAfford = 0x16;
        const std::string text = app::placementErrorText(
            [&](std::uint32_t table, std::uint32_t line) { return screen_.data().text(kUiText, table << 16 | line); }, kCantAfford, 0, 0);
        if (!text.empty()) {
            showWorldTip(text, lotLife_->scenePointAt(static_cast<float>(platformCorner_->x), static_cast<float>(platformCorner_->y), start.level + 1, lot_));
        }
    }
}

} // namespace app
