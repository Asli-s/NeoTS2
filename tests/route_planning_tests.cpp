// Route planning: the route grid and its items, the path search over levels and stairs, the path
// passes, slot and placement goals, footprints, Snap, and walks and steps as the game plans them.
#include "test_support.hpp"

#include "scene/scene.hpp"
#include "sim/animation.hpp"
#include "sim/ground_click.hpp"
#include "sim/lot_save.hpp"
#include "sim/lot_world.hpp"
#include "sim/idle_spot.hpp"
#include "sim/object_footprint.hpp"
#include "sim/route_portals.hpp"
#include "sim/walking.hpp"
#include "sim/path_passes.hpp"
#include "sim/route_world.hpp"
#include "sim/snap.hpp"
#include "sim/step_over.hpp"
#include "sim/turn.hpp"
#include "sim/walk_path.hpp"
#include "sim/walk_plan.hpp"
#include <limits>
#include <map>
#include <random>

namespace {

// A fence post routes as its post's footprint around the post's point (route axes swap the wall
// graph's), padded by an eighth of a tile. Fences that don't stop Sims give nothing.
void postRouteItemsUseThePostFootprint() {
    using namespace ts2::sim;
    const std::vector<ts2::fencepostlayer::Post> posts{{1, 13, 9, 0xAD0DABD2}, {1, 5, 5, 0x0D0EACC7}, {2, 1, 1, 0xAD0DABD2}};
    const auto items = postRouteItems(posts, 1, [](std::uint32_t guid) -> std::optional<RouteRect> {
        if (guid != 0xAD0DABD2) return std::nullopt;
        return RouteRect{-0.08f, -0.07f, 0.08f, 0.07f};
    });
    CHECK(items.size() == 2);
    CHECK(items[0].rect.x0 == 9 - 0.08f && items[0].rect.y1 == 13 + 0.07f && items[0].type == 15);
    CHECK(items[1].rect.x0 == 9 - 0.08f - 0.125f && items[1].type == 14);
}

void objectFootprintsFollowTheModel() {
    using namespace ts2::sim;
    namespace sg = ts2::scenegraph;
    // A resource node with one data list: footprint / "0" / "(0,0)", a 16x16 mask with only the
    // first row's first two bits set (one cell at the tile's -x, +y corner once halved).
    std::vector<std::uint8_t> data;
    auto u8 = [&](std::uint8_t v) { data.push_back(v); };
    auto u32 = [&](std::uint32_t v) { for (int i = 0; i < 4; ++i) u8(static_cast<std::uint8_t>(v >> (8 * i))); };
    auto str = [&](std::string_view s) { u8(static_cast<std::uint8_t>(s.size())); data.insert(data.end(), s.begin(), s.end()); };
    u32(0);  // no links
    u32(1);  // one block...
    u32(0x6A836D56);  // ...a data list
    str("cDataListExtension"); u32(0x6A836D56); u32(1);
    str("cExtension"); u32(0); u32(3);
    u8(7); str("footprint"); u32(1);
    u8(7); str("0"); u32(2);
    u8(2); str("minx"); u32(0);
    u8(9); str("(0,0)"); u32(32); u8(0x03); for (int i = 1; i < 32; ++i) u8(0);
    const auto lists = sg::parseDataLists(data);
    CHECK(lists.size() == 1 && lists[0].name == "footprint");

    FootprintShape shape;
    shape.masks = &lists[0];
    const auto local = footprintRects(shape);
    CHECK(local.size() == 1);
    CHECK(std::abs(local[0].x0 + 0.49f) < 1e-4f && std::abs(local[0].y1 - 0.49f) < 1e-4f && std::abs(local[0].x1 + 0.385f) < 1e-4f);
    // Turned a quarter (direction 2), the corner moves to the tile's -x, -y corner.
    const auto placed = placeFootprint(local, 3.5f, 4.5f, 2);
    CHECK(std::abs(placed[0].x0 - 3.01f) < 1e-4f && std::abs(placed[0].y0 - 4.01f) < 1e-4f && std::abs(placed[0].x1 - 3.115f) < 1e-4f);

    auto wide = lists[0];
    auto beside = wide.items[0].items[1];
    beside.name = "(1,-2)";
    wide.items[0].items.push_back(beside);
    FootprintShape spanning;
    spanning.masks = &wide;
    CHECK(footprintRects(spanning).size() == 1);
    spanning.allTiles = true;
    const auto both = footprintRects(spanning);
    CHECK(both.size() == 2 && std::abs(both[1].x0 - 0.51f) < 1e-4f && std::abs(both[1].y1 - 2.49f) < 1e-4f);
    spanning.masks = nullptr;
    spanning.modelBox = RouteRect{-0.9f, -0.7f, 0.9f, 1.2f};
    const auto whole = footprintRects(spanning);
    CHECK(whole.size() == 1 && whole[0].x0 == -0.9f && whole[0].y0 == -1.2f && whole[0].x1 == 0.9f && whole[0].y1 == 0.7f);

    // A stair piece: a square tile, inset half a tile on one side and a quarter on the other.
    FootprintShape stair;
    stair.square = true;
    stair.insets = 0x0408;
    const auto step = placeFootprint(footprintRects(stair), 10.5f, 27.5f, 4);
    CHECK(std::abs(step[0].x0 - 10.01f) < 1e-4f && std::abs(step[0].y0 - 27.26f) < 1e-4f && std::abs(step[0].x1 - 10.99f) < 1e-4f &&
          std::abs(step[0].y1 - 27.49f) < 1e-4f);

    FootprintShape hoop;
    hoop.square = true;
    hoop.insets = 0x0080;
    const auto facing0 = placeFootprint(footprintRects(hoop), 10.5f, 27.5f, 0);
    CHECK(std::abs(facing0[0].x0 - 10.01f) < 1e-4f && std::abs(facing0[0].x1 - 10.49f) < 1e-4f && std::abs(facing0[0].y1 - 27.99f) < 1e-4f);
    const auto facing2 = placeFootprint(footprintRects(hoop), 10.5f, 27.5f, 2);
    CHECK(std::abs(facing2[0].y0 - 27.01f) < 1e-4f && std::abs(facing2[0].y1 - 27.49f) < 1e-4f && std::abs(facing2[0].x1 - 10.99f) < 1e-4f);

    // A thin picture (the Piranha tri-pennant's extent) on a wall: routing snaps it after the turn,
    // so its sliver grows toward the wall, while the placement test's footprint grows into the room
    // as the game's does (0.26 to 0.365 from the tile's middle, facing 6 at the wall).
    FootprintShape pennant;
    pennant.modelBox = RouteRect{-0.411f, -0.413f, 0.489f, -0.398f};
    const auto toWall = placeFootprint(footprintRects(pennant), 30.5f, 13.5f, 6);
    const auto intoRoom = placeFootprintTurned(footprintRects(pennant), 30.5f, 13.5f, 6);
    CHECK(toWall.size() == 1 && toWall[0].x1 > 31.0f);
    CHECK(intoRoom.size() == 1 && std::abs(intoRoom[0].x0 - 30.76f) < 1e-4f && std::abs(intoRoom[0].x1 - 30.865f) < 1e-4f &&
          std::abs(intoRoom[0].y0 - 13.011f) < 1e-3f && std::abs(intoRoom[0].y1 - 13.865f) < 1e-4f);

    // Types and costs, with the game's own flags for these objects.
    CHECK(footprintRouting(0x90, 300, 0x20a0, 4, false).passable && footprintRouting(0x90, 300, 0x20a0, 4, false).cost == 4);  // daisies
    CHECK(footprintRouting(0x0, 0, 0x30a4, 4, false).type == 9);   // a table
    CHECK(footprintRouting(0x8000, 0, 0x20a4, 4, false).type == 11);  // a fridge
    CHECK(footprintRouting(0x400, 0, 0x24, 4, true).type == 5);   // a curtain
    CHECK(!footprintRouting(0x4, 0, 0x2024, 4, false).added);     // a wall lamp-like object
    CHECK(footprintRouting(0x4, 0, 0x2024, 4, true).cost == 1);   // a mirror

    // A multi-tile part one tile along +x of a lead turned a quarter is the model's tile (0, -1).
    int tx = 9, ty = 9;
    CHECK(footprintTileOf(5.5f, 5.5f, 2, 6.5f, 5.5f, tx, ty));
    CHECK(tx == 0 && ty == -1);

    // Bad data: far or broken positions, lists nested too deep, rectangles that aren't numbers.
    CHECK(!footprintTileOf(5.5f, 5.5f, 0, 1e9f, 5.5f, tx, ty) && tx == 0 && ty == 0);
    CHECK(!footprintTileOf(5.5f, 5.5f, 0, std::nanf(""), 5.5f, tx, ty));
    CHECK(footprintTile(lists[0], 0, 0, -2147483647 - 1).empty());
    CHECK(placeFootprint({{std::nanf(""), 0, 1, 1}}, 3.5f, 4.5f, 0).empty());
    std::vector<std::uint8_t> deep;
    auto deepU32 = [&](std::uint32_t v) { for (int i = 0; i < 4; ++i) deep.push_back(static_cast<std::uint8_t>(v >> (8 * i))); };
    auto deepStr = [&](std::string_view s) { deep.push_back(static_cast<std::uint8_t>(s.size())); deep.insert(deep.end(), s.begin(), s.end()); };
    deepU32(0); deepU32(1); deepU32(0x6A836D56);
    deepStr("cDataListExtension"); deepU32(0x6A836D56); deepU32(1);
    deepStr("cExtension"); deepU32(0); deepU32(3);
    for (int i = 0; i < 40; ++i) { deep.push_back(7); deepStr("x"); deepU32(1); }
    bool threw = false;
    try {
        sg::parseDataLists(deep);
    } catch (const std::exception&) {
        threw = true;
    }
    CHECK(threw);
    RouteGrid huge(std::numeric_limits<float>::infinity(), 1e30f);
    huge.add({{std::nanf(""), 0, 1, 1}});
    huge.add({{0, 0, 1e30f, 0.5f}});
    CHECK(huge.items().size() == 1 && huge.cells().size() < 100000);
}

// One route tile per floored tile with roads costing more, bare ground on the ground level, a
// foundation under raised floors, and strips along floor edges.
void floorRouteItemsFollowTheFloors() {
    using namespace ts2::sim;
    // A 3 x 2 lot (route tiles) with two levels. The floor grid is indexed (level, y, x) in route terms.
    ts2::array3d::Array3D floors;
    floors.width = 2;   // route height
    floors.height = 3;  // route width
    floors.levels = 2;
    floors.elementSize = 8;
    floors.elements.assign(2 * 2 * 3 * 8, 0);
    auto setFloor = [](ts2::array3d::Array3D& grid, int level, int x, int y, std::int16_t pattern) {
        const std::size_t at = ((static_cast<std::size_t>(level) * 2 + static_cast<std::size_t>(y)) * 3 + static_cast<std::size_t>(x)) * 8;
        for (std::size_t q = 0; q < 4; ++q) grid.elements[at + q * 2] = static_cast<std::uint8_t>(pattern);
    };
    setFloor(floors, 0, 0, 0, 1);  // a road tile on the ground
    setFloor(floors, 1, 2, 1, 2);  // one raised tile
    std::map<std::uint16_t, ts2::stringmap::Entry> patterns{{1, {"Road_asphalt", 1}}, {2, {"6cc25ec0", 1}}, {3, {"road_crosswalk_00", 1}}};
    const std::map<std::string, float> costs{{"road_asphalt", 4.0f}, {"road_crosswalk_00", 1.0f}};
    // Corner heights (one more corner than tiles each way): the ground at 0, the level above 1 up from
    // route x 2 on (a foundation) and a full storey up before it.
    ts2::array3d::Array3D heights;
    heights.width = 3;
    heights.height = 4;
    heights.levels = 2;
    heights.elementSize = 4;
    heights.elements.assign(2 * 3 * 4 * 4, 0);
    for (int cy = 0; cy < 3; ++cy) {
        for (int cx = 0; cx < 4; ++cx) {
            const float h = cx >= 2 ? 1.0f : 3.0f;
            std::memcpy(&heights.elements[((3 + static_cast<std::size_t>(cy)) * 4 + static_cast<std::size_t>(cx)) * 4], &h, 4);
        }
    }
    // Every quarter of both levels has a surface.
    ts2::array3d::Array3D surface;
    surface.width = 2;
    surface.height = 3;
    surface.levels = 2;
    surface.elementSize = 4;
    surface.elements.assign(2 * 2 * 3 * 4, 1);

    const auto ground = floorRouteItems(floors, &heights, &surface, patterns, costs, 0, 0, 3, 2);
    auto has = [](const std::vector<RouteItem>& items, RouteRect r, int type, float cost) {
        return std::any_of(items.begin(), items.end(), [&](const RouteItem& i) {
            return i.rect.x0 == r.x0 && i.rect.y0 == r.y0 && i.rect.x1 == r.x1 && i.rect.y1 == r.y1 && i.type == type && i.cost == cost;
        });
    };
    CHECK(has(ground, {0, 0, 1, 1}, 0, 4));          // the road
    CHECK(has(ground, {1, 0, 2, 1}, 0, 1.3f));       // bare ground
    CHECK(has(floorRouteItems(floors, &heights, &surface, patterns, costs, 0, 0, 3, 2, nullptr, {}, 3), {1, 0, 2, 1}, 0, 3));
    auto crossing = floors;
    setFloor(crossing, 0, 0, 0, 3);
    CHECK(has(floorRouteItems(crossing, &heights, &surface, patterns, costs, 0, 0, 3, 2), {0, 0, 1, 1}, 0, 1));
    CHECK(!has(ground, {2, 1, 3, 2}, 0, 1.3f));      // no ground under the raised floor...
    CHECK(has(ground, {2, 1, 3, 2}, 7, kBlockedCost));  // ...but its foundation
    CHECK(has(ground, {0, 0, 0.125f, 1}, 2, 1));     // the lot's edge

    auto hill = heights;
    const auto raise = [&](float h) { std::memcpy(&hill.elements[1 * 4], &h, 4); };
    const auto onHill = [&] { return floorRouteItems(floors, &hill, &surface, patterns, costs, 0, 0, 3, 2); };
    raise(0.5f);
    CHECK(has(onHill(), {1, 0, 2, 1}, 0, 1.3f));
    raise(0.75f);
    CHECK(has(onHill(), {1, 0, 2, 1}, 0, 5) && has(onHill(), {0, 0, 1, 1}, 0, 5));
    raise(1);
    CHECK(has(onHill(), {1, 0, 2, 1}, 15, kBlockedCost) && !has(onHill(), {1, 0, 2, 1}, 0, 5));
    CHECK(has(onHill(), {0.875f, -0.125f, 2.125f, 1.125f}, 14, 1));
    const std::map<std::string, float> extremes{{"road_asphalt", 0.0f}};
    CHECK(has(floorRouteItems(floors, &heights, &surface, patterns, extremes, 0, 0, 3, 2), {0, 0, 1, 1}, 0, 0.5f));

    const auto upper = floorRouteItems(floors, &heights, &surface, patterns, costs, 1, 0, 3, 2);
    CHECK(has(upper, {2, 1, 3, 2}, 0, 1));
    CHECK(has(upper, {2, 1, 2.125f, 2}, 2, 1));      // edges all round the lone tile
    CHECK(upper.size() == 5);

    // A second storey a full storey up leaves the ground floor below it walkable.
    auto storeys = floors;
    setFloor(storeys, 1, 0, 1, 2);
    const auto under = floorRouteItems(storeys, &heights, &surface, patterns, costs, 0, 0, 3, 2);
    CHECK(has(under, {0, 1, 1, 2}, 0, 1.3f) && !has(under, {0, 1, 1, 2}, 7, kBlockedCost));
    CHECK(has(under, {2, 1, 3, 2}, 7, kBlockedCost));
    // A level above without its surface flag in a quarter is no foundation.
    auto holed = surface;
    holed.elements[((2 + 1) * 3 + 2) * 4 + 3] = 0;
    CHECK(!has(floorRouteItems(floors, &heights, &holed, patterns, costs, 0, 0, 3, 2), {2, 1, 3, 2}, 7, kBlockedCost));

    // A pond: the water stands above the terrain at one corner, so the four tiles round it block.
    ts2::terrain::Array2D water;
    water.width = 4;  // corners, along the grids' first axis
    water.height = 3;
    water.elementSize = 4;
    water.elements.assign(4 * 3 * 4, 0);
    const float surfaceHeight = 0.5f, below = -0.5f;
    for (std::size_t i = 0; i < 12; ++i) std::memcpy(&water.elements[i * 4], &below, 4);
    std::memcpy(&water.elements[(1 * 4 + 1) * 4], &surfaceHeight, 4);
    const auto pond = floorRouteItems(floors, &heights, &surface, patterns, costs, 0, 0, 3, 2, &water);
    CHECK(has(pond, {1, 0, 2, 1}, 15, kBlockedCost) && !has(pond, {1, 0, 2, 1}, 0, 1.3f));
    CHECK(has(pond, {0.875f, -0.125f, 2.125f, 1.125f}, 14, 1));
    CHECK(has(pond, {0, 0, 1, 1}, 15, kBlockedCost));
    CHECK(has(pond, {2, 0, 3, 1}, 0, 1.3f));
    CHECK(!has(floorRouteItems(floors, &heights, &surface, patterns, costs, 1, 0, 3, 2, &water), {1, 0, 2, 1}, 15, kBlockedCost));

    // On a lot whose grid starts a level below the ground, grid level 1 is the ground storey.
    const auto pool = floorRouteItems(floors, &heights, &surface, patterns, costs, 0, -1, 3, 2);
    CHECK(has(pool, {2, 1, 3, 2}, 0, 1));
    CHECK(!has(pool, {0, 0, 1, 1}, 0, 4));
}

void floorEdgesAskForAPoolOrAStandIn() {
    using namespace ts2::sim;
    ts2::array3d::Array3D floors, surface;
    floors.width = surface.width = 3;
    floors.height = surface.height = 1;
    floors.levels = surface.levels = 3;
    floors.elementSize = 8;
    surface.elementSize = 4;
    floors.elements.assign(3 * 3 * 8, 0);
    surface.elements.assign(3 * 3 * 4, 1);
    const auto pave = [&](std::size_t level, std::size_t x) { for (std::size_t q = 0; q < 4; ++q) floors.elements[(level * 3 + x) * 8 + q * 2] = 1; };
    pave(0, 1);
    std::fill_n(surface.elements.begin() + (3 + 1) * 4, 4, std::uint8_t{0});
    pave(2, 0);
    const auto items = [&](int level, const FloorSurroundings& around) {
        return floorRouteItems(floors, nullptr, &surface, {}, {}, level, -1, 1, 3, nullptr, {}, kGroundCost, around);
    };
    const auto strips = [](const std::vector<RouteItem>& list, float y0) {
        return std::ranges::count_if(list, [&](const RouteItem& i) { return i.type == 2 && i.rect.x0 == 0 && i.rect.x1 == 1 && i.rect.y0 == y0; });
    };
    constexpr float kFar = 0.875f;
    FloorSurroundings pool;
    pool.pool = [](int level, int x, int y, int) { return level == -1 && x == 1 && y == 0; };
    CHECK(strips(items(0, {}), kFar) == 0);
    CHECK(strips(items(0, pool), kFar) == 1 && strips(items(0, pool), 2) == 1);
    const std::vector<ts2::content::CurvedPoolCorner> corners{{2, 1, 0, 1}};
    pool.roundCorners = &corners;
    CHECK(strips(items(0, pool), kFar) == 0 && strips(items(0, pool), 2) == 0);
    FloorSurroundings ship;
    CHECK(strips(items(1, ship), kFar) == 1);
    ship.standIn = [](int level, int x, int y) { return level == 1 && x == 1 && y == 0; };
    CHECK(strips(items(1, ship), kFar) == 0);
}

void aTileCutByADiagonalWallHasTwoFloors() {
    using namespace ts2::sim;
    constexpr std::uint8_t kLow = 1 | 8, kHigh = 2 | 4;  // route low y and low x, high x and high y
    ts2::array3d::Array3D floors, surface, saved;
    floors.width = floors.height = saved.width = saved.height = 1;
    surface.width = surface.height = 1;
    floors.levels = surface.levels = saved.levels = 2;
    floors.elementSize = saved.elementSize = 8;
    surface.elementSize = 4;
    floors.elements.assign(16, 0);
    saved.elements.assign(16, 0);
    surface.elements.assign(8, 1);
    const auto set = [](ts2::array3d::Array3D& grid, int level, std::uint8_t quarters, std::uint8_t value) {
        for (std::size_t q = 0; q < 4; ++q) {
            if (quarters & (1u << q)) grid.elements[static_cast<std::size_t>(level) * 8 + q * 2] = value;
        }
    };
    const std::map<std::uint16_t, ts2::stringmap::Entry> patterns{{1, {"road_asphalt", 1}}, {2, {"deck", 1}}};
    const std::map<std::string, float> costs{{"road_asphalt", 4.0f}};
    set(floors, 0, kLow, 1);
    set(floors, 0, kHigh, 2);
    const auto items = [&](int level, const RouteRooms& rooms, const ts2::array3d::Array3D* heights = nullptr) {
        return floorRouteItems(floors, heights, &surface, patterns, costs, level, 0, 1, 1, nullptr, rooms);
    };
    const auto cellAt = [](const std::vector<RouteItem>& list, float x, float y) {
        RouteGrid grid(1, 1);
        for (const auto& item : list) grid.add(item);
        return grid.passage(grid.cells()[static_cast<std::size_t>(grid.leafAt(x, y))]);
    };
    RoomMap none(saved, 0);
    const auto whole = items(0, {&none, &none});
    CHECK(whole.size() == 5 && whole.front().cost == kGroundCost && whole.front().quarters == 15);
    auto paved = floors;
    set(paved, 0, 15, 1);
    CHECK(floorRouteItems(paved, nullptr, &surface, patterns, costs, 0, 0, 1, 1, nullptr, {&none, &none}).front().cost == 4);
    set(paved, 0, kHigh, 0);
    CHECK(floorRouteItems(paved, nullptr, &surface, patterns, costs, 0, 0, 1, 1, nullptr, {&none, &none}).front().cost == kGroundCost);

    set(saved, 0, kHigh, 3);
    const RoomMap halves(saved, 0);
    for (const RouteRooms& rooms : {RouteRooms{&halves, &none}, RouteRooms{&none, &halves}}) {
        const auto cut = items(0, rooms);
        CHECK(std::count_if(cut.begin(), cut.end(), [](const RouteItem& i) { return i.type == 0; }) == 16);
        CHECK(cellAt(cut, 0.2f, 0.4f).cost == 4 && cellAt(cut, 0.4f, 0.2f).cost == 4);
        CHECK(cellAt(cut, 0.8f, 0.6f).cost == 1 && cellAt(cut, 0.6f, 0.8f).cost == 1);
        const auto strips = std::count_if(cut.begin(), cut.end(), [](const RouteItem& i) { return i.type == 2; });
        CHECK(strips == 12);
    }

    set(floors, 1, 8, 2);
    const auto quarter = items(1, {&none, &none});
    const auto has = [&](RouteRect r, int type) {
        return std::any_of(quarter.begin(), quarter.end(), [&](const RouteItem& i) { return i.rect == r && i.type == type && i.quarters == 8; });
    };
    CHECK(quarter.size() == 4 + 3 + 2 + 2 + 3);
    CHECK(has({0, 0, 0.125f, 1}, 0) && has({0.125f, 0.125f, 0.25f, 0.875f}, 0) && has({0.25f, 0.25f, 0.375f, 0.75f}, 0) &&
          has({0.375f, 0.375f, 0.5f, 0.625f}, 0));
    CHECK(has({0, 0, 0.125f, 0.125f}, 2) && has({0.25f, 0.625f, 0.375f, 0.75f}, 2));
    set(floors, 1, 8, 0);

    set(floors, 1, kHigh, 2);
    ts2::array3d::Array3D heights;
    heights.width = heights.height = heights.levels = 2;
    heights.elementSize = 4;
    heights.elements.assign(32, 0);
    const float up = 1;
    for (std::size_t corner = 4; corner < 8; ++corner) std::memcpy(&heights.elements[corner * 4], &up, 4);
    const auto raised = items(0, {&halves, &none}, &heights);
    CHECK(cellAt(raised, 0.8f, 0.6f).type == 7 && cellAt(raised, 0.6f, 0.8f).type == 7);
    CHECK(cellAt(raised, 0.05f, 0.4f).type <= 2 && cellAt(raised, 0.4f, 0.05f).type <= 2);

    surface.elements[0] = surface.elements[3] = 0;
    const auto hole = items(0, {&halves, &none}, &heights);
    CHECK(std::none_of(hole.begin(), hole.end(), [](const RouteItem& i) { return (i.quarters & kLow) != 0; }));
}

void objectRouteItemsFollowTheGameRules() {
    using namespace ts2::sim;
    MemoryCodeSource code;
    ts2::objd::ObjectDefinition definition;
    definition.fields.assign(0x70, 0);
    definition.fields[ts2::objd::field::kType] = 4;
    code.addObjectType(kObjectGroup, definition);
    const ObjectType& type = *code.objectType(definition.guid());

    // A square footprint (data 8 bit 0x80): a blocking core and a padded copy.
    SimObject table;
    table.id = 7;
    table.x = 3 * 65536 + 32768;  // 3.5
    table.y = 4 * 65536 + 32768;  // 4.5
    table.data[8] = 0x80;
    auto items = objectRouteItems(table, table, type, code, nullptr);
    CHECK(items.size() == 2 && items[0].type == 11 && items[1].type == 10 && items[0].owner == 7);
    CHECK(std::abs(items[0].rect.x0 - 3.01f) < 1e-4f && std::abs(items[1].rect.x0 - 2.885f) < 1e-4f);

    // Held in a slot, off the lot, or a door: nothing.
    SimObject held = table;
    held.data[2] = 3;
    CHECK(objectRouteItems(held, held, type, code, nullptr).empty());
    SimObject offLot = table;
    offLot.x = kOffLot;
    CHECK(objectRouteItems(offLot, offLot, type, code, nullptr).empty());
    ts2::objd::ObjectDefinition door = definition;
    door.fields[ts2::objd::field::kType] = 8;
    door.fields[ts2::objd::field::kGuid1] = 1;
    code.addObjectType(kObjectGroup, door);
    // A door (no model here) with no way through it adds nothing. A way gets a doorway square halfway
    // between its ends.
    const ObjectType& doorType = *code.objectType(door.guid());
    CHECK(objectRouteItems(table, table, doorType, code, nullptr).empty());
    const RouteDoor straight[] = {{3.5f, 4.5f, 3.5f, 5.5f}};
    const auto doorItems = objectRouteItems(table, table, doorType, code, nullptr, straight);
    CHECK(doorItems.size() == 1 && doorItems[0].kind == RouteItemKind::Solid && doorItems[0].cost == 1);
    CHECK(std::abs(doorItems[0].rect.y0 - 4.8f) < 1e-4f && std::abs(doorItems[0].rect.y1 - 5.2f) < 1e-4f);
    CHECK(doorItems.size() == 1 && doorItems[0].door == straight[0]);
    // A diagonal way (the Pleasants' diagonal bedroom door) gets two more, a quarter tile either side
    // along it. Another part of the door adds nothing.
    const RouteDoor diagonal[] = {{15.146f, 17.854f, 15.854f, 17.146f}};
    const auto diagonalItems = objectRouteItems(table, table, doorType, code, nullptr, diagonal);
    const auto hasSquareAt = [&](float x, float y) {
        return std::any_of(diagonalItems.begin(), diagonalItems.end(), [&](const RouteItem& i) {
            return std::abs((i.rect.x0 + i.rect.x1) / 2 - x) < 1e-3f && std::abs((i.rect.y0 + i.rect.y1) / 2 - y) < 1e-3f &&
                   std::abs(i.rect.x1 - i.rect.x0 - 0.4f) < 1e-4f;
        });
    };
    CHECK(diagonalItems.size() == 3 && hasSquareAt(15.5f, 17.5f) && hasSquareAt(15.6768f, 17.3232f) && hasSquareAt(15.3232f, 17.6768f));
    SimObject part = table;
    part.id = 8;
    CHECK(objectRouteItems(part, table, doorType, code, nullptr, diagonal).empty());
}

// A model's footprint masks name the tiles they cover as "(x,y)" in model coordinates, y against
// route y. Other names and masks of the wrong size are left out.
void footprintMaskTilesAreNamed() {
    using ts2::scenegraph::DataValue;
    DataValue graphic;
    graphic.type = DataValue::Type::List;
    graphic.name = "0";
    for (const char* name : {"(0,0)", "(-1,-1)", "(1,x)", "minx", "(0,-1)"}) {
        DataValue mask;
        mask.type = DataValue::Type::Bytes;
        mask.name = name;
        mask.bytes.assign(32, 0xFF);
        graphic.items.push_back(mask);
    }
    graphic.items.back().bytes.resize(4);
    DataValue footprint;
    footprint.type = DataValue::Type::List;
    footprint.items.push_back(graphic);
    const std::vector<std::pair<int, int>> tiles{{0, 0}, {-1, 1}};
    CHECK(ts2::sim::footprintMaskTiles(footprint, 0) == tiles);
}

// Leaves by place, each with its items' values, for comparing two grids whatever their cell order.
std::map<std::tuple<int, int, int>, std::vector<std::tuple<float, float, float, float, int, std::uint32_t>>> routeLeaves(
    const ts2::sim::RouteGrid& grid) {
    std::map<std::tuple<int, int, int>, std::vector<std::tuple<float, float, float, float, int, std::uint32_t>>> leaves;
    for (const auto& cell : grid.cells()) {
        if (!cell.isLeaf()) continue;
        auto& items = leaves[{cell.level, cell.x, cell.y}];
        for (const int i : cell.items) {
            const auto& item = grid.items()[static_cast<std::size_t>(i)];
            items.emplace_back(item.rect.x0, item.rect.y0, item.rect.x1, item.rect.y1, item.type, item.owner);
        }
        std::sort(items.begin(), items.end());
    }
    return leaves;
}

// Removing an object's items merges the cells it split, leaving the grid a fresh build of the rest
// would give. Items of another kind under the same id stay.
void routeGridRemovalMergesCells() {
    using namespace ts2::sim;
    const RouteItem floor{{0, 0, 8, 8}, 1, 0, RouteItemKind::Floor, true, 0};
    const RouteItem wall{{3.925f, 0, 4.075f, 4}, kBlockedCost, 15, RouteItemKind::Wall, false, 7};
    const RouteItem table{{1.01f, 5.01f, 2.99f, 6.99f}, kBlockedCost, 11, RouteItemKind::Object, false, 7};
    const RouteItem tablePadding{{0.885f, 4.885f, 3.115f, 7.115f}, kBlockedCost, 10, RouteItemKind::Object, false, 7};
    const RouteItem chair{{5.2f, 5.2f, 5.8f, 5.8f}, kBlockedCost, 11, RouteItemKind::Object, false, 9};

    RouteGrid grid(8, 8);
    for (const auto& item : {floor, wall, table, tablePadding, chair}) grid.add(item);
    const std::size_t cellsBefore = grid.cells().size();
    CHECK(grid.itemsOf(RouteItemKind::Object, 7).size() == 2);
    const std::uint32_t owners[] = {7};
    grid.remove(RouteItemKind::Object, owners);

    RouteGrid fresh(8, 8);
    for (const auto& item : {floor, wall, chair}) fresh.add(item);
    CHECK(grid.items().size() == 3 && grid.itemsOf(RouteItemKind::Object, 7).empty());
    CHECK(grid.itemsOf(RouteItemKind::Wall, 7).size() == 1);
    CHECK(grid.cells().size() == fresh.cells().size() && grid.cells().size() < cellsBefore);
    CHECK(routeLeaves(grid) == routeLeaves(fresh));
    const int leaf = grid.leafAt(1.5f, 5.5f);
    CHECK(leaf >= 0 && grid.passage(grid.cells()[static_cast<std::size_t>(leaf)]).walkable());

    // Removing what isn't there changes nothing.
    const std::uint32_t nobody[] = {5};
    grid.remove(RouteItemKind::Object, nobody);
    CHECK(routeLeaves(grid) == routeLeaves(fresh));
}

// A point gets a joint when it ends a wall, or when its walls leave a gap wider than 1.05 pi between
// neighbours in angle order. Straight runs and T-junctions get none, bunched walls and corners do.
void wallJointsFollowTheAngleGaps() {
    using namespace ts2::sim;
    const auto noFences = [](std::uint32_t) { return false; };
    // Walls from the point (4, 4) to each end, all in one graph.
    auto joints = [&](const std::vector<std::pair<int, int>>& ends) {
        ts2::wallgraph::WallGraph g;
        g.levels = 1;
        g.points = {{0, 4, 4, 0}};
        std::vector<ts2::walllayer::Entry> styles;
        for (const auto& [x, y] : ends) {
            const auto id = static_cast<std::int32_t>(g.points.size());
            g.points.push_back({id, static_cast<float>(x), static_cast<float>(y), 0});
            g.walls.push_back({id, 0, 0, id, 0});
            styles.push_back({static_cast<std::uint32_t>(id), 1, 0, 0});
        }
        const auto items = wallRouteItems(g, styles, 0, noFences, 8, 8);
        return std::ranges::count_if(items, [](const RouteItem& i) {
            return i.kind == RouteItemKind::WallJoint && i.rect.x0 == 4 - 0.3f && i.rect.y0 == 4 - 0.3f;
        });
    };
    CHECK(joints({{6, 4}}) == 1);                  // a wall end
    CHECK(joints({{6, 4}, {3, 4}}) == 0);          // straight on, of different lengths
    CHECK(joints({{6, 4}, {4, 6}}) == 1);          // a corner
    CHECK(joints({{6, 6}, {3, 3}}) == 0);          // a straight diagonal run
    CHECK(joints({{6, 4}, {3, 4}, {4, 6}}) == 0);  // a T-junction
    CHECK(joints({{6, 4}, {6, 6}, {4, 6}}) == 1);  // bunched within a quarter turn
    CHECK(joints({{6, 4}, {6, 6}, {4, 6}, {2, 4}}) == 0);  // a half turn apart at most
    // A wall of no length sorts as a half turn and is no gap from its neighbours: here it closes the
    // corner's wide side.
    CHECK(joints({{6, 4}, {4, 6}}) == 1);
    CHECK(joints({{4, 4}, {6, 4}, {4, 6}}) == 0);
}

// A diagonal wall routes as 16 squares of 1/16 tile per tile it crosses, corner to corner, each with a
// copy grown 0.12499 on every side. Sims walk around its ends and never through it.
void diagonalWallsBlockRouting() {
    using namespace ts2::sim;
    auto graph = [](float ax, float ay, float bx, float by) {
        ts2::wallgraph::WallGraph g;
        g.levels = 1;
        g.points = {{0, ax, ay, 0}, {1, bx, by, 0}};
        g.walls = {{7, 0, 0, 1, 0}};
        return g;
    };
    const std::vector<ts2::walllayer::Entry> style{{7, 1, 0, 0}};
    const auto noFences = [](std::uint32_t) { return false; };

    const auto rising = wallRouteItems(graph(1, 1, 3, 3), style, 0, noFences, 8, 8);
    CHECK(rising.size() == 2 * 16 * 2 + 2);  // two tiles of squares and padding, a joint at each end
    CHECK(rising[0].rect == (RouteRect{1, 1, 1.0625f, 1.0625f}) && rising[0].type == 15 && rising[0].owner == 7);
    CHECK(rising[1].rect == (RouteRect{1 - 0.12499f, 1 - 0.12499f, 1.0625f + 0.12499f, 1.0625f + 0.12499f}) && rising[1].type == 14);
    CHECK(rising[62].rect == (RouteRect{2.9375f, 2.9375f, 3, 3}));
    // Graph (1, 4)-(3, 2) is route (4, 1)-(2, 3): it falls as route x grows.
    const auto falling = wallRouteItems(graph(1, 4, 3, 2), style, 0, noFences, 8, 8);
    CHECK(falling[0].rect == (RouteRect{2, 2.9375f, 2.0625f, 3}) && falling[30].rect == (RouteRect{2.9375f, 2, 3, 2.0625f}));
    CHECK(falling[32].rect == (RouteRect{3, 1.9375f, 3.0625f, 2}));
    CHECK(wallRouteItems(graph(1, 1, 3, 2), style, 0, noFences, 8, 8).size() == 2);  // not a diagonal: only its joints
    // A broken file's diagonals add squares only on the lot's tiles, one piece per tile and direction.
    const auto cores = [](const std::vector<RouteItem>& items) {
        return std::ranges::count_if(items, [](const RouteItem& i) { return i.type == 15 && i.rect.x1 - i.rect.x0 == 0.0625f; });
    };
    auto twice = graph(1, 1, 3, 3);
    twice.walls.push_back({8, 0, 0, 1, 0});
    const std::vector<ts2::walllayer::Entry> styles{{7, 1, 0, 0}, {8, 1, 0, 0}};
    CHECK(cores(wallRouteItems(twice, styles, 0, noFences, 8, 8)) == 2 * 16);
    CHECK(cores(wallRouteItems(graph(1, 1, 10, 10), style, 0, noFences, 8, 8)) == 7 * 16);

    auto plan = [&](const ts2::wallgraph::WallGraph& g) {
        RouteGrid grid(8, 8);
        grid.add({{0, 0, 8, 8}, 1, 0, RouteItemKind::Floor, true, 0});
        for (const auto& item : wallRouteItems(g, style, 0, noFences, 8, 8)) grid.add(item);
        const RouteLinks links = RouteLinks::build(grid);
        RouteRandom jitter(1), heuristic(2);
        const RouteStart start[] = {{4.5f, 2.5f}};
        const RouteGoal across[] = {{2.5f, 4.5f, 1}};
        return planRoute(grid, links, start, across, 2.5f, 4.5f, {}, jitter, heuristic);
    };
    const auto around = plan(graph(1, 1, 6, 6));
    CHECK(around.has_value());
    if (around) {
        bool aroundAnEnd = false;
        for (const auto& p : around->waypoints) aroundAnEnd |= std::min(p.x, p.y) < 1 || std::max(p.x, p.y) > 6;
        CHECK(aroundAnEnd);
    }
    CHECK(!plan(graph(0, 0, 8, 8)).has_value());  // corner to corner across the lot, no way through
}

// A stage's outline (the lot's stage wall graph) blocks as walls, with joints at its corners, as the
// game's route grid has it. The room walls along the stage's edges have no covering and route only
// because a stage wall lies on them. An edge with a real wall is routed once. A Sim can't walk onto
// a stage with no way up.
void stageOutlineBlocksRouting() {
    using namespace ts2::sim;
    const auto noFences = [](std::uint32_t) { return false; };
    // A 2 x 2 stage from (2, 2) to (4, 4), one wall per tile edge.
    auto outline = [](std::int32_t firstId) {
        ts2::wallgraph::WallGraph g;
        g.levels = 1;
        const std::pair<int, int> ring[] = {{2, 2}, {3, 2}, {4, 2}, {4, 3}, {4, 4}, {3, 4}, {2, 4}, {2, 3}};
        for (std::int32_t i = 0; i < 8; ++i) {
            g.points.push_back({i, static_cast<float>(ring[i].first), static_cast<float>(ring[i].second), 0});
        }
        for (std::int32_t i = 0; i < 8; ++i) {
            g.walls.push_back({firstId + i, i, 0, (i + 1) % 8, 0});
        }
        return g;
    };
    const auto stages = outline(100);
    auto rooms = outline(1);
    // A room wall away from the stage with no covering only divides rooms.
    rooms.points.push_back({8, 6, 6, 0});
    rooms.points.push_back({9, 7, 6, 0});
    rooms.walls.push_back({9, 8, 0, 9, 0});
    const std::vector<ts2::walllayer::Entry> styles{{1, 1, 0, 0}};  // a real wall on the stage edge (2, 2)-(3, 2)
    auto count = [](const std::vector<RouteItem>& items, RouteItemKind kind, int type) {
        return std::ranges::count_if(items, [&](const RouteItem& i) { return i.kind == kind && i.type == type; });
    };

    const auto items = wallRouteItems(rooms, styles, 0, noFences, 8, 8, &stages);
    CHECK(count(items, RouteItemKind::Wall, 15) == 8 && count(items, RouteItemKind::Wall, 14) == 8);
    CHECK(count(items, RouteItemKind::WallJoint, 0) == 4);
    CHECK(std::ranges::count_if(items, [](const RouteItem& i) { return i.rect.x0 >= 5; }) == 0);
    // Route x is graph y: the graph edge (2, 3)-(2, 4) runs along route y = 2.
    CHECK(std::ranges::count_if(items, [](const RouteItem& i) {
              return i.type == 15 && i.rect == RouteRect{3, 2 - 0.075f, 4, 2 + 0.075f};
          }) == 1);
    // The stage wall list alone gives the same walls, and without it only the real wall routes.
    const auto stageOnly = wallRouteItems(ts2::wallgraph::WallGraph{}, {}, 0, noFences, 8, 8, &stages);
    CHECK(count(stageOnly, RouteItemKind::Wall, 15) == 8 && count(stageOnly, RouteItemKind::WallJoint, 0) == 4);
    CHECK(count(wallRouteItems(rooms, styles, 0, noFences, 8, 8), RouteItemKind::Wall, 15) == 1);
    // A broken file's stage point that is not a number makes no wall on either side of it.
    auto broken = stages;
    broken.points[1].x = std::numeric_limits<float>::quiet_NaN();
    CHECK(count(wallRouteItems(ts2::wallgraph::WallGraph{}, {}, 0, noFences, 8, 8, &broken), RouteItemKind::Wall, 15) == 6);

    RouteGrid grid(8, 8);
    grid.add({{0, 0, 8, 8}, 1, 0, RouteItemKind::Floor, true, 0});
    for (const auto& item : items) grid.add(item);
    const RouteLinks links = RouteLinks::build(grid);
    RouteRandom jitter(1), heuristic(2);
    const RouteStart start[] = {{1, 3}};
    const RouteGoal onStage[] = {{3, 3, 1}};
    CHECK(!planRoute(grid, links, start, onStage, 3, 3, {}, jitter, heuristic).has_value());
    const RouteGoal pastIt[] = {{5.5f, 3, 1}};
    const auto around = planRoute(grid, links, start, pastIt, 5.5f, 3, {}, jitter, heuristic);
    CHECK(around.has_value());
    if (around) {
        bool crosses = false;
        for (const auto& p : around->waypoints) crosses |= p.x > 1.8f && p.x < 4.2f && p.y > 1.8f && p.y < 4.2f;
        CHECK(!crosses);
    }
}

// The path search links leaves that share an edge (both ways), walks around a wall to the goal, and
// takes the best-scoring goal it can reach over a nearer one.
void routeSearchWalksAroundAWall() {
    using namespace ts2::sim;
    RouteGrid grid(8, 8);
    grid.add({{0, 0, 8, 8}, 1, 0, RouteItemKind::Floor, true, 0});
    grid.add({{3.925f, 0, 4.075f, 6}, kBlockedCost, 15, RouteItemKind::Wall, false, 7});
    const RouteLinks links = RouteLinks::build(grid);
    bool linksOk = true;
    for (std::size_t a = 0; a < links.of.size(); ++a) {
        for (const int b : links.of[a]) {
            const auto& other = links.of[static_cast<std::size_t>(b)];
            const RouteRect ra = grid.cells()[a].rect(), rb = grid.cells()[static_cast<std::size_t>(b)].rect();
            const bool sideBySide = (ra.x1 == rb.x0 || rb.x1 == ra.x0) && std::max(ra.y0, rb.y0) < std::min(ra.y1, rb.y1);
            const bool aboveBelow = (ra.y1 == rb.y0 || rb.y1 == ra.y0) && std::max(ra.x0, rb.x0) < std::min(ra.x1, rb.x1);
            linksOk &= std::find(other.begin(), other.end(), static_cast<int>(a)) != other.end() && (sideBySide || aboveBelow);
        }
    }
    CHECK(linksOk);

    RouteRandom jitter(1), heuristic(2);
    const RouteStart start[] = {{2, 2}};
    const RouteGoal across[] = {{6, 2, 1}};
    const auto plan = planRoute(grid, links, start, across, 6, 2, {}, jitter, heuristic);
    CHECK(plan && plan->goal == 0 && plan->waypoints.size() >= 3);
    if (plan) {
        const auto& w = plan->waypoints;
        CHECK(w.front().kind == WaypointKind::Start && w.front().x == 2 && w.front().y == 2);
        CHECK(w.back().kind == WaypointKind::Goal && w.back().x == 6 && w.back().y == 2);
        bool aroundTheEnd = false, onFloor = true;
        for (const auto& p : w) {
            aroundTheEnd |= p.y > 6;
            const int leaf = grid.leafAt(p.x, p.y);
            onFloor &= leaf >= 0 && grid.passage(grid.cells()[static_cast<std::size_t>(leaf)]).walkable();
        }
        // Shortening carries the costs on without adding a moved stretch up again, so the total may
        // fall a little below the walked length (about 9).
        CHECK(aroundTheEnd && onFloor && w.back().cost > 7);
    }

    const RouteGoal two[] = {{1, 1, 0}, {6, 2, 5}};
    const auto best = planRoute(grid, links, start, two, 3.5f, 1.5f, {}, jitter, heuristic);
    CHECK(best && best->goal == 1);
}

// A Sim standing inside an obstacle walks out of it. A goal off the floor, a start off the grid, a
// non-finite point and too many goals give no path.
void routeSearchEscapesAndRefuses() {
    using namespace ts2::sim;
    RouteGrid grid(8, 8);
    grid.add({{0, 0, 4, 8}, 1, 0, RouteItemKind::Floor, true, 0});
    grid.add({{1.01f, 5.01f, 1.99f, 5.99f}, kBlockedCost, 11, RouteItemKind::Object, false, 3});
    grid.add({{0.885f, 4.885f, 2.115f, 6.115f}, kBlockedCost, 10, RouteItemKind::Object, false, 3});
    const RouteLinks links = RouteLinks::build(grid);
    RouteRandom jitter(3), heuristic(4);
    const RouteStart inside[] = {{1.5f, 5.5f}};
    const RouteGoal open[] = {{3, 1, 1}};
    CHECK(planRoute(grid, links, inside, open, 3, 1, {}, jitter, heuristic).has_value());

    const RouteStart start[] = {{1, 1}};
    const RouteGoal offFloor[] = {{6, 2, 1}};
    CHECK(!planRoute(grid, links, start, offFloor, 6, 2, {}, jitter, heuristic));
    const RouteStart offGrid[] = {{-3, 1}};
    CHECK(!planRoute(grid, links, offGrid, open, 3, 1, {}, jitter, heuristic));
    const RouteStart nan[] = {{std::numeric_limits<float>::quiet_NaN(), 1}};
    CHECK(!planRoute(grid, links, nan, open, 3, 1, {}, jitter, heuristic));
    CHECK(!planRoute(grid, links, start, open, std::numeric_limits<float>::infinity(), 1, {}, jitter, heuristic));
    const std::vector<RouteGoal> many(kMaxRouteGoals + 1, RouteGoal{3, 1, 1});
    CHECK(!planRoute(grid, links, start, many, 3, 1, {}, jitter, heuristic));
}

void routeSearchLeavesACrowdedSeat() {
    using namespace ts2::sim;
    RouteGrid grid(8, 8);
    grid.add({{0, 0, 8, 8}, 1, 0, RouteItemKind::Floor, true, 0});
    const auto block = [&](float x, float y, int type, std::uint32_t owner) {
        grid.add({{x + 0.01f, y + 0.01f, x + 0.99f, y + 0.99f}, kBlockedCost, type, RouteItemKind::Object, false, owner});
        grid.add({{x - 0.125f, y - 0.125f, x + 1.125f, y + 1.125f}, kBlockedCost, type - 1, RouteItemKind::Object, false, owner});
    };
    block(4, 4, 11, 1);
    block(4, 3, 9, 2);
    const auto links = RouteLinks::build(grid);
    const RouteStart seat[] = {{4.5f, 4.5f}};
    const RouteGoal goals[] = {{1.5f, 1.5f}};
    RouteRandom jitter(1), heuristic(2);
    CHECK(planRoute(grid, links, seat, goals, 1.5f, 1.5f, {}, jitter, heuristic).has_value());
}

// A ghost passes through walls, or through objects, as its person data 0x44 lets it. No one walks
// where there is no floor.
void routeSearchLetsGhostsThrough() {
    using namespace ts2::sim;
    const auto room = [](RouteItemKind kind, int type) {
        RouteGrid grid(8, 8);
        grid.add({{0, 0, 8, 8}, 1, 0, RouteItemKind::Floor, true, 0});
        grid.add({{3.9f, 0, 4.1f, 8}, kBlockedCost, type, kind, false, 5});
        return grid;
    };
    const auto reaches = [](const RouteGrid& grid, const RoutePassing& passing) {
        const RouteLinks links = RouteLinks::build(grid);
        RouteRandom jitter(1), heuristic(2);
        const RouteStart start[] = {{2, 2}};
        const RouteGoal goal[] = {{6, 2, 1}};
        return planRoute(grid, links, start, goal, 6, 2, {}, jitter, heuristic, {}, passing).has_value();
    };
    RoutePassing objects, walls, low;
    objects.objects = true;
    walls.walls = true;
    low.lowObjects = true;
    const RouteGrid wall = room(RouteItemKind::Wall, 15), fence = room(RouteItemKind::Wall, 13), table = room(RouteItemKind::Object, 11),
                    lowOne = room(RouteItemKind::Object, 9), eaves = room(RouteItemKind::LowRoof, 7);
    CHECK(!reaches(wall, {}) && !reaches(wall, objects) && !reaches(wall, low) && reaches(wall, walls));
    CHECK(!reaches(fence, {}) && !reaches(fence, objects) && reaches(fence, low) && reaches(fence, walls));
    CHECK(!reaches(table, {}) && !reaches(table, walls) && !reaches(table, low) && reaches(table, objects));
    CHECK(!reaches(lowOne, {}) && reaches(lowOne, low) && reaches(lowOne, objects));
    RoutePassing all = objects;
    all.walls = all.lowObjects = true;
    CHECK(!reaches(eaves, all));
}

// When no path is found, a second search names the first object on the way, or the door that refuses
// the Sim, by its end. Walls are never named.
void routeSearchFindsWhatIsInTheWay() {
    using namespace ts2::sim;
    const auto find = [](const RouteGrid& grid, std::span<const RouteDoorState> doors, const RouteIntersects& intersects = {}) {
        const RouteLinks links = RouteLinks::build(grid);
        RouteRandom jitter(1), heuristic(2);
        const RouteStart start[] = {{2, 2}};
        const RouteGoal goal[] = {{7, 2, 1}};
        RoutePassing finding;
        finding.findBlocker = true;
        const auto plan = planRoute(grid, links, start, goal, 7, 2, doors, jitter, heuristic, intersects, finding);
        return plan ? plan->blocker : std::nullopt;
    };
    const auto floor = [] {
        RouteGrid grid(8, 8);
        grid.add({{0, 0, 8, 8}, 1, 0, RouteItemKind::Floor, true, 0});
        return grid;
    };
    RouteGrid objects = floor();
    objects.add({{3, 0, 4, 8}, kBlockedCost, 11, RouteItemKind::Object, false, 21});
    objects.add({{5, 0, 6, 8}, kBlockedCost, 11, RouteItemKind::Object, false, 22});
    const auto first = find(objects, {});
    CHECK(first && first->owner == 21 && !first->door && first->portal < 0);

    RouteGrid wall = floor();
    wall.add({{3.9f, 0, 4.1f, 8}, kBlockedCost, 15, RouteItemKind::Wall, false, 5});
    CHECK(!find(wall, {}));

    // A wall of two halves with a doorway between them.
    const RouteDoor way{3.5f, 2, 4.5f, 2};
    RouteGrid door = floor();
    door.add({{3.9f, 0, 4.1f, 1.5f}, kBlockedCost, 15, RouteItemKind::Wall, false, 5});
    door.add({{3.9f, 2.5f, 4.1f, 8}, kBlockedCost, 15, RouteItemKind::Wall, false, 6});
    door.add({{3.75f, 1.5f, 4.25f, 2.5f}, 1, 0, RouteItemKind::Solid, false, 30, way});
    RouteDoorState refusing;
    refusing.owner = 30;
    refusing.refused[0] = refusing.refused[1] = true;
    const RouteDoorState doors[] = {refusing};
    const auto shut = find(door, doors);
    CHECK(shut && shut->owner == 30 && shut->door == way);
}

// Four tiles alike are searched as one cell. A different cost, a doorway's square or a footprint that
// can change keeps them apart.
void routeLinksJoinAlikeTiles() {
    using namespace ts2::sim;
    RouteGrid grid(4, 4);
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 4; ++x) {
            const float fx = static_cast<float>(x), fy = static_cast<float>(y);
            const float cost = x == 2 && y == 0 ? 1.3f : x == 3 && y == 3 ? 1.005f : 1.0f;
            grid.add({{fx, fy, fx + 1, fy + 1}, cost, 0, RouteItemKind::Floor, true, 0});
        }
    }
    RouteItem changing{{0, 2, 1, 3}, 1, 0, RouteItemKind::Object, false, 7};
    changing.dynamic = true;
    grid.add(changing);
    const RouteLinks links = RouteLinks::build(grid);
    const auto sizeAt = [&](float x, float y) {
        const int cell = links.cellAt(grid, x, y);
        return cell < 0 ? 0.0f : grid.cells()[static_cast<std::size_t>(cell)].size;
    };
    CHECK(sizeAt(0.5f, 0.5f) == 2 && sizeAt(1.5f, 1.5f) == 2);
    CHECK(sizeAt(2.5f, 0.5f) == 1 && sizeAt(3.5f, 1.5f) == 1);
    CHECK(sizeAt(0.5f, 2.5f) == 1 && sizeAt(1.5f, 3.5f) == 1);
    CHECK(sizeAt(2.5f, 2.5f) == 2);
    // The joined cell links with both tiles beside it, and a tile inside it has no links of its own.
    const int joined = links.cellAt(grid, 0.5f, 0.5f);
    CHECK(joined >= 0 && links.of[static_cast<std::size_t>(joined)].size() == 4);
    CHECK(links.of[static_cast<std::size_t>(grid.leafAt(0.5f, 0.5f))].empty());
    CHECK(links.cellAt(grid, -1, 0) == -1 && links.cellAt(grid, std::nanf(""), 0) == -1);
    CHECK(RouteLinks{}.cellAt(grid, 1, 1) == -1);
}

// Shortening keeps a path valid and no longer than its stretches need: across open floor split into
// small cells by things off to the side, the walk is nearly a straight line.
void routeSearchShortensPaths() {
    using namespace ts2::sim;
    RouteGrid grid(8, 8);
    grid.add({{0, 0, 8, 8}, 1, 0, RouteItemKind::Floor, true, 0});
    for (int i = 0; i < 5; ++i) {
        const float at = 1.3f + 1.2f * static_cast<float>(i);
        grid.add({{at, at + 1.1f, at + 0.2f, at + 1.3f}, kBlockedCost, 11, RouteItemKind::Object, false, static_cast<std::uint32_t>(i + 1)});
    }
    const RouteLinks links = RouteLinks::build(grid);
    const RouteStart start[] = {{0.6f, 0.4f}};
    const RouteGoal goal[] = {{7.4f, 7.2f, 1}};
    const float straight = std::hypot(6.8f, 6.8f);
    for (std::uint32_t seed = 1; seed <= 10; ++seed) {
        RouteRandom jitter(seed), heuristic(seed + 100);
        const auto plan = planRoute(grid, links, start, goal, 7.4f, 7.2f, {}, jitter, heuristic);
        CHECK(plan.has_value());
        if (!plan) {
            continue;
        }
        float length = 0;
        bool onFloor = true;
        for (std::size_t i = 0; i < plan->waypoints.size(); ++i) {
            const auto& w = plan->waypoints[i];
            const int leaf = grid.leafAt(w.x, w.y);
            onFloor &= leaf >= 0 && grid.passage(grid.cells()[static_cast<std::size_t>(leaf)]).walkable();
            length += i > 0 ? std::hypot(w.x - plan->waypoints[i - 1].x, w.y - plan->waypoints[i - 1].y) : 0.0f;
        }
        CHECK(onFloor && length < straight * 1.1f);
    }
}

// A door's check may change what the door costs: the cost is read again once the way was asked about.
void doorCostIsReadAfterItsCheck() {
    using namespace ts2::sim;
    const RouteDoor way{3.5f, 2, 4.5f, 2};
    RouteGrid grid(8, 8);
    grid.add({{0, 0, 8, 8}, 1, 0, RouteItemKind::Floor, true, 0});
    grid.add({{3.9f, 0, 4.1f, 1.5f}, kBlockedCost, 15, RouteItemKind::Wall, false, 5});
    grid.add({{3.9f, 2.5f, 4.1f, 8}, kBlockedCost, 15, RouteItemKind::Wall, false, 6});
    grid.add({{3.75f, 1.5f, 4.25f, 2.5f}, 1, 0, RouteItemKind::Solid, false, 30, way});
    const RouteLinks links = RouteLinks::build(grid);
    const auto costWith = [&](float after) {
        RouteDoorState door;
        door.owner = 30;
        door.extra = 2;
        RouteDoorState::Way w{way};
        w.ask = [](int) { return false; };
        w.costAfterAsk = [after](int) { return after; };
        door.ways.push_back(w);
        const RouteDoorState doors[] = {door};
        RouteRandom jitter(1), heuristic(2);
        const RouteStart start[] = {{2, 2}};
        const RouteGoal goal[] = {{6, 2, 1}};
        const auto plan = planRoute(grid, links, start, goal, 6, 2, doors, jitter, heuristic);
        return plan ? plan->waypoints.back().cost : -1.0f;
    };
    const float cheap = costWith(1), dear = costWith(11);
    CHECK(cheap > 4 && std::fabs(dear - cheap - 10) < 0.2f);
    CHECK(costWith(std::numeric_limits<float>::quiet_NaN()) < 0);
}

// The goals within 1 of the best are tried first, then those within 1 of the best left, then the rest.
void goalsAreTriedInBands() {
    using namespace ts2::sim;
    const RouteGoal goals[] = {{0, 0, 120}, {0, 0, 119.5f}, {0, 0, 110}, {0, 0, 80}};
    std::vector<bool> tried(4);
    CHECK(nextGoalBand(goals, tried, 0) == (std::vector<int>{0, 1}));
    tried[0] = tried[1] = true;
    CHECK(nextGoalBand(goals, tried, 1).empty());  // the first goal's score still counts
    CHECK(nextGoalBand(goals, tried, 2) == (std::vector<int>{2, 3}));
    const RouteGoal later[] = {{0, 0, 90}, {0, 0, 120}, {0, 0, 110}};
    CHECK(nextGoalBand(later, {false, true, false}, 1) == (std::vector<int>{2}));
    CHECK(nextGoalBand({}, {}, 0).empty());
}

// One search runs over every level: a stair (a portal) takes the path from one level's grid to the
// other's, marked by the stair's entry (LevelEnd) and exit (LevelStart). A one-way stair can't be
// gone back up, a refused one not at all, a two-way one both ways.
void routeSearchCrossesLevelsOverStairs() {
    using namespace ts2::sim;
    RouteGrid ground(8, 8), upstairs(8, 8);
    ground.add({{0, 0, 8, 8}, 1, 0, RouteItemKind::Floor, true, 0});
    upstairs.add({{0, 0, 8, 8}, 1, 0, RouteItemKind::Floor, true, 0});
    const RouteLinks groundLinks = RouteLinks::build(ground), upLinks = RouteLinks::build(upstairs);
    const RouteLevel levels[] = {{&ground, &groundLinks}, {&upstairs, &upLinks}};
    RoutePortal stair;
    stair.x[0] = 2.5f;
    stair.y[0] = 4.5f;
    stair.level[0] = 0;
    stair.x[1] = 5.5f;
    stair.y[1] = 4.5f;
    stair.level[1] = 1;
    stair.cost = 1.5f;
    RouteRandom jitter(3), heuristic(4);
    const RouteStart below[] = {{1.5f, 1.5f, 0}};
    RouteGoal up{6.5f, 6.5f, 1};
    up.level = 1;
    const RouteGoal above[] = {up};
    const RoutePortal one[] = {stair};
    const auto plan = planRoute(levels, one, below, above, 6.5f, 6.5f, {}, jitter, heuristic);
    CHECK(plan.has_value());
    if (plan) {
        const auto entry = std::find_if(plan->walk.begin(), plan->walk.end(), [](const RouteWaypoint& w) { return w.kind == WaypointKind::LevelEnd; });
        CHECK(entry != plan->walk.end() && entry + 1 != plan->walk.end());
        if (entry != plan->walk.end() && entry + 1 != plan->walk.end()) {
            CHECK(entry->x == 2.5f && entry->y == 4.5f && entry->level == 0 && entry->portal == 0);
            const RouteWaypoint& exit = *(entry + 1);
            CHECK(exit.kind == WaypointKind::LevelStart && exit.x == 5.5f && exit.y == 4.5f && exit.level == 1 && exit.portal == 0);
        }
        CHECK(plan->walk.back().kind == WaypointKind::Goal && plan->walk.back().level == 1);
    }
    // Back down a one-way stair: no way.
    const RouteStart aboveStart[] = {{6.5f, 6.5f, 1}};
    RouteGoal down{1.5f, 1.5f, 1};
    down.level = 0;
    const RouteGoal belowGoal[] = {down};
    CHECK(!planRoute(levels, one, aboveStart, belowGoal, 1.5f, 1.5f, {}, jitter, heuristic));
    RoutePortal both = stair;
    both.twoWay = true;
    const RoutePortal twoWay[] = {both};
    CHECK(planRoute(levels, twoWay, aboveStart, belowGoal, 1.5f, 1.5f, {}, jitter, heuristic).has_value());
    RoutePortal refused = stair;
    refused.refused = true;
    const RoutePortal closed[] = {refused};
    CHECK(!planRoute(levels, closed, below, above, 6.5f, 6.5f, {}, jitter, heuristic));
    // A portal end on a level without a grid can't be used.
    RoutePortal nowhere = stair;
    nowhere.level[1] = 5;
    const RoutePortal off[] = {nowhere};
    CHECK(!planRoute(levels, off, below, above, 6.5f, 6.5f, {}, jitter, heuristic));
}

// A stair slot pairs with the slot whose name has the opposite last suffix.
// A lot with a level below the ground routes it too: a pool's tiles are floor there, as the game's
// grid for that level holds them.
void poolLevelsAreRouted() {
    using namespace ts2::sim;
    ts2::content::Lot lot;
    lot.roomGraph.emplace();
    lot.roomGraph->firstLevel = -1;
    lot.roomGraph->levels = 2;
    ts2::array3d::Array3D floors;
    floors.width = floors.height = 1;
    floors.levels = 2;
    floors.elementSize = 8;
    floors.elements = {1, 0, 1, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0};  // a pool floor below, open ground above
    lot.grids.emplace(ts2::content::kFloorGridInstance, floors);
    lot.floorPatterns[1] = {"pool", 1};
    const RouteWorld world(lot, [](std::uint32_t) { return false; }, [](std::uint32_t) { return std::nullopt; }, {});
    CHECK(world.lowest() == -1 && world.levels() == 2);
    const RouteGrid* pool = world.level(-1);
    const RouteGrid* ground = world.level(0);
    CHECK(pool != nullptr && ground != nullptr && world.level(1) == nullptr && world.level(-2) == nullptr);
    const auto floorTile = [](const RouteGrid* g, float cost) {
        return g != nullptr && std::any_of(g->items().begin(), g->items().end(), [&](const RouteItem& i) {
            return i.kind == RouteItemKind::Floor && i.type == 0 && i.cost == cost && i.rect.x0 == 0 && i.rect.y0 == 0 && i.rect.x1 == 1 &&
                   i.rect.y1 == 1;
        });
    };
    CHECK(floorTile(pool, 1));
    CHECK(floorTile(ground, 1.3f));
    lot.floorPatterns.clear();
    const RouteWorld unnamed(lot, [](std::uint32_t) { return false; }, [](std::uint32_t) { return std::nullopt; }, {});
    CHECK(floorTile(unnamed.level(-1), kGroundCost));

    // Without a level below, routing starts at the ground.
    lot.roomGraph->firstLevel = 0;
    lot.roomGraph->levels = 1;
    lot.grids.at(ts2::content::kFloorGridInstance).levels = 1;
    lot.grids.at(ts2::content::kFloorGridInstance).elements.resize(8);
    const RouteWorld flat(lot, [](std::uint32_t) { return false; }, [](std::uint32_t) { return std::nullopt; }, {});
    CHECK(flat.lowest() == 0 && flat.levels() == 1 && flat.level(-1) == nullptr && flat.level(0) != nullptr);
}

void stairSlotsPairByName() {
    using ts2::sim::partnerSlotName;
    CHECK(partnerSlotName("route_modularstair_0_top") == "route_modularstair_0_bottom");
    CHECK(partnerSlotName("route_modularstair_1_bottom") == "route_modularstair_1_top");
    CHECK(partnerSlotName("route_x_nw") == "route_x_se");
    CHECK(partnerSlotName("route_x_sw") == "route_x_ne");
    CHECK(partnerSlotName("route_x_n") == "route_x_s");
    CHECK(partnerSlotName("route_x_e") == "route_x_w");
    CHECK(partnerSlotName("route_x_middle").empty());
    CHECK(partnerSlotName("_top").empty());
}

// A route over a stair is walked a stretch at a time: up to the stair's entry, then from its exit,
// with the facing at the goal kept for the last stretch.
void stairRoutesAreWalkedInStretches() {
    using namespace ts2::sim;
    Walking walk;
    walk.route.points = {{0.0f, 0.0f}, {1.0f, 0.0f}, {2.0f, 0.0f}, {2.0f, 3.0f}, {4.0f, 3.0f}, {5.0f, 3.0f}, {5.0f, 6.0f}, {7.0f, 6.0f}};
    walk.route.facing = static_cast<std::int16_t>(4);
    walk.route.stairs = {StairCrossing{2, 10, 11, 0, 1, 2, 1, static_cast<std::int16_t>(6)}, StairCrossing{5, 20, 21, 0, 1, 1, 2}};
    cutAtStair(walk);
    CHECK(walk.route.points.size() == 3 && walk.route.points.back() == std::make_pair(2.0f, 0.0f));
    CHECK(walk.route.stairs.size() == 1 && walk.route.stairs.front().entryPart == 10 && walk.route.facing == 6);
    CHECK(walk.ahead && walk.ahead->points.front() == std::make_pair(2.0f, 3.0f));
    CHECK(walk.ahead && walk.ahead->stairs.size() == 1 && walk.ahead->stairs.front().at == 2 && walk.ahead->facing == 4);
    walk.route = std::move(*walk.ahead);
    walk.ahead.reset();
    cutAtStair(walk);
    CHECK(walk.route.points.size() == 3 && walk.ahead && walk.ahead->points.size() == 2 && walk.ahead->stairs.empty());
    walk.route = std::move(*walk.ahead);
    cutAtStair(walk);
    CHECK(!walk.ahead && walk.route.facing == 4 && walk.route.points.size() == 2);
}

// A portal's check is asked from the end the search reaches, once, and only for portals it reaches.
void portalsAreAskedWhenReached() {
    using namespace ts2::sim;
    RouteGrid ground(8, 8), upstairs(8, 8);
    ground.add({{0, 0, 8, 8}, 1, 0, RouteItemKind::Floor, true, 0});
    upstairs.add({{0, 0, 8, 8}, 1, 0, RouteItemKind::Floor, true, 0});
    const RouteLinks groundLinks = RouteLinks::build(ground), upLinks = RouteLinks::build(upstairs);
    const RouteLevel levels[] = {{&ground, &groundLinks}, {&upstairs, &upLinks}};
    std::vector<int> asked;
    bool refuse = false;
    RoutePortal stair;
    stair.x[0] = 2.5f;
    stair.y[0] = 4.5f;
    stair.x[1] = 5.5f;
    stair.y[1] = 4.5f;
    stair.level[1] = 1;
    stair.twoWay = true;
    stair.ask = [&](int from) {
        asked.push_back(from);
        return refuse;
    };
    const RoutePortal portals[] = {stair};
    RouteRandom jitter(3), heuristic(4);
    const RouteStart below[] = {{1.5f, 1.5f, 0}};
    RouteGoal up{6.5f, 6.5f, 1};
    up.level = 1;
    const RouteGoal above[] = {up};
    CHECK(planRoute(levels, portals, below, above, 6.5f, 6.5f, {}, jitter, heuristic).has_value());
    CHECK(!asked.empty() && asked.front() == 0 && std::count(asked.begin(), asked.end(), 0) == 1);
    asked.clear();
    refuse = true;
    CHECK(!planRoute(levels, portals, below, above, 6.5f, 6.5f, {}, jitter, heuristic));
    CHECK((asked == std::vector<int>{0}));
}

// A portal that isn't a stair leads one way for each slot naming its partner, and to another object
// through the link scripts keep in object data 0x58..0x5C or 0x5D..0x61.
void portalsLinkToOtherObjects() {
    using namespace ts2::sim;
    constexpr std::uint32_t kSofaGuid = 0x50FA0001, kSofaGroup = 0x7F000011;
    MemoryCodeSource code;
    const auto slotAt = [](float x) {
        ts2::slot::Entry s;
        s.type = ts2::slot::kRoutingSlot;
        s.x = x;
        return s;
    };
    code.addObjectType(kSofaGroup, typed(kSofaGuid, 4), {slotAt(0), slotAt(1), slotAt(-1)});
    std::vector<ts2::objf::Function> functions(16);
    functions[15] = {0x1002, 0x1001};
    code.addFunctions(kSofaGroup, functions);
    World world;
    const auto place = [&](int x) -> SimObject& {
        SimObject& o = world.create(kSofaGroup, typed(kSofaGuid, 4));
        snapTo(world, o, SnapTarget{x * 65536 + 32768, 5 * 65536 + 32768, 1, std::int16_t{2}});
        return o;
    };
    SimObject& left = place(3);
    SimObject& right = place(4);
    CHECK(stairPortals(world, code).empty());
    const auto link = [&](SimObject& from, std::size_t field, std::int16_t own, std::int16_t other, const SimObject& to) {
        from.data[field] = own;
        from.data[field + 1] = other;
        from.data[field + 2] = to.id;
        from.data[field + 3] = static_cast<std::int16_t>(kSofaGuid & 0xFFFF);
        from.data[field + 4] = static_cast<std::int16_t>(kSofaGuid >> 16);
    };
    link(left, 0x58, 1, 2, right);
    auto portals = stairPortals(world, code);
    CHECK(portals.size() == 1);
    if (portals.size() == 1) {
        const StairPortal& p = portals[0];
        CHECK(p.from.part == left.id && p.from.slot == 1 && p.to.part == right.id && p.to.slot == 2);
        CHECK(p.forward && !p.backward && !p.twoWay);
    }
    link(right, 0x5D, 0, 0, left);  // the second link, from the first slot
    portals = stairPortals(world, code);
    CHECK(portals.size() == 2 && portals[1].from.part == right.id && portals[1].to.part == left.id && !portals[1].twoWay);
    left.data[0x59] = 3;  // a slot the other object doesn't have
    CHECK(stairPortals(world, code).size() == 1);
    left.data[0x59] = 2;
    left.data[0x5C] = 0;  // the id now belongs to another type
    CHECK(stairPortals(world, code).size() == 1);
    world.remove(left);  // gone, so the right one's link leads nowhere too
    CHECK(stairPortals(world, code).empty());
}

// A seat inside a footprint is reached over the portals into it alone, joins one piece of a sofa to the
// next, and is left the same way.
void seatsAreReachedOverPortals() {
    using namespace ts2::sim;
    RouteGrid room(8, 8);
    room.add({{0, 0, 8, 8}, 1, 0, RouteItemKind::Floor, true, 0});
    room.add({{4, 2, 5, 4}, 1000, 9, RouteItemKind::Object, true, 7});
    const RouteLinks links = RouteLinks::build(room);
    const RouteLevel levels[] = {{&room, &links}};
    const auto way = [](float fromX, float fromY, std::uint32_t fromSeat, float toX, float toY, std::uint32_t toSeat) {
        RoutePortal p;
        p.x[0] = fromX;
        p.y[0] = fromY;
        p.x[1] = toX;
        p.y[1] = toY;
        p.seat[0] = fromSeat;
        p.seat[1] = toSeat;
        return p;
    };
    const std::uint32_t first = seatKey(7, 0), second = seatKey(8, 0);
    const RoutePortal in = way(3.5f, 2.5f, 0, 4.5f, 2.5f, first), out = way(4.5f, 2.5f, first, 3.5f, 2.5f, 0);
    const RoutePortal along = way(4.5f, 2.5f, first, 4.5f, 3.5f, second);
    const auto plan = [&](std::vector<RoutePortal> portals, RouteStart start, float x, float y, std::uint32_t seat) {
        RouteRandom jitter(3), heuristic(4);
        RouteGoal goal{x, y, 100};
        goal.seat = seat;
        return planRoute(levels, portals, {&start, 1}, {&goal, 1}, x, y, {}, jitter, heuristic);
    };
    const RouteStart floor{1.5f, 2.5f};
    RouteStart seated{4.5f, 2.5f};
    seated.seat = first;
    CHECK(!plan({in}, floor, 4.5f, 2.5f, 0));
    CHECK(!plan({}, floor, 4.5f, 2.5f, first));
    CHECK(!plan({out}, floor, 4.5f, 2.5f, first));
    CHECK(!plan({in}, floor, 4.5f, 3.5f, second));
    const auto toSeat = plan({in, out}, floor, 4.5f, 2.5f, first);
    CHECK(toSeat && toSeat->walk.size() >= 3 && toSeat->walk.front().kind == WaypointKind::Start &&
          toSeat->walk[toSeat->walk.size() - 2].kind == WaypointKind::LevelEnd && toSeat->walk.back().kind == WaypointKind::LevelStart);
    const auto toSecond = plan({in, along}, floor, 4.5f, 3.5f, second);
    CHECK(toSecond && std::ranges::count(toSecond->walk, WaypointKind::LevelEnd, &RouteWaypoint::kind) == 2);
    const auto away = plan({in, out}, seated, 1.5f, 6.5f, 0);
    CHECK(away && away->walk.size() >= 3 && away->walk.front().kind == WaypointKind::LevelEnd && away->walk.front().portal == 1 &&
          away->walk.back().kind == WaypointKind::Goal);
    CHECK(!plan({in}, seated, 1.5f, 6.5f, 0));
}

// Slots that name no target pair by suffix on stairs and doors, on nothing else.
void sofaSlotsNameTheirWays() {
    using namespace ts2::sim;
    constexpr std::uint32_t kGuid = 0x50FA0002, kGroup = 0x7F000012, kNamed = 1u << 21, kSeat = 1u << 25;
    MemoryCodeSource code;
    const auto slotAt = [](std::uint32_t flags, std::int32_t bone) {
        ts2::slot::Entry s;
        s.type = ts2::slot::kRoutingSlot;
        s.objectFlags = 0x20000;
        s.routingFlags = flags;
        s.bone = bone;
        return s;
    };
    ts2::slot::Entry seat;
    seat.objectFlags = 0x20000;
    seat.bone = 4;
    code.addObjectType(kGroup, typed(kGuid, 4), {slotAt(0, 0), slotAt(0, 1), slotAt(kNamed | kSeat, 2), slotAt(kNamed, 3)}, {seat});
    code.addStrings(kGroup, 0x90, {"route_n", "route_s", "slot_0,route_n", "route_n,slot_0", "slot_0"});
    std::vector<ts2::objf::Function> functions(16);
    functions[15] = {0x1002, 0x1001};
    code.addFunctions(kGroup, functions);
    World world;
    world.setModelBones([](std::int16_t, const std::string&) { return std::optional(ModelBone{}); });
    SimObject& sofa = world.create(kGroup, typed(kGuid, 4));
    snapTo(world, sofa, SnapTarget{3 * 65536 + 32768, 5 * 65536 + 32768, 1, std::int16_t{2}});
    const auto portals = stairPortals(world, code);
    CHECK(portals.size() == 2);
    if (portals.size() == 2) {
        CHECK(portals[0].from.slot == 2 && portals[0].to.slot == 3 && portals[0].from.seat == seatKey(sofa.id, 0) && portals[0].to.seat == 0);
        CHECK(portals[1].from.slot == 3 && portals[1].to.slot == 2 && portals[1].to.seat == seatKey(sofa.id, 0));
    }
}

void doorEndsBelongToTheNearerPart() {
    using namespace ts2::sim;
    constexpr std::uint32_t kGuid = 0x50FA0003, kGroup = 0x7F000013;
    MemoryCodeSource code;
    std::vector<ts2::slot::Entry> slots(2);
    for (std::int32_t bone = 0; bone < 2; ++bone) {
        slots[static_cast<std::size_t>(bone)].type = ts2::slot::kRoutingSlot;
        slots[static_cast<std::size_t>(bone)].objectFlags = 0x20000;
        slots[static_cast<std::size_t>(bone)].bone = bone;
    }
    code.addObjectType(kGroup, typed(kGuid, 8), slots);
    code.addStrings(kGroup, 0x90, {"route_door_0_n", "route_door_0_s"});
    std::vector<ts2::objf::Function> functions(16);
    functions[15] = {0x1002, 0x1001};
    code.addFunctions(kGroup, functions);
    World world;
    SimObject& lead = world.create(kGroup, typed(kGuid, 8));
    SimObject& across = world.create(kGroup, typed(kGuid, 8));
    lead.data[0x13] = across.data[0x13] = lead.id;
    snapTo(world, lead, SnapTarget{3 * 65536 + 32768, 5 * 65536 + 32768, 1, std::int16_t{2}});
    snapTo(world, across, SnapTarget{3 * 65536 + 32768, 6 * 65536 + 32768, 1, std::int16_t{2}});
    world.setModelBones([](std::int16_t, const std::string& name) {
        ModelBone bone{};
        bone.x = name == "route_door_0_s" ? 1.0f : 0.0f;
        return std::optional(bone);
    });
    const auto ways = doorPortals(world, code, lead);
    CHECK(ways.size() == 1);
    if (ways.size() == 1) {
        CHECK(ways[0].from.part == lead.id && ways[0].from.slot == 0 && ways[0].from.y == 5.5f);
        CHECK(ways[0].to.part == across.id && ways[0].to.slot == 1 && ways[0].to.y == 6.5f);
    }
}

// An apartment door that refuses autonomous interactions lets a neighbor out, but not in, and no one
// else. A lock it checks first still holds.
void apartmentNeighborsGetOutOfADoor() {
    using namespace ts2::sim;
    constexpr std::uint8_t kEquals = 2, kSet = 5, kMyPersonData = 0x12, kStackObjectData = 0x04, kTemp = 8, kLiteral = 7;
    constexpr std::uint16_t kCheck = 0x1001, kLockField = 0x20;
    MemoryCodeSource code;
    code.add(kObjectGroup, kCheck, bhav({
        expr(kStackObjectData, kLockField, kEquals, kLiteral, 0, 1, F),
        expr(kTemp, 0, kSet, kLiteral, 99, 2, E),
        expr(kMyPersonData, 0xA6, kEquals, kLiteral, 0, T, F),
    }, 9));
    World world;
    SimObject& sim = world.create(kSimGroup, typed(0x51515151, kPersonType));
    ts2::objd::ObjectDefinition apartment = typed(kChairGuid, 8);
    apartment.fields[0x4B] = 0xCC;
    SimObject& door = world.create(kObjectGroup, apartment);
    door.data[0x3B] = 0x1A;
    SimObject& plain = world.create(kObjectGroup, typed(kFridgeGuid, 8));
    plain.data[0x3B] = 0x1A;
    CHECK(isApartmentDoor(door) && !isApartmentDoor(plain));
    Vm vm(code, {}, &world);
    const auto passes = [&](const SimObject& part, std::int16_t from, std::int16_t to) {
        const std::int16_t params[] = {3, 7, 2, 2, part.id, part.id, from, to, 0};
        return portalLetsThrough(vm, sim, part, kObjectGroup, kCheck, params);
    };
    sim.personData[0x20] = 8;
    sim.personData[0xA6] = 1;
    sim.thread.temps[0] = 5;
    CHECK(passes(door, 1, 0));
    CHECK(sim.personData[0xA6] == 1 && sim.thread.temps[0] == 5);
    CHECK(!passes(door, 0, 1));
    CHECK(!passes(plain, 1, 0));
    door.data[kLockField] = 1;
    CHECK(!passes(door, 1, 0));
    door.data[kLockField] = 0;
    sim.personData[0x20] = 1;
    CHECK(!passes(door, 1, 0));
    sim.personData[0xA6] = 0;
    CHECK(passes(door, 0, 1));
}

// An object Sims step over gets a portal object where it stands, which follows it and goes with it.
void thingsSteppedOverHaveAPortal() {
    using namespace ts2::sim;
    constexpr std::uint32_t kGnomeGuid = 0x1A3B0001;
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(kGnomeGuid, 4));
    code.addObjectType(kObjectGroup, typed(kStepOverGuid, 4));
    World world;
    Vm vm(code, {}, &world);
    SimObject& lamp = world.create(kObjectGroup, typed(kGnomeGuid, 4));
    const auto spot = [](int x, std::int16_t facing) { return SnapTarget{x * 65536 + 32768, 3 * 65536 + 32768, 1, facing}; };
    snapTo(world, lamp, spot(3, 2));
    updateStepOver(world, code, vm, lamp);
    CHECK(lamp.stepOver == 0);  // without the flag there is none
    lamp.data[8] = 1;
    updateStepOver(world, code, vm, lamp);
    const std::int16_t id = lamp.stepOver;
    SimObject* portal = world.find(id);
    CHECK(id != 0 && portal != nullptr && lamp.data[0x50] == id);
    if (portal == nullptr) {
        return;
    }
    CHECK(portal->data[0x51] == lamp.id && portal->x == lamp.x && portal->y == lamp.y && portal->data[1] == 2);
    snapTo(world, lamp, spot(6, 4));
    updateStepOver(world, code, vm, lamp);
    CHECK(lamp.stepOver == id && portal->x == lamp.x && portal->data[1] == 4);
    snapTo(world, lamp, SnapTarget{kOffLot, kOffLot, 1});
    updateStepOver(world, code, vm, lamp);
    CHECK(lamp.stepOver == id && portal->x == kOffLot);  // off the lot with it
    snapTo(world, lamp, spot(6, 4));
    updateStepOver(world, code, vm, lamp);
    CHECK(portal->x == lamp.x);
    lamp.data[2] = portal->id;  // in a slot
    updateStepOver(world, code, vm, lamp);
    CHECK(lamp.stepOver == 0 && lamp.data[0x50] == 0 && world.find(id) == nullptr);
    lamp.data[2] = 0;
    updateStepOver(world, code, vm, lamp);
    const std::int16_t again = lamp.stepOver;
    CHECK(again != 0 && world.find(again) != nullptr);
    // Another object that got the portal's id is left alone.
    SimObject& other = world.create(kObjectGroup, typed(kGnomeGuid, 4));
    lamp.stepOver = other.id;
    world.removeStepOver(lamp);
    CHECK(!other.removed && lamp.stepOver == 0);
    lamp.stepOver = again;
    world.remove(lamp);
    CHECK(world.find(again) == nullptr);
}

// The path passes' line tests: a line within the tolerance of a blocked cell is blocked, a line's
// cost adds up each cell's cost by the length inside it, and a point beside a blocked cell is pushed
// out through its nearest side.
void pathPassLinesSeeTheGrid() {
    using namespace ts2::sim;
    RouteGrid grid(8, 8);
    grid.add({{0, 0, 8, 8}, 1, 0, RouteItemKind::Floor, true, 0});
    grid.add({{4, 2, 6, 3}, 2, 0, RouteItemKind::Soft, false, 5});
    grid.add({{2, 4, 3, 5}, kBlockedCost, 11, RouteItemKind::Object, false, 3});
    const RouteLines lines(grid, [&](int cell) {
        const auto p = grid.passage(grid.cells()[static_cast<std::size_t>(cell)]);
        return LeafPassage{p.walkable(), p.cost};
    });
    CHECK(!lines.blocked(0.5f, 4.5f, 1.9f, 4.5f, 0.04f));
    CHECK(lines.blocked(0.5f, 4.5f, 1.97f, 4.5f, 0.04f));
    CHECK(std::fabs(lines.cost(3, 2.5f, 7, 2.5f) - 6) < 0.05);
    CHECK(lines.cost(0.5f, 4.5f, 3.5f, 4.5f) == kBlockedCost);
    CHECK(lines.evenCost(0.5f, 1, 3.5f, 1, 0.04f) && !lines.evenCost(3, 2.5f, 7, 2.5f, 0.04f));
    const auto [x, y] = lines.pushClear(1.98f, 4.5f, 0.0625f);
    CHECK(std::fabs(x - 1.9375f) < 1e-4f && y == 4.5f);
    const auto [fx, fy] = lines.pushClear(1, 1, 0.0625f);
    CHECK(fx == 1 && fy == 1);

    // A snapping heading turns a goal's way to the nearest eighth of a turn, and a start's in eighths
    // from the Sim's facing until within 40 degrees.
    constexpr float kDeg = 0.017453292f;
    const RouteHeading off{}, snap{true, true, 0};
    CHECK(off.leaving(1.0f, HeadingEnd::Goal) == 1.0f);
    CHECK(std::fabs(snap.leaving(51.6f * kDeg, HeadingEnd::Goal) - 45 * kDeg) < 1e-5f);
    CHECK(std::fabs(snap.leaving(100 * kDeg, HeadingEnd::Start) - 90 * kDeg) < 1e-5f);
    CHECK(std::fabs(snap.leaving(-30 * kDeg, HeadingEnd::Start)) < 1e-5f);
    CHECK(snap.leaving(std::numeric_limits<float>::infinity(), HeadingEnd::Start) == std::numeric_limits<float>::infinity());
}

// The path passes: long legs are halved down to half a tile, points the straight line doesn't need
// are dropped while a corner round a blocked cell stays, points are laid along a leg that brushes a
// blocked cell and pushed clear of it, and a corner moves toward its neighbours' middle. Starts and
// goals stay put.
void pathPassesSmoothAPath() {
    using namespace ts2::sim;
    RouteGrid grid(8, 8);
    grid.add({{0, 0, 8, 8}, 1, 0, RouteItemKind::Floor, true, 0});
    grid.add({{2, 4, 3, 5}, kBlockedCost, 11, RouteItemKind::Object, false, 3});
    const RouteLines lines(grid, [&](int cell) {
        const auto p = grid.passage(grid.cells()[static_cast<std::size_t>(cell)]);
        return LeafPassage{p.walkable(), p.cost};
    });
    const auto pt = [](float x, float y, float cost, WaypointKind kind = WaypointKind::Plain) { return RouteWaypoint{x, y, cost, kind}; };

    std::vector<RouteWaypoint> legs = {pt(1, 1, 0, WaypointKind::Start), pt(3.2f, 1, 2.2f), pt(3.2f, 3, 4.2f, WaypointKind::Goal)};
    splitLongLegs(legs);
    bool short_ = true;
    for (std::size_t i = 1; i < legs.size(); ++i) short_ &= std::hypot(legs[i].x - legs[i - 1].x, legs[i].y - legs[i - 1].y) <= 0.5f;
    CHECK(legs.size() == 13 && short_ && legs.front().kind == WaypointKind::Start && legs.back().kind == WaypointKind::Goal);

    std::vector<RouteWaypoint> straight = {pt(1, 1, 0, WaypointKind::Start), pt(1.5f, 1, 0.5f), pt(2, 1, 1), pt(3, 1, 2, WaypointKind::Goal)};
    keepTurns(straight, lines);
    CHECK(straight.size() == 2);
    std::vector<RouteWaypoint> around = {pt(1.5f, 3.8f, 0, WaypointKind::Start), pt(3.5f, 3.8f, 2), pt(3.5f, 5.5f, 3.7f, WaypointKind::Goal)};
    keepTurns(around, lines);
    CHECK(around.size() == 3 && around[1].x == 3.5f);

    std::vector<RouteWaypoint> brushing = {pt(1.5f, 3.97f, 0, WaypointKind::Start), pt(3.5f, 3.97f, 2, WaypointKind::Goal)};
    layClearOfObstacles(brushing, lines);
    bool clear = true;
    for (std::size_t i = 1; i + 1 < brushing.size(); ++i) {
        if (brushing[i].x >= 2 && brushing[i].x <= 3) clear &= std::fabs(brushing[i].y - 3.9375f) < 1e-4f;
    }
    CHECK(brushing.size() == 16 && clear && brushing.front().y == 3.97f && brushing.back().y == 3.97f);

    std::vector<RouteWaypoint> corner = {pt(1, 1, 0, WaypointKind::Start), pt(2, 1, 1), pt(2, 2, 2, WaypointKind::Goal)};
    roundCorners(corner, lines, 0.45f, true, false);
    CHECK(std::fabs(corner[1].x - 1.775f) < 1e-4f && std::fabs(corner[1].y - 1.225f) < 1e-4f && corner[0].x == 1 && corner[2].y == 2);

    // A goal facing holds the last points to it, fading 0.35 per tile. With no facings and an inactive
    // heading nothing moves.
    std::vector<RouteWaypoint> line;
    for (int i = 0; i <= 8; ++i) line.push_back(pt(1 + i * 0.25f, 1, i * 0.25f, i == 0 ? WaypointKind::Start : i == 8 ? WaypointKind::Goal : WaypointKind::Plain));
    auto plain = line;
    holdToEnds(plain, lines, {});
    bool still = true;
    for (std::size_t i = 0; i < plain.size(); ++i) still &= plain[i].y == 1 && plain[i].startHold == 0 && plain[i].endHold == 0;
    CHECK(still);
    line.back().facing = 1.5707964f;
    holdToEnds(line, lines, {});
    const float hold = std::pow(0.35f, 0.25f);
    CHECK(std::fabs(line[7].endHold - hold) < 1e-4f && std::fabs(line[7].y - (0.75f * hold + (1 - hold))) < 1e-4f);
    CHECK(line[6].y < line[7].y && line.back().y == 1 && line.front().startHold == 0);
    // The last rounds move a fully held point not at all.
    std::vector<RouteWaypoint> held = {pt(1, 1, 0, WaypointKind::Start), pt(2, 1, 1), pt(2, 2, 2, WaypointKind::Goal)};
    held[1].startHold = 1;
    roundCorners(held, lines, 0.325f, false, true);
    CHECK(held[1].x == 2 && held[1].y == 1);
    // An active heading holds a start's first leg at 0.2.
    auto active = plain;
    holdToEnds(active, lines, {true, false, 0});
    CHECK(std::fabs(active[0].startHold - 0.2f) < 1e-6f && active[1].startHold < 0.2f && active[1].startHold > 0.1f);

    std::vector<RouteWaypoint> broken ={pt(1, 1, 0, WaypointKind::Start), pt(std::numeric_limits<float>::quiet_NaN(), 1, 1), pt(3, 1, 2, WaypointKind::Goal)};
    smoothPath(broken, lines);
    CHECK(broken.size() == 3);
    std::vector<RouteWaypoint> none;
    smoothPath(none, lines);
    CHECK(none.empty());
}

// A door through a wall: crossing its line costs its extra and leaves a door entry point just past
// the line and a door exit halfway to the next. A door the Sim may not use is a wall. A swing area
// counts only on an active side (the door's own setting, or the side a step through it enters).
void routeSearchGoesThroughDoors() {
    using namespace ts2::sim;
    const RouteDoor door{3.5f, 4, 4.5f, 4};  // the line is x = 4
    RouteGrid grid(8, 8);
    grid.add({{0, 0, 8, 8}, 1, 0, RouteItemKind::Floor, true, 0});
    grid.add({{3.925f, 0, 4.075f, 8}, kBlockedCost, 15, RouteItemKind::Wall, false, 7});
    grid.add({{3.8f, 3.8f, 4.2f, 4.2f}, 1, 0, RouteItemKind::Solid, false, 50, door});
    grid.add({{3.0f, 3.0f, 3.925f, 5.0f}, 17, 1, RouteItemKind::Area, false, 50, door});
    const RouteLinks links = RouteLinks::build(grid);
    const RouteStart start[] = {{2, 4}};
    const RouteGoal goal[] = {{6, 4, 1}};
    const auto plan = [&](RouteDoorState state) {
        RouteRandom jitter(5), heuristic(6);
        state.owner = 50;
        const RouteDoorState doors[] = {state};
        return planRoute(grid, links, start, goal, 6, 4, doors, jitter, heuristic);
    };

    RouteDoorState open;
    open.extra = 3.8f;
    const auto through = plan(open);
    CHECK(through && through->waypoints.back().cost > 4 + 3.8f && through->waypoints.back().cost < 4 + 3.8f + 0.5f);
    if (through) {
        const auto& w = through->waypoints;
        const auto entry = std::find_if(w.begin(), w.end(), [](const RouteWaypoint& p) { return p.kind == WaypointKind::DoorEntry; });
        CHECK(entry != w.end() && entry + 1 != w.end() && (entry + 1)->kind == WaypointKind::DoorExit);
        CHECK(entry != w.end() && entry->x > 4 && entry->x < 4.1f);
    }

    RouteDoorState locked = open;
    locked.refused[0] = true;
    CHECK(!plan(locked));

    // A way's own refusals stand in for the door's: refused only into side 0, the walk from side 0 goes through.
    RouteDoorState oneWay = locked;
    oneWay.ways.push_back({door, {false, true}});
    CHECK(plan(oneWay));
    oneWay.ways.front().refused[0] = true;
    CHECK(!plan(oneWay));
    // A way with `ask` is asked when the search first tries it, once per direction.
    int asks[2] = {0, 0};
    RouteDoorState lazy = open;
    lazy.ways.push_back({door, {}, [&](int from) { ++asks[from]; return from == 1; }});
    CHECK(plan(lazy));
    CHECK(asks[0] == 1 && asks[1] <= 1);
    lazy.ways.front().ask = [](int from) { return from == 0; };
    CHECK(!plan(lazy));
    // A broken extra cost closes every way.
    RouteDoorState broken = open;
    broken.extra = std::numeric_limits<float>::quiet_NaN();
    broken.ways.push_back({door, {false, false}});
    CHECK(!plan(broken));

    RouteDoorState swinging = open;
    swinging.active[0] = true;
    const auto costly = plan(swinging);
    CHECK(through && costly && costly->waypoints.back().cost > through->waypoints.back().cost + 5);
}

// A bone slot gives a goal per joint the model has, where Snap would put the Sim: 125 in the open,
// + 20 at the Sim's own spot. A wall across the way drops a goal, and one on the owner's tile toward the goal takes the 25 away.
void boneSlotGoalsFollowTheJoints() {
    using namespace ts2::sim;
    const std::vector<std::string> names{"route_0_n", "route_0_nw"};
    CHECK(slotJointNames("Route_0_N,route_0_NW") == names);
    CHECK(slotJointNames("Route_0_N, route_0_NW") == names);
    ts2::slot::Entry slot;
    slot.type = ts2::slot::kRoutingSlot;
    slot.objectFlags = 0x20000;
    slot.bone = 0;
    SimObject owner;
    owner.x = owner.y = 360448;  // 5.5
    owner.level = 2;
    owner.data[1] = 2;
    const std::optional<ModelBone> joints[] = {ModelBone{0, -1, 0}, std::nullopt, ModelBone{-0.9f, 1.4f, 0}};
    SimObject sim;
    sim.x = 294912;  // 4.5, on the first joint's spot
    sim.y = 360448;
    WallTiles walls;
    SlotGoalWorld world;
    world.walls = &walls;
    RouteRandom random(1);

    const auto open = boneSlotGoals(owner, slot, joints, sim, world, random);
    CHECK(open.size() == 2);
    if (open.size() == 2) {
        CHECK(open[0].x == 4.5f && open[0].y == 5.5f && open[0].score == 145);
        CHECK(std::fabs(open[1].x - 6.9f) < 1e-4f && std::fabs(open[1].y - 4.6f) < 1e-4f && open[1].score == 125);
    }

    walls.add(1, 5, 5, 6, 5);  // the owner tile's low y side, toward the second goal
    walls.add(1, 5, 5, 5, 6);  // its low x side, across the way to the first
    const auto walled = boneSlotGoals(owner, slot, joints, sim, world, random);
    CHECK(walled.size() == 1 && walled[0].score == 100);
}

void theWayToAGoalCrossesDoorsStagesAndSnow() {
    using namespace ts2::sim;
    ts2::slot::Entry slot;
    slot.type = ts2::slot::kRoutingSlot;
    slot.objectFlags = 0x20000;
    slot.bone = 0;
    SimObject owner;
    owner.id = 9;
    owner.x = owner.y = 360448;  // 5.5
    owner.level = 1;
    owner.data[1] = 2;
    const std::optional<ModelBone> joints[] = {ModelBone{0, -1, 0}};
    const SimObject sim;
    WallTiles walls, covered, stage;
    SlotGoalWorld world;
    world.walls = &walls;
    world.coveredWalls = &covered;
    world.stageSides = &stage;
    RouteRandom random(1);
    const auto score = [&] {
        const auto goals = boneSlotGoals(owner, slot, joints, sim, world, random);
        return goals.empty() ? -1.0f : goals.front().score;
    };
    CHECK(score() == 125);
    world.openSnow = [](int level, float x, float) { return level == 0 && x < 5; };
    CHECK(score() == 120);
    world.placing = true;
    CHECK(score() == 120);
    world.placing = false;
    world.openSnow = nullptr;

    stage.add(0, 5, 5, 5, 6);
    CHECK(score() == -1);
    world.slotFlags = 1u << 26;
    CHECK(score() == 115);
    covered = stage;
    CHECK(score() == -1);
    world.slotFlags = 1u << 19;
    CHECK(score() == 105);
    world.slotFlags = 0;
    stage = {};
    CHECK(score() == -1);
    world.doorInWall = [](int, int x, int y, std::uint8_t) { return (x == 4 || x == 5) && y == 5; };
    CHECK(score() == 125);

    world.doorInWall = nullptr;
    covered = {};
    owner.x = 5 << 16;
    covered.add(0, 5, 5, 5, 6);
    const std::optional<ModelBone> across[] = {ModelBone{0, -1, 0}, ModelBone{0, 1, 0}};
    CHECK(boneSlotGoals(owner, slot, across, sim, world, random).size() == 2);
    world.onFence = [](std::int16_t id, int level, float x, float y) { return id == 9 && level == 0 && x == 5 && y == 5.5f; };
    CHECK(boneSlotGoals(owner, slot, across, sim, world, random).size() == 2);
}

// A clicked spot closer than 0.45 tiles to a wall of its tile moves to just past 0.45 from it: along
// an edge straight away from it, across the tile along the wall's direction. A spot clear of walls
// and one off the lot stay where they are.
void groundClicksStayClearOfWalls() {
    using namespace ts2::sim;
    WallTiles walls;
    walls.add(0, 5, 5, 6, 5);  // tile (5, 5)'s low y side, on the ground
    walls.add(0, 8, 8, 9, 9);  // across tile (8, 8), rising
    const GroundPoint edge = clearOfWalls(walls, {5.3f, 5.2f, 1});
    CHECK(edge.x == 5.3f && std::fabs(edge.y - 5.451f) < 1e-5f && edge.level == 1);
    const GroundPoint across = clearOfWalls(walls, {8.5f, 8.6f, 1});
    const float shift = (0.45f - 0.1f / 1.41421356f + 0.001f) / 1.41421356f;
    CHECK(std::fabs(across.x - (8.5f + shift)) < 1e-5f && std::fabs(across.y - (8.6f + shift)) < 1e-5f);
    const GroundPoint upstairs = clearOfWalls(walls, {5.3f, 5.2f, 2});
    CHECK(upstairs.x == 5.3f && upstairs.y == 5.2f);
    const GroundPoint clear = clearOfWalls(walls, {5.3f, 5.6f, 1});
    CHECK(clear.x == 5.3f && clear.y == 5.6f);
    const GroundPoint off = clearOfWalls(walls, {-1.0f, 5.2f, 1});
    CHECK(off.x == -1.0f && off.y == 5.2f);
}

void clicksMoveOutOfFootprints() {
    using namespace ts2::sim;
    constexpr float r = 0.4f;
    const auto near = [](const std::array<float, 2>& a, float x, float y) { return std::fabs(a[0] - x) < 1e-5f && std::fabs(a[1] - y) < 1e-5f; };
    const std::vector<GameRect> counter{{2, 2, 3, 3}};
    CHECK(near(clearOfFootprints(counter, {2.1f, 2.5f}, r), 1.5999f, 2.5f));
    CHECK(near(clearOfFootprints(counter, {2.9f, 2.4f}, r), 3.4001f, 2.4f));
    CHECK(near(clearOfFootprints(counter, {1.8f, 1.7f}, r), 1.5999f, 1.5999f));
    CHECK(near(clearOfFootprints(counter, {2.2f, 1.7f}, r), 2.2f, 1.5999f));
    CHECK(near(clearOfFootprints(counter, {1.5f, 2.5f}, r), 1.5f, 2.5f));
    CHECK(near(clearOfFootprints({}, {1.5f, 2.5f}, r), 1.5f, 2.5f));
    const std::vector<GameRect> pair{{2, 2, 3, 3}, {2, 3, 3, 4}};
    CHECK(near(clearOfFootprints(pair, {2.1f, 2.95f}, r), 2.1f, 2.5999f));
}

void groundClicksAreClearedAndTested() {
    using namespace ts2::sim;
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(destination::kGoHere));
    World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, kPersonType));
    world.setClearSpot([](const SimObject&, float x, float y, std::int32_t) { return std::array{x + 0.25f, y}; });
    bool fits = true;
    world.setObjectFits([&](const SimObject& placed, float x, float y, std::int32_t level, std::int16_t) {
        CHECK(placed.definition.guid() == destination::kGoHere && x == 5.5f && y == 6.5f && level == 1);
        return fits;
    });
    Vm vm(code, {}, &world);
    const SimObject* made = groundDestination(vm, world, &sim, {5.25f, 6.5f, 1});
    CHECK(made != nullptr && made->x == (5 << 16) + 0x8000 && made->y == (6 << 16) + 0x8000);
    fits = false;
    CHECK(groundDestination(vm, world, &sim, {5.25f, 6.5f, 1}) == nullptr);
    int left = 0;
    world.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& o) {
        left += !o.removed && o.definition.guid() == destination::kGoHere ? 1 : 0;
        return false;
    });
    CHECK(left == 1);
}

// Beach at the far x end: 8 tiles of sea, 4 of slope, 8 of sand.
void beachPointsFollowTheBands() {
    using namespace ts2::sim;
    constexpr int kSea = 1, kSlope = 2, kSand = 4;
    World world;
    World::TileBounds bounds;
    bounds.maxX = 29;
    bounds.maxY = 59;
    world.setTileBounds(bounds);
    CHECK(!isBeachPoint(world, 56, 15.5, kSea));
    world.setLotShape({std::uint8_t{3}});
    CHECK(isBeachPoint(world, 56, 15.5, kSea) && !isBeachPoint(world, 56, 15.5, kSand));
    CHECK(isBeachPoint(world, 50, 15.5, kSlope) && !isBeachPoint(world, 50, 15.5, kSea) && !isBeachPoint(world, 50, 15.5, kSand));
    CHECK(isBeachPoint(world, 42, 15.5, kSand) && !isBeachPoint(world, 42, 15.5, kSea));
    CHECK(!isBeachPoint(world, 30.5, 15.5, kSand) && !isBeachPoint(world, 56, 31, kSea));
}

void drawnOffsetIsTakenWhenPlaced() {
    using namespace ts2::sim;
    World world;
    SimObject& sim = world.create(kObjectGroup, typed(0x51515151, kPersonType));
    const SnapTarget here{360448, 360448, 1, std::nullopt};
    sim.data[0x6E] = 300;
    CHECK(sim.drawnOffset.height == 0);
    snapTo(world, sim, here);
    CHECK(sim.drawnOffset.height == 300);
    sim.data[0x6E] = 0;
    CHECK(sim.drawnOffset.height == 300);
    snapTo(world, sim, here);
    CHECK(sim.drawnOffset == SimObject::DrawnOffset{});

    MemoryCodeSource code;
    SimObject& sofa = world.create(kObjectGroup, typed(0x52525252), 1);
    const SimObject::DrawnOffset cushion{20, 10, 50, 270};
    sim.data[0x6C] = 20;
    sim.data[0x6D] = 10;
    sim.data[0x6E] = 50;
    sim.data[0x6F] = 270;
    putInSlot(world, code, sim, sofa, 0);
    CHECK(sim.drawnOffset == cushion);
    sim.data[0x6C] = 0;
    CHECK(sim.drawnOffset == cushion);
    const auto place = simScenePlace(sim, nullptr);
    CHECK(std::bit_cast<float>(place[0]) == 20 * 0.01f && std::bit_cast<float>(place[1]) == 10 * 0.01f && std::bit_cast<float>(place[2]) == 0.5f);
    CHECK(std::fabs(std::bit_cast<float>(place[5]) - 0.70710678f) < 1e-6f && std::fabs(std::bit_cast<float>(place[6]) + 0.70710678f) < 1e-6f);

    SimObject& lamp = world.create(kObjectGroup, typed(0x53535353));
    lamp.data[0x6C] = 25;
    lamp.data[0x6D] = -50;
    lamp.data[0x6E] = 100;
    lamp.data[0x6F] = 90;
    lamp.data[1] = 0;
    snapTo(world, lamp, {4 << 16, 7 << 16, 1, std::nullopt});
    const auto stands = simScenePlace(lamp, [](std::int32_t, float, float) { return 2.0f; });
    CHECK(std::bit_cast<float>(stands[0]) == 7.25f && std::bit_cast<float>(stands[1]) == 3.5f && std::bit_cast<float>(stands[2]) == 3.0f);
    const auto plain = ts2::scene::Transform::at(7, 4, 2, drawnHeading(compassHeading(0)));
    const auto drawn = ts2::scene::movedOnLot(plain, 25, -50, 100, 90);
    CHECK(drawn.m[3] == 7.25f && drawn.m[7] == 3.5f && drawn.m[11] == 3.0f);
    const auto turn = drawn.rotation();
    CHECK(std::fabs(std::fabs(turn[2] * std::bit_cast<float>(stands[5]) + turn[3] * std::bit_cast<float>(stands[6])) - 1.0f) < 1e-5f);
    lamp.walking.emplace().started = true;
    CHECK(std::bit_cast<float>(simScenePlace(lamp, nullptr)[0]) == 7.0f);

    ts2::xobj::SavedObject saved;
    std::copy_n(sim.data.begin(), saved.data.size(), saved.data.begin());
    SimObject& loaded = world.create(kObjectGroup, typed(0x51515151, kPersonType));
    CHECK(applySavedState(loaded, saved, code, ObjectType{}).empty());
    CHECK((loaded.drawnOffset == SimObject::DrawnOffset{0, 10, 50, 270}));
}

// Is It Ok to Idle Here: another Sim standing within 0.6 tiles makes a spot not ok, one partway
// through a route doesn't, and a walk its tree has left behind counts as standing.
void idleSpotIgnoresSimsOnTheirWay() {
    using namespace ts2::sim;
    World world;
    SimObject& idle = world.create(kObjectGroup, typed(0x51515151, kPersonType));
    SimObject& other = world.create(kObjectGroup, typed(0x51515151, kPersonType));
    idle.x = idle.y = other.y = 360448;  // 5.5
    other.x = 380109;                    // 5.8
    CHECK(!okToIdleHere(world, idle));

    Frame routeFrame;
    routeFrame.group = kObjectGroup;
    routeFrame.instance = 0x1000;
    routeFrame.pc = 3;
    other.thread.frames.push_back(routeFrame);
    Walking walk;
    walk.group = kObjectGroup;
    walk.tree = 0x1000;
    walk.pc = 3;
    other.walking = walk;
    CHECK(okToIdleHere(world, idle));

    other.thread.frames.clear();
    CHECK(!okToIdleHere(world, idle));
    idle.thread.frames.push_back(routeFrame);
    idle.walking = walk;
    CHECK(okToIdleHere(world, idle));
    idle.walking.reset();
    idle.routeEndedMs = world.clockMs();
    world.advanceClock(1400);
    CHECK(okToIdleHere(world, idle));
    world.advanceClock(200);
    CHECK(!okToIdleHere(world, idle));
    other.x = 406323;  // 6.2, too far to count
    CHECK(okToIdleHere(world, idle));
}

void petsLeaveAndArriveAlongEighthsOfATurn() {
    using namespace ts2::sim;
    RouteGrid grid(12, 12);
    grid.add({{0, 0, 12, 12}, 1, 0, RouteItemKind::Floor, true, 0});
    const RouteLinks links = RouteLinks::build(grid);
    const RouteStart start[] = {{2, 2}};
    const RouteGoal goal[] = {{9, 4, 1}};
    const auto plan = [&](std::optional<float> petFacing) {
        RouteRandom jitter(5), heuristic(6);
        return planRoute(grid, links, start, goal, 9, 4, {}, jitter, heuristic, {}, {}, petFacing);
    };
    const auto person = plan(std::nullopt), pet = plan(0.0f);
    CHECK(person && pet && person->walk.size() > 2 && pet->walk.size() > 2);
    if (!person || !pet || person->walk.size() < 3 || pet->walk.size() < 3) {
        return;
    }
    const auto slope = [](const RouteWaypoint& a, const RouteWaypoint& b) { return std::atan2(b.y - a.y, b.x - a.x); };
    const auto& p = person->walk;
    const auto& q = pet->walk;
    CHECK(slope(q[0], q[1]) < slope(p[0], p[1]) - 0.01f);
    CHECK(slope(q[q.size() - 2], q.back()) < slope(p[p.size() - 2], p.back()) - 0.03f);
    CHECK(q.front().x == 2 && q.front().y == 2 && q.back().x == 9 && q.back().y == 4);
}

void grownPetsNeedRoomBehindToIdle() {
    using namespace ts2::sim;
    World world;
    SimObject& idle = world.create(kObjectGroup, typed(0x51515151, kPersonType));
    idle.x = idle.y = 5 * 65536 + 32768;
    idle.level = 1;
    idle.data[1] = 6;  // facing -x
    idle.personData[0x3A] = 32;
    WallTiles walls;
    walls.add(0, 7, 5, 7, 6);
    world.setWalls(walls);
    CHECK(okToIdleHere(world, idle) && okToIdleHere(world, idle, true));
    idle.personData[0xBA] = 1;
    CHECK(okToIdleHere(world, idle) && okToIdleHere(world, idle, true));
    idle.x = 6 * 65536 + 19661;  // 6.3
    CHECK(!okToIdleHere(world, idle) && !okToIdleHere(world, idle, true));
    idle.data[1] = 2;
    CHECK(okToIdleHere(world, idle));
    idle.data[1] = 6;
    idle.personData[0x3A] = 18;
    CHECK(okToIdleHere(world, idle) && okToIdleHere(world, idle, true));
    idle.personData[0x3A] = 32;
    idle.personData[0xBA] = 3;
    CHECK(okToIdleHere(world, idle) && !okToIdleHere(world, idle, true));
    idle.x = 6 * 65536 + 6554;  // 6.1
    CHECK(okToIdleHere(world, idle) && okToIdleHere(world, idle, true));
    idle.x = 6 * 65536 + 52429;  // 6.8
    idle.personData[0xBA] = 0;
    CHECK(!okToIdleHere(world, idle) && okToIdleHere(world, idle, true));
}

void aTakenSpotIsNotOkToIdleAt() {
    using namespace ts2::sim;
    World world;
    SimObject& idle = world.create(kObjectGroup, typed(0x51515151, kPersonType));
    idle.x = idle.y = 5 * 65536 + 32768;
    idle.level = 1;
    bool taken = true;
    world.setIdleSpotTaken([&](const SimObject& sim) { return taken && sim.id == idle.id; });
    CHECK(!okToIdleHere(world, idle) && !okToIdleHere(world, idle, true));
    taken = false;
    CHECK(okToIdleHere(world, idle) && okToIdleHere(world, idle, true));
    taken = true;
    idle.routeEndedMs = world.clockMs();
    CHECK(okToIdleHere(world, idle));

    idle.data[1] = 2;
    CHECK(!grownPetRear(idle));
    idle.personData[0x3A] = 32;
    idle.personData[0xBA] = 1;
    const auto rear = grownPetRear(idle);
    CHECK(rear && std::fabs((*rear)[0] - 5.0f) < 1e-4f && std::fabs((*rear)[1] - 5.5f) < 1e-4f);
}

void aSimAtAGoalHasNowhereToGo() {
    using namespace ts2::sim;
    SimObject sim;
    sim.x = 3 << 16;
    sim.y = (5 << 16) + 0x8000;
    std::vector<RouteGoal> goals(3);
    goals[0].score = 100;
    goals[1].x = 3;
    goals[1].y = 5.5f;
    goals[1].score = 99.5f;
    goals[2].score = 20;
    goals[2].object = 77;
    auto at = goalAlreadyAt(goals, sim);
    CHECK(at && at->goal == 1 && !at->seated);
    goals[1].score = 98;
    CHECK(!goalAlreadyAt(goals, sim) && !goalAlreadyAt({}, sim));
    sim.data[2] = 77;
    at = goalAlreadyAt(goals, sim);
    CHECK(at && at->goal == 2 && at->seated);
    sim.data[2] = 78;
    goals[1].score = 100;
    CHECK(!goalAlreadyAt(goals, sim));
}

// A slot that isn't a bone slot is swept around its owner: one goal per allowed direction at the
// optimal distance, 100 + the standing weight 10 + 25. A wall across the way drops one, another Sim
// on a spot costs it 30. A spot
// blocked by another object can't be stood on, one blocked only by the owner can.
void sweptSlotGoalsCircleTheOwner() {
    using namespace ts2::sim;
    ts2::slot::Entry slot;
    slot.type = ts2::slot::kRoutingSlot;
    slot.routingFlags = 0x55;  // directions 0, 2, 4 and 6
    slot.routingInts = {1, 0, 0};
    SimObject owner;
    owner.x = owner.y = 360448;  // 5.5
    owner.level = 2;
    SimObject sim;
    sim.x = sim.y = -1;
    WallTiles walls;
    SlotGoalWorld world;
    world.walls = &walls;
    RouteRandom random(1);
    const auto ring = sweptSlotGoals(owner, slot, sim, world, random);
    CHECK(ring.size() == 4);
    if (ring.size() == 4) {
        CHECK(ring[0].x == 5.5f && ring[0].y == 4.5f && ring[1].x == 6.5f && ring[1].y == 5.5f);
        CHECK(ring[2].x == 5.5f && ring[2].y == 6.5f && ring[3].x == 4.5f && ring[3].y == 5.5f);
        CHECK(ring[0].score == 135 && ring[3].score == 135);
    }
    // The Sim standing on one of the spots: that spot is offered first as well, both 20 higher. Not
    // while it sits in something.
    SimObject standing = sim;
    standing.x = 425984;  // 6.5
    standing.y = 360448;  // 5.5
    const auto own = sweptSlotGoals(owner, slot, standing, world, random);
    CHECK(own.size() == 5 && own[0].x == 6.5f && own[0].y == 5.5f && own[0].score == 155 && own[2].x == 6.5f && own[2].score == 155);
    standing.data[2] = 77;
    CHECK(sweptSlotGoals(owner, slot, standing, world, random).size() == 4);
    walls.add(1, 5, 5, 6, 5);  // across the way to direction 0
    CHECK(sweptSlotGoals(owner, slot, sim, world, random).size() == 3);
    // Another Sim standing on a spot keeps it, 30 lower. A bone slot's owner doesn't count.
    world.simNear = [](int, float x, float y, std::int16_t ownerSim) { return ownerSim < 0 && x == 6.5f && y == 5.5f; };
    const auto taken = sweptSlotGoals(owner, slot, sim, world, random);
    CHECK(taken.size() == 3 && taken[0].x == 6.5f && taken[0].score == 105 && taken[1].score == 135);

    RouteGrid grid(8, 8);
    grid.add({{0, 0, 8, 4}, 1, 0, RouteItemKind::Floor, true, 0});
    grid.add({{1, 1, 2, 2}, kBlockedCost, 9, RouteItemKind::Object, false, 7});
    CHECK(canStandAt(grid, 3.5f, 1.5f, 0) && !canStandAt(grid, 1.5f, 1.5f, 0) && canStandAt(grid, 1.5f, 1.5f, 7));
    CHECK(!canStandAt(grid, 3.5f, 6.5f, 0) && floorCostAt(grid, 3.5f, 1.5f) == 1);

    // A dynamic footprint blocks unless its object lets the Sim through, then costs what it says.
    RouteItem marker{{5, 1, 6, 2}, kBlockedCost, 5, RouteItemKind::Object, false, 9};
    marker.dynamic = true;
    grid.add(marker);
    const RouteIntersects lets = [](std::uint32_t owner) { return owner == 9 ? std::optional<float>(1.5f) : std::nullopt; };
    const RouteIntersects refuses = [](std::uint32_t) { return std::optional<float>(); };
    CHECK(!canStandAt(grid, 5.5f, 1.5f, 0) && !canStandAt(grid, 5.5f, 1.5f, 0, refuses) && canStandAt(grid, 5.5f, 1.5f, 0, lets));
    const auto& leaf = grid.cells()[static_cast<std::size_t>(grid.leafAt(5.5f, 1.5f))];
    CHECK(!grid.passage(leaf).walkable() && grid.passage(leaf, &lets).walkable() && grid.passage(leaf, &lets).cost == 1.5f);

    // Goal fits, against a chair's footprint ending at y 3.74 (its padding reaching 3.865): the Sim's
    // snapped square at y 3.80 reaches down to 3.76 only, so it fits, though the padding covers the
    // spot. A wide sweep's spot must keep 0.3 clear of the footprint itself, round its corners too.
    RouteGrid chairs(8, 8);
    chairs.add({{0, 0, 8, 8}, 1, 0, RouteItemKind::Floor, true, 0});
    RouteItem chair{{3.51f, 3.26f, 3.99f, 3.74f}, kBlockedCost, 9, RouteItemKind::Object, false, 5};
    chairs.add(chair);
    chair.rect = {3.385f, 3.135f, 4.115f, 3.865f};
    chair.type = 8;
    chair.padding = true;
    chairs.add(chair);
    CHECK(!canStandAt(chairs, 3.92f, 3.80f, 0) && canStandAt(chairs, 3.92f, 3.80f, 0, {}, GoalFit::Square));
    CHECK(!canStandAt(chairs, 3.92f, 3.70f, 0, {}, GoalFit::Square));
    CHECK(!canStandAt(chairs, 3.92f, 4.00f, 0, {}, GoalFit::Clearance) && canStandAt(chairs, 3.92f, 4.10f, 0, {}, GoalFit::Clearance));
    CHECK(!canStandAt(chairs, 4.15f, 3.95f, 0, {}, GoalFit::Clearance) && canStandAt(chairs, 4.25f, 4.05f, 0, {}, GoalFit::Clearance));
}

// A slot that prefers seats (its second number 1000) offers the seats on the swept spots' tiles that
// face back toward the owner: a goal at each joint of the seat's bone slot, listed twice, scored as the
// game scores them (10000 + 125 less the distance terms from the slot's spot), before the standing
// spots. A seat someone else sits in is left out and reported taken.
void sweptSlotGoalsOfferSeats() {
    using namespace ts2::sim;
    ts2::slot::Entry slot;
    slot.type = ts2::slot::kRoutingSlot;
    slot.routingFlags = 0x1;  // direction 0, turned with the owner
    slot.routingInts = {1, 1000, 0};
    slot.minDistance = 1;
    slot.maxDistance = 8;
    slot.optimalDistance = 3;
    slot.step = 1;
    slot.routingFloat = 0.35f;
    SimObject owner;
    owner.x = owner.y = 360448;  // 5.5
    owner.level = 2;
    owner.data[1] = 6;
    SimObject sim;
    sim.id = 5;
    sim.x = sim.y = -1;
    SimObject seat;
    seat.id = 9;
    seat.x = 163840 + 32768;  // 2.5
    seat.y = 360448;
    seat.level = 2;
    seat.data[1] = 2;  // facing back toward the owner
    seat.slots = {0};
    SeatSlot place;
    place.entry.type = ts2::slot::kRoutingSlot;
    place.entry.objectFlags = 0x20000;
    place.entry.routingFlags = 0x1000;
    place.joints = {ModelBone{0.09f, 0.717f, -3.14159f}, ModelBone{0.468f, 0.68f, 2.356f}};
    WallTiles walls;
    SlotGoalWorld world;
    world.walls = &walls;
    world.seatsOnTile = [&](int, int x, int y) {
        return x == 2 && y == 5 ? std::vector<Seat>{Seat{&seat, true, true, {place}}} : std::vector<Seat>{};
    };
    RouteRandom random(1);
    bool taken = false;
    const auto goals = sweptSlotGoals(owner, slot, sim, world, random, &taken);
    CHECK(goals.size() > 4 && !taken);
    if (goals.size() > 4) {
        for (std::size_t i = 0; i < 4; ++i) {
            const auto spot = routingSlotTarget(seat, place.entry, place.joints[i % 2]);
            const float gx = spot->x / 65536.0f, gy = spot->y / 65536.0f;
            const float expected = 10000 + 125 - std::fabs(std::hypot(gx - 5.5f, gy - 5.5f) - 3) * 0.35f * 16 - std::fabs(gy - 5.5f) * 0.35f * 0.01f;
            CHECK(goals[i].object == 9 && goals[i].token == static_cast<std::int16_t>(i % 2) && goals[i].facing == spot->facing);
            CHECK(std::fabs(goals[i].x - gx) < 1e-4f && std::fabs(goals[i].y - gy) < 1e-4f && std::fabs(goals[i].score - expected) < 0.01f);
        }
        CHECK(goals[4].object == 0 && goals[4].score < 200);
    }
    // With only the second number set there are no standing spots, so every goal is the seat's.
    slot.routingInts = {0, 1, 0};
    const auto seatsOnly = sweptSlotGoals(owner, slot, sim, world, random, &taken);
    CHECK(seatsOnly.size() == 4 && std::all_of(seatsOnly.begin(), seatsOnly.end(), [](const RouteGoal& g) { return g.object == 9; }));
    slot.routingInts = {1, 1000, 0};
    seat.slots = {77};
    const auto none = sweptSlotGoals(owner, slot, sim, world, random, &taken);
    CHECK(taken && std::none_of(none.begin(), none.end(), [](const RouteGoal& g) { return g.object != 0; }));
}

void seatedRoutesStartBesideTheSeat() {
    using namespace ts2::sim;
    SimObject left, right;
    left.id = 9;
    right.id = 10;
    left.x = 2 * 65536 + 32768;
    right.x = 3 * 65536 + 32768;
    left.y = right.y = 5 * 65536 + 32768;
    left.level = right.level = 1;
    SeatSlot place;
    place.entry.type = ts2::slot::kRoutingSlot;
    place.entry.objectFlags = 0x20000;
    place.entry.routingFlags = 0x1000;
    place.joints = {ModelBone{0.09f, 0.717f, -3.14159f}, ModelBone{0.468f, 0.68f, 2.356f}};
    const std::vector<Seat> parts{Seat{&left, true, true, {place}}, Seat{&right, true, true, {place}}};
    WallTiles walls;
    SlotGoalWorld world;
    world.walls = &walls;
    const auto all = seatStarts(parts, world);
    CHECK(all.size() == 4);
    if (all.size() == 4) {
        const auto spot = routingSlotTarget(right, place.entry, place.joints[1]);
        CHECK(all[3].object == 10 && all[3].number == 3 && all[3].facing == ((*spot->facing + 4) & 7));
        CHECK(std::fabs(all[3].x - spot->x / 65536.0f) < 1e-4f && std::fabs(all[3].y - spot->y / 65536.0f) < 1e-4f);
    }
    world.canStand = [](int, float, float, std::int16_t owner, GoalFit) { return owner == 10; };
    const auto free = seatStarts(parts, world);
    CHECK(free.size() == 2 && free[0].object == 10 && free[0].number == 2);

    RouteGrid grid(8, 8);
    grid.add({{0, 0, 8, 8}, 1, 0, RouteItemKind::Floor, true, 0});
    const auto links = RouteLinks::build(grid);
    const RouteStart starts[] = {{1, 1}, {6, 6, 0, 1.5f, 1}};
    const RouteGoal goal[] = {{7, 7}};
    RouteRandom jitter(1), heuristic(2);
    const auto plan = planRoute(grid, links, starts, goal, 7, 7, {}, jitter, heuristic);
    CHECK(plan && plan->start == 1 && plan->waypoints.front().x == 6 && plan->waypoints.front().facing == 1.5f);
}

// Placing an object: a slot with no facing gives one goal at the owner's spot, scored 100. The
// placement goals skip the wall tests, so a wall across the way still leaves the swept goal. The
// goal's facing follows the slot's: -1 away from the owner (its own facing on its spot), -2 toward it.
void placementGoalsSkipWalls() {
    using namespace ts2::sim;
    ts2::slot::Entry point;
    point.type = ts2::slot::kRoutingSlot;
    point.routingFlags = 0x41000;
    point.facing = -1;
    SimObject owner;
    owner.x = owner.y = 360448;  // 5.5
    owner.level = 2;
    owner.data[1] = 3;
    WallTiles walls;
    walls.add(1, 5, 5, 6, 5);
    SlotGoalWorld world;
    world.walls = &walls;
    world.placing = true;
    CHECK(isPointSlot(point));
    const auto one = pointSlotGoal(owner, point, world);
    CHECK(one.size() == 1 && one[0].x == 5.5f && one[0].y == 5.5f && one[0].score == 100);
    CHECK(slotGoalFacing(owner, point, 5.5f, 5.5f) == 3 && slotGoalFacing(owner, point, 7.5f, 5.5f) == 2);
    point.facing = -2;
    CHECK(slotGoalFacing(owner, point, 7.5f, 5.5f) == 6);
    point.facing = -3;
    CHECK(!slotGoalFacing(owner, point, 7.5f, 5.5f));

    ts2::slot::Entry swept;
    swept.type = ts2::slot::kRoutingSlot;
    swept.routingFlags = 0x01;
    swept.routingInts = {1, 0, 0};
    owner.data[1] = 0;
    SimObject placed;
    RouteRandom random(1);
    CHECK(!isPointSlot(swept) && sweptSlotGoals(owner, swept, placed, world, random).size() == 1);
    world.placing = false;
    CHECK(sweptSlotGoals(owner, swept, placed, world, random).empty());
    world.canStand = [](int, float, float, std::int16_t, ts2::sim::GoalFit) { return false; };
    world.placing = true;
    CHECK(pointSlotGoal(owner, point, world).empty());
}

// A point goal left out says why, for the route's failure reason: a wall within 0.3 tiles gives 9
// (walls are tested first), something in the way where there is floor 7, no floor neither (6).
void pointGoalMissesGiveTheReason() {
    using namespace ts2::sim;
    ts2::slot::Entry point;
    point.type = ts2::slot::kRoutingSlot;
    point.routingFlags = 0x41000;
    SimObject owner;
    owner.x = 360448;                                 // 5.5
    owner.y = static_cast<std::int32_t>(5.2 * 65536);  // 0.2 from the wall
    owner.level = 2;
    WallTiles walls;
    walls.add(1, 5, 5, 6, 5);
    SlotGoalWorld world;
    world.walls = &walls;
    world.canStand = [](int, float, float, std::int16_t, GoalFit) { return false; };
    GoalMisses misses;
    CHECK(pointSlotGoal(owner, point, world, &misses).empty() && misses.wall && !misses.object && noGoalReason(misses) == 9);

    owner.y = 360448;  // 5.5, clear of the wall
    misses = {};
    CHECK(pointSlotGoal(owner, point, world, &misses).empty() && misses.object && !misses.wall && noGoalReason(misses) == 7);
    world.hasFloor = [](int, float, float) { return false; };
    misses = {};
    CHECK(pointSlotGoal(owner, point, world, &misses).empty() && !misses.object && !misses.wall && noGoalReason(misses) == 6);
}

void slotFlagsAllowWallsRoomsAndHeights() {
    using namespace ts2::sim;
    constexpr std::uint32_t kOtherRooms = 1u << 11, kOtherHeights = 1u << 15, kPastWalls = 1u << 19;
    ts2::slot::Entry slot;
    slot.type = ts2::slot::kRoutingSlot;
    slot.routingFlags = 0x01;
    slot.routingInts = {1, 0, 0};
    SimObject owner, sim;
    owner.x = owner.y = 360448;  // 5.5
    owner.level = 2;
    sim.x = sim.y = 0;
    WallTiles walls;
    SlotGoalWorld world;
    world.walls = &walls;
    const auto run = [&](std::uint32_t flags, GoalMisses& misses) {
        world.slotFlags = flags;
        slot.routingFlags = 0x01 | flags;
        RouteRandom random(1);
        misses = {};
        return sweptSlotGoals(owner, slot, sim, world, random, nullptr, &misses);
    };
    GoalMisses misses;
    const auto open = run(0, misses);
    CHECK(open.size() == 1 && open[0].level == 1 && open[0].y == 4.5f);
    const float score = open.empty() ? 0.0f : open[0].score;

    world.otherRoom = [](int level, float, float y) { return level == 1 && y < 5; };
    CHECK(run(0, misses).empty() && misses.wall && noGoalReason(misses) == 9);
    CHECK(run(kOtherRooms, misses).size() == 1 && !misses.wall);
    world.placing = true;
    CHECK(run(0, misses).empty());
    world.placing = false;
    world.otherRoom = nullptr;

    world.uneven = [](int, float, float) { return true; };
    CHECK(run(0, misses).empty() && misses.height && !misses.wall && noGoalReason(misses) == 10);
    CHECK(run(kOtherHeights, misses).size() == 1);
    world.placing = true;
    CHECK(run(0, misses).size() == 1);
    world.placing = false;
    world.uneven = nullptr;

    walls.add(1, 5, 5, 6, 5);
    CHECK(run(0, misses).empty() && noGoalReason(misses) == 9);
    const auto past = run(kPastWalls, misses);
    CHECK(past.size() == 1 && std::fabs(past[0].score - (score - 10)) < 1e-3f);
    world.throughWalls = true;
    const auto ghost = run(0, misses);
    CHECK(ghost.size() == 1 && std::fabs(ghost[0].score - (score - 10 - 25)) < 1e-3f);
    CHECK((noGoalReason({true, true, true}) == 7 && noGoalReason({false, true, true}) == 9));
}

void spotsWithoutFloorFallAStorey() {
    using namespace ts2::sim;
    constexpr std::uint32_t kFalls = 1u << 11 | 1u << 24;
    ts2::slot::Entry slot;
    slot.type = ts2::slot::kRoutingSlot;
    slot.routingFlags = 0x01;
    slot.routingInts = {1, 0, 0};
    SimObject owner, sim;
    owner.x = owner.y = 360448;  // 5.5
    owner.level = 3;
    sim.x = sim.y = 0;
    WallTiles walls;
    SlotGoalWorld world;
    world.walls = &walls;
    int lowestFloored = 1;
    world.hasFloor = [&](int level, float, float y) { return y > 5 || level <= lowestFloored; };
    world.canStand = [&](int level, float x, float y, std::int16_t, GoalFit) { return world.hasFloor(level, x, y); };
    const auto run = [&](std::uint32_t flags) {
        world.slotFlags = flags;
        RouteRandom random(1);
        return sweptSlotGoals(owner, slot, sim, world, random);
    };
    CHECK(run(0).empty() && run(1u << 24).empty());
    const auto fallen = run(kFalls);
    CHECK(fallen.size() == 1 && fallen[0].level == 1);
    lowestFloored = -1;
    CHECK(run(kFalls).empty());
    lowestFloored = 2;
    const auto level = run(kFalls);
    CHECK(level.size() == 1 && level[0].level == 2);
    CHECK(!fallen.empty() && !level.empty() && std::fabs(level[0].score - fallen[0].score - 10) < 1e-3f);
    lowestFloored = 1;
    world.inPool = [](int, float, float) { return true; };
    CHECK(run(kFalls).empty());
}

// Update Footprint (generic call 0x21) marks the stack object's footprint as changed. New objects
// are marked too. Without a stack object it is an error.
void updateFootprintMarksTheStackObject() {
    MemoryCodeSource code;
    Instruction update = primitiveCall(0x0001, T, F);
    update.operands[0] = 0x21;
    code.add(kObjectGroup, 0x1000, bhav({update}));
    ts2::sim::World world;
    auto& me = world.create(kObjectGroup, definition("Me", 0));
    auto& table = world.create(kObjectGroup, definition("Table", 0));
    CHECK((world.takeFootprintChanges() == std::set<std::int16_t>{me.id, table.id}));
    me.thread.stackObjectId = table.id;
    Vm vm(code, {}, &world);
    CHECK(vm.run(me, 0x1000).outcome == Outcome::True);
    CHECK((world.takeFootprintChanges() == std::set<std::int16_t>{table.id}));
    world.remove(table);
    CHECK((world.takeFootprintChanges() == std::set<std::int16_t>{table.id}));
    me.thread.stackObjectId = 99;
    const RunResult r = vm.run(me, 0x1000);
    CHECK(r.outcome == Outcome::Error && r.reason == "stack object does not exist");
    CHECK(world.takeFootprintChanges().empty());
}

// Update Footprint on any part of a multi-tile object marks every part of it (they route by the
// lead), and no other object.
void updateFootprintMarksEveryMultiTilePart() {
    MemoryCodeSource code;
    Instruction update = primitiveCall(0x0001, T, F);
    update.operands[0] = 0x21;
    code.add(kObjectGroup, 0x1000, bhav({update}));
    ts2::sim::World world;
    auto& me = world.create(kObjectGroup, definition("Me", 0));
    auto multiTile = [&](std::int16_t lead) -> ts2::sim::SimObject& {
        auto& part = world.create(kObjectGroup, definition("Part", 0));
        part.definition.fields[ts2::objd::field::kMultiTileMasterId] = 0x55;
        part.data[0x13] = lead != 0 ? lead : part.id;
        return part;
    };
    auto& lead = multiTile(0);
    auto& left = multiTile(lead.id);
    auto& right = multiTile(lead.id);
    auto& otherLead = multiTile(0);
    auto& single = world.create(kObjectGroup, definition("Single", 0));
    single.data[0x13] = lead.id;
    world.takeFootprintChanges();

    me.thread.stackObjectId = right.id;
    Vm vm(code, {}, &world);
    CHECK(vm.run(me, 0x1000).outcome == Outcome::True);
    CHECK((world.takeFootprintChanges() == std::set<std::int16_t>{lead.id, left.id, right.id}));
    me.thread.stackObjectId = otherLead.id;
    CHECK(vm.run(me, 0x1000).outcome == Outcome::True);
    CHECK((world.takeFootprintChanges() == std::set<std::int16_t>{otherLead.id}));
}

// Snap (0x2E) mode 3 puts me at a routing slot of the stack object: the slot's (x, -y) turned with
// the object's facing, facing the slot's way with flag bit 12. A wall in the way or a spot off the
// lot refuses it. A test only moves nothing. Slots are counted over routing slots from 0.
void boneSlotWithABrokenTurnHasNoSpot() {
    ts2::sim::SimObject chair;
    ts2::slot::Entry slot;
    slot.objectFlags = 0x20000;
    slot.routingFlags = 0x1000;
    CHECK(ts2::sim::routingSlotTarget(chair, slot, ts2::sim::ModelBone{0.5f, 0, 0}).has_value());
    CHECK(!ts2::sim::routingSlotTarget(chair, slot, ts2::sim::ModelBone{0.5f, 0, std::nanf("")}));
    CHECK(!ts2::sim::routingSlotTarget(chair, slot, ts2::sim::ModelBone{0.5f, 0, std::numeric_limits<float>::infinity()}));
}

void slotSpotsAreCutOffNotRounded() {
    ts2::sim::SimObject chair;
    chair.x = 11 * 65536 + 32768;
    chair.y = 7 * 65536 + 32768;
    chair.data[1] = 4;
    ts2::slot::Entry slot;
    slot.objectFlags = 0x20000;
    const auto spot = ts2::sim::routingSlotTarget(chair, slot, ts2::sim::ModelBone{0.5f, 0.395f, 0});
    CHECK(spot && spot->x == 11 * 65536 && spot->y == 517406);
}

void petsStandFurtherFromASlot() {
    using namespace ts2::sim;
    SimObject cat, box;
    cat.definition.fields.assign(0x70, 0);
    cat.definition.fields[ts2::objd::field::kType] = 2;
    box.data[1] = 2;
    box.x = box.y = 15 * 65536 + 32768;
    ts2::slot::Entry slot;
    slot.objectFlags = 0x20000;
    const auto far = [&](const ModelBone& joint) {
        const auto spot = routingSlotTarget(box, slot, joint, routingRadius(cat));
        return std::hypot(static_cast<float>(spot->x - box.x), static_cast<float>(spot->y - box.y)) / 65536.0f;
    };
    const ModelBone north{0, 0.34f, 3.14159265f}, south{0, -0.34f, 0}, east{0.34f, 0, 1.57079633f};
    CHECK(std::fabs(far(north) - 0.34f) < 1e-3f);
    cat.personData[0x3A] = 19;
    cat.personData[0xBA] = 3;
    for (const auto& joint : {north, south, east}) {
        CHECK(std::fabs(far(joint) - 0.524f) < 1e-3f);
    }
    cat.personData[0xBA] = 1;
    CHECK(std::fabs(far(south) - 0.72f) < 1e-3f);
    cat.personData[0x3A] = 1;
    CHECK(std::fabs(far(south) - 0.41089f) < 1e-3f);
    slot.routingFlags = 1u << 29;
    CHECK(std::fabs(far(south) - 0.34f) < 1e-3f);
    slot.routingFlags = 1u << 28;
    CHECK(std::fabs(far(south) - 0.26911f) < 1e-3f);
}

// A bone slot's facing is the owner's turned by the bone. Snap only faces it with flag bit 12, as a
// fridge's slot (without it) shows: a route there still ends facing the fridge.
void boneSlotFacingTurnsWithTheBone() {
    ts2::sim::SimObject fridge;
    fridge.data[1] = 6;
    ts2::slot::Entry slot;
    slot.objectFlags = 0x20000;
    const ts2::sim::ModelBone back{0, -0.5f, -3.14159265f};  // turned half round
    CHECK(ts2::sim::boneSlotFacing(fridge, back) == 2);
    CHECK(!ts2::sim::routingSlotTarget(fridge, slot, back)->facing);
    slot.routingFlags = 0x1000;
    CHECK(ts2::sim::routingSlotTarget(fridge, slot, back)->facing == 2);
    CHECK(ts2::sim::boneSlotFacing(fridge, ts2::sim::ModelBone{0, 0, 1.5707963f}) == 4);
}

// A Sim in a container's slot (on a sofa) has its goals measured from where that slot holds it, as
// Snap would place it there. Out of it, they are measured from its own place.
void slotGoalsMeasureFromTheContainersSlot() {
    MemoryCodeSource code;
    ts2::slot::Entry seat;
    seat.type = ts2::slot::kContainerSlot;
    seat.y = -1;
    auto sofaType = definition("Sofa", 0);
    sofaType.fields[ts2::objd::field::kGuid1] = 0x4321;
    code.addObjectType(kObjectGroup, sofaType, {}, {seat});
    ts2::sim::World world;
    auto& sitter = world.create(kObjectGroup, definition("Me", 0));
    auto& sofa = world.create(kObjectGroup, sofaType);
    sofa.x = sofa.y = 5 * 65536 + 32768;  // 5.5
    sofa.data[1] = 2;
    sitter.x = sofa.x;
    sitter.y = sofa.y;
    sitter.data[2] = sofa.id;
    sitter.data[3] = 0;  // its first slot
    const auto base = ts2::sim::slotGoalBase(world, code, sitter);
    CHECK(base.x == 6 * 65536 + 32768 && base.y == 5 * 65536 + 32768 && base.id == sitter.id);
    sitter.data[2] = 0;
    CHECK(ts2::sim::slotGoalBase(world, code, sitter).x == sitter.x);
}

void snapPutsMeAtARoutingSlot() {
    MemoryCodeSource code;
    ts2::slot::Entry front;
    front.type = ts2::slot::kRoutingSlot;
    front.y = -1;
    front.routingFlags = (1u << 12) | (1u << 4);  // face the slot's way: facing 4 (bit 4)
    ts2::slot::Entry farLeft = front;
    farLeft.x = -9;
    auto chairType = definition("Chair", 0);
    chairType.fields[ts2::objd::field::kGuid1] = 0x1234;
    code.addObjectType(kObjectGroup, chairType, {front, farLeft});
    auto snap = [](std::uint8_t slot, std::uint8_t mode, std::uint8_t flags) {
        Instruction in = primitiveCall(0x002E, T, F);
        in.operands[0] = slot;
        in.operands[2] = mode;
        in.operands[4] = flags;
        return in;
    };
    code.add(kObjectGroup, 0x1000, bhav({snap(0, 3, 0)}));
    code.add(kObjectGroup, 0x1001, bhav({snap(0, 3, 0x10)}));
    code.add(kObjectGroup, 0x1002, bhav({snap(1, 3, 0)}));
    code.add(kObjectGroup, 0x1003, bhav({snap(2, 3, 0)}));
    code.add(kObjectGroup, 0x1004, bhav({snap(0, 2, 0)}));
    code.add(kObjectGroup, 0x1005, bhav({snap(0, 7, 0)}));
    code.add(kObjectGroup, 0x1006, bhav({snap(0, 4, 0)}));  // global slot 0
    code.add(kObjectGroup, 0x1007, bhav({snap(1, 4, 0)}));
    code.globals = {front};

    ts2::sim::World world;
    auto& me = world.create(kObjectGroup, definition("Me", 0));
    auto& chair = world.create(kObjectGroup, chairType);
    chair.x = chair.y = 5 * 65536 + 32768;  // 5.5
    chair.data[1] = 2;
    me.x = 6 * 65536 + 32768;
    me.y = 3 * 65536 + 32768;
    me.thread.stackObjectId = chair.id;
    world.takeFootprintChanges();
    Vm vm(code, {}, &world);

    me.data[2] = chair.id;  // sitting in it, as a seat sets it
    CHECK(vm.run(me, 0x1001).outcome == Outcome::True && me.y == 3 * 65536 + 32768);  // test only
    CHECK(me.data[2] == chair.id);
    CHECK(vm.run(me, 0x1000).outcome == Outcome::True);
    CHECK(me.x == 6 * 65536 + 32768 && me.y == 5 * 65536 + 32768 && me.data[1] == 6);
    CHECK(me.data[2] == 0);  // standing up out of it
    CHECK(me.tile && me.tile->x == 6 && me.tile->y == 5);
    CHECK((world.takeFootprintChanges() == std::set<std::int16_t>{me.id}));

    // Facing 0 turns the offset a quarter the other way.
    chair.data[1] = 0;
    CHECK(vm.run(me, 0x1000).outcome == Outcome::True);
    CHECK(me.x == 5 * 65536 + 32768 && me.y == 4 * 65536 + 32768 && me.data[1] == 4);

    // A covered wall across a slanting way refuses.
    me.x = 6 * 65536;
    me.y = 3 * 65536;
    ts2::sim::WallTiles walls;
    walls.add(0, 5, 4, 6, 4);
    world.setSnapWalls(walls);
    CHECK(vm.run(me, 0x1000).outcome == Outcome::False && me.y == 3 * 65536);

    // Off the lot: refused, data 0x34 = 4 (placement code 2, plus 2), as a car at the lot's edge finds.
    chair.data[1] = 2;
    chair.x = chair.y = 32768;
    CHECK(vm.run(me, 0x1002).outcome == Outcome::False && me.data[0x34] == 4);

    CHECK(vm.run(me, 0x1003).reason == "slot number out of range");
    // Mode 2: one tile in front of the stack object (facing 2 is towards higher x), my own facing kept.
    me.data[1] = 3;
    CHECK(vm.run(me, 0x1004).outcome == Outcome::True && me.x == 3 * 32768 && me.y == 32768 && me.data[1] == 3);
    CHECK(vm.run(me, 0x1005).reason == "invalid snapping mode");

    // Mode 4: a global slot of the stack object, counted the same way.
    chair.x = chair.y = 5 * 65536 + 32768;
    me.x = 6 * 65536 + 32768;
    me.y = 3 * 65536 + 32768;
    world.setWalls({});
    CHECK(vm.run(me, 0x1006).outcome == Outcome::True && me.x == 6 * 65536 + 32768 && me.y == 5 * 65536 + 32768);
    CHECK(vm.run(me, 0x1007).reason == "slot number out of range");
}

// Snap mode 1 puts me into the stack object's container slot 0 and keeps my facing. A routing slot
// whose container field (routingInt) is set does the same with that slot. The container-slot test
// refuses a slot that is missing or taken, and the container's OBJf entry 0x34 may refuse it.
void snapIntoTheStackObject() {
    MemoryCodeSource code;
    ts2::slot::Entry seat;
    seat.type = ts2::slot::kContainerSlot;
    seat.containerKind = 13;  // any height
    ts2::slot::Entry intoSeat;
    intoSeat.type = ts2::slot::kRoutingSlot;
    intoSeat.y = -1;
    intoSeat.routingInt = 1;
    ts2::slot::Entry pastTheSeats = intoSeat;
    pastTheSeats.routingInt = 5;
    auto sofaType = definition("Sofa", 0);
    sofaType.fields[ts2::objd::field::kGuid1] = 0x4321;
    code.addObjectType(kObjectGroup, sofaType, {intoSeat, pastTheSeats}, {seat, seat});
    Instruction into = primitiveCall(0x002E, T, F);
    into.operands[2] = 1;
    Instruction bySlot = primitiveCall(0x002E, T, F);
    bySlot.operands[2] = 3;
    code.add(kObjectGroup, 0x1000, bhav({into}));
    code.add(kObjectGroup, 0x1001, bhav({bySlot}));
    bySlot.operands[0] = 1;
    code.add(kObjectGroup, 0x1003, bhav({bySlot}));

    ts2::sim::World world;
    auto& me = world.create(kObjectGroup, definition("Me", 0));
    auto& sofa = world.create(kObjectGroup, sofaType);
    sofa.slots.assign(2, 0);
    sofa.x = sofa.y = 5 * 65536 + 32768;
    sofa.data[1] = 2;
    sofa.data[0x1C] = 1;
    me.x = 6 * 65536 + 32768;
    me.y = 5 * 65536 + 32768;
    me.data[1] = 5;
    me.data[4] = 1;  // the heights it may sit at
    me.thread.stackObjectId = sofa.id;
    Vm vm(code, {}, &world);
    CHECK(vm.run(me, 0x1000).outcome == Outcome::True);
    CHECK(sofa.slots[0] == me.id && me.data[2] == sofa.id && me.data[3] == 0);
    CHECK(me.x == sofa.x && me.y == sofa.y && me.data[1] == 5 && !me.tile);

    // The container field: into slot 1, not at the slot's spot.
    CHECK(vm.run(me, 0x1001).outcome == Outcome::True);
    CHECK(sofa.slots[0] == 0 && sofa.slots[1] == me.id && me.data[3] == 1 && me.x == sofa.x);
    CHECK(vm.run(me, 0x1003).reason == "container slot out of range");

    // A slot another object holds refuses, data 0x34 = 0x0C + 2.
    auto& cushion = world.create(kObjectGroup, definition("Cushion", 0));
    ts2::sim::takeOutOfSlot(world, me);
    sofa.slots[0] = cushion.id;
    CHECK(vm.run(me, 0x1000).outcome == Outcome::False && me.data[0x34] == 0x0E);
    sofa.slots[0] = 0;

    // OBJf entry 0x34 returning true refuses, with the code it leaves in the container's temp 0.
    code.add(kObjectGroup, 0x1002, bhav({expr(owner::kTemp, 0, op::kAssign, owner::kLiteral, 0x30, T, F)}));
    std::vector<ts2::objf::Function> functions(0x35);
    functions[0x34].action = 0x1002;
    code.addFunctions(kObjectGroup, functions);
    CHECK(vm.run(me, 0x1000).outcome == Outcome::False && sofa.slots[0] == 0 && me.data[0x34] == 0x32);
    CHECK(sofa.thread.temps[0] == 0x30);
}

// A bone slot (flag word 0x20000) sits at the bone named by its entry of the "Model - Bones" string
// table (the first name before a comma), turned with the object. Its facing is the object's less the
// bone's turn in 45-degree steps. The numbers are an armchair's in the game, where a Sim snapped to
// its slot 5 stands exactly there.
void snapUsesTheSlotsBone() {
    MemoryCodeSource code;
    ts2::slot::Entry nw;
    nw.type = ts2::slot::kRoutingSlot;
    nw.routingFlags = 1u << 12;
    nw.objectFlags = 0x20000;
    nw.bone = 1;
    auto chairType = definition("Armchair", 0);
    chairType.fields[ts2::objd::field::kGuid1] = 0x1234;
    code.addObjectType(kObjectGroup, chairType, {nw});
    code.addStrings(kObjectGroup, 0x90, {"route_0_N", "route_0_NW,route_0_W"});
    Instruction snap = primitiveCall(0x002E, T, F);
    snap.operands[2] = 3;
    code.add(kObjectGroup, 0x1000, bhav({snap}));

    ts2::sim::World world;
    auto& me = world.create(kObjectGroup, definition("Me", 0));
    auto& chair = world.create(kObjectGroup, chairType);
    chair.x = 360448;  // 5.5
    chair.y = 1540096; // 23.5
    chair.level = me.level = 2;
    chair.data[1] = 2;
    me.x = chair.x;
    me.y = chair.y;
    me.thread.stackObjectId = chair.id;
    Vm vm(code, {}, &world);
    CHECK(vm.run(me, 0x1000).outcome == Outcome::Unsupported);  // no model to find the bone in
    world.setModelBones([&](std::int16_t object, const std::string& bone) -> std::optional<ts2::sim::ModelBone> {
        if (object != chair.id || bone != "route_0_nw") return std::nullopt;
        return ts2::sim::ModelBone{-0.378f, 0.68f, -2.35619449f};  // -135 degrees
    });
    CHECK(vm.run(me, 0x1000).outcome == Outcome::True);
    CHECK(me.x == 405012 && me.y == 1515323 && me.data[1] == 5);
    world.setModelBones([](std::int16_t, const std::string&) -> std::optional<ts2::sim::ModelBone> { return std::nullopt; });
    CHECK(vm.run(me, 0x1000).outcome == Outcome::True);
    CHECK(me.x == chair.x && me.y == chair.y && me.data[1] == 0);
}

// Leaves split along item edges down to an eighth of a tile. Floor walks, walls block, joints cost,
// and a doorway's solid square overrides a wall.
void routeGridSplitsAndPasses() {
    using namespace ts2::sim;
    RouteGrid grid(2, 2);
    CHECK(grid.cells().front().size == 2);
    RouteItem floor{{0, 0, 2, 2}, 1, 0, RouteItemKind::Floor, true, 0};
    grid.add(floor);
    CHECK(grid.cells().size() == 1);  // covers the root whole: no split
    RouteItem wall{{0.925f, 0, 1.075f, 1}, kBlockedCost, 15, RouteItemKind::Wall, false, 0};
    grid.add(wall);
    const auto& onWall = grid.cells()[static_cast<std::size_t>(grid.leafAt(1.0f, 0.5f))];
    CHECK(onWall.size == RouteGrid::kFinestSize);
    CHECK(onWall.items.size() == 2);
    CHECK(!grid.passage(onWall).walkable());
    const auto& open = grid.cells()[static_cast<std::size_t>(grid.leafAt(0.25f, 1.5f))];
    CHECK(open.size == 1);  // far from the wall the leaves stay large
    CHECK(grid.passage(open).walkable() && grid.passage(open).cost == 1);
    CHECK(grid.leafAt(-1, 0) == -1);
    CHECK(grid.leafAt(std::nanf(""), 0.5f) == -1 && grid.leafAt(0.5f, std::nanf("")) == -1);
    CHECK(RouteGrid::accepts(floor) && !RouteGrid::accepts({{1, 0, 0, 1}}) &&
          !RouteGrid::accepts({{0, 0, std::numeric_limits<float>::infinity(), 1}}) &&
          !RouteGrid::accepts({{0, 0, 1, 1}, std::nanf("")}));

    RouteGrid bare(1, 1);
    bare.add({{0, 0, 0.5f, 0.5f}, 12, 0, RouteItemKind::WallJoint, false, 0});
    CHECK(bare.passage(bare.cells()[static_cast<std::size_t>(bare.leafAt(0.1f, 0.1f))]).type == kNoFloorType);
    bare.add({{0, 0, 1, 1}, 1, 0, RouteItemKind::Floor, true, 0});
    const auto joint = bare.passage(bare.cells()[static_cast<std::size_t>(bare.leafAt(0.1f, 0.1f))]);
    CHECK(joint.walkable() && joint.cost == 12);
    bare.add({{0, 0, 0.5f, 0.5f}, kBlockedCost, 15, RouteItemKind::Wall, false, 0});
    CHECK(!bare.passage(bare.cells()[static_cast<std::size_t>(bare.leafAt(0.1f, 0.1f))]).walkable());
    bare.add({{0, 0, 0.5f, 0.5f}, 1, 0, RouteItemKind::Solid, false, 0});
    CHECK(bare.passage(bare.cells()[static_cast<std::size_t>(bare.leafAt(0.1f, 0.1f))]).walkable());
}

// A walk planned as the game plans it: an adult woman's 4-tile walk with straight start and stop
// clips (the start mirrored), checked against the game's own segments and speed curve for it.
void walksArePlannedAsTheGamePlansThem() {
    using ts2::sim::LocoClip;
    const LocoClip goShort{"a-turnAndGoShort-alt-0", 750, 0.347207f, 0.5f, 0.246718f, 0.000462943f, 0};
    const LocoClip go{"a-turnAndGo-alt-0", 750, 0.853361f, 0.5f, 0.699262f, 0.00113781f, 0};
    const LocoClip stopShort{"a-turnAndStopShort-alt-0", 491, 0.156264f, 0.5f, 0.244213f, 0.000318256f, 0};
    const LocoClip stop{"a-turnAndStop-alt-0", 491, 0.337463f, 0.5f, 0.712212f, 0.000687298f, 0};
    const LocoClip walkShort{"a-female-walkShort-alt0-normal", 691, 0.663381f, 0, 0.269277f, 0.000960031f, 0};
    const LocoClip walk{"a-female-walk-alt0-normal", 725, 1.45818f, 0, 0.611771f, 0.00201128f, 0};
    ts2::sim::WalkPlanInput in;
    in.length = 4.00007f;
    in.start = ts2::sim::LocoPair{goShort, go, true};
    in.stop = ts2::sim::LocoPair{stopShort, stop, false};
    in.loops = {{ts2::sim::LocoPair{walkShort, walk, false}, 1}};
    in.speed = ts2::sim::walkSpeed(walk.speed, in.length);
    in.topLoopSpeed = walk.speed;
    in.topStraightSpeed = go.speed;
    const auto plan = ts2::sim::planWalk(in);
    const auto near = [](float a, float b, float tolerance) { return std::fabs(a - b) <= tolerance; };
    CHECK(plan.segments.size() == 3);
    const auto& startPart = plan.segments[0];
    const auto& loop = plan.segments[1];
    const auto& stopPart = plan.segments[2];
    CHECK(near(startPart.end, 0.64844f, 2e-4f) && near(startPart.blend, 0.2f, 1e-6f));
    CHECK(near(loop.start, 0.59908f, 2e-4f) && near(loop.end, 3.7531f, 2e-4f));
    CHECK(near(loop.strideStart, 1.23605f, 2e-4f) && near(loop.originStart, 0.64844f, 2e-4f) && near(loop.originEnd, 3.12054f, 3e-4f));
    CHECK(near(stopPart.start, 3.73856f, 2e-4f) && near(stopPart.end, 4.00007f, 1e-5f));
    // The game's curve: the start at 1.14 tiles a second for 569.9 ms, up from 1.75 to 2.01 over
    // 821.7 ms, a 5 ms hold, down again, and the stop at 0.69 for 380.5 ms.
    CHECK(plan.speed.size() == 5);
    if (plan.speed.size() == 5) {
        CHECK(near(plan.speed[0].from, 0.00113781f, 1e-7f) && near(plan.speed[0].ms, 569.9f, 0.5f));
        CHECK(near(plan.speed[1].from, 0.0017492f, 2e-6f) && near(plan.speed[1].to, 0.00201128f, 1e-7f) && near(plan.speed[1].ms, 821.7f, 1.0f));
        CHECK(near(plan.speed[2].ms, 5.0f, 0.2f));
        CHECK(near(plan.speed[4].from, 0.000687298f, 1e-7f) && near(plan.speed[4].ms, 380.5f, 0.5f));
    }
    // The walk covers its length (and stops there), and the loop's phase where the start ends is
    // the start clip's own end phase, mirrored (the other foot).
    CHECK(near(ts2::sim::walkedAt(plan, ts2::sim::walkMs(plan)), 4.00007f, 1e-4f));
    std::vector<ts2::sim::WalkPose> poses;
    ts2::sim::walkPoses(plan, 0.64844f, poses);
    float total = 0, loopPhase = -1;
    for (const auto& p : poses) {
        total += p.weight;
        if (p.clip == &loop.clips.clip || p.clip == &*loop.clips.alt) {
            loopPhase = p.phase;
        }
    }
    CHECK(near(total, 1, 1e-5f) && loopPhase >= 0 && std::min(loopPhase, 1 - loopPhase) < 1e-4f);
    // Halfway through the start only the start's clips show, mixed to travel its distance.
    ts2::sim::walkPoses(plan, 0.3f, poses);
    CHECK(poses.size() == 2 && poses[0].mirrored && near(poses[0].phase, 0.3f / 0.64844f, 1e-4f));
    // At the walk's end the stop eases out to half its weight, as the game weighs a walk's clips.
    ts2::sim::walkPoses(plan, plan.length, poses, false);
    total = 0;
    for (const auto& p : poses) {
        total += p.weight;
    }
    CHECK(near(total, 0.5f, 1e-4f));
    // The walk's weight: half at its start, full half a fade in, falling from half a fade before
    // its end to the least weight half a fade after it.
    const float walkTime = ts2::sim::walkMs(plan);
    CHECK(near(ts2::sim::walkFadeOutMs(plan), walkTime - 116.665f, 0.01f));
    CHECK(near(ts2::sim::walkWeight(plan, 0), 0.5005f, 1e-3f) && near(ts2::sim::walkWeight(plan, 200), 1, 1e-6f));
    CHECK(near(ts2::sim::walkWeight(plan, walkTime), 0.5005f, 1e-3f) && near(ts2::sim::walkWeight(plan, walkTime + 117), 0.001f, 1e-6f));
    // A walk shorter than a fade weighs fully from its start and fades out after its end.
    ts2::sim::WalkPlan brief;
    brief.speed.push_back({0.001f, 0.001f, 100});
    CHECK(near(ts2::sim::walkFadeOutMs(brief), 100, 1e-4f) && near(ts2::sim::walkWeight(brief, 0), 1, 1e-6f));
    // The walk pose that settles an interrupted walk fades in and out over its 186 ms play, cut to fit.
    CHECK(near(ts2::sim::settleWalkPoseFadeMs(), 92.99f, 0.01f));
    // A teen boy's walk with two styles of walk loop (person data 0x70 and 0x71 at 42 and 57) and
    // the teens' size 0.94, which shortens the loop but not the start and stop, checked against
    // the game's own plan of the same 3.19-tile walk: start 0.77907, stride 1.40202, stop 0.31078.
    {
        const LocoClip tShort0{"t-male-walkShort-alt0-normal", 800, 0.721145f, 0, 0.316090f, 0.000901432f, 0};
        const LocoClip tLong0{"t-male-walk-alt0-normal", 800, 1.484713f, 0, 0.664439f, 0.001855891f, 0};
        const LocoClip tShort1{"t-male-walkShort-alt1-normal", 800, 0.865374f, 0, 0.383234f, 0.001081718f, 0};
        const LocoClip tLong1{"t-male-walk-alt1-normal", 800, 1.781655f, 0, 0.803798f, 0.002227069f, 0};
        auto teen = in;
        teen.length = 3.19288f;
        teen.start->mirrored = false;
        // Its loop counts 3 half cycles, so it ends on the other foot: the game picks the straight
        // stop again for that foot, mirrored.
        teen.stopOtherFoot = ts2::sim::turnClipsForFoot({stopShort, stop}, 0, 0);
        teen.loops = {{{tShort0, tLong0, false}, 0.42f}, {{tShort1, tLong1, false}, 0.57f}};
        teen.speed = ts2::sim::walkSpeed(0.42f / 0.99f * tLong0.speed + 0.57f / 0.99f * tLong1.speed, teen.length);
        teen.topLoopSpeed = tLong0.speed;
        teen.scale = 0.94f;
        const auto t = ts2::sim::planWalk(teen);
        CHECK(t.segments.size() == 4);
        if (t.segments.size() == 4) {
            CHECK(near(t.segments[0].end, 0.77907f, 2e-5f));
            CHECK(t.segments[1].kind == ts2::sim::WalkSegment::Kind::Loop && t.segments[2].kind == ts2::sim::WalkSegment::Kind::Loop);
            CHECK(near(t.segments[1].weight, 0.42424f, 1e-5f) && near(t.segments[2].weight, 0.57576f, 1e-5f));
            CHECK(near(t.segments[1].strideStart, 1.40202f, 2e-5f) && t.segments[2].strideStart == t.segments[1].strideStart);
            CHECK(near(t.segments[3].end - t.segments[3].start, 0.31078f, 2e-5f) && t.segments[3].clips.mirrored);
        }
        // Both styles show in the loop, by their shares.
        ts2::sim::walkPoses(t, 1.5f, poses);
        float style1 = 0;
        for (const auto& p : poses) {
            if (p.clip->name.find("alt1") != std::string::npos) {
                style1 += p.weight;
            }
        }
        CHECK(near(style1, 0.57576f, 1e-4f));
        // Stopped soon, both styles' loop parts end together and the stop follows.
        auto stopped = t;
        CHECK(ts2::sim::stopSoon(stopped, 1000, teen.stop, 0.94f, teen.topLoopSpeed) == ts2::sim::StopSoon::Soon);
        CHECK(stopped.segments.size() == 4 && stopped.segments.back().kind == ts2::sim::WalkSegment::Kind::Stop);
        if (stopped.segments.size() == 4) {
            CHECK(stopped.segments[1].end == stopped.segments[2].end && stopped.segments[1].end > stopped.segments[3].start);
        }
    }
    // Broken clip values (not numbers, infinite, negative, huge) neither hang the planner nor give
    // a walk that isn't finite.
    const float odd[] = {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), -1.0f, 0.0f, 1e30f, 1e-30f};
    std::mt19937 random(7);
    std::uniform_int_distribution<int> pick(0, 5);
    for (int i = 0; i < 300; ++i) {
        auto broken = in;
        for (float* f : {&broken.length, &broken.start->clip.travel, &broken.stop->alt->match, &broken.loops[0].clips.clip.travel,
                         &broken.loops[0].clips.alt->speed, &broken.loops[0].share, &broken.speed, &broken.topStraightSpeed}) {
            if (pick(random) < 2) {
                *f = odd[pick(random)];
            }
        }
        const auto p = ts2::sim::planWalk(broken);
        const float ms = ts2::sim::walkMs(p);
        const float walked = ts2::sim::walkedAt(p, std::isfinite(ms) ? ms : 0.0f);
        ts2::sim::walkPoses(p, walked, poses);
        CHECK(std::isfinite(walked) && walked >= 0);
        for (const auto& pose : poses) {
            CHECK(std::isfinite(pose.weight) && std::isfinite(pose.phase));
        }
    }
}

void walksGoOnFromStairsAndIntoThem() {
    using ts2::sim::LocoClip;
    using ts2::sim::LocoPair;
    const LocoClip walkShort{"a-female-walkShort-alt0-normal", 691, 0.663381f, 0, 0.269277f, 0.000960031f, 0};
    const LocoClip walk0{"a-female-walk-alt0-normal", 725, 1.458178f, 0, 0.611771f, 0.00201128f, 0};
    const LocoClip walk1{"a-female-walk-alt1-normal", 725, 1.553f, 0, 0.670897f, 0.00214207f, 0};
    const LocoClip goShort{"a-turnAndGoShort-alt-0", 750, 0.347207f, 0.5f, 0.246718f, 0.000462943f, 0};
    const LocoClip go{"a-turnAndGo-alt-0", 750, 0.853361f, 0.5f, 0.699262f, 0.001137814f, 0};
    const LocoClip stopShort{"a-turnAndStopShort-alt-0", 491, 0.156264f, 0.5f, 0.244213f, 0.000318256f, 0};
    const LocoClip stop{"a-turnAndStop-alt-0", 491, 0.337463f, 0.5f, 0.712212f, 0.000687298f, 0};
    const auto near = [](float a, float b, float tolerance) { return std::fabs(a - b) <= tolerance; };
    const float loopSpeed = 0.75f * walk0.speed + 0.25f * walk1.speed;
    constexpr float kStairSpeed = 0.0014f;
    const auto input = [&](float length) {
        ts2::sim::WalkPlanInput in;
        in.length = length;
        in.loops = {{LocoPair{walkShort, walk0, false}, 0.75f}, {LocoPair{walkShort, walk1, false}, 0.25f}};
        in.topLoopSpeed = walk0.speed;
        in.topStraightSpeed = go.speed;
        return in;
    };
    auto on = input(2.40043f);
    auto speeds = ts2::sim::walkThroughSpeeds(loopSpeed, on.length, kStairSpeed, std::nullopt);
    on.goesOn = ts2::sim::WalkThrough{1.0f / 6, speeds.start};
    on.speed = speeds.walk;
    on.start = LocoPair{goShort, go, false};
    on.stop = LocoPair{stopShort, stop, false};
    on.stopOtherFoot = LocoPair{stopShort, stop, true};
    auto plan = ts2::sim::planWalk(on);
    CHECK(plan.segments.size() == 3 && plan.fadeOutMs == ts2::sim::kWalkFadeMs && plan.endFoot == 0.0f);
    if (plan.segments.size() == 3) {
        const auto& loop = plan.segments[0];
        CHECK(loop.kind == ts2::sim::WalkSegment::Kind::Loop && loop.start == 0 && near(loop.end, 2.2423f, 2e-5f));
        CHECK(near(loop.strideStart, 1.3065f, 2e-5f) && near(loop.strideEnd, 0.66338f, 2e-5f));
        CHECK(near(loop.originStart, -0.21775f, 2e-5f) && near(loop.originEnd, 1.57108f, 2e-5f));
        CHECK(near(plan.segments[2].start, 2.23446f, 2e-5f));
    }
    CHECK(near(ts2::sim::speedAt(plan, 0), kStairSpeed, 1e-7f));
    std::vector<ts2::sim::WalkPose> poses;
    ts2::sim::walkPoses(plan, 0, poses);
    CHECK(!poses.empty() && near(poses.front().phase, 1.0f / 6, 1e-4f));

    auto into = input(1.26683f);
    speeds = ts2::sim::walkThroughSpeeds(loopSpeed, into.length, std::nullopt, kStairSpeed);
    into.goesInto = ts2::sim::WalkThrough{1.0f / 6, speeds.end};
    into.speed = speeds.walk;
    into.start = LocoPair{goShort, go, false};
    into.stop = LocoPair{stopShort, stop, false};
    plan = ts2::sim::planWalk(into);
    CHECK(plan.segments.size() == 3 && plan.fadeOutMs == ts2::sim::kWalkIntoFadeMs && near(plan.endFoot, 1.0f / 6, 1e-5f));
    if (plan.segments.size() == 3) {
        const auto& loop = plan.segments[1];
        CHECK(near(plan.segments[0].end, 0.61638f, 2e-5f) && near(loop.start, 0.5699f, 2e-5f) && near(loop.end, 1.26683f, 1e-5f));
        CHECK(near(loop.strideStart, 1.16304f, 2e-5f) && near(loop.strideEnd, 0.66338f, 2e-5f) && near(loop.originEnd, 1.15626f, 2e-5f));
    }
    CHECK(!plan.speed.empty() && near(plan.speed.back().to, kStairSpeed, 1e-7f) && near(plan.speed.back().ms, 242.92f, 0.01f));
    const float ms = ts2::sim::walkMs(plan);
    CHECK(near(ts2::sim::walkedAt(plan, ms), into.length, 1e-3f) && near(ts2::sim::walkFadeOutMs(plan), ms - 70, 0.01f));

    const auto brief = ts2::sim::walkThroughSpeeds(loopSpeed, 0.05f, kStairSpeed, kStairSpeed);
    CHECK(brief.start > 0 && brief.start < kStairSpeed && brief.start == brief.end && brief.walk >= brief.start);
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const auto broken = ts2::sim::walkThroughSpeeds(nan, nan, nan, nan);
    CHECK(std::isfinite(broken.start) && std::isfinite(broken.walk) && std::isfinite(broken.end));
    on.goesOn = ts2::sim::WalkThrough{nan, nan};
    on.goesInto = ts2::sim::WalkThrough{5.0f, 1e30f};
    CHECK(std::isfinite(ts2::sim::walkMs(ts2::sim::planWalk(on))));
}

void walksBegunSoonStartByTheLastWalk() {
    using ts2::sim::walkStart;
    const double fadeOut = 10000, playEnd = 10117;
    // Within 140 ms of the fade-out start: 70 ms after it, which can be before now.
    auto s = walkStart(10005, fadeOut, playEnd, false, false);
    CHECK(s.ms == 10070 && s.carriesFoot);
    s = walkStart(10100, fadeOut, playEnd, false, false);
    CHECK(s.ms == 10070 && s.carriesFoot);
    // Past that window but within 140 ms of the play end: now, or 70 ms before the end still ahead.
    s = walkStart(10200, fadeOut - 100, playEnd, false, false);
    CHECK(s.ms == 10200 && s.carriesFoot);
    s = walkStart(10000, fadeOut - 200, playEnd, false, false);
    CHECK(s.ms == 10047 && s.carriesFoot);
    s = walkStart(10300, fadeOut, playEnd, false, false);
    CHECK(s.ms == 10300 && !s.carriesFoot);
    // A short walk skips the first window and uses 40 ms for the second.
    s = walkStart(10005, fadeOut, playEnd, true, false);
    CHECK(s.ms == 10005 && !s.carriesFoot);
    s = walkStart(10090, fadeOut, playEnd, true, false);
    CHECK(s.ms == 10097 && s.carriesFoot);
    s = walkStart(10005, fadeOut, std::numeric_limits<double>::quiet_NaN(), false, false);
    CHECK(s.ms == 10005 && !s.carriesFoot);
    for (const bool shortWalk : {false, true}) {
        s = walkStart(10005, fadeOut, playEnd, shortWalk, true);
        CHECK(s.ms == playEnd && s.carriesFoot);
        s = walkStart(10200, fadeOut, playEnd, shortWalk, true);
        CHECK(s.ms == 10200 && s.carriesFoot);
    }
    using P = std::vector<std::pair<float, float>>;
    const auto isShort = [](const P& points, float endFacing = 0, bool hasSteps = true) {
        return ts2::sim::routeShape(points, 0, endFacing, hasSteps).straight;
    };
    CHECK(isShort(P{{1.0f, 1.0f}, {1.4f, 1.0f}}));
    CHECK(isShort(P{{1.0f, 1.0f}, {1.3f, 1.0f}, {1.3f, 1.3f}}));
    CHECK(!isShort(P{{1.0f, 1.0f}, {1.6f, 1.0f}}));
    CHECK(!isShort(P{{1.0f, 1.0f}, {1.4f, 1.0f}, {1.4f, 1.4f}}));
    CHECK(!isShort(P{{1.0f, 1.0f}, {1.0f, 1.0f}}) && !isShort(P{{1.0f, 1.0f}}));
    const P quarter{{1.0f, 1.0f}, {1.2f, 1.0f}};
    CHECK(isShort(quarter) && !isShort(quarter, 0, false) && !isShort(quarter, 1.5707963f));
}

// A turning stop takes the clips turning that way on that foot, else the other foot's turning the
// other way, mirrored. A straight stop has no other-foot clips, so it is mirrored for the other foot.
void turnClipsArePickedByFoot() {
    using ts2::sim::LocoClip;
    constexpr float kEighth = 0.785398f;
    const LocoClip plainShort{"a-turnAndStopShort-alt-45", 550, 0.109717f, 0.5f, 0.244212f, 0.000199486f, -kEighth};
    const LocoClip plain{"a-turnAndStop-alt-45", 550, 0.285327f, 0.5f, 0.712212f, 0.000518776f, -kEighth};
    const LocoClip otherShort{"a-turnAndStopShortR-alt-45", 316, 0.181322f, 0, 0.248811f, 0.000573802f, -kEighth};
    const LocoClip other{"a-turnAndStopR-alt-45", 316, 0.422061f, 0, 0.751949f, 0.001335635f, -kEighth};
    const std::vector<LocoClip> clips{other, plain, otherShort, plainShort};
    const auto is = [](const std::optional<ts2::sim::LocoPair>& p, const LocoClip& a, const LocoClip& b, bool mirrored) {
        return p && p->clip.name == a.name && p->alt && p->alt->name == b.name && p->mirrored == mirrored;
    };
    CHECK(is(ts2::sim::turnClipsForFoot(clips, -kEighth, 0.5f), plainShort, plain, false));
    CHECK(is(ts2::sim::turnClipsForFoot(clips, -kEighth, 0), otherShort, other, false));
    CHECK(is(ts2::sim::turnClipsForFoot(clips, kEighth, 0), plainShort, plain, true));
    CHECK(is(ts2::sim::turnClipsForFoot(clips, kEighth, 0.5f), otherShort, other, true));
    CHECK(!ts2::sim::turnClipsForFoot(clips, 2 * kEighth, 0.5f) && !ts2::sim::turnClipsForFoot({}, 0, 0));
    const LocoClip straightShort{"a-turnAndStopShort-alt-0", 491, 0.156264f, 0.5f, 0.244213f, 0.000318256f, 0};
    const LocoClip straight{"a-turnAndStop-alt-0", 491, 0.337463f, 0.5f, 0.712212f, 0.000687298f, 0};
    CHECK(is(ts2::sim::turnClipsForFoot({straight, straightShort}, 0, 0.5f), straightShort, straight, false));
    CHECK(is(ts2::sim::turnClipsForFoot({straight, straightShort}, 0, 0), straightShort, straight, true));
}

// A walk told to stop soon, as an interrupted route stops it: the loop runs on to the next half of
// its cycle, then the straight stop plays on the foot that comes down next, its travel mixed to
// match the loop and shortened by the Sim's size, while the speed holds and then slows to the
// stop's own. A start plays to its end first. A walk already stopping goes on as planned.
void walksToldToStopSoonStopAtTheNextFoot() {
    using ts2::sim::LocoClip;
    using ts2::sim::StopSoon;
    using Kind = ts2::sim::WalkSegment::Kind;
    const LocoClip goShort{"a-turnAndGoShort-alt-0", 750, 0.347207f, 0.5f, 0.246718f, 0.000462943f, 0};
    const LocoClip go{"a-turnAndGo-alt-0", 750, 0.853361f, 0.5f, 0.699262f, 0.00113781f, 0};
    const LocoClip stopShort{"a-turnAndStopShort-alt-0", 491, 0.156264f, 0.5f, 0.244213f, 0.000318256f, 0};
    const LocoClip stop{"a-turnAndStop-alt-0", 491, 0.337463f, 0.5f, 0.712212f, 0.000687298f, 0};
    const LocoClip walkShort{"a-female-walkShort-alt0-normal", 691, 0.663381f, 0, 0.269277f, 0.000960031f, 0};
    const LocoClip walk{"a-female-walk-alt0-normal", 725, 1.45818f, 0, 0.611771f, 0.00201128f, 0};
    const ts2::sim::LocoPair straight{stopShort, stop, false};
    ts2::sim::WalkPlanInput in;
    in.length = 10;
    in.start = ts2::sim::LocoPair{goShort, go, false};
    in.stop = straight;
    in.loops = {{ts2::sim::LocoPair{walkShort, walk, false}, 1}};
    in.speed = ts2::sim::walkSpeed(walk.speed, in.length);
    in.topLoopSpeed = walk.speed;
    in.topStraightSpeed = go.speed;
    const auto planned = ts2::sim::planWalk(in);
    const auto near = [](float a, float b, float tolerance) { return std::fabs(a - b) <= tolerance; };
    const float scale = 0.94f;
    // In the loop, at each foot.
    for (const float ms : {2000.0f, 2150.0f, 2300.0f, 2450.0f}) {
        auto plan = planned;
        const float x0 = ts2::sim::walkedAt(plan, ms), speed = ts2::sim::speedAt(plan, ms);
        const auto& loop = plan.segments[1];
        const float cycles = (x0 - loop.originStart) / loop.strideStart, phase = cycles - std::floor(cycles);
        CHECK(ts2::sim::stopSoon(plan, ms, straight, scale, walk.speed) == StopSoon::Soon);
        CHECK(plan.segments.size() == 3 && plan.segments[2].kind == Kind::Stop);
        if (plan.segments.size() != 3) {
            continue;
        }
        const float from = x0 + ((phase < 0.5f ? 0.5f : 1.0f) - phase) * loop.strideStart;
        const auto& s = plan.segments[2];
        CHECK(near(s.start, from, 1e-4f) && near(plan.segments[1].end, from + 0.05f * loop.strideStart, 1e-4f));
        // The second half of the cycle comes down on the other foot: the stop is mirrored.
        CHECK(s.clips.mirrored == (phase > 0.5f) && s.blend == 0);
        const float share = std::clamp((walk.travel - loop.strideStart) / (walk.travel - walkShort.travel), 0.0f, 1.0f);
        const float match = share * walkShort.match + (1 - share) * walk.match;
        const float w = std::clamp((stop.match - match) / (stop.match - stopShort.match), 0.0f, 1.0f);
        const float travel = w * stopShort.travel + (1 - w) * stop.travel;
        CHECK(near(s.end - s.start, travel * scale, 1e-4f) && near(s.strideStart, travel * scale, 1e-5f) && near(plan.length, s.end, 1e-6f));
        // The speed goes on from where it was, and the walk ends at the stop's own speed, scaled
        // as the walk's.
        CHECK(near(ts2::sim::walkedAt(plan, ms), x0, 2e-3f) && near(ts2::sim::speedAt(plan, ms), speed, 2e-4f));
        CHECK(!plan.speed.empty() && near(plan.speed.back().to, stop.speed * speed / walk.speed, 1e-7f));
        CHECK(near(ts2::sim::walkedAt(plan, ts2::sim::walkMs(plan)), plan.length, 1e-3f));
    }
    // In the start: it plays to its end, then the stop at its own speed.
    {
        auto plan = planned;
        CHECK(ts2::sim::stopSoon(plan, 200, straight, 1, walk.speed) == StopSoon::Soon);
        CHECK(plan.segments.size() == 2 && plan.segments[0].kind == Kind::Start && plan.segments[1].kind == Kind::Stop);
        if (plan.segments.size() == 2) {
            CHECK(near(plan.segments[1].start, planned.segments[0].end, 1e-6f));
        }
    }
    // Already stopping, or not moving at all.
    {
        auto plan = planned;
        const float ms = ts2::sim::walkMs(plan) - 50;
        CHECK(ts2::sim::stopSoon(plan, ms, straight, 1, walk.speed) == StopSoon::AsPlanned && plan.segments.size() == 3 && plan.length == planned.length);
        CHECK(ts2::sim::stopSoon(plan, ts2::sim::walkMs(plan) + 100, straight, 1, walk.speed) == StopSoon::Now);
    }
    // No stop clip for the foot: the planned stop is dropped and the loop plays on.
    {
        auto plan = planned;
        auto odd = straight;
        odd.clip.loopPhase = odd.alt->loopPhase = 0.25f;
        CHECK(ts2::sim::stopSoon(plan, 2000, odd, 1, walk.speed) == StopSoon::Soon && plan.segments.size() == 2 && plan.length == planned.length);
    }
    // Broken clip values and times give a walk that is finite.
    const float odd[] = {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), -1.0f, 0.0f, 1e30f, 1e-30f};
    std::mt19937 random(11);
    std::uniform_int_distribution<int> pick(0, 5);
    for (int i = 0; i < 300; ++i) {
        auto plan = planned;
        auto broken = straight;
        float ms = 2000, size = scale, top = walk.speed;
        for (float* f : {&broken.clip.travel, &broken.clip.loopPhase, &broken.alt->match, &broken.alt->speed, &ms, &size, &top}) {
            if (pick(random) < 2) {
                *f = odd[pick(random)];
            }
        }
        ts2::sim::stopSoon(plan, ms, broken, size, top);
        CHECK(std::isfinite(plan.length) && std::isfinite(ts2::sim::walkMs(plan)) && std::isfinite(ts2::sim::walkedAt(plan, 3000)));
    }
}

// Short straight moves that keep the facing are steps, matching the game's clips, mixes, weights
// and speed.
void stepsArePlannedAsTheGamePlansThem() {
    using ts2::sim::LocoClip;
    const std::map<std::string, LocoClip> clips = {
        {"a-stepShort-0", {"a-stepShort-0", 691, 0.303956f, 0, 0, 0.000439878f, 0}},
        {"a-step-0", {"a-step-0", 1216, 0.607912f, 0, 0, 0.000499928f, 0}},
        {"a-stepShort-45", {"a-stepShort-45", 1158, 0.339095f, 0, 0, 0.000292828f, -0.785398f}},
        {"a-step-45", {"a-step-45", 1158, 0.645294f, 0, 0, 0.000557248f, -0.785398f}},
        {"a-stepInPlace", {"a-stepInPlace", 691, -1.6e-5f, 0, 0, 0, 0}},
        {"c-stepShort-180", {"c-stepShort-180", 1216, 0.242395f, 0, 0, 0.000199338f, -3.14159f}},
        {"c-step-180", {"c-step-180", 1216, 0.483944f, 0, 0, 0.000397981f, -3.14159f}},
        {"c-stepShort-135", {"c-stepShort-135", 1158, 0.196793f, 0, 0, 0.000169943f, -2.35619f}},
        {"c-step-135", {"c-step-135", 1158, 0.409987f, 0, 0, 0.000354047f, -2.35619f}},
    };
    const auto clipAt = [&](std::int16_t stage) {
        return [&clips, stage](float angle) -> std::optional<ts2::sim::StepClip> {
            const auto names = ts2::sim::stepClips(angle, stage);
            if (!names || !clips.count(names->shortOne) || !clips.count(names->full)) {
                return std::nullopt;
            }
            return ts2::sim::StepClip{{clips.at(names->shortOne), clips.at(names->full), names->mirrored}, names->turn};
        };
    };
    const auto near = [](float a, float b, float tolerance) { return std::fabs(a - b) <= tolerance; };
    const auto inPlace = std::optional<LocoClip>(clips.at("a-stepInPlace"));
    CHECK(ts2::sim::takesStep(0.3f, 0.3f, 0.005f) && !ts2::sim::takesStep(1.0f, 1.0f, 0) && !ts2::sim::takesStep(0.5f, 0.45f, 0) &&
          !ts2::sim::takesStep(0.5f, 0.5f, 0.02f));
    // A teen's step forward: the short and full steps mixed 0.95 / 0.05, at 0.62 tiles a second.
    const auto ahead = ts2::sim::planStep(0.3f, 0, 0.94f, clipAt(17), inPlace);
    CHECK(ahead && ahead->keepsFacing && ahead->segments.size() == 1 && ahead->speed.size() == 1);
    std::vector<ts2::sim::WalkPose> poses;
    if (ahead && !ahead->speed.empty()) {
        CHECK(near(ahead->speed[0].from, 0.00062003f, 2e-7f));
        ts2::sim::walkPoses(*ahead, 0.15f, poses);
        CHECK(poses.size() == 2 && near(poses[0].weight, 0.95f, 2e-3f) && near(poses[0].phase, 0.5f, 1e-5f));
    }
    // 36.9 degrees to either side: the straight step 0.181 and the 45-degree one 0.819, both mirrored
    // on the positive side.
    for (const float side : {1.0f, -1.0f}) {
        const auto diagonal = ts2::sim::planStep(0.5f, side * 0.643501f, 1, clipAt(27), inPlace);
        CHECK(diagonal && diagonal->segments.size() == 2);
        if (diagonal && diagonal->segments.size() == 2) {
            const auto& straight = diagonal->segments[0];
            const auto& angled = diagonal->segments[1];
            CHECK(near(straight.weight, 0.18068f, 1e-4f) && near(angled.weight, 0.81932f, 1e-4f));
            CHECK(straight.clips.mirrored == (side > 0) && angled.clips.mirrored == (side > 0));
            CHECK(angled.clips.alt && angled.clips.alt->name == "a-step-45");
            ts2::sim::walkPoses(*diagonal, 0.25f, poses);
            CHECK(poses.size() == 4 && near(poses[2].turn, side * 0.785398f, 1e-5f) && poses[0].turn == 0);
        }
    }
    // A child's step back a little off straight: the step back 0.981 and the 135-degree one 0.019.
    const auto back = ts2::sim::planStep(0.34499f, -3.12697f, 1, clipAt(10), std::nullopt);
    CHECK(back && back->segments.size() == 2);
    if (back && back->segments.size() == 2) {
        CHECK(near(back->segments[0].weight, 0.98142f, 1e-4f) && back->segments[1].clips.clip.name == "c-stepShort-135");
    }
    // Too far for any step: walked instead. A move of almost nothing mixes the step on the spot in.
    CHECK(!ts2::sim::planStep(0.96703f, -0.50303f, 1, clipAt(27), inPlace));
    const auto tiny = ts2::sim::planStep(0.0002f, 0, 1, clipAt(27), inPlace);
    CHECK(tiny && tiny->segments.size() == 1 && tiny->segments[0].clips.clip.name == "a-stepInPlace");
    // The step on the spot plays unturned beside a turned step (the game's root stays on the facing).
    const auto sideways = ts2::sim::planStep(0.2f, -0.785398f, 1, clipAt(27), inPlace);
    if (sideways) {
        ts2::sim::walkPoses(*sideways, 0.1f, poses);
        CHECK(poses.size() == 2 && poses[0].clip->name == "a-stepInPlace" && poses[0].turn == 0 && near(poses[1].turn, -0.785398f, 1e-5f));
    }
    // Broken clip values give no step or a finite one.
    std::map<std::string, LocoClip> broken = clips;
    broken["a-step-0"].travel = std::numeric_limits<float>::infinity();
    broken["a-stepShort-0"].speed = std::numeric_limits<float>::quiet_NaN();
    const auto brokenAt = [&broken](float angle) -> std::optional<ts2::sim::StepClip> {
        const auto names = ts2::sim::stepClips(angle, 27);
        if (!names || !broken.count(names->shortOne)) {
            return std::nullopt;
        }
        return ts2::sim::StepClip{{broken.at(names->shortOne), broken.at(names->full), names->mirrored}, names->turn};
    };
    for (const float d : {0.3f, std::numeric_limits<float>::quiet_NaN(), -1.0f, 1e30f}) {
        if (const auto p = ts2::sim::planStep(d, std::numeric_limits<float>::infinity(), 1e30f, brokenAt, inPlace)) {
            CHECK(std::isfinite(ts2::sim::walkMs(*p)) && ts2::sim::walkMs(*p) > 0);
        }
    }
}

// A Sim's rings in the path search: its square grown 0.375 at cost 5, 0.1875 at 7.5 and 0.0625 at 10,
// all walkable, the outer one left out for the route's target, as checked against the game's rings
// round a Sim standing at (24.36, 15.451).
void simRingsAreSoftCosts() {
    using namespace ts2::sim;
    const RouteRect square{24.26f, 15.385f, 24.46f, 15.49f};
    const auto rings = simRingItems(square, false, 389);
    CHECK(rings.size() == 3 && simRingItems(square, true, 389).size() == 2);
    for (const RouteItem& ring : rings) {
        CHECK(ring.type == 1 && ring.kind == RouteItemKind::Soft && ring.owner == 389);
    }
    CHECK(std::abs(rings[1].rect.x0 - 24.0725f) < 1e-4f && std::abs(rings[1].rect.y1 - 15.6775f) < 1e-4f && rings[1].cost == 7.5f);

    const RouteItem floor{{0, 0, 32, 32}, 1, 0, RouteItemKind::Floor, true, 1};
    RouteGrid grid(32, 32);
    grid.add(floor);
    const auto costAt = [&grid](float x, float y) { return grid.passage(grid.cells()[static_cast<std::size_t>(grid.leafAt(x, y))]).cost; };
    CHECK(costAt(24.36f, 15.45f) == 1);
    for (const RouteItem& ring : rings) grid.add(ring);
    // Costs are kept per grid cell, so the points are clear of the rings' edges.
    CHECK(costAt(24.36f, 15.45f) == 10 && costAt(24.36f, 15.64f) == 7.5f && costAt(24.36f, 15.8f) == 5 && costAt(24.36f, 16.0f) == 1);
}

// A walk's path is laid over the points the game makes from the route (a point ahead along the Sim's
// facing, the end point along the end facing, long stretches cut in pieces), as a B-spline that
// starts and ends on the route and turns smoothly.
void walkPathsRoundCorners() {
    using Points = std::vector<std::pair<float, float>>;
    const auto near = [](float a, float b, float tolerance) { return std::fabs(a - b) <= tolerance; };
    const Points route{{25.89716f, 16.92915f}, {26.06250f, 17.00999f}, {26.09187f, 17.26300f}, {26.12125f, 17.51599f}, {26.15062f, 17.76900f}, {26.17999f, 18.02200f}};
    const Points game{{25.89716f, 16.92915f}, {25.94053f, 16.97253f}, {26.06250f, 17.00999f}, {26.09187f, 17.26300f},
                      {26.12125f, 17.51599f}, {26.15062f, 17.76900f}, {26.17999f, 17.93711f}, {26.17999f, 18.02200f}};
    const auto points = ts2::sim::walkPathPoints(route, -0.785398f, -2.356194f);
    CHECK(points.size() == game.size());
    for (std::size_t i = 0; i < points.size() && i < game.size(); ++i) {
        CHECK(near(points[i].first, game[i].first, 5e-4f) && near(points[i].second, game[i].second, 5e-4f));
    }
    const ts2::sim::WalkPath straight(Points{{0.0f, 0.0f}, {1.0f, 0.0f}, {3.0f, 0.0f}}, 0, 0);
    CHECK(near(straight.length(), 3, 1e-4f) && near(straight.at(1.5f).x, 1.5f, 1e-3f) && near(straight.at(1.5f).y, 0, 1e-5f));
    const ts2::sim::WalkPath corner(Points{{0.0f, 0.0f}, {2.0f, 0.0f}, {2.0f, 2.0f}}, 0, -1.5707963f);
    const auto start = corner.at(0), end = corner.at(corner.length());
    CHECK(corner.length() < 4 && near(start.x, 0, 1e-5f) && near(end.x, 2, 1e-4f) && near(end.y, 2, 1e-4f));
    CHECK(start.heading && near(*start.heading, 0, 1e-2f) && end.heading && near(*end.heading, -1.5707963f, 1e-2f));
    float biggestTurn = 0;
    std::optional<float> last;
    for (float d = 0; d <= corner.length(); d += 0.01f) {
        const auto p = corner.at(d);
        if (last && p.heading) {
            biggestTurn = std::max(biggestTurn, std::fabs(std::remainder(*p.heading - *last, 6.2831853f)));
        }
        last = p.heading;
    }
    CHECK(biggestTurn < 0.2f);
    // Broken or empty routes give a finite path.
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const ts2::sim::WalkPath broken(Points{{nan, 1.0f}, {std::numeric_limits<float>::infinity(), nan}}, nan, nan);
    CHECK(std::isfinite(broken.length()) && std::isfinite(broken.at(nan).x));
    CHECK(ts2::sim::WalkPath(Points{}, 0, 0).length() == 0 && ts2::sim::WalkPath(Points{{1.0f, 1.0f}}, 0, 0).length() < 1e-5f);
}

void walkStylesPoseStartsAndStops() {
    using ts2::sim::LocoClip;
    const auto near = [](float a, float b) { return std::fabs(a - b) <= 1e-4f; };
    const LocoClip start{"start", 750, 0.8f, 0.5f, 0, 0.001f, 0}, stop{"stop", 500, 0.4f, 0.5f, 0, 0.0007f, 0};
    const LocoClip walk{"walk", 700, 1.4f, 0, 0, 0.002f, 0}, sad{"sad", 700, 1.2f, 0, 0, 0.0015f, 0};
    const LocoClip posture{"posture", 0, 0, 0.5f, 0, 0, 0, 205};
    ts2::sim::WalkPlanInput in;
    in.length = 4;
    in.start = ts2::sim::LocoPair{start, std::nullopt, true};
    in.stop = in.stopOtherFoot = ts2::sim::LocoPair{stop, std::nullopt, false};
    in.loops = {{{walk, std::nullopt, false}, 0.3f}, {{sad, std::nullopt, false}, 0.1f}};
    in.loops[1].overlay = posture;
    in.speed = in.topLoopSpeed = in.topStraightSpeed = 0.002f;
    auto plan = ts2::sim::planWalk(in);
    CHECK(plan.overlays.size() == 1 && near(plan.overlays[0].share, 0.25f));
    std::vector<ts2::sim::WalkPose> poses;
    const auto show = [&](float distance, bool scaled) {
        float overlay = 0, others = 0;
        ts2::sim::walkPoses(plan, distance, poses, scaled);
        for (const auto& p : poses) {
            CHECK(p.overlay == (p.clip->name == "posture") && !(p.overlay && p.mirrored));
            (p.overlay ? overlay : others) += p.weight;
        }
        return std::pair{overlay, others};
    };
    const auto [atStart, startOthers] = show(0.4f, false);
    CHECK(near(atStart, 0.25f) && near(startOthers, 1));
    const auto [inLoop, loopOthers] = show(2, false);
    CHECK(inLoop == 0 && near(loopOthers, 1));
    const auto [atEnd, endOthers] = show(plan.length, false);
    CHECK(near(atEnd, 0.125f) && near(endOthers, 0.5f));
    const auto [scaledEnd, scaledOthers] = show(plan.length, true);
    CHECK(near(scaledEnd, 0.125f) && near(scaledOthers, 1));
    CHECK(ts2::sim::stopSoon(plan, 1000, in.stop, 1, in.topLoopSpeed) == ts2::sim::StopSoon::Soon);
    CHECK(near(show(plan.length - 0.15f, false).first, 0.25f));
}

void turningClipsShowOnBends() {
    using Points = std::vector<std::pair<float, float>>;
    using ts2::sim::LocoClip;
    constexpr float kHalfPi = 1.5707963f;
    const ts2::sim::WalkPath right(Points{{30.0f, 30.0f}, {32.0f, 30.0f}, {32.0f, 32.0f}}, 0, -kHalfPi);
    const ts2::sim::WalkPath left(Points{{30.0f, 30.0f}, {32.0f, 30.0f}, {32.0f, 28.0f}}, 0, kHalfPi);
    const ts2::sim::WalkPath straight(Points{{30.0f, 30.0f}, {34.0f, 30.0f}}, 0, 0);
    const auto turned = [](const ts2::sim::WalkPath& path) {
        float sum = 0;
        for (float d = 0; d < path.length(); d += 0.001f) {
            sum += 0.001f * path.turnRate(d);
        }
        return sum;
    };
    CHECK(std::fabs(turned(right) + kHalfPi) < 0.02f && std::fabs(turned(left) - kHalfPi) < 0.02f);
    CHECK(std::fabs(straight.turnRate(2)) < 1e-3f && right.turnRate(0) == 0 && right.turnRate(right.length()) == 0);
    CHECK(right.turnRate(-1) == 0 && right.turnRate(std::numeric_limits<float>::quiet_NaN()) == 0 && ts2::sim::WalkPath().turnRate(1) == 0);

    ts2::sim::WalkPlanInput in;
    in.length = right.length();
    in.loops = {{{LocoClip{"walkShort", 700, 0.7f, 0, 0, 0.001f, 0, 100}, LocoClip{"walk", 700, 1.4f, 0, 0, 0.002f, 0, 100}, false}, 1}};
    in.loops[0].curve = ts2::sim::LocoPair{LocoClip{"curveShort", 700, 0.7f, 0, 0, 0.001f, -4, 300}, LocoClip{"curve", 700, 1.4f, 0, 0, 0.002f, -4, 300}, false};
    in.speed = in.topLoopSpeed = in.topStraightSpeed = 0.002f;
    const auto plan = ts2::sim::planWalk(in);
    float bend = 0, sharpest = 0;
    for (float d = 0; d < right.length(); d += 0.01f) {
        if (std::fabs(right.turnRate(d)) > sharpest) {
            sharpest = std::fabs(right.turnRate(d));
            bend = d;
        }
    }
    struct Shown {
        float straight = 0, curve = 0, straightPhase = 0, curvePhase = 0;
        bool mirrored = false;
    };
    const auto show = [&](const ts2::sim::WalkPath* path, float distance) {
        std::vector<ts2::sim::WalkPose> poses;
        ts2::sim::walkPoses(plan, distance, poses, false, path);
        Shown out;
        for (const auto& p : poses) {
            const bool turns = p.clip->category == 300;
            (turns ? out.curve : out.straight) += p.weight;
            (turns ? out.curvePhase : out.straightPhase) = p.phase;
            out.mirrored = out.mirrored || p.mirrored;
        }
        return out;
    };
    float mean = 0;
    for (int spot = -6; spot <= 2; ++spot) {
        mean += std::min(4.0f, std::fabs(right.turnRate(bend + static_cast<float>(spot) / 30))) / 9;
    }
    const auto toRight = show(&right, bend), toLeft = show(&left, bend);
    CHECK(toRight.curve > 0.1f && std::fabs(toRight.curve - mean / 4) < 1e-3f && std::fabs(toRight.curve + toRight.straight - 1) < 1e-3f);
    CHECK(!toRight.mirrored && std::fabs(toRight.curvePhase - toRight.straightPhase) < 1e-5f);
    CHECK(toLeft.mirrored && std::fabs(toLeft.curve - toRight.curve) < 1e-3f);
    CHECK(std::fabs(std::fabs(toLeft.curvePhase - toLeft.straightPhase) - 0.5f) < 1e-4f);
    CHECK(show(&straight, bend).curve == 0 && show(nullptr, bend).curve == 0);
}

// A door's Portal tree runs where the walk's path comes closest to the door's entry point, found
// from the last door on, so a path passing a spot twice finds the later pass.
void walkPathsFindTheirNearestPoint() {
    using Points = std::vector<std::pair<float, float>>;
    const ts2::sim::WalkPath straight(Points{{0.0f, 0.0f}, {1.0f, 0.0f}, {3.0f, 0.0f}}, 0, 0);
    CHECK(std::fabs(straight.nearest(2.0f, 0.3f, 0) - 2.0f) < 0.02f);
    CHECK(std::fabs(straight.nearest(-5.0f, 0, 0)) < 1e-5f && std::fabs(straight.nearest(9.0f, 0, 0) - straight.length()) < 1e-5f);
    const ts2::sim::WalkPath back(Points{{0.0f, 0.0f}, {2.0f, 0.0f}, {2.0f, 1.0f}, {0.0f, 1.0f}}, 0, 3.1415927f);
    const float first = back.nearest(1.0f, 0.4f, 0);
    CHECK(first < 1.5f && back.nearest(1.0f, 0.4f, first + 1.0f) > 3.0f);
    CHECK(ts2::sim::WalkPath(Points{}, 0, 0).nearest(1.0f, 1.0f, 0) == 0);
}

// Short routes take the game's shapes: a turn on the spot to the end facing and a straight walk, or
// (a Sim with no step clips) the path with turns before and after.
void shortRoutesTurnOnTheSpot() {
    using Points = std::vector<std::pair<float, float>>;
    const auto near = [](float a, float b) { return std::fabs(std::remainder(a - b, 6.2831853f)) < 1e-3f; };
    const float pi = 3.14159265f;
    // 0.365 tiles from facing -180 to -225: turn to -225, then straight.
    const auto c = ts2::sim::routeShape(Points{{32.812f, 16.334f}, {32.476f, 16.476f}}, -pi, -3.926991f, true);
    CHECK(c.straight && near(c.turnTo, -3.926991f) && near(c.walkFrom, -3.926991f) && near(c.walkTo, -3.926991f) && !c.turnAfter);
    // 0.27 tiles, longer than a quarter: the same.
    const auto d = ts2::sim::routeShape(Points{{33.195f, 18.765f}, {33.217f, 18.5f}}, -pi, -pi, true);
    CHECK(d.straight && near(d.turnTo, -pi));
    // 0.06 tiles keeping the facing: straight (a step).
    const auto b = ts2::sim::routeShape(Points{{19.735f, 17.36f}, {19.705f, 17.305f}}, -0.785398f, -0.785398f, true);
    CHECK(b.straight && near(b.walkFrom, -0.785398f));
    // 0.08 tiles by a Sim with no step clips: the path from -180 to 135, then a turn to -180.
    const auto a = ts2::sim::routeShape(Points{{21.36f, 16.485f}, {21.296f, 16.443f}}, -pi, -pi, false);
    CHECK(!a.straight && near(a.walkFrom, -pi) && near(a.walkTo, 2.356194f) && a.turnAfter && near(*a.turnAfter, -pi));
    // Longer routes are one walk.
    const auto longer = ts2::sim::routeShape(Points{{0.0f, 0.0f}, {2.0f, 0.0f}}, 1.0f, -1.5707963f, true);
    CHECK(!longer.straight && near(longer.turnTo, 1.0f) && near(longer.walkTo, -1.5707963f) && !longer.turnAfter);
}

} // namespace

std::vector<Test> routePlanningTests() {
    return {
        {"the route grid splits along items and passes by their types", routeGridSplitsAndPasses},
        {"floor route items follow the floors", floorRouteItemsFollowTheFloors},
        {"floor edges ask for a pool or a stand-in", floorEdgesAskForAPoolOrAStandIn},
        {"a tile cut by a diagonal wall has two floors", aTileCutByADiagonalWallHasTwoFloors},
        {"post route items use the post footprint", postRouteItemsUseThePostFootprint},
        {"object footprints follow the model", objectFootprintsFollowTheModel},
        {"object route items follow the game rules", objectRouteItemsFollowTheGameRules},
        {"footprint mask tiles are named", footprintMaskTilesAreNamed},
        {"route grid removal merges cells", routeGridRemovalMergesCells},
        {"route search walks around a wall", routeSearchWalksAroundAWall},
        {"wall joints follow the angle gaps", wallJointsFollowTheAngleGaps},
        {"diagonal walls block routing", diagonalWallsBlockRouting},
        {"stage outline blocks routing", stageOutlineBlocksRouting},
        {"path pass lines see the grid", pathPassLinesSeeTheGrid},
        {"path passes smooth a path", pathPassesSmoothAPath},
        {"route search escapes and refuses", routeSearchEscapesAndRefuses},
        {"route search leaves a crowded seat", routeSearchLeavesACrowdedSeat},
        {"seated routes start beside the seat", seatedRoutesStartBesideTheSeat},
        {"route search lets ghosts through", routeSearchLetsGhostsThrough},
        {"route search finds what is in the way", routeSearchFindsWhatIsInTheWay},
        {"route search shortens paths", routeSearchShortensPaths},
        {"route links join alike tiles", routeLinksJoinAlikeTiles},
        {"door cost is read after its check", doorCostIsReadAfterItsCheck},
        {"goals are tried in bands", goalsAreTriedInBands},
        {"route search crosses levels over stairs", routeSearchCrossesLevelsOverStairs},
        {"pool levels are routed", poolLevelsAreRouted},
        {"stair slots pair by name", stairSlotsPairByName},
        {"stair routes are walked in stretches", stairRoutesAreWalkedInStretches},
        {"portals are asked when reached", portalsAreAskedWhenReached},
        {"portals link to other objects", portalsLinkToOtherObjects},
        {"seats are reached over portals", seatsAreReachedOverPortals},
        {"sofa slots name their ways", sofaSlotsNameTheirWays},
        {"door ends belong to the nearer part", doorEndsBelongToTheNearerPart},
        {"apartment neighbors get out of a door", apartmentNeighborsGetOutOfADoor},
        {"things stepped over have a portal", thingsSteppedOverHaveAPortal},
        {"route search goes through doors", routeSearchGoesThroughDoors},
        {"bone slot goals follow the joints", boneSlotGoalsFollowTheJoints},
        {"the way to a goal crosses doors, stages and snow", theWayToAGoalCrossesDoorsStagesAndSnow},
        {"ground clicks stay clear of walls", groundClicksStayClearOfWalls},
        {"clicks move out of footprints", clicksMoveOutOfFootprints},
        {"ground clicks are cleared and tested", groundClicksAreClearedAndTested},
        {"beach points follow the bands", beachPointsFollowTheBands},
        {"drawn offset is taken when placed", drawnOffsetIsTakenWhenPlaced},
        {"idle spot ignores Sims on their way", idleSpotIgnoresSimsOnTheirWay},
        {"pets leave and arrive along eighths of a turn", petsLeaveAndArriveAlongEighthsOfATurn},
        {"grown pets need room behind to idle", grownPetsNeedRoomBehindToIdle},
        {"a taken spot is not ok to idle at", aTakenSpotIsNotOkToIdleAt},
        {"a Sim at a goal has nowhere to go", aSimAtAGoalHasNowhereToGo},
        {"swept slot goals circle the owner", sweptSlotGoalsCircleTheOwner},
        {"swept slot goals offer seats", sweptSlotGoalsOfferSeats},
        {"slot goals measure from the container's slot", slotGoalsMeasureFromTheContainersSlot},
        {"placement goals skip walls", placementGoalsSkipWalls},
        {"point goal misses give the reason", pointGoalMissesGiveTheReason},
        {"slot flags allow walls, rooms and heights", slotFlagsAllowWallsRoomsAndHeights},
        {"spots without floor fall a storey", spotsWithoutFloorFallAStorey},
        {"update footprint marks the stack object", updateFootprintMarksTheStackObject},
        {"update footprint marks every multi-tile part", updateFootprintMarksEveryMultiTilePart},
        {"snap puts me at a routing slot", snapPutsMeAtARoutingSlot},
        {"a bone slot with a broken turn has no spot", boneSlotWithABrokenTurnHasNoSpot},
        {"slot spots are cut off, not rounded", slotSpotsAreCutOffNotRounded},
        {"pets stand further from a slot", petsStandFurtherFromASlot},
        {"a bone slot's facing turns with its bone", boneSlotFacingTurnsWithTheBone},
        {"snap into the stack object", snapIntoTheStackObject},
        {"snap uses the slot's bone", snapUsesTheSlotsBone},
        {"walks are planned as the game plans them", walksArePlannedAsTheGamePlansThem},
        {"walks go on from stairs and into them", walksGoOnFromStairsAndIntoThem},
        {"walks begun soon start by the last walk", walksBegunSoonStartByTheLastWalk},
        {"turn clips are picked by foot", turnClipsArePickedByFoot},
        {"walks told to stop soon stop at the next foot", walksToldToStopSoonStopAtTheNextFoot},
        {"steps are planned as the game plans them", stepsArePlannedAsTheGamePlansThem},
        {"sim rings are soft costs", simRingsAreSoftCosts},
        {"walk paths round corners", walkPathsRoundCorners},
        {"walk paths find their nearest point", walkPathsFindTheirNearestPoint},
        {"walk styles pose starts and stops", walkStylesPoseStartsAndStops},
        {"turning clips show on bends", turningClipsShowOnBends},
        {"short routes turn on the spot", shortRoutesTurnOnTheSpot},
    };
}
