#include "game.hpp"
#include "platform/platform.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>
#include <map>
#include <optional>
#include <utility>

namespace app {

namespace {

// The game compares pattern names ignoring case.
bool sameName(const std::string& a, const std::string& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](char l, char r) {
        return std::tolower(static_cast<unsigned char>(l)) == std::tolower(static_cast<unsigned char>(r));
    });
}

ts2::content::WallSegment segmentOf(const ts2::sim::WallPiece& p) {
    return {p.from.x, p.from.y, p.to.x, p.to.y, p.from.level};
}

bool sameSegment(const ts2::content::WallSegment& a, const ts2::content::WallSegment& b) {
    return a.ax == b.ax && a.ay == b.ay && a.bx == b.bx && a.by == b.by && a.level == b.level;
}

// The pattern a half wall is built with, which taking its paint off puts back.
constexpr const char* kBlankPattern = "blank";
// Invisible light blockers and stage sides stand outside the room outline.
constexpr std::uint32_t kInvisibleWallStyle = 300, kStageWallStyle = 301;

// Whether the room a wall side faces can change, in an apartment.
bool facesOwnRoom(LotLife& life, const ts2::sim::WallPiece& side) {
    const auto& limits = life.limits();
    if (!limits.apartment) {
        return true;
    }
    // A little off the wall's middle, on the right of from and to.
    constexpr float kOff = 0.1f;
    const float dx = side.to.x - side.from.x, dy = side.to.y - side.from.y;
    return limits.mayChange(life.simulation().world().rooms().roomAt(side.from.level, (side.from.x + side.to.x) / 2 + dy * kOff,
                                                                     (side.from.y + side.to.y) / 2 - dx * kOff));
}

} // namespace

void Game::paintSide(const PaintedSide& side, const std::string& pattern) {
    if (side.stage) {
        wallManager_->setStageSidePattern(side.side, pattern);
    } else {
        wallManager_->setSidePattern(side.side, pattern);
    }
}

std::optional<std::string> Game::sidePatternOf(const ts2::sim::WallPiece& side) const {
    return side.type == kStageWallStyle ? wallManager_->stageSidePattern(segmentOf(side)) : wallManager_->sidePattern(segmentOf(side));
}

bool Game::planPaint(const ts2::sim::WallPiece& side, const std::string& pattern) {
    const auto& scripts = assets_.get()->buildScripts();
    const auto* fence = assets_.get()->fence(side.type);
    const bool halfWall = fence != nullptr && fence->halfWall;
    const auto style = scripts.wallStyles.find(side.type);
    // Walls, half walls and platforms' sides take paint, fences and the other kinds don't, nor a wall
    // style without mayChangeSurface.
    const bool stage = side.type == kStageWallStyle;
    const bool wall = style != scripts.wallStyles.end() && style->second.kind == ts2::content::WallStyle::Kind::Plain;
    if (!stage && !halfWall && (!wall || !style->second.mayChangeSurface)) {
        return false;
    }
    const auto segment = segmentOf(side);
    const auto current = sidePatternOf(side);
    if (!current || sameName(*current, pattern)) {
        return false;
    }
    const auto price = [&](const std::string& name) { return lotUi_.wallCoveringPrice(name).value_or(0); };
    // Putting a wall style's own pattern back sells the covering painted over for four fifths of its
    // price, rounded toward zero. A side planned already sells nothing again.
    constexpr float kSellBack = 0.8f;
    std::int32_t refund = 0;
    const auto planned = std::find_if(paintPlan_.begin(), paintPlan_.end(), [&](const PaintedSide& p) { return p.stage == stage && sameSegment(p.side, segment); });
    if (planned == paintPlan_.end()) {
        paintPlan_.push_back({segment, *current, pattern, stage});
        refund = static_cast<std::int32_t>(static_cast<float>(price(*current)) * kSellBack);
    } else {
        planned->after = pattern;
    }
    // A half wall has no pattern of its own, so it gives nothing back.
    const bool ownPattern = style != scripts.wallStyles.end() && !style->second.defaultPattern.empty() && sameName(pattern, style->second.defaultPattern);
    paintPlanCost_ += price(pattern) - (ownPattern ? refund : 0);
    paintSide({segment, {}, {}, stage}, pattern);
    return true;
}

std::optional<ts2::sim::WallPiece> Game::wallFaceAt(const std::array<float, 3>& ray) {
    const auto& eye = orbit_.camera().eye;
    // The ray passes through objects and Sims to the walls.
    const auto hit = lotPicker_.pickAmong(lot_, lotVisible_, eye, ray, [](const ts2::scene::Instance& i) {
        return i.part == ts2::scene::Part::Wall && !i.walls.empty();
    });
    if (!hit) {
        return std::nullopt;
    }
    const std::array<float, 3> point{eye[0] + ray[0] * hit->distance, eye[1] + ray[1] * hit->distance, eye[2] + ray[2] * hit->distance};
    const auto side = wallSideOf(*hit, point);
    return side ? std::optional(side->piece) : std::nullopt;
}

std::optional<Game::WallSide> Game::wallSideOf(const ts2::scene::Picker::Hit& hit, const std::array<float, 3>& point) const {
    if (!lotLife_ || !lotContent_ || !lotContent_->roomGraph || !lot_.lotWalls || hit.instance >= lot_.instances.size()) {
        return std::nullopt;
    }
    const auto& instance = lot_.instances[hit.instance];
    const int first = lot_.lotWalls->firstWall;
    if (instance.part != ts2::scene::Part::Wall || instance.walls.empty() || instance.walls.front() < first ||
        static_cast<std::size_t>(instance.walls.front() - first) >= lot_.lotWalls->walls.size()) {
        return std::nullopt;
    }
    const auto& built = lot_.lotWalls->walls[static_cast<std::size_t>(instance.walls.front() - first)];
    const auto entryOf = [](const std::vector<ts2::walllayer::Entry>& coverings, std::int32_t id) {
        const auto found = std::find_if(coverings.begin(), coverings.end(), [&](const auto& e) { return e.wall == static_cast<std::uint32_t>(id); });
        return found != coverings.end() ? &*found : nullptr;
    };
    const ts2::wallgraph::Point *a = nullptr, *b = nullptr;
    const ts2::walllayer::Entry* entry = nullptr;
    const auto* patterns = &lotContent_->wallPatterns;
    const auto& rooms = *lotContent_->roomGraph;
    if (built.stageSide) {
        if (!lotContent_->stageWalls) {
            return std::nullopt;
        }
        // The scene counts platform corners down from -1, apart from the walls' corners.
        const auto& stages = *lotContent_->stageWalls;
        const std::int32_t from = -1 - built.points[0], to = -1 - built.points[1];
        const auto section = std::find_if(stages.walls.begin(), stages.walls.end(), [&](const auto& w) { return w.from == from && w.to == to; });
        a = stages.point(from);
        b = stages.point(to);
        entry = section != stages.walls.end() ? entryOf(lotContent_->stageWallCoverings, section->id) : nullptr;
        if (entry == nullptr || a == nullptr || b == nullptr) {
            return std::nullopt;
        }
        patterns = &lotContent_->stageWallPatterns;
        const auto sameCorner = [&](const ts2::wallgraph::Point& p) {
            return std::find_if(rooms.points.begin(), rooms.points.end(), [&](const auto& q) { return q.x == p.x && q.y == p.y && q.level == p.level; });
        };
        const auto roomA = sameCorner(*a), roomB = sameCorner(*b);
        if (roomA != rooms.points.end() && roomB != rooms.points.end()) {
            const auto on = std::find_if(rooms.walls.begin(), rooms.walls.end(), [&](const auto& w) {
                return (w.from == roomA->id && w.to == roomB->id) || (w.from == roomB->id && w.to == roomA->id);
            });
            const auto* covering = on != rooms.walls.end() ? entryOf(lotContent_->wallCoverings, on->id) : nullptr;
            const auto* fence = covering != nullptr ? assets_.get()->fence(covering->type) : nullptr;
            if (covering != nullptr && covering->type != kStageWallStyle && (fence == nullptr || !fence->halfWall)) {
                const bool sameWay = on->from == roomA->id;
                a = sameWay ? &*roomA : &*roomB;
                b = sameWay ? &*roomB : &*roomA;
                entry = covering;
                patterns = &lotContent_->wallPatterns;
            }
        }
    } else {
        const auto section = std::find_if(rooms.walls.begin(), rooms.walls.end(),
                                          [&](const auto& w) { return w.from == built.points[0] && w.to == built.points[1]; });
        a = rooms.point(built.points[0]);
        b = rooms.point(built.points[1]);
        entry = section != rooms.walls.end() ? entryOf(lotContent_->wallCoverings, section->id) : nullptr;
        if (entry == nullptr || a == nullptr || b == nullptr) {
            return std::nullopt;
        }
    }
    // The wall graph's x and y are the route's y and x. A side's face is half the wall's thickness from
    // its middle, and a point nearer is on the wall's top, which has no side.
    const auto at = lotLife_->routePoint(point);
    const float dx = b->x - a->x, dy = b->y - a->y, length = std::sqrt(dx * dx + dy * dy);
    const float cross = dx * (at[0] - a->y) - dy * (at[1] - a->x);
    constexpr float kOnFace = 0.8f;
    if (length <= 0 || std::abs(cross) / length < built.halfThickness * kOnFace) {
        return std::nullopt;
    }
    const bool left = cross < 0;
    const auto pattern = patterns->find(left ? entry->left : entry->right);
    return WallSide{left ? ts2::sim::WallPiece{*a, *b, entry->type} : ts2::sim::WallPiece{*b, *a, entry->type},
                    pattern != patterns->end() ? pattern->second.name : std::string()};
}

void Game::updatePaintTool(const std::optional<std::array<float, 3>>& ray) {
    using Tool = app::LotUi::Tool;
    const auto choice = lotUi_.wallCoveringChoice();
    if (!lotLife_ || !lotContent_ || !lotContent_->roomGraph || buyTool_ != Tool::WallPaint ||
        !lotUi_.wallCoveringCategoryOpen() || !choice) {
        if (paintHover_ || !paintPlan_.empty()) {
            stopPaintTool();
        }
        return;
    }
    startWallManager();
    if (!paintOutline_) {
        // The pieces the room outline holds: every wall and fence but fence arches.
        const auto& graph = *lotContent_->roomGraph;
        const auto& arches = assets_.get()->buildScripts().fenceArches;
        std::map<std::int32_t, const ts2::wallgraph::Wall*> walls;
        for (const auto& w : graph.walls) {
            walls[w.id] = &w;
        }
        std::vector<ts2::sim::WallPiece> pieces;
        for (const auto& e : lotContent_->wallCoverings) {
            const auto w = walls.find(static_cast<std::int32_t>(e.wall));
            if (w == walls.end() || arches.contains(e.type) || e.type == kInvisibleWallStyle || e.type == kStageWallStyle) {
                continue;
            }
            const auto* from = graph.point(w->second->from);
            const auto* to = graph.point(w->second->to);
            if (from != nullptr && to != nullptr) {
                pieces.push_back({*from, *to, e.type});
            }
        }
        std::vector<ts2::sim::WallPiece> sides;
        if (lotContent_->stageWalls) {
            for (const auto& w : lotContent_->stageWalls->walls) {
                const auto* from = lotContent_->stageWalls->point(w.from);
                const auto* to = lotContent_->stageWalls->point(w.to);
                if (from != nullptr && to != nullptr) {
                    sides.push_back({*from, *to, kStageWallStyle});
                }
            }
        }
        paintOutline_ = PaintOutlines{ts2::sim::WallOutline(pieces), ts2::sim::WallOutline(sides)};
    }
    std::optional<ts2::sim::WallPiece> picked;
    if (ray && !freeCam_) {
        picked = wallFaceAt(*ray);
        if (picked && !facesOwnRoom(*lotLife_, *picked)) {
            picked.reset();
        }
    }
    const bool remove = ts2::platform::ctrlHeld();
    const bool room = ts2::platform::keyHeld(ts2::platform::Key::Shift);
    const std::string side = picked ? std::format("{} {} {} {} {} {} {}", picked->type, picked->from.x, picked->from.y, picked->from.level, picked->to.x, picked->to.y,
                                                  picked->to.level)
                                    : std::string();
    const std::string mode = std::format("{} {} {}", remove, room, choice->pattern);
    const std::string key = std::format("{}|{}|{}", side, mode, paintHeld_);
    paintHover_ = picked;
    if (key != paintPlanKey_) {
        const bool modeChanged = mode != paintPlanMode_;
        paintPlanKey_ = key;
        paintPlanMode_ = mode;
        bool changed = false;
        // Without the button held, and on a change of Ctrl or Shift, the plan starts again.
        if (!paintHeld_ || modeChanged) {
            changed = !paintPlan_.empty();
            for (auto it = paintPlan_.rbegin(); it != paintPlan_.rend(); ++it) {
                paintSide(*it, it->before);
            }
            paintPlan_.clear();
            paintPlanCost_ = 0;
        }
        if (picked) {
            // Ctrl puts the wall style's own pattern back, the blank one where it has none.
            const auto& scripts = assets_.get()->buildScripts();
            const auto style = scripts.wallStyles.find(picked->type);
            const std::string own = style != scripts.wallStyles.end() && !style->second.defaultPattern.empty() ? style->second.defaultPattern
                                                                                                           : std::string(kBlankPattern);
            const std::string pattern = remove ? own : choice->pattern;
            bool planned = false;
            if (!room) {
                planned = planPaint(*picked, pattern);
            } else {
                // Shift goes round the room from the side both ways, as far as the sides have the covering
                // the side had.
                const auto around = (picked->type == kStageWallStyle ? paintOutline_->platforms : paintOutline_->walls).around(*picked);
                const std::string was = sidePatternOf(*picked).value_or(std::string());
                const auto sameAsWas = [&](const ts2::sim::WallPiece& p) {
                    return sameName(sidePatternOf(p).value_or(std::string()), was);
                };
                std::size_t forward = 0;
                for (; forward < around.size() && sameAsWas(around[forward]); ++forward) {
                    planned = planPaint(around[forward], pattern) || planned;
                }
                for (std::size_t back = around.size(); back > forward + 1 && sameAsWas(around[back - 1]); --back) {
                    planned = planPaint(around[back - 1], pattern) || planned;
                }
            }
            changed = changed || planned;
            // As in the game, coming back to the side that sounded last is silent.
            if (planned && !remove && side != paintSoundSide_) {
                paintSoundSide_ = side;
                if (audio_) {
                    (void)audio_->playUi("ui_build_wallcovering_appear");
                }
            }
        }
        if (changed) {
            wallManager_->save();
            ts2::content::refreshRoomWalls(*lotContent_);
            redrawLotWalls();
        }
    }
    if (paintPlan_.empty()) {
        wallLabels_.hide(screen_);
    } else {
        wallLabels_.show(screen_, paintPlanCost_, !lotLife_->canPay(paintPlanCost_), std::format("{}", paintPlan_.size()), lotMouseUi_[0],
                         lotMouseUi_[1]);
    }
}

void Game::paintButton(bool down) {
    if (!lotLife_ || !lotContent_) {
        return;
    }
    paintHeld_ = down;
    paintPlanKey_.clear();
    if (down || paintPlan_.empty()) {
        return;
    }
    const std::int32_t cost = paintPlanCost_;
    if (!lotLife_->canPay(cost)) {
        for (auto it = paintPlan_.rbegin(); it != paintPlan_.rend(); ++it) {
            paintSide(*it, it->before);
        }
        paintPlan_.clear();
        paintPlanCost_ = 0;
        wallsChanged();
        if (audio_) {
            (void)audio_->playUi("ui_error");
        }
        return;
    }
    // The plan shown stays painted. A lot with no family and no Sim selected builds free.
    const std::int32_t charged = buildFree() ? 0 : cost;
    paintsDone_.push_back(std::exchange(paintPlan_, {}));
    paintPlanCost_ = 0;
    buyHand_.recordPaint(static_cast<std::uint32_t>(paintsDone_.size() - 1), charged);
    lotLife_->handPay(charged);
    // A change kept in the history plays the buy or the sell sound by what it cost.
    if (charged != 0) {
        moneyText_.show(screen_, charged, lotMouseUi_[0], lotMouseUi_[1]);
        if (audio_) {
            (void)audio_->playUi(charged > 0 ? "ui_object_buy" : "ui_object_sell");
        }
    }
    wallLabels_.hide(screen_);
}

void Game::stopPaintTool() {
    if (wallManager_ && !paintPlan_.empty()) {
        for (auto it = paintPlan_.rbegin(); it != paintPlan_.rend(); ++it) {
            paintSide(*it, it->before);
        }
        paintPlan_.clear();
        wallsChanged();
    }
    paintPlan_.clear();
    paintPlanCost_ = 0;
    paintPlanKey_.clear();
    paintPlanMode_.clear();
    paintHover_.reset();
    paintHeld_ = false;
    paintOutline_.reset();
    wallLabels_.hide(screen_);
}

void Game::togglePaint(std::uint32_t id, bool in) {
    if (!lotContent_ || id >= paintsDone_.size()) {
        return;
    }
    // A plan on show goes first, so it doesn't stay painted over what comes back.
    stopPaintTool();
    startWallManager();
    const auto& done = paintsDone_[id];
    if (in) {
        for (const auto& p : done) {
            paintSide(p, p.after);
        }
    } else {
        for (auto it = done.rbegin(); it != done.rend(); ++it) {
            paintSide(*it, it->before);
        }
    }
    wallsChanged();
}

} // namespace app
