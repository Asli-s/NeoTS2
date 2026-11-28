#include "content/stair_plan.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace ts2::content {

namespace {

constexpr float kStageLift = 0.75f;
constexpr float kEpsilon = 0.001f;
constexpr float kBelowFloor = -0.09375f;   // how far a step may sink under the floor before corners move
constexpr float kAboveFloor = 0.09375f;    // how far the last step may stand above the floor at the foot
constexpr float kRise = 0.1875f;           // each step's drop, 16 to a storey
constexpr float kStepLength = 0.25f;
constexpr int kStepsPerTile = 4;
constexpr float kPi = 3.14159265f;

// Error codes the game gives (UI text 0x89 says what each means).
constexpr int kNoFloorAtTop = 0x6D, kNoFloorAtFoot = 0x6E, kTopNotLevel = 0x6F, kGroundNotLevel = 0x70;
constexpr int kTopBlocked = 0x71, kNoRoom = 0x72, kPlaceholderBlocked = 0x73, kTopStepBlocked = 0x74;
constexpr int kStepBlocked = 0x75, kWallInWay = 0x77, kTooHigh = 0x78, kTooLow = 0x79;
constexpr int kOverPool = 0x1C, kInWater = 0x1D;

// Round half to even, as the game rounds floats to whole numbers.
int roundEven(float f) {
    return static_cast<int>(std::nearbyint(f));
}

StairPoint centreOf(const StairTile& t) {
    return {static_cast<float>(t.x) + 0.5f, static_cast<float>(t.y) + 0.5f, t.level};
}

StairTile tileOf(const StairPoint& p) {
    return {static_cast<std::int32_t>(std::floor(p.x)), static_cast<std::int32_t>(std::floor(p.y)), p.level};
}

StairTile neighbour(const StairTile& t, std::uint8_t edge) {
    switch (edge) {
    case 1: return {t.x - 1, t.y, t.level};
    case 2: return {t.x, t.y + 1, t.level};
    case 4: return {t.x + 1, t.y, t.level};
    case 8: return {t.x, t.y - 1, t.level};
    default: return t;
    }
}

std::uint8_t opposite(std::uint8_t edge) {
    switch (edge) {
    case 1: return 4;
    case 4: return 1;
    case 2: return 8;
    case 8: return 2;
    default: return edge;
    }
}

int facingOf(std::uint8_t edge) {
    switch (edge) {
    case 1: return 2;
    case 2: return 0;
    case 4: return 6;
    case 8: return 4;
    default: return 0;
    }
}

// One step along the run.
std::array<float, 2> stepOf(int facing) {
    switch (facing) {
    case 0: return {0, kStepLength};
    case 2: return {-kStepLength, 0};
    case 4: return {0, -kStepLength};
    case 6: return {kStepLength, 0};
    default: return {0, 0};
    }
}

// The tile's corners for a facing: o1 and o4 on the edge the run heads to, o2 and o3 on the back edge.
std::array<StairTile, 4> cornersFor(const StairTile& t, int facing) {
    const std::array<StairTile, 4> c{{{t.x, t.y + 1, t.level}, {t.x, t.y, t.level}, {t.x + 1, t.y, t.level}, {t.x + 1, t.y + 1, t.level}}};
    const int k = facing / 2;
    return {c[static_cast<std::size_t>(k % 4)], c[static_cast<std::size_t>((k + 1) % 4)], c[static_cast<std::size_t>((k + 2) % 4)],
            c[static_cast<std::size_t>((k + 3) % 4)]};
}

bool flat(const StairWorld& w, const StairTile& t) {
    const float a = w.cornerHeight({t.x, t.y, t.level});
    return a == w.cornerHeight({t.x + 1, t.y, t.level}) && a == w.cornerHeight({t.x, t.y + 1, t.level}) &&
           a == w.cornerHeight({t.x + 1, t.y + 1, t.level});
}

bool underWater(const StairWorld& w, const StairTile& t) {
    if (t.level != 0) {
        return false;
    }
    for (const auto& c : std::array<StairTile, 4>{{{t.x, t.y, 0}, {t.x + 1, t.y, 0}, {t.x, t.y + 1, 0}, {t.x + 1, t.y + 1, 0}}}) {
        if (w.cornerInLot(c) && w.cornerWet(c.x, c.y)) {
            return true;
        }
    }
    return false;
}

float lift(const StairWorld& w, const StairTile& corner) {
    return w.stageCorner(corner) ? kStageLift : 0.0f;
}

// Makes the tile fit the run. Mode 0 levels the tile to its higher front corner, or its lower one where
// the terrain check refuses. Mode 2 levels it to its lower back corner, or the higher one. Modes 1 and 3
// put the front corners at the lower back corner's height, or the higher one's. False when the check
// refuses a corner.
bool fitCorners(const StairWorld& w, const StairTile& t, int facing, int mode, bool apply, float* height) {
    const auto [o1, o2, o3, o4] = cornersFor(t, facing);
    const auto h = [&](const StairTile& c) { return w.cornerHeight(c); };
    std::vector<StairTile> list;
    float z = 0;
    if (mode == 0) {
        StairTile x = o1;
        if (h(o1) <= h(o4)) {
            z = h(o4);
        } else {
            z = h(o1);
            x = o4;
        }
        if (!w.cornerMay(x, z)) {
            if (x == o4) {
                x = o1;
                z = h(o4);
            } else {
                x = o4;
                z = h(o1);
            }
        }
        list = {o2, o3, x};
    } else if (mode == 2) {
        StairTile x = o2;
        if (h(o3) <= h(o2)) {
            z = h(o3);
        } else {
            z = h(o2);
            x = o3;
        }
        if (!w.cornerMay(x, z)) {
            if (x == o2) {
                x = o3;
                z = h(o2);
            } else {
                x = o2;
                z = h(o3);
            }
        }
        list = {o1, o4, x};
    } else {
        list = {o1, o4};
        z = std::min(h(o2), h(o3));
        if (!(w.cornerMay(o1, z) && w.cornerMay(o4, z))) {
            z = std::max(h(o2), h(o3));
        }
    }
    for (const auto& c : list) {
        if (!w.cornerMay(c, z)) {
            return false;
        }
        if (apply) {
            w.setCorner(c, z);
        }
    }
    if (height != nullptr) {
        *height = z;
    }
    return true;
}

bool sameLevelPoint(float a, float b) {
    return std::abs(a - b) <= std::max(std::abs(a), std::abs(b)) * 4e-6f;
}

// Whether the run from the top tile's edge `a` to the last step `b` crosses a room wall on any storey
// it spans. The top storey's line starts a quarter tile early and the bottom one's ends a quarter late.
// A wall lying on the line counts as crossing.
bool runCrossesWall(const StairWorld& w, const StairPoint& a, const StairPoint& b) {
    if (a.level == b.level && sameLevelPoint(a.x, b.x) && sameLevelPoint(a.y, b.y)) {
        return false;
    }
    const std::int32_t lo = std::min(a.level, b.level), hi = std::max(a.level, b.level);
    const float dx = b.x - a.x, dy = b.y - a.y;
    const float inv = 1.0f / std::sqrt(dx * dx + dy * dy);
    const float ux = dx * inv, uy = dy * inv;
    const auto sign = [](float v) { return v > 0 ? 1 : v < 0 ? -1 : 0; };
    const auto cross = [](float ax, float ay, float bx, float by) { return ax * by - ay * bx; };
    for (const auto& wall : w.roomWalls()) {
        if (wall.level < lo || wall.level > hi) {
            continue;
        }
        float px = a.x, py = a.y, qx = b.x, qy = b.y;
        if (wall.level == a.level) {
            px -= kStepLength * ux;
            py -= kStepLength * uy;
        }
        if (wall.level == b.level) {
            qx += kStepLength * ux;
            qy += kStepLength * uy;
        }
        const float ddx = qx - px, ddy = qy - py;
        const int s1 = sign(cross(ddx, ddy, wall.ax - px, wall.ay - py));
        const int s2 = sign(cross(ddx, ddy, wall.bx - px, wall.by - py));
        if (s1 != -s2) {
            continue;
        }
        const float ex = wall.bx - wall.ax, ey = wall.by - wall.ay;
        const int t1 = sign(cross(ex, ey, px - wall.ax, py - wall.ay));
        const float c2 = cross(ex, ey, qx - wall.ax, qy - wall.ay);
        if ((c2 > 0 && t1 == -1) || (c2 < 0 && t1 == 1) || (c2 == 0 && t1 == 0)) {
            return true;
        }
    }
    return false;
}

// Whether a wall stands on the edge the run heads over or on either diagonal of the tile.
bool tileBlockedByWall(const StairWorld& w, const StairTile& t, int facing) {
    const auto [o1, o2, o3, o4] = cornersFor(t, facing);
    const auto on = [&](const StairTile& a, const StairTile& b) {
        return w.wallOn(static_cast<float>(a.x), static_cast<float>(a.y), static_cast<float>(b.x), static_cast<float>(b.y), t.level);
    };
    return on(o1, o4) || on(o2, o4) || on(o3, o1);
}

bool edgeMatches(std::uint8_t edge, int facing) {
    return facingOf(edge) == facing;
}

void fail(std::vector<StairError>& errors, int code, const StairPoint& at) {
    errors.push_back({code, at});
}

void failAt(std::vector<StairError>& errors, int code, const StairTile& t) {
    errors.push_back({code, centreOf(t)});
}

} // namespace

std::uint8_t stairEdgeUnder(float fx, float fy) {
    if (fx <= fy) {
        return 1.0f - fx <= fy ? 2 : 1;
    }
    return 1.0f - fx <= fy ? 4 : 8;
}

std::uint8_t pickStairEdge(const StairWorld& w, const StairTile& t, std::uint8_t e, float fx, float fy) {
    if (!w.hasFloor(t)) {
        return e;
    }
    const StairTile n = neighbour(t, e);
    if (!w.hasFloor(n) || w.stageTile(t) != w.stageTile(n)) {
        return e;
    }
    std::uint8_t s1 = 0, s2 = 0;
    switch (e) {
    case 1: s1 = 2, s2 = 8; break;
    case 2: s1 = 4, s2 = 1; break;
    case 4: s1 = 8, s2 = 2; break;
    case 8: s1 = 1, s2 = 4; break;
    default: return e;
    }
    const bool fa = w.hasFloor(neighbour(t, s1)), fb = w.hasFloor(neighbour(t, s2));
    if (fa && fb) {
        return w.hasFloor(neighbour(t, opposite(e))) ? e : opposite(e);
    }
    if (fa) {
        return s2;
    }
    if (fb) {
        return s1;
    }
    switch (e) {
    case 1: return fy > 0.5f ? s1 : s2;
    case 2: return fx > 0.5f ? s1 : s2;
    case 4: return fy < 0.5f ? s1 : s2;
    default: return fx < 0.5f ? s1 : s2;
    }
}

std::optional<StairPoint> findStairBottom(const StairWorld& w, const StairProduct& product, const StairTile& t, std::uint8_t edge,
                                          bool levelGround, std::vector<StairError>& errors) {
    (void)levelGround;
    if (!w.hasFloor(t)) {
        failAt(errors, kNoFloorAtTop, t);
        return std::nullopt;
    }
    if (underWater(w, t)) {
        failAt(errors, kInWater, t);
        return std::nullopt;
    }
    int dx = 0, dy = 0;
    switch (edge) {
    case 1: dx = -1; break;
    case 2: dy = 1; break;
    case 4: dx = 1; break;
    case 8: dy = -1; break;
    default: break;
    }
    const int facing = facingOf(edge);
    float top = 0;
    if (!flat(w, t)) {
        if (!fitCorners(w, t, facing, 0, false, &top)) {
            failAt(errors, kTopNotLevel, t);
            return std::nullopt;
        }
    } else {
        top = w.floorHeight(centreOf(t));
    }
    const bool stage = w.stageTile(t);
    if (stage) {
        top += kStageLift;
    }
    if (w.pieceBlocked(product.landing, t, facing)) {
        failAt(errors, kTopBlocked, t);
        return std::nullopt;
    }
    if (tileBlockedByWall(w, t, facing)) {
        failAt(errors, kWallInWay, t);
        return std::nullopt;
    }
    const StairTile first = neighbour(t, edge);
    if (!w.tileInLot(first)) {
        failAt(errors, kStepBlocked, first);
        return std::nullopt;
    }
    int code = 0;
    StairPoint codeAt;
    bool reached = false;  // a tile whose back edge was at the run's height has been passed
    float h = top;
    StairTile cur{first.x, first.y, first.level};
    if (first.level < w.lowestLevel) {
        return std::nullopt;
    }
    do {
        if (w.tileInLot(cur)) {
            const float drop = kRise * static_cast<float>(kStepsPerTile);
            do {
                const float before = h;
                h -= drop;
                if (underWater(w, cur)) {
                    code = kInWater;
                    codeAt = centreOf(cur);
                    break;
                }
                if (w.poolBelow(cur)) {
                    code = kOverPool;
                    codeAt = centreOf(cur);
                    break;
                }
                if (w.pieceBlocked(product.step, cur, facing)) {
                    code = kNoRoom;
                    codeAt = centreOf(cur);
                    break;
                }
                if (w.hasFloor(cur)) {
                    const auto [o1, o2, o3, o4] = cornersFor(cur, facing);
                    float back2 = before, back3 = before;
                    if (!reached) {
                        // The game asks the stage question of the same back corner twice.
                        back2 = w.cornerHeight(o2) + lift(w, o2);
                        back3 = w.cornerHeight(o3) + lift(w, o2);
                    }
                    const bool s1 = w.stageCorner(o1), s4 = w.stageCorner(o4);
                    const float front1 = w.cornerHeight(o1) + (s1 ? kStageLift : 0.0f);
                    const float front4 = w.cornerHeight(o4) + (s4 ? kStageLift : 0.0f);
                    // Where the run meets this tile's front edge: the lower front corner when the other
                    // may come down to the run, else the higher one.
                    float meet = 0;
                    if (front4 <= front1) {
                        meet = !s1 && w.cornerMay(o1, h) ? front4 : front1;
                    } else {
                        meet = !s4 && w.cornerMay(o4, h) ? front1 : front4;
                    }
                    const bool backLow = back2 < before + kEpsilon || back3 < before + kEpsilon;
                    if (backLow && h - kEpsilon < meet) {
                        if (cur == StairTile{first.x, first.y, first.level}) {
                            if (!w.cornerMay(o1, h) || !w.cornerMay(o4, h)) {
                                failAt(errors, kTooLow, cur);
                                return std::nullopt;
                            }
                        } else if (flat(w, cur) || fitCorners(w, cur, facing, 1, false, nullptr)) {
                            int steps = roundEven((meet - h) / kRise);
                            if (steps > 3) {
                                steps = 4;
                            }
                            const StairPoint centre = centreOf(cur);
                            const float edgeX = centre.x + static_cast<float>(dx) * 0.5f;
                            const float edgeY = centre.y + static_cast<float>(dy) * 0.5f;
                            StairPoint target{edgeX - static_cast<float>(steps) * static_cast<float>(dx) * kStepLength,
                                              edgeY - static_cast<float>(steps) * static_cast<float>(dy) * kStepLength, cur.level};
                            if (meet + kEpsilon < std::max(back2, back3)) {
                                target = {edgeX, edgeY, cur.level};
                            }
                            const StairTile foot = tileOf({target.x + static_cast<float>(dx) * 0.5f, target.y + static_cast<float>(dy) * 0.5f, cur.level});
                            if (!w.tileInLot(foot)) {
                                failAt(errors, kNoRoom, foot);
                                return std::nullopt;
                            }
                            if (underWater(w, foot)) {
                                failAt(errors, kInWater, foot);
                                return std::nullopt;
                            }
                            if (w.poolBelow(foot)) {
                                failAt(errors, kOverPool, foot);
                                return std::nullopt;
                            }
                            if (!fitCorners(w, foot, facing, 3, false, nullptr)) {
                                failAt(errors, kNoRoom, foot);
                                return std::nullopt;
                            }
                            if (w.pieceBlocked(product.landing, foot, facing)) {
                                failAt(errors, kNoRoom, foot);
                                return std::nullopt;
                            }
                            // From a stage after a blocked tile the game keeps the point it was given,
                            // which no staircase reaches.
                            if (stage && code == kNoRoom) {
                                return StairPoint{-1, -1, 0};
                            }
                            return target;
                        } else if (!w.cornerMay(o1, h) || !w.cornerMay(o4, h)) {
                            if (code == 0) {
                                code = kGroundNotLevel;
                                codeAt = centreOf(cur);
                            }
                            break;
                        }
                        reached = true;
                    }
                }
                if (code == 0) {
                    code = kTooHigh;
                    codeAt = centreOf(cur);
                }
                cur.x += dx;
                cur.y += dy;
            } while (w.tileInLot(cur));
        }
        --cur.level;
        cur.x = first.x;
        cur.y = first.y;
        h = top;
    } while (w.lowestLevel <= cur.level);
    if (code != 0) {
        fail(errors, code, codeAt);
    }
    return std::nullopt;
}

bool buildStairs(const StairWorld& w, const StairProduct& product, const StairTile& t, std::uint8_t edge, bool wholeTiles,
                 const StairPoint& target, bool levelGround, const AddStairPiece* add, std::vector<StairError>& errors) {
    const std::uint32_t bottomStep = product.bottomStep != 0 ? product.bottomStep : product.step;
    const std::int32_t price = product.stepPrice;
    const StairTile targetTile = tileOf(target);
    if (!w.hasFloor(t)) {
        failAt(errors, kNoFloorAtTop, t);
        return false;
    }
    if (targetTile == t) {
        failAt(errors, kTooLow, t);
        return false;
    }
    if (!(targetTile.x == t.x || targetTile.y == t.y || target.level == 0)) {
        failAt(errors, kNoRoom, targetTile);
        return false;
    }
    // On the ground storey the point under the cursor may not be in pond water.
    if (target.level == 0 && w.cornerWet(static_cast<std::int32_t>(target.x), static_cast<std::int32_t>(target.y))) {
        failAt(errors, kNoRoom, targetTile);
        return false;
    }
    StairPoint topPoint = centreOf(t);
    const bool stage = w.stageTile(t);
    const float vx = target.x - topPoint.x, vy = target.y - topPoint.y;
    const float turns = (std::atan2(vy, vx) - kPi / 2) * (1.0f / (2 * kPi)) * 4.0f;
    const int quarter = ((roundEven(turns) % 4) + 4) % 4;
    const int facing = quarter * 2;
    if (!edgeMatches(edge, facing)) {
        failAt(errors, kNoRoom, targetTile);
        return false;
    }
    const float f = (std::sqrt(vx * vx + vy * vy) - 0.5f) * 4.0f;
    int n = roundEven(0.5f + f);
    if (f == static_cast<float>(n - 1)) {
        n -= 1;
    }
    if (wholeTiles) {
        n = (n + 3) / 4 * 4;
    }
    const auto [sx, sy] = stepOf(facing);
    StairPoint pos{topPoint.x + 2 * sx, topPoint.y + 2 * sy, target.level};
    const StairPoint runStart{pos.x, pos.y, t.level};
    if (!flat(w, t) && levelGround && !fitCorners(w, t, facing, 0, true, nullptr)) {
        failAt(errors, kTopNotLevel, t);
        return false;
    }
    if (add != nullptr && !(*add)({product.landing, centreOf(t), facing, 0, 0, false, std::nullopt})) {
        fail(errors, kTopBlocked, centreOf(t));
        return false;
    }
    float h = w.floorHeight(centreOf(t)) + (stage ? kStageLift : 0.0f);
    float remaining = 0;
    StairPoint previous = pos;
    StairTile footTile = tileOf({pos.x + sx, pos.y + sy, target.level});
    for (int i = 0; i < n; ++i) {
        pos.x += sx;
        pos.y += sy;
        h -= kRise;
        float above = h - w.floorHeight(pos);
        if (above + kEpsilon < kStageLift) {
            const float fx = pos.x - std::floor(pos.x), fy = pos.y - std::floor(pos.y);
            if (w.stageQuarter(tileOf(pos), stairEdgeUnder(fx, fy))) {
                fail(errors, kTooLow, pos);
                return false;
            }
        }
        const StairPoint e1{pos.x - (facing == 0 || facing == 4 ? 0.5f : 0.0f), pos.y - (facing == 2 || facing == 6 ? 0.5f : 0.0f), pos.level};
        const StairPoint e2{pos.x + (facing == 0 || facing == 4 ? 0.5f : 0.0f), pos.y + (facing == 2 || facing == 6 ? 0.5f : 0.0f), pos.level};
        const float h1 = w.floorHeight(e1), h2 = w.floorHeight(e2);
        const int next = i + 1;
        if (next == n || h - h1 < kBelowFloor || h - h2 < kBelowFloor) {
            if (next == n) {
                // The last step: the corners of the tile past it come to its height where allowed.
                footTile = tileOf({pos.x + sx, pos.y + sy, pos.level});
                for (const auto& c : std::array<StairTile, 4>{{{footTile.x, footTile.y, footTile.level},
                                                              {footTile.x + 1, footTile.y, footTile.level},
                                                              {footTile.x, footTile.y + 1, footTile.level},
                                                              {footTile.x + 1, footTile.y + 1, footTile.level}}}) {
                    if (levelGround && w.cornerMay(c, h)) {
                        w.setCorner(c, h);
                    }
                }
            } else {
                // A step sinking under the floor: the tile's corners come to the run's heights.
                const auto [o1, o2, o3, o4] = cornersFor(tileOf(pos), facing);
                const int k = i % 4;
                const StairPoint at{previous.x + 2 * sx, previous.y + 2 * sy, previous.level};
                const auto bring = [&](const StairTile& c, float z) {
                    if (z == w.cornerHeight(c)) {
                        return true;
                    }
                    if (!levelGround || !w.cornerMay(c, z)) {
                        failAt(errors, kGroundNotLevel, tileOf(at));
                        return false;
                    }
                    w.setCorner(c, z);
                    return true;
                };
                const float front = h - static_cast<float>(3 - k) * kRise;
                if (!bring(o1, front) || !bring(o4, front)) {
                    return false;
                }
                if (k != 0) {
                    const float back = static_cast<float>(k) * kRise + h;
                    if (!bring(o2, back) || !bring(o3, back)) {
                        return false;
                    }
                }
            }
            above = h - w.floorHeight(pos);
        }
        if (i == 0) {
            const StairPoint at{pos.x, pos.y, t.level};
            if (add != nullptr && !(*add)({product.topStep, at, facing, h, price, true, std::nullopt})) {
                fail(errors, kTopStepBlocked, at);
                return false;
            }
        } else {
            const std::uint32_t piece = i >= n - 1 ? bottomStep : product.step;
            if (add != nullptr && !(*add)({piece, pos, facing, h, price, true, std::nullopt})) {
                fail(errors, kStepBlocked, pos);
                return false;
            }
        }
        // A cut-out piece on each storey the run passes, at each tile's middle step.
        if (target.level != t.level && i % 4 == 2) {
            const std::int16_t flags = i / 4 > 0 ? 0x400 : 0;
            std::int32_t from = t.level, to = target.level - 1;
            if (!(t.level < target.level)) {
                from = target.level + 1;
                to = t.level;
            }
            for (std::int32_t k = from; k <= to; ++k) {
                const StairPoint at{pos.x, pos.y, k};
                if (add != nullptr && !(*add)({product.placeholder, at, facing, 0, 0, false, flags})) {
                    fail(errors, kPlaceholderBlocked, at);
                    return false;
                }
            }
        }
        previous = pos;
        remaining = above;
    }
    // The game reads the foot tile's whole numbers as a point here, so it asks about the corner at
    // (0, 0) of the target's storey.
    if (w.stageCorner({0, 0, footTile.level})) {
        remaining -= kStageLift;
    }
    const StairPoint end{previous.x + 2 * sx, previous.y + 2 * sy, target.level};
    const StairTile endTile = tileOf(end);
    if (!w.hasFloor(endTile)) {
        failAt(errors, kNoFloorAtFoot, endTile);
        return false;
    }
    if (w.poolBelow(endTile)) {
        failAt(errors, kNoFloorAtFoot, endTile);
        return false;
    }
    if (remaining > kAboveFloor) {
        fail(errors, kTooHigh, end);
        return false;
    }
    if (runCrossesWall(w, runStart, previous)) {
        fail(errors, kWallInWay, end);
        return false;
    }
    if (!flat(w, endTile) && levelGround && !fitCorners(w, endTile, facing, 3, true, nullptr)) {
        failAt(errors, kGroundNotLevel, endTile);
        return false;
    }
    if (add != nullptr && !(*add)({product.landing, end, (facing + 4) % 8, 0, 0, false, std::nullopt})) {
        fail(errors, kNoRoom, end);
        return false;
    }
    return true;
}

bool buildStairsDown(const StairWorld& w, const StairProduct& product, const StairTile& tile, std::uint8_t edge, bool levelGround,
                     const AddStairPiece* add, std::vector<StairError>& errors) {
    const auto bottom = findStairBottom(w, product, tile, edge, levelGround, errors);
    if (!bottom) {
        return false;
    }
    return buildStairs(w, product, tile, edge, false, *bottom, levelGround, add, errors);
}

} // namespace ts2::content
