// The placement test's rules for Buy and Build mode.
#include "test_support.hpp"

#include "formats/walllayer.hpp"
#include "sim/build_limits.hpp"
#include "sim/cheats.hpp"
#include "sim/chimney_plan.hpp"
#include "sim/floor_check.hpp"
#include "sim/floor_support.hpp"
#include "sim/placement_errors.hpp"
#include "sim/ground_click.hpp"
#include "sim/placement_ground.hpp"
#include "sim/placement_roofs.hpp"
#include "sim/placement_walls.hpp"
#include "sim/route_items.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <span>

namespace {

using ts2::array3d::Array3D;

Array3D makeGrid(std::uint32_t width, std::uint32_t height, std::uint32_t levels, std::size_t elementSize) {
    Array3D g;
    g.width = width;
    g.height = height;
    g.levels = levels;
    g.elementSize = elementSize;
    g.elements.assign(static_cast<std::size_t>(width) * height * levels * elementSize, 0);
    return g;
}

// Grids keep their elements by level, then x, then y.
std::uint8_t* cell(Array3D& g, std::uint32_t level, std::uint32_t x, std::uint32_t y) {
    return g.elements.data() + ((static_cast<std::size_t>(level) * g.width + x) * g.height + y) * g.elementSize;
}

void setHeight(Array3D& heights, std::uint32_t level, std::uint32_t x, std::uint32_t y, float z) {
    std::memcpy(cell(heights, level, x, y), &z, sizeof z);
}

// A 4 by 4 lot with the ground storey and one above, flat at 0 and 3.
ts2::content::Lot flatLot() {
    ts2::content::Lot lot;
    lot.worldBounds = ts2::content::WorldBounds{0, 0, 0, 3, 3, 1};
    lot.grids[ts2::content::kFloorGridInstance] = makeGrid(4, 4, 2, 8);
    lot.grids[ts2::content::kSurfaceGridInstance] = makeGrid(4, 4, 2, 4);
    Array3D heights = makeGrid(5, 5, 2, 4);
    for (std::uint32_t x = 0; x < 5; ++x) {
        for (std::uint32_t y = 0; y < 5; ++y) {
            setHeight(heights, 1, x, y, 3.0f);
        }
    }
    lot.grids[ts2::content::kFloorHeightGridInstance] = heights;
    return lot;
}

void floorTile(ts2::content::Lot& lot, std::uint32_t level, std::uint32_t x, std::uint32_t y) {
    std::uint8_t* f = cell(lot.grids[ts2::content::kFloorGridInstance], level, x, y);
    for (int q = 0; q < 4; ++q) {
        f[q * 2] = 1;
    }
    std::memset(cell(lot.grids[ts2::content::kSurfaceGridInstance], level, x, y), 1, 4);
}

void groundRulesRunInOrder() {
    using ts2::sim::PlacedFlags;
    ts2::content::Lot lot = flatLot();
    floorTile(lot, 1, 1, 1);
    // The storey above the ground tile (1, 1) comes down to 2.5, so a ceiling there is low.
    auto& heights = lot.grids[ts2::content::kFloorHeightGridInstance];
    for (const auto [x, y] : {std::pair{1u, 1u}, {1u, 2u}, {2u, 2u}, {2u, 1u}}) {
        setHeight(heights, 1, x, y, 2.5f);
    }
    // The ground under tile (3, 3) slopes.
    setHeight(heights, 0, 4, 4, 0.5f);
    const ts2::sim::PlacementGround ground(lot);
    const PlacedFlags anywhere{0, 0x3, 0, 0};  // may stand on a floor and on the ground
    const auto code = [&](const PlacedFlags& o, float x, float y, std::int32_t level) {
        const auto codes = ground.codes(o, {x, y, level}, {});
        return codes.empty() ? std::optional<std::int16_t>() : codes.front();
    };

    CHECK(code(anywhere, -0.5f, 1.5f, 0) == std::int16_t{2});
    CHECK(code(anywhere, 4.0f, 4.0f, 0) != std::int16_t{2});  // the far edges are on the lot
    CHECK(code(anywhere, 1.5f, 1.5f, 2) == std::int16_t{3});
    CHECK(!code(anywhere, 0.5f, 0.5f, 0));
    CHECK(code(PlacedFlags{0, 0x1, 0, 0}, 0.5f, 0.5f, 0) == std::int16_t{0x8E});  // floor only, on bare ground
    CHECK(code(anywhere, 2.5f, 2.5f, 1) == std::int16_t{0x8F});
    CHECK(!code(anywhere, 1.5f, 1.5f, 1));
    CHECK(code(PlacedFlags{0, 0x2, 0, 0}, 1.5f, 1.5f, 1) == std::int16_t{0x8D});  // ground only, on a floor
    CHECK(code(anywhere, 3.5f, 3.5f, 0) == std::int16_t{0x12});
    CHECK(!code(PlacedFlags{0, 0x103, 0, 0}, 3.5f, 3.5f, 0));  // may stand on a slope
    CHECK(code(anywhere, 1.5f, 1.5f, 0) == std::int16_t{0x2F});
    CHECK(!code(PlacedFlags{0, 0x3, 0x20, 0}, 1.5f, 1.5f, 0));  // may stand under a low ceiling
    PlacedFlags goHere = anywhere;
    goHere.guid = ts2::sim::destination::kGoHere;
    CHECK(!code(goHere, 1.5f, 1.5f, 0));
    // An object that stands in for a floor lets one stand upstairs on a tile without floor.
    const auto standIn = [](std::int32_t level, std::int32_t x, std::int32_t y) { return level == 1 && x == 3 && y == 0; };
    CHECK(ground.codes(anywhere, {3.5f, 0.5f, 1}, standIn).empty());
    CHECK(code(anywhere, 3.5f, 0.5f, 1) == std::int16_t{0x8F});

    // A lot with nothing saved refuses every spot as off the lot.
    const ts2::sim::PlacementGround empty(ts2::content::Lot{});
    CHECK(empty.codes(anywhere, {0.5f, 0.5f, 0}, {}) == std::vector<std::int16_t>{2});
}

void roundPoolCornersRefuseWhatNeedsTheEdge() {
    ts2::content::Lot lot = flatLot();
    auto& regions = lot.grids[ts2::content::kPlatformRegionGridInstance];
    regions = lot.grids[ts2::content::kFloorGridInstance];
    regions.elementSize = 16;
    regions.elements.assign(regions.elements.size() * 2, 0);
    for (int q = 0; q < 4; ++q) {
        const std::int32_t pool = 3;
        std::memcpy(cell(regions, 0, 2, 2) + q * 4, &pool, sizeof pool);
    }
    lot.curvedPools = {{2, 2, 0, 1}};
    const auto codes = [&](bool needsEdge) {
        ts2::sim::PlacedFlags object{0, 0x803, 0, 0};
        object.needsPoolEdge = needsEdge;
        return ts2::sim::PlacementGround(lot).codes(object, {2.5f, 2.5f, 0}, {});
    };
    CHECK(std::ranges::count(codes(true), std::int16_t{0x90}) == 1 && std::ranges::count(codes(false), std::int16_t{0x90}) == 0);
    lot.curvedPools = {{4, 4, 0, 1}};
    CHECK(std::ranges::count(codes(true), std::int16_t{0x90}) == 0);
}

void poolsBelowCountByQuarter() {
    using ts2::sim::GameRect;
    ts2::content::Lot lot = flatLot();
    floorTile(lot, 1, 2, 2);
    floorTile(lot, 1, 1, 2);
    auto& regions = lot.grids[ts2::content::kPlatformRegionGridInstance];
    regions = makeGrid(4, 4, 2, 16);
    const std::int32_t pool = 3;
    std::memcpy(cell(regions, 0, 2, 2) + 2 * 4, &pool, sizeof pool);
    const ts2::sim::PlacementGround ground(lot);
    const auto codes = [&](float x, float y, std::span<const GameRect> footprint) {
        ts2::sim::GroundSpot spot{x, y, 1};
        spot.footprint = footprint;
        return ground.codes(ts2::sim::PlacedFlags{0, 0x3, 0, 0}, spot, {});
    };
    const std::array dry{GameRect{2.2f, 2.5f, 2.4f, 2.6f}}, overPool{GameRect{2.8f, 2.5f, 2.9f, 2.6f}};
    CHECK(codes(1.5f, 2.5f, dry).empty());
    CHECK(codes(1.5f, 2.5f, overPool) == std::vector<std::int16_t>{0x13});
    CHECK(codes(2.2f, 2.5f, dry).empty());
    CHECK(std::ranges::count(codes(2.2f, 2.5f, {}), std::int16_t{0x8F}) == 1);
}

void everyBrokenGroundRuleIsNamed() {
    using ts2::sim::GameRect;
    using ts2::sim::PlacedFlags;
    using Codes = std::vector<std::int16_t>;
    ts2::content::Lot lot = flatLot();
    floorTile(lot, 1, 1, 1);
    setHeight(lot.grids[ts2::content::kFloorHeightGridInstance], 0, 4, 4, 0.5f);
    ts2::terrain::Array2D water;
    water.width = water.height = 5;
    water.elementSize = 4;
    water.elements.resize(5 * 5 * 4);
    for (std::size_t i = 0; i < 25; ++i) {
        const float z = i == 0 ? 0.5f : -1.0f;
        std::memcpy(water.elements.data() + i * 4, &z, sizeof z);
    }
    lot.flatGrids[ts2::content::kWaterHeightGridInstance] = water;
    const ts2::sim::PlacementGround ground(lot);
    const PlacedFlags anywhere{0, 0x3, 0, 0};

    CHECK((ground.codes(PlacedFlags{0, 0x1, 0, 0}, {3.5f, 3.5f, 0}, {}) == Codes{0x12, 0x8E}));
    const PlacedFlags onFence{0, 0x2000, 0, 0};
    CHECK((ground.codes(onFence, {2.5f, 2.5f, 0}, {}) == Codes{0x8E, 0x7A}));
    ts2::sim::GroundSpot post{2.0f, 2.0f, 0};
    post.onFencePost = true;
    CHECK(ground.codes(onFence, post, {}).empty());

    const PlacedFlags snowOnly{0, 0x3, 0x2, 0}, noDeepSnow{0, 0x3, 0x10, 0};
    ts2::sim::GroundSpot snowy{2.5f, 2.5f, 0};
    CHECK((ground.codes(snowOnly, snowy, {}) == Codes{0x3C}));
    snowy.snowDepth = 1;
    CHECK((ground.codes(snowOnly, snowy, {}) == Codes{0x3C}));
    CHECK(ground.codes(noDeepSnow, snowy, {}).empty());
    snowy.snowDepth = 2;
    CHECK(ground.codes(snowOnly, snowy, {}).empty());
    CHECK((ground.codes(noDeepSnow, snowy, {}) == Codes{0x3F}));

    const PlacedFlags byPond{0, 0x3, 0x8, 0};
    CHECK(ground.codes(byPond, {1.5f, 0.5f, 0}, {}).empty());
    CHECK(ground.codes(byPond, {0.5f, 1.5f, 0}, {}).empty());
    CHECK((ground.codes(byPond, {1.5f, 1.5f, 0}, {}) == Codes{0x3E}));
    CHECK((ground.codes(byPond, {0.5f, 0.5f, 0}, {}) == Codes{0x91, 0x3E}));

    const std::array over{GameRect{1.1f, 1.1f, 1.9f, 2.4f}}, off{GameRect{3.2f, 1.1f, 4.2f, 1.9f}}, start{GameRect{2.1f, 1.1f, 2.9f, 1.9f}};
    const std::array slope{GameRect{2.2f, 2.2f, 3.4f, 3.4f}};
    ts2::sim::GroundSpot big{1.5f, 1.5f, 1};
    big.footprint = over;
    CHECK(ground.codes(anywhere, big, {}).empty());
    big.footprint = start;
    CHECK((ground.codes(anywhere, big, {}) == Codes{0x13}));
    big.footprint = off;
    CHECK((ground.codes(anywhere, big, {}) == Codes{2}));
    ts2::sim::GroundSpot onGround{2.5f, 2.5f, 0};
    onGround.footprint = slope;
    CHECK((ground.codes(anywhere, onGround, {}) == Codes{0x12}));
}

void lowestPlacementErrorIsShown() {
    ts2::sim::PlacementErrors errors;
    CHECK(!errors.shown() && !errors.enough());
    errors.add({0, 1, 1, 1});
    CHECK(errors.shown()->code == 0);
    errors.add({0xC, 1, 1, 1});
    CHECK(errors.shown()->code == 0xC);
    errors.add({0x8E, 2, 1, 1});
    errors.add({0x19, 1, 1, 1});
    CHECK(errors.shown()->code == 0x8E);
    errors.add({8, 5, 3, 1});
    errors.add({8, 4, 3, 1});
    errors.add({8, 1, 4, 1});
    CHECK(errors.shown()->code == 8 && errors.shown()->x == 4.0f);
    CHECK(errors.find(0x19).has_value() && !errors.find(0x3B));
    errors.replace({0x3B, 1, 1, 1});
    CHECK(errors.count() == 1 && errors.shown()->code == 0x3B);
    ts2::sim::PlacementErrors first(true);
    CHECK(!first.enough());
    first.add({0x12, 1, 1, 1});
    CHECK(first.enough());
}

void archEndsStopFootprints() {
    using ts2::sim::GameRect;
    ts2::content::Lot lot;
    lot.worldBounds = ts2::content::WorldBounds{0, 0, 0, 5, 5, 0};
    ts2::wallgraph::WallGraph room;
    room.width = room.height = 6;
    room.levels = 1;
    lot.roomGraph = room;
    ts2::wallgraph::WallGraph arches = room;
    arches.points = {{1, 2, 2, 0}, {2, 3, 2, 0}};
    arches.walls = {{1, 1, 0, 2, 0}};
    lot.wallLayers[ts2::content::kArchWallGraphInstance] = arches;
    const ts2::sim::PlacementWalls walls(lot);
    CHECK(walls.archAt(2, 2, 0) && walls.archAt(3, 2, 0) && !walls.archAt(4, 2, 0) && !walls.archAt(2, 2, 1));
    const auto ends = [&](GameRect r, std::int32_t level = 0) { return walls.archEndsIn(std::array{r}, level); };
    CHECK(ends({2.0f, 1.2f, 2.9f, 1.98f}));
    CHECK(!ends({2.2f, 1.2f, 2.8f, 1.98f}));
    CHECK(!ends({2.0f, 1.2f, 2.9f, 1.9f}));
    CHECK(!ends({2.0f, 1.2f, 2.9f, 1.98f}, 1));
    CHECK(!walls.archEndsIn({}, 0));
}

void wallsThroughFootprints() {
    using ts2::sim::GameRect;
    ts2::content::Lot lot;
    lot.worldBounds = ts2::content::WorldBounds{0, 0, 0, 3, 3, 0};
    ts2::wallgraph::WallGraph graph;
    graph.width = 4;
    graph.height = 4;
    graph.levels = 1;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    // A wall along y = 2 from x = 1 to 3, a rising diagonal through tile (0, 0), and one broken point.
    graph.points = {{1, 1, 2, 0}, {2, 3, 2, 0}, {3, 0, 0, 0}, {4, 1, 1, 0}, {5, nan, 0, 0}};
    graph.walls = {{1, 1, 0, 2, 0}, {2, 3, 0, 4, 0}, {3, 5, 0, 2, 0}};
    lot.roomGraph = graph;
    const ts2::sim::PlacementWalls walls(lot);

    CHECK(walls.crossed(GameRect{1.2f, 1.2f, 1.8f, 2.8f}, 0));
    CHECK(!walls.crossed(GameRect{1.2f, 1.2f, 1.8f, 1.9f}, 0));
    CHECK(!walls.crossed(GameRect{1.2f, 2.1f, 1.8f, 2.9f}, 0));  // the wall only runs along its edge
    CHECK(walls.crossed(GameRect{0.2f, 0.2f, 0.8f, 0.8f}, 0));
    CHECK(!walls.crossed(GameRect{0.6f, 0.05f, 0.95f, 0.4f}, 0));  // the quarter the diagonal misses
    CHECK(!walls.crossed(GameRect{1.2f, 1.2f, 1.8f, 2.8f}, 1));  // no such level
    CHECK(!walls.crossed(GameRect{1.8f, 1.2f, 1.2f, 2.8f}, 0));  // an empty rectangle
    CHECK(!ts2::sim::PlacementWalls(ts2::content::Lot{}).crossed(GameRect{0, 0, 1, 1}, 0));

    // An object's sides: the wall along y = 2 is side 0 of tile (1, 1) facing 0, and also side 0 of
    // tile (1, 2) facing 4. A side that forbids a wall there refuses with code 8 at the side's middle, and
    // a side that needs one is satisfied by a wall but not by a fence or a room divider.
    const auto sides = [&](std::uint32_t style, std::uint16_t bits, std::int32_t x, std::int32_t y, std::int16_t facing) {
        ts2::content::Lot styled = lot;
        if (style != 0) {
            styled.wallCoverings = {{1, style, 0, 0}};
        }
        return ts2::sim::PlacementWalls(styled).sides(bits, x, y, 0, facing, false);
    };
    constexpr std::uint32_t kWall = 1, kFence = 0xAD0B35F2, kDivider = 0;
    const auto forbidden = sides(kWall, 0x0100, 1, 1, 0);
    CHECK(forbidden && forbidden->code == 8 && forbidden->at == (std::array<float, 2>{1.5f, 2.0f}));
    const auto turned = sides(kWall, 0x0100, 1, 2, 4);
    CHECK(turned && turned->code == 8 && turned->at == (std::array<float, 2>{1.5f, 2.0f}));
    CHECK(!sides(kWall, 0x0001, 1, 1, 0));
    CHECK(sides(kFence, 0x0001, 1, 1, 0) && sides(kFence, 0x0001, 1, 1, 0)->code == 7);
    CHECK(sides(kFence, 0x0100, 1, 1, 0) && sides(kFence, 0x0100, 1, 1, 0)->code == 8);  // a fence still blocks
    CHECK(!sides(kDivider, 0x0100, 1, 1, 0));
    CHECK(sides(kDivider, 0x0001, 1, 1, 0) && sides(kDivider, 0x0001, 1, 1, 0)->code == 7);
    const auto ruled = [&](std::uint16_t bits, bool attach, bool placement) {
        ts2::content::Lot styled = lot;
        styled.wallCoverings = {{1, kWall, 0, 0}};
        const ts2::sim::PlacementWalls walls(styled, [&](std::uint32_t) { return ts2::sim::PlacementWalls::StyleRules{attach, placement}; });
        const auto refusal = walls.sides(bits, 1, 1, 0, 0, false);
        return refusal ? refusal->code : 0;
    };
    CHECK(ruled(0x0001, true, true) == 0 && ruled(0x0100, true, true) == 8);
    CHECK(ruled(0x0001, false, true) == 7 && ruled(0x0100, false, true) == 8);
    CHECK(ruled(0x0001, true, false) == 7 && ruled(0x0100, true, false) == 0);
    // A gate (bit 0x1000) needs a fence it takes on the side, not a wall, else code 0x89.
    const auto gate = [&](std::uint32_t style, bool takes) {
        ts2::content::Lot styled = lot;
        styled.wallCoverings = {{1, style, 0, 0}};
        return ts2::sim::PlacementWalls(styled).sides(0x1001, 1, 1, 0, 0, false, false, [&](std::uint32_t f) { return takes && f == kFence; });
    };
    CHECK(!gate(kFence, true));
    CHECK(!ts2::sim::PlacementWalls([&] {
        ts2::content::Lot styled = lot;
        styled.wallCoverings = {{1, ts2::walllayer::kPicketFence, 0, 0}};
        return styled;
    }()).sides(0x1001, 1, 1, 0, 0, false, false, [](std::uint32_t f) { return f == ts2::walllayer::kPicketFence; }));
    CHECK(gate(kFence, false) && gate(kFence, false)->code == 0x89);
    CHECK(gate(kWall, true) && gate(kWall, true)->code == 0x89);

    // Fences allowed (stair pieces): a fence neither forbids a side nor crosses a footprint, a wall and
    // a room divider still cross one, and a wall still forbids a side.
    const auto fenced = [&](std::uint32_t style) {
        ts2::content::Lot styled = lot;
        styled.wallCoverings = {{1, style, 0, 0}, {2, style, 0, 0}};
        return ts2::sim::PlacementWalls(styled);
    };
    CHECK(!fenced(kFence).sides(0x0100, 1, 1, 0, 0, false, true));
    CHECK(fenced(kWall).sides(0x0100, 1, 1, 0, 0, false, true));
    CHECK(!fenced(kFence).crossing(GameRect{1.2f, 1.2f, 1.8f, 2.8f}, 0, true));
    CHECK(!fenced(kFence).crossing(GameRect{0.2f, 0.2f, 0.8f, 0.8f}, 0, true));  // a fence on the diagonal
    CHECK(fenced(kFence).crossing(GameRect{0.2f, 0.2f, 0.8f, 0.8f}, 0));
    CHECK(fenced(kWall).crossing(GameRect{0.2f, 0.2f, 0.8f, 0.8f}, 0, true));
    CHECK(walls.crossing(GameRect{1.2f, 1.2f, 1.8f, 2.8f}, 0, true));  // a room divider
}

void roofsLeaveRoom() {
    ts2::content::Lot lot = flatLot();
    const ts2::sim::PlacementRoofs none(lot);
    CHECK(!none.tooLow(1.5f, 1.5f, 0));
    // A gable over the ground storey with its eaves at the ground: low everywhere under it.
    ts2::roofs::Roof roof;
    roof.id = 1;
    roof.x0 = 1;
    roof.y0 = 1;
    roof.x1 = 3;
    roof.y1 = 3;
    roof.type = 3;
    roof.slope = 0.5f;
    lot.roofs = {roof};
    const ts2::sim::PlacementRoofs low(lot);
    CHECK(low.tooLow(2.0f, 2.0f, 0));
    CHECK(!low.tooLow(0.2f, 3.8f, 0));  // not under it
    CHECK(!low.tooLow(2.0f, 2.0f, -1));

    int oneEnd = 0;
    for (int x = 0; x < 4; ++x) {
        for (int y = 0; y < 4; ++y) {
            const float fx = static_cast<float>(x), fy = static_cast<float>(y);
            const bool lowLow = low.tooLow(fx, fy, 0), highLow = low.tooLow(fx + 1, fy, 0), lowHigh = low.tooLow(fx, fy + 1, 0),
                       highHigh = low.tooLow(fx + 1, fy + 1, 0);
            const auto piece = [&](std::uint16_t cutouts, std::int16_t direction) { return low.wallPieceTooLow(cutouts, direction, fx + 0.5f, fy + 0.5f, 0); };
            CHECK(piece(0x04, 2) == (highLow || highHigh) && piece(0x04, 0) == (lowLow || highLow));
            CHECK(piece(0x04, 4) == (lowHigh || highHigh) && piece(0x01, 2) == (lowLow || lowHigh) && piece(0x01, 6) == (highLow || highHigh));
            CHECK(piece(0x08, 2) == piece(0x01, 2) && piece(0x02, 2) == (lowHigh || highHigh));
            CHECK(piece(0x30, 2) == (lowHigh || highLow) && piece(0x30, 0) == (lowLow || highHigh) && piece(0xC0, 2) == (lowLow || highHigh));
            CHECK(!piece(0, 2) && !piece(0x0F00, 2));
            oneEnd += highLow != highHigh ? 1 : 0;
        }
    }
    CHECK(oneEnd > 0);

    const auto anywhere = [](int, int) { return true; };
    const auto nowhere = [](int, int) { return false; };
    const auto has = [](const std::vector<std::array<float, 2>>& spots, float x, float y) {
        return std::ranges::find(spots, std::array<float, 2>{x, y}) != spots.end();
    };
    const auto spots = low.lowQuarters(0, 4, 4, nowhere);
    CHECK(has(spots, 1.75f, 1.75f) && has(spots, 2.25f, 2.25f) && !has(spots, 0.25f, 3.75f));
    CHECK(std::ranges::all_of(spots, [&](const auto& s) { return low.tooLow(s[0], s[1], 0); }));
    CHECK(none.lowQuarters(0, 4, 4, anywhere).empty() && low.lowQuarters(-1, 4, 4, anywhere).empty());
    CHECK(low.lowQuarters(0, 2, 2, nowhere).size() < spots.size() && low.lowQuarters(0, 0, 4, nowhere).empty());
    CHECK(low.lowQuarters(1, 4, 4, nowhere).empty() && low.lowQuarters(2, 4, 4, anywhere).empty());

    const auto items = ts2::sim::lowRoofRouteItems({{1.25f, 2.75f}});
    const ts2::sim::RouteRect quarter{2.5f, 1.0f, 3.0f, 1.5f};
    CHECK(items.size() == 2 && items[0].rect == quarter);
    CHECK(items[0].type == 7 && items[1].type == 6 && items[1].rect.covers(items[0].rect));
}

// A roof covers a spot only from the spot's storey or the one below. Under a tower roof saved three
// storeys up, a ground floor below 0 is not under a roof.
void roofsHighUpLeaveTheGroundFree() {
    ts2::content::Lot lot = flatLot();
    lot.worldBounds = ts2::content::WorldBounds{0, 0, 0, 3, 3, 4};
    Array3D heights = makeGrid(5, 5, 4, 4);
    for (std::uint32_t level = 0; level < 4; ++level) {
        for (std::uint32_t x = 0; x < 5; ++x) {
            for (std::uint32_t y = 0; y < 5; ++y) {
                setHeight(heights, level, x, y, 3.0f * static_cast<float>(level) - 0.375f);
            }
        }
    }
    lot.grids[ts2::content::kFloorHeightGridInstance] = heights;
    ts2::roofs::Roof roof;
    roof.id = 1;
    roof.x0 = 1;
    roof.y0 = 1;
    roof.x1 = 3;
    roof.y1 = 3;
    roof.level0 = 3;
    roof.type = 3;
    roof.slope = 0.5f;
    lot.roofs = {roof};
    const ts2::sim::PlacementRoofs tower(lot);
    CHECK(!tower.tooLow(2.0f, 2.0f, 0));
    CHECK(!tower.tooLow(2.0f, 2.0f, 1));
    CHECK(tower.tooLow(2.0f, 1.2f, 3));  // under the roof's own low eave

    ts2::roofs::Roof upper = roof;
    upper.id = 2;
    upper.level0 = 1;
    upper.y0 = 2;
    roof.level0 = 0;
    lot.roofs = {roof};
    const float y = 1.6f;
    CHECK(ts2::sim::PlacementRoofs(lot).tooLow(2.0f, y, 0));
    lot.roofs = {roof, upper};
    CHECK(!ts2::sim::PlacementRoofs(lot).tooLow(2.0f, y, 0));
}

void roundPoolCornersBlockRoutes() {
    using namespace ts2::sim;
    const std::vector<ts2::content::CurvedPoolCorner> corner{{10, 20, 0}};
    const auto ground = roundPoolRouteItems(corner, 0), pool = roundPoolRouteItems(corner, -1);
    CHECK(ground.size() == 40 && pool.size() == 32 && roundPoolRouteItems(corner, 1).empty());
    const auto blocks = [](const std::vector<RouteItem>& items, float x, float y) {
        return std::ranges::any_of(items, [&](const RouteItem& i) { return i.rect.covers({x, y, x, y}); });
    };
    const float d = 1.85f * std::sqrt(0.5f);
    CHECK(blocks(pool, 19 + d, 9 + d) && blocks(pool, 19.0f, 10.85f) && blocks(pool, 20.85f, 9.0f));
    CHECK(!blocks(pool, 19 + d - 0.2f, 9 + d - 0.2f) && !blocks(pool, 20.0f, 9.0f));
    CHECK(blocks(ground, 19.5f, 9.0f) && blocks(ground, 20.5f, 9.0f) && blocks(ground, 19.0f, 9.5f) && blocks(ground, 19.0f, 10.5f));
    CHECK(!blocks(ground, 19.7f, 9.7f));
    for (const int direction : {2, 4, 6}) {
        CHECK(roundPoolRouteItems({{10, 20, direction}}, 0).size() == 40);
    }
    CHECK(blocks(roundPoolRouteItems({{10, 20, 4}}, 0), 21 - d, 11 - d) && blocks(roundPoolRouteItems({{10, 20, 4}}, 0), 20.5f, 11.0f));

    const auto posts = awningPostRouteItems({{3.0625f, 7.9375f}});
    CHECK(posts.size() == 2 && posts[0].type == 15 && posts[1].type == 14 && posts[1].rect.covers(posts[0].rect));
    CHECK(posts[0].rect.covers({7.9375f, 3.0625f, 7.9375f, 3.0625f}) && std::abs(posts[0].rect.x1 - posts[0].rect.x0 - 0.08f) < 1e-5f);
}

void floorsNeedSupport() {
    ts2::content::Lot lot;
    lot.worldBounds = ts2::content::WorldBounds{0, 0, 0, 5, 5, 1};
    lot.grids[ts2::content::kFloorGridInstance] = makeGrid(6, 6, 2, 8);
    lot.grids[ts2::content::kFloorHeightGridInstance] = makeGrid(7, 7, 2, 4);
    ts2::wallgraph::WallGraph graph;
    graph.width = 6;
    graph.height = 6;
    graph.levels = 2;
    // A load-bearing wall on the ground along y = 3 from x = 2 to 3.
    graph.points = {{1, 2, 3, 0}, {2, 3, 3, 0}};
    graph.walls = {{1, 1, 0, 2, 0}};
    lot.roomGraph = graph;
    lot.wallCoverings = {{1, 7, 0, 0}};
    const auto partitions = [](std::uint32_t type) -> std::optional<ts2::sim::PartitionSupport> {
        if (type == 7) {
            return ts2::sim::PartitionSupport{true, false};
        }
        return std::nullopt;
    };
    const ts2::sim::FloorSupport support(lot, partitions, {});

    CHECK(support.allowed(0, 0, 0));  // the ground storey always
    CHECK(support.allowed(1, 2, 3));  // the wall under its low edge
    CHECK(support.allowed(1, 2, 2));  // the wall under its high edge
    CHECK(!support.allowed(1, 4, 1));
    CHECK(!support.allowed(1, 0, 3));  // the lot's edge
    CHECK(!support.allowed(5, 2, 3));  // no such level
    // Without the load-bearing style nothing holds the floor up.
    const ts2::sim::FloorSupport unknown(lot, {}, {});
    CHECK(!unknown.allowed(1, 2, 3));

    // A mansard roof holds up a floor on its flat top, three tiles in from each side, and nowhere else.
    ts2::content::Lot roofed;
    roofed.worldBounds = ts2::content::WorldBounds{0, 0, 0, 13, 13, 1};
    roofed.grids[ts2::content::kFloorGridInstance] = makeGrid(14, 14, 2, 8);
    roofed.grids[ts2::content::kFloorHeightGridInstance] = makeGrid(15, 15, 2, 4);
    ts2::roofs::Roof mansard;
    mansard.type = 6;
    mansard.x0 = 10;
    mansard.y0 = 2;
    mansard.x1 = 2;
    mansard.y1 = 9;
    roofed.roofs = {mansard};
    const ts2::sim::FloorSupport onRoof(roofed, {}, {});
    CHECK(onRoof.allowed(1, 5, 5) && onRoof.allowed(1, 6, 5));
    CHECK(!onRoof.allowed(1, 4, 5) && !onRoof.allowed(1, 7, 5) && !onRoof.allowed(1, 5, 4) && !onRoof.allowed(1, 5, 6));
    roofed.roofs[0].type = 5;
    CHECK(!ts2::sim::FloorSupport(roofed, {}, {}).allowed(1, 5, 5));
}

ts2::content::Lot flooredLot() {
    ts2::content::Lot lot;
    lot.worldBounds = ts2::content::WorldBounds{0, 0, 0, 5, 5, 1};
    lot.grids[ts2::content::kFloorGridInstance] = makeGrid(6, 6, 2, 8);
    lot.grids[ts2::content::kSurfaceGridInstance] = makeGrid(6, 6, 2, 4);
    lot.grids[ts2::content::kLockedTileGridInstance] = makeGrid(6, 6, 2, 1);
    lot.grids[ts2::content::kFloorHeightGridInstance] = makeGrid(7, 7, 2, 4);
    lot.grids[ts2::content::kPlatformRegionGridInstance] = makeGrid(6, 6, 2, 16);
    std::ranges::fill(lot.grids[ts2::content::kFloorGridInstance].elements, std::uint8_t{1});
    std::ranges::fill(lot.grids[ts2::content::kSurfaceGridInstance].elements, std::uint8_t{1});
    std::ranges::fill(lot.grids[ts2::content::kPlatformRegionGridInstance].elements, std::uint8_t{0xFF});
    for (std::uint32_t x = 0; x < 7; ++x) {
        for (std::uint32_t y = 0; y < 7; ++y) {
            setHeight(lot.grids[ts2::content::kFloorHeightGridInstance], 1, x, y, 3.0f);
        }
    }
    return lot;
}

void setRegion(ts2::content::Lot& lot, int level, int x, int y, std::uint8_t region) {
    const auto quarters = lot.grids[ts2::content::kPlatformRegionGridInstance].at(level, x, y);
    for (std::size_t i = 0; i < quarters.size(); ++i) {
        quarters[i] = i % 4 == 0 ? region : std::uint8_t{0};
    }
}

void floorsAreLaidWhereTheyMay() {
    auto lot = flooredLot();
    ts2::sim::FloorObjects objects;
    ts2::sim::FloorRules rules{lot, objects, {}, {}, {}, true};
    CHECK(!floorLayRefusal(rules, {0, 2, 2}) && !floorLayRefusal(rules, {1, 2, 2}));
    lot.grids[ts2::content::kLockedTileGridInstance].at(0, 2, 2)[0] = 1;
    CHECK(floorLayRefusal(rules, {0, 2, 2}) == 0x51 && floorLayRefusal(rules, {0, 0, 2}) == 0x51 && floorLayRefusal(rules, {0, 2, 5}) == 0x51);
    CHECK(floorTakeUpRefusal(rules, {0, 2, 2}) == 0x51);
    CHECK(!ts2::sim::floorTileOpen(lot, {0, 2, 2}) && ts2::sim::floorTileOpen(lot, {0, 0, 2}));
    CHECK(!ts2::sim::floorTileOpen(lot, {0, 6, 2}) && !ts2::sim::floorTileOpen(lot, {2, 1, 1}));
    rules.tileLocks = false;
    CHECK(!floorLayRefusal(rules, {0, 2, 2}) && !floorTakeUpRefusal(rules, {0, 2, 2}));
    CHECK(!floorTakeUpRefusal(rules, {-3, -100, 100}) && floorLayRefusal(rules, {9, 100, -100}) == 0x53);
    rules.tileLocks = true;
    setRegion(lot, 0, 3, 3, 3);
    CHECK(floorLayRefusal(rules, {1, 3, 3}) == 0x56);
    setHeight(lot.grids[ts2::content::kFloorHeightGridInstance], 1, 2, 2, 3.5f);
    CHECK(floorLayRefusal(rules, {1, 1, 1}) == 0x53 && !floorLayRefusal(rules, {1, 3, 1}));
    setHeight(lot.grids[ts2::content::kFloorHeightGridInstance], 0, 2, 2, 0.5f);
    CHECK(!floorLayRefusal(rules, {0, 1, 1}));
    rules.heldUp = [](std::int32_t, std::int32_t, std::int32_t) { return false; };
    CHECK(floorLayRefusal(rules, {1, 3, 1}) == 0x52 && !floorLayRefusal(rules, {0, 3, 1}));
}

void objectsKeepFloorsOff() {
    auto lot = flooredLot();
    ts2::sim::FloorObjects objects;
    ts2::sim::FloorRules rules{lot, objects, {}, {}, {}, true};
    constexpr std::uint16_t kOnFloor = 1, kOnGround = 2;
    objects[{0, 2, 2}] = {{1, kOnFloor}};
    CHECK(!floorLayRefusal(rules, {0, 2, 2}) && !floorLayRefusal(rules, {1, 2, 2}));
    objects[{0, 2, 2}] = {{1, kOnGround}};
    CHECK(floorLayRefusal(rules, {0, 2, 2}) == 0x55);
    objects[{0, 2, 2}] = {{1, kOnFloor}};
    setHeight(lot.grids[ts2::content::kFloorHeightGridInstance], 0, 3, 3, 0.25f);
    CHECK(floorLayRefusal(rules, {1, 2, 2}) == 0x55);
    rules.belowExempt = [](const ts2::sim::FloorObject& o) { return o.id == 1; };
    CHECK(!floorLayRefusal(rules, {1, 2, 2}));
}

void objectsKeepTheirFloor() {
    auto lot = flooredLot();
    ts2::sim::FloorObjects objects;
    const ts2::sim::FloorRules rules{lot, objects, {}, {}, {}, true};
    constexpr std::uint16_t kOnFloor = 1, kOnGround = 2, kOverNothing = 0x200;
    objects[{0, 2, 2}] = {{1, kOnFloor}};
    objects[{0, 3, 2}] = {{2, kOnFloor | kOnGround}};
    objects[{1, 2, 2}] = {{3, kOnFloor | kOnGround}};
    objects[{1, 3, 2}] = {{4, kOverNothing}};
    CHECK(floorTakeUpRefusal(rules, {0, 2, 2}) == 0x54 && !floorTakeUpRefusal(rules, {0, 3, 2}));
    CHECK(floorTakeUpRefusal(rules, {1, 2, 2}) == 0x54 && !floorTakeUpRefusal(rules, {1, 3, 2}));
    for (const std::uint8_t region : std::array<std::uint8_t, 3>{0, 1, 2}) {
        setRegion(lot, 0, 2, 2, region);
        CHECK(!floorTakeUpRefusal(rules, {1, 2, 2}));
    }
    setRegion(lot, 0, 2, 2, 3);
    CHECK(floorTakeUpRefusal(rules, {1, 2, 2}) == 0x54);
    setRegion(lot, 1, 2, 2, 4);
    CHECK(!floorTakeUpRefusal(rules, {1, 2, 2}));
    lot.grids[ts2::content::kPlatformRegionGridInstance].at(1, 2, 2)[0] = 5;
    CHECK(floorTakeUpRefusal(rules, {1, 2, 2}) == 0x54 && !floorTakeUpRefusal(rules, {1, 2, 2, 0xC}));
}

void wholeFloorsHaveEveryQuarter() {
    auto lot = flooredLot();
    CHECK(ts2::sim::wholeFloor(lot, {1, 2, 2}) && !ts2::sim::wholeFloor(lot, {1, 6, 2}) && !ts2::sim::wholeFloor(lot, {2, 2, 2}));
    lot.grids[ts2::content::kSurfaceGridInstance].at(1, 2, 2)[0] = 0;
    CHECK(!ts2::sim::wholeFloor(lot, {1, 2, 2}) && ts2::sim::wholeFloor(lot, {1, 2, 2, 0xE}));
    const auto floors = lot.grids[ts2::content::kFloorGridInstance].at(1, 2, 2);
    floors[2] = floors[3] = 0;
    CHECK(!ts2::sim::wholeFloor(lot, {1, 2, 2, 0xE}) && ts2::sim::wholeFloor(lot, {1, 2, 2, 0xC}));
}

void lotTypesLimitBuildAndBuy() {
    ts2::sim::CheatProperties cheats;
    const auto limitsOf = [&](std::uint8_t lotType) {
        ts2::sim::setLimitsForLot(cheats, lotType);
        return std::array{cheats.get("dormspecifictoolsdisabled"), cheats.get("aptSubLotSpecificToolsDisabled"), cheats.get("aptBaseLotSpecificToolsDisabled")};
    };
    CHECK((limitsOf(2) == std::array{true, false, false}));
    CHECK((limitsOf(5) == std::array{true, false, false}));
    CHECK((limitsOf(8) == std::array{false, false, true}));
    CHECK((limitsOf(9) == std::array{false, true, false}));
    CHECK((limitsOf(0) == std::array{false, false, false}));

    ts2::sim::BuildLimits limits;
    limits.rooms = {4, 7};
    CHECK(limits.mayChange(1));
    limits.building = true;
    CHECK(limits.mayChange(1));
    limits.building = false;
    limits.apartment = true;
    CHECK(limits.mayChange(4) && limits.mayChange(7));
    CHECK(!limits.mayChange(0) && !limits.mayChange(1) && !limits.mayChange(-1));
}

void apartmentBuildingsKeepTheirParts() {
    const auto object = [](std::uint32_t guid, std::int16_t category, std::uint16_t type = 4) {
        ts2::sim::SimObject o;
        o.definition = typed(guid, type);
        o.data[0x3B] = category;
        return o;
    };
    ts2::sim::BuildLimits none, apartment, building;
    apartment.apartment = true;
    building.building = true;
    CHECK(!none.partOfBuilding(object(1, 0x13)));
    CHECK(apartment.partOfBuilding(object(1, 0x13)) && building.partOfBuilding(object(1, 0x13)));
    CHECK(!apartment.partOfBuilding(object(1, 0x20)) && !building.partOfBuilding(object(1, 0x20)));
    CHECK(apartment.partOfBuilding(object(1, 0x58)) && !building.partOfBuilding(object(1, 0x58)));
    CHECK(apartment.partOfBuilding(object(0xB4C1CFC0, 0)) && building.partOfBuilding(object(0xB4C1CFC0, 0)));
    CHECK(apartment.partOfBuilding(object(0x8C91BB94, 0)) && !building.partOfBuilding(object(0x8C91BB94, 0)));

    ts2::sim::ObjectType master;
    master.definition = typed(2);
    ts2::sim::BuildLimits dorm;
    dorm.dorm = true;
    CHECK(dorm.dormKeeps(object(1, 0, 8), master) && dorm.dormKeeps(object(1, 0, 9), master));
    CHECK(!dorm.dormKeeps(object(1, 0), master) && !none.dormKeeps(object(1, 0, 8), master));
    for (const std::uint16_t type : {std::uint16_t{1}, std::uint16_t{8}, std::uint16_t{0x80}}) {
        master.definition.fields[0x45] = type;
        CHECK(dorm.dormKeeps(object(1, 0), master));
    }
    master.definition.fields[0x45] = 4;
    CHECK(!dorm.dormKeeps(object(1, 0), master));
}

using ts2::sim::ChimneyPart;
using ts2::sim::ChimneyPiece;

ts2::sim::ChimneySite chimneySite(int rooms) {
    ts2::sim::ChimneySite site;
    site.level = 1;
    site.highest = 4;
    site.heldUp = [rooms](int level) { return level <= rooms; };
    site.floorHeight = [](int level) { return level == 0 ? 0.0f : 0.75f + 3.0f * static_cast<float>(level - 1); };
    site.closed = [](int) { return false; };
    return site;
}

void chimneysReachOverTheRoof() {
    auto site = chimneySite(2);
    const auto low = ts2::sim::planChimney(site);
    CHECK(low && low->below == 1);
    CHECK((low && low->pieces == std::vector<ChimneyPiece>{{ChimneyPart::Foundation, 0, 0},
                                                           {ChimneyPart::Chimney, 1, 0},
                                                           {ChimneyPart::TopFootprint, 2, 0},
                                                           {ChimneyPart::Top, 2, 1},
                                                           {ChimneyPart::Top, 2, 2}}));
    site.roofHeight = 6.5f;
    const auto high = ts2::sim::planChimney(site);
    CHECK(high && high->pieces.size() == 7 && high->pieces.back() == (ChimneyPiece{ChimneyPart::Top, 2, 4}));
    site.roofHeight = 1e30f;
    const auto broken = ts2::sim::planChimney(site);
    CHECK(broken && broken->pieces.size() == 67);
}

void chimneysStopAtRoomsBelow() {
    auto site = chimneySite(2);
    site.closed = [](int level) { return level == 0; };
    const auto plan = ts2::sim::planChimney(site);
    CHECK(plan && plan->below == 0 && plan->pieces.front() == (ChimneyPiece{ChimneyPart::Chimney, 1, 0}));
    site = chimneySite(2);
    site.joins = true;
    const auto joined = ts2::sim::planChimney(site);
    CHECK(joined && joined->below == 0 && joined->pieces.front() == (ChimneyPiece{ChimneyPart::Chimney, 1, 0}));
}

void chimneysWithNothingAboveGetOneCap() {
    auto site = chimneySite(1);
    const auto plan = ts2::sim::planChimney(site);
    CHECK((plan && plan->pieces == std::vector<ChimneyPiece>{
                                       {ChimneyPart::Foundation, 0, 0}, {ChimneyPart::Chimney, 1, 0}, {ChimneyPart::TopFootprint, 2, 0}}));
    site.highest = 1;
    const auto last = ts2::sim::planChimney(site);
    CHECK(last && last->pieces.back() == (ChimneyPiece{ChimneyPart::Top, 1, 3}));
    site.highest = 4;
    site.floorHeight = [](int level) { return 2.0f * static_cast<float>(level); };
    CHECK(!ts2::sim::planChimney(site));
    site.joins = true;
    CHECK(ts2::sim::planChimney(site).has_value());
}

void stovePipesStartAboveTheStove() {
    auto site = chimneySite(1);
    site.hearth = true;
    const auto low = ts2::sim::planChimney(site);
    CHECK((low && low->below == 0 && low->pieces == std::vector<ChimneyPiece>{{ChimneyPart::TopFootprint, 2, 0}}));
    site = chimneySite(3);
    site.hearth = true;
    const auto high = ts2::sim::planChimney(site);
    CHECK(high && high->below == 0 && high->pieces.front() == (ChimneyPiece{ChimneyPart::Chimney, 2, 0}));
}

} // namespace

std::vector<Test> placementTests() {
    return {
        {"lot types limit Build and Buy mode", lotTypesLimitBuildAndBuy},
        {"apartment buildings keep their parts", apartmentBuildingsKeepTheirParts},
        {"placement ground rules run in order", groundRulesRunInOrder},
        {"every broken ground rule is named", everyBrokenGroundRuleIsNamed},
        {"round pool corners refuse what needs the edge", roundPoolCornersRefuseWhatNeedsTheEdge},
        {"pools below count by quarter", poolsBelowCountByQuarter},
        {"the lowest placement error is shown", lowestPlacementErrorIsShown},
        {"arch ends stop footprints", archEndsStopFootprints},
        {"placement walls through footprints", wallsThroughFootprints},
        {"placement roofs leave room", roofsLeaveRoom},
        {"round pool corners and awning posts block routes", roundPoolCornersBlockRoutes},
        {"placement roofs high up leave the ground free", roofsHighUpLeaveTheGroundFree},
        {"floors need support from below", floorsNeedSupport},
        {"chimneys: end over the roof", chimneysReachOverTheRoof},
        {"chimneys: stop at rooms below the mantle", chimneysStopAtRoomsBelow},
        {"chimneys: one cap with nothing above", chimneysWithNothingAboveGetOneCap},
        {"chimneys: a stove's pipes start above it", stovePipesStartAboveTheStove},
        {"floor check: where a floor may be laid", floorsAreLaidWhereTheyMay},
        {"floor check: objects in a floor's way", objectsKeepFloorsOff},
        {"floor check: objects that need their floor", objectsKeepTheirFloor},
        {"floor check: a whole floor", wholeFloorsHaveEveryQuarter},
    };
}
