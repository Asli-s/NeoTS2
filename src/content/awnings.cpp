#include "awnings.hpp"

#include "content/lot.hpp"
#include "content/wall_manager.hpp"

#include <algorithm>
#include <memory>
#include <set>
#include <tuple>
#include <utility>

namespace ts2::content {

namespace {

constexpr float kPostInset = 1.0f / 16;

// Sides and corners of a tile are eighths of a circle to the left, starting at +y: 0 the +y side, 1 the
// -x +y corner, 2 the -x side and so on. These are the steps to the tiles across them.
constexpr std::array<std::array<int, 2>, 8> kSteps{{{0, 1}, {-1, 1}, {-1, 0}, {-1, -1}, {0, -1}, {1, -1}, {1, 0}, {1, 1}}};

constexpr std::size_t wrapped(int eighth) { return static_cast<std::size_t>(eighth & 7); }

// What each shape takes around the tile, four bits for each side and corner (see aroundShift): 1 no awning
// across it, 2 an awning, 4 a wall there. The first shape that takes everything around is used.
constexpr std::array<std::uint32_t, kAwningShapes> kShapeTakes{
    0x66666666, 0x12121212, 0x12666662, 0x66666212, 0x66621266, 0x62126666, 0x71766666, 0x76666671, 0x66667176, 0x66717666,
    0x12126662, 0x12666212, 0x66621212, 0x62121266, 0x31766671, 0x76667131, 0x66713176, 0x71317666, 0x76717671, 0x71767176,
    0x12123132, 0x12313212, 0x31321212, 0x32121231, 0x31313212, 0x31321231, 0x32123131, 0x12313132, 0x31312221, 0x31222131,
    0x22213131, 0x21313122, 0x31316661, 0x31666131, 0x66613131, 0x61313166, 0x31317671, 0x31767131, 0x76713131, 0x71313176};
constexpr std::uint32_t aroundShift(int eighth) { return 4 * static_cast<std::uint32_t>(wrapped(eighth + 6)); }

// A corner's place in its tile.
constexpr std::array<int, 2> cornerOffset(int corner) {
    const auto& step = kSteps[wrapped(corner)];
    return {step[0] > 0 ? 1 : 0, step[1] > 0 ? 1 : 0};
}

AwningTile across(const AwningTile& t, int eighth, int times = 1) {
    const auto& step = kSteps[wrapped(eighth)];
    return {t.x + step[0] * times, t.y + step[1] * times, t.level};
}

std::array<std::int32_t, 2> cornerPoint(const AwningTile& t, int corner) {
    const auto o = cornerOffset(corner);
    return {t.x + o[0], t.y + o[1]};
}

// Where a post stands at `at`, a little towards the middle of a tile that has `at` as its `corner`.
std::array<float, 2> postAt(const std::array<std::int32_t, 2>& at, int corner) {
    const auto& step = kSteps[wrapped(corner)];
    return {static_cast<float>(at[0]) - kPostInset * static_cast<float>(step[0]), static_cast<float>(at[1]) - kPostInset * static_cast<float>(step[1])};
}

std::array<float, 2> postAt(const AwningTile& t, int corner) {
    return postAt(cornerPoint(t, corner), corner);
}

} // namespace

AwningPiece awningPiece(std::int32_t shape) {
    if (shape < 2 || shape >= kAwningShapes) {
        return {shape == 1 ? AwningModel::HCross : AwningModel::Tile, 0};
    }
    // HExt has two shapes, and every other model some fours, one for each quarter turn.
    if (shape == 18 || shape == 19) {
        return {AwningModel::HExt, shape == 18 ? 0 : 6};
    }
    if (shape < 18) {
        constexpr std::array models{AwningModel::QCross, AwningModel::QExt, AwningModel::QT, AwningModel::QCap};
        return {models[static_cast<std::size_t>((shape - 2) / 4)], (shape - 2) % 4 * 2};
    }
    return {shape < 24 ? AwningModel::HT : shape < 28 ? AwningModel::HCorner : AwningModel::HCap, shape % 4 * 2};
}

std::int32_t Awnings::awningAt(const AwningTile& t) const {
    if (grid_.elementSize != 8 || !grid_.contains(t.level, t.x, t.y)) {
        return -1;
    }
    return static_cast<std::int32_t>(grid_.u32(t.level, t.x, t.y, 0));
}

std::int32_t Awnings::shapeAt(const AwningTile& t) const {
    if (awningAt(t) == -1) {
        return -1;
    }
    const auto saved = static_cast<std::int32_t>(grid_.u32(t.level, t.x, t.y, 1));
    return saved >= 0 && saved < kAwningShapes ? saved : computeShape(t);
}

std::optional<AwningPiece> Awnings::pieceAt(const AwningTile& t) const {
    const std::int32_t shape = shapeAt(t);
    return shape >= 0 ? std::optional(awningPiece(shape)) : std::nullopt;
}

bool Awnings::hasModel(const AwningTile& t, AwningModel model) const {
    const auto piece = pieceAt(t);
    return piece && piece->model == model;
}

bool Awnings::wallBetween(const AwningTile& t, int corner, int other) const {
    return wall_(cornerPoint(t, corner), cornerPoint(t, other), t.level);
}

// The wall bits around a tile, as kShapeTakes has them. A corner counts when two of the four walls that can
// meet there do, unless they are one of the tile's sides and the wall going on round the corner from it.
std::uint32_t Awnings::wallsAround(const AwningTile& t) const {
    std::uint32_t walls = 0;
    const auto side = [&](int direction) { return wallBetween(t, direction - 1, direction + 1); };
    for (int corner = 1; corner < 8; corner += 2) {
        const bool before = side(corner - 1), after = side(corner + 1);
        if (before) {
            walls |= 4u << aroundShift(corner - 1);
        }
        const auto at = cornerPoint(t, corner);
        const auto goesOn = [&](int direction) {
            const auto& step = kSteps[wrapped(direction)];
            return wall_(at, {at[0] + step[0], at[1] + step[1]}, t.level);
        };
        const bool beforeGoesOn = goesOn(corner + 1), afterGoesOn = goesOn(corner - 1);
        if ((before && after) || (before && beforeGoesOn) || (after && afterGoesOn) || (beforeGoesOn && afterGoesOn)) {
            walls |= 4u << aroundShift(corner);
        }
    }
    return walls;
}

std::int32_t Awnings::computeShape(const AwningTile& t) const {
    std::uint32_t around = wallsAround(t);
    for (int e = 0; e < 8; ++e) {
        if (awningAt(across(t, e)) != -1) {
            around |= 2u << aroundShift(e);
        } else if ((around & (4u << aroundShift(e))) == 0) {
            around |= 1u << aroundShift(e);
        }
    }
    const auto shape = std::find_if(kShapeTakes.begin(), kShapeTakes.end(), [&](std::uint32_t takes) { return (takes & around) == around; });
    return shape != kShapeTakes.end() ? static_cast<std::int32_t>(shape - kShapeTakes.begin()) : -1;
}

std::vector<std::array<float, 2>> Awnings::posts(const AwningTile& t) const {
    const auto piece = pieceAt(t);
    if (!piece) {
        return {};
    }
    const int d = piece->direction;
    switch (piece->model) {
    case AwningModel::HCross:
    case AwningModel::HT:
        return {postAt(t, 1), postAt(t, 3), postAt(t, 5), postAt(t, 7)};
    case AwningModel::QCross:
        return {postAt(t, d + 1)};
    case AwningModel::QT:
        return {postAt(t, d + 1), postAt(t, d + 7)};
    case AwningModel::HCap:
        if (wallBetween(t, d + 3, d + 5)) {
            return {};
        }
        return {postAt(t, d + 1), postAt(t, d + 7)};
    case AwningModel::QCap:
        return capPosts(t, d);
    case AwningModel::HCorner:
        return halfCornerPosts(t, d);
    default:
        return {};
    }
}

// A corner tile's posts stand at the two ends of its slanted side. Where the slanted side of another corner
// goes on from an end, or next but one to it, the two share posts. A wall along the tile's straight sides
// holds the awning up, and then there are none.
std::vector<std::array<float, 2>> Awnings::capPosts(const AwningTile& t, int d) const {
    const auto middle = cornerPoint(t, d + 5), first = cornerPoint(t, d + 3);
    const std::array<std::int32_t, 2> beyond{2 * middle[0] - first[0], 2 * middle[1] - first[1]};
    if (wallBetween(t, d + 3, d + 5) || wallBetween(t, d + 5, d + 7) || wall_(middle, beyond, t.level)) {
        return {};
    }
    const auto a = postAt(first, d + 1), b = postAt(cornerPoint(t, d + 7), d + 1);
    const bool besideA = hasModel(across(t, d + 4), AwningModel::QCap), besideB = hasModel(across(t, d + 6), AwningModel::QCap);
    const bool keepA = !besideA && !hasModel(across(t, d + 4, 2), AwningModel::QCap);
    const bool keepB = !besideB && !hasModel(across(t, d + 6, 2), AwningModel::QCap);
    if (keepA && keepB) {
        return {a, b};
    }
    if (keepA || keepB) {
        return {keepA ? a : b};
    }
    // With neither to keep, one stays: the end away from the corner tile right beside this one, and
    // without such a tile the end that depends on which way this one is turned.
    const bool alongX = (d & 2) != 0;
    return {besideA || (!besideB && !alongX) ? b : a};
}

// How many of the two tiles behind a half corner's slanted side are half corners too.
int Awnings::halfCornersBeside(const AwningTile& t, int d) const {
    return (hasModel(across(t, d + 2), AwningModel::HCorner) ? 1 : 0) + (hasModel(across(t, d + 4), AwningModel::HCorner) ? 1 : 0);
}

// A half corner's posts stand at three of its corners, shared with the half corners and HT tiles around.
std::vector<std::array<float, 2>> Awnings::halfCornerPosts(const AwningTile& t, int d) const {
    std::array<bool, 3> keep{true, true, true};
    const int beside = halfCornersBeside(t, d);
    for (const std::size_t i : {std::size_t{0}, std::size_t{1}}) {
        const auto next = across(t, d + 2 + 2 * static_cast<int>(i));
        const auto piece = pieceAt(next);
        bool shared = piece && piece->model == AwningModel::HT;
        if (piece && piece->model == AwningModel::HCorner) {
            // Of two half corners sharing a side, the one with more around it keeps the posts.
            const bool itsTurnFirst = piece->direction < d;
            shared = halfCornersBeside(next, piece->direction) == 2 ? beside != 2 || itsTurnFirst : beside != 2 && itsTurnFirst;
        }
        if (shared) {
            keep[i] = keep[i + 1] = false;
        }
    }
    std::vector<std::array<float, 2>> posts;
    for (std::size_t i = 0; i < keep.size(); ++i) {
        const int corner = (d + 1 + 2 * static_cast<int>(i)) & 7;
        const auto diagonal = across(t, corner);
        const auto piece = keep[i] ? pieceAt(diagonal) : std::nullopt;
        const bool itsPost = piece && (piece->model == AwningModel::HT ||
                                       ((corner == 1 || corner == 7) && halfCornersBeside(diagonal, piece->direction) == 2));
        if (keep[i] && !itsPost) {
            posts.push_back(postAt(t, corner));
        }
    }
    return posts;
}

Awnings::WallBetween awningWalls(const Lot& lot) {
    constexpr std::uint32_t kWallGraph = 24, kPlainWall = 1, kAtticWall = 3;
    using Side = std::tuple<int, std::int32_t, std::int32_t, std::int32_t, std::int32_t>;
    auto sides = std::make_shared<std::set<Side>>();
    if (const auto graph = lot.wallLayers.find(kWallGraph); graph != lot.wallLayers.end()) {
        std::set<std::int32_t> walls;
        for (const auto& c : lot.savedWallCoverings) {
            if (c.type == kPlainWall || c.type == kAtticWall) {
                walls.insert(static_cast<std::int32_t>(c.wall));
            }
        }
        const wallgraph::PointIndex pointById(graph->second);
        for (const auto& w : graph->second.walls) {
            const auto *a = pointById(w.from), *b = pointById(w.to);
            if (!walls.contains(w.id) || a == nullptr || b == nullptr || !usableCoordinate(a->x) || !usableCoordinate(a->y) ||
                !usableCoordinate(b->x) || !usableCoordinate(b->y)) {
                continue;
            }
            const std::array from{static_cast<std::int32_t>(a->x), static_cast<std::int32_t>(a->y)};
            const std::array to{static_cast<std::int32_t>(b->x), static_cast<std::int32_t>(b->y)};
            const int level = gridIndex(lot, a->level);
            sides->insert({level, from[0], from[1], to[0], to[1]});
            sides->insert({level, to[0], to[1], from[0], from[1]});
        }
    }
    return [sides = std::shared_ptr<const std::set<Side>>(std::move(sides))](const std::array<std::int32_t, 2>& a,
                                                                              const std::array<std::int32_t, 2>& b, std::int32_t level) {
        return sides->contains({level, a[0], a[1], b[0], b[1]});
    };
}

std::map<std::int32_t, std::vector<std::array<float, 2>>> awningPosts(const Lot& lot) {
    std::map<std::int32_t, std::vector<std::array<float, 2>>> found;
    const auto grid = lot.grids.find(kAwningGridInstance);
    if (grid == lot.grids.end() || grid->second.elementSize != 2 * sizeof(std::int32_t)) {
        return found;
    }
    constexpr std::int32_t kMostLevels = 64;  // for broken files
    const std::int32_t firstLevel = lot.roomGraph ? std::clamp(lot.roomGraph->firstLevel, -kMostLevels, kMostLevels) : 0;
    const Awnings awnings(grid->second, awningWalls(lot));
    const auto& g = grid->second;
    for (std::int32_t level = 0; g.contains(level, 0, 0); ++level) {
        for (std::int32_t x = 0; g.contains(level, x, 0); ++x) {
            for (std::int32_t y = 0; g.contains(level, x, y); ++y) {
                if (awnings.awningAt({x, y, level}) == -1) {
                    continue;
                }
                for (const auto& post : awnings.posts({x, y, level})) {
                    found[level + firstLevel].push_back(post);
                }
            }
        }
    }
    return found;
}

} // namespace ts2::content
