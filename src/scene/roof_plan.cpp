#include "scene/roof_plan.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <utility>

namespace ts2::scene {

namespace {

// The roofs.txt ids of the saved types the Roof tool can draw.
constexpr std::pair<std::uint32_t, std::uint32_t> kStyleTypes[] = {
    {0, 1},   {1, 2},   {2, 3},   {3, 4},   {4, 5},   {5, 6},   {12, 7},  {17, 7},  {13, 8},  {14, 9},  {15, 9},  {16, 9},
    {18, 10}, {19, 11}, {20, 12}, {21, 13}, {22, 14}, {23, 15}, {24, 15}, {25, 15}, {26, 16}, {27, 17}, {28, 18}, {29, 19}, {30, 20}, {31, 21}};
constexpr std::uint32_t kMansardStyle = 5, kHip = 5, kMansard = 6;

using Corners = std::array<std::array<float, 2>, 4>;

// A rectangle's corners, moved in by `inset`.
Corners rectangle(float x0, float y0, float x1, float y1, float inset) {
    const float lx = std::min(x0, x1) + inset, hx = std::max(x0, x1) - inset, ly = std::min(y0, y1) + inset, hy = std::max(y0, y1) - inset;
    return {{{lx, ly}, {hx, ly}, {hx, hy}, {lx, hy}}};
}

// Whether one of `a`'s sides has all of `b` beyond it. Both go round counterclockwise.
bool sideBetween(const Corners& a, const Corners& b) {
    for (std::size_t i = 0; i < a.size(); ++i) {
        const auto &p = a[i], &q = a[(i + 1) % a.size()];
        if (std::ranges::all_of(b, [&](const auto& c) { return (c[0] - p[0]) * (q[1] - p[1]) - (c[1] - p[1]) * (q[0] - p[0]) > 0; })) {
            return true;
        }
    }
    return false;
}

// A greenhouse roof's heights: a gable at 45 degrees whatever slope is saved, its ridge along y when
// square, a little above the floor with no drop at the eaves.
std::optional<RoofGrid> greenhouseGrid(roofs::Roof roof, float floor) {
    constexpr std::uint32_t kGableAcross = 3, kGable = 4;
    constexpr float kRaise = 0.1f;
    const bool square = std::abs(roof.x1 - roof.x0) == std::abs(roof.y1 - roof.y0);
    roof.type = square ? kGableAcross : kGable;
    roof.slope = 0.5f;
    auto grid = RoofGrid::of(roof, floor);
    if (grid) {
        grid->type = static_cast<int>(kGreenhouseRoof);
        grid->eave += floor + kRaise - grid->z(0, 0, 0);
    }
    return grid;
}

// Whether two roofs stand at the same height, to within rounding.
bool sameHeight(float a, float b) { return std::abs(a - b) <= 4e-6f * std::max({1.0f, std::abs(a), std::abs(b)}); }

} // namespace

std::optional<std::uint32_t> roofTypeFor(std::uint32_t style, float dx, float dy) {
    if (style == kMansardStyle && (std::abs(dx) < kMansardSide || std::abs(dy) < kMansardSide)) {
        return kHip;
    }
    const auto* found = std::ranges::find(kStyleTypes, style, &std::pair<std::uint32_t, std::uint32_t>::first);
    return found != std::end(kStyleTypes) ? std::optional(found->second) : std::nullopt;
}

std::optional<std::uint32_t> roofStyleOf(std::uint32_t type) {
    const auto* found = std::ranges::find(kStyleTypes, type, &std::pair<std::uint32_t, std::uint32_t>::second);
    return found != std::end(kStyleTypes) ? std::optional(found->first) : std::nullopt;
}

std::int32_t dormerWidth(std::uint32_t style) {
    constexpr std::uint32_t kFirst = 6, kLast = 11, kWidths = 3;
    return style >= kFirst && style <= kLast ? static_cast<std::int32_t>((style - kFirst) % kWidths) + 1 : 0;
}

std::optional<roofs::Roof> dormerRoof(std::uint32_t style, std::int32_t x, std::int32_t y, std::int32_t level, int turn) {
    constexpr std::uint32_t kFirstHipped = 9, kGable = 4;
    const std::int32_t width = dormerWidth(style), length = width + 2;
    if (width == 0) {
        return std::nullopt;
    }
    const bool alongX = turn % 2 != 0;
    const std::int32_t x0 = turn == 1 ? x - length : x, y0 = turn == 2 ? y - length : y;
    roofs::Roof roof;
    roof.x0 = static_cast<float>(x0);
    roof.y0 = static_cast<float>(y0);
    roof.x1 = static_cast<float>(x0 + (alongX ? length : width));
    roof.y1 = static_cast<float>(y0 + (alongX ? width : length));
    roof.level0 = roof.level1 = level + 1;
    roof.type = style < kFirstHipped ? kGable : kHip;
    roof.extra = style;
    return roof;
}

std::int64_t roofCost(const roofs::Roof& roof, std::int32_t tilePrice) {
    return std::int64_t{static_cast<std::int32_t>(std::abs(roof.x1 - roof.x0) * std::abs(roof.y1 - roof.y0))} * tilePrice;
}

std::vector<content::WallSegment> dormerSides(const roofs::Roof& roof) {
    std::vector<content::WallSegment> sides;
    const std::int32_t level = roof.level0 - 1;
    for (const float x : {roof.x0, roof.x1}) {
        for (float y = roof.y0; y < roof.y1; ++y) {
            sides.push_back({x, y, x, y + 1, level});
        }
    }
    for (const float y : {roof.y0, roof.y1}) {
        for (float x = roof.x0; x < roof.x1; ++x) {
            sides.push_back({x, y, x + 1, y, level});
        }
    }
    return sides;
}

RoofHeights::RoofHeights(const content::Lot& lot, const content::PagodaTuning& pagodas) : lot_(lot), pagodas_(pagodas), heights_(lot) {
    for (const auto& roof : lot.roofs) {
        if (auto known = shape(roof)) {
            roofs_.push_back(std::move(*known));
        } else if (sensibleRoof(roof)) {
            constexpr float kOverhang = 0.5f;
            boxes_.push_back({roof.level0, std::min(roof.x0, roof.x1) - kOverhang, std::min(roof.y0, roof.y1) - kOverhang,
                              std::max(roof.x0, roof.x1) + kOverhang, std::max(roof.y0, roof.y1) + kOverhang});
        }
    }
}

bool LotRoof::inGrid(float x, float y) const { return grid ? grid->inGrid(x, y) : diagonal ? diagonal->inGrid(x, y) : round && round->inGrid(x, y); }

float LotRoof::heightFrom(float x, float y, std::int32_t fromLevel) const {
    return grid ? grid->heightFrom(x, y, fromLevel) : diagonal ? diagonal->heightFrom(x, y, fromLevel)
                                                  : round    ? round->heightFrom(x, y, fromLevel)
                                                             : std::numeric_limits<float>::lowest();
}

bool LotRoof::overTile(std::int32_t x, std::int32_t y) const {
    const auto fx = static_cast<float>(x), fy = static_cast<float>(y);
    // A diagonal roof looks only at the tiles whose low corner is within its walls.
    return inGrid(fx + 0.5f, fy + 0.5f) && (!diagonal || diagonal->inWalls(fx, fy));
}

std::array<std::array<float, 2>, 4> LotRoof::corners() const {
    if (grid) {
        return rectangle(grid->rectMinX, grid->rectMinY, grid->rectMaxX, grid->rectMaxY, 0);
    }
    if (diagonal) {
        const auto& [left, bottom, right, top] = diagonal->walls;
        return {left, bottom, right, top};
    }
    constexpr float kOverhang = 0.5f;
    return round ? rectangle(round->minX, round->minY, round->maxX, round->maxY, kOverhang) : Corners{};
}

bool overlapsGreenhouse(const roofs::Roof& roof, const LotRoof& shape, const std::vector<LotRoof>& others) {
    constexpr float kEdgeToEdge = 0.1f;
    const bool glass = roof.type == kGreenhouseRoof;
    // A spire is tested by the rectangle it was drawn with, though it reaches a tile further.
    const Corners mine = shape.diagonal ? shape.corners() : rectangle(roof.x0, roof.y0, roof.x1, roof.y1, 0);
    return std::ranges::any_of(others, [&](const LotRoof& r) {
        const bool tested = glass ? r.level >= std::max(roof.level0 - 1, 0) && r.level <= roof.level0 + 2
                                  : r.level == roof.level0 && r.grid && r.grid->type == static_cast<int>(kGreenhouseRoof);
        if (!tested) {
            return false;
        }
        Corners its = r.corners();
        if (!r.diagonal) {
            its = rectangle(its[0][0], its[0][1], its[2][0], its[2][1], kEdgeToEdge);
        }
        return !sideBetween(mine, its) && !sideBetween(its, mine);
    });
}

std::optional<LotRoof> LotRoof::of(const roofs::Roof& roof, const content::Lot& lot, const Heights& heights, const content::PagodaTuning* pagodas) {
    if (!sensibleRoof(roof)) {
        return std::nullopt;
    }
    const auto floorAt = [&](float x, float y) { return heights.corner(content::gridIndex(lot, roof.level0), x, y); };
    LotRoof out{roof.id, roof.level0, RoofGrid::of(roof, floorAt(roof.x0, roof.y0), pagodas), std::nullopt, std::nullopt};
    constexpr std::uint32_t kFirstPagoda = 19, kSpire = 9;
    if (DiagonalRoof::hasType(roof.type) && (pagodas != nullptr || roof.type < kFirstPagoda)) {
        // A diagonal roof stands on the floor at its first corner's whole tile.
        out.diagonal = DiagonalRoof::of(roof, floorAt(std::trunc(roof.x0), std::trunc(roof.y0)), pagodas != nullptr ? *pagodas : content::PagodaTuning{});
    }
    if (roof.type == kGreenhouseRoof) {
        out.grid = greenhouseGrid(roof, floorAt(roof.x0, roof.y0));
    }
    const auto* floor = heights.grid();
    const auto tiles = [&](int corners) { return floor != nullptr ? static_cast<float>(corners - 1) : std::numeric_limits<float>::max(); };
    out.round = RoundRoof::of(roof, tiles(floor != nullptr ? floor->width : 0), tiles(floor != nullptr ? floor->height : 0));
    if (out.round) {
        // Cones and domes stand on the floor at their first corner's whole tile. A spire stands on the floor at its middle.
        out.round->base = roof.type == kSpire ? floorAt(std::nearbyint((roof.x0 + roof.x1) * 0.5f), std::nearbyint((roof.y0 + roof.y1) * 0.5f))
                                              : floorAt(std::trunc(roof.x0), std::trunc(roof.y0));
    }
    return out.grid || out.diagonal || out.round ? std::optional(std::move(out)) : std::nullopt;
}

const LotRoof* RoofHeights::find(std::uint32_t id) const {
    const auto found = std::ranges::find(roofs_, id, &LotRoof::id);
    return found != roofs_.end() ? &*found : nullptr;
}

bool RoofHeights::covers(float x, float y, std::int32_t level) const {
    return std::ranges::any_of(roofs_, [&](const LotRoof& r) { return r.level == level && r.inGrid(x, y); }) ||
           std::ranges::any_of(boxes_, [&](const Box& b) { return b.level == level && x >= b.x0 && x <= b.x1 && y >= b.y0 && y <= b.y1; });
}

float RoofHeights::highest(float x, float y, std::int32_t level) const {
    float h = 0;
    for (const auto& r : roofs_) {
        if (r.level == level) {
            h = std::max(h, r.heightFrom(x, y, level));
        }
    }
    return h;
}

std::vector<std::uint32_t> RoofHeights::at(float x, float y, std::int32_t level, float h) const {
    std::vector<std::uint32_t> out;
    for (const auto& r : roofs_) {
        if (r.level == level && r.inGrid(x, y) && sameHeight(r.heightFrom(x, y, level), h)) {
            out.push_back(r.id);
        }
    }
    return out;
}

namespace {

// The ends of a straight roof.
std::vector<content::WallSegment> straightEnds(const RoofGrid& roof) {
    std::vector<content::WallSegment> out;
    if (roof.type == static_cast<int>(kGreenhouseRoof)) {
        return out;  // its ends are glass
    }
    const auto alongY = [&](float x) {
        for (float y = roof.rectMinY; y + 1 <= roof.rectMaxY; ++y) {
            out.push_back({x, y, x, y + 1, roof.level});
        }
    };
    const auto alongX = [&](float y) {
        for (float x = roof.rectMinX; x + 1 <= roof.rectMaxX; ++x) {
            out.push_back({x, y, x + 1, y, roof.level});
        }
    };
    const auto highSide = [&] {
        roof.high <= 1 ? alongY(roof.high == 1 ? roof.rectMaxX : roof.rectMinX) : alongX(roof.high == 3 ? roof.rectMaxY : roof.rectMinY);
    };
    switch (roof.kind) {
    case RoofGrid::Kind::gable:
        if (roof.ridgeAlongX) {
            alongY(roof.rectMinX);
            alongY(roof.rectMaxX);
        } else {
            alongX(roof.rectMinY);
            alongX(roof.rectMaxY);
        }
        break;
    case RoofGrid::Kind::slope:
        if (roof.high <= 1) {
            alongX(roof.rectMinY);
            alongX(roof.rectMaxY);
        } else {
            alongY(roof.rectMinX);
            alongY(roof.rectMaxX);
        }
        highSide();
        break;
    case RoofGrid::Kind::shed: highSide(); break;
    case RoofGrid::Kind::hip:
    case RoofGrid::Kind::flatHip: break;
    }
    return out;
}

// The ends of a diagonal roof, which each cross whole tiles from corner to corner.
std::vector<content::WallSegment> diagonalEnds(const DiagonalRoof& roof) {
    std::vector<content::WallSegment> out;
    const auto& [left, bottom, right, top] = roof.walls;
    // One of the diamond's sides, from its end with the lower x.
    const auto side = [&](const std::array<float, 2>& from, const std::array<float, 2>& to) {
        const float up = to[1] > from[1] ? 1.0f : -1.0f;
        float y = from[1];
        for (float x = from[0]; x + 1 <= to[0]; ++x, y += up) {
            out.push_back({x, y, x + 1, y + up, roof.level});
        }
    };
    // The ends of a ridge along (1, 1), or of one along (-1, 1).
    const auto ridgeEnds = [&](bool alongUpRight, bool low, bool high) {
        if (low) {
            alongUpRight ? side(left, bottom) : side(bottom, right);
        }
        if (high) {
            alongUpRight ? side(top, right) : side(left, top);
        }
    };
    const auto highSide = [&](bool alongUpRight) {
        const bool high = alongUpRight ? roof.upRight : roof.upLeft;
        ridgeEnds(alongUpRight, !high, high);
    };
    switch (roof.shape()) {
    case 10:
    case 11: ridgeEnds(roof.lengthwise, true, true); break;
    case 13:
        ridgeEnds(roof.lengthwise, true, true);
        highSide(!roof.lengthwise);
        break;
    case 14: highSide(roof.lengthwise); break;
    default: break;
    }
    return out;
}

} // namespace

std::vector<content::WallSegment> roofEnds(const LotRoof& roof) {
    return roof.grid ? straightEnds(*roof.grid) : roof.diagonal ? diagonalEnds(*roof.diagonal) : std::vector<content::WallSegment>{};
}

std::vector<content::WallSegment> openRoofEnds(const LotRoof& roof, const RoofHeights& roofs) {
    auto ends = roofEnds(roof);
    const auto underAnother = [&](float x, float y) {
        return roofs.covers(x, y, roof.level) && !sameHeight(roof.heightFrom(x, y, roof.level), roofs.highest(x, y, roof.level));
    };
    std::erase_if(ends, [&](const content::WallSegment& s) { return underAnother(s.ax, s.ay) && underAnother(s.bx, s.by); });
    return ends;
}

std::optional<RoofAngleRefusal> roofAngleRefusal(std::uint32_t type, int degrees) {
    constexpr std::uint32_t kFixed = 3, kTooFlat = 4, kTooSteep = 5;
    switch (type) {
    case 1:
    case 10:
    case 13:
    case 19: return degrees >= 60 ? std::optional(RoofAngleRefusal{kTooSteep, 59}) : std::nullopt;
    case 3:
    case 4: return degrees >= 53 ? std::optional(RoofAngleRefusal{kTooSteep, 52}) : std::nullopt;
    case 20:
    // The game's text says 27 degrees, but it lets 26 through.
    case 21: return degrees < 26 ? std::optional(RoofAngleRefusal{kTooFlat, 27}) : std::nullopt;
    case 6:
    case 8:
    case 15: return RoofAngleRefusal{kFixed, 0};
    default: return std::nullopt;
    }
}

float slopeForAngle(std::uint32_t type, float degrees) {
    constexpr std::uint32_t kSpire = 9;
    const float rise = std::tan(degrees * std::numbers::pi_v<float> / 180.0f);
    return type == kSpire ? rise : rise * 0.5f;
}

} // namespace ts2::scene
