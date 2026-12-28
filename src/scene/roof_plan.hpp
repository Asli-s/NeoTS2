#pragma once

#include "content/lot.hpp"
#include "content/user_props.hpp"
#include "content/wall_manager.hpp"
#include "formats/roofs.hpp"
#include "scene/lot_parts.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace ts2::scene {

// The wall style (walls.txt) that closes a roof's open ends.
constexpr std::uint32_t kAtticWallStyle = 3;
// A mansard roof (type 6) keeps this many tiles of slope round its flat top, as wide as a storey is
// high, so each side must be at least kMansardSide tiles. A smaller one is built as a plain hip (5).
constexpr int kMansardMargin = 3, kMansardSide = 7;
// A roof must cover less than this many square tiles.
constexpr float kMostRoofArea = 1840;
// The slope of new roofs, 45 degrees, for kinds whose script sets none.
constexpr float kNewRoofSlope = 0.5f;

// The saved type of a roofs.txt roof drawn `dx` by `dy` tiles, and the roofs.txt id of a saved type.
// None for the dormers, which aren't drawn (see dormerRoof).
std::optional<std::uint32_t> roofTypeFor(std::uint32_t style, float dx, float dy);
std::optional<std::uint32_t> roofStyleOf(std::uint32_t type);
std::int64_t roofCost(const roofs::Roof& roof, std::int32_t tilePrice);

// The dormers, roofs.txt 6 to 8 with a gable and 9 to 11 with a hip: how many tiles wide one is, 0 for
// any other roof. It is two tiles longer than that.
std::int32_t dormerWidth(std::uint32_t style);
// The roof of a dormer placed on `level` at the corner (x, y), turned by quarters (0 to 3): from the
// corner to x and y above it, to x below it, to y below it, and above again but lying the other way.
// It stands on the storey above its walls. None for any other roof.
std::optional<roofs::Roof> dormerRoof(std::uint32_t style, std::int32_t x, std::int32_t y, std::int32_t level, int turn);
// The walls under it, a tile each.
std::vector<content::WallSegment> dormerSides(const roofs::Roof& roof);

// A straight, diagonal or round roof of the lot, with one of the three shapes.
struct LotRoof {
    std::uint32_t id = 0;
    std::int32_t level = 0;  // the level the roof is saved on
    std::optional<RoofGrid> grid;
    std::optional<DiagonalRoof> diagonal;
    std::optional<RoundRoof> round;

    // The roof standing on the lot's floor, none for a broken one or another kind. Pagodas need `pagodas`.
    [[nodiscard]] static std::optional<LotRoof> of(const roofs::Roof& roof, const content::Lot& lot, const Heights& heights,
                                                   const content::PagodaTuning* pagodas);
    // Whether the roof covers a point, its overhang included, and its top's height there (see RoofGrid).
    bool inGrid(float x, float y) const;
    float heightFrom(float x, float y, std::int32_t fromLevel) const;
    // Whether the roof must leave room for the objects on a tile.
    bool overTile(std::int32_t x, std::int32_t y) const;
    // Its corners in plan without the overhang, around it.
    std::array<std::array<float, 2>, 4> corners() const;
};
// Whether `roof`, about to be built, would overlap a greenhouse roof, or any roof when it is one itself.
// A greenhouse roof looks from the storey below its own to two above, the others on their own. A
// straight roof may stand edge to edge with it.
bool overlapsGreenhouse(const roofs::Roof& roof, const LotRoof& shape, const std::vector<LotRoof>& others);

// The lot's roofs as Build mode asks about them. A roof of a kind that can't be drawn has no heights
// here, so only covers() knows it.
class RoofHeights {
public:
    RoofHeights(const content::Lot& lot, const content::PagodaTuning& pagodas);

    std::optional<LotRoof> shape(const roofs::Roof& roof) const { return LotRoof::of(roof, lot_, heights_, &pagodas_); }
    const LotRoof* find(std::uint32_t id) const;
    // Whether a roof saved on `level` covers the point, its overhang included.
    bool covers(float x, float y, std::int32_t level) const;
    // The highest roof saved on `level` at the point, 0 with none there.
    float highest(float x, float y, std::int32_t level) const;
    // The roofs saved on `level` whose top is at height `h` at the point.
    std::vector<std::uint32_t> at(float x, float y, std::int32_t level, float h) const;
    const std::vector<LotRoof>& all() const { return roofs_; }

private:
    const content::Lot& lot_;
    const content::PagodaTuning& pagodas_;
    Heights heights_;
    std::vector<LotRoof> roofs_;
    struct Box {
        std::int32_t level = 0;
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    };
    std::vector<Box> boxes_;  // the roofs without a shape, with their overhang
};

// The tile edges under a roof's open ends: both ends of a gable, a single slope's sides and high side
// and a hipped shed's high side. A hip has none. A diagonal roof's run across the tiles.
std::vector<content::WallSegment> roofEnds(const LotRoof& roof);
// Those that need an attic wall. An edge needs none when roofs already cover both its ends and the
// highest of them differs from this one at both.
std::vector<content::WallSegment> openRoofEnds(const LotRoof& roof, const RoofHeights& roofs);

// Why the roof angle tool leaves a roof of saved type `type` as it is when asked for `degrees`: a line
// of the tool's text table, and the limit it names, if any.
struct RoofAngleRefusal {
    std::uint32_t line = 0;
    int limit = 0;
};
std::optional<RoofAngleRefusal> roofAngleRefusal(std::uint32_t type, int degrees);
// The slope the tool saves for an angle.
float slopeForAngle(std::uint32_t type, float degrees);

} // namespace ts2::scene
