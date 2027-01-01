// The simulation around the VM: motives and mood, type signatures, resets, rooms, the clock and Lua limits.
#include "test_support.hpp"
#include "test_resources.hpp"
#include "content/building_value.hpp"
#include "content/household_wardrobes.hpp"

#include "formats/business.hpp"
#include "formats/dbpf_writer.hpp"
#include "sim/in_view.hpp"
#include "sim/beach_shape.hpp"
#include "sim/elevator_shaft.hpp"
#include "sim/street_placement.hpp"
#include "sim/lot_place.hpp"
#include "sim/animation.hpp"
#include "sim/ground_click.hpp"
#include "sim/idle_spot.hpp"
#include "sim/lot_value.hpp"
#include "sim/lot_world.hpp"
#include "sim/shopping_cart.hpp"
#include "formats/propset.hpp"
#include "formats/array3d.hpp"
#include "formats/lot_grid.hpp"
#include "formats/qfs.hpp"
#include "formats/world_db.hpp"
#include "formats/reference_list.hpp"
#include "formats/resource_types.hpp"
#include "sim/decoration_place.hpp"
#include "sim/ground_edit.hpp"
#include "sim/lot_move.hpp"
#include "sim/lot_save.hpp"
#include "sim/lot_save_detail.hpp"
#include "sim/room_score.hpp"
#include "sim/footsteps.hpp"
#include "sim/sound_words.hpp"
#include "sim/route_goals.hpp"
#include "sim/recolour_rows.hpp"
#include "sim/route_world.hpp"
#include "sim/shop_prices.hpp"
#include "sim/sim_groups.hpp"
#include "sim/simulator_ids.hpp"
#include "sim/linked_interactions.hpp"
#include "sim/hood_save.hpp"
#include "sim/new_breed.hpp"
#include "sim/pet_file.hpp"
#include "sim/pet_look_edit.hpp"
#include "sim/pet_steps.hpp"
#include "scene/pet_sliders.hpp"
#include "sim/pet_size.hpp"
#include "sim/made_pet.hpp"
#include "sim/hood_save_detail.hpp"
#include "sim/household_combine.hpp"
#include "sim/lot_bulldoze.hpp"
#include "sim/lot_world.hpp"
#include "formats/swaf.hpp"
#include "sim/family_picture.hpp"
#include "sim/game_wide_save.hpp"
#include "formats/ngbh.hpp"
#include "formats/sdsc.hpp"
#include "formats/fami.hpp"
#include "formats/famt.hpp"
#include "formats/lot_description.hpp"
#include "formats/lot_records.hpp"
#include "formats/simi.hpp"
#include "formats/srel.hpp"
#include "formats/weather.hpp"
#include "sim/clock.hpp"
#include "sim/relationship_table.hpp"
#include "sim/sub_neighborhood.hpp"
#include "sim/young_adult_file.hpp"
#include "sim/character_file.hpp"
#include "sim/character_look.hpp"
#include "formats/hash.hpp"
#include "formats/rcol.hpp"
#include "formats/cobject_record.hpp"
#include "sim/character_models.hpp"
#include "sim/newborn_file.hpp"
#include "scene/age_data.hpp"
#include "scene/assets.hpp"
#include "scene/overlay_fit.hpp"
#include "scene/sims.hpp"
#include "formats/propset.hpp"
#include "formats/reference_list.hpp"
#include "content/downloads.hpp"
#include "content/resource_index.hpp"
#include "formats/sims2pack.hpp"
#include "sim/lot_pack_household.hpp"
#include "sim/house_move.hpp"
#include "formats/neighbor_remap.hpp"
#include "formats/objd.hpp"
#include "formats/str.hpp"
#include "sim/vm_execution.hpp"
#include "sim/route_portals.hpp"
#include "sim/selection.hpp"
#include "sim/walking.hpp"
#include "sim/path_passes.hpp"
#include "sim/route_world.hpp"
#include "sim/made_household.hpp"
#include "sim/made_wardrobe.hpp"
#include "sim/speed_clock.hpp"
#include "sim/template_households.hpp"
#include "sim/template_wardrobes.hpp"
#include "sim/turn.hpp"
#include "sim/walk_path.hpp"
#include "sim/business_perks.hpp"
#include "sim/memories.hpp"
#include "sim/pet_learning.hpp"
#include "sim/lifetime_benefits.hpp"
#include "sim/lua_runtime.hpp"
#include "sim/talent_badges.hpp"
#include "sim/walk_plan.hpp"

#include <algorithm>
#include <limits>
#include <array>
#include <atomic>
#include <format>
#include <set>
#include <bit>
#include <map>
#include <random>

namespace {

void scoreCurvesInterpolateAndClamp() {
    using ts2::sim::ScoreCurve;
    // Out of order, with a repeated x (ignored) and a broken point (skipped).
    const ScoreCurve curve = ScoreCurve::parse("(10;20) (-10;0) (oops) (10;99) (30;20)");
    CHECK(curve.points().size() == 3);
    CHECK(curve(-50) == 0 && curve(0) == 10 && curve(20) == 20 && curve(100) == 20);
    CHECK(ScoreCurve::parse("")(5) == 0);
    CHECK(ScoreCurve::parse("(0;1) (nan;5) (2;3")(7) == 1);
    CHECK(curve(std::numeric_limits<float>::quiet_NaN()) == 0);  // a level that isn't a number
    CHECK(std::isfinite(ScoreCurve::parse("(-3e38;0) (3e38;3e38)")(0)));

    // Happiness is the mean over motives 0, 3, 5-9 and 13-15. The others don't count.
    ts2::sim::ScoreCurves curves;
    for (auto& c : curves) {
        c = ScoreCurve::parse("(-100;0) (100;20)");
    }
    std::array<float, ts2::sim::kMotiveCount> levels{};
    CHECK(ts2::sim::happiness(curves, levels) == 10);
    levels[1] = levels[2] = levels[4] = levels[10] = levels[11] = levels[12] = 100;
    CHECK(ts2::sim::happiness(curves, levels) == 10);
    levels[7] = 100;
    CHECK(std::abs(ts2::sim::happiness(curves, levels) - 11) < 1e-5f);
}

void onlyFullyControlledHumansObeyThePlayer() {
    ts2::sim::World world;
    ts2::sim::SimObject& sim = world.create(kObjectGroup, typed(0x100, ts2::sim::kPersonType));
    CHECK(ts2::sim::obeysPlayer(sim));
    for (const auto& [field, value] : {std::pair{0xBA, 1}, std::pair{0x9E, 8}, std::pair{0x54, 0x800}}) {
        auto& data = sim.personData[static_cast<std::size_t>(field)];
        data = static_cast<std::int16_t>(value);
        CHECK(!ts2::sim::obeysPlayer(sim));
        data = 0;
    }
    sim.personData[0x9E] = 1;
    CHECK(ts2::sim::obeysPlayer(sim));
}

void ghostsPassThroughOthers() {
    ts2::sim::World world;
    ts2::sim::SimObject& sim = world.create(kObjectGroup, typed(0x100, ts2::sim::kPersonType));
    ts2::sim::SimObject& chair = world.create(kObjectGroup, typed(0x101));
    CHECK(!ts2::sim::passesOthers(sim) && !ts2::sim::meetsNothing(sim) && !ts2::sim::passesOthers(chair));
    sim.personData[0x44] = 0x08;
    CHECK(ts2::sim::passesOthers(sim) && ts2::sim::meetsNothing(sim));
    sim.personData[0x44] = 0x02;
    CHECK(!ts2::sim::passesOthers(sim) && ts2::sim::meetsNothing(sim));
    chair.data[8] = 0x10;
    CHECK(ts2::sim::passesOthers(chair));
}

// With no Sim selected, as in a household just moved in, control goes to the first selectable Sim:
// humans before pets, then the oldest, then by catalog name. A selected Sim that can't be selected
// any more passes control on to the next one after it.
void selectionPassesToTheNextSelectableSim() {
    using ts2::sim::SimObject;
    MemoryCodeSource code;
    ts2::sim::World world;
    auto person = [&](std::uint32_t guid, std::int16_t stage, std::int16_t species, std::uint16_t names) -> SimObject& {
        auto d = typed(guid, ts2::sim::kPersonType);
        d.fields[ts2::objd::field::kCatalogStringsId] = names;
        SimObject& s = world.create(kObjectGroup, d);
        s.personData[0x3A] = stage;
        s.personData[0xBA] = species;
        s.personData[0x9E] = 1;
        return s;
    };
    code.addCatalogStrings(kObjectGroup, 1, {"Zoe"});
    code.addCatalogStrings(kObjectGroup, 2, {"adam"});
    world.create(kObjectGroup, typed(kFridgeGuid));
    const SimObject& child = person(0x100, 8, 0, 1);
    const SimObject& dog = person(0x101, 32, 1, 1);
    const SimObject& zoe = person(0x102, 32, 0, 1);
    const SimObject& adam = person(0x103, 32, 0, 2);
    SimObject& visitor = person(0x104, 64, 0, 1);
    visitor.personData[0x9E] = 0;
    CHECK((ts2::sim::selectionOrder(world, code) == std::vector<std::int16_t>{adam.id, zoe.id, child.id, dog.id}));
    SimObject& older = *world.find(zoe.id);
    older.personData[0x5B] = 5;
    older.personData[0x9C] = 29;
    CHECK(ts2::sim::selectionOrder(world, code).front() == zoe.id);
    older.personData[0x5B] = older.personData[0x9C] = 0;

    std::vector<std::int16_t> globals(0x20, 0);
    ts2::sim::keepSelection(world, code, globals);
    CHECK(globals[3] == adam.id);
    ts2::sim::keepSelection(world, code, globals);
    CHECK(globals[3] == adam.id);
    // Stepping on goes through the order and round again.
    CHECK(ts2::sim::nextSelected(world, code, globals) == zoe.id);
    globals[3] = dog.id;
    CHECK(ts2::sim::nextSelected(world, code, globals) == adam.id);
    globals[3] = adam.id;
    // Selection Flags bit 1 is passed over, as is a Sim no longer selectable.
    world.find(adam.id)->personData[0x9E] = 3;
    world.find(zoe.id)->personData[0x9E] = 3;
    ts2::sim::keepSelection(world, code, globals);
    CHECK(globals[3] == child.id);
    // The game's newborns have flags 3, and their household thumbnails can't be clicked.
    CHECK(ts2::sim::passedOver(*world.find(adam.id)) && !ts2::sim::passedOver(child));
    world.find(child.id)->personData[0x9E] = 0;
    ts2::sim::keepSelection(world, code, globals);
    CHECK(globals[3] == dog.id);
    world.find(dog.id)->personData[0x9E] = 2;
    ts2::sim::keepSelection(world, code, globals);
    CHECK(globals[3] == 0);

    visitor.x = visitor.y = 65536;
    CHECK(!ts2::sim::keepsPlayGoing(world));
    visitor.personData[0x9F] = 2;
    CHECK(!ts2::sim::keepsPlayGoing(world));
    visitor.personData[0x9F] = 1;
    CHECK(ts2::sim::keepsPlayGoing(world));
    visitor.data[0x22] = 1;
    CHECK(!ts2::sim::keepsPlayGoing(world));
    visitor.data[0x22] = 0;
    visitor.x = ts2::sim::kOffLot;
    CHECK(!ts2::sim::keepsPlayGoing(world));
}

// Motives move by their daily rate / 720 each update. A decaying one is slowed by its modifier
// (here 50%), a rising one is not. All stay within -100..100. A new Sim starts as the game's do.
void motivesDecayByTheirRates() {
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    CHECK(sim.motives[ts2::sim::motive::kEnergy] == 70.0f && sim.motives[ts2::sim::motive::kHunger] == -40.0f);
    CHECK(sim.motivesAtDecay[ts2::sim::motive::kEnergy] == 70.0f && sim.motivesAtDecay[ts2::sim::motive::kHunger] == 0.0f);
    sim.motives = {};
    sim.personData[0x5D] = -720;  // hunger
    sim.personData[0xDB] = 50;    // hunger slowed by half
    sim.personData[0x60] = 1440;  // energy rises
    sim.personData[0xDE] = 50;    // no effect on a rise
    sim.personData[0x65] = -720;  // fun, already at the bottom
    sim.motives[ts2::sim::motive::kFun] = -100;
    sim.motives[2] = 150;         // any motive past 100 is brought back
    ts2::sim::decayMotives(sim);
    CHECK(sim.motives[ts2::sim::motive::kHunger] == -0.5f);
    CHECK(sim.motives[ts2::sim::motive::kEnergy] == 2.0f);
    CHECK(sim.motives[ts2::sim::motive::kFun] == -100.0f);
    CHECK(sim.motives[2] == 100.0f);
}

// A motive change moves its motive towards its limit and stops there. One already past the limit
// is left alone.
void motiveChangesStopAtTheirLimits() {
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    sim.motives[5] = 79.5f;
    sim.motives[6] = 10;
    sim.motives[7] = -60;
    sim.motiveChanges = {{5, 1.0f, 80.0f}, {6, -2.0f, 0.0f}, {7, -1.0f, -50.0f}};
    ts2::sim::applyMotiveChanges(sim);
    CHECK(sim.motives[5] == 80.0f && sim.motives[6] == 8.0f && sim.motives[7] == -60.0f);
}

// A Sim notices others in front of it less than 2.5 tiles away on its storey, and loses them past 3
// tiles, behind it, on another storey or off the lot.
void simsNoticePeopleInFront() {
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& other = world.create(kObjectGroup, typed(0x51515152, ts2::sim::kPersonType));
    auto& chair = world.create(kObjectGroup, typed(kChairGuid));
    const auto put = [](ts2::sim::SimObject& object, float x, float y, std::int32_t level) {
        object.x = static_cast<std::int32_t>(x * 65536);
        object.y = static_cast<std::int32_t>(y * 65536);
        object.level = level;
        object.tile = ts2::sim::Tile{static_cast<std::uint8_t>(x), static_cast<std::uint8_t>(y), static_cast<std::uint8_t>(level)};
    };
    put(sim, 10.5f, 10.5f, 1);
    put(chair, 10.5f, 9.5f, 1);
    sim.data[1] = 0;  // towards lower y
    std::string seen;
    const auto look = [&] {
        seen.clear();
        ts2::sim::watchPeople(world, sim, [&](const ts2::sim::SightChange& c) {
            CHECK(c.person == other.id);
            seen += c.left ? (c.far ? "far" : "left") : "came";
        });
        return seen;
    };
    CHECK(look().empty());  // the other one is off the lot
    put(other, 10.5f, 7.75f, 1);
    CHECK(look().empty());  // 2.75 tiles
    put(other, 10.5f, 8.5f, 1);
    CHECK(look() == "came" && look().empty());
    put(other, 10.5f, 7.75f, 1);
    CHECK(look().empty());  // still in sight up to 3 tiles
    put(other, 10.5f, 7.25f, 1);
    CHECK(look() == "left");
    put(other, 12.5f, 10.5f, 1);
    CHECK(look().empty());  // to its side
    sim.data[1] = 2;        // now towards higher x
    CHECK(look() == "came");
    put(other, 12.5f, 10.5f, 2);
    CHECK(look() == "far");
    put(other, 11.5f, 11.5f, 1);
    CHECK(look() == "came");  // 45 degrees to the side
    other.tile.reset();
    CHECK(look() == "far" && sim.peopleInSight.empty());
    // A deleted Sim is no longer in sight, so one that gets its id is noticed.
    put(other, 11.5f, 11.5f, 1);
    CHECK(look() == "came");
    world.remove(other);
    CHECK(look().empty() && sim.peopleInSight.empty());
}

// Mood is the weighted average of the motives plus person data 0xA3, worked out every 60 ticks,
// and Seasons' temperature limits cap it.
void moodIsTheWeightedAverageOfTheMotives() {
    MemoryCodeSource code;
    std::vector<std::string> weights(16, "(-100;0) (100;0)");
    weights[7] = "(-100;3) (0;1) (100;1)";  // hunger counts three times as much when it is low
    weights[15] = "(-100;1) (100;1)";
    code.addStrings(ts2::sim::kGlobalGroup, 0x227, weights);  // adults
    code.addConstants(ts2::sim::kGlobalGroup, 0x17F, {85, 30, -30, -85, 0});
    code.addObjectType(0x7F000001, typed(0xD216EE01));
    code.addConstants(0x7F000001, 0x1017, {50, 80, 100, 80, 50});
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    sim.personData[0x3A] = 30;
    sim.motives[ts2::sim::motive::kHunger] = -100;
    sim.motives[ts2::sim::motive::kFun] = 100;
    sim.personData[0xA3] = 10;
    ts2::sim::MotiveUpdate update(code, 0);
    update.tick(sim, 59);
    CHECK(sim.motives[ts2::sim::motive::kMood] == 0.0f);  // not yet 60 ticks
    update.tick(sim, 60);
    CHECK(sim.motives[ts2::sim::motive::kMood] == -40.0f);  // (-300 + 100) / 4 + 10
    CHECK(sim.motives[4] == -40.0f);
    CHECK(sim.personData[0x1B] == 2);  // the tick counter counts every tick

    sim.motives[ts2::sim::motive::kHunger] = 100;
    sim.personData[0x14] = 90;  // hot: mood at most 50
    ts2::sim::MotiveUpdate seasons(code, 0x80);
    seasons.tick(sim, 120);
    CHECK(sim.motives[ts2::sim::motive::kMood] == 50.0f);

    // Person data 0x1D stops the decay. At 2 and up the motive changes too.
    sim.personData[0x1D] = 2;
    sim.motiveChanges = {{5, 1.0f, 100.0f}};
    const float energy = sim.motives[5];
    seasons.tick(sim, 180);
    CHECK(sim.motives[5] == energy);
}

void footstepsAndRoutesFollowTheGround() {
    using namespace ts2::sim;
    constexpr std::uint32_t kSide = 4;
    ts2::content::Lot lot;
    ts2::array3d::Array3D floors;
    floors.width = floors.height = kSide;
    floors.levels = 1;
    floors.elementSize = 8;
    floors.elements.assign(kSide * kSide * 8, 0);
    for (std::size_t q = 0; q < 4; ++q) {
        floors.at(0, 1, 0)[q * 2] = 1;
        floors.at(0, 2, 0)[q * 2] = 2;
    }
    auto solid = floors;
    solid.elementSize = 4;
    solid.elements.assign(kSide * kSide * 4, 1);
    auto heights = solid;
    heights.width = heights.height = kSide + 1;
    heights.elements.assign((kSide + 1) * (kSide + 1) * 4, 0);
    lot.grids = {{ts2::content::kFloorGridInstance, floors},
                 {ts2::content::kSurfaceGridInstance, solid},
                 {ts2::content::kFloorHeightGridInstance, heights}};
    lot.floorPatterns = {{1, {"deck", 1}}, {2, {"road_asphalt", 1}}};
    lot.roomGraph = ts2::wallgraph::WallGraph{};
    lot.roomGraph->levels = 1;

    MemoryCodeSource code;
    World world;
    world.setOutside(OutsideGrid(lot, {}));
    world.setFloorPattern([&](int level, int x, int y, int q) -> std::optional<std::uint16_t> {
        return static_cast<std::uint16_t>(floors.i16(level, x, y, static_cast<std::size_t>(q)));
    });
    const SteppedFloors known = [](std::uint16_t pattern) {
        return pattern == 1 ? SteppedFloor{"deck", "wdeck"} : SteppedFloor{"road_asphalt", {}};
    };
    auto& sim = world.create(kObjectGroup, typed(0x51515151, kPersonType));
    const auto standAt = [](SimObject& object, std::int32_t gridX, std::int32_t gridY) {
        object.x = gridY * 65536 + 32768;
        object.y = gridX * 65536 + 32768;
        object.level = 1;
        object.tile = Tile{static_cast<std::uint8_t>(gridY), static_cast<std::uint8_t>(gridX), 1};
    };
    standAt(sim, 1, 0);
    CHECK(footstepSurface(world, code, sim, known) == "wdeck");
    standAt(sim, 2, 0);
    CHECK(footstepSurface(world, code, sim, known) == "cment");
    standAt(sim, 3, 3);
    CHECK(footstepSurface(world, code, sim, known) == "grass");
    CHECK(footstepSurface(world, code, sim, known, [](int x, int y) { return x == 3 && y == 3 ? std::optional<std::string>("dirt") : std::nullopt; }) == "dirt");
    CHECK(footstepSurface(world, code, sim, known, [](int, int) { return std::nullopt; }) == "grass");
    CHECK(footstepShoe(world, sim, 0) == "bare" && footstepShoe(world, sim, 3) == "heel" && !footstepShoe(world, sim, 10));
    sim.personData[0xBA] = 1;
    CHECK(footstepShoe(world, sim, 0) == "paw");

    auto& rug = world.create(kObjectGroup, typed(0x0BADF00D, 0x13));
    standAt(rug, 1, 0);
    standAt(sim, 1, 0);
    CHECK(footstepSurface(world, code, sim, known) == "cpet");
    rug.data[0x3B] = 0x68;
    CHECK(footstepSurface(world, code, sim, known) == "cment");

    RouteWorld routes(lot, {}, {}, {});
    const auto costAt = [&](float x, float y) {
        const RouteGrid& grid = *routes.level(0);
        return grid.passage(grid.cells()[static_cast<std::size_t>(grid.leafAt(x, y))]).cost;
    };
    CHECK(costAt(1.5f, 1.5f) == 1.3f);
    CHECK(routes.setSnow(true, world.outside()) && !routes.setSnow(true, world.outside()));
    CHECK(costAt(1.5f, 1.5f) == 11.3f);
    CHECK(routes.setSnow(false, world.outside()));
    CHECK(costAt(1.5f, 1.5f) == 1.3f);
    world.weather().values[ts2::weather::Weather::kAccumulationType] = 1;
    world.weather().values[ts2::weather::Weather::kAccumulationLevel] = 2;
    CHECK(footstepSurface(world, code, sim, known) == "snow" && !footstepShoe(world, sim, 3));
}

void soundsAreNamedAfterWhatTheyTouch() {
    using namespace ts2::sim;
    constexpr std::uint32_t kPlate = 0x7F000101, kTable = 0x7F000102, kReaper = 0x7F000103;
    MemoryCodeSource code;
    code.addStrings(kPlate, 0x94, {"dish", "plate", "cheap"});
    code.addStrings(kTable, 0x94, {"wood", "leg", "dear"});
    code.addStrings(kReaper, 0x94, {"dest", "source", "mrep"});
    constexpr std::uint32_t kPlayer = 0x7F000104, kOdd = 0x7F000105;
    code.addStrings(kPlayer, 0x94, {"", "", "", "hipass=6000"});
    code.addStrings(kOdd, 0x94, {"", "", "", "hipass=-9999999999999"});
    World world;
    const auto personId = world.create(kObjectGroup, typed(0x51515151, kPersonType)).id;
    const auto plateId = world.create(kPlate, typed(0x0BADF00D)).id, tableId = world.create(kTable, typed(0x0BADF00E)).id;
    CHECK(musicHighPass(code, world.create(kPlayer, typed(0x0BADF00F))) == 6000);
    CHECK(musicHighPass(code, world.create(kOdd, typed(0x0BADF010))) == 0 && musicHighPass(code, *world.find(tableId)) == 0);
    auto& sim = *world.find(personId);
    CHECK(soundWords(world, code, *world.find(tableId)).destSurface == "wood");

    SoundWords words = soundWords(world, code, sim);
    CHECK(words.onGround && !words.destSurface && !words.sourceSurface && !words.quality && !words.voice);
    sim.handling = tableId;
    CHECK(soundWords(world, code, sim).destSurface == "wood");
    sim.data[2] = plateId;
    CHECK(soundWords(world, code, sim).destSurface == "dish");

    Frame frame;
    frame.codeOwner = kTable;
    sim.thread.frames.push_back(frame);
    CHECK(soundWords(world, code, sim).quality == "dear");
    Reaching reach;
    reach.mode = Reaching::Mode::Put;
    reach.object = plateId;
    reach.container = tableId;
    sim.reaching = reach;
    words = soundWords(world, code, sim);
    CHECK(!words.onGround && words.destSurface == "wood" && words.sourceSurface == "plate" && words.quality == "cheap");
    sim.thread.frames.push_back(frame);
    CHECK(soundWords(world, code, sim).sourceSurface == "leg");
    sim.thread.frames.pop_back();
    sim.reaching->mode = Reaching::Mode::PutOnFloor;
    words = soundWords(world, code, sim);
    CHECK(words.onGround && !words.destSurface && words.sourceSurface == "plate");

    auto& reaper = world.create(kReaper, typed(0x52525252, kPersonType));
    CHECK(soundWords(world, code, reaper).voice == "mrep");
}

void environmentFollowsTheRoomScore() {
    using namespace ts2::sim;
    const auto closeTo = [](float value, float wanted) { return std::abs(value - wanted) < 0.01f; };
    constexpr std::uint32_t kSide = 10;
    const auto grid = [](std::size_t elementSize) {
        ts2::array3d::Array3D g;
        g.width = g.height = kSide;
        g.levels = 1;
        g.elementSize = elementSize;
        g.elements.assign(kSide * kSide * elementSize, 0);
        return g;
    };
    ts2::content::Lot lot;
    auto rooms = grid(8), floors = grid(8), solid = grid(4);
    std::ranges::fill(solid.elements, std::uint8_t{1});
    for (std::int32_t x = 0; x < 4; ++x) {
        for (std::int32_t y = 0; y < 4; ++y) {
            for (std::size_t q = 0; q < 4; ++q) {
                rooms.at(0, x, y)[q * 2] = 1;
                floors.at(0, x, y)[q * 2] = 5;
            }
        }
    }
    lot.grids = {{ts2::content::kFloorGridInstance, floors}, {ts2::content::kSurfaceGridInstance, solid}};
    lot.floorPatterns[5] = {"1234abcd", 1};
    lot.wallPatterns = {{7, {"5678abcd", 1}}, {8, {"blank", 1}}};
    ts2::wallgraph::WallGraph walls;
    walls.points = {{1, 1, 0, 0}, {2, 2, 0, 0}, {3, 3, 0, 0}};
    walls.walls = {{1, 1, 1, 2, 0}, {2, 2, 1, 3, 0}};
    lot.roomGraph = walls;
    lot.wallCoverings = {{1, 1, 7, 7}, {2, 1, 8, 8}};
    ts2::content::BuildScripts scripts;
    scripts.wallPatterns["blank"] = "wall_blank";
    scripts.defaultWallPattern = "blank";
    scripts.wallCrapScores["blank"] = 0.5f;
    ts2::content::BuildingPrices prices;
    prices.floorWorths[0x1234ABCD] = {11.5f, 0};
    prices.wallWorths[0x5678ABCD] = {14.0f, 0};
    RoomScores scores(lot, RoomMap(rooms, 0), scripts, prices);
    CHECK(closeTo(scores.value(RoomScores::roomKey(1)), 12.5f + 12.5f - 0.5f));
    CHECK(scores.value(RoomScores::roomKey(2)) == 0.0f);
    lot.grids[ts2::content::kFloorGridInstance].at(0, 0, 0)[0] = 6;
    CHECK(closeTo(RoomScores(lot, RoomMap(rooms, 0), scripts, prices).value(RoomScores::roomKey(1)), 12.5f * 15 / 16 + 12.5f - 0.5f));

    MemoryCodeSource code;
    code.addStrings(kGlobalGroup, 0x2BC, {"(0;0) (1000;1000000)"});
    World world;
    auto lamp = typed(0x0BADF00D);
    lamp.fields.resize(108);
    lamp.fields[0x12] = 2000;
    auto& object = world.create(kObjectGroup, lamp);
    object.tile = Tile{1, 1, 1};
    object.data[0x07] = 100;
    object.data[0x1D] = 1;
    object.data[0x56] = 3;
    scores.countObjects(world, code, [](const auto&) { return false; });
    CHECK(closeTo(scores.value(RoomScores::roomKey(1)), 24.5f));
    scores.countObjects(world, code, [](const auto&) { return true; });
    CHECK(closeTo(scores.value(RoomScores::roomKey(1)), 25.0f + 24.5f - 3.0f));

    auto& sim = world.create(kObjectGroup, typed(0x51515151, kPersonType));
    CHECK(scores.at(sim, std::nullopt) == 0.0f);
    sim.tile = Tile{2, 2, 1};
    sim.data[0x1D] = 1;
    CHECK(closeTo(scores.at(sim, 0.9f), 46.5f) && closeTo(scores.at(sim, std::nullopt), 46.5f));
    CHECK(closeTo(scores.at(sim, 0.725f), 36.5f) && closeTo(scores.at(sim, 0.2f), 26.5f));

    object.data[0x1D] = 0;
    object.tile = Tile{7, 7, 1};
    object.data[0x56] = 40;
    object.data[0x07] = 0;
    scores.countObjects(world, code);
    CHECK(scores.value(RoomScores::cellKey(1, 1)) == -40.0f && scores.value(RoomScores::cellKey(0, 1)) == 0.0f);
    sim.data[0x1D] = 0;
    sim.x = sim.y = static_cast<std::int32_t>(7.5f * 65536.0f);
    CHECK(closeTo(scores.at(sim, 1.0f), -40.0f));
    sim.x = static_cast<std::int32_t>(2.5f * 65536.0f);
    CHECK(closeTo(scores.at(sim, 1.0f), -20.0f));

    ts2::fcns::Tunings list;
    list.values = {{"envscore max wall segment niceness", 28.0f}, {"envscore max floor tile niceness", 0.0f},
                   {"envscore wall fraction", 0.5f},              {"envscore minimum illumination level", 0.9f},
                   {"envscore outside room partition size", 0.0f}};
    const auto tuned = RoomScoreTunings::from(&list);
    CHECK(tuned.bestFloor == 23.0f && tuned.cellTiles == 1.0f && RoomScoreTunings::from(nullptr).bestWall == 14.0f);
    lot.grids[ts2::content::kFloorGridInstance].at(0, 0, 0)[0] = 5;
    const RoomScores other(lot, RoomMap(rooms, 0), scripts, prices, tuned);
    CHECK(closeTo(other.value(RoomScores::roomKey(1)), 12.5f + 12.5f - 0.5f));
    sim.data[0x1D] = 1;
    CHECK(closeTo(other.at(sim, 0.2f), 14.5f) && closeTo(other.at(sim, 1.0f), 14.5f));

    MotiveUpdate update(code, 0);
    sim.motives[motive::kEnvironment] = 5;
    update.tick(sim, 60);
    CHECK(sim.motives[motive::kEnvironment] == 5.0f);
    update.setRoomScore([](const SimObject&) { return 30.0f; });
    update.tick(sim, 120);
    CHECK(sim.motives[motive::kEnvironment] == 30.0f && sim.motivesAtDecay[motive::kEnvironment] == 30.0f);
}

void petsAreTrainedForAWhile() {
    using ts2::sim::DataValue;
    MemoryCodeSource code;
    ts2::sim::World world;
    auto& pet = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    ts2::sim::MotiveUpdate update(code, 0);
    update.tick(pet, 1);
    CHECK(ts2::sim::pet_learning::trainingTimeLeft(pet) == 0 && !pet.dataTablesChanged && pet.dataTables.empty());
    auto& values = pet.dataTables[7].values;
    values[DataValue::ofInt(1)] = DataValue::ofInt(0x1234);
    values[DataValue::ofInt(2)] = DataValue::ofInt(2);
    pet.semiAttributes[0x18] = 0x200;
    update.tick(pet, 2);
    CHECK(ts2::sim::pet_learning::trainingTimeLeft(pet) == 2 && !pet.dataTablesChanged);
    pet.semiAttributes[0x18] = 0;
    pet.personData[0x1D] = 2;
    update.tick(pet, 3);
    CHECK(ts2::sim::pet_learning::trainingTimeLeft(pet) == 1 && pet.dataTablesChanged);
    update.tick(pet, 4);
    update.tick(pet, 5);
    CHECK(ts2::sim::pet_learning::trainingTimeLeft(pet) == 0);
    values[DataValue::ofInt(2)] = DataValue::ofInt(9);
    values[DataValue::ofInt(1)] = DataValue::ofInt(0);
    CHECK(ts2::sim::pet_learning::trainingTimeLeft(pet) == 0);
}

void advertisementsScaleByPersonality() {
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    sim.personData[0x3A] = 27;   // adult
    sim.personData[2] = 600;     // read by types 1 and 2 (inverted)
    ts2::ttab::Interaction line;
    line.motives.resize(1);
    auto& adult = line.motives[0];
    adult.resize(10);
    adult[7] = {10, 30, 0};      // hunger: plain, (10 + 30) / 1000
    adult[8] = {10, 30, 1};      // hygiene: (10 + 30 * 600 / 1000) / 1000
    adult[9] = {10, 30, 2};      // bladder: inverted, (10 + 30 * 400 / 1000) / 1000
    adult[5] = {10, 30, 99};     // energy: a type past the table scales by 0
    adult[1] = {50, 50, 0};      // motive 1 never advertises
    auto near = [](float a, float b) { return std::abs(a - b) < 1e-6f; };
    CHECK(near(ts2::sim::advertisedChange(line, sim, 7), 0.040f));
    CHECK(near(ts2::sim::advertisedChange(line, sim, 8), 0.028f));
    CHECK(near(ts2::sim::advertisedChange(line, sim, 9), 0.022f));
    CHECK(near(ts2::sim::advertisedChange(line, sim, 5), 0.010f));
    CHECK(ts2::sim::advertisedChange(line, sim, 1) == 0);
    CHECK(ts2::sim::advertisedChange(line, sim, 15) == 0);  // no entry there
    sim.personData[0x3A] = 60;  // an elder reads group 4, which this line doesn't have
    CHECK(ts2::sim::advertisedChange(line, sim, 7) == 0);
}

// MultiplyAdValues scales a human's minimum in its age group, cut toward zero. Without a motive it
// leaves motives 2, 4 and 10-12 alone. A pet's value is the one its personality bits pick in each
// record of its species and age group.
void multipliedAdvertisementsFollowTheGame() {
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    sim.personData[0x3A] = 27;  // adult
    ts2::ttab::Interaction line;
    line.motives.resize(1);
    line.motives[0].resize(16, {10, 30, 0});
    ts2::sim::multiplyAdvertisements(line, sim, 2.5f, -1);
    CHECK(line.motives[0][7].min == 25 && line.motives[0][7].delta == 30);
    CHECK(line.motives[0][2].min == 10 && line.motives[0][4].min == 10 && line.motives[0][11].min == 10);
    ts2::sim::multiplyAdvertisements(line, sim, -0.5f, 4);
    CHECK(line.motives[0][4].min == -5 && line.motives[0][7].min == 25);
    ts2::sim::multiplyAdvertisements(line, sim, 1.0e30f, 5);  // too large for the game's conversion
    CHECK(line.motives[0][5].min == 0);
    sim.personData[0x3A] = 60;  // an elder's group 4 is missing and stays missing
    ts2::sim::multiplyAdvertisements(line, sim, 3.0f, -1);
    CHECK(line.motives.size() == 1 && line.motives[0][7].min == 25);

    auto& dog = world.create(kObjectGroup, typed(0x17DDADE2, ts2::sim::kPersonType));
    dog.personData[0xBA] = 2;    // small dog
    dog.personData[0x3A] = 27;   // adult: group 2
    dog.personData[0xC7] = 0x9;  // first pair low bit, second pair high bit, third pair neither
    ts2::ttab::Interaction petLine;
    petLine.moreMotives.resize(3);
    petLine.moreMotives[2].resize(8);
    petLine.moreMotives[2][7] = {{10, 20, 30}, {10, 20, 30}, {10, 20, 30}};  // read as {min, range, type}
    ts2::sim::multiplyAdvertisements(petLine, dog, 2.0f, 7);
    const auto& r = petLine.moreMotives[2][7];
    // The saved order is the first, second, third value: type, min, range as read here.
    CHECK(r[0].type == 60 && r[0].min == 10 && r[0].delta == 20);
    CHECK(r[1].type == 30 && r[1].min == 20 && r[1].delta == 20);
    CHECK(r[2].type == 30 && r[2].min == 10 && r[2].delta == 40);
}

void environmentElsewhereAdvertisesNothing() {
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    sim.personData[0x3A] = 27;
    ts2::ttab::Interaction line;
    line.motives.resize(1);
    line.motives[0].resize(14, {10, 30, 1});
    ts2::sim::dropFarEnvironment(line, sim);
    CHECK(line.motives[0][13].min == 0 && line.motives[0][13].delta == 0 && line.motives[0][7].min == 10);
    line.motives[0][13] = {-20, 50, 0};
    ts2::sim::dropFarEnvironment(line, sim);
    CHECK(line.motives[0][13].min == -20 && line.motives[0][13].delta == 20);
    line.motives[0].resize(5);
    ts2::sim::dropFarEnvironment(line, sim);
    CHECK(line.motives[0].size() == 5);
}

// A pet's advertisement adds up, over every record of its kind's list, the value its personality
// bits pick, in thousandths. Motive 13 advertises nothing to pets. Its happiness counts motive 1
// instead of 13.
void petsAdvertiseByPersonality() {
    ts2::sim::World world;
    auto& dog = world.create(kObjectGroup, typed(0x17DDADE2, ts2::sim::kPersonType));
    dog.personData[0xBA] = 2;    // small dog
    dog.personData[0x3A] = 60;   // elder: kind 8, the table's pet group 3
    dog.personData[0xC7] = 0x9;  // first record's low bit, second's high bit, the rest neither
    CHECK(ts2::sim::petKind(dog) == std::optional<std::size_t>{8});
    ts2::ttab::Interaction line;
    line.moreMotives.resize(4);
    line.moreMotives[3].resize(16);
    // Six records: more than MultiplyAdValues reaches. Read as {min, range, type}, saved type first.
    line.moreMotives[3][7].assign(6, ts2::ttab::MotiveEffect{20, 300, 1000});
    line.moreMotives[3][13].assign(1, ts2::ttab::MotiveEffect{50, 50, 50});
    line.moreMotives[3][1].assign(1, ts2::ttab::MotiveEffect{0, 5, 7});  // the low bit picks the first: 7
    auto near = [](float a, float b) { return std::abs(a - b) < 1e-5f; };
    CHECK(near(ts2::sim::advertisedChange(line, dog, 7), (1000 + 20 + 4 * 300) * 0.001f));
    CHECK(ts2::sim::advertisedChange(line, dog, 13) == 0);
    CHECK(near(ts2::sim::advertisedChange(line, dog, 1), 0.007f));
    dog.personData[0x3A] = 27;  // adult: group 2, which this line doesn't have
    CHECK(ts2::sim::advertisedChange(line, dog, 7) == 0);

    ts2::sim::ScoreCurves curves;
    curves.fill(ts2::sim::ScoreCurve::parse("(-100;-100) (100;100)"));
    std::array<float, ts2::sim::kMotiveCount> levels{};
    levels[1] = 50;
    levels[13] = 100;
    CHECK(near(ts2::sim::happiness(curves, levels, false), 5.0f));
    CHECK(near(ts2::sim::happiness(curves, levels, true), 10.0f));
}

void typeSignaturesSumTheCallGraph() {
    using namespace ts2::sim;
    MemoryCodeSource code;
    auto tree = [](std::uint32_t version, std::vector<std::uint16_t> calls) {
        Behavior b;
        b.treeVersion = version;
        for (const std::uint16_t c : calls) {
            Instruction in;
            in.opcode = c;
            b.instructions.push_back(in);
        }
        return b;
    };
    // Init (private 0x1000, version 5) calls a semi-global (version 3), a global (version 7), itself
    // and a primitive. The semi-global calls Init back and a tree that doesn't exist.
    code.add(kObjectGroup, 0x1000, tree(5, {0x2001, 0x0101, 0x1000, 0x0002}));
    code.add(kSemiGroup, 0x2001, tree(3, {0x1000, 0x1005}));
    code.add(kGlobalGroup, 0x0101, tree(7, {}));
    CHECK(treeSignature(code, kObjectGroup, 0x1000) == ((5u << 16) + 5 + 3 + 7));
    CHECK(treeSignature(code, kObjectGroup, 0) == 0);
    CHECK(treeSignature(code, kObjectGroup, 0x1005) == 0);

    ts2::objd::ObjectDefinition definition;
    definition.fields.assign(0x40, 0);
    definition.fields[0x3A] = 20;
    code.addObjectType(kObjectGroup, definition);
    code.addFunctions(kObjectGroup, {{0, 0x1000}, {0, 0x2001}});
    const ObjectType& type = *code.objectType(definition.guid());
    ts2::objt::Entry saved;
    const std::uint32_t words[4] = {(5u << 16) + 15, (3u << 16) + 15, 20, 0};
    for (std::size_t i = 0; i < 4; ++i) {
        saved.unknown[2 * i] = static_cast<std::uint16_t>(words[i]);
        saved.unknown[2 * i + 1] = static_cast<std::uint16_t>(words[i] >> 16);
    }
    CHECK(!typeChangedSinceSave(code, type, saved));
    saved.unknown[0] ^= 1;  // a script changed since the save
    CHECK(typeChangedSinceSave(code, type, saved));
}

void resetObjectsStartOver() {
    using namespace ts2::sim;
    MemoryCodeSource code;
    Behavior mainTree;
    mainTree.argCount = 4;
    mainTree.localCount = 2;
    mainTree.instructions.resize(1);
    code.add(kObjectGroup, 0x1001, mainTree);
    ts2::objd::ObjectDefinition definition;
    definition.fields.assign(0x70, 0);
    definition.fields[0x2D] = 77;  // becomes data 7
    definition.fields[0x6A] = 5;   // single-tile: data 0x2A
    code.addObjectType(kObjectGroup, definition);
    code.addFunctions(kObjectGroup, {{0, 0}, {0, 0x1001}});
    const ObjectType& type = *code.objectType(definition.guid());

    SimObject object;
    object.id = 42;
    object.group = kObjectGroup;
    object.data.fill(9);
    object.data[0x7F] = 123;  // beyond the game's fields: left alone
    object.thread.frames.resize(3);
    object.thread.temps.fill(6);
    object.tokenSource.kind = 3;
    object.token.guid = 4242;
    resetObject(object, type, code);
    CHECK(object.thread.temps[0] == 0 && object.thread.temps[7] == 0);
    CHECK(object.tokenSource.kind == 0 && object.token.guid == 4242);
    CHECK(object.data[0x2A] == 0);  // set only once Init has run
    CHECK(!isMultiTilePart(type));
    finishSingleTileReset(object, type);
    CHECK(object.data[0x01] == 9 && object.data[0x1D] == 9 && object.data[0x13] == 9);  // kept
    CHECK(object.data[0x08] == 0 && object.data[0x28] == 0);                            // cleared
    CHECK(object.data[0x0B] == 42 && object.data[0x17] == 2 && object.data[0x39] == 0xFF);
    CHECK(object.data[0x07] == 77 && object.data[0x2A] == 5 && object.data[0x7F] == 123);
    CHECK(object.thread.frames.size() == 1 && object.thread.frames[0].instance == 0x1001 &&
          object.thread.frames[0].pc == 0 && object.thread.frames[0].params.size() == 4);
}

// A model joint posed with the object's saved joints: a saved place replaces its node's own (names
// matched in any case) and moves the joints under it. With none saved the joint is where it rests.
void savedJointsPoseModelBones() {
    using namespace ts2::sim;
    RouteModel model;
    model.nodes = {{"", -1, {0, 0, 0}, {0, 0, 0, 1}},
                   {"slot_trans", 0, {0, 0, 0}, {0, 0, 0, 1}},
                   {"seat", 1, {0.5f, 0, 0}, {0, 0, 0.70710678f, 0.70710678f}}};
    model.bones = {{"seat", ModelBone{0.5f, 0, 1.5707963f}}};
    const auto rest = posedModelBone(model, "seat", {});
    CHECK(rest && rest->x == 0.5f && rest->y == 0);
    const std::vector<ts2::cobject::SavedJoint> saved{{"Slot_Trans", {0, 0.373f, 0}, {0, 0, 0, 1}}};
    const auto slid = posedModelBone(model, "seat", saved);
    CHECK(slid && std::fabs(slid->x - 0.5f) < 1e-5f && std::fabs(slid->y - 0.373f) < 1e-5f && std::fabs(slid->yaw - 1.5707963f) < 1e-4f);
    CHECK(!posedModelBone(model, "missing", saved));
}

// Generic Sims Call 0x40 sets each clock value that is in range: the day of the week moves the day
// count on to the next day that falls on it, the day of the month is held to 30 and the days per
// month become 30. -1 leaves a value.
void setClockSetsValuesInRange() {
    std::array<std::int16_t, 60> g{};
    namespace gl = ts2::sim::global;
    g[gl::kHour] = 9;
    g[gl::kDayCount] = 10;  // a Thursday
    g[gl::kDayOfMonth] = 4;
    g[gl::kMonth] = 6;
    g[gl::kYear] = 1997;
    ts2::sim::setClock(g, 20, 15, 1, -1, -1, -1);
    CHECK(g[gl::kHour] == 20 && g[gl::kMinute] == 15 && g[gl::kTimeOfDay] == 2);
    CHECK(g[gl::kDayCount] == 15 && g[gl::kDayOfWeek] == 1);
    CHECK(g[gl::kDayOfMonth] == 4 && g[gl::kMonth] == 6 && g[gl::kYear] == 1997 && g[gl::kDaysPerMonth] == 30);
    ts2::sim::setClock(g, 24, 60, 7, 31, 13, 0);
    CHECK(g[gl::kHour] == 20 && g[gl::kMinute] == 15 && g[gl::kDayCount] == 15);
    CHECK(g[gl::kDayOfMonth] == 30 && g[gl::kMonth] == 6 && g[gl::kYear] == 1997);
}

// Midnight counts the day on, months have 30 days, and the new day is told before the month carries.
void midnightCountsTheDay() {
    std::array<std::int16_t, 60> g{};
    namespace gl = ts2::sim::global;
    g[gl::kHour] = 23;
    g[gl::kMinute] = 59;
    g[gl::kSecond] = 58;
    g[gl::kDayOfMonth] = 30;
    g[gl::kMonth] = 12;
    g[gl::kYear] = 1997;
    g[gl::kDayCount] = 12;
    int told = 0;
    ts2::sim::advanceClock(g, [&] { told = g[gl::kDayOfMonth]; });
    CHECK(told == 31 && g[gl::kDayOfMonth] == 1 && g[gl::kMonth] == 1 && g[gl::kYear] == 1998);
    CHECK(g[gl::kDayCount] == 13 && g[gl::kDayOfWeek] == 6 && g[gl::kDaysPerMonth] == 30);
}

// A day's passing: the age since the birth date, the first or the daily loss down to the lowest
// value, and none where the object or the lot keeps its value.
void objectsLoseValueOverTheDays() {
    namespace gl = ts2::sim::global;
    std::array<std::int16_t, 60> g{};
    g[gl::kYear] = 1999;
    g[gl::kMonth] = 2;
    g[gl::kDayOfMonth] = 10;
    MemoryCodeSource code;
    ts2::sim::SimObject chair;
    chair.definition.fields.resize(0x60);
    chair.definition.fields[0x24] = 30;
    chair.definition.fields[0x26] = 150;
    chair.data[0x29] = 200;
    chair.data[0x2D] = 1997;
    chair.data[0x2E] = 5;
    chair.data[0x2F] = 11;
    chair.data[0x53] = 4;
    ts2::sim::passDay(chair, code, g, false);
    CHECK(chair.data[0x29] == 170 && chair.data[0x53] == 3 && chair.data[0x12] == 1 && chair.data[0x30] == 20);
    ts2::sim::passDay(chair, code, g, true);
    CHECK(chair.data[0x29] == 170 && chair.data[0x53] == 2);
    ts2::sim::passDay(chair, code, g, false);
    CHECK(chair.data[0x29] == 150);
    chair.data[0x29] = 200;
    chair.definition.fields[0x23] = 5;
    ts2::sim::passDay(chair, code, g, false);
    CHECK(chair.data[0x29] == 195);
    chair.definition.fields[0x25] = 1;
    ts2::sim::passDay(chair, code, g, false);
    CHECK(chair.data[0x29] == 195);
}

void clockAdvancesAndReads() {
    std::array<std::int16_t, 60> g{};
    namespace gl = ts2::sim::global;
    g[gl::kHour] = 15;
    g[gl::kMinute] = 22;
    g[gl::kSecond] = 58;
    g[gl::kDayOfMonth] = 16;
    g[gl::kMonth] = 6;
    g[gl::kYear] = 1997;
    const std::array<std::string, 7> days{"Mon", "Tue", "Wed", "Thur", "Fri", "Sat", "Sun"};
    CHECK(ts2::sim::clockText(g, days) == "Mon 3:22 pm");
    // Time Of Day follows the hour on every step: night before 6, morning at 6, day 7 to 17,
    // evening at 18 and night from 19.
    using ts2::sim::TimeOfDay;
    CHECK(ts2::sim::timeOfDay(5) == TimeOfDay::Night && ts2::sim::timeOfDay(6) == TimeOfDay::Morning);
    CHECK(ts2::sim::timeOfDay(7) == TimeOfDay::Day && ts2::sim::timeOfDay(17) == TimeOfDay::Day);
    CHECK(ts2::sim::timeOfDay(18) == TimeOfDay::Evening && ts2::sim::timeOfDay(19) == TimeOfDay::Night);
    ts2::sim::advanceClock(g);
    CHECK(g[gl::kSecond] == 0 && g[gl::kMinute] == 23 && ts2::sim::clockText(g, days) == "Mon 3:23 pm");
    g[gl::kScriptSwitches] = 2;
    ts2::sim::advanceClock(g);
    CHECK(g[gl::kSecond] == 0 && ts2::sim::timeFrozen(g));
    g[gl::kScriptSwitches] = 0;
    CHECK(g[gl::kTimeOfDay] == 0);
    g[gl::kHour] = 23;
    g[gl::kMinute] = 59;
    g[gl::kSecond] = 58;
    g[gl::kDayOfMonth] = 30;
    ts2::sim::advanceClock(g);
    CHECK(g[gl::kHour] == 0 && g[gl::kDayOfMonth] == 1 && g[gl::kMonth] == 7 && ts2::sim::clockText(g, days) == "Tue 12:00 am");
    CHECK(g[gl::kTimeOfDay] == 2);
    CHECK(g[gl::kDayOfWeek] == 1);
    // The game shows "Sat 11:41 am" on 27 June 1997 (a Friday) with Day Of Week 5.
    g[gl::kDayOfMonth] = 27;
    g[gl::kMonth] = 6;
    g[gl::kHour] = 11;
    g[gl::kMinute] = 41;
    g[gl::kDayOfWeek] = 5;
    CHECK(ts2::sim::clockText(g, days) == "Sat 11:41 am");
    g[gl::kDayOfWeek] = 9;
    CHECK(ts2::sim::weekday(g) == 4);  // out of range: the date's
    g[gl::kBudgetLow] = 968;
    g[gl::kBudgetHigh] = 2;
    CHECK(ts2::sim::funds(g) == 20968);
    // Game Edition follows the installed packs, not what the lot saved: with every Ultimate
    // Collection pack the game's lots save -1, and an older lot's 8193 is replaced as it opens.
    // The high bits go to their own global: 3 with Mansion & Garden Stuff, the game's 18th product.
    g[gl::kGameEdition] = 8193;
    g[gl::kGameEditionHigh] = 0;
    ts2::sim::setGameEdition(g, 0x3FFFF);
    CHECK(g[gl::kGameEdition] == -1 && g[gl::kGameEditionHigh] == 3);
    ts2::sim::setGameEdition(g, 0x1003);
    CHECK(g[gl::kGameEdition] == 0x1003 && g[gl::kGameEditionHigh] == 0);
}

// The custom station scripts' functions: the station names (an empty table when the game has none), a sound
// started on an object, and a string of the game's interface text.
void luaCustomStationFunctions() {
    ts2::sim::World world;
    auto& stereo = world.create(kObjectGroup, typed(0x52525252, 0));
    MemoryCodeSource code;
    code.addStrings(12345, 0xBB41, {"first", "Switch To .../Custom Station .../"});
    std::vector<ts2::sim::SoundEvent> heard;
    world.setSoundEvents([&](const ts2::sim::SoundEvent& event) { heard.push_back(event); });
    ts2::sim::LuaRuntime runtime;
    runtime.load({}, {compileScript("Names", "local n = GetCustomStationNames() SetScriptReturnValue(n ~= nil and n[1] == nil)"),
                      compileScript("Names2", "local n = GetCustomStationNames() SetScriptReturnValue(n[1] == 'Mine' and n[2] == 'Two' and n[3] == nil)"),
                      compileScript("Start", "SetScriptReturnValue(StartSound(GetPrimitiveParameter(0), 'stereo_' .. 'Mine'))"),
                      compileScript("Text", "SetScriptReturnValue(GetString(-17599, 2, 12345) == 'Switch To .../Custom Station .../' and GetString(-17599, 3) == '' and GetString(-17599, 0) == '')")});
    CHECK(runtime.problems.empty());
    std::int16_t source = stereo.id;
    const auto run = [&](const char* name) {
        ts2::sim::ScriptCall c;
        c.world = &world;
        c.code = &code;
        c.hasParams = true;
        c.params = {source, 0, 0};
        const bool ended = runtime.run(name, c);
        return ended && c.returnValue;
    };
    CHECK(run("Names"));
    world.setCustomStationNames([] { return std::vector<std::string>{"Mine", "Two"}; });
    CHECK(run("Names2") && !run("Names"));
    CHECK(run("Start") && heard.size() == 1 && heard[0].name == "stereo_Mine" && heard[0].source == stereo.id && !heard[0].stop);
    CHECK(run("Text"));

    auto& sim = world.create(kObjectGroup, typed(0x100, ts2::sim::kPersonType));
    source = sim.id;
    sim.x = sim.y = ts2::sim::kOffLot;
    CHECK(run("Start") && heard.size() == 1);
    sim.x = sim.y = 0x38000;
    CHECK(run("Start") && heard.size() == 2 && heard[1].source == sim.id);
    source = stereo.id;
    stereo.x = stereo.y = ts2::sim::kOffLot;
    CHECK(run("Start") && heard.size() == 3);
}

// A check tree's script offers a pie menu line for each custom station but the one playing, as the
// game's own does: the line's text is the menu path with the station's name, and its first param says
// which station it starts.
void luaOffersCustomStationLines() {
    ts2::sim::World world;
    MemoryCodeSource code;
    std::vector<std::string> interfaceText(80);
    interfaceText[73] = "Switch To .../Custom Station .../";
    code.addStrings(2141707388, 0xBB41, interfaceText);
    world.setCustomStationNames([] { return std::vector<std::string>{"Mine", "Two"}; });
    ts2::sim::LuaRuntime runtime;
    runtime.load({}, {compileScript("Offer",
                                    "local names = GetCustomStationNames()\n"
                                    "local param = GetPrimitiveParameter(0) - 1000\n"
                                    "local text = GetString(-17599, 74, 2141707388)\n"
                                    "SetScriptReturnValue(false)\n"
                                    "for i, name in ipairs(names) do\n"
                                    "  if i ~= param then SetScriptReturnValue(true) nUI.AddActionString(text .. name, i + 1000, 0, 0, 0) end\n"
                                    "end"),
                      compileScript("Loose", "SetScriptReturnValue(nUI.AddActionString('x', 1, 2, 3, 4))")});
    CHECK(runtime.problems.empty());
    std::vector<std::pair<std::string, std::array<std::int16_t, 4>>> offered;
    const auto run = [&](const char* name, int param, bool offering) {
        ts2::sim::ScriptCall c;
        c.world = &world;
        c.code = &code;
        c.hasParams = true;
        c.params = {static_cast<std::int16_t>(param), 0, 0};
        if (offering) {
            c.offerAction = [&](const std::string& text, const std::array<std::int16_t, 4>& params) { offered.emplace_back(text, params); };
        }
        return runtime.run(name, c) && c.returnValue;
    };
    const std::array<std::int16_t, 4> first{1001, 0, 0, 0}, second{1002, 0, 0, 0}, loose{1, 2, 3, 4};
    // With the first station playing only the second is offered.
    CHECK(run("Offer", 1001, true));
    CHECK(offered.size() == 1 && offered[0].first == "Switch To .../Custom Station .../Two" && offered[0].second == second);
    // With a built-in station playing both are.
    CHECK(run("Offer", 3, true) && offered.size() == 3 && offered[1].second == first && offered[2].second == second);
    // Outside a check tree that offers lines it does nothing and returns false, and does not stop the script.
    CHECK(!run("Loose", 0, false) && offered.size() == 3);
    CHECK(run("Loose", 0, true) && offered.size() == 4 && offered[3].second == loose);
}

// A script stuck in an endless loop is stopped instead of freezing the game, and scripts run
// normally afterwards.
void luaEndlessLoopIsStopped() {
    ts2::sim::LuaRuntime runtime;
    runtime.load({}, {compileScript("Forever", "while true do end"), compileScript("Fine", "SetScriptReturnValue(true)")});
    CHECK(runtime.problems.empty());
    for (int round = 0; round < 2; ++round) {
        ts2::sim::ScriptCall stuck;
        CHECK(!runtime.run("Forever", stuck) && stuck.luaError.find("too long") != std::string::npos);
        ts2::sim::ScriptCall fine;
        CHECK(runtime.run("Fine", fine) && fine.returnValue);
    }
}

// A script that raises an error that isn't text fails with a readable message.
void luaErrorWithoutTextIsReported() {
    ts2::sim::LuaRuntime runtime;
    runtime.load({}, {compileScript("Table", "error({})")});
    ts2::sim::ScriptCall c;
    CHECK(!runtime.run("Table", c) && !c.luaError.empty());
}

// A script that asks for gigabytes of memory, at once or by growing a string, fails instead of
// using up the computer's memory, and scripts run normally afterwards.
void luaMemoryIsCapped() {
    ts2::sim::LuaRuntime runtime;
    runtime.load({}, {compileScript("Huge", "local s = string.rep('x', 1000000000)"),
                      compileScript("Growing", "local s = 'x' while true do s = s .. s end"),
                      compileScript("Fine", "SetScriptReturnValue(true)")});
    CHECK(runtime.problems.empty());
    for (const char* name : {"Huge", "Growing"}) {
        ts2::sim::ScriptCall greedy;
        CHECK(!runtime.run(name, greedy) && greedy.luaError.find("memory") != std::string::npos);
        ts2::sim::ScriptCall fine;
        CHECK(runtime.run("Fine", fine) && fine.returnValue);
    }
}

// Positions and levels from broken files are left out rather than converted out of range.
void brokenNumbersAreLeftOut() {
    const ts2::sim::RoomMap rooms(squareRoom(false));
    for (const float v : {std::nanf(""), std::numeric_limits<float>::infinity(), 1e30f, -1e30f}) {
        CHECK(rooms.roomAt(0, v, 2.5f) == ts2::sim::RoomMap::kNoRoom);
        CHECK(rooms.roomAt(0, 2.5f, v) == ts2::sim::RoomMap::kNoRoom);
    }
    auto farLevels = squareRoom(false);
    farLevels.points[0].level = std::numeric_limits<std::int32_t>::min();
    farLevels.points[1].level = std::numeric_limits<std::int32_t>::max();
    CHECK(ts2::sim::RoomMap(farLevels).roomAt(0, 2.5f, 2.5f) == ts2::sim::RoomMap::kNoRoom);

    ts2::sim::WallTiles walls;
    walls.add(0, 1e30f, 1, 2e30f, 1);
    walls.add(0, std::nanf(""), 1, 3, 1);
    walls.add(0, 1, 1, 3, 1);
    CHECK(walls.at(0, 1, 1) == ts2::sim::WallTiles::kLowY);

    using ts2::sim::DataValue;
    DataValue::Table table;
    const auto nan = DataValue::ofFloat(std::nanf(""));
    table[nan] = DataValue::ofInt(1);
    table[DataValue::ofFloat(1)] = DataValue::ofInt(3);
    table[nan] = DataValue::ofInt(2);
    CHECK(table.size() == 2 && table.at(nan).i == 2 && table.begin()->first.f == 1);
}

// Splitting the square room in two changes both halves. The yard keeps every quarter and is left out.
void roomsChangedByASplit() {
    const ts2::sim::RoomMap whole(squareRoom(false));
    const ts2::sim::RoomMap split(squareRoom(true));
    const std::set<std::int32_t> halves{5, 6};
    CHECK(split.changedSince(whole) == halves);
    CHECK(whole.changedSince(whole).empty());
}

// The room on each side of a wall, found in the room map beside the wall, is the room the wall
// graph names on that side: its left room walking from `from` to `to`, its right room the other way.
// The four walls of the square and its diagonal cover every direction a wall can run.
void roomOnSideOfWallMatchesTheWallGraph() {
    const auto graph = squareRoom(true);
    const ts2::sim::RoomMap rooms(graph);
    for (const auto& wall : graph.walls) {
        const auto& from = *graph.point(wall.from);
        const auto& to = *graph.point(wall.to);
        CHECK(ts2::sim::roomOnSideOfWall(rooms, from, to) == wall.leftRoom);
        CHECK(ts2::sim::roomOnSideOfWall(rooms, to, from) == wall.rightRoom);
    }
    // A wall along the lot's edge has nothing on its outer side.
    CHECK(ts2::sim::roomOnSideOfWall(rooms, {0, 0, 2, 0}, {0, 0, 0, 0}) == ts2::sim::RoomMap::kNoRoom);
    CHECK(ts2::sim::roomOnSideOfWall(rooms, {0, 0, 0, 0}, {0, 0, 2, 0}) == 0);
}

// A 2 by 2 room at (offset, offset) on a side by side lot, its outline in unit pieces, the first
// `greenhouse` of them of type kGreenhouseWall and the rest walls.
constexpr std::uint32_t kGreenhouseWall = 0x924E0F6B;
std::pair<ts2::wallgraph::WallGraph, std::vector<ts2::sim::WallPiece>> unitSquareRoom(int side, int offset, int greenhouse) {
    ts2::wallgraph::WallGraph g;
    g.width = side;
    g.height = side;
    g.levels = 1;
    const float o = static_cast<float>(offset);
    const std::vector<std::pair<float, float>> ring{{o, o}, {o + 1, o}, {o + 2, o}, {o + 2, o + 1}, {o + 2, o + 2},
                                                    {o + 1, o + 2}, {o, o + 2}, {o, o + 1}};
    for (std::int32_t i = 0; i < 8; ++i) {
        g.points.push_back({i, ring[static_cast<std::size_t>(i)].first, ring[static_cast<std::size_t>(i)].second, 0});
    }
    std::vector<ts2::sim::WallPiece> pieces;
    for (std::int32_t i = 0; i < 8; ++i) {
        g.walls.push_back({i, i, 0, (i + 1) % 8, 5});
        pieces.push_back({g.points[static_cast<std::size_t>(i)], g.points[static_cast<std::size_t>((i + 1) % 8)],
                          i < greenhouse ? kGreenhouseWall : 1u});
    }
    return {g, pieces};
}

// Room field 6 is 1 when more than half of the outline round the room is greenhouse walls. A room
// whose first tile has no piece on its edges or at its nearest corner gets 0.
void greenhouseRoomsAreMostlyGreenhouseWalls() {
    const std::set<std::uint32_t> greenhouse{kGreenhouseWall};
    const auto [graph, five] = unitSquareRoom(6, 1, 5);
    const ts2::sim::RoomMap rooms(graph);
    CHECK(rooms.roomAt(0, 1.5f, 1.5f) == 5);
    CHECK(ts2::sim::WallOutline(five).mostlyGreenhouse(rooms, 5, greenhouse));
    CHECK(!ts2::sim::WallOutline(unitSquareRoom(6, 1, 4).second).mostlyGreenhouse(rooms, 5, greenhouse));
    CHECK(!ts2::sim::WallOutline(five).mostlyGreenhouse(rooms, 5, {}));
    const std::vector<ts2::sim::WallPiece> elsewhere{{{0, 4, 4, 0}, {1, 5, 4, 0}, 301}};
    const auto [open, walls] = unitSquareRoom(6, 1, 8);
    CHECK(ts2::sim::WallOutline(walls, elsewhere).mostlyGreenhouse(rooms, 5, greenhouse));
    CHECK(ts2::sim::WallOutline(walls, walls).mostlyGreenhouse(rooms, 5, greenhouse));
    const std::vector<ts2::sim::WallPiece> withoutFirst(walls.begin() + 1, walls.end());
    CHECK(ts2::sim::WallOutline(withoutFirst).mostlyGreenhouse(rooms, 5, greenhouse));
    CHECK((!ts2::sim::WallOutline(withoutFirst, {walls.front()}).mostlyGreenhouse(rooms, 5, greenhouse)));
    const auto [farGraph, far] = unitSquareRoom(8, 3, 8);
    const ts2::sim::RoomMap farRooms(farGraph);
    CHECK(ts2::sim::WallOutline(far).mostlyGreenhouse(farRooms, 5, greenhouse));
    CHECK(!ts2::sim::WallOutline(far).mostlyGreenhouse(farRooms, 0, greenhouse));
}

void roomsAreFilledBetweenWalls() {
    const ts2::sim::RoomMap rooms(squareRoom(false));
    CHECK(rooms.roomAt(0, 2.5f, 2.5f) == 5);
    CHECK(rooms.roomAt(0, 1.5f, 1.5f) == 5);
    CHECK(rooms.roomAt(0, 0.5f, 0.5f) == 0);
    CHECK(rooms.roomAt(0, 4.5f, 2.5f) == 0);
    CHECK(rooms.roomAt(1, 2.5f, 2.5f) == ts2::sim::RoomMap::kNoRoom);
    const auto* inside = rooms.room(5);
    const auto* yard = rooms.room(0);
    CHECK(inside != nullptr && inside->area() == 4 && !inside->touchesLotEdge && inside->level == 0);
    CHECK(yard != nullptr && yard->area() == 32 && yard->touchesLotEdge);
}

void diagonalWallsSplitTiles() {
    const ts2::sim::RoomMap rooms(squareRoom(true));
    CHECK(rooms.roomAt(0, 2.5f, 1.5f) == 5);
    CHECK(rooms.roomAt(0, 1.5f, 2.5f) == 6);
    CHECK(rooms.roomAt(0, 1.8f, 1.5f) == 5);
    CHECK(rooms.roomAt(0, 1.2f, 1.5f) == 6);
    const auto* upper = rooms.room(5);
    const auto* lower = rooms.room(6);
    CHECK(upper != nullptr && upper->quarterTiles == 8 && upper->area() == 2);
    CHECK(lower != nullptr && lower->quarterTiles == 8 && lower->area() == 2);
}

void savedRoomGridIsReadByQuarter() {
    ts2::array3d::Array3D grid;
    grid.width = 2;
    grid.height = 1;
    grid.levels = 2;
    grid.elementSize = 8;
    grid.elements.assign(2 * 1 * 2 * 8, 0);
    const std::int16_t leftBottomRightTop[4] = {7, 7, 8, 8};
    const std::size_t tile = (1 * 2 + 1) * 1 + 0;
    for (std::size_t i = 0; i < 4; ++i) {
        grid.elements[tile * 8 + i * 2] = static_cast<std::uint8_t>(leftBottomRightTop[i]);
    }
    const ts2::sim::RoomMap rooms(grid, -1);
    CHECK(rooms.roomAt(0, 1.5f, 0.1f) == 8);
    CHECK(rooms.roomAt(0, 1.9f, 0.5f) == 8);
    CHECK(rooms.roomAt(0, 1.1f, 0.5f) == 7);
    CHECK(rooms.roomAt(0, 1.5f, 0.9f) == 7);
    CHECK(rooms.roomAt(-1, 1.5f, 0.5f) == 0);
    const auto* room = rooms.room(7);
    CHECK(room != nullptr && room->quarterTiles == 2 && room->level == 0);
    // Sims' and objects' positions run x along the grid's second side: this grid is 1 tile along
    // a position's x and 2 along its y, so the room tile above is at position (0.5, 1.5).
    CHECK(rooms.positionWidth() == 1 && rooms.positionHeight() == 2);
    CHECK(rooms.roomAtPosition(0, 0.1f, 1.5f) == 8);
    CHECK(rooms.roomAtPosition(0, 0.5f, 1.1f) == 7);
    CHECK(rooms.roomAtPosition(0, 1.5f, 0.5f) == ts2::sim::RoomMap::kNoRoom);

    // A layer whose walls are all on level -1 encloses nothing on level 0: region 0 there.
    auto basementOnly = squareRoom(false);
    for (auto& p : basementOnly.points) {
        p.level = -1;
    }
    ts2::sim::RoomMap withLayer(grid, -1);
    withLayer.assignLayer(0, ts2::sim::RoomMap(basementOnly));
    ts2::sim::RoomMap tooHigh(grid, 100);
    tooHigh.assignLayer(0, ts2::sim::RoomMap(basementOnly));
    CHECK(tooHigh.roomAt(100, 0.5f, 0.5f) == ts2::sim::RoomMap::kNoRoom);
    CHECK(withLayer.room(7)->layerRegion[0] == 0 && withLayer.room(8)->layerRegion[0] == 0);
}

void vertexAliasesFollowKind() {
    namespace sg = ts2::scenegraph;
    auto element = [](std::uint32_t identity, std::uint32_t format, const std::vector<float>& values) {
        sg::Element e;
        e.identity = identity;
        e.blockFormat = format;
        e.count = static_cast<std::uint32_t>(values.size() / (format + 1));
        for (float v : values) {
            const auto bits = std::bit_cast<std::uint32_t>(v);
            for (int i = 0; i < 4; ++i) {
                e.data.push_back(static_cast<std::uint8_t>(bits >> (8 * i)));
            }
        }
        return e;
    };
    sg::Mesh mesh;
    mesh.elements.push_back(element(sg::kPositions, 2, {0, 0, 0, 1, 1, 1, 2, 2, 2}));
    mesh.elements.push_back(element(sg::kTextureCoordinates, 1, {0, 0, 0.25f, 0.25f, 0.5f, 0.5f, 0.75f, 0.75f}));
    mesh.elements.push_back(element(sg::kTextureCoordinates, 1, {1, 1, 2, 2, 3, 3, 4, 4}));
    // Positions and texture coordinates only: the coordinates take the third alias list, not the second.
    sg::ElementLink link;
    link.elements = {0, 1, 2};
    link.vertexCount = 2;
    link.aliases = {std::vector<std::uint16_t>{2, 0}, std::vector<std::uint16_t>{}, std::vector<std::uint16_t>{3, 1}};
    const auto positions = sg::vertexFloats(mesh, link, sg::kPositions);
    const auto uvs = sg::vertexFloats(mesh, link, sg::kTextureCoordinates);
    const auto second = sg::vertexFloats(mesh, link, sg::kTextureCoordinates, 1);
    CHECK(positions == std::vector<float>({2, 2, 2, 0, 0, 0}));
    CHECK(uvs == std::vector<float>({0.75f, 0.75f, 0.25f, 0.25f}));
    CHECK(second == std::vector<float>({4, 4, 2, 2}));
}

void motivesAreShownAsWholeNumbers() {
    ts2::sim::SimObject sim;
    sim.motives[ts2::sim::motive::kMood] = 45.83f;
    sim.motives[ts2::sim::motive::kHunger] = -45.8f;
    sim.motives[ts2::sim::motive::kFun] = std::numeric_limits<float>::quiet_NaN();
    sim.motives[ts2::sim::motive::kSocial] = 1e30f;
    sim.motives[ts2::sim::motive::kEnvironment] = 56.24f;
    CHECK(ts2::sim::wholeMotive(sim, ts2::sim::motive::kMood) == 45);
    CHECK(ts2::sim::wholeMotive(sim, ts2::sim::motive::kHunger) == -45);
    CHECK(ts2::sim::wholeMotive(sim, ts2::sim::motive::kFun) == 0);
    CHECK(ts2::sim::wholeMotive(sim, ts2::sim::motive::kSocial) == 100);
    CHECK(ts2::sim::wholeMotive(sim, ts2::sim::motive::kEnvironment) == 56);
    CHECK(ts2::sim::wholeMotive(sim, 99) == 0);
    sim.personData[ts2::sim::kEnvironmentScore] = 70;  // stands in for Environment
    CHECK(ts2::sim::wholeMotive(sim, ts2::sim::motive::kEnvironment) == 70);
}

void speedClockMovesAtMost200MsAnUpdate() {
    ts2::sim::SpeedClock clock;
    clock.setRate(21);
    clock.update(16);  // 16 real ms at 21 times is 336, more than an update moves
    CHECK(clock.timeMs() == 200);
    clock.update(116);
    CHECK(clock.timeMs() == 400);
    clock.setRate(1);
    clock.update(416);  // a 300 ms frame takes in 200 of it
    CHECK(clock.timeMs() == 600);
    clock.update(426);
    CHECK(clock.timeMs() == 610);
    // In slow motion an update takes in less, and the rest of its time is dropped.
    clock.setMaxStep(3);
    clock.update(442);
    clock.update(458);
    CHECK(clock.timeMs() == 616);
    clock.setMaxStep(200);
    clock.update(474);
    CHECK(clock.timeMs() == 632);
}

// An object's saved record takes what the running object holds: its attributes, data, position,
// temporary registers, arrays and slots, and the frames its scripts wait in, which name the object
// whose code they run by its entry in the lot's object type table.
void theObjectRecordFollowsTheRunningObject() {
    ts2::sim::World world;
    ts2::sim::SimObject& object = world.create(kObjectGroup, typed(0x1000));
    object.attributes.assign(4, 0);  // as many as its record below, as when loaded from it
    object.attributes[1] = 9;
    object.semiAttributes[0] = 3;
    object.data[0x20] = 77;
    object.x = 5 * 65536;
    object.y = 7 * 65536 + 32768;
    object.level = 2;
    object.thread.temps[2] = -4;
    object.arrays = {{1, 2}, {3}};
    object.arrayIterators = {1, 0};
    object.slots = {11, 0};
    ts2::sim::Frame frame;
    frame.codeOwner = kObjectGroup;
    frame.instance = 0x1005;
    frame.pc = 6;
    frame.params = {2, 0, 0, 0};
    frame.locals = {5};
    frame.stackObjectId = 12;
    frame.runningOnId = object.id;
    object.thread.frames.push_back(frame);

    ts2::xobj::SavedObject loaded;
    loaded.attributes.assign(4, 0);
    loaded.semiAttributes.assign(2, 0);
    loaded.tail.emplace();
    loaded.tail->slots.marker = -1;
    ts2::xobj::StackFrame was;
    was.codeOwner = 41;  // an entry of its own group, which the frame keeps
    was.treeId = 0x1005;  // the same tree, carried on
    was.params = {0};
    was.value1 = 8;
    loaded.tail->stack.push_back(was);

    ts2::sim::TypeOwners owners;
    owners.indexByGroup[kObjectGroup] = 40;
    owners.groupByIndex[40] = kObjectGroup;
    owners.groupByIndex[41] = kObjectGroup;
    const ts2::xobj::SavedObject record = ts2::sim::objectRecord(loaded, object, owners);
    CHECK(record.attributes.size() == 4 && record.attributes[1] == 9 && record.semiAttributes[0] == 3);
    CHECK(record.data[0x20] == 77 && record.temps[2] == -4);
    CHECK(record.header.location[0] == 5.0f && record.header.location[1] == 7.5f && record.header.value1 == 2);
    CHECK((record.tail->arrays == std::vector<std::vector<std::int16_t>>{{1, 2}, {3}}));
    CHECK((record.tail->shorts == std::vector<std::int16_t>{1, 0} && record.tail->slots.values == std::vector<std::int16_t>{11, 0}));
    const ts2::xobj::StackFrame& out = record.tail->stack.at(0);
    // The entry it was saved with still holds its group, so it keeps it rather than taking another.
    CHECK(out.codeOwner == 41 && out.treeId == 0x1005 && out.node == 6);
    // The zeros the load padded the params with go, and the value the loader never reads stays.
    CHECK((out.params == std::vector<std::int16_t>{2} && out.locals == std::vector<std::int16_t>{5} && out.value1 == 8));
    CHECK(out.objectId == 12 && out.value2 == object.id);

    // A frame running another tree at that depth is a new one: it takes its own counts and the
    // object's id, not the shape of the frame saved there.
    loaded.tail->stack[0].treeId = 0x1004;
    const ts2::xobj::SavedObject freshRecord = ts2::sim::objectRecord(loaded, object, owners);
    const ts2::xobj::StackFrame& fresh = freshRecord.tail->stack.at(0);
    CHECK((fresh.params == std::vector<std::int16_t>{2, 0, 0, 0} && fresh.locals == std::vector<std::int16_t>{5} && fresh.value1 == object.id));
    loaded.tail->stack[0].treeId = 0x1005;

    // A frame whose code has no entry leaves the stack as it was read.
    ts2::sim::TypeOwners none;
    CHECK(ts2::sim::objectRecord(loaded, object, none).tail->stack.at(0).codeOwner == 41);

    // A stair piece saves its staircase number and its step's height in the header, other objects
    // keep theirs.
    CHECK(record.header.value4 == loaded.header.value4 && record.header.value3 == loaded.header.value3);
    object.staircase = 3;
    object.stairHeight = 2.8125f;
    object.hangHeight = 0.3f;
    const ts2::xobj::SavedObject step = ts2::sim::objectRecord(loaded, object, none);
    CHECK(record.header.value6 == 0 && step.header.value6 == 0.3f);
    CHECK(step.header.value4 == 3 && step.header.value3 == 2.8125f);
    object.staircase = -1;
    object.elevation = 2.0f;
    loaded.header.value4 = -1;
    const ts2::xobj::SavedObject top = ts2::sim::objectRecord(loaded, object, none);
    CHECK(top.header.value4 == -1 && top.header.value3 == 2.0f);
}

// Wants an older game saved take the numbers they lack from their definitions as the neighborhood
// loads, and a save writes their record anew at the current version, with a want the player held.
void wantsSavedByAnOlderGameAreSavedAnew() {
    constexpr std::uint32_t kKiss = 0x6D9ACDE0, kUnknown = 0x12345678;
    ts2::content::WantDefinitions defs;
    defs.byGuid[kKiss].guid = kKiss;
    defs.byGuid[kKiss].score = 300;
    defs.byGuid[kKiss].influence = 250;
    const auto want = [](std::uint32_t version, std::uint32_t guid, std::vector<std::int32_t> tail) {
        ts2::swaf::Want w;
        w.version = version;
        w.id = 1;
        w.guid = guid;
        w.tail = std::move(tail);
        w.flags = 6;
        return w;
    };
    ts2::content::Neighborhood loaded;
    auto& saved = loaded.wants[1];
    saved.version = 1;
    saved.wants = {want(8, kKiss, {40, 500}), want(3, kKiss, {20}), want(8, kUnknown, {10, 100})};
    saved.historyVersion = 2;
    saved.historyValue = 900;
    saved.history[kKiss] = {want(5, kKiss, {7})};
    MemoryCodeSource code;
    ts2::sim::World world;
    world.setNeighborhood(ts2::sim::savedNeighborhood(loaded, code, {}, &defs));
    auto& wants = world.neighborWants(1);
    // A want of version 8 lacks only its influence. One of version 3 also its points, and its time was kept at half.
    CHECK((wants[0].tail == std::vector<std::int32_t>{40, 500, 250}));
    CHECK((wants[1].tail == std::vector<std::int32_t>{40, 300, 250}));
    CHECK((wants[2].tail == std::vector<std::int32_t>{10, 100, 0}));
    wants[0].flags |= 1;  // held
    world.wantsState().histories[1] = *world.savedWantHistory(1);
    CHECK((world.wantsState().histories[1].records[kKiss][0].tail == std::vector<std::int32_t>{7, 300, 250}));

    const std::vector<std::uint8_t> old{1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0, 0x84, 3, 0, 0, 0, 0, 0, 0};
    ts2::dbpf::PackageImage hood;
    hood.resources.push_back(ts2::dbpf::storeResource({ts2::swaf::kType, 0xFFFFFFFF, 1, 0}, old));
    CHECK(ts2::sim::hoodsave::saveWants(hood, world, {}) == 1);
    const auto record = ts2::swaf::readRecord(ts2::sim::hoodsave::bodyOf(hood.resources[0]));
    CHECK(record && record->wants.size() == 3 && record->maxWants == 4 && record->maxFears == 3 && record->lastValue == 0);
    CHECK(record && record->wants[0].flags == 7 && record->wants[1].flags == 6 && record->historyValue == 900);

    // A lifetime want given this run is saved over a record of the current version, and so is none.
    ts2::swaf::Want lifetime = want(10, kKiss, {0, 25000, 10000});
    const auto savedLifetime = [&] {
        CHECK(ts2::sim::hoodsave::saveWants(hood, world, {}) == 1);
        // A record that gets shorter keeps the old one's last bytes after it.
        std::size_t leftOver = 0;
        const auto again = ts2::swaf::readRecord(ts2::sim::hoodsave::bodyOf(hood.resources[0]), &leftOver);
        CHECK(again.has_value());
        return again ? again->extra : std::nullopt;
    };
    CHECK(!savedLifetime());
    world.setLifetimeWant(1, lifetime);
    const auto kept = savedLifetime();
    CHECK(kept && kept->guid == kKiss && kept->tail == lifetime.tail);
    world.setLifetimeWant(1, std::nullopt);
    CHECK(!savedLifetime());

    // On loading, one the definitions don't know is dropped, and so is one of an older record.
    const auto loadedLifetime = [&](std::uint32_t version, std::uint32_t guid) {
        loaded.wants[1].version = version;
        loaded.wants[1].extra = want(10, guid, {0, 1, 1});
        return ts2::sim::savedNeighborhood(loaded, code, {}, &defs)->lifetimeWants.contains(1);
    };
    CHECK(loadedLifetime(6, kKiss) && !loadedLifetime(6, kUnknown) && !loadedLifetime(5, kKiss));
}

// A neighbor's data tables are saved only when a script changed them, a neighbor left with none
// loses its record, and one whose tables no script used keeps its record.
void neighborDataTablesAreSavedWhenChanged() {
    const auto tables = [](std::int32_t value) {
        ts2::datatables::DataTables d;
        d.version = 1;
        ts2::datatables::Value key, v;
        key.type = v.type = ts2::datatables::Value::Type::Int;
        key.i = 7;
        v.i = value;
        d.tables.push_back({3, "Learned", {{key, v}}});
        return d;
    };
    ts2::content::Neighborhood loaded;
    loaded.dataTables[1] = tables(1);
    loaded.dataTables[2] = tables(2);
    loaded.dataTables[3] = tables(3);
    MemoryCodeSource code;
    ts2::sim::World world;
    world.setNeighborhood(ts2::sim::savedNeighborhood(loaded, code, {}));
    world.neighborDataTables(1)[3].values[ts2::sim::DataValue::ofInt(7)] = ts2::sim::DataValue::ofInt(10);
    world.markNeighborDataTablesChanged(1);
    world.neighborDataTables(2).clear();
    world.markNeighborDataTablesChanged(2);
    world.neighborDataTables(4)[5].name = "New";
    world.markNeighborDataTablesChanged(4);
    world.neighborDataTables(5);  // used but not changed

    ts2::dbpf::PackageImage hood;
    for (std::uint32_t id = 1; id <= 3; ++id) {
        const ts2::dbpf::ResourceKey key{ts2::types::kDataTables, 0xFFFFFFFF, id, 0xAACE2EFB};
        hood.resources.push_back(ts2::dbpf::storeResource(key, ts2::datatables::write(loaded.dataTables[static_cast<std::int16_t>(id)])));
        hood.dataOrder.push_back(id - 1);
    }
    CHECK((ts2::sim::hoodsave::saveNeighborDataTables(hood, world, {}) == std::pair{2, 1}));
    std::map<std::uint32_t, ts2::datatables::DataTables> saved;
    for (const auto& r : hood.resources) {
        saved[r.key.instance] = ts2::datatables::parse(ts2::sim::hoodsave::bodyOf(r));
    }
    CHECK(saved.size() == 3 && !saved.contains(2));
    CHECK(saved[1].tables.size() == 1 && saved[1].tables[0].values.at(0).value.i == 10);
    CHECK(saved[3].tables.size() == 1 && saved[3].tables[0].values.at(0).value.i == 3);
    CHECK(saved[4].tables.size() == 1 && saved[4].tables[0].name == "New" && saved[4].tables[0].values.empty());
}

// Keys sharing a bucket of the game's hash map are saved newest first, so a table read back and
// saved again lists them the other way round, as the game does. 0xB1A6F168 and 0x71AF087E share
// bucket 130 of 193.
void dataTableKeysAreSavedInTheGamesOrder() {
    using ts2::sim::DataValue;
    ts2::sim::DataTables tables;
    tables[3].values[DataValue::ofInt(static_cast<std::int32_t>(0xB1A6F168))] = DataValue::ofInt(1000);
    tables[3].values[DataValue::ofInt(5)] = DataValue::ofInt(1);
    tables[3].values[DataValue::ofInt(0x71AF087E)] = DataValue::ofInt(0);
    tables[3].values[DataValue::ofInt(static_cast<std::int32_t>(0xB1A6F168))] = DataValue::ofInt(900);  // keeps its place
    const auto keys = [](const ts2::datatables::DataTables& saved) {
        std::vector<std::uint32_t> out;
        for (const auto& e : saved.tables.at(0).values) {
            out.push_back(static_cast<std::uint32_t>(e.key.i));
        }
        return out;
    };
    const ts2::datatables::DataTables saved = ts2::sim::savedDataTables(tables);
    CHECK((keys(saved) == std::vector<std::uint32_t>{5, 0x71AF087E, 0xB1A6F168}));
    CHECK(saved.tables.at(0).values.at(2).value.i == 900);
    CHECK((keys(ts2::sim::savedDataTables(ts2::sim::toDataTables(saved))) == std::vector<std::uint32_t>{5, 0xB1A6F168, 0x71AF087E}));
    // Taking a key out and clearing keep the others' places.
    tables[3].values.erase(DataValue::ofInt(0x71AF087E));
    CHECK((keys(ts2::sim::savedDataTables(tables)) == std::vector<std::uint32_t>{5, 0xB1A6F168}));
    tables[3].values.clear();
    CHECK(ts2::sim::savedDataTables(tables).tables.at(0).values.empty());
}

// Saved interactions that didn't read are not written back as their bytes.
void aSimWhoseInteractionsDidNotReadIsSavedWithItsOwn() {
    ts2::sim::World world;
    ts2::sim::SimObject& sim = world.create(kObjectGroup, typed(0x1000));
    ts2::sim::QueuedInteraction running;
    running.object = 61;
    running.action = 0x200E;
    running.priority = 50;
    running.name = "Go to Work";
    sim.running = ts2::sim::Boxed<ts2::sim::QueuedInteraction>(running);

    ts2::xobj::SavedObject loaded;
    loaded.tail.emplace();
    loaded.person.emplace();
    loaded.person->stateUnread = true;
    loaded.rest = {0x6E, 0x63, 0x74, 0x69, 0xFF, 0xFF};
    const ts2::xobj::SavedObject record = ts2::sim::objectRecord(loaded, sim, {});
    CHECK(!record.person->stateUnread && record.rest.empty());
    CHECK(record.person->state.running.target == 61 && record.person->state.running.tree == 0x200E);
    CHECK(record.person->state.running.name == "Go to Work");
    CHECK(ts2::xobj::isBlank(record.person->state.interrupted));

    sim.running.reset();
    CHECK(ts2::xobj::isBlank(ts2::sim::objectRecord(loaded, sim, {}).person->state.running));
}

// A lot can keep a stale Sim record at an id another object now holds.
void onlyListedSimsStartANewSimsRecord() {
    ts2::objt::ObjectTypeTable types;
    ts2::objt::Entry person;
    person.index = 1;
    person.kind = ts2::objt::kPersonKind;
    ts2::objt::Entry plumbob;
    plumbob.index = 2;
    types.entries = {person, plumbob};
    ts2::objm::MapRecord map;
    map.objects = {{160, 1}, {143, 2}, {386, 1}};
    const auto sims = ts2::sim::lot_save_detail::listedSims(map, types);
    CHECK(sims.size() == 2 && sims.contains(160) && sims.contains(386) && !sims.contains(143));
}

// A Sim's record keeps the interaction it is running and the ones waiting in its queue, with the
// fields the save holds that the engine does not work from left as they were read.
void theObjectRecordKeepsASimsInteractions() {
    ts2::sim::World world;
    ts2::sim::SimObject& sim = world.create(kObjectGroup, typed(0x1000));
    ts2::sim::QueuedInteraction running;
    running.object = 5;
    running.index = 3;
    running.action = 0x1234;
    running.priority = 9;
    running.args = {1, 2, 0, 0};
    running.name = "Play";
    running.iconObject = 5;
    running.linkId = 11;
    running.savedId = std::uint16_t{11};  // given back by the load
    running.linkedId = 12;
    running.nested = true;
    sim.running = ts2::sim::Boxed<ts2::sim::QueuedInteraction>(running);
    ts2::sim::QueuedInteraction waiting = running;
    waiting.name = "Play Later";
    waiting.nested = false;
    sim.queue.push_back(waiting);

    ts2::xobj::SavedObject loaded;
    loaded.tail.emplace();
    loaded.person.emplace();
    loaded.person->state.running.number = 7;
    loaded.person->state.running.id = 11;  // the interaction a load gives back with link 11
    loaded.person->state.running.flags = 0x55;
    loaded.person->state.running.lineFlag1 = 1;
    const ts2::xobj::SavedObject record = ts2::sim::objectRecord(loaded, sim, {});
    const ts2::xobj::SavedInteraction& out = record.person->state.running;
    CHECK(out.target == 5 && out.actor == sim.id && out.index == 3 && out.tree == 0x1234 && out.priority == 9);
    CHECK(out.name == "Play" && out.iconObject == 5 && out.id == 11 && out.linkId == 12 && out.lineFlag2 != 0);
    // What the save holds and the engine does not work from keeps what was read.
    CHECK(out.number == 7 && out.flags == 0x55 && out.lineFlag1 == 1);
    // A loaded one loses 0x80 once the queue has shown its name.
    loaded.person->state.running.flags = 0x8C;
    sim.running->nameShown = true;
    CHECK(ts2::sim::objectRecord(loaded, sim, {}).person->state.running.flags == 0x0C);
    sim.running->nameShown = false;
    loaded.person->state.running.flags = 0x55;
    CHECK(record.person->state.queue.size() == 1 && record.person->state.queue[0].name == "Play Later");
    CHECK(record.person->state.queue[0].lineFlag2 == 0);

    // One running a tree of its own, which a load gives line 0, is saved with line -1 again.
    sim.running->index = 0;
    sim.running->ownTree = true;
    CHECK(ts2::sim::objectRecord(loaded, sim, {}).person->state.running.index == -1);

    // An interaction keeps the number of the saved one it was loaded from, found by its id, and one
    loaded.person->state.running.id = 11;
    loaded.person->state.interrupted = loaded.person->state.running;
    loaded.person->state.interrupted.id = 30;
    loaded.person->state.interrupted.number = 6;
    sim.running->ownTree = false;
    sim.interrupted = sim.running;
    sim.interrupted->linkId = 30;
    sim.interrupted->savedId = std::uint16_t{30};
    sim.interrupted->resultWhenLeft = true;
    sim.queue[0].linkId = 0;  // made since the load
    sim.queue[0].savedId.reset();
    ts2::sim::SaveCounters counters;
    counters.lastLinkId = 40;
    counters.lastNumber = 90;
    sim.queue[0].source = ts2::sim::QueuedInteraction::Source::Player;
    sim.queue[0].lineFlags = 0x100;
    sim.queue[0].attenuationCode = 3;  // moderate
    ts2::sim::QueuedInteraction pushed = sim.queue[0];
    pushed.source = ts2::sim::QueuedInteraction::Source::Script;
    pushed.markedAutonomous = true;
    pushed.pushedBy = 151;
    pushed.lineFlags = 0;
    pushed.attenuationCode = 0;  // the line's own value
    pushed.lineAttenuation = 0.5f;
    pushed.testFlags = 0x0C;  // as Push Interaction's test leaves it
    sim.queue.push_back(pushed);
    ts2::sim::TypeOwners owners;
    owners.tunings.attenuation[1] = 0.3f;
    owners.tunings.visitorAttenuation[1] = 0.02f;
    const ts2::xobj::SavedObject busy = ts2::sim::objectRecord(loaded, sim, owners, &counters);
    CHECK(busy.person->state.running.number == 7 && busy.person->state.queue.at(0).number == 91);
    CHECK(busy.person->state.interrupted.number == 6 && counters.lastNumber == 92);
    CHECK(busy.person->state.interrupted.id == 30 && busy.person->state.interrupted.flags == 0x75);
    sim.interrupted->resultWhenLeft = false;
    loaded.person->state.interrupted.flags = 0x75;
    CHECK(ts2::sim::objectRecord(loaded, sim, owners).person->state.interrupted.flags == 0x55);
    // A new interaction holds what the game gives one it has just made: flags by who made it, with
    // flag 1 for line flag 0x100, the object whose script pushed it, and the line's attenuation.
    const auto& picked = busy.person->state.queue.at(0);
    CHECK(picked.flags == 0x0D && picked.value2 == 0xFFFF && picked.value5 == 0.3f);
    const auto& byScript = busy.person->state.queue.at(1);
    CHECK(byScript.flags == 0x048C && byScript.value2 == 151 && byScript.number == 92 && byScript.value5 == 0.5f);
    // A push saves the object its picture shows: the Sim it is with, else its object.
    sim.queue.back().iconObject = 0;
    sim.queue.back().partner = 0;
    CHECK(ts2::sim::objectRecord(loaded, sim, owners).person->state.queue.at(1).iconObject == sim.queue.back().object);
    sim.queue.back().partner = 151;
    CHECK(ts2::sim::objectRecord(loaded, sim, owners).person->state.queue.at(1).iconObject == 151);
    sim.queue.back().noIconObject = true;
    CHECK(ts2::sim::objectRecord(loaded, sim, owners).person->state.queue.at(1).iconObject == -1);
    sim.queue.back() = pushed;
    sim.personData[0x20] = 1;  // a visitor
    CHECK(ts2::sim::objectRecord(loaded, sim, owners).person->state.queue.at(0).value5 == 0.02f);
    sim.personData[0x20] = 0;
    // 2 for a continuation, and autonomy's own pick 0x0C00. Both have 0x80 until they have been the
    // selected Sim's.
    const auto flagsOf = [&](bool marked, bool keepsName, bool held, ts2::sim::QueuedInteraction::Source source) {
        sim.queue.back().markedAutonomous = marked;
        sim.queue.back().keepsShownName = keepsName;
        sim.queue.back().nameShown = held;
        sim.queue.back().source = source;
        sim.queue.back().testFlags = source == ts2::sim::QueuedInteraction::Source::Script ? std::optional<std::int32_t>(0x0C) : std::nullopt;
        return ts2::sim::objectRecord(loaded, sim, {}).person->state.queue.at(1).flags;
    };
    using Source = ts2::sim::QueuedInteraction::Source;
    CHECK(flagsOf(false, false, false, Source::Script) == 0x008C && flagsOf(true, false, false, Source::Script) == 0x048C);
    CHECK(flagsOf(false, true, false, Source::Script) == 0x00CC);
    sim.queue.back().continuation = true;
    CHECK(flagsOf(false, false, false, Source::Script) == 0x008E);
    sim.queue.back().continuation = false;
    sim.queue.back().holdsContinuations = true;
    CHECK(flagsOf(false, false, false, Source::Script) == 0x408C);
    sim.queue.back().holdsContinuations = false;
    CHECK(flagsOf(true, true, false, Source::Autonomy) == 0x0C80 && flagsOf(true, true, true, Source::Autonomy) == 0x0C00);
    CHECK(flagsOf(true, false, true, Source::Script) == 0x040C && flagsOf(false, false, true, Source::Player) == 0x000C);
    // Its last test's flags replace 0x10 and 0x2000, and a cancelled one has 0x100.
    sim.queue.back().markedAutonomous = false;
    sim.queue.back().keepsShownName = false;
    sim.queue.back().nameShown = false;
    sim.queue.back().source = Source::Script;
    sim.queue.back().testFlags = 0x1C;
    sim.queue.back().testValue = 4;
    sim.queue.back().cancelled = true;
    const auto written = ts2::sim::objectRecord(loaded, sim, {});
    const auto& tested = written.person->state.queue.at(1);
    CHECK(tested.flags == 0x019C && tested.value6 == 4);
    // One never tested, as the interaction a Sim gets to step out of the way, has 0x80 alone.
    sim.queue.back().testFlags.reset();
    sim.queue.back().cancelled = false;
    CHECK(ts2::sim::objectRecord(loaded, sim, {}).person->state.queue.at(1).flags == 0x0080);
    sim.queue.back().testFlags.reset();
    sim.queue.back().cancelled = false;
    // A tick marks what the selected Sim's queue shows: the running interaction by the Sim's action
    // picture, the others by their own.
    const std::int16_t shown = world.create(kObjectGroup, typed(0x1000)).id;
    sim.actionIconObject = shown;
    sim.queue.back().iconObject = shown;
    sim.queue.back().nameShown = false;
    std::array<std::int16_t, 4> globals{};
    globals[3] = static_cast<std::int16_t>(sim.id + 1);
    ts2::sim::markShownNames(world, globals);
    CHECK(!sim.queue.back().nameShown);
    globals[3] = sim.id;
    const std::int16_t icon = sim.queue.front().iconObject;
    sim.queue.front().iconObject = 0;
    sim.queue.front().noIconObject = true;  // no picture object: it keeps 0x80
    ts2::sim::markShownNames(world, globals);
    CHECK(sim.queue.back().nameShown && sim.running->nameShown && !sim.queue.front().nameShown);
    sim.queue.front().iconGuid = 0x2C85C27C;  // a picture by object type is shown too
    ts2::sim::markShownNames(world, globals);
    CHECK(sim.queue.front().nameShown);
    sim.queue.front().nameShown = false;
    sim.queue.front().iconGuid = 0;
    sim.queue.front().noIconObject = false;
    sim.queue.front().iconObject = 9999;  // an object no longer on the lot is not
    ts2::sim::markShownNames(world, globals);
    CHECK(!sim.queue.front().nameShown);
    sim.queue.front().iconObject = icon;
    sim.queue.pop_back();

    // A Sim that has finished what it was saved doing gets the blank interaction the game writes,
    // as does the interrupted place, each with a new id from the counter, and no sub-queue one.
    sim.running.reset();
    sim.interrupted.reset();
    sim.queue.clear();
    loaded.person->state.runningSub = loaded.person->state.running;
    const ts2::xobj::SavedObject idle = ts2::sim::objectRecord(loaded, sim, {}, &counters);
    const auto& state = idle.person->state;
    CHECK(ts2::xobj::isBlank(state.interrupted) && state.interrupted.flags == 16 && state.interrupted.id == 41 &&
          state.interrupted.linkId == 41);
    CHECK(ts2::xobj::isBlank(state.running) && state.running.id == 42 && !state.runningSub && counters.lastLinkId == 42);
    // A blank the Sim still holds from the load stays as it was.
    ts2::xobj::SavedObject again = idle;
    sim.blankId = 42;
    CHECK(ts2::sim::objectRecord(again, sim, {}, &counters).person->state.running.id == 42 && counters.lastLinkId == 42);
    // One that has run an interaction since has a new blank, with an id of its own.
    sim.blankId = 0;
    CHECK(ts2::sim::objectRecord(again, sim, {}, &counters).person->state.running.id == 43);
    // A new interaction that drew the id of one saved before is not taken for it.
    ts2::sim::QueuedInteraction drawn;
    drawn.linkId = 11;
    drawn.linkedId = 11;
    drawn.name = "New";
    sim.queue = {drawn};
    loaded.person->state.queue = {loaded.person->state.running};
    loaded.person->state.queue[0].id = 11;
    loaded.person->state.queue[0].number = 7;
    const ts2::xobj::SavedObject redrawn = ts2::sim::objectRecord(loaded, sim, {}, &counters);
    CHECK(redrawn.person->state.queue.size() == 1 && redrawn.person->state.queue[0].number != 7);
    sim.queue.clear();
    loaded.person->state.queue.clear();
    // Nested interactions waiting go to the sub-queue, and one that has finished since the load is
    // gone from it.
    loaded.person->state.subQueue = {loaded.person->state.running};
    ts2::sim::QueuedInteraction nested;
    nested.nested = true;
    nested.name = "Nested";
    sim.queue = {nested};
    const ts2::xobj::SavedObject splitRecord = ts2::sim::objectRecord(loaded, sim, {}, &counters);
    const auto& split = splitRecord.person->state;
    CHECK(split.queue.empty() && split.subQueue.size() == 1 && split.subQueue[0].name == "Nested");
}

// An object made since the lot loaded is given a record of its own, started from what the lot
// holds for another object of its type.
void savingALotGivesNewObjectsARecord() {
    ts2::objt::ObjectTypeTable types;
    ts2::objt::Entry entry;
    entry.guid = 0x1000;
    entry.index = 40;
    types.entries.push_back(entry);
    ts2::sim::World world;
    ts2::sim::SimObject& was = world.create(kObjectGroup, typed(0x1000));
    ts2::sim::SimObject& made = world.create(kObjectGroup, typed(0x1000));
    made.data[0x20] = 55;
    const std::int32_t wasId = was.id, madeId = made.id;

    ts2::xobj::SavedObject record;
    record.version = ts2::xobj::kWrittenVersion;
    record.attributes.assign(3, 0);
    record.tail.emplace();
    record.tail->relationshipVersion = 2;
    ts2::objm::MapRecord map;
    map.objects = {{wasId, 40}};
    map.waits.assign(4, 0);

    ts2::dbpf::PackageImage package;
    package.resources = {
        ts2::dbpf::storeResource({ts2::types::kObjectMap, 0xFFFFFFFF, 1, 0}, ts2::objm::writeMapRecord(map)),
        ts2::dbpf::storeResource({ts2::types::kObjectTypeTable, 0xFFFFFFFF, 0, 0}, ts2::objt::write(types)),
        ts2::dbpf::storeResource({ts2::types::kSavedObject, 0xFFFFFFFF, static_cast<std::uint32_t>(wasId), 0},
                                 ts2::xobj::write(record, ts2::xobj::RecordKind::Object)),
    };
    package.dataOrder = {0, 1, 2};
    const std::array<std::int16_t, ts2::simi::kGlobalCount> globals{};
    const ts2::sim::LotSaveCounts counts = ts2::sim::fillLotPackage(package, world, globals, 0, {}, nullptr);
    CHECK(counts.objects == 1 && counts.objectsAdded == 1 && counts.objectsUnnamed == 0);
    CHECK(package.resources.size() == 5 && package.dataOrder.size() == 5);
    const auto& added = package.resources[3];
    CHECK(added.key.type == ts2::types::kSavedObject && added.key.instance == static_cast<std::uint32_t>(madeId));
    CHECK(package.resources[4].key.type == ts2::weather::kType);
    const auto body = added.compressed ? ts2::qfs::decompress(added.bytes) : added.bytes;
    const auto read = ts2::xobj::parse(body, ts2::xobj::kWrittenVersion, ts2::xobj::RecordKind::Object);
    // It takes the state of the object it is for, its 8 attributes included (a type without a count
    // in OBJD 0x3A has 8), whatever another record of the type kept.
    CHECK(read.attributes.size() == 8 && read.data[0x20] == 55);

    const std::vector<std::uint8_t> cutOff{3, 0, 0, 0, 9};
    package.resources[4] = ts2::dbpf::storeResource(package.resources[4].key, cutOff);
    ts2::sim::fillLotPackage(package, world, globals, 0, {}, nullptr);
    const auto isWeather = [](const ts2::dbpf::StoredResource& r) { return r.key.type == ts2::weather::kType; };
    const auto weather = std::ranges::find_if(package.resources, isWeather);
    CHECK(std::ranges::count_if(package.resources, isWeather) == 1);
    CHECK(weather != package.resources.end() && ts2::weather::parse(ts2::sim::lot_save_detail::bodyOf(*weather)).name == "WeatherInfo for lot ");
}

struct TileListLot {
    ts2::dbpf::PackageImage package;
    std::vector<std::vector<std::uint32_t>> lists() const {
        return ts2::array3d::parseLists(ts2::sim::lot_save_detail::bodyOf(package.resources[0])).cells;
    }
};

TileListLot tileListLot(const std::vector<std::vector<std::uint32_t>>& lists, const std::vector<std::int32_t>& objects) {
    std::vector<std::uint8_t> cells;
    const auto add = [&](std::uint32_t v) {
        for (int shift = 0; shift < 32; shift += 8) {
            cells.push_back(static_cast<std::uint8_t>(v >> shift));
        }
    };
    for (const auto& list : lists) {
        add(static_cast<std::uint32_t>(list.size()));
        std::ranges::for_each(list, add);
    }
    ts2::worlddb::Record database;
    database.values = {0, 0, 0, 2, 1, 0};
    ts2::objm::MapRecord map;
    for (const std::int32_t id : objects) {
        map.objects.emplace_back(id, 40);
    }
    TileListLot lot;
    lot.package.resources = {
        ts2::dbpf::storeResource({ts2::types::kArray3D, 0xFFFFFFFF, ts2::content::kListGridInstance, 0}, ts2::lotgrid::writeGrid({true, 3, 2, 1, cells})),
        ts2::dbpf::storeResource({ts2::types::kWorldDatabase, 0xFFFFFFFF, 0, 0}, ts2::worlddb::writeRecord(database)),
        ts2::dbpf::storeResource({ts2::types::kObjectMap, 0xFFFFFFFF, 1, 0}, ts2::objm::writeMapRecord(map)),
    };
    lot.package.dataOrder = {0, 1, 2};
    return lot;
}

void aSaveWritesTheTileLists() {
    using ts2::sim::Tile;
    using Lists = std::vector<std::vector<std::uint32_t>>;
    const auto under = [](std::int16_t id) { return 0U - static_cast<std::uint32_t>(id); };
    ts2::sim::World world;
    std::vector<std::int16_t> ids;
    for (int i = 0; i < 5; ++i) {
        ids.push_back(world.create(kObjectGroup, typed(0x1000)).id);
    }
    const auto [a, b, c, rug, made] = std::tuple(ids[0], ids[1], ids[2], ids[3], ids[4]);
    const auto entry = [](std::int16_t id) { return static_cast<std::uint32_t>(id); };
    std::array<float, 4> footprint{0.01f, 0.01f, 1.99f, 0.99f};
    world.setSpanningFootprint([&](const ts2::sim::SimObject&) { return std::vector<std::array<float, 4>>{footprint, footprint}; });
    world.find(rug)->definition.fields[0x4E] = 1;
    for (const std::int16_t id : {b, a, rug, c}) {
        world.putOnTile(*world.find(id), Tile{0, 0, 1});
    }
    world.tilesLoaded();
    const Lists loaded{{entry(b), under(rug), entry(a), entry(c)}, {}, {under(rug)}, {}, {}, {}};
    TileListLot lot = tileListLot(loaded, {a, b, c, rug, made});
    CHECK(!ts2::sim::putTileLists(lot.package, world) && lot.lists() == loaded);

    world.putOnTile(*world.find(made), Tile{0, 0, 1});
    world.putOnTile(*world.find(b), Tile{1, 2, 1});
    world.putOnTile(*world.find(rug), Tile{1, 0, 1});
    footprint = {-5, 1.01f, 1.5f, 1.99f};
    const Lists moved{{entry(a), entry(c), entry(made)}, {under(rug)}, {}, {under(rug)}, {}, {entry(b)}};
    CHECK(ts2::sim::putTileLists(lot.package, world) && lot.lists() == moved);
    CHECK(!ts2::sim::putTileLists(lot.package, world));

    world.find(c)->data[2] = a;
    world.find(made)->data[0x2A] = 0x2000;
    world.find(rug)->tile.reset();
    CHECK(ts2::sim::putTileLists(lot.package, world) && lot.lists() == (Lists{{entry(a)}, {}, {}, {}, {}, {entry(b)}}));

    TileListLot without = tileListLot(moved, {a});
    CHECK(ts2::sim::putTileLists(without.package, world) && without.lists() == (Lists{{entry(a)}, {}, {}, {}, {}, {}}));
}

void aSaveRepairsTheTileLists() {
    using ts2::sim::Tile;
    using Lists = std::vector<std::vector<std::uint32_t>>;
    ts2::sim::World world;
    std::vector<std::int16_t> ids;
    for (int i = 0; i < 4; ++i) {
        ids.push_back(world.create(kObjectGroup, typed(0x1000)).id);
    }
    const auto a = static_cast<std::uint32_t>(ids[0]), b = static_cast<std::uint32_t>(ids[1]), unlisted = static_cast<std::uint32_t>(ids[2]);
    const std::uint32_t rug = static_cast<std::uint32_t>(ids[3]), under = 0U - rug;
    world.setSpanningFootprint([](const ts2::sim::SimObject&) { return std::vector<std::array<float, 4>>{{2.01f, 0.01f, 2.99f, 0.99f}}; });
    world.find(ids[3])->definition.fields[0x4E] = 1;
    for (const std::int16_t id : ids) {
        world.putOnTile(*world.find(id), Tile{1, 0, 1});
    }
    world.tilesLoaded();
    TileListLot lot = tileListLot({{99, b, under}, {a}, {0xFFFFFF9D, 0x80000000, 70000}, {}, {under}, {b, 99}}, {ids[0], ids[1], ids[2], ids[3]});
    CHECK(ts2::sim::putTileLists(lot.package, world));
    CHECK((lot.lists() == Lists{{}, {a, unlisted, b}, {}, {}, {under}, {}}));

    world.setSpanningFootprint({});
    CHECK(!ts2::sim::putTileLists(lot.package, world));

    TileListLot wrong = tileListLot({{99}, {}, {}, {}, {}, {}}, {ids[0]});
    ts2::worlddb::Record database;
    database.values = {0, 0, 0, 5, 5, 0};
    wrong.package.resources[1] = ts2::dbpf::storeResource(wrong.package.resources[1].key, ts2::worlddb::writeRecord(database));
    CHECK(!ts2::sim::putTileLists(wrong.package, world) && wrong.lists()[0].size() == 1);
}

// A save writes a business outfit made since the lot loaded with its catalog entry and collection,
// the age data and reference list as the game reads them back, and drops a deleted one's records.
// A new outfit can take a deleted one's number.
void savingALotWritesItsBusinessOutfits() {
    namespace ps = ts2::propset;
    constexpr std::uint32_t kHigh = ts2::types::kLotOutfitInstanceHigh, kGroup = 0xFFFFFFFF;
    const auto key = [](std::uint32_t type, std::uint32_t instance) { return ts2::dbpf::ResourceKey{type, 0xFFFFFFFF, instance, 0xB0858C5F}; };
    ts2::sim::World world;
    world.setLotOutfits({{1, {}}, {2, {}}, {3, {}}});
    world.removeLotOutfit(1);
    world.removeLotOutfit(3);
    world.removeLotOutfit(9);
    ts2::content::LotOutfit outfit;
    outfit.made = true;
    outfit.properties = {{"product", "65535"}, {"age", "8"},      {"gender", "1"},    {"species", "1"}, {"stretch", "1"},
                         {"validparts", "934"}, {"listcnt", "1"}, {"ls0", "1"},       {"lk0", "67108872"}, {"le0_0", "1"}};
    outfit.references = {{0xE519C933, 1, 2, 3}, {0xEBCF3E27, 4, 5, 6}};
    CHECK(world.addLotOutfit(outfit) == 1);
    CHECK(world.removedLotOutfits() == std::set<std::uint32_t>({1, 3}));
    ts2::sim::World broken;
    broken.setLotOutfits({{1, {}}}, {2});  // the second couldn't be read and keeps its number
    CHECK(broken.addLotOutfit(outfit) == 3);

    ts2::dbpf::PackageImage package;
    const std::vector<std::uint8_t> old{1, 2, 3, 4};
    for (const std::uint32_t number : {1u, 2u, 3u}) {
        for (const std::uint32_t type : {0xAC598EACu, 0xAC506764u, 0x0C560F39u, 0x0C7E9A76u}) {
            package.resources.push_back(ts2::dbpf::storeResource(key(type, number), old));
            package.dataOrder.push_back(package.dataOrder.size());
        }
    }
    const std::array<std::int16_t, ts2::simi::kGlobalCount> globals{};
    ts2::sim::fillLotPackage(package, world, globals, 0, {}, nullptr);
    const auto find = [&](std::uint32_t type, std::uint32_t instance) -> std::optional<std::vector<std::uint8_t>> {
        for (const auto& r : package.resources) {
            if (r.key == key(type, instance)) {
                return r.compressed ? ts2::qfs::decompress(r.bytes) : r.bytes;
            }
        }
        return std::nullopt;
    };
    CHECK(package.resources.size() == 10);  // the new outfit's 3, the kept one's 4, the collection's 2, the weather
    CHECK(find(0xAC598EAC, 2) == old && find(0x0C7E9A76, 2) == old);
    CHECK(!find(0xAC598EAC, 3) && !find(0xAC506764, 3) && !find(0x0C560F39, 3) && !find(0x0C7E9A76, 3) && !find(0x0C7E9A76, 1));
    const auto data = find(0xAC598EAC, 1), refs = find(0xAC506764, 1), entry = find(0x0C560F39, 1);
    const auto shelf = find(0x6C4F359D, 0xB08EF162), shelfRefs = find(0xAC506764, 0xB08EF162);
    CHECK(data && refs && entry && shelf && shelfRefs);
    if (!data || !refs || !entry || !shelf || !shelfRefs) {
        return;
    }
    const auto properties = ps::parse(*data);
    CHECK(properties.at("gender") == "1" && properties.at("lk0") == "67108872" && properties.at("le0_0") == "1");
    const auto links = ts2::reflist::parse(*refs);
    CHECK(links.size() == 5 && links[1] == outfit.references[1] && links[2] == ts2::scenegraph::Link{});
    CHECK((links[3] == ts2::scenegraph::Link{0x6C4F359D, kGroup, 0xB08EF162, kHigh}));
    CHECK((links[4] == ts2::scenegraph::Link{0xAC598EAC, kGroup, 1, kHigh}));
    const auto catalogEntry = ps::parse(*entry);
    CHECK(catalogEntry.at("iconidx") == "2" && catalogEntry.at("binidx") == "3" && catalogEntry.at("objectidx") == "4");
    CHECK(ps::parse(*shelf).at("flags") == "29" && ts2::reflist::parse(*shelfRefs).size() == 1);

    // Saved again, nothing doubles.
    ts2::sim::fillLotPackage(package, world, globals, 0, {}, nullptr);
    CHECK(package.resources.size() == 10 && package.dataOrder.size() == 10);
}

// A save writes the effects each object plays now in its record, in the list's second version as
// the game writes it: the plumbob's glow, kept by its saved byte. One whose effects have all ended
// keeps an empty list.
void savingALotWritesTheEffectsPlayingNow() {
    ts2::objt::ObjectTypeTable types;
    ts2::objt::Entry entry;
    entry.guid = 0x1000;
    entry.index = 40;
    types.entries.push_back(entry);
    ts2::sim::World world;
    ts2::sim::SimObject& glowing = world.create(kObjectGroup, typed(0x1000));
    ts2::sim::SimObject& ended = world.create(kObjectGroup, typed(0x1000));
    ts2::xobj::SavedObject record;
    record.version = ts2::xobj::kWrittenVersion;
    record.attributes.assign(3, 0);
    record.tail.emplace();
    record.tail->relationshipVersion = 2;
    ts2::xobj::SavedObject old = record;
    old.tail->effectFlag = 1;
    old.tail->effectVersion = 1;
    old.tail->effects = {{"pizzaSteam", "slot_pizzaBox_pizzaSteam", 0, 2, 0}};
    ts2::objm::MapRecord map;
    map.objects = {{glowing.id, 40}, {ended.id, 40}};
    map.waits.assign(4, 0);
    ts2::dbpf::PackageImage package;
    package.resources = {
        ts2::dbpf::storeResource({ts2::types::kObjectMap, 0xFFFFFFFF, 1, 0}, ts2::objm::writeMapRecord(map)),
        ts2::dbpf::storeResource({ts2::types::kObjectTypeTable, 0xFFFFFFFF, 0, 0}, ts2::objt::write(types)),
        ts2::dbpf::storeResource({ts2::types::kSavedObject, 0xFFFFFFFF, static_cast<std::uint32_t>(glowing.id), 0},
                                 ts2::xobj::write(record, ts2::xobj::RecordKind::Object)),
        ts2::dbpf::storeResource({ts2::types::kSavedObject, 0xFFFFFFFF, static_cast<std::uint32_t>(ended.id), 0},
                                 ts2::xobj::write(old, ts2::xobj::RecordKind::Object)),
    };
    package.dataOrder = {0, 1, 2, 3};
    ts2::sim::TypeOwners owners;
    owners.runningEffects = [&](std::int16_t id) {
        return id == glowing.id ? std::vector<ts2::xobj::Effect>{{"fxPlumbobGlow_75", "slot_plumbob_0_fx", 0, 2, 192}}
                                : std::vector<ts2::xobj::Effect>{};
    };
    const std::array<std::int16_t, ts2::simi::kGlobalCount> globals{};
    ts2::sim::fillLotPackage(package, world, globals, 0, owners, nullptr);
    const auto read = [&](std::int16_t id) {
        for (const auto& r : package.resources) {
            if (r.key.type == ts2::types::kSavedObject && r.key.instance == static_cast<std::uint32_t>(id)) {
                return ts2::xobj::parse(r.compressed ? ts2::qfs::decompress(r.bytes) : r.bytes, ts2::xobj::kWrittenVersion,
                                        ts2::xobj::RecordKind::Object);
            }
        }
        return ts2::xobj::SavedObject{};
    };
    const auto a = read(glowing.id), b = read(ended.id);
    CHECK(a.tail && a.tail->effectFlag == 1 && a.tail->effectVersion == 2 && a.tail->effects.size() == 1);
    CHECK(a.tail && !a.tail->effects.empty() && a.tail->effects[0].name == "fxPlumbobGlow_75" && a.tail->effects[0].value3 == 192);
    CHECK(b.tail && b.tail->effectFlag == 1 && b.tail->effects.empty());
}

// A save writes each installed type's values into the lot's type table, so the next load finds the
// type unchanged and keeps its objects running. Each entry keeps its place and its fifth value.
void savingALotWritesTheTypesValuesNow() {
    ts2::objt::ObjectTypeTable types;
    types.version = 0x4E;
    ts2::objt::Entry entry;
    entry.guid = 0x1000;
    entry.index = 40;
    entry.name = "Lamp";
    entry.unknown = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    types.entries.push_back(entry);
    entry.guid = 0x2000;  // not installed
    entry.index = 41;
    types.entries.push_back(entry);
    ts2::dbpf::PackageImage package;
    package.resources = {
        ts2::dbpf::storeResource({ts2::types::kObjectTypeTable, 0xFFFFFFFF, 0, 0}, ts2::objt::write(types)),
    };
    package.dataOrder = {0};
    ts2::sim::TypeOwners owners;
    owners.savedValues[0x1000] = {0x00120034, 0x00200040, 5, 6};
    const ts2::sim::World world;
    const std::array<std::int16_t, ts2::simi::kGlobalCount> globals{};
    const ts2::sim::LotSaveCounts counts = ts2::sim::fillLotPackage(package, world, globals, 0, owners, nullptr);
    CHECK(counts.typeTable == 1);
    const auto& stored = package.resources[0];
    const auto written = ts2::objt::parse(stored.compressed ? ts2::qfs::decompress(stored.bytes) : stored.bytes);
    CHECK(written.version == ts2::objt::kWrittenVersion && written.entries.size() == 2);
    const std::array<std::uint16_t, 10> now{0x34, 0x12, 0x40, 0x20, 5, 0, 6, 0, 9, 10};
    CHECK(written.entries[0].unknown == now && written.entries[0].index == 40 && written.entries[0].name == "Lamp");
    CHECK(written.entries[1].unknown == entry.unknown && written.entries[1].index == 41);
}

void partsStandTogetherOnADiagonal() {
    using ts2::sim::SnapTarget;
    ts2::sim::World world;
    std::vector<std::int16_t> ids;
    for (std::uint16_t i = 0; i < 3; ++i) {
        auto type = typed(0x3200u + i);
        type.fields[ts2::objd::field::kMultiTileMasterId] = 1;
        type.fields[ts2::objd::field::kMultiTileSubIndex] = static_cast<std::uint16_t>(i == 1 ? 0x0100 : 0);
        type.fields[0x38] = static_cast<std::uint16_t>(i == 2 ? 1 : 0);
        ids.push_back(static_cast<std::int16_t>(world.create(kObjectGroup, type).id));
        world.find(ids.back())->data[ts2::sim::kLeadTileField] = ids.front();
    }
    const auto spots = [&](std::int16_t facing) {
        return ts2::sim::partSpots(world, *world.find(ids.front()), SnapTarget{5 << 16, 6 << 16, 1, facing});
    };
    for (const std::int16_t facing : {std::int16_t{1}, std::int16_t{3}, std::int16_t{5}, std::int16_t{7}}) {
        const auto found = spots(facing);
        CHECK(found.size() == 2 && found[0].x == 5 << 16 && found[0].y == 6 << 16 && found[0].level == 1 && found[0].facing == facing);
        CHECK(found[1].x == 5 << 16 && found[1].y == 6 << 16 && found[1].level == 2);
    }
    CHECK(spots(0)[0].x == 6 << 16 && spots(2)[0].y == 7 << 16 && spots(4)[0].x == 4 << 16 && spots(6)[0].y == 5 << 16);
}

void elevatorShaftsLineUp() {
    using ts2::sim::SnapTarget;
    ts2::sim::World world;
    std::uint32_t guid = 0x3100;
    const auto shaft = [&](std::int32_t x, std::int32_t y, std::int32_t level, std::uint16_t kind) {
        std::vector<std::int16_t> ids;
        constexpr std::array<std::int16_t, 4> kSides{0x09, 0x0C, 0x03, 0x06};
        ++guid;
        for (std::int32_t i = 0; i < 4; ++i) {
            auto type = typed(guid);
            type.fields[ts2::objd::field::kMultiTileMasterId] = 1;
            type.fields[ts2::objd::field::kMultiTileSubIndex] = static_cast<std::uint16_t>((i / 2) << 8 | (i % 2));
            type.fields[0x4C] = kind;
            auto& o = world.create(kObjectGroup, type);
            ids.push_back(static_cast<std::int16_t>(o.id));
            o.data[ts2::sim::kLeadTileField] = ids.front();
            o.data[0x3B] = 118;
            o.data[0x67] = kSides[static_cast<std::size_t>(i)];
        }
        const SnapTarget at{(x << 16) + 0x8000, (y << 16) + 0x8000, level, std::int16_t{0}};
        ts2::sim::SimObject* lead = world.find(ids.front());
        lead->x = at.x;
        lead->y = at.y;
        lead->level = level;
        const auto tileAt = [](std::int32_t tx, std::int32_t ty, std::int32_t tl) {
            return ts2::sim::Tile{static_cast<std::uint8_t>(tx), static_cast<std::uint8_t>(ty), static_cast<std::uint8_t>(tl)};
        };
        lead->tile = tileAt(x, y, level);
        for (const auto& spot : ts2::sim::partSpots(world, *lead, at)) {
            auto* part = world.find(spot.id);
            part->tile = tileAt(spot.x >> 16, spot.y >> 16, spot.level);
        }
        return ids;
    };
    const auto car = shaft(10, 10, 1, 1);
    const auto sides = ts2::sim::shaftSides(world, car);
    CHECK(sides.size() == 8 && ts2::sim::ownShaftSides(world, car).size() == 8);
    CHECK(std::ranges::all_of(sides, [](const auto& s) { return s.level == 0; }));

    const auto extension = shaft(30, 30, 1, 2);
    const auto* held = world.find(extension.front());
    const auto spot = [](std::int32_t x, std::int32_t y, std::int32_t level) {
        return SnapTarget{(x << 16) + 0x8000, (y << 16) + 0x8000, level, std::int16_t{0}};
    };
    CHECK(ts2::sim::shaftLinesUp(world, *held, spot(10, 10, 2)));
    CHECK(!ts2::sim::shaftLinesUp(world, *held, spot(11, 10, 2)) && !ts2::sim::shaftLinesUp(world, *held, spot(20, 20, 2)));
    CHECK(!ts2::sim::shaftLinesUp(world, *held, spot(10, 10, 3)));
    const auto* lifted = world.find(car.front());
    CHECK(ts2::sim::shaftLinesUp(world, *lifted, spot(20, 20, 1)) && ts2::sim::shaftLinesUp(world, *lifted, spot(30, 30, 2)));
    CHECK(!ts2::sim::shaftLinesUp(world, *lifted, spot(30, 31, 2)));

    const auto before = world.find(car.front())->tile;
    const auto beside = shaft(before->x + 2, before->y, 1, 1);
    CHECK(ts2::sim::ownShaftSides(world, beside).size() == 6);
    CHECK(ts2::sim::shaftSides(world, std::array<std::int16_t, 1>{0}).empty());

    const auto second = shaft(10, 10, 2, 2), third = shaft(10, 10, 3, 2);
    ts2::sim::linkElevators(world, 0);
    const auto links = [&](const std::vector<std::int16_t>& parts, std::int16_t above, std::int16_t below) {
        const auto* lead = world.find(parts.front());
        return lead->data[0x50] == above && lead->data[0x51] == below && lead->attributes.at(0) == below && lead->attributes.at(1) == above;
    };
    CHECK(links(car, second.front(), -1) && links(second, third.front(), car.front()) && links(third, -1, second.front()));
    CHECK(links(beside, -1, -1));
    CHECK((ts2::sim::elevatorStack(world, *world.find(second.front())) == std::vector<std::int16_t>{third.front(), car.front(), second.front()}));
    ts2::sim::linkElevators(world, third.front());
    CHECK(links(second, -1, car.front()));
    world.find(car.front())->data[0x45] = 0x10;
    const auto tiles = ts2::sim::elevatorTiles(world);
    CHECK(tiles.size() == car.size() + extension.size() + second.size() + third.size() + beside.size());
    CHECK(std::count_if(tiles.begin(), tiles.end(), [](const auto& t) { return t.opens; }) == 1);
    world.find(car.front())->data[0x51] = second.front();
    CHECK(ts2::sim::elevatorStack(world, *world.find(second.front())).size() == 2);
}

void drivewaysAndGarageDoorsGoToTheRoad() {
    using ts2::sim::SnapTarget;
    ts2::sim::World world;
    world.setTileBounds(ts2::sim::World::TileBounds{0, 0, 29, 19, 0, 1});
    const auto street = [](std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1) {
        return [=](std::int32_t x, std::int32_t y) { return (x == x0 && y == y0) || (x == x1 && y == y1); };
    };
    CHECK(ts2::sim::roadFacing(world, street(0, 0, 19, 0)) == 4);
    CHECK(ts2::sim::roadFacing(world, street(0, 29, 19, 29)) == 0);
    CHECK(ts2::sim::roadFacing(world, street(0, 0, 0, 29)) == 2);
    CHECK(ts2::sim::roadFacing(world, street(19, 0, 19, 29)) == 6);

    const auto pair = [&](std::uint32_t guid, std::uint16_t across) {
        std::array<std::int16_t, 2> ids{};
        for (std::size_t i = 0; i < 2; ++i) {
            auto type = typed(guid);
            type.fields[ts2::objd::field::kMultiTileMasterId] = 1;
            type.fields[ts2::objd::field::kMultiTileSubIndex] = i == 0 ? std::uint16_t{0} : across;
            auto& o = world.create(kObjectGroup, type);
            ids[i] = static_cast<std::int16_t>(o.id);
            o.data[ts2::sim::kLeadTileField] = ids[0];
        }
        return ids;
    };
    const auto spot = [](std::int32_t x, std::int32_t y, std::int16_t facing) { return SnapTarget{(x << 16) + 0x8000, (y << 16) + 0x8000, 1, facing}; };
    const auto driveway = pair(0x3300, 1);
    const auto* lead = world.find(driveway[0]);
    const auto same = ts2::sim::pulledToRoad(world, *lead, spot(10, 14, 4));
    CHECK(same.x == spot(10, 14, 4).x && same.y == spot(10, 14, 4).y);
    world.find(driveway[1])->data[0x28] = 0x100;
    CHECK(ts2::sim::pulledToRoad(world, *lead, spot(10, 14, 4)).y == (6 << 16) + 0x8000);
    CHECK(ts2::sim::pulledToRoad(world, *lead, spot(10, 14, 0)).y == (23 << 16) + 0x8000);
    CHECK(ts2::sim::pulledToRoad(world, *lead, spot(10, 14, 2)).x == (6 << 16) + 0x8000);
    CHECK(ts2::sim::pulledToRoad(world, *lead, spot(10, 14, 6)).x == (13 << 16) + 0x8000);
    CHECK(ts2::sim::pulledToRoad(world, *lead, spot(10, 14, 4)).x == spot(10, 14, 4).x);
    CHECK(ts2::sim::tilesAt(world, *lead, spot(10, 14, 0)) == (std::vector<ts2::sim::Tile>{{10, 14, 1}, {10, 15, 1}}));
    CHECK(!ts2::sim::broughtWall(world, *lead, spot(10, 14, 0)));

    const auto door = pair(0x3301, 0x100);
    for (const auto id : door) {
        world.find(id)->data[0x3B] = 0x6B;
        world.find(id)->data[0x45] = 4;
    }
    const auto wall = ts2::sim::broughtWall(world, *world.find(door[0]), spot(11, 14, 6));
    CHECK(wall && wall->level == 0 && std::abs(wall->bx - wall->ax) + std::abs(wall->by - wall->ay) == 2);

    const auto tub = pair(0x3302, 2);
    auto* sunken = world.find(tub[0]);
    auto upstairs = spot(10, 14, 0);
    upstairs.level = 2;
    sunken->data[0x3B] = 0x3D;
    CHECK(!ts2::sim::raisedSunkenTub(world, *sunken, upstairs));
    sunken->data[0x08] = 0x4000;
    CHECK((ts2::sim::raisedSunkenTub(world, *sunken, upstairs) == ts2::sim::Tile{10, 15, 2}));
    CHECK(!ts2::sim::raisedSunkenTub(world, *sunken, spot(10, 14, 0)));
}

void aNewMultiTileObjectIsSavedWithItsBlock() {
    ts2::objt::ObjectTypeTable types;
    ts2::objt::Entry entry;
    entry.guid = 0x3000;
    entry.index = 41;
    entry.flag = 1;
    types.entries.push_back(entry);
    ts2::sim::World world;
    auto lead = typed(0x3000);
    lead.fields[ts2::objd::field::kMultiTileMasterId] = 1;
    auto part = lead;
    part.fields[ts2::objd::field::kMultiTileSubIndex] = 0x0102;  // tile (1, 2) of the model
    part.fields[ts2::objd::field::kMultiTileLevel] = 1;           // on its second storey
    auto& leadObject = world.create(kObjectGroup, lead);
    auto& partObject = world.create(kObjectGroup, part);
    leadObject.x = 5 << 16;
    leadObject.y = 7 << 16;
    partObject.x = 4 << 16;
    partObject.y = 7 << 16;
    partObject.level = leadObject.level + 1;
    leadObject.data[ts2::sim::kLeadTileField] = static_cast<std::int16_t>(leadObject.id);
    partObject.data[ts2::sim::kLeadTileField] = static_cast<std::int16_t>(leadObject.id);
    const std::int16_t leadId = static_cast<std::int16_t>(leadObject.id), partId = static_cast<std::int16_t>(partObject.id);

    ts2::objm::MapRecord map;
    map.waits.assign(4, 0);
    ts2::dbpf::PackageImage package;
    package.resources = {
        ts2::dbpf::storeResource({ts2::types::kObjectMap, 0xFFFFFFFF, 1, 0}, ts2::objm::writeMapRecord(map)),
        ts2::dbpf::storeResource({ts2::types::kObjectTypeTable, 0xFFFFFFFF, 0, 0}, ts2::objt::write(types)),
    };
    package.dataOrder = {0, 1};
    const std::array<std::int16_t, ts2::simi::kGlobalCount> globals{};
    const ts2::sim::LotSaveCounts counts = ts2::sim::fillLotPackage(package, world, globals, 0, {}, nullptr);
    CHECK(counts.objectsAdded == 2 && counts.objectsUnnamed == 0);
    const auto found = std::find_if(package.resources.begin(), package.resources.end(), [&](const auto& r) {
        return r.key.type == ts2::types::kSavedObjectWithMaterial && r.key.instance == static_cast<std::uint32_t>(partId);
    });
    CHECK(found != package.resources.end());
    if (found == package.resources.end()) {
        return;
    }
    const auto bytes = found->compressed ? ts2::qfs::decompress(found->bytes) : found->bytes;
    const auto saved = ts2::xobj::parse(bytes, ts2::xobj::kWrittenVersion, ts2::xobj::RecordKind::ObjectWithMaterial);
    // A tile back from its lead along x and a storey up, tile (1, 2) of the model's second storey,
    // then the lead's id.
    std::vector<std::uint8_t> expected;
    for (const std::int32_t v : {-1, 0, 1, 1, 2, 1}) {
        for (int i = 0; i < 4; ++i) {
            expected.push_back(static_cast<std::uint8_t>(static_cast<std::uint32_t>(v) >> (8 * i)));
        }
    }
    expected.push_back(static_cast<std::uint8_t>(leadId));
    expected.push_back(static_cast<std::uint8_t>(leadId >> 8));
    CHECK(saved.tail && saved.tail->materialBlock == expected);
}

// A new object that gets no record, here a multi-tile part whose lead is gone, stays out of the
// object map. Its id can hold a record left from an object deleted long ago, which the game would
// read as this object's.
void savingALotListsOnlyNewObjectsWithARecord() {
    ts2::objt::ObjectTypeTable types;
    ts2::objt::Entry entry;
    entry.guid = 0x1000;
    entry.index = 40;
    types.entries.push_back(entry);
    entry.guid = 0x3000;
    entry.index = 41;
    entry.flag = 1;
    types.entries.push_back(entry);
    ts2::sim::World world;
    const std::int32_t wasId = world.create(kObjectGroup, typed(0x1000)).id;
    const std::int32_t madeId = world.create(kObjectGroup, typed(0x3000)).id;
    // A multi-tile part whose lead is gone has nothing to fill its record's last block from.
    world.find(static_cast<std::int16_t>(madeId))->data[ts2::sim::kLeadTileField] = 999;

    ts2::xobj::SavedObject record;
    record.version = ts2::xobj::kWrittenVersion;
    record.tail.emplace();
    record.tail->relationshipVersion = 3;
    ts2::objm::MapRecord map;
    map.objects = {{wasId, 40}};
    map.waits.assign(4, 0);
    const std::vector<std::uint8_t> leftover{9, 9, 9, 9};

    ts2::dbpf::PackageImage package;
    package.resources = {
        ts2::dbpf::storeResource({ts2::types::kObjectMap, 0xFFFFFFFF, 1, 0}, ts2::objm::writeMapRecord(map)),
        ts2::dbpf::storeResource({ts2::types::kObjectTypeTable, 0xFFFFFFFF, 0, 0}, ts2::objt::write(types)),
        ts2::dbpf::storeResource({ts2::types::kSavedObject, 0xFFFFFFFF, static_cast<std::uint32_t>(wasId), 0},
                                 ts2::xobj::write(record, ts2::xobj::RecordKind::Object)),
        ts2::dbpf::storeResource({ts2::types::kSavedObject, 0xFFFFFFFF, static_cast<std::uint32_t>(madeId), 0}, leftover),
    };
    package.dataOrder = {0, 1, 2, 3};
    const std::array<std::int16_t, ts2::simi::kGlobalCount> globals{};
    const ts2::sim::LotSaveCounts counts = ts2::sim::fillLotPackage(package, world, globals, 0, {}, nullptr);
    CHECK(counts.objects == 1 && counts.objectsAdded == 0 && counts.objectsUnnamed == 1 && counts.objectMap == 1);
    const auto body = [](const ts2::dbpf::StoredResource& resource) {
        return resource.compressed ? ts2::qfs::decompress(resource.bytes) : resource.bytes;
    };
    const auto written = ts2::objm::readMapRecord(body(package.resources[0]));
    CHECK(written && written->objects.size() == 1 && written->objects[0].first == wasId);
    CHECK(written && written->waitsWithObject == 1);
    CHECK(body(package.resources[3]) == leftover);
}

// Ids are reused. An object made at the id of one the lot was saved with, of another type, is a new
// object: the old object's record is not written with its state, and it gets its own. New objects of
// a type that lost an object are saved too, unless the lot made them as it loaded, which is the lot
// making a saved controller again.
void savingALotTellsReusedIdsApart() {
    ts2::objt::ObjectTypeTable types;
    ts2::objt::Entry entry;
    entry.guid = 0x1000;  // a lamp
    entry.index = 40;
    types.entries.push_back(entry);
    entry.guid = 0x6000;  // a plate
    entry.index = 41;
    types.entries.push_back(entry);
    entry.guid = 0x7000;  // a controller
    entry.index = 42;
    types.entries.push_back(entry);
    ts2::sim::World world;
    ts2::sim::SimObject& lamp = world.create(kObjectGroup, typed(0x1000));
    const std::int32_t lampId = lamp.id;
    const std::int32_t plateId = world.create(kObjectGroup, typed(0x6000)).id;
    ts2::sim::SimObject& eaten = world.create(kObjectGroup, typed(0x6000));
    const std::int32_t eatenId = eaten.id;
    ts2::sim::SimObject& gone = world.create(kObjectGroup, typed(0x7000));
    const std::int32_t goneId = gone.id;
    world.remove(lamp);
    world.remove(eaten);
    world.remove(gone);
    world.purge();
    ts2::sim::SimObject& newPlate = world.create(kObjectGroup, typed(0x6000));  // takes the lamp's id
    newPlate.data[0x20] = 66;
    const std::int32_t controllerId = world.create(kObjectGroup, typed(0x7000)).id;
    const std::int32_t laterPlateId = world.create(kObjectGroup, typed(0x6000)).id;
    CHECK(newPlate.id == lampId);

    const auto recordWith = [](std::size_t attributes, std::int16_t data20) {
        ts2::xobj::SavedObject record;
        record.version = ts2::xobj::kWrittenVersion;
        record.attributes.assign(attributes, 0);
        record.data[0x20] = data20;
        record.tail.emplace();
        record.tail->relationshipVersion = 3;
        return ts2::xobj::write(record, ts2::xobj::RecordKind::Object);
    };
    ts2::objm::MapRecord map;
    map.objects = {{lampId, 40}, {plateId, 41}, {eatenId, 41}, {goneId, 42}};
    map.waits.assign(16, 0);
    ts2::dbpf::PackageImage package;
    package.resources = {
        ts2::dbpf::storeResource({ts2::types::kObjectMap, 0xFFFFFFFF, 1, 0}, ts2::objm::writeMapRecord(map)),
        ts2::dbpf::storeResource({ts2::types::kObjectTypeTable, 0xFFFFFFFF, 0, 0}, ts2::objt::write(types)),
        ts2::dbpf::storeResource({ts2::types::kSavedObject, 0xFFFFFFFF, static_cast<std::uint32_t>(lampId), 0}, recordWith(12, 11)),
        ts2::dbpf::storeResource({ts2::types::kSavedObject, 0xFFFFFFFF, static_cast<std::uint32_t>(plateId), 0}, recordWith(8, 22)),
        ts2::dbpf::storeResource({ts2::types::kSavedObject, 0xFFFFFFFF, static_cast<std::uint32_t>(eatenId), 0}, recordWith(8, 33)),
        ts2::dbpf::storeResource({ts2::types::kSavedObject, 0xFFFFFFFF, static_cast<std::uint32_t>(goneId), 0}, recordWith(8, 44)),
    };
    package.dataOrder = {0, 1, 2, 3, 4, 5};
    ts2::sim::TypeOwners owners;
    owners.madeAsLoaded = {static_cast<std::int16_t>(controllerId)};
    const std::array<std::int16_t, ts2::simi::kGlobalCount> globals{};
    const ts2::sim::LotSaveCounts counts = ts2::sim::fillLotPackage(package, world, globals, 0, owners, nullptr);
    CHECK(counts.objects == 1 && counts.objectsAdded == 2 && counts.objectsRemade == 1);
    const auto body = [](const ts2::dbpf::StoredResource& resource) {
        return resource.compressed ? ts2::qfs::decompress(resource.bytes) : resource.bytes;
    };
    const auto written = ts2::objm::readMapRecord(body(package.resources[0]));
    std::map<std::int32_t, std::int32_t> listed;
    if (written) {
        listed.insert(written->objects.begin(), written->objects.end());
    }
    CHECK(listed.size() == 3 && listed[lampId] == 41 && listed[plateId] == 41 && listed[laterPlateId] == 41);
    CHECK(!listed.contains(controllerId));  // freed ids are given out lowest first, so it took the eaten plate's
    // The lamp's id now holds the new plate's record, started from the other plate's.
    const auto atLampId = ts2::xobj::parse(body(package.resources[2]), ts2::xobj::kWrittenVersion, ts2::xobj::RecordKind::Object);
    CHECK(atLampId.attributes.size() == 8 && atLampId.data[0x20] == 66);
}

// A type with an object whose stack stays as it was loaded keeps the values it was loaded with in
// the type table, so the game resets that object rather than resume places in trees that changed.
void savingALotKeepsStaleTypesValues() {
    ts2::objt::ObjectTypeTable types;
    ts2::objt::Entry entry;
    entry.guid = 0x1000;
    entry.index = 40;
    entry.unknown = {1, 2, 3, 4, 5, 6, 7, 8, 0, 0};
    types.entries.push_back(entry);
    ts2::sim::World world;
    ts2::sim::SimObject& object = world.create(kObjectGroup, typed(0x1000));
    ts2::sim::Frame frame;
    frame.codeOwner = 0x7F999999;  // code whose group no entry of the table holds
    object.thread.frames.push_back(frame);
    ts2::xobj::SavedObject record;
    record.version = ts2::xobj::kWrittenVersion;
    record.attributes.assign(8, 0);
    record.tail.emplace();
    record.tail->relationshipVersion = 3;
    ts2::objm::MapRecord map;
    map.objects = {{object.id, 40}};
    map.waits.assign(4, 0);
    ts2::dbpf::PackageImage package;
    package.resources = {
        ts2::dbpf::storeResource({ts2::types::kObjectMap, 0xFFFFFFFF, 1, 0}, ts2::objm::writeMapRecord(map)),
        ts2::dbpf::storeResource({ts2::types::kObjectTypeTable, 0xFFFFFFFF, 0, 0}, ts2::objt::write(types)),
        ts2::dbpf::storeResource({ts2::types::kSavedObject, 0xFFFFFFFF, static_cast<std::uint32_t>(object.id), 0},
                                 ts2::xobj::write(record, ts2::xobj::RecordKind::Object)),
    };
    package.dataOrder = {0, 1, 2};
    ts2::sim::TypeOwners owners;
    owners.savedValues[0x1000] = {0x00120034, 0x00200040, 5, 6};
    const std::array<std::int16_t, ts2::simi::kGlobalCount> globals{};
    const ts2::sim::LotSaveCounts counts = ts2::sim::fillLotPackage(package, world, globals, 0, owners, nullptr);
    CHECK(counts.stacksKept == 1 && counts.typeTable == 1);
    const auto& stored = package.resources[1];
    const auto written = ts2::objt::parse(stored.compressed ? ts2::qfs::decompress(stored.bytes) : stored.bytes);
    CHECK(written.entries.size() == 1 && written.entries[0].unknown == entry.unknown);
}

// Ids a save has to make go on from the simulator's id counter (global 0x24), which is past every id
// it gave out, and the save leaves the counter as it is. A number at the highest there is, which only
// a broken file holds, starts the count again at 1.
void savingALotKeepsInteractionIdsApart() {
    ts2::objt::ObjectTypeTable types;
    ts2::objt::Entry entry;
    entry.guid = 0x51515151;
    entry.index = 40;
    entry.kind = ts2::objt::kPersonKind;
    types.entries.push_back(entry);
    ts2::sim::World world;
    ts2::sim::SimObject& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    ts2::sim::QueuedInteraction now;
    now.object = sim.id;
    now.name = "Dance";
    sim.running = ts2::sim::Boxed<ts2::sim::QueuedInteraction>(now);

    ts2::xobj::SavedObject record;
    record.version = ts2::xobj::kWrittenVersion;
    record.attributes.assign(8, 0);
    record.tail.emplace();
    record.tail->relationshipVersion = 3;
    record.person.emplace();
    record.person->version = 2;
    record.person->personData.assign(ts2::xobj::kPersonDataCount, 0);
    auto& state = record.person->state;
    state.running.index = -1;
    state.running.iconObject = -1;
    state.running.id = 500;  // a blank holding the lot's highest id
    state.running.linkId = 500;
    state.interrupted.number = INT32_MAX;
    state.interrupted.id = 7;
    ts2::objm::MapRecord map;
    map.objects = {{sim.id, 40}};
    map.waits.assign(4, 0);
    ts2::dbpf::PackageImage package;
    package.resources = {
        ts2::dbpf::storeResource({ts2::types::kObjectMap, 0xFFFFFFFF, 1, 0}, ts2::objm::writeMapRecord(map)),
        ts2::dbpf::storeResource({ts2::types::kObjectTypeTable, 0xFFFFFFFF, 0, 0}, ts2::objt::write(types)),
        ts2::dbpf::storeResource({ts2::types::kSavedPerson, 0xFFFFFFFF, static_cast<std::uint32_t>(sim.id), 0},
                                 ts2::xobj::write(record, ts2::xobj::RecordKind::Person)),
    };
    package.dataOrder = {0, 1, 2};
    std::array<std::int16_t, ts2::simi::kGlobalCount> globals{};
    globals[0x24] = 501;
    const ts2::sim::LotSaveCounts counts = ts2::sim::fillLotPackage(package, world, globals, 0, {}, nullptr);
    CHECK(counts.objects == 1 && counts.lastLinkId == 501 && globals[0x24] == 501);
    const auto& stored = package.resources[2];
    const auto written = ts2::xobj::parse(stored.compressed ? ts2::qfs::decompress(stored.bytes) : stored.bytes,
                                          ts2::xobj::kWrittenVersion, ts2::xobj::RecordKind::Person);
    CHECK(written.person && written.person->state.running.number == 1 && written.person->state.running.name == "Dance");
    CHECK(written.person && ts2::xobj::isBlank(written.person->state.interrupted) && written.person->state.interrupted.id == 501);
}

// Link numbers and the number an interaction takes as it starts come from the simulator's id
// counter, as the game's do, and a blank interaction keeps the one it was given when it was made.
void interactionIdsComeFromTheSimulatorCounter() {
    std::array<std::int16_t, ts2::simi::kGlobalCount> globals{};
    globals[0x24] = -1;  // 65535, the last before the counter wraps
    ts2::sim::QueuedInteraction pushed;
    CHECK(ts2::sim::ownLinkId(globals, pushed) == 65535 && pushed.linkedId == 65535 && globals[0x24] == 0);
    ts2::sim::QueuedInteraction other;
    CHECK(ts2::sim::ownLinkId(globals, other) == 1 && globals[0x24] == 2);  // 0 is never given out
    ts2::sim::World world;
    ts2::sim::SimObject& sim = world.create(kObjectGroup, typed(0x1000, ts2::sim::kPersonType));
    ts2::sim::QueuedInteraction alone;
    ts2::sim::vm_detail::startRunning(sim, alone, globals);
    CHECK(sim.running->linkId == 2 && sim.running->linkedId == 2 && globals[0x24] == 3);
    ts2::sim::vm_detail::startRunning(sim, other, globals);  // a linked one keeps its numbers
    CHECK(sim.running->linkId == 1 && globals[0x24] == 3);
}

// Each person type with no neighbor gets one, in the order of the definition list, as the game's
// neighborhood load gives them: the next free id, life stage 19 and nothing else. Other types and
// a person type with a neighbor get none.
void personTypesWithoutANeighborGetOne() {
    MemoryCodeSource code;
    code.addObjectType(kObjectGroup, typed(0x745B11D1, ts2::sim::kPersonType));
    code.addObjectType(kObjectGroup, typed(0x13269F2D, ts2::sim::kPersonType));
    code.addObjectType(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    code.addObjectType(kObjectGroup, typed(0x22222222));
    code.definitionGuids = {0x745B11D1, 0x22222222, 0x51515151, 0x13269F2D, 0x745B11D1};
    ts2::sim::World world;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {1, 2};
    hood->neighbors[1].guid = 0x51515151;
    hood->neighbors[2].guid = 0x33333333;
    hood->nextNeighborId = std::int16_t{2};
    world.setNeighborhood(hood);
    ts2::sim::addTypeNeighbors(world, code);
    CHECK(world.neighbors()->size() == 4 && world.neighborIdWithGuid(0x745B11D1) == 3 && world.neighborIdWithGuid(0x13269F2D) == 4);
    const ts2::sim::SavedNeighbor* made = world.neighbor(3);
    CHECK(made != nullptr && made->forType && made->personData.size() == 231 && made->personData[0x3A] == 19 &&
          std::count(made->personData.begin(), made->personData.end(), 0) == 230);
    CHECK(world.addedNeighbors().contains(3) && world.neighborIdWithGuid(0x22222222) == 0);
}

void theHighestNeighborOfAGuidCounts() {
    ts2::sim::World world;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {5, 7, 9};
    hood->neighbors[5].guid = 0x51515151;
    hood->neighbors[7].guid = 0;
    hood->neighbors[9].guid = 0x51515151;
    world.setNeighborhood(hood);
    CHECK(world.neighborIdWithGuid(0x51515151) == 9 && world.neighborIdWithGuid(0) == 0);
}

void anUnlinkedSimLosesItsBusinesses() {
    ts2::sim::World world;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {3, 4};
    for (const std::int16_t id : {std::int16_t{3}, std::int16_t{4}}) {
        hood->neighbors[id].guid = 0x100u + static_cast<std::uint32_t>(id);
        hood->neighbors[id].personData.assign(231, 0);
    }
    hood->lotOwners = {{20, 3}, {21, 4}, {22, 3}};
    world.setNeighborhood(hood);
    world.unlinkNeighbor(3);
    CHECK(world.placedLotOwner(20) == 0 && world.placedLotOwner(21) == 4 && world.placedLotOwner(22) == 0);
    CHECK(world.lotChanges().size() == 2 && world.lotChanges().at(20).flagsCleared == 0x40 && world.lotChanges().at(22).flagsCleared == 0x40);
}

// A save refuses while a Sim made this run is on the lot, as only the lot is written and the game
// would load that Sim with no neighbor behind it. A Sim the neighborhood had saves.
// A save writes each Sim on the lot into its description in the neighborhood: the person data the
// game's description takes from the Sim, and its own for the lot-only fields, as the neighbor's
// working copy holds them.
void savingALotWritesTheSimsDescriptions() {
    ts2::sim::World world;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {9};
    hood->neighbors[9] = {};
    hood->neighbors[9].guid = 0x51515151;
    hood->neighbors[9].personData.assign(231, 7);
    world.setNeighborhood(hood);
    ts2::sim::SimObject& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    sim.personData[0x6D] = 1234;  // the current interaction's id, which the description takes
    sim.personData[0x1F] = 9;     // the neighbor id, which it does not
    (*world.neighborPersonData(9))[0x50] = 55;  // set by a script while the lot ran
    ts2::sdsc::Record record;
    record.personData.fill(7);
    record.neighborId = 9;
    record.guid = 0x51515151;
    ts2::dbpf::PackageImage neighborhood;
    neighborhood.resources = {ts2::dbpf::storeResource({ts2::sdsc::kType, 0xFFFFFFFF, 9, 0}, ts2::sdsc::writeRecord(record))};
    neighborhood.dataOrder = {0};
    const ts2::sim::HoodSaveCounts counts = ts2::sim::fillNeighborhoodPackage(neighborhood, {}, 1, world, {});
    const auto& stored = neighborhood.resources[0];
    const auto written = ts2::sdsc::readRecord(stored.compressed ? ts2::qfs::decompress(stored.bytes) : stored.bytes);
    CHECK(counts.descriptions == 1 && written && written->personData[0x6D] == 1234 && written->personData[0x1F] == 7 &&
          written->personData[0x50] == 55 && written->personData[0x02] == 0);
}

void aSavedSimKeepsSkillsAndJob() {
    ts2::sim::World world;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {9};
    hood->neighbors[9].guid = 0x51515151;
    hood->neighbors[9].personData.assign(231, 7);
    world.setNeighborhood(hood);
    ts2::sim::SimObject& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    const std::vector<std::int16_t> description(231, 7);
    for (std::size_t i = 0; i < 231; ++i) {
        sim.personData[i] = static_cast<std::int16_t>(1000 + i);
    }
    const std::vector<std::int16_t> own(sim.personData.begin(), sim.personData.end());
    const auto saved = ts2::sim::savedDescriptionPersonData(description, own);
    ts2::sim::takeNeighborPersonData(sim, 9, saved);
    for (const std::size_t shared : {0x09, 0x0A, 0x0B, 0x14, 0x38, 0x39, 0xD0}) {
        CHECK(saved[shared] == own[shared] && sim.personData[shared] == own[shared]);
    }
    for (const std::size_t onLot : {0x1F, 0x23, 0x40, 0x9A, 0x9E, 0xB3}) {
        CHECK(saved[onLot] == 7);
    }
}

void lostSkillsComeBackFromTheLot() {
    const auto linked = [](std::int16_t lotCooking, std::int16_t lotJobLevel, std::int16_t lotCleaning) {
        ts2::sim::World world;
        auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
        hood->neighborIds = {9};
        hood->neighbors[9].guid = 0x51515151;
        hood->neighbors[9].personData.assign(231, 0);
        hood->neighbors[9].personData[0x0A] = 300;
        hood->neighbors[9].personData[0x39] = 4;
        world.setNeighborhood(hood);
        ts2::sim::SimObject& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
        std::ranges::fill(sim.personData, std::int16_t{0});
        sim.personData[0x0A] = lotCooking;
        sim.personData[0x39] = lotJobLevel;
        sim.personData[0x09] = lotCleaning;
        ts2::sim::linkSimsToNeighbors(world);
        CHECK(world.neighborPersonValue(9, 0x0A) == sim.personData[0x0A]);
        return std::vector<std::int16_t>{sim.personData[0x0A], sim.personData[0x39]};
    };
    CHECK((linked(700, 5, 0) == std::vector<std::int16_t>{700, 5}));
    CHECK((linked(100, 5, 0) == std::vector<std::int16_t>{300, 5}));
    CHECK((linked(700, 5, 100) == std::vector<std::int16_t>{300, 4}));
}

void aSaveWritesFamiliesMadeInPlay() {
    ts2::sim::World world;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {9, 10};
    hood->neighbors[9].guid = 0x109;
    hood->neighbors[10].guid = 0x10A;
    hood->familyRanks[40] = 7;
    hood->emptyFamilies = {3};
    world.setNeighborhood(hood);
    const auto made = world.makeFamily("Rai", false, 20000);
    CHECK(world.savedNeighborhood()->familyRanks.at(1) == 8);
    CHECK(made == 1u);
    world.addFamilyMember(1, 0x109);
    world.addFamilyMember(1, 0x10A);
    ts2::dbpf::PackageImage neighborhood;
    ts2::sim::fillNeighborhoodPackage(neighborhood, {}, 1, world, {}, std::set<std::int16_t>{10});
    ts2::sim::fillNeighborhoodPackage(neighborhood, {}, 1, world, {}, std::set<std::int16_t>{10});
    std::vector<ts2::fami::Family> families;
    for (const auto& r : neighborhood.resources) {
        if (r.key.type == ts2::fami::kType) {
            CHECK(r.key.instance == 1);
            families.push_back(ts2::fami::parse(ts2::sim::hoodsave::bodyOf(r)));
        }
    }
    CHECK(families.size() == 1);
    if (families.size() == 1) {
        CHECK(families[0].members == std::vector<std::uint32_t>{0x109} && families[0].funds == 20000 && families[0].funds2 == 20000);
        CHECK(families[0].lot == 0 && families[0].value8 == 1);
    }
    world.removeFamily(1);
    CHECK(world.madeFamilies().empty() && world.makeFamily("Rai", true, 0) == 2u && world.studentHousehold(2));
    CHECK(world.makeFamily("Rai", false, 0) == 4u);
}

void aSaveLetsGoOfAnUnlinkedSim() {
    ts2::sim::World world;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    ts2::dbpf::PackageImage neighborhood;
    const std::map<std::int16_t, std::vector<std::uint32_t>> lists{{3, {4}}, {4, {3, 6}}, {6, {4}}};
    for (const auto& [id, list] : lists) {
        hood->neighborIds.insert(id);
        hood->neighbors[id].guid = 0x100u + static_cast<std::uint32_t>(id);
        hood->neighbors[id].personData.assign(231, 0);
        hood->neighbors[id].personData[0x3D] = 9;
        hood->neighbors[id].relationshipTable = list;
        ts2::sdsc::Record record;
        record.neighborId = id;
        record.guid = hood->neighbors[id].guid;
        record.personData[0x3D] = 9;
        record.relationships = list;
        neighborhood.resources.push_back(ts2::dbpf::storeResource({ts2::sdsc::kType, 0xFFFFFFFF, static_cast<std::uint32_t>(id), 0}, ts2::sdsc::writeRecord(record)));
    }
    using Pair = std::pair<std::int16_t, std::int16_t>;
    const auto pair = [](int from, int to) { return Pair{static_cast<std::int16_t>(from), static_cast<std::int16_t>(to)}; };
    for (const auto& [from, to] : {pair(3, 4), pair(4, 3), pair(4, 6), pair(6, 4), pair(6, 3)}) {
        if (from != 6 || to != 3) {
            hood->relationships[std::pair{from, to}] = {5};
        }
        const auto instance = static_cast<std::uint32_t>(from) << 16 | static_cast<std::uint32_t>(to);
        neighborhood.resources.push_back(ts2::dbpf::storeResource({ts2::srel::kType, 0xFFFFFFFF, instance, 0}, ts2::srel::writeRecord({{5}})));
    }
    for (std::size_t i = 0; i < neighborhood.resources.size(); ++i) {
        neighborhood.dataOrder.push_back(i);
    }
    world.setNeighborhood(hood);
    world.unlinkNeighbor(3);
    ts2::sim::fillNeighborhoodPackage(neighborhood, {}, 1, world, {});
    std::vector<std::uint32_t> relationships;
    std::map<std::uint32_t, ts2::sdsc::Record> sims;
    for (const auto& r : neighborhood.resources) {
        if (r.key.type == ts2::srel::kType) {
            relationships.push_back(r.key.instance);
        } else {
            sims[r.key.instance] = ts2::sdsc::readRecord(r.compressed ? ts2::qfs::decompress(r.bytes) : r.bytes).value_or(ts2::sdsc::Record{});
        }
    }
    CHECK(relationships == std::vector<std::uint32_t>({0x40006, 0x60004, 0x60003}));
    CHECK(sims[3].relationships.empty() && sims[3].personData[0xA5] == 1 && sims[3].personData[0x3D] == 0);
    CHECK(sims[4].relationships == std::vector<std::uint32_t>({6}) && sims[4].personData[0x3D] == 9);
    CHECK(sims[6].relationships == std::vector<std::uint32_t>({4}));
}

void savingALotWritesTheWeather() {
    ts2::weather::Weather saved;
    saved.version = ts2::weather::kWrittenVersion;
    saved.name = "WeatherInfo for neighborhood Strangetown";
    saved.values[ts2::weather::Weather::kTemperature] = 20;
    const std::vector<std::uint8_t> old = {2, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                           0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->lotOwners = {{1, 5}};
    ts2::sim::World world;
    world.setNeighborhood(hood);
    world.setLotNumber(1);
    world.weather() = saved;
    world.weather().values[ts2::weather::Weather::kSeason] = 2;
    world.weather().values[ts2::weather::Weather::kPrecipitationType] = 2;
    ts2::dbpf::PackageImage neighborhood;
    neighborhood.resources = {ts2::dbpf::storeResource(ts2::weather::kNeighborhoodKey, ts2::weather::write(saved)),
                              ts2::dbpf::storeResource({ts2::weather::kType, 0xFFFFFFFF, 2, 0}, old)};
    neighborhood.dataOrder = {0, 1};
    const ts2::sim::HoodSaveCounts counts = ts2::sim::fillNeighborhoodPackage(neighborhood, {}, 1, world, {});
    const auto body = [&](std::size_t i) {
        const auto& stored = neighborhood.resources[i];
        return stored.compressed ? ts2::qfs::decompress(stored.bytes) : stored.bytes;
    };
    const auto written = ts2::weather::parse(body(0));
    CHECK(counts.weather && written.name == saved.name && written.values == world.weather().values && body(1) == old);

    world.setLotNumber(2);
    CHECK(!ts2::sim::fillNeighborhoodPackage(neighborhood, {}, 2, world, {}).weather);
}

// A save writes the inventories scripts changed into the neighborhood record: the token a birth
// takes from the parent is gone, and a new Sim's inventory goes in by its id, as the game keeps each
// list in ascending order. Untouched inventories stay as they were.
void savingALotWritesTheChangedInventories() {
    ts2::ngbh::Record saved;
    saved.global.version = ts2::ngbh::kInventoryVersion;
    const ts2::xobj::Token pregnancy{0xED4CB1A4, 0, 0, 0, 0, {9, 361}};
    saved.neighbors = {{248, {ts2::ngbh::kInventoryVersion, {}, {pregnancy}}}, {300, {ts2::ngbh::kInventoryVersion, {}, {pregnancy}}}};
    const std::vector<std::uint8_t> bytes = ts2::ngbh::writeRecord(saved);
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->record = std::make_shared<ts2::ngbh::Neighborhood>(ts2::ngbh::parse(bytes));
    ts2::sim::World world;
    world.setNeighborhood(hood);
    world.inventory(ts2::sim::InventoryKind::Neighbor, 248)->singular.clear();
    world.inventory(ts2::sim::InventoryKind::Neighbor, 269)->singular.push_back(
        std::make_shared<ts2::sim::InventoryToken>(ts2::sim::InventoryToken{0x33F6E0FB, 0, 0, 0, 0, {1}}));
    ts2::dbpf::PackageImage neighborhood;
    neighborhood.resources = {ts2::dbpf::storeResource({ts2::ngbh::kType, 0xFFFFFFFF, 1, 0}, bytes)};
    neighborhood.dataOrder = {0};
    const ts2::sim::HoodSaveCounts counts = ts2::sim::fillNeighborhoodPackage(neighborhood, {}, 1, world, {});
    const auto& stored = neighborhood.resources[0];
    const auto written = ts2::ngbh::readRecord(stored.compressed ? ts2::qfs::decompress(stored.bytes) : stored.bytes);
    CHECK(counts.inventories == 2 && written && written->neighbors.size() == 3);
    CHECK(written->neighbors[0].first == 248 && written->neighbors[0].second.singular.empty());
    CHECK(written->neighbors[1].first == 269 && written->neighbors[1].second.singular.size() == 1 &&
          written->neighbors[1].second.singular[0].guid == 0x33F6E0FB && written->neighbors[1].second.version == ts2::ngbh::kInventoryVersion);
    CHECK(written->neighbors[2].first == 300 && written->neighbors[2].second.singular.size() == 1);
}

void savingALotDropsADeletedFamily() {
    ts2::ngbh::Record record;
    record.global.version = ts2::ngbh::kInventoryVersion;
    record.families = {{std::int16_t{4}, {ts2::ngbh::kInventoryVersion, {}, {}}}, {std::int16_t{6}, {ts2::ngbh::kInventoryVersion, {}, {}}}};
    const std::vector<std::uint8_t> bytes = ts2::ngbh::writeRecord(record);
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->record = std::make_shared<ts2::ngbh::Neighborhood>(ts2::ngbh::parse(bytes));
    hood->familyLots = {{4, 0}, {6, 1}};
    ts2::sim::World world;
    world.setNeighborhood(hood);
    world.removeFamily(4);
    const auto wardrobeOf = [&](std::int16_t family, std::uint32_t first) {
        ts2::dbpf::PackageImage made;
        ts2::sim::addWardrobe(made, family, std::vector<ts2::scenegraph::Link>{{0xEBCF3E27, 0x2C17B74A, 1, 0}}, first, [](const auto&) { return 1u; });
        return made;
    };
    ts2::dbpf::PackageImage neighborhood = wardrobeOf(4, 100);
    const std::size_t wardrobe = neighborhood.resources.size();
    neighborhood.resources.push_back(ts2::dbpf::storeResource({ts2::ngbh::kType, 0xFFFFFFFF, 1, 0}, bytes));
    for (const std::uint32_t family : {4u, 6u}) {
        neighborhood.resources.push_back(ts2::dbpf::storeResource({ts2::fami::kType, 0xFFFFFFFF, family, 0}, std::vector<std::uint8_t>{1, 2, 3}));
    }
    neighborhood.dataOrder.clear();
    for (std::size_t i = 0; i < neighborhood.resources.size(); ++i) {
        neighborhood.dataOrder.push_back(i);
    }
    ts2::sim::fillNeighborhoodPackage(neighborhood, {}, 1, world, {});
    CHECK(wardrobe > 0 && neighborhood.resources.size() == 2);
    const auto& stored = neighborhood.resources[0];
    const auto written = ts2::ngbh::readRecord(stored.compressed ? ts2::qfs::decompress(stored.bytes) : stored.bytes);
    CHECK(written && written->families.size() == 1 && written->families[0].first == 6);
    CHECK(neighborhood.resources[1].key.type == ts2::fami::kType && neighborhood.resources[1].key.instance == 6);
}

void familyHomeFlagsAreSaved() {
    ts2::fami::Family family;
    family.flags = 0x15;
    ts2::dbpf::PackageImage neighborhood;
    neighborhood.resources.push_back(ts2::dbpf::storeResource({ts2::fami::kType, 0xFFFFFFFF, 6, 0}, ts2::fami::write(family)));
    neighborhood.dataOrder = {0};
    ts2::sim::World world;
    world.setNeighborhood(std::make_shared<ts2::sim::SavedNeighborhood>());
    const auto saved = [&] {
        ts2::sim::fillNeighborhoodPackage(neighborhood, {}, 1, world, {});
        return ts2::fami::parse(ts2::sim::hoodsave::bodyOf(neighborhood.resources[0])).flags;
    };
    CHECK(saved() == 0x15);
    world.setFamilyHomeFlags(6, ts2::sim::World::kHasBaby | ts2::sim::World::kHasComputer);
    CHECK(saved() == 0x1E);
}

// Bulldozing a lot gives its graves another: a living relative's house first, else a community lot
// of the same neighborhood, else none. Graves of other lots and of another neighborhood's lot of the
// same number stay.
void bulldozingALotMovesItsGraves() {
    constexpr std::uint32_t kGrave = 0xCF6FF511;
    using ts2::famt::TieType;
    ts2::content::Neighborhood hood;
    hood.lotIds = {4, 5, 6, 7};
    hood.lotTypes = {{4, std::uint8_t{0}}, {5, std::uint8_t{0}}, {6, std::uint8_t{1}}, {7, std::uint8_t{1}}};
    hood.lotNeighborhoods = {{4, 2}, {5, 2}, {6, 9}, {7, 2}};
    const auto person = [&](std::int16_t id, std::int16_t family, bool dead) {
        auto& data = hood.neighbors[id].personData;
        data.assign(ts2::sim::kNeighborPersonDataCount, 0);
        data[0x3D] = family;
        data[0x44] = dead ? 1 : 0;
    };
    person(20, 1, true);   // the spouse is dead too
    person(21, 1, false);  // a child
    hood.families[1].lot = 5;
    hood.familyTies[10] = {{static_cast<std::uint32_t>(TieType::Child), 21}, {static_cast<std::uint32_t>(TieType::Spouse), 20}};
    ts2::ngbh::Record saved;
    saved.global.version = ts2::ngbh::kInventoryVersion;
    const auto grave = [&](std::int16_t lot, std::int16_t sim, std::int16_t neighborhood) {
        saved.global.singular.push_back({kGrave, 0, 0, 0, 0, {lot, sim, 3, 1, neighborhood, 12, 13, 0, 2}});
    };
    grave(4, 10, 2);
    grave(4, 11, 2);
    grave(5, 12, 2);
    grave(4, 13, 9);
    ts2::dbpf::PackageImage package;
    package.resources = {ts2::dbpf::storeResource({ts2::ngbh::kType, 0xFFFFFFFF, 1, 0}, ts2::ngbh::writeRecord(saved))};
    package.dataOrder = {0};
    const ts2::dbpf::PackageImage before = package;
    const auto graves = [](const ts2::dbpf::PackageImage& image) {
        const auto& stored = image.resources[0];
        return ts2::ngbh::readRecord(stored.compressed ? ts2::qfs::decompress(stored.bytes) : stored.bytes)->global.singular;
    };
    using Properties = std::vector<std::int16_t>;
    CHECK(ts2::sim::moveGraves(package, hood, 4, nullptr) == std::size_t{2});
    auto now = graves(package);
    CHECK((now[0].properties == Properties{5, 10, 3, 1, 2, -1, 13, 0, 2}));
    CHECK((now[1].properties == Properties{7, 11, 3, 1, 2, -1, 13, 0, 2}));
    CHECK((now[2].properties == Properties{5, 12, 3, 1, 2, 12, 13, 0, 2}));
    CHECK((now[3].properties == Properties{4, 13, 3, 1, 9, 12, 13, 0, 2}));
    hood.lotTypes.erase(7);
    package = before;
    CHECK(ts2::sim::moveGraves(package, hood, 4, nullptr) == std::size_t{2});
    now = graves(package);
    CHECK((now[1].properties == Properties{-1, 11, 3, 1, -1, -1, 13, 0, 2}));
    CHECK(!ts2::sim::moveGraves(package, hood, 8, nullptr));
}

// A lot never opened has its graves only in its own package. Bulldozing it lists them by their Sims'
// ids, translated when the lot was brought in from elsewhere. A living Sim's grave, one listed
// already and one the translation lacks are left out.
void bulldozingAnUnopenedLotFindsItsGraves() {
    ts2::content::Neighborhood hood;
    hood.lotIds = {4, 7};
    hood.lotTypes = {{4, std::uint8_t{0}}, {7, std::uint8_t{1}}};
    hood.lotNeighborhoods = {{4, 2}, {7, 2}};
    for (const std::int16_t id : std::array<std::int16_t, 4>{10, 11, 12, 13}) {
        hood.neighbors[id].personData.assign(ts2::sim::kNeighborPersonDataCount, 0);
        hood.neighbors[id].personData[0x44] = id == 11 ? 0 : 1;
    }
    ts2::content::Lot saved;
    const auto object = [&](std::uint32_t guid, std::int16_t sim) {
        ts2::content::LotObject added;
        added.type.emplace().guid = guid;
        added.state.attributes = {1, sim};
        added.state.data[1] = 6;
        saved.objects.push_back(std::move(added));
    };
    object(0x0DB66F06, 10);
    object(0x0DB66F06, 11);
    object(0xCDB66B3F, 12);
    object(0x12345678, 13);
    ts2::ngbh::Record record;
    record.global.version = ts2::ngbh::kInventoryVersion;
    record.global.singular.push_back({0xCF6FF511, 0, 0, 0, 0, {7, 12, 0, 1, 2, 5, 5, 0, 0}});
    ts2::dbpf::PackageImage package;
    package.resources = {ts2::dbpf::storeResource({ts2::ngbh::kType, 0xFFFFFFFF, 1, 0}, ts2::ngbh::writeRecord(record))};
    package.dataOrder = {0};
    const ts2::dbpf::PackageImage before = package;
    const auto graves = [](const ts2::dbpf::PackageImage& image) {
        const auto& stored = image.resources[0];
        return ts2::ngbh::readRecord(stored.compressed ? ts2::qfs::decompress(stored.bytes) : stored.bytes)->global.singular;
    };
    using Properties = std::vector<std::int16_t>;
    CHECK(ts2::sim::moveGraves(package, hood, 4, &saved) == std::size_t{1});
    auto now = graves(package);
    CHECK(now.size() == 2 && (now[1].properties == Properties{7, 10, 2, 1, 2, -1, 0, 0, 6}));
    saved.importSignatures = {1};
    package = before;
    CHECK(ts2::sim::moveGraves(package, hood, 4, &saved) == std::size_t{0});
    saved.neighborRemap.emplace().neighborIds = {{10, 13}};
    CHECK(ts2::sim::moveGraves(package, hood, 4, &saved) == std::size_t{1});
    now = graves(package);
    CHECK(now.size() == 2 && now[1].properties[1] == 13);
}

void aTripToAShopStartsANewDay() {
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {8, 9};
    hood->businesses[12] = ts2::business::Business{.customers = {{8, {}}, {30, {}}}, .employees = {{31, {}}}};
    const auto days = [&](const ts2::sim::World::LotTrip& trip) {
        ts2::sim::World world;
        world.setNeighborhood(hood);
        world.setLotNumber(12);
        world.startBusinessDay(trip);
        return world.business(12)->periods.size();
    };
    CHECK(days({}) == 1 && days({.onTrip = true}) == 2 && days({.onTrip = true, .ownsLot = true}) == 2);
    hood->visitedLots = {12};
    CHECK(days({.onTrip = true}) == 2 && days({.onTrip = true, .ownsLot = true}) == 1);
    ts2::sim::World world;
    world.setNeighborhood(hood);
    world.dropUnknownFromBusiness(12);
    CHECK(world.business(12)->customers.size() == 1 && world.business(12)->customers.contains(8) && world.business(12)->employees.empty());
}

void aTemplatesShopsFindTheirOwners() {
    ts2::nhood::LotDescriptionRecord owned, sold;
    owned.id = 307;
    owned.owner = 26;
    sold.id = 308;
    sold.owner = 27;
    ts2::business::Business shop;
    shop.rank = 3;
    shop.customers = {{63, {.loyalty = 5}}, {64, {}}};
    shop.employees = {{65, {}}};
    ts2::dbpf::PackageImage made;
    made.resources = {ts2::dbpf::storeResource({ts2::nhood::kLotDescriptionType, 0xFFFFFFFF, 307, 0}, ts2::nhood::writeLotDescriptionRecord(owned)),
                      ts2::dbpf::storeResource({ts2::nhood::kLotDescriptionType, 0xFFFFFFFF, 308, 0}, ts2::nhood::writeLotDescriptionRecord(sold)),
                      ts2::dbpf::storeResource({ts2::business::kType, 0xFFFFFFFF, 3, 0}, ts2::business::write(shop)),
                      ts2::dbpf::storeResource({ts2::business::kType, 0xFFFFFFFF, 9, 0}, ts2::business::write(shop))};
    made.dataOrder = {0, 1, 2, 3};
    std::map<std::int16_t, std::int16_t> neighbors;
    neighbors[26] = 1844;
    neighbors[63] = 1850;
    neighbors[65] = 1884;
    ts2::sim::moveLotOwners(made, {{3, 307}, {4, 308}}, neighbors);
    CHECK(made.resources.size() == 3);
    const auto body = [&](std::size_t i) {
        const auto& r = made.resources[i];
        return r.compressed ? ts2::qfs::decompress(r.bytes) : r.bytes;
    };
    CHECK(ts2::nhood::readLotDescriptionRecord(body(0))->owner == 1844 && ts2::nhood::readLotDescriptionRecord(body(1))->owner == 0);
    const auto moved = ts2::business::parse(body(2));
    CHECK(made.resources[2].key.instance == 307 && moved.rank == 3 && moved.customers.size() == 1 && moved.customers.at(1850).loyalty == 5);
    CHECK(moved.employees.size() == 1 && moved.employees.contains(1884));
}

// A college lot's save splits its records between two packages: the main neighborhood takes the
// Sims and their inventories, and the college takes the lot's inventory and the weather.
void savingACollegeLotSplitsItsRecords() {
    ts2::ngbh::Record saved;
    saved.global.version = ts2::ngbh::kInventoryVersion;
    saved.lots = {{34, {ts2::ngbh::kInventoryVersion, {}, {}}}, {35, {ts2::ngbh::kInventoryVersion, {}, {{0x8D0C081F, 1, 0, 1040, 1, {}}}}}};
    saved.neighbors = {{645, {ts2::ngbh::kInventoryVersion, {}, {}}}};
    const std::vector<std::uint8_t> bytes = ts2::ngbh::writeRecord(saved);
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->record = std::make_shared<ts2::ngbh::Neighborhood>(ts2::ngbh::parse(bytes));
    hood->lotOwners = {{34, 645}};
    ts2::sim::World world;
    world.setNeighborhood(hood);
    world.setLotNumber(34);
    const auto token = std::make_shared<ts2::sim::InventoryToken>(ts2::sim::InventoryToken{0x8D0C081F, 0, 0, 0, 0, {1}});
    world.inventory(ts2::sim::InventoryKind::Lot, 34)->singular.push_back(token);
    world.inventory(ts2::sim::InventoryKind::Neighbor, 645)->singular.push_back(token);
    ts2::weather::Weather weather;
    weather.version = ts2::weather::kWrittenVersion;
    weather.name = "WeatherInfo for neighborhood La Fiesta Tech";
    world.weather() = weather;
    world.weather().values[ts2::weather::Weather::kTemperature] = 20;
    const auto package = [&] {
        ts2::dbpf::PackageImage p;
        p.resources = {ts2::dbpf::storeResource({ts2::ngbh::kType, 0xFFFFFFFF, 1, 0}, bytes),
                       ts2::dbpf::storeResource({ts2::weather::kType, 0xFFFFFFFF, 1, 1}, ts2::weather::write(weather))};
        p.dataOrder = {0, 1};
        return p;
    };
    const auto record = [](const ts2::dbpf::PackageImage& p) {
        const auto& stored = p.resources[0];
        return ts2::ngbh::readRecord(stored.compressed ? ts2::qfs::decompress(stored.bytes) : stored.bytes);
    };
    ts2::dbpf::PackageImage main = package(), college = package();
    const auto sims = ts2::sim::fillNeighborhoodPackage(main, {}, 34, world, {}, std::nullopt, ts2::sim::HoodPart::Sims);
    const auto place = ts2::sim::fillNeighborhoodPackage(college, {}, 34, world, {}, std::nullopt, ts2::sim::HoodPart::Place);
    const auto inMain = record(main), inCollege = record(college);
    CHECK(sims.inventories == 1 && !sims.weather && place.inventories == 1 && place.weather);
    CHECK(inMain && inMain->neighbors[0].second.singular.size() == 1 && inMain->lots[0].second.singular.empty());
    CHECK(inCollege && inCollege->neighbors[0].second.singular.empty() && inCollege->lots[0].second.singular.size() == 1);

    using ts2::sim::InventoryKind;
    hood->id = 1;
    hood->lotNeighborhoods = {{34, 2}, {35, 3}, {36, 1}};
    CHECK(world.archiveOwner(InventoryKind::Lot, 34) == -2 && world.archiveOwner(InventoryKind::Lot, 36) == 0);
    CHECK(world.archiveOwner(InventoryKind::Family, 34) == 0 && world.archiveOwner(InventoryKind::Neighbor, 645) == 645);
    world.setArchiveCounterReader([](std::int16_t owner) { return owner == -3 ? std::optional<std::uint32_t>(1002) : std::nullopt; });
    CHECK(world.nextArchiveId(-3) == 1041 && world.nextArchiveId(-2) == 1000 && world.nextArchiveId(0) == 1000);
    CHECK(world.inventory(InventoryKind::Lot, 35)->singular.size() == 1);
    CHECK(ts2::sim::lotsWithChangedInventories(world) == std::set<std::int32_t>{34});
    world.inventory(InventoryKind::Lot, 35)->singular.push_back(token);
    CHECK(ts2::sim::lotsWithChangedInventories(world) == (std::set<std::int32_t>{34, 35}));
    ts2::dbpf::PackageImage both = package(), downtown = package();
    CHECK(ts2::sim::fillNeighborhoodPackage(both, {}, 36, world, {}).inventories == 1);
    CHECK(ts2::sim::saveLotChanges(downtown, world, {}, -3) == 1);
    const auto inBoth = record(both), inDowntown = record(downtown);
    CHECK(inBoth && inBoth->lots[0].second.singular.empty() && inBoth->lots[1].second.singular.size() == 1);
    CHECK(inDowntown && inDowntown->lots[0].second.singular.empty() && inDowntown->lots[1].second.singular.size() == 2);
}

void storedItemsLoseTheArchiveOfAnother() {
    constexpr std::uint32_t kChair = 0x101, kLamp = 0x102, kBed = 0x103, kBedPart = 0x104, kUnknown = 0x105;
    MemoryCodeSource code;
    for (const std::uint32_t guid : {kChair, kLamp, kBed, kBedPart}) {
        code.addObjectType(kObjectGroup, typed(guid));
    }
    code.setMultiTileMaster(kBedPart, kBed);
    auto saved = std::make_shared<ts2::ngbh::Neighborhood>();
    saved->lots[34].singular = {{kChair, 1, 0, 1005, 0, {}}, {kLamp, 1, 0, 1005, 0, {}},   {kBedPart, 1, 0, 1006, 0, {}},
                                {kLamp, 1, 0, 1007, 0, {}},  {kUnknown, 1, 0, 1005, 0, {}}, {kLamp, 1, 0, 0, 0, {}}};
    saved->lots[36].singular = {{kLamp, 1, 0, 1005, 0, {}}};
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->id = 1;
    hood->lotNeighborhoods = {{34, 2}, {36, 1}};
    hood->record = saved;
    ts2::sim::World world;
    world.setNeighborhood(hood);
    std::vector<std::uint32_t> asked;
    world.dropForeignArchives(code, [&](std::uint32_t archive, std::int16_t owner) -> std::optional<std::uint32_t> {
        CHECK(owner == -2);
        asked.push_back(archive);
        return archive == 1005 ? std::optional(kChair) : archive == 1006 ? std::optional(kBed) : std::nullopt;
    });
    CHECK((asked == std::vector<std::uint32_t>{1005, 1006, 1007}));
    std::vector<std::uint32_t> archives;
    for (const auto& token : world.inventory(ts2::sim::InventoryKind::Lot, 34)->singular) {
        archives.push_back(token->value2);
    }
    CHECK((archives == std::vector<std::uint32_t>{1005, 0, 1006, 1007, 1005, 0}));
    CHECK(world.inventory(ts2::sim::InventoryKind::Lot, 36)->singular[0]->value2 == 1005 && saved->lots[34].singular[1].value2 == 1005);
}

void aRemovedHouseholdTakesItsHistoryAlong() {
    constexpr std::uint32_t kLocal = 0xFFFFFFFF;
    ts2::dbpf::PackageImage hood;
    for (const std::uint32_t family : {4u, 5u}) {
        hood.resources.push_back(ts2::dbpf::storeResource({ts2::fami::kHistoryType, kLocal, family, 0}, ts2::fami::writeHistory({})));
        hood.dataOrder.push_back(hood.resources.size() - 1);
    }
    ts2::sim::removeHousehold(hood, 4);
    CHECK(hood.resources.size() == 1 && hood.resources[0].key.instance == 5);
}

void savedItemsWithoutTheirArchiveBecomePlain() {
    using ts2::sim::InventoryKind;
    constexpr std::uint32_t kChair = 0x101;
    const auto item = [](std::uint32_t archive) { return ts2::xobj::Token{kChair, 1, 0, archive, 0, {}}; };
    auto saved = std::make_shared<ts2::ngbh::Neighborhood>();
    saved->global.singular = {item(1001)};
    saved->lots[34].singular = {item(1001), item(1002)};
    saved->lots[36].singular = {item(1001), item(1002), item(0), item(1009)};
    saved->families[5].singular = {item(1002), item(1003)};
    saved->neighbors[7].singular = {item(1003), item(1003), item(1050)};
    saved->neighbors[8].singular = {item(1003)};
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->id = 1;
    hood->lotNeighborhoods = {{34, 2}, {36, 1}};
    hood->record = saved;
    ts2::sim::World world;
    world.setNeighborhood(hood);
    std::vector<std::int16_t> asked;
    CHECK(world.dropLostArchives([&](std::int16_t owner) -> std::optional<std::set<std::uint32_t>> {
        asked.push_back(owner);
        return owner == 8 ? std::nullopt : std::optional(std::set<std::uint32_t>{1001, 1002, 1003});
    }) == 5);
    CHECK((asked == std::vector<std::int16_t>{0, -2, 7, 8}));
    const auto archives = [&](InventoryKind kind, std::int32_t id) {
        std::vector<std::uint32_t> out;
        for (const auto& token : world.inventory(kind, id)->singular) {
            out.push_back(token->value2);
        }
        return out;
    };
    using Ids = std::vector<std::uint32_t>;
    CHECK((archives(InventoryKind::Global, 0) == Ids{1001} && archives(InventoryKind::Lot, 34) == Ids{1001, 1002}));
    CHECK((archives(InventoryKind::Lot, 36) == Ids{0, 1002, 0, 0} && archives(InventoryKind::Family, 5) == Ids{0, 1003}));
    CHECK((archives(InventoryKind::Neighbor, 7) == Ids{1003, 0, 0} && archives(InventoryKind::Neighbor, 8) == Ids{1003}));
    CHECK(world.nextArchiveId(0) == 1010 && world.nextArchiveId(7) == 1051 && world.nextArchiveId(9) == 1000);
    CHECK(world.nextArchiveId(-2) == 1003);
}

void anApartmentSavedAsABuildingGetsItsNameBack() {
    ts2::nhood::LotDescriptionRecord apartment;
    apartment.id = 151;
    apartment.value1 = 44;
    apartment.own.type = 9;
    apartment.own.name = "Old name";
    ts2::nhood::LotInfoRecord info;
    info.type = 9;
    info.name = "Main Street";
    const auto saved = [&](const std::string& building) {
        auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
        hood->lotTypes[44] = 8;
        hood->lotTypes[151] = 9;
        hood->lotNames[44] = building;
        hood->lotNames[151] = "Main Street";
        hood->lotBuildings[151] = 44;
        hood->apartments[44].push_back({150, 5, 0, 0});
        hood->apartments[44].push_back({151, 7, 0, 0});
        ts2::sim::World world;
        world.setNeighborhood(hood);
        world.setLotNumber(151);
        ts2::dbpf::PackageImage lot, image;
        lot.resources = {ts2::dbpf::storeResource({ts2::nhood::kLotInfoType, 0xFFFFFFFF, 0, 0}, ts2::nhood::writeLotInfo(info))};
        image.resources = {ts2::dbpf::storeResource({ts2::nhood::kLotDescriptionType, 0xFFFFFFFF, 151, 0}, ts2::nhood::writeLotDescriptionRecord(apartment))};
        lot.dataOrder = image.dataOrder = {0};
        CHECK(ts2::sim::fillNeighborhoodPackage(image, lot, 151, world, {}).lotDescription);
        const auto& stored = image.resources[0];
        const auto record = ts2::nhood::readLotDescriptionRecord(stored.compressed ? ts2::qfs::decompress(stored.bytes) : stored.bytes);
        return record ? record->own.name : std::string();
    };
    CHECK(saved("Main Street") == "Main Street 7");
    CHECK(saved("Side Street") == "Main Street");
}

// A 16 by 16 tile neighborhood, flat at 99.9375 (a multiple of 3/16, as lot elevations are), with a
// road along the column x = 5, and a lot 3 tiles wide (its road row included) and 2 deep at (5, 2),
// its front on -x. The lot's own heights rise to 1 at its far corner, and the ground there already
// has them.
ts2::sim::MoveHood smallMoveHood() {
    ts2::sim::MoveHood hood;
    auto& t = hood.terrain;
    t.width = t.height = 16;
    t.seaLevel = 50;
    t.heightColumns = t.heightRows = 17;
    t.heights.assign(17 * 17, 99.9375f);
    t.heights[4 * 17 + 8] = 100.9375f;
    for (std::uint32_t y = 0; y < 16; ++y) {
        ts2::nhood::RoadRecord road;
        const float y0 = static_cast<float>(y) * 10;
        road.bounds = {50, y0, 60, y0 + 10};
        road.center = {55, y0 + 5, 100.3375f};
        road.corners = {{{50, y0, 100.3375f, 0, 0}, {50, y0 + 10, 100.3375f, 0, 1}, {60, y0 + 10, 100.3375f, 1, 1}, {60, y0, 100.3375f, 1, 0}}};
        road.sides = 0b1010;  // connected along y
        hood.objects.roads.push_back(road);
    }
    ts2::nhood::LotDescriptionRecord lot;
    lot.own.width = 3;
    lot.own.depth = 2;
    lot.own.roadSides = 1;
    lot.own.ownFacing = 0;
    lot.own.flags = 3;
    lot.own.values.assign(12, std::bit_cast<std::uint32_t>(0.0f));
    lot.own.values[11] = std::bit_cast<std::uint32_t>(1.0f);
    lot.x = 5;
    lot.y = 2;
    lot.id = 1;
    lot.elevation = std::bit_cast<std::uint32_t>(99.9375f);
    hood.lots[1] = lot;
    return hood;
}

void groundEdits() {
    using ts2::sim::GroundEdit;
    ts2::sim::MoveHood hood = smallMoveHood();
    const auto at = [&](int x, int y) { return hood.terrain.heights[static_cast<std::size_t>(y) * 17 + static_cast<std::size_t>(x)]; };
    CHECK((ts2::sim::pickedCorner(hood, 55, 5) == std::array<std::int32_t, 2>{5, 0}));
    CHECK((ts2::sim::pickedCorner(hood, 155, 200) == std::array<std::int32_t, 2>{16, 16}));

    ts2::nhood::PlacedRecord tree;
    tree.type = 7;
    tree.position = {115, 115, 99.9375f};
    tree.bounds = {112, 112, 118, 118};
    hood.objects.flora.push_back(tree);
    CHECK(ts2::sim::editGround(hood, {GroundEdit::How::Raise, {10, 10, 12, 12}, 1}));
    CHECK(at(10, 10) == 100.9375f && at(12, 12) == 100.9375f && at(13, 12) == 99.9375f);
    CHECK(hood.objects.flora[0].position[2] == 100.9375f);

    CHECK(ts2::sim::editGround(hood, {GroundEdit::How::Smooth, {12, 12, 13, 12}, 0}));
    CHECK(at(12, 12) < 100.9375f && at(13, 12) > 99.9375f && at(12, 12) + at(13, 12) == 100.9375f + 99.9375f);
    CHECK(ts2::sim::editGround(hood, {GroundEdit::How::Level, {10, 10, 13, 12}, 90}));
    CHECK(at(10, 10) == 90 && at(13, 12) == 90);

    CHECK(!ts2::sim::canEditGround(hood, {8, 4, 9, 9}));
    CHECK(ts2::sim::canEditGround(hood, {9, 5, 9, 9}));
    const auto before = hood.terrain.heights;
    CHECK(!ts2::sim::editGround(hood, {GroundEdit::How::Raise, {8, 4, 9, 9}, 1}) && hood.terrain.heights == before);
    ts2::nhood::BridgeRecord bridge;
    bridge.road.bounds = {100, 130, 110, 140};
    hood.objects.bridges.push_back(bridge);
    CHECK(!ts2::sim::canEditGround(hood, {11, 13, 12, 14}));
}

void anApartmentSavedAsABuildingIsReadAsOne() {
    ts2::sim::MoveHood hood = smallMoveHood();
    hood.lots[1].own.type = 8;
    hood.lots[2] = hood.lots[1];
    hood.lots[2].id = 2;
    hood.lots[2].value1 = 1;
    hood.changedLots = {1, 2};
    ts2::dbpf::PackageImage package;
    package.resources = {ts2::dbpf::storeResource({ts2::nhood::kTerrainType, 0xFFFFFFFF, 0, 0}, {}),
                         ts2::dbpf::storeResource({ts2::nhood::kObjectsType, 0xFFFFFFFF, 0, 0}, {}),
                         ts2::dbpf::storeResource({ts2::nhood::kLotDescriptionType, 0xFFFFFFFF, 1, 0}, {}),
                         ts2::dbpf::storeResource({ts2::nhood::kLotDescriptionType, 0xFFFFFFFF, 2, 0}, {})};
    package.dataOrder = {0, 1, 2, 3};
    ts2::sim::writeMoveHood(hood, package);
    std::string why;
    const auto read = ts2::sim::readMoveHood(package, why);
    CHECK(read && read->lots.at(1).own.type == 8 && read->lots.at(1).own.flags == 3);
    CHECK(read && read->lots.at(2).own.type == 9 && read->lots.at(2).own.flags == 0x13);
}

void aRenamedLotKeepsItsOtherTexts() {
    ts2::sim::MoveHood hood = smallMoveHood();
    hood.lots[1].own.name = "1 Old Street";
    hood.lots[1].own.description = "A house.";
    hood.lots[2] = hood.lots[1];
    hood.lots[2].id = 2;
    hood.lots[2].own.name = "2 Old Street";
    CHECK(ts2::sim::lotNameTaken(hood, "2 OLD street") && !ts2::sim::lotNameTaken(hood, "2 Old Street", 2) && !ts2::sim::lotNameTaken(hood, "3 Old Street"));

    constexpr std::uint32_t kGroup = 0xFFFFFFFF, kStrings = 0x53545223;
    ts2::str::Record strings;
    strings.entries = {{1, "1 Old Street", {}}, {1, "A house.", {}}, {3, "1 vieille rue", {}}, {3, "Une maison.", "note"}};
    ts2::dbpf::PackageImage package;
    package.resources.push_back(ts2::dbpf::storeResource({kStrings, kGroup, 0x8001, 0}, ts2::str::writeRecord(strings)));
    package.dataOrder.push_back(0);
    const auto texts = [&](std::uint32_t id) {
        std::vector<std::string> out;
        for (const auto& r : package.resources) {
            if (r.key == ts2::dbpf::ResourceKey{kStrings, kGroup, 0x8000 + id, 0}) {
                const auto read = ts2::str::readRecord(r.compressed ? ts2::qfs::decompress(r.bytes) : r.bytes);
                for (const auto& e : read ? read->entries : std::vector<ts2::str::Entry>{}) {
                    out.push_back(std::to_string(e.language) + e.value + e.description);
                }
            }
        }
        return out;
    };
    // Italian (5) is new to the table. French keeps its own name.
    CHECK(ts2::sim::renameLot(hood, package, 1, "3 New Street", 5));
    CHECK(hood.lots[1].own.name == "3 New Street" && package.resources.size() == 2);
    CHECK((texts(1) == std::vector<std::string>{"13 New Street", "1A house.", "31 vieille rue", "3Une maison.note", "53 New Street", "5A house."}));
    // A lot without a table gets one.
    CHECK(ts2::sim::renameLot(hood, package, 2, "4 New Street", 1) && (texts(2) == std::vector<std::string>{"14 New Street", "1A house."}));
    CHECK(!ts2::sim::renameLot(hood, package, 9, "Nowhere", 1));

    CHECK(ts2::sim::describeLot(hood, package, 1, "A garden.", 5));
    CHECK(hood.lots[1].own.name == "3 New Street" && hood.lots[1].own.description == "A garden.");
    CHECK((texts(1) == std::vector<std::string>{"13 New Street", "1A garden.", "31 vieille rue", "3Une maison.note", "53 New Street", "5A garden."}));
    CHECK(!ts2::sim::describeLot(hood, package, 9, "Nowhere", 1));
}

void aHouseholdsBioIsWrittenBesideItsName() {
    constexpr std::uint32_t kGroup = 0xFFFFFFFF, kStrings = 0x53545223, kFamily = 7;
    ts2::str::Record strings;
    strings.entries = {{1, "Smith", {}}, {1, "Old.", {}}, {3, "Forgeron", {}}, {3, "Vieux.", {}}};
    ts2::dbpf::PackageImage package;
    package.resources.push_back(ts2::dbpf::storeResource({kStrings, kGroup, kFamily, 0}, ts2::str::writeRecord(strings)));
    package.dataOrder.push_back(0);
    const auto texts = [&](std::uint32_t family) {
        std::vector<std::string> out;
        for (const auto& r : package.resources) {
            if (r.key == ts2::dbpf::ResourceKey{kStrings, kGroup, family, 0}) {
                const auto read = ts2::str::readRecord(r.compressed ? ts2::qfs::decompress(r.bytes) : r.bytes);
                for (const auto& e : read ? read->entries : std::vector<ts2::str::Entry>{}) {
                    out.push_back(std::to_string(e.language) + e.value);
                }
            }
        }
        return out;
    };
    CHECK(ts2::sim::setHouseholdBio(package, kFamily, "New.", 1));
    CHECK((texts(kFamily) == std::vector<std::string>{"1Smith", "1New.", "3Forgeron", "3Vieux."}));
    CHECK(ts2::sim::setHouseholdBio(package, kFamily, "Nuovo.", 5));
    CHECK((texts(kFamily) == std::vector<std::string>{"1Smith", "1Nuovo.", "3Forgeron", "3Vieux.", "5Smith", "5Nuovo."}));
    CHECK(ts2::sim::setHouseholdBio(package, 8, "First.", 1) && (texts(8) == std::vector<std::string>{"1", "1First."}));
    CHECK(!ts2::sim::setHouseholdBio(package, 0, "None.", 1) && !ts2::sim::setHouseholdBio(package, 0x8001, "None.", 1));
    package.resources.front() = ts2::dbpf::storeResource({kStrings, kGroup, kFamily, 0}, std::vector<std::uint8_t>{1, 2, 3});
    CHECK(!ts2::sim::setHouseholdBio(package, kFamily, "New.", 1));
}

void aNeighborhoodsNameAndDescriptionAreWritten() {
    constexpr std::uint32_t kGroup = 0xFFFFFFFF, kStrings = 0x43545353;
    ts2::dbpf::PackageImage package;
    const auto texts = [&] {
        std::vector<std::string> out;
        const auto& stored = package.resources.front();
        const auto read = ts2::str::readRecord(stored.compressed ? ts2::qfs::decompress(stored.bytes) : stored.bytes);
        for (const auto& e : read ? read->entries : std::vector<ts2::str::Entry>{}) {
            out.push_back(std::to_string(e.language) + e.value);
        }
        return out;
    };
    CHECK(ts2::sim::setNeighborhoodTexts(package, {"Town", "Old."}, 5) && package.resources.size() == 1);
    CHECK((package.resources.front().key == ts2::dbpf::ResourceKey{kStrings, kGroup, 1, 0}));
    CHECK((texts() == std::vector<std::string>{"1Town", "1Old.", "5Town", "5Old."}));
    CHECK(ts2::sim::setNeighborhoodTexts(package, {"City", "New."}, 1) && package.resources.size() == 1);
    CHECK((texts() == std::vector<std::string>{"1City", "1New.", "5Town", "5Old."}));
    package.resources.front() = ts2::dbpf::storeResource({kStrings, kGroup, 1, 0}, std::vector<std::uint8_t>{1, 2, 3});
    CHECK(!ts2::sim::setNeighborhoodTexts(package, {"City", "New."}, 1));
}

void aGivenAspirationIsWritten() {
    ts2::dbpf::PackageImage package;
    for (const std::uint32_t id : {1u, 3u, 2u}) {
        ts2::sdsc::Record record;
        record.neighborId = static_cast<std::int16_t>(id);
        record.guid = id == 1 ? 101 : 102;
        package.resources.push_back(ts2::dbpf::storeResource({ts2::sdsc::kType, 0xFFFFFFFF, id, 0}, ts2::sdsc::writeRecord(record)));
    }
    CHECK(ts2::sim::giveAspirations(package, {{102, std::int16_t{0x20}}, {103, std::int16_t{1}}}) == 1);
    const auto aspiration = [&](std::size_t i) {
        const auto& stored = package.resources[i];
        const auto record = ts2::sdsc::readRecord(stored.compressed ? ts2::qfs::decompress(stored.bytes) : stored.bytes);
        return record ? record->personData[0x2E] : std::int16_t{-1};
    };
    CHECK(aspiration(0) == 0 && aspiration(1) == 0x20 && aspiration(2) == 0);
}

void aLotIsPackedAsTheGameDoes() {
    namespace pack = ts2::sims2pack;
    const std::string digits = "123456789";
    const std::vector<std::uint8_t> bytes(digits.begin(), digits.end());
    pack::Checksum sum;
    sum.add(bytes);
    CHECK(sum.text() == "9dbd746fffffff97db332facbebd451a");

    // The checksum takes the resources in the order of their keys, whatever the file's order is.
    const std::vector<std::uint8_t> first(bytes.begin(), bytes.begin() + 4), second(bytes.begin() + 4, bytes.end());
    ts2::dbpf::PackageImage package;
    package.resources.push_back(ts2::dbpf::storeResource({2, 1, 0, 0}, second));
    package.resources.push_back(ts2::dbpf::storeResource({1, 9, 0, 0}, first));
    package.dataOrder = {0, 1};
    CHECK(pack::identify(package).checksum == sum.text() && pack::identify(package).version == "0");

    // A package info of its own gives the checksum and version instead.
    const std::string own = "0123456789abcdef0123456789abcdef";
    std::vector<std::uint8_t> info{2, 0, 0, 0};
    const std::array<std::string, 4> texts{"CRC", own, "Version", "3"};
    for (const std::string& text : texts) {
        info.insert(info.end(), {static_cast<std::uint8_t>(text.size()), 0, 0, 0});
        info.insert(info.end(), text.begin(), text.end());
    }
    package.resources.push_back(ts2::dbpf::storeResource({0xCDB467B8, 3, 1, 0}, info));
    package.dataOrder.push_back(2);
    CHECK(pack::identify(package).checksum == own && pack::identify(package).version == "3");
    // A cut one is as none.
    info.pop_back();
    package.resources.back() = ts2::dbpf::storeResource({0xCDB467B8, 3, 1, 0}, info);
    CHECK(pack::identify(package).checksum != own && pack::identify(package).version == "0");

    // The packages follow the list, at the places it names.
    std::vector<pack::PackedFile> files(2);
    files[0] = {"lot & all.sims", "Lot", {own, "0"}, first, {}, first.size()};
    files[1] = {"chair.package", "Object", {own, "3"}, second, {}, second.size()};
    const auto header = pack::header(files);
    const std::string text(header.begin(), header.end());
    const std::size_t start = header[18] | header[19] << 8 | header[20] << 16;
    CHECK(text.starts_with("Sims2 Packager 1.0") && start == header.size());
    CHECK(text.find("<Name>lot &amp; all.sims</Name>") != std::string::npos && text.find("<Offset>4</Offset>") != std::string::npos);
    const auto target = std::filesystem::temp_directory_path() / "neots2-test.Sims2Pack";
    std::filesystem::remove(target);
    pack::write(target, files);
    CHECK(std::filesystem::file_size(target) == header.size() + bytes.size());
    std::filesystem::remove(target);
    // A package that can't be read leaves no file behind.
    files[1].bytes.clear();
    files[1].source = target.parent_path() / "neots2-no-such-file.package";
    bool threw = false;
    try {
        pack::write(target, files);
    } catch (const std::exception&) {
        threw = true;
    }
    CHECK(threw && !std::filesystem::exists(target));

    files.resize(1);
    files[0].description = "a ]]> b\x01\nc";
    const auto simHeader = pack::header(files, pack::PackKind::Sim);
    const std::string sim(simHeader.begin(), simHeader.end());
    CHECK(sim.find("<Sims2Package type=\"Sim\">") != std::string::npos && sim.find("GameVersion") == std::string::npos);
    CHECK(sim.find("<![CDATA[a ]]]]><![CDATA[> b\nc]]>") != std::string::npos);
    const auto name = [&](const char* typed) { return pack::newFile(target.parent_path(), typed, "temp").filename().string(); };
    CHECK(name("..\\a/b:c?") == ".._a_b_c_.Sims2Pack" && name("") == "temp.Sims2Pack" && name("con.x") == "_con.x.Sims2Pack");
    CHECK(name("\xFF") == "temp.Sims2Pack");
}

void groupsOfSimsAreKept() {
    constexpr std::size_t kFamily = 0x3D, kSpecies = 0xBA, kGhost = 0x44;
    const auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    const auto person = [&](std::int16_t id, std::uint32_t guid, std::int16_t family, std::int16_t age) {
        auto& n = hood->neighbors[id];
        n.guid = guid;
        n.personData.assign(0xC8, 0);
        n.personData[kFamily] = family;
        n.personData[ts2::sim::kLifeStagePersonData] = age;
    };
    person(1, 0xED2FC2F1, 6, 0x13);
    person(2, 0x4D2E591C, 32766, 0x10);
    person(3, 0x6D469423, 6, 3);
    person(4, 0x11111111, 6, 2);
    person(5, 0x22222222, 6, 0x13);
    person(6, 0x33333333, 6, 0x13);
    hood->neighbors[5].personData[kSpecies] = 1;
    hood->neighbors[6].personData[kGhost] = 1;
    hood->groupNames = {"Teens", "", "Outing", "Gone"};
    hood->nextGroupNumber = 4;
    auto record = std::make_shared<ts2::ngbh::Neighborhood>();
    const auto half = [](std::uint32_t v) { return static_cast<std::int16_t>(v); };
    auto& tokens = record->global.singular;
    tokens.push_back({ts2::sim::SimGroups::kToken, 0, 0, 0, 0,
                      {14, 1, 3, 3, half(0xC2F1), half(0xED2F), half(0x591C), half(0x4D2E), half(0x1111), half(0x1111)}});
    tokens.push_back({ts2::sim::SimGroups::kToken, 0, 0, 0, 0, {14, 2, 1, 500, half(0x9423), half(0x6D46)}});
    tokens.push_back({ts2::sim::SimGroups::kToken, 0, 0, 0, 0, {14, 3, 4, 1, half(0x7777), half(0x7777)}});
    tokens.push_back({0x1234, 0, 0, 0, 0, {1}});
    hood->record = record;
    ts2::sim::World world;
    world.setNeighborhood(hood);
    CHECK(ts2::sim::canJoinGroup(world, 1) && ts2::sim::canJoinGroup(world, 3) && !ts2::sim::canJoinGroup(world, 4));
    CHECK(!ts2::sim::canJoinGroup(world, 5) && !ts2::sim::canJoinGroup(world, 6) && !ts2::sim::canJoinGroup(world, 7));
    CHECK(ts2::sim::playableNeighbor(world, 1) && !ts2::sim::playableNeighbor(world, 2));

    ts2::sim::SimGroups groups(world);
    CHECK((groups.namesWith(0xED2FC2F1) == std::vector<std::string>{"Outing"}) && groups.number("Outing") == 1);
    CHECK(groups.members("Outing")->size() == 2 && groups.members("Teens")->size() == 1 && groups.members("Gone") == nullptr);
    CHECK(!groups.create("Outing", 0xED2FC2F1) && !groups.create("", 0xED2FC2F1) && groups.create("outing", 0xED2FC2F1));
    groups.add("outing", 0x6D469423);
    groups.add("outing", 0x4D2E591C);
    groups.remove("Outing", 0x4D2E591C);
    groups.erase("Teens");
    CHECK((groups.namesWith(0xED2FC2F1) == std::vector<std::string>{"Outing", "outing"}) && groups.number("outing") == 4);
    CHECK(world.inventory(ts2::sim::InventoryKind::Global, 0)->singular.size() == 4 && world.changedGroupNames().empty());

    groups.store(world);
    const auto& kept = world.inventory(ts2::sim::InventoryKind::Global, 0)->singular;
    CHECK(kept.size() == 3 && kept[1]->guid == 0x1234);
    CHECK((kept[0]->properties == std::vector<std::int16_t>{14, 1, 3, 1, half(0xC2F1), half(0xED2F)}));
    CHECK((kept[2]->properties ==
           std::vector<std::int16_t>{14, 4, 1, 3, half(0xC2F1), half(0xED2F), half(0x591C), half(0x4D2E), half(0x9423), half(0x6D46)}));
    CHECK((world.savedNeighborhood()->groupNames == std::vector<std::string>{"outing", "", "Outing", ""}));

    ts2::dbpf::PackageImage package;
    const ts2::str::Record names{"Groups", {{1, "Teens", {}}, {1, "", {}}, {1, "Outing", {}}, {1, "Gone", {}}}};
    package.resources.push_back(ts2::dbpf::storeResource({ts2::types::kStringTable, 0xFFFFFFFF, 0x1F4, 0}, ts2::str::writeRecord(names)));
    package.dataOrder.push_back(0);
    CHECK(ts2::sim::hoodsave::saveGroups(package, world) == 2 && package.resources.size() == 2);
    const auto table = ts2::str::readRecord(ts2::sim::hoodsave::bodyOf(package.resources[0]));
    CHECK(table && table->name == "Groups" && table->entries.size() == 4 && table->entries[0].value == "outing" && table->entries[2].value == "Outing" &&
          table->entries[3].value.empty());
    CHECK(package.resources[1].key.type == ts2::lotrecords::kGroupCounterType &&
          ts2::lotrecords::readGroupCounter(ts2::sim::hoodsave::bodyOf(package.resources[1])) == 5);
    CHECK(!ts2::lotrecords::readGroupCounter(std::vector<std::uint8_t>{1, 0}));

    ts2::dbpf::PackageImage broken;
    const std::vector<std::uint8_t> cutOff{1, 2, 3};
    broken.resources.push_back(ts2::dbpf::storeResource({ts2::types::kStringTable, 0xFFFFFFFF, 0x1F4, 0}, cutOff));
    broken.dataOrder.push_back(0);
    CHECK(ts2::sim::hoodsave::saveGroups(broken, world) == 0 && broken.resources.size() == 2);
    CHECK(ts2::sim::hoodsave::bodyOf(broken.resources[0]) == cutOff);

    ts2::sim::SimGroups again(world);
    again.erase("Outing");
    CHECK(again.create("Outing", 0xED2FC2F1) && again.number("Outing") == 5);
    again.store(world);
    CHECK(kept[0]->properties[1] == 5 && kept[0]->properties[2] == 3);

    ts2::sim::World other;
    ts2::sim::SimGroups none(other);
    CHECK(none.create("Alone", 1));
    none.store(other);
    CHECK(other.changedGroupNames().empty());
}

// A lived-in lot's household is packed with the Sims its records need.
void aHouseholdIsPackedWithItsRelatives() {
    using ts2::dbpf::storeResource;
    ts2::dbpf::PackageImage hood = ts2::dbpf::readImage(ts2::sim::emptyLotPackage());
    const auto put = [&](std::uint32_t type, std::uint32_t instance, const std::vector<std::uint8_t>& body, std::uint32_t high = 0) {
        hood.resources.push_back(storeResource({type, 0xFFFFFFFF, instance, high}, body));
        hood.dataOrder.push_back(hood.resources.size() - 1);
    };
    // Sim 1 lives on lot 10. Its wife 2 and her brother 3 are family, 4 is the subject of one of 1's
    // memories, 5 is 4's daughter, and 6 is a stranger. Each Sim's GUID is 0x100 times its id.
    const std::map<std::int16_t, std::vector<std::uint32_t>> relationships{{1, {2, 6}}, {2, {1}}, {5, {4}}, {6, {1}}};
    for (std::int16_t id = 1; id <= 6; ++id) {
        ts2::sdsc::Record record;
        record.neighborId = id;
        record.guid = 0x100u * static_cast<std::uint32_t>(id);
        record.personData[0x3D] = id == 1 ? 3 : 0;
        if (relationships.contains(id)) {
            record.relationships = relationships.at(id);
        }
        put(ts2::sdsc::kType, static_cast<std::uint32_t>(id), ts2::sdsc::writeRecord(record));
        put(ts2::types::kSimDna, static_cast<std::uint32_t>(id), {1, 2, 3, 4});
    }
    for (const auto& [from, list] : relationships) {
        for (const std::uint32_t to : list) {
            put(ts2::srel::kType, static_cast<std::uint32_t>(from) << 16 | to, ts2::srel::writeRecord({{from * 10}}));
        }
    }
    put(ts2::srel::kType, 2u << 16 | 2u, ts2::srel::writeRecord({{7}}));  // not in Sim 2's list
    ts2::famt::FamilyTies ties;
    ties.sims = {{1, 0, {{2, 2}}}, {2, 0, {{2, 1}, {3, 3}}}, {3, 0, {{3, 2}}}, {4, 0, {{4, 5}}}, {5, 0, {{1, 4}}}};
    put(ts2::famt::kType, 0, ts2::famt::write(ties));
    ts2::ngbh::Record record;
    ts2::xobj::Token memory;
    memory.guid = 0x12345678;
    memory.flags = 2;
    memory.properties.assign(12, 0);
    memory.properties[5] = 0x400;  // Sim 4's GUID, low half
    record.neighbors = {{1, {ts2::ngbh::kInventoryVersion, {}, {memory}}}};
    record.families = {{3, {ts2::ngbh::kInventoryVersion, {}, {}}}};
    put(ts2::ngbh::kType, 1, ts2::ngbh::writeRecord(record));
    ts2::fami::Family family;
    family.magic = 0x46414D49;
    family.lot = family.currentLot = 10;
    family.funds = 2000;
    family.funds2 = 1500;
    family.value6 = 4;
    family.members = {0x100};
    family.id7 = 99;
    family.value4 = 1;
    put(ts2::fami::kType, 3, ts2::fami::write(family));
    // A second family with the same home lot comes after it in the game's list, by its smaller value 4.
    ts2::fami::Family second = family;
    second.value4 = 0;
    second.funds = 5;
    put(ts2::fami::kType, 5, ts2::fami::write(second));

    // Character files, found by their object definitions' GUIDs.
    const auto folder = std::filesystem::temp_directory_path() / "neots2-household-pack";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    std::vector<std::filesystem::path> files;
    for (std::uint32_t id = 1; id <= 6; ++id) {
        std::vector<std::uint8_t> definition(64 + 2 * 0x10, 0);
        definition[64 + 2 * ts2::objd::field::kGuid1] = 0;
        definition[64 + 2 * ts2::objd::field::kGuid1 + 1] = static_cast<std::uint8_t>(id);
        files.push_back(folder / std::format("H001_User{:05}.package", id));
        testres::writeFile(files.back(), testres::package({{{ts2::types::kObjectDefinition, 0xFFFFFFFF, 0x80, 0}, definition},
                                         {{ts2::types::kImage, 0xFFFFFFFF, 8, 0}, {9}},
                                         {{0xAC598EAC, 0xFFFFFFFF, 1, 0}, {1}}}));
    }
    const std::atomic<bool> stop{false};
    const auto packed = ts2::sim::packHousehold(hood, 10, 1, files, {}, stop);
    const auto familyOf = [](const ts2::sim::PackedHousehold& household) {
        for (const auto& r : household.family.resources) {
            if (r.key.type == ts2::fami::kType) {
                return ts2::fami::parse(r.compressed ? ts2::qfs::decompress(r.bytes) : r.bytes);
            }
        }
        return ts2::fami::Family{};
    };
    const std::vector<ts2::sim::OwnedLot> owned{{1, 5000}, {2, 90}, {1, 700}, {0, 40}, {70000, 40}, {99, 40}};
    const auto file = familyOf(ts2::sim::packHousehold(hood, 10, 1, files, {}, stop, ts2::sim::PackFor::File, owned));
    CHECK(file.funds == 7700 && file.funds2 == 7700);
    const auto bin = familyOf(ts2::sim::packHousehold(hood, 10, 1, files, {}, stop, ts2::sim::PackFor::Bin, owned));
    CHECK(bin.funds == 2000 && bin.funds2 == 1500);
    const std::vector<ts2::sim::OwnedLot> strangers{{2, 90}};
    const auto none = familyOf(ts2::sim::packHousehold(hood, 10, 1, files, {}, stop, ts2::sim::PackFor::File, strangers));
    CHECK(none.funds == 2000 && none.funds2 == 1500);
    std::filesystem::remove_all(folder);

    // The household first, then the others by neighbor id. Sim 5 is only a tie of a memory's subject.
    std::vector<std::uint32_t> guids;
    for (const auto& sim : packed.sims) {
        guids.push_back(sim.guid);
    }
    CHECK((guids == std::vector<std::uint32_t>{0x100, 0x200, 0x300, 0x400}));
    CHECK(packed.sims.size() == 4 && packed.sims[0].character.resources.size() == 3 && packed.sims[1].character.resources.size() == 2);
    std::set<std::uint32_t> relationshipKeys;
    const ts2::dbpf::StoredResource* tables = nullptr;
    const ts2::dbpf::StoredResource* familyRecord = nullptr;
    for (const auto& r : packed.family.resources) {
        if (r.key.type == ts2::srel::kType) {
            relationshipKeys.insert(r.key.instance);
        } else if (r.key.type == ts2::neighbor_remap::kExportType) {
            tables = &r;
        } else if (r.key.type == ts2::fami::kType) {
            familyRecord = &r;
        }
    }
    // Every relationship a packed Sim's own list names, whoever it is with.
    CHECK((relationshipKeys == std::set<std::uint32_t>{1u << 16 | 2u, 1u << 16 | 6u, 2u << 16 | 1u}));
    const auto exported = tables ? ts2::neighbor_remap::readExport(tables->compressed ? ts2::qfs::decompress(tables->bytes) : tables->bytes) : std::nullopt;
    CHECK(exported && exported->sims == std::vector<std::uint32_t>{1} && (exported->others == std::vector<std::uint32_t>{2, 3, 4}) &&
          exported->simGuids.size() == 4);
    if (familyRecord != nullptr) {
        const auto written = ts2::fami::parse(familyRecord->compressed ? ts2::qfs::decompress(familyRecord->bytes) : familyRecord->bytes);
        CHECK(familyRecord->key.instance == 3 && written.lot == 10 && written.funds == 2000 && written.value6 == 0 && written.id7 == 0);
    } else {
        CHECK(false);
    }
    bool threw = false;
    try {
        (void)ts2::sim::packHousehold(hood, 11, 1, files, {}, stop);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    CHECK(threw);
}

void aMovedHouseLeavesItsSimsForTheFamilyTrees() {
    using ts2::dbpf::storeResource;
    const std::vector<std::string> names{"cx_00000001.package", "CX_00000002.package", "cx_00000005.package", "cx_3.package", "cx_Character_cx_00000003_00000001.package"};
    CHECK(ts2::sim::newCatalogNumber(names) == 4 && ts2::sim::newCatalogNumber({}) == 1);
    CHECK(ts2::sim::catalogHouseName(64) == "cx_00000064.package");
    CHECK(ts2::sim::catalogSimName(64, 0xABC123) == "cx_Character_cx_00000064_00abc123.package");

    ts2::dbpf::PackageImage hood = ts2::dbpf::readImage(ts2::sim::emptyLotPackage());
    const auto put = [&](std::uint32_t type, std::uint32_t instance, const std::vector<std::uint8_t>& body) {
        hood.resources.push_back(storeResource({type, 0xFFFFFFFF, instance, 0}, body));
        hood.dataOrder.push_back(hood.resources.size() - 1);
    };
    const std::map<std::int16_t, std::vector<std::uint32_t>> relationships{{1, {2, 3}}, {2, {1}}, {3, {1, 4}}, {4, {3, 1}}};
    const std::uint32_t unlisted = 2u << 16 | 4u;
    put(ts2::srel::kType, unlisted, ts2::srel::writeRecord({{1}}));
    for (const auto& [id, list] : relationships) {
        ts2::sdsc::Record record;
        record.neighborId = id;
        record.guid = 0x100u * static_cast<std::uint32_t>(id);
        record.personData[0x3D] = id <= 2 ? 3 : 5;
        record.relationships = list;
        put(ts2::sdsc::kType, static_cast<std::uint32_t>(id), ts2::sdsc::writeRecord(record));
        for (const std::uint32_t to : list) {
            put(ts2::srel::kType, static_cast<std::uint32_t>(id) << 16 | to, ts2::srel::writeRecord({{1}}));
        }
    }
    ts2::ngbh::Record record;
    record.families = {{3, {ts2::ngbh::kInventoryVersion, {}, {}}}, {5, {ts2::ngbh::kInventoryVersion, {}, {}}}};
    put(ts2::ngbh::kType, 1, ts2::ngbh::writeRecord(record));
    ts2::fami::Family family;
    family.magic = 0x46414D49;
    family.lot = family.currentLot = 10;
    family.members = {0x100, 0x200};
    put(ts2::fami::kType, 3, ts2::fami::write(family));
    family.lot = family.currentLot = 11;
    family.members = {0x300, 0x400};
    family.funds = 500;
    put(ts2::fami::kType, 5, ts2::fami::write(family));
    family.lot = family.currentLot = 14;
    family.members = {0x900};
    put(ts2::fami::kType, 6, ts2::fami::write(family));
    CHECK(ts2::sim::householdOn(hood, 11).has_value() && !ts2::sim::householdOn(hood, 14));
    hood.resources.pop_back();
    hood.dataOrder.pop_back();
    for (const std::int32_t id : {12, 13}) {
        ts2::nhood::LotDescriptionRecord lot;
        lot.id = id;
        lot.owner = id == 12 ? 1 : 3;
        lot.own.flags = 0x41;
        put(ts2::nhood::kLotDescriptionType, static_cast<std::uint32_t>(id), ts2::nhood::writeLotDescriptionRecord(lot));
        put(ts2::business::kType, static_cast<std::uint32_t>(id), {1});
    }

    const auto folder = std::filesystem::temp_directory_path() / "neots2-house-move";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    std::vector<std::filesystem::path> files;
    for (std::uint32_t id = 1; id <= 4; ++id) {
        std::vector<std::uint8_t> definition(64 + 2 * 0x60, 0);
        definition[64] = id == 1 ? 0x8B : 0x8E;
        definition[64 + 2 * ts2::objd::field::kType] = 9;
        definition[64 + 2 * ts2::objd::field::kGuid1 + 1] = static_cast<std::uint8_t>(id);
        files.push_back(folder / std::format("H001_User{:05}.package", id));
        testres::writeFile(files.back(), testres::package({{{ts2::types::kObjectDefinition, 0xFFFFFFFF, 0x80, 0}, definition},
                                                           {{ts2::types::kImage, 0xFFFFFFFF, 8, 0}, {9}},
                                                           {{0xAC598EAC, 0xFFFFFFFF, 1, 0}, {1}}}));
    }
    const std::vector<std::uint8_t> packs{4, 5, 6};
    const auto moved = ts2::sim::removeMovedHousehold(hood, 10, files, packs);
    std::filesystem::remove_all(folder);
    CHECK(moved && moved->family == 3 && (moved->members == std::set<std::int32_t>{1, 2}) && moved->characters.size() == 2);
    const auto body = [](const ts2::dbpf::StoredResource& r) { return r.compressed ? ts2::qfs::decompress(r.bytes) : r.bytes; };
    std::set<std::uint32_t> kept, families;
    std::map<std::int16_t, ts2::sdsc::Record> sims;
    for (const auto& r : hood.resources) {
        if (r.key.type == ts2::srel::kType) {
            kept.insert(r.key.instance);
        } else if (r.key.type == ts2::fami::kType) {
            families.insert(r.key.instance);
        } else if (r.key.type == ts2::sdsc::kType) {
            const auto read = ts2::sdsc::readRecord(body(r));
            sims[read->neighborId] = *read;
        }
    }
    CHECK((kept == std::set<std::uint32_t>{3u << 16 | 4u, 4u << 16 | 3u, unlisted}) && (families == std::set<std::uint32_t>{5}));
    CHECK(sims[1].personData[0x3D] == 0 && sims[1].personData[0xA5] == 1 && sims[1].relationships.empty() && sims[2].relationships.empty());
    CHECK((sims[3].relationships == std::vector<std::uint32_t>{4}) && (sims[4].relationships == std::vector<std::uint32_t>{3}));
    CHECK(sims[3].personData[0x3D] == 5 && sims[3].personData[0xA5] == 0);
    if (moved) {
        for (const auto& [file, character] : moved->characters) {
            CHECK(character.resources.size() == 3);
            const auto definition = body(character.resources.front());
            const bool older = file.filename() == "H001_User00001.package";
            CHECK(definition[64] == (older ? 0x8D : 0x8E) && definition[64 + 2 * 0x40] == (older ? 1 : 0) && definition[64 + 2 * ts2::objd::field::kType] == 0x11);
        }
    }

    CHECK(ts2::sim::giveUpOwnedLots(hood, {1, 2}) && !ts2::sim::giveUpOwnedLots(hood, {1, 2}));
    std::set<std::uint32_t> businesses;
    for (const auto& r : hood.resources) {
        if (r.key.type == ts2::business::kType) {
            businesses.insert(r.key.instance);
        } else if (r.key.type == ts2::nhood::kLotDescriptionType) {
            const auto lot = ts2::nhood::readLotDescriptionRecord(body(r));
            CHECK(lot && lot->owner == (lot->id == 12 ? 0 : 3) && lot->own.flags == (lot->id == 12 ? 0x1u : 0x41u));
        }
    }
    CHECK((businesses == std::set<std::uint32_t>{13}));
    const auto pays = [&](std::uint8_t type, std::int32_t owner, bool vacation) {
        ts2::nhood::LotDescriptionRecord lot;
        lot.own.type = type;
        lot.owner = owner;
        return ts2::sim::payLotOwner(hood, lot, vacation, 500);
    };
    CHECK(pays(1, 3, false) && pays(0, 3, true) && !pays(0, 3, false) && !pays(5, 3, true) && !pays(1, 1, false) && !pays(1, 0, false));
    for (const auto& r : hood.resources) {
        if (r.key.type == ts2::fami::kType) {
            CHECK(ts2::fami::parse(body(r)).funds == 1500);
        }
    }
    CHECK(!ts2::sim::removeMovedHousehold(hood, 10, files, packs));
}

void movedLotsFollowTheGameRules() {
    using ts2::sim::movedetail::Sample;
    // Lot elevations round to multiples of 3/16.
    CHECK(ts2::sim::movedetail::roundElevation(322.876f) == 322.875f);
    CHECK(ts2::sim::movedetail::roundElevation(391.2537f) == 391.3125f);
    // A free sample between two pinned ones is eased toward them, a drop of 1.1 or less is kept.
    std::vector<Sample> run{{0, 0, 0}, {5, 15, -5}, {0, 0, 0}};
    ts2::sim::movedetail::smoothRun(run, 20, 1.1f);
    CHECK(run[0].height == 0 && run[2].height == 0 && run[1].height < 5 && run[1].height > 1.1f);
    std::vector<Sample> gentle{{0, 0, 0}, {1, 11, -9}, {0, 0, 0}};
    ts2::sim::movedetail::smoothRun(gentle, 20, 1.1f);
    CHECK(gentle[1].height == 1);

    ts2::sim::MoveHood hood = smallMoveHood();
    const ts2::sim::CatalogRules catalog{[](std::uint32_t) { return true; }, [](std::uint32_t) { return true; }};
    const float maxSlope = 0.36f;
    const auto fits = ts2::sim::checkLotSpot(hood, 1, {5, 8, 0}, catalog, maxSlope);
    CHECK(fits.ok && fits.roadSides[0] && !fits.roadSides[1] && !fits.roadSides[2] && !fits.roadSides[3]);
    // Off the road, or turned so the road is not on its front, it doesn't fit. Turned around with
    // the road on its other side, it does.
    CHECK(!ts2::sim::checkLotSpot(hood, 1, {6, 8, 0}, catalog, maxSlope).ok);
    CHECK(!ts2::sim::checkLotSpot(hood, 1, {5, 8, 1}, catalog, maxSlope).ok);
    CHECK(ts2::sim::checkLotSpot(hood, 1, {3, 8, 2}, catalog, maxSlope).ok);
    // Nor over another lot.
    ts2::sim::MoveHood crowded = hood;
    crowded.lots[2] = crowded.lots[1];
    crowded.lots[2].id = 2;
    crowded.lots[2].y = 9;
    CHECK(!ts2::sim::checkLotSpot(crowded, 1, {5, 8, 0}, catalog, maxSlope).ok);

    ts2::sim::placeLot(hood, 1, {5, 8, 0}, catalog);
    const auto& moved = hood.lots.at(1);
    CHECK(moved.y == 8 && moved.x == 5 && moved.facing == 0);
    CHECK(moved.own.flags == 0x122);
    CHECK(hood.changedLots.contains(1));
    // The old spot's far corner goes flat, the new one takes the lot's height.
    CHECK(hood.terrain.heights[4 * 17 + 8] == 99.9375f);
    CHECK(hood.terrain.heights[10 * 17 + 8] == 100.9375f);
}

void aBeachGoesDownToTheSeaFloor() {
    std::map<std::pair<std::int32_t, std::int32_t>, float> put;
    ts2::sim::shapeBeach(3, 30, 40, -1.5f, [&](std::int32_t x, std::int32_t y, float h) { put[{x, y}] = h; });
    CHECK(put.size() == 29u * 20u);
    CHECK(put.at({1, 39}) == -4.5f && put.at({29, 32}) == -4.5f);
    CHECK(put.at({5, 31}) == -2.8125f && put.at({5, 30}) == -2.4375f && put.at({5, 29}) == -1.875f && put.at({5, 28}) == -1.5f);
    CHECK(put.at({5, 20}) == -1.5f && !put.contains({5, 19}) && !put.contains({5, 40}) && !put.contains({0, 30}));
}

void aSavedLotKeepsItsCornerHeights() {
    ts2::content::Lot lot;
    auto& grid = lot.grids[ts2::content::kFloorHeightGridInstance];
    grid.width = 21;
    grid.height = 11;
    grid.levels = 1;
    grid.elementSize = 4;
    grid.elements.assign(21 * 11 * 4, 0);
    const float raised = 1.5f;
    std::memcpy(grid.at(0, 20, 0).data(), &raised, 4);
    ts2::nhood::LotInfoRecord info;
    info.width = 2;
    info.depth = 1;
    ts2::dbpf::PackageImage package;
    package.resources.push_back(ts2::dbpf::storeResource({ts2::nhood::kLotInfoType, 0xFFFFFFFF, 0, 0}, ts2::nhood::writeLotInfo(info)));
    CHECK(ts2::sim::putCornerHeights(package, lot) && !ts2::sim::putCornerHeights(package, lot));
    const auto& stored = package.resources[0];
    const auto kept = ts2::nhood::readLotInfo(stored.compressed ? ts2::qfs::decompress(stored.bytes) : stored.bytes);
    const std::vector<std::uint32_t> corners{0, 0, std::bit_cast<std::uint32_t>(raised), 0, 0, 0};
    CHECK(kept && kept->values == corners);
    grid.width = 31;
    CHECK(!ts2::sim::putCornerHeights(package, lot));
}

ts2::sim::MoveHood smallBeachHood() {
    ts2::sim::MoveHood hood = smallMoveHood();
    hood.terrain.seaLevel = 99.0f;
    for (std::size_t y = 0; y < 17; ++y) {
        hood.terrain.heights[y * 17 + 11] = 98.8f;
    }
    return hood;
}

void anEmptyBeachLotStandsOnlyAtTheSea() {
    ts2::sim::MoveHood hood = smallBeachHood();
    const ts2::sim::CatalogRules catalog{[](std::uint32_t) { return true; }, [](std::uint32_t) { return true; }};
    const auto size = ts2::sim::emptyLotSize(16);
    CHECK(size && size->beach && size->width == 5 && size->depth == 3);
    CHECK(ts2::sim::checkEmptyLotSpot(hood, *size, {6, 8, 0}, catalog, 0.36f).ok);
    CHECK(!ts2::sim::checkEmptyLotSpot(hood, *ts2::sim::emptyLotSize(5), {6, 8, 0}, catalog, 0.36f).ok);
    ts2::sim::MoveHood dry = hood;
    dry.terrain.seaLevel = 98.0f;
    CHECK(!ts2::sim::checkEmptyLotSpot(dry, *size, {6, 8, 0}, catalog, 0.36f).ok);

    CHECK(ts2::sim::placeEmptyLot(hood, 2, *size, {6, 8, 0}, "Beach", 0, catalog, {18.0f, 8}));
    CHECK(hood.lots.at(2).own.flags == 0x20A0);
    const auto height = [&](std::size_t x, std::size_t y) { return hood.terrain.heights[y * 17 + x]; };
    CHECK(height(11, 9) == 96.0f && height(10, 9) == 99.0f && height(9, 9) == 99.0f && height(5, 9) == 99.9375f);
    CHECK(height(11, 6) == 98.8f);
}

void aMovedBeachLotTakesTheNewShore() {
    ts2::sim::MoveHood hood = smallBeachHood();
    auto& d = hood.lots.at(1);
    d.own.width = 6;
    d.own.depth = 3;
    d.own.flags = 0x80;
    CHECK(!ts2::sim::beachMoved(d.own.flags) && ts2::sim::beachMoved(d.own.flags | 0x120));
    d.x = 5;
    d.y = 8;
    hood.terrain.heights[8 * 17 + 11] = 96.0f;
    hood.terrain.heights[9 * 17 + 11] = 97.0f;
    ts2::content::Lot lot;
    auto& grid = lot.grids[ts2::content::kFloorHeightGridInstance];
    grid.width = 61;
    grid.height = 31;
    grid.levels = 1;
    grid.elementSize = 4;
    grid.elements.assign(61 * 31 * 4, 0);
    auto& water = lot.flatGrids[ts2::content::kWaterHeightGridInstance];
    water.width = 61;
    water.height = 31;
    water.elementSize = 4;
    for (int i = 0; i < 61 * 31; ++i) {
        const float under = -0.5f;
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(&under);
        water.elements.insert(water.elements.end(), bytes, bytes + 4);
    }
    CHECK(ts2::sim::reshapeMovedBeach(lot, hood, 1));
    const auto close = [](float a, float b) { return std::fabs(a - b) < 0.001f; };
    CHECK(grid.f32(0, 60, 0, 0) == 96.0f - 99.9375f);
    CHECK(close(grid.f32(0, 60, 5, 0), 96.5f - 99.9375f));
    CHECK(close(grid.f32(0, 55, 0, 0), (96.0f + 99.9375f) / 2 - 99.9375f));
    CHECK(close(grid.f32(0, 59, 5, 0), -3.9375f) && close(grid.f32(0, 41, 5, 0), -0.9375f) && grid.f32(0, 39, 5, 0) == 0);
    CHECK(close(water.f32(59, 5).value_or(0), -4.4375f));

    d.own.width = 7;
    CHECK(!ts2::sim::reshapeMovedBeach(lot, hood, 1));
}

// A new lot that takes an old lot's id doesn't take over the business it ran.
void aNewLotHasNoBusiness() {
    ts2::sim::MoveHood hood = smallMoveHood();
    hood.newLots = {1};
    ts2::dbpf::PackageImage package;
    const auto put = [&](std::uint32_t type, std::uint32_t instance, const std::vector<std::uint8_t>& bytes) {
        package.dataOrder.push_back(package.resources.size());
        package.resources.push_back(ts2::dbpf::storeResource({type, 0xFFFFFFFF, instance, 0}, bytes));
    };
    put(ts2::business::kType, 1, ts2::business::write({}));
    put(ts2::business::kType, 2, ts2::business::write({}));
    put(ts2::ngbh::kType, 1, ts2::ngbh::writeRecord({}));
    CHECK(ts2::sim::writeNewLots(hood, package).empty());
    const auto has = [&](std::uint32_t type, std::uint32_t instance) {
        return std::ranges::any_of(package.resources, [&](const auto& r) { return r.key.type == type && r.key.instance == instance; });
    };
    CHECK(!has(ts2::business::kType, 1) && has(ts2::business::kType, 2) && has(ts2::nhood::kLotDescriptionType, 1));
}

void timeSpeedsUpWhileEveryoneSleeps() {
    namespace global = ts2::sim::global;
    ts2::sim::World world;
    auto person = [&](std::uint32_t guid) -> ts2::sim::SimObject& {
        auto& s = world.create(kObjectGroup, typed(guid, ts2::sim::kPersonType));
        s.x = s.y = 65536;
        s.personData[0x9E] = 1;
        return s;
    };
    const std::int16_t first = person(0x100).id, second = person(0x101).id, visitor = person(0x102).id;
    world.find(visitor)->personData[0x9E] = 0;
    std::vector<std::int16_t> globals(0x20, 0);
    ts2::sim::checkHeldSpeed(globals);
    globals[global::kSpeed] = 3;
    const auto frame = [&] { ts2::sim::speedThroughSleep(world, globals); return std::pair{globals[global::kSpeed], globals[global::kHeldSpeed]}; };
    using Speeds = std::pair<std::int16_t, std::int16_t>;
    CHECK((frame() == Speeds{std::int16_t{3}, std::int16_t{-1}}));
    world.find(first)->motives[11] = -50;
    CHECK((frame() == Speeds{std::int16_t{3}, std::int16_t{-1}}));
    world.find(second)->x = ts2::sim::kOffLot;
    CHECK((frame() == Speeds{std::int16_t{4}, std::int16_t{3}}));
    globals[global::kPaused] = 1;
    world.find(first)->motives[11] = 0;
    CHECK((frame() == Speeds{std::int16_t{4}, std::int16_t{3}}));
    globals[global::kPaused] = 0;
    CHECK((frame() == Speeds{std::int16_t{3}, std::int16_t{-1}}));
    world.find(first)->motives[11] = -50;
    (void)frame();
    ts2::sim::setSpeed(globals, 2);
    CHECK((frame() == Speeds{std::int16_t{2}, std::int16_t{2}}));
    world.find(first)->motives[11] = 0;
    CHECK((frame() == Speeds{std::int16_t{2}, std::int16_t{-1}}));
}

// A household's wardrobe is every binary index naming its collection, each object once in key
// order. Entries naming a missing collection, and collections of special households, count for
// nothing. Older binary indexes name their keys in fields of their own.
void householdWardrobesReadAsTheGame() {
    using ts2::scenegraph::Link;
    constexpr std::uint32_t kGroup = 0xFFFFFFFF, kOutfit = 0xEBCF3E27, kMeshOverlay = 0x0C1FE246;
    const auto refs = [](const std::vector<Link>& links) {
        testres::Bytes b;
        b.u32(0xDEADBEEF);
        b.u32(2);
        b.u32(static_cast<std::uint32_t>(links.size()));
        for (const auto& l : links) {
            b.u32(l.type);
            b.u32(l.group);
            b.u32(l.instance);
            b.u32(l.instanceHigh);
        }
        return b.out;
    };
    const auto uintProperty = [](const std::string& name, std::uint32_t value) {
        ts2::propset::Property p;
        p.name = name;
        p.word = value;
        return p;
    };
    std::vector<testres::Resource> resources;
    std::uint32_t next = 0x100;
    const auto entry = [&](const Link& collection, const Link& object) {
        resources.push_back({{ts2::content::kBinaryIndexType, kGroup, next, 0},
                             ts2::propset::writeBinary({uintProperty("binidx", 1), uintProperty("objectidx", 2), uintProperty("sortindex", 0)})});
        resources.push_back({{0xAC506764, kGroup, next, 0}, refs({{}, collection, object})});
        ++next;
    };
    const Link household3{ts2::content::kCollectionType, kGroup, 3, 0}, special{ts2::content::kCollectionType, kGroup, 32767, 0};
    resources.push_back({household3, ts2::propset::writeBinary({})});
    resources.push_back({special, ts2::propset::writeBinary({})});
    resources.push_back({{ts2::content::kCollectionType, kGroup, 4, 0}, ts2::propset::writeBinary({})});
    const Link jewelry{kMeshOverlay, 0x2C17B74A, 0xF359E494, 0}, top{kOutfit, 0x2C17B74A, 0x6CB41F68, 0}, shoes{kOutfit, 0x2C17B74A, 0x0C216932, 0};
    entry(household3, top);
    entry(household3, jewelry);
    entry(household3, top);
    entry(special, shoes);
    entry({ts2::content::kCollectionType, kGroup, 5, 0}, shoes);
    resources.push_back({{ts2::content::kBinaryIndexType, kGroup, next, 0},
                         ts2::propset::writeBinary({uintProperty("binid", 3), uintProperty("bingroupid", kGroup),
                                                    uintProperty("binrestypeid", ts2::content::kCollectionType), uintProperty("objectid", shoes.instance),
                                                    uintProperty("objectgroupid", shoes.group), uintProperty("objectrestypeid", kOutfit)})});
    resources.push_back({{0xAC506764, kGroup, next, 0}, refs({})});
    const auto bytes = testres::package(resources);
    ts2::dbpf::Package package{std::span<const std::uint8_t>(bytes)};
    const auto wardrobes = ts2::content::readHouseholdWardrobes(package);
    const auto same = [](const Link& a, const Link& b) {
        return a.type == b.type && a.group == b.group && a.instance == b.instance && a.instanceHigh == b.instanceHigh;
    };
    CHECK(wardrobes.size() == 2 && wardrobes.contains(3) && wardrobes.contains(4) && wardrobes.at(4).empty());
    const auto& owned = wardrobes.at(3);
    CHECK(owned.size() == 3 && same(owned[0], jewelry) && same(owned[1], shoes) && same(owned[2], top));

    // A family's wardrobe gains what it doesn't own yet, for ordinary families only.
    ts2::sim::World world;
    world.setFamilyWardrobes(wardrobes);
    const Link dug{kMeshOverlay, 0x2C17B74A, 0x134371A1, 0};
    CHECK(world.familyWardrobeHas(3, jewelry) && !world.familyWardrobeHas(3, dug) && !world.familyWardrobeHas(5, shoes));
    world.addToFamilyWardrobe(3, dug);
    world.addToFamilyWardrobe(3, dug);
    world.addToFamilyWardrobe(32767, dug);
    world.addToFamilyWardrobe(0, dug);
    CHECK(world.familyWardrobeHas(3, dug) && world.familyWardrobeHas(3, top) && !world.familyWardrobeHas(32767, dug) && !world.familyWardrobeHas(0, dug));
}

// A decoration's bounds are its model's box turned counter-clockwise and moved to its place, and
// the placing checks lots first, then the ground, then roads.
void lifetimeBenefitCostsFollowTheGame() {
    namespace lb = ts2::sim::lifetime_benefits;
    lb::Tables t;
    t.costs = {5, 7};
    t.hasCosts = true;
    CHECK(lb::cost(t, 1) == 5 && lb::cost(t, 2) == 7);
    CHECK(lb::cost(t, 3) == 0 && lb::cost(t, -1) == 0);
    t = {};
    CHECK(lb::cost(t, 3) == 1 && lb::cost(t, -1) == 1);
}

void talentBadgesFollowTheirTokens() {
    ts2::sim::Inventory inventory;
    const auto add = [&](std::uint32_t guid, std::vector<std::int16_t> values) {
        auto token = std::make_shared<ts2::sim::InventoryToken>();
        token->guid = guid;
        token->properties = std::move(values);
        inventory.singular.push_back(std::move(token));
    };
    constexpr std::uint32_t kRegister = 0x505FDC28, kSales = 0xB05FDC1B, kSewing = 0xD3DB2A27, kFishing = 0x12297157;
    add(kSewing, {999});
    add(kSales, {666});
    add(kRegister, {333});
    add(kFishing, {332});
    // Listed in the game's order, without the badge that isn't bronze yet.
    const auto badges = ts2::sim::talentBadges(inventory);
    const std::vector<ts2::sim::TalentBadge> expected{{kRegister, 0, 1}, {kSales, 4, 2}, {kSewing, 10, 3}};
    CHECK(badges == expected);
    CHECK(badges.size() == 3 && ts2::sim::talentBadgeName(badges[0]) == 1 && ts2::sim::talentBadgeName(badges[2]) == 33);
    // A motivational speech raises every badge by one, up to gold.
    add(0xF087AC5C, {});
    const auto raised = ts2::sim::talentBadges(inventory);
    CHECK(raised.size() == 4 && raised[0].level == 2 && raised[1].level == 3 && raised[2].token == kFishing && raised[2].level == 1 && raised[3].level == 3);
}

void businessPerksAreBoughtLikeTheGame() {
    namespace bp = ts2::sim::business_perks;
    using ts2::sim::DataValue;
    const bp::Tables tables{{{2, 3, 4}, {5, 6}}, {"Reward Points", "Two", "Three", "Four", "Five", "Six"}};
    ts2::sim::World world;
    constexpr std::int16_t kOwner = 66;
    auto& table = world.neighborDataTables(kOwner)[bp::kDataTable];
    table.values[DataValue::ofString("Reward Points")] = DataValue::ofInt(2);
    // A track is owned up to its highest perk, even past one that is missing.
    table.values[DataValue::ofString("Three")] = DataValue::ofBool(true);
    bp::State state = bp::load(world, tables, kOwner);
    const std::vector<int> before{2, 0}, bought{3, 0};
    CHECK(state.points == 2 && state.owned == before && state.chosen == before);
    CHECK(!bp::canChoose(state, 0, 1) && bp::canChoose(state, 0, 2) && bp::canChoose(state, 1, 0) && !bp::canChoose(state, 1, 1));
    bp::choose(state, 1, 0, true);
    bp::choose(state, 1, 1, true);
    CHECK(state.points == 0 && !bp::canChoose(state, 0, 2) && bp::canChoose(state, 1, 0));
    // Taking the lower level back takes the one above it too.
    bp::choose(state, 1, 0, false);
    CHECK(state.points == 2 && state.chosen[1] == 0);
    bp::choose(state, 0, 2, true);
    std::vector<std::int16_t> given;
    const std::vector<std::int16_t> expected{4};
    // A point earned while the dialog is open is kept.
    table.values[DataValue::ofString("Reward Points")] = DataValue::ofInt(3);
    bp::accept(world, tables, state, [&](std::int16_t perk) { given.push_back(perk); });
    CHECK(given == expected && world.neighborDataTablesChanged(kOwner));
    const bp::State after = bp::load(world, tables, kOwner);
    CHECK(after.points == 2 && after.owned == bought);
    CHECK(bp::has(world, kOwner, "Three") && !bp::has(world, kOwner, "Reward Points") && !bp::has(world, kOwner + 1, "Three"));
}

void memoriesFadeAndScore() {
    using namespace ts2::sim;
    Inventory inventory;
    const auto add = [&](std::uint16_t flags, std::int16_t start, std::int16_t end, std::int16_t fading, std::int16_t strength, std::int16_t matters) {
        InventoryToken token;
        token.flags = flags;
        token.properties = {0, 0, 0, 0, 0, 0, 0, start, end, fading, strength, matters};
        inventory.singular.push_back(std::make_shared<InventoryToken>(std::move(token)));
    };
    const auto strength = [&](std::size_t i) { return inventory.singular[i]->properties[10]; };
    CHECK(memoryScore(inventory, 64) == 0);
    add(3, 75, 5, 25, 5, 2);
    add(3, 50, 5, 25, 5, 4);
    add(3, 50, 0, 20325, 0, 7);
    add(3, -100, 10, 0, -100, 6);
    add(2, 100, 10, 25, 10, 2);
    CHECK(memoryScore(inventory, 64) == -26);

    inventory.singular.clear();
    add(3, 75, 0, -25, 60, 0);
    add(3, -100, 10, 25, -5, 0);
    add(3, 50, 0, 0, 40, 0);
    add(1, 75, 0, 25, 60, 0);
    fadeMemories(inventory);
    CHECK(strength(0) == 35 && strength(1) == 10 && strength(2) == 40 && strength(3) == 60);
    fadeMemories(inventory);
    fadeMemories(inventory);
    CHECK(strength(0) == 0 && strength(1) == 10);

    inventory.singular.clear();
    for (int i = 0; i < 1000; ++i) {
        add(i % 2 == 0 ? 2 : 3, 75, 0, 25, 0, 0);
    }
    dropFadedMemories(inventory);
    CHECK(inventory.singular.size() == 1000);
    add(2, 75, 0, 25, 0, 0);
    dropFadedMemories(inventory);
    CHECK(inventory.singular.size() == 1001 - 451);
}

void petsLearnCommandsAndBehaviors() {
    namespace learning = ts2::sim::pet_learning;
    using ts2::sim::DataValue;
    using Guids = std::vector<std::uint32_t>;
    constexpr std::uint32_t kStay = 0x1001, kSpeak = 0x1004, kHousebroken = 0x1065, kChair = 0x2000, kCareer = 0x3000;
    constexpr std::int16_t kPet = 12;
    class Code : public MemoryCodeSource {
    public:
        Guids guids{kStay, kSpeak, kHousebroken, kChair, kCareer};
        const Guids& objectTypeGuids() override { return guids; }
    } code;
    for (const std::uint32_t guid : code.guids) {
        code.addObjectType(0x7F000000 | guid, typed(guid));
    }
    code.setDefinitionField(kStay, 0x4B, 0x95);
    code.setDefinitionField(kStay, 0x4C, 1);
    code.setDefinitionField(kSpeak, 0x4B, 0x95);
    code.setDefinitionField(kSpeak, 0x4C, 4);
    code.setDefinitionField(kHousebroken, 0x4B, 0x96);
    code.setDefinitionField(kHousebroken, 0x4C, 101);
    code.addConstants(0x7F000000 | kCareer, 0x1004, {4, 2, 9, 2, 1, 3, 4});
    code.addStrings(0x7F000000 | kHousebroken, 0x12D, {"Yardbroken", "Indoors"});

    ts2::sim::World world;
    CHECK(learning::items(world, code, kPet, learning::Kind::Command).empty());
    auto& values = world.neighborDataTables(kPet)[learning::kDataTable].values;
    values[DataValue::ofInt(kStay)] = DataValue::ofInt(1000);
    values[DataValue::ofInt(kSpeak)] = DataValue::ofInt(999);
    values[DataValue::ofInt(kHousebroken)] = DataValue::ofInt(-250);
    values[DataValue::ofInt(kChair)] = DataValue::ofInt(1000);
    values[DataValue::ofInt(0x7777)] = DataValue::ofInt(1000);
    values[DataValue::ofString("Stay")] = DataValue::ofInt(1000);
    const std::vector<learning::Item> behaviors{{kHousebroken, -250}}, commands{{kStay, 1000}};
    CHECK(learning::items(world, code, kPet, learning::Kind::Behavior) == behaviors);
    CHECK(learning::items(world, code, kPet, learning::Kind::Command).size() == 2);
    const auto learned = learning::learnedCommands(world, code, kPet);
    CHECK(learned == commands);

    const auto types = learning::commandTypes(code);
    const std::map<std::int16_t, std::uint32_t> expected{{std::int16_t{1}, kStay}, {std::int16_t{4}, kSpeak}};
    CHECK(types == expected);
    const auto& career = *code.objectType(kCareer);
    CHECK(learning::commandsForPromotion(code, career, 0, types, {}).empty());
    CHECK(learning::commandsForPromotion(code, career, 1, types, learned) == Guids{kSpeak});
    CHECK((learning::commandsForPromotion(code, career, 2, types, {}) == Guids{kSpeak, kStay}));
    CHECK(learning::commandsForPromotion(code, career, 2, types, learned) == Guids{kSpeak});
    CHECK(learning::commandsForPromotion(code, *code.objectType(kChair), 2, types, learned).empty());
    CHECK(learning::oppositeTexts(code, kHousebroken).name == "Yardbroken" && learning::texts(code, 0x7777).name.empty());
}

void shopPricesFollowTheGame() {
    namespace shop = ts2::sim::shop;
    using ts2::sim::DataValue;
    // The game's own markups and wholesale share.
    const shop::Prices prices{0.9f, {0.5, 0.8, 1.05, 1.15, 1.25, 1.5, 2.0}};
    CHECK(shop::baseCost(prices, 1000) == 900 && shop::baseCost(prices, 0) == 1);
    // Halves go to the even number.
    CHECK(shop::baseCost(prices, 5) == 4 && shop::baseCost(prices, 15) == 14);
    CHECK(shop::wholesaleCost(1000, 0.7f) == 700 && shop::wholesaleCost(1000, std::numeric_limits<float>::quiet_NaN()) == 1);
    CHECK(shop::percentOverCost(prices, 4, 0.9f) == 15 && shop::percentOverCost(prices, 1, 0.9f) == -50);
    CHECK(shop::percentOverCost(prices, 4, 0.7f) == 37);

    ts2::sim::SimObject object;
    CHECK(shop::askedPrice(prices, object).price == 0);
    auto& table = object.dataTables[1];
    table.values[DataValue::ofInt(1)] = DataValue::ofInt(1125);
    table.values[DataValue::ofInt(2)] = DataValue::ofInt(900);
    CHECK(shop::askedPrice(prices, object).price == 1125 && shop::askedPrice(prices, object).level == 5);
    table.values[DataValue::ofInt(1)] = DataValue::ofInt(1000);
    CHECK(shop::askedPrice(prices, object).level == shop::kCustomPrice);

    // The Secret Network's cheaper and dearer catalogs add up.
    ts2::sim::Inventory household;
    CHECK(shop::householdPrice(household, 999) == 999);
    const auto give = [&](std::uint32_t guid, std::int16_t percent) {
        auto token = std::make_shared<ts2::sim::InventoryToken>();
        token->guid = guid;
        token->properties = {0, percent};
        household.singular.push_back(token);
    };
    give(0x74D328A8, 20);
    CHECK(shop::householdPrice(household, 999) == 799 && shop::householdPrice(household, 1) == 1);
    give(0xF4D3289F, 30);
    CHECK(shop::householdPrice(household, 1000) == 1100);
}

void scriptTextListsAreRead() {
    ts2::sim::LuaRuntime runtime;
    ts2::sim::ScriptCall call;
    CHECK(runtime.runSource("Setup", "names = {'One', 'Two', 3, 'Four'}", call));
    const std::vector<std::string> expected{"One", "Two"};
    CHECK(runtime.textList("names", 10) == expected);
    CHECK(runtime.textList("names", 1).size() == 1 && runtime.textList("missing", 10).empty());
}

void decorationsPlaceByTheGameRules() {
    using ts2::sim::DecorationProblem;
    const auto b = ts2::sim::decorationBounds({-1, -2, 1, 2}, {100, 50, 0}, 90);
    CHECK(std::abs(b[0] - 98) < 1e-4f && std::abs(b[1] - 49) < 1e-4f && std::abs(b[2] - 102) < 1e-4f && std::abs(b[3] - 51) < 1e-4f);

    ts2::sim::MoveHood hood = smallMoveHood();
    const auto at = [](float x, float y) {
        ts2::nhood::PlacedRecord d;
        d.position = {x, y, 0};
        d.bounds = ts2::sim::decorationBounds({-1, -1, 1, 1}, d.position, 0);
        return d;
    };
    const ts2::sim::DecorationRules tree{true, true, false, 0};
    CHECK(ts2::sim::checkDecoration(hood, at(105, 105), tree) == DecorationProblem::None);
    // Over the lot, which is also on the road, the lot is the reason given.
    CHECK(ts2::sim::checkDecoration(hood, at(55, 25), tree) == DecorationProblem::OnLot);
    CHECK(ts2::sim::checkDecoration(hood, at(55, 105), tree) == DecorationProblem::OnRoad);
    CHECK(ts2::sim::checkDecoration(hood, at(55, 105), {true, false, true, 0}) == DecorationProblem::None);
    CHECK(ts2::sim::checkDecoration(hood, at(105, 105), {true, false, false, 1}) == DecorationProblem::NotWater);
    CHECK(ts2::sim::checkDecoration(hood, at(105, 105), {true, false, false, 2}) == DecorationProblem::None);
    hood.terrain.seaLevel = 120;
    CHECK(ts2::sim::checkDecoration(hood, at(105, 105), tree) == DecorationProblem::NotLand);
    CHECK(ts2::sim::checkDecoration(hood, at(105, 105), {true, false, false, 1}) == DecorationProblem::None);
    // Over water, a decoration that needs land or water floats at the sea level.
    CHECK(ts2::sim::decorationHeight(hood, 105, 105, 1) == 120);
    CHECK(std::abs(ts2::sim::decorationHeight(hood, 105, 105, 2) - 99.9375f) < 1e-4f);

    // Changes apply in order: one added, then moved, then the old plant removed. One no longer there
    // is counted as missing.
    using Kind = ts2::sim::DecorationChange::Kind;
    ts2::nhood::ObjectsRecord objects;
    objects.flora.push_back(at(20, 20));
    const auto added = at(30, 30), moved = at(40, 40);
    const std::vector<ts2::sim::DecorationChange> changes{
        {Kind::Add, false, {}, added}, {Kind::Move, false, added, moved}, {Kind::Remove, true, at(20, 20), {}}, {Kind::Remove, true, at(90, 90), {}}};
    CHECK(ts2::sim::applyDecorationChanges(objects, changes) == 1);
    CHECK(objects.flora.empty() && objects.decorations.size() == 1 && objects.decorations[0].position == moved.position);
}

// The game-wide inventory record as a game that answered No to Game Tips keeps it: two "asked" flag
// tokens (flag 1, with the Game Edition it was asked in) and no "tips on" flag 2. It reads to its
// tokens and writes back to the same bytes, and a lot's scripts change the one inventory the store
// shares, which goes back into the package with the other resources kept.
void gameWideInventoryKeepsTheGameTipsFlags() {
    const std::vector<std::uint8_t> record = {
        0xD8, 0x00, 0x00, 0x00, 0xBE, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
        0x3A, 0x63, 0xF5, 0xAE, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00,
        0x00, 0x00, 0x01, 0x00, 0x81, 0x00, 0x3A, 0x63, 0xF5, 0xAE, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x01, 0x00, 0xFF, 0xFF};
    const auto saved = ts2::ngbh::readGameWideRecord(record);
    CHECK(saved && saved->counted.empty() && saved->singular.size() == 2);
    CHECK(saved->singular[0].guid == 0xAEF5633A && (saved->singular[0].properties == std::vector<std::int16_t>{1, 0x81}));
    CHECK((saved->singular[1].properties == std::vector<std::int16_t>{1, -1}));
    CHECK(ts2::ngbh::writeGameWideRecord(*saved) == record);
    for (const std::uint8_t version : std::array<std::uint8_t, 2>{0xCA, 0xD9}) {
        std::vector<std::uint8_t> otherVersion = record;
        otherVersion[0] = version;
        CHECK(!ts2::ngbh::readGameWideRecord(otherVersion));
    }
    CHECK(!ts2::ngbh::readGameWideRecord(std::span(record).first(59)));

    ts2::dbpf::PackageImage image;
    const std::vector<std::uint8_t> other(100, 7);
    image.resources = {ts2::dbpf::storeResource({0x8CC0A14B, 0xFFFFFFFF, 0x8CC0A14B, 0}, other),
                       ts2::dbpf::storeResource({ts2::ngbh::kGameWideType, 0xFFFFFFFF, 1, 0}, record)};
    image.dataOrder = {0, 1};
    const std::vector<std::uint8_t> package = ts2::dbpf::writeImage(image);
    auto shared = std::make_shared<ts2::sim::Inventory>(*ts2::sim::gameWideFromPackage(package));
    ts2::sim::World world;
    world.setGameWideInventory(shared);
    world.inventory(ts2::sim::InventoryKind::GameWide, 0)->singular.push_back(
        std::make_shared<ts2::sim::InventoryToken>(ts2::sim::InventoryToken{0xAEF5633A, 0, 0, 0, 0, {2}}));
    CHECK(shared->singular.size() == 3 && world.usedInventories().empty());
    const std::vector<std::uint8_t> written = ts2::sim::packageWithGameWide(package, *shared);
    const auto back = ts2::sim::gameWideFromPackage(written);
    CHECK(back && back->singular.size() == 3 && back->singular[2]->properties == std::vector<std::int16_t>{2});
    const ts2::dbpf::PackageImage reread = ts2::dbpf::readImage(written);
    CHECK(reread.resources.size() == 2 && reread.resources[0].key.type == 0x8CC0A14B &&
          ts2::sim::lot_save_detail::bodyOf(reread.resources[0]) == other);
}

// A new save folder's NeighborhoodManager.package holds the game-wide record at version 0xCB. The
// store reads its one flag token, leaves the file alone while nothing changes, and writes a change at
// version 0xD8 with every other byte of the record kept. A broken record leaves the file alone.
void gameWideStoreReadsANewFoldersRecord() {
    const std::vector<std::uint8_t> record = {
        0xCB, 0x00, 0x00, 0x00, 0xBE, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
        0x3A, 0x63, 0xF5, 0xAE, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00,
        0x00, 0x00, 0x01, 0x00, 0x81, 0x00};
    const auto saved = ts2::ngbh::readGameWideRecord(record);
    CHECK(saved && saved->counted.empty() && saved->singular.size() == 1);
    CHECK(saved->singular[0].guid == 0xAEF5633A && (saved->singular[0].properties == std::vector<std::int16_t>{1, 0x81}));
    std::vector<std::uint8_t> newest = record;
    newest[0] = 0xD8;
    CHECK(ts2::ngbh::writeGameWideRecord(*saved) == newest);

    const std::filesystem::path folder = std::filesystem::temp_directory_path() / "ts2_game_wide_store_test";
    const std::filesystem::path file = folder / "Neighborhoods" / "NeighborhoodManager.package";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(file.parent_path());
    const auto put = [&](std::span<const std::uint8_t> body) {
        ts2::dbpf::PackageImage image;
        image.resources = {ts2::dbpf::storeResource({ts2::ngbh::kGameWideType, 0xFFFFFFFF, 1, 0}, body)};
        image.dataOrder = {0};
        const std::vector<std::uint8_t> bytes = ts2::dbpf::writeImage(image);
        std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        return bytes;
    };
    const auto onDisk = [&] {
        std::ifstream in(file, std::ios::binary);
        return std::vector<std::uint8_t>{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    };
    const auto flag = [](std::int16_t id) {
        return std::make_shared<ts2::sim::InventoryToken>(ts2::sim::InventoryToken{0xAEF5633A, 0, 0, 0, 0, {id}});
    };
    {
        const ts2::paths::SaveFolderLock lock(folder);
        CHECK(lock.held());
        const std::vector<std::uint8_t> before = put(record);
        const ts2::sim::GameWideStore store(folder);
        CHECK(store.inventory()->singular.size() == 1);
        store.save(&lock);
        CHECK(onDisk() == before);
        store.inventory()->singular.push_back(flag(2));
        store.save(&lock);
        const ts2::sim::GameWideStore again(folder);
        CHECK(again.inventory()->singular.size() == 2 && again.inventory()->singular[1]->properties == std::vector<std::int16_t>{2});

        const std::vector<std::uint8_t> broken = put(std::span(record).first(record.size() - 1));
        const ts2::sim::GameWideStore refused(folder);
        CHECK(refused.inventory()->singular.empty());
        refused.inventory()->singular.push_back(flag(2));
        refused.save(&lock);
        CHECK(onDisk() == broken);
    }
    std::filesystem::remove_all(folder);
}

// The family living on the lot saves the lot's funds as both its funds and its last saved funds,
// and another family keeps its own. A relationship record takes the neighbor's values as they are
// now, grown ones included.
void savingALotWritesTheFamilyFundsAndRelationships() {
    ts2::sim::World world;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {9, 10};
    hood->familyLots = {{1, 4}, {2, 7}};
    hood->relationships[{std::int16_t{9}, std::int16_t{10}}] = {45, 49152, 20};
    world.setNeighborhood(hood);
    world.setLotNumber(4);
    world.neighborRelationship(9, 10).resize(10, 0);
    ts2::fami::Family family;
    family.version = ts2::fami::kWrittenVersion;
    family.lot = 4;
    family.funds = family.funds2 = 4242;
    ts2::fami::Family other = family;
    other.lot = 7;
    std::array<std::int16_t, ts2::simi::kGlobalCount> globals{};
    ts2::sim::setFunds(globals, -12345);
    CHECK(ts2::sim::funds(globals) == -12345);
    ts2::sim::setFunds(globals, 742);
    ts2::dbpf::PackageImage neighborhood;
    neighborhood.resources = {ts2::dbpf::storeResource({ts2::fami::kType, 0xFFFFFFFF, 1, 0}, ts2::fami::write(family)),
                              ts2::dbpf::storeResource({ts2::fami::kType, 0xFFFFFFFF, 2, 0}, ts2::fami::write(other)),
                              ts2::dbpf::storeResource({ts2::srel::kType, 0xFFFFFFFF, 0x9000A, 0},
                                                       ts2::srel::writeRecord({{45, 49152, 20}}))};
    neighborhood.dataOrder = {0, 1, 2};
    const ts2::sim::HoodSaveCounts counts = ts2::sim::fillNeighborhoodPackage(neighborhood, {}, 1, world, globals);
    const auto body = [&](std::size_t i) {
        const auto& stored = neighborhood.resources[i];
        return stored.compressed ? ts2::qfs::decompress(stored.bytes) : stored.bytes;
    };
    const ts2::fami::Family saved = ts2::fami::parse(body(0)), kept = ts2::fami::parse(body(1));
    const auto relationship = ts2::srel::readRecord(body(2));
    CHECK(counts.family && saved.funds == 742 && saved.funds2 == 742 && kept.funds == 4242 && kept.funds2 == 4242);
    const std::vector<std::int32_t> grown{45, 49152, 20, 0, 0, 0, 0, 0, 0, 0};
    CHECK(counts.relationships == 1 && relationship && relationship->values == grown);
}

void oldBytesAfterARelationshipStay() {
    ts2::sim::World world;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {9, 10};
    hood->relationships[{std::int16_t{9}, std::int16_t{10}}] = {45, 1, 20};
    world.setNeighborhood(hood);
    world.neighborRelationship(9, 10) = {50, 1, 20};
    const std::vector<std::uint8_t> extra(12, 0xAB);
    auto stored = ts2::srel::writeRecord({{45, 1, 20}});
    stored.insert(stored.end(), extra.begin(), extra.end());
    ts2::dbpf::PackageImage neighborhood;
    neighborhood.resources = {ts2::dbpf::storeResource({ts2::srel::kType, 0xFFFFFFFF, 0x9000A, 0}, stored)};
    neighborhood.dataOrder = {0};
    const std::array<std::int16_t, ts2::simi::kGlobalCount> globals{};
    CHECK(ts2::sim::fillNeighborhoodPackage(neighborhood, {}, 1, world, globals).relationships == 1);
    const auto& saved = neighborhood.resources.front();
    auto expected = ts2::srel::writeRecord({{50, 1, 20}});
    expected.insert(expected.end(), extra.begin(), extra.end());
    CHECK((saved.compressed ? ts2::qfs::decompress(saved.bytes) : saved.bytes) == expected);
}

// The order the game saves a description's relationship list in, from its own saves: Vidcund
// Curious's list after he met Armando Cox (0x1AE), and a list whose 0x37 and 0x7A share a bucket
// and swap when it is loaded and saved again.
void relationshipListsTakeTheGamesTableOrder() {
    const std::vector<std::uint32_t> vidcund{0xE4, 0x65, 0x13A, 0x72, 0xF9, 0x34, 0x71, 0xFA, 0x3B, 0xF8, 0xE3, 0xE5, 0x31, 0x2B, 0x32};
    const std::vector<std::uint32_t> met{0x1AE};
    const std::vector<std::uint32_t> withArmando{0xE4, 0x1AE, 0x65, 0x13A, 0x72, 0xF9, 0x34, 0x71, 0xFA, 0x3B, 0xF8, 0xE3, 0xE5, 0x31, 0x2B, 0x32};
    std::vector<std::uint32_t> partners = vidcund;
    partners.push_back(0x1AE);
    CHECK(ts2::sim::savedRelationshipList(ts2::sim::loadedRelationshipTable(vidcund), partners, met) == withArmando);
    const std::vector<std::uint32_t> saved{0x77, 0x79, 0xF9, 0x7E, 0x64, 0x2A, 0x34, 0x76, 0xF8, 0x36, 0x31, 0x38, 0x2B, 0x2D, 0x35, 0x37, 0x7A};
    const std::vector<std::uint32_t> savedAgain{0x77, 0x79, 0xF9, 0x7E, 0x64, 0x2A, 0x34, 0x76, 0xF8, 0x36, 0x31, 0x38, 0x2B, 0x2D, 0x35, 0x7A, 0x37};
    const std::vector<std::uint32_t> table = ts2::sim::loadedRelationshipTable(saved);
    CHECK(table == savedAgain && ts2::sim::savedRelationshipList(table, saved, {}) == savedAgain);
    std::vector<std::uint32_t> growing = ts2::sim::loadedRelationshipTable(vidcund);
    ts2::sim::addToRelationshipTable(growing, 0x1AE);
    CHECK(growing == withArmando);
}

// An object keeps the objects it holds relationship variables towards in the same table: the game
// saved the baby Star (object 124) listing 282, 214 and 43. One that goes leaves the table.
void objectRelationshipTablesTakeTheGamesOrder() {
    ts2::sim::World world;
    const auto make = [&](std::int16_t id) -> ts2::sim::SimObject& { return world.restore(id, kObjectGroup, typed(0x51515151, 0)); };
    ts2::sim::SimObject& star = make(124);
    make(43);
    ts2::sim::SimObject& gone = make(214);
    make(282);
    for (const std::int16_t to : std::initializer_list<std::int16_t>{43, 214, 282}) {
        world.relationship(star.id, to).resize(1, 0);
    }
    CHECK((star.relationshipTable == std::vector<std::uint32_t>{282, 214, 43}));
    world.remove(gone);
    world.purge();
    CHECK((world.find(124)->relationshipTable == std::vector<std::uint32_t>{282, 43}));
}

void savingALotWritesChangedSimsWhoAreElsewhere() {
    ts2::sim::World world;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {0x2B, 0x1AE};
    hood->neighbors[0x2B].personData.assign(ts2::sdsc::Record{}.personData.size(), 0);
    hood->neighbors[0x1AE].personData.assign(ts2::sdsc::Record{}.personData.size(), 0);
    world.setNeighborhood(hood);
    (*world.neighborPersonData(0x2B))[0x58] = 7;
    (*world.neighborPersonData(0x1AE))[0x58] = 0;
    world.neighborRelationship(0x1AE, 0x2B);
    ts2::sdsc::Record record, other;
    record.neighborId = 0x2B;
    other.neighborId = 0x1AE;
    ts2::dbpf::PackageImage neighborhood;
    neighborhood.resources = {ts2::dbpf::storeResource({ts2::sdsc::kType, 0xFFFFFFFF, 0x2B, 0}, ts2::sdsc::writeRecord(record)),
                              ts2::dbpf::storeResource({ts2::sdsc::kType, 0xFFFFFFFF, 0x1AE, 0}, ts2::sdsc::writeRecord(other)),
                              ts2::dbpf::storeResource({ts2::srel::kType, 0xFFFFFFFF, 0x1AE002B, 0}, ts2::srel::writeRecord({{9}}))};
    neighborhood.dataOrder = {0, 1, 2};
    const auto body = [&](std::size_t i) {
        const auto& stored = neighborhood.resources[i];
        return stored.compressed ? ts2::qfs::decompress(stored.bytes) : stored.bytes;
    };
    ts2::sim::HoodSaveCounts counts = ts2::sim::fillNeighborhoodPackage(neighborhood, {}, 1, world, {});
    CHECK(counts.descriptions == 1 && counts.relationships == 0);
    CHECK(ts2::sdsc::readRecord(body(0))->personData[0x58] == 7);
    CHECK(ts2::srel::readRecord(body(2))->values == std::vector<std::int32_t>{9});

    world.neighborRelationship(0x1AE, 0x2B).assign(2, 5);
    counts = ts2::sim::fillNeighborhoodPackage(neighborhood, {}, 1, world, {});
    CHECK(counts.relationships == 1 && (ts2::srel::readRecord(body(2))->values == std::vector<std::int32_t>{5, 5}));
    CHECK(ts2::sdsc::readRecord(body(1))->relationships == std::vector<std::uint32_t>{0x2B});
}

// A relationship made during play that holds values gets a record, and its neighbor's description
// lists it. One a failed lookup left empty is not saved.
void savingALotAddsNewRelationships() {
    ts2::sim::World world;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {0x2B, 0x1AE};
    hood->neighbors[0x2B] = {};
    hood->neighbors[0x2B].relationshipTable = {0xF9};
    hood->neighbors[0x1AE] = {};
    hood->relationships[{std::int16_t{0x2B}, std::int16_t{0xF9}}] = {1};
    world.setNeighborhood(hood);
    world.neighborRelationship(0x2B, 0x1AE).assign(10, 0);
    world.neighborRelationship(0x2B, 0x1AE)[0] = 8;
    world.neighborRelationship(0x1AE, 0x2B);  // looked up and left empty
    ts2::sdsc::Record record;
    record.neighborId = 0x2B;
    record.relationships = {0xF9};
    ts2::sdsc::Record other;
    other.neighborId = 0x1AE;
    ts2::dbpf::PackageImage neighborhood;
    neighborhood.resources = {ts2::dbpf::storeResource({ts2::sdsc::kType, 0xFFFFFFFF, 0x2B, 0}, ts2::sdsc::writeRecord(record)),
                              ts2::dbpf::storeResource({ts2::sdsc::kType, 0xFFFFFFFF, 0x1AE, 0}, ts2::sdsc::writeRecord(other)),
                              ts2::dbpf::storeResource({ts2::srel::kType, 0xFFFFFFFF, 0x2B00F9, 0}, ts2::srel::writeRecord({{1}}))};
    neighborhood.dataOrder = {0, 1, 2};
    const ts2::sim::HoodSaveCounts counts = ts2::sim::fillNeighborhoodPackage(neighborhood, {}, 1, world, {});
    const auto body = [&](std::size_t i) {
        const auto& stored = neighborhood.resources[i];
        return stored.compressed ? ts2::qfs::decompress(stored.bytes) : stored.bytes;
    };
    const auto vidcund = ts2::sdsc::readRecord(body(0));
    const std::vector<std::uint32_t> listed{0x1AE, 0xF9};
    CHECK(counts.relationships == 1 && counts.descriptions == 1 && neighborhood.resources.size() == 4 && vidcund &&
          vidcund->relationships == listed);
    const auto made = ts2::srel::readRecord(body(3));
    CHECK(neighborhood.resources[3].key.instance == 0x2B01AE && made && made->values.size() == 10 && made->values[0] == 8 &&
          neighborhood.dataOrder.size() == 4);
}

// A baby born this run gets its description and DNA in the neighborhood, joins its family's
// members after the others and the family ties, and the counter new neighbor ids start from moves
// past it. The ids come from that saved counter, as Star Curious's 0x301 did.
void savingALotWritesANewbornsNeighborhoodRecords() {
    ts2::sim::World world;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {0xF8};
    hood->neighbors[0xF8] = {};
    hood->neighbors[0xF8].guid = 0xCDBA17B7;
    hood->familyLots = {{1, 4}};
    hood->familyMembers[1] = {0xCDBA17B7};
    hood->familyTies[0xF8] = {{3, std::int16_t{0x2B}}};
    hood->nextNeighborId = std::int16_t{0x301};
    world.setNeighborhood(hood);
    ts2::sim::SavedNeighbor star;
    star.guid = 0xB805E5AA;
    star.personData.assign(231, 0);
    star.genes = {{ts2::sim::kHairGene, {"00000001-0000-0000-0000-000000000000", "00000001-0000-0000-0000-000000000000"}},
                  {ts2::sim::kFaceGene, {"nose,brow,jaw,", ""}}};
    const std::optional<std::int16_t> id = world.addNeighbor(std::move(star));
    CHECK(id == std::int16_t{0x301});
    world.setFamilyTie(0xF8, 0x301, ts2::famt::TieType::Father);
    world.addFamilyMember(1, 0xB805E5AA);
    ts2::fami::Family family;
    family.version = ts2::fami::kWrittenVersion;
    family.lot = 4;
    family.members = {0xCDBA17B7};
    ts2::famt::FamilyTies ties;
    ties.version = ts2::famt::kWrittenVersion;
    ties.sims = {{std::int16_t{0xF8}, 1, {{3, std::int16_t{0x2B}}}}};
    ts2::dbpf::PackageImage neighborhood;
    neighborhood.resources = {ts2::dbpf::storeResource({ts2::fami::kType, 0xFFFFFFFF, 1, 0}, ts2::fami::write(family)),
                              ts2::dbpf::storeResource({ts2::famt::kType, 0xFFFFFFFF, 0, 0}, ts2::famt::write(ties)),
                              ts2::dbpf::storeResource({ts2::lotrecords::kShortRecordType, 0xFFFFFFFF, 0, 0},
                                                       ts2::lotrecords::writeShortRecord(0x301)),
                              ts2::dbpf::storeResource({ts2::lotrecords::kDnaIndexType, 0xFFFFFFFF, 0, 0},
                                                       ts2::lotrecords::writeDnaIndex({2}))};
    neighborhood.dataOrder = {0, 1, 2, 3};
    // Until its character file is written a save leaves the baby out everywhere.
    ts2::dbpf::PackageImage leftOut = neighborhood;
    const ts2::sim::HoodSaveCounts without = ts2::sim::fillNeighborhoodPackage(leftOut, {}, 1, world, {});
    CHECK(without.newNeighbors == 0 && without.newDna == 0 && without.familyMembers == 0 && !without.familyTies &&
          !without.neighborCounter && leftOut.resources.size() == 4);
    const ts2::sim::HoodSaveCounts counts =
        ts2::sim::fillNeighborhoodPackage(neighborhood, {}, 1, world, {}, std::set<std::int16_t>{});
    const auto body = [&](const ts2::dbpf::StoredResource& stored) {
        return stored.compressed ? ts2::qfs::decompress(stored.bytes) : stored.bytes;
    };
    const auto find = [&](std::uint32_t type, std::uint32_t instance) -> const ts2::dbpf::StoredResource* {
        for (const auto& r : neighborhood.resources) {
            if (r.key.type == type && r.key.instance == instance) {
                return &r;
            }
        }
        return nullptr;
    };
    CHECK(counts.newNeighbors == 1 && counts.newDna == 1 && counts.familyMembers == 1 && counts.familyTies &&
          counts.neighborCounter && neighborhood.dataOrder.size() == neighborhood.resources.size());
    const auto* description = find(ts2::sdsc::kType, 0x301);
    const auto record = description ? ts2::sdsc::readRecord(body(*description)) : std::nullopt;
    CHECK(record && record->neighborId == 0x301 && record->guid == 0xB805E5AA && record->value1 == 0 && record->value2 == 0);
    const auto* dna = find(ts2::types::kSimDna, 0x301);
    const std::string expected =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<cGZPropertySetString>\n"
        "  <AnyString key=\"1\" type=\"0x0b8bea18\">00000001-0000-0000-0000-000000000000</AnyString>\n"
        "  <AnyString key=\"268435457\" type=\"0x0b8bea18\">00000001-0000-0000-0000-000000000000</AnyString>\n"
        "  <AnyString key=\"5\" type=\"0x0b8bea18\">nose,brow,jaw,</AnyString>\n"
        "  <AnyString key=\"268435461\" type=\"0x0b8bea18\"></AnyString>\n</cGZPropertySetString>";
    const auto dnaBody = dna ? body(*dna) : std::vector<std::uint8_t>{};
    CHECK(std::string(dnaBody.begin(), dnaBody.end()) == expected);
    const std::vector<std::uint32_t> indexed{2, 0x301};
    CHECK(ts2::lotrecords::readDnaIndex(body(*find(ts2::lotrecords::kDnaIndexType, 0))) == indexed);
    const std::vector<std::uint32_t> members{0xCDBA17B7, 0xB805E5AA};
    CHECK(ts2::fami::parse(body(*find(ts2::fami::kType, 1))).members == members);
    const ts2::famt::FamilyTies saved = ts2::famt::parse(body(*find(ts2::famt::kType, 0)));
    CHECK(saved.sims.size() == 2 && saved.sims[0].ties.size() == 2 && saved.sims[0].ties[1].type == 4 &&
          saved.sims[0].ties[1].other == 0x301 && saved.sims[1].sim == 0x301 && saved.sims[1].value == 1 &&
          saved.sims[1].ties.size() == 1 && saved.sims[1].ties[0].type == 0 && saved.sims[1].ties[0].other == 0xF8);
    CHECK(ts2::lotrecords::readShortRecord(body(*find(ts2::lotrecords::kShortRecordType, 0))) == std::uint16_t{0x302});
}

// A new character file starts as its template's group without the name map, regrouped, the
// object definition a person under the new GUID named after the file and first name, and gets
// the name text and installed packs record. It takes the first free file number.
void newCharacterFilesStartFromTheirTemplate() {
    std::vector<std::uint8_t> definition(64 + 2 * 0x6C, 0);
    const std::string templateName = "TemplatePerson";
    std::copy(templateName.begin(), templateName.end(), definition.begin());
    definition[64 + 2 * 0x09] = 0x10;
    definition[64 + 2 * 0x29] = 0xD0;
    definition[64 + 2 * 0x29 + 1] = 0x07;
    definition.insert(definition.end(), {14, 0, 0, 0});
    definition.insert(definition.end(), templateName.begin(), templateName.end());
    const std::vector<ts2::sim::TemplateResource> templ{
        {{ts2::types::kObjectDefinition, 0x7FEDFE16, 0x80, 0}, definition},
        {{0x42484156, 0x7FEDFE16, 0x1000, 0}, {1, 2, 3}},
        {{0x4E524546, 0x7FEDFE16, 0x80, 0}, {9}}};
    ts2::sim::NewCharacter star;
    star.fileName = "N002_User00569";
    star.firstName = "Star";
    star.surname = "Curious";
    star.guid = 0xB805E5AA;
    star.templateGuid = 0x7FD96B54;
    const std::vector<std::uint8_t> packs{0xE0, 0x50};
    const ts2::dbpf::PackageImage made = ts2::sim::newCharacterPackage(templ, star, packs);
    CHECK(made.resources.size() == 4 && made.dataOrder.size() == 4);
    const auto body = [&](std::size_t i) {
        const auto& r = made.resources[i];
        return r.compressed ? ts2::qfs::decompress(r.bytes) : r.bytes;
    };
    const auto objd = body(0);
    const auto field = [&](std::size_t i) { return objd[64 + 2 * i] | objd[65 + 2 * i] << 8; };
    const std::string name = "N002_User00569 - Star";
    CHECK(made.resources[0].key.group == 0xFFFFFFFF && std::string(reinterpret_cast<const char*>(objd.data())) == name &&
          field(0x09) == 2 && field(0x0E) == 0xE5AA && field(0x0F) == 0xB805 && field(0x1D) == 0xE5AA &&
          field(0x1E) == 0xB805 && field(0x46) == 0x6B54 && field(0x47) == 0x7FD9 && objd.size() == 64 + 2 * 0x6C + 4 + name.size());
    const std::vector<std::uint8_t> copied{1, 2, 3};
    CHECK(made.resources[1].key.type == 0x42484156 && made.resources[1].key.group == 0xFFFFFFFF && body(1) == copied);
    const auto names = ts2::str::readRecord(body(2));
    CHECK(made.resources[2].key.type == ts2::types::kCatalogString && made.resources[2].key.instance == 0x7D0 && names &&
          names->entries.size() == 3 && names->entries[0].value == "Star" && names->entries[1].value.empty() &&
          names->entries[2].value == "Curious" && names->entries[2].description == ts2::sim::kNewNameComment);
    CHECK(made.resources[3].key.type == 0xEBFEE342 && body(3) == packs);
    const std::vector<std::string> existing{"N002_User00000.package", "N002_User00002.package"};
    CHECK(ts2::sim::newCharacterFileName("N002", existing) == "N002_User00001");
    // A file renamed in another case still holds its number.
    const std::vector<std::string> renamed{"n002_user00000.package"};
    CHECK(ts2::sim::newCharacterFileName("N002", renamed) == "N002_User00001");
}

void aMadeSimsFaceOverlaysComeInAnyOrder() {
    const auto part = [](std::uint32_t type, std::uint32_t subtype) {
        ts2::scene::CatalogPart p;
        p.key.type = type;
        p.subtype = subtype;
        return p;
    };
    constexpr std::uint32_t kTexture = 0x2C1FD8A1, kMesh = 0x0C1FE246;
    const auto brows = part(kTexture, 1), eyes = part(kTexture, 3), makeup = part(kTexture, 4), glasses = part(kMesh, 5), other = part(kMesh, 11);
    using Worn = std::vector<ts2::sim::WornOverlay>;
    const auto sorted = [](const Worn& worn) {
        ts2::sim::MadeLookParts parts;
        ts2::sim::sortFaceOverlays(worn, parts);
        return parts;
    };
    const auto usual = sorted({{&brows, "b"}, {&eyes, "e"}, {&glasses, "g"}, {&makeup, "m"}});
    CHECK(usual.browFamily == "b" && usual.browFirst && usual.meshOverlays.size() == 1);
    CHECK((usual.facialHairFamilies == std::vector<std::string>{"m"} && usual.overlayOrder == std::vector<std::string>{"g", "m"}));
    const auto eyesFirst = sorted({{&eyes, "e"}, {&brows, "b"}});
    CHECK(eyesFirst.browFamily == "b" && !eyesFirst.browFirst && eyesFirst.overlayOrder.empty());
    CHECK((sorted({{&makeup, "m"}, {&brows, "b"}}).browFamily == "b"));
    CHECK((sorted({{&eyes, "e"}}).browFamily.empty() && sorted({}).browFamily.empty()));
    const auto refused = [&](const Worn& worn) {
        try {
            sorted(worn);
            return false;
        } catch (const std::runtime_error&) {
            return true;
        }
    };
    CHECK((refused({{&other, "x"}})));
    CHECK((refused({{nullptr, "x"}})));
}

// A made Sim's name is written in each language its names were drawn in, the line between its
// first name and surname with no comment, as in Brenda Barthelet's file.
void aMadeSimsNameTextHoldsEveryLanguage() {
    std::vector<std::uint8_t> definition(64 + 2 * 0x6C, 0);
    const std::string templateName = "TemplatePerson";
    std::copy(templateName.begin(), templateName.end(), definition.begin());
    definition[64 + 2 * 0x09] = 0x10;
    definition[64 + 2 * 0x29] = 0xD0;
    definition[64 + 2 * 0x29 + 1] = 0x07;
    definition.insert(definition.end(), {14, 0, 0, 0});
    definition.insert(definition.end(), templateName.begin(), templateName.end());
    const std::vector<ts2::sim::TemplateResource> templ{{{ts2::types::kObjectDefinition, 0x7FEDFE16, 0x80, 0}, definition}};
    ts2::sim::NewCharacter brenda;
    brenda.fileName = "N002_User00568";
    brenda.firstName = "Brenda";
    brenda.surname = "Barthelet";
    brenda.languageNames = {{"Brenda", "Barthelet"}, {"Britta", "Scheuer"}};
    const ts2::dbpf::PackageImage made = ts2::sim::newCharacterPackage(templ, brenda, std::vector<std::uint8_t>{1});
    const auto& r = made.resources[1];
    const auto names = ts2::str::readRecord(r.compressed ? ts2::qfs::decompress(r.bytes) : r.bytes);
    CHECK(r.key.type == ts2::types::kCatalogString && names && names->entries.size() == 6);
    CHECK(names->entries[0].language == 1 && names->entries[0].value == "Brenda" && names->entries[0].description == ts2::sim::kNewNameComment);
    CHECK(names->entries[1].value.empty() && names->entries[1].description.empty());
    CHECK(names->entries[3].language == 2 && names->entries[3].value == "Britta" && names->entries[5].value == "Scheuer");
}

// A Sim of a template that keeps its name takes the template's name text in place of the
// template's own, as in the game's Social Worker files: the template's line in each language, its
// US English line where it lacks one, then an empty line and an empty surname.
void aKeptNameTakesTheTemplatesNameText() {
    std::vector<std::uint8_t> definition(64 + 2 * 0x6C, 0);
    definition[64 + 2 * 0x09] = 0x10;
    definition[64 + 2 * 0x29] = 0xD0;
    definition[64 + 2 * 0x29 + 1] = 0x07;
    definition.insert(definition.end(), {0, 0, 0, 0});
    ts2::str::Record own;
    own.entries = {{1, "Social Worker", "us"}, {3, "Travailleur social", "fr"}};
    const std::vector<ts2::sim::TemplateResource> templ{{{ts2::types::kObjectDefinition, 0x7F118C4F, 0x80, 0}, definition},
                                                        {{ts2::types::kCatalogString, 0x7F118C4F, 0x7D0, 0}, ts2::str::writeRecord(own)}};
    CHECK(ts2::sim::templateFirstName(templ) == "Social Worker");
    ts2::sim::NewCharacter worker;
    worker.fileName = "E001_User00078";
    worker.firstName = "Social Worker";
    worker.keepsTemplateNames = true;
    const ts2::dbpf::PackageImage made = ts2::sim::newCharacterPackage(templ, worker, std::vector<std::uint8_t>{1});
    CHECK(made.resources.size() == 3);
    const auto& r = made.resources[1];
    const auto names = ts2::str::readRecord(r.compressed ? ts2::qfs::decompress(r.bytes) : r.bytes);
    CHECK(r.key.type == ts2::types::kCatalogString && r.key.group == 0xFFFFFFFF && names && names->entries.size() == 3 * 44);
    const auto line = [&](std::size_t language, std::size_t n) { return names->entries[3 * (language - 1) + n]; };
    CHECK(line(1, 0).value == "Social Worker" && line(1, 0).description == "us" && line(1, 1).value.empty() && line(1, 1).description.empty());
    CHECK(line(1, 2).value.empty() && line(1, 2).description == ts2::sim::kNewNameComment);
    CHECK(line(2, 0).language == 2 && line(2, 0).value == "Social Worker" && line(3, 0).value == "Travailleur social" && line(3, 0).description == "fr");
    CHECK(line(44, 0).value == "Social Worker" && line(44, 2).description == ts2::sim::kNewNameComment);
}

void aPetsGenesAreWrittenInOrder() {
    namespace s = ts2::sim;
    s::Genome genes;
    for (const std::uint32_t gene : {s::kEyeGene, s::kSecondEyeGene, s::kTailGene, s::kEarGene, s::kCoatShapeGene, s::kCoatShapeAmountGene, s::kCoatFlagsGene,
                                     s::kCoatLayersGene, s::kShapeStepsGene, s::kMeshOverlaysGene, 1024u, 1025u, 2048u, 2049u, 3072u, 3073u, 4096u, 5120u}) {
        genes[gene] = {std::to_string(gene), ""};
    }
    const auto written = s::hoodsave::dnaProperties(genes);
    std::string order;
    for (std::size_t i = 0; written && i < written->size(); i += 2) {
        order += (*written)[i].name + " ";
    }
    CHECK(order == "3 14 7 8 12 13 9 10 1024 2048 3072 1025 2049 3073 11 4096 15 5120 ");
    for (const std::uint32_t gene : {s::kHairGene, s::kSkinAllelesGene, s::kSkinGene}) {
        genes[gene] = {"x", ""};
    }
    CHECK(!s::hoodsave::dnaProperties(genes));
    const auto born = s::hoodsave::dnaProperties(genes, true);
    order.clear();
    for (std::size_t i = 0; born && i < born->size(); i += 2) {
        order += (*born)[i].name + " ";
    }
    CHECK(order == "6 2 1 3 7 8 9 10 12 13 14 15 1024 2048 3072 1025 2049 3073 11 4096 5120 ");
    genes[4] = {"x", ""};
    CHECK(!s::hoodsave::dnaProperties(genes, true));
}

void breedsAreRegistered() {
    namespace pet = ts2::scene::pet;
    using ts2::propset::Property;
    constexpr std::uint32_t kList = 0xAC506764, kAged = 0xAC598EAC;
    const auto number = [](const char* name, std::uint32_t value) { return Property{ts2::propset::kUintType, name, value, {}, {}}; };
    const auto folder = std::filesystem::temp_directory_path() / ("neots2-new-breed-test-" + std::to_string(std::random_device{}()));
    const std::vector<Property> look{number("product", 7), number("age", 8), number("gender", 1), number("species", 8),
                                     {ts2::propset::kStringType, "petbodyoption0", 0, "a tail", {}}, number("skeletonkeyidx", 1),
                                     number("listcntStd", 1), number("ls0", 65537), number("lk0_n", 0)};
    const ts2::scenegraph::Link skeleton{0xE519C933, 0x1C0532FA, 5, 6};
    ts2::dbpf::PackageImage image;
    const auto aged = ts2::propset::writeBinary(look);
    const auto links = ts2::reflist::write(std::vector<ts2::scenegraph::Link>{{}, skeleton});
    for (const auto& [type, body] : {std::pair{kAged, &aged}, std::pair{kList, &links}}) {
        image.dataOrder.push_back(image.resources.size());
        image.resources.push_back(ts2::dbpf::storeResource({type, 0xFFFFFFFF, 1, 0}, *body));
    }
    const auto file = ts2::dbpf::writeImage(image);
    ts2::dbpf::Package character{std::span<const std::uint8_t>(file)};
    const auto breed = ts2::sim::breedOf(character);
    CHECK(breed && breed->skeleton == skeleton);
    if (!breed) {
        return;
    }
    CHECK(pet::nextBreedSortIndex(folder) == 0);
    ts2::sim::registerBreed(folder, *breed, "Alley Cat", {});
    CHECK(pet::nextBreedSortIndex(folder) == 1);
    ts2::sim::registerBreed(folder, *breed, "Barn Cat", "0000aaaa-0000-0000-0000-000000000001");
    CHECK(pet::nextBreedSortIndex(folder) == 2);
    const auto made = pet::readBreeds(folder, pet::Wearer{16, 2, 8});
    CHECK(made.size() == 2 && pet::readBreeds(folder, pet::Wearer{8, 1, 2}).empty());
    std::set<std::string> names;
    for (const auto& e : std::filesystem::directory_iterator(folder)) {
        ts2::dbpf::Package package{e.path()};
        for (const auto& r : package.entries()) {
            if (r.key.type == ts2::types::kStringTable) {
                names.insert(ts2::str::parse(package.read(r)).entries.at(0).value);
            }
        }
    }
    CHECK((names == std::set<std::string>{"Alley Cat", "Barn Cat"}));
    std::filesystem::remove_all(folder);
    if (made.empty()) {
        return;
    }
    CHECK(made.size() == 2 && made[0].name == "Barn Cat" && made[1].name == "Alley Cat" && made[0].custom);
    const auto props = ts2::propset::parse(ts2::propset::writeBinary(made[0].ageData));
    CHECK(made[0].skeleton == skeleton && props.at("petbodyoption0") == "a tail" && ts2::propset::number(props, "product") == 0);
    CHECK(ts2::propset::number(props, "listcntStd") == 0 && !props.contains("ls0"));
}

void petLooksAreSaved() {
    namespace pet = ts2::scene::pet;
    using ts2::propset::Property;
    using ts2::sim::SavedLook;
    const auto number = [](const char* name, std::uint32_t value) { return Property{ts2::propset::kUintType, name, value, {}, {}}; };
    const auto text = [](const char* name, const char* value) { return Property{ts2::propset::kStringType, name, 0, value, {}}; };
    const auto root = std::filesystem::temp_directory_path() / ("neots2-saved-look-test-" + std::to_string(std::random_device{}()));
    const auto breeds = root / "PetBreeds", coats = root / "PetCoats";
    const std::string player = "0000aaaa-0000-4000-8000-000000000001";
    ts2::sim::PetLook look;
    look.skeleton = {0xE519C933, 0x1C0532FA, 5, 6};
    look.ageData = {number("product", 7), number("age", 8), number("gender", 1), number("species", 8), number("allowedparts", 0x12A), text("eyecolor", "blue"),
                    number("skeletonkeyidx", 1), number("validparts", 0xFFFF), number("activecat", 1), number("listcntOverride", 0),
                    text("petbodyoption0", "up"), text("petbodyoption1", "curled"), number("coatlayers", 1), text("coattex0", "red"),
                    text("coatmask0", ""), number("coatmaskamt0", 255), number("numpsd", 1), text("psd0", "long"), number("numpbd", 1),
                    text("pbd0", "beard"), number("coatflags", 4), text("coatshapemod", "poodle"), number("coatshapemodamt", 7),
                    number("numpacc", 1), text("pacc0", "red collar")};
    const auto breedFile = ts2::sim::saveLook(breeds, look, 0x6A, SavedLook::Breed, "Name me", player);
    const auto coatFile = ts2::sim::saveLook(coats, look, 0x6A, SavedLook::Coat, {}, player);
    (void)ts2::sim::saveLook(breeds, look, 0x6A, SavedLook::Breed, "Later", player);
    const pet::Wearer cat{16, 2, 8};
    auto listed = pet::readBreeds(breeds, cat);
    const auto listedCoats = pet::readCoats(coats, cat);
    CHECK(std::filesystem::exists(breeds / "petbreedbin.package") && std::filesystem::exists(coats / "petcoatbin.package"));
    CHECK(listed.size() == 2 && listedCoats.size() == 1);
    if (listed.size() == 2 && listedCoats.size() == 1) {
        CHECK(listed[0].name == "Later" && listed[1].name == "Name me" && listed[1].custom && listed[1].creator == player);
        const auto breed = ts2::propset::parse(ts2::propset::writeBinary(listed[1].ageData));
        CHECK(breed.at("validparts") == "14336" && breed.at("allowedparts") == "106" && breed.at("numpacc") == "0" && !breed.contains("pacc0") && breed.at("psd0") == "long" &&
              breed.at("pbd0") == "beard" && breed.at("petbodyoption1") == "curled" && breed.at("coatflags") == "4" &&
              breed.at("age") == "24" && breed.at("gender") == "3" && breed.at("product") == "0" && breed.at("coatshapemod") == "poodle");
        CHECK(listed[1].skeleton == look.skeleton);
        const auto coat = ts2::propset::parse(ts2::propset::writeBinary(listedCoats[0].ageData));
        CHECK(coat.at("validparts") == "4096" && coat.at("numpsd") == "0" && coat.at("numpbd") == "0" && !coat.contains("psd0") &&
              !coat.contains("pbd0") && !coat.contains("petbodyoption0") && coat.at("coatflags") == "1" && coat.at("coatshapemod").empty() &&
              coat.at("coattex0") == "red" && coat.at("eyecolor") == "blue");
        CHECK(listedCoats[0].name.empty());
    }
    ts2::sim::nameBreed(breedFile, ts2::content::packageNameGroup(breedFile), "Moggy");
    ts2::sim::nameBreed(coatFile, ts2::content::packageNameGroup(coatFile), "Tabby");
    listed = pet::readBreeds(breeds, cat);
    CHECK(listed.size() == 2 && listed.back().name == "Moggy" && listed.back().creator == player);
    CHECK(pet::readCoats(coats, cat).at(0).name == "Tabby");

    CHECK(!ts2::sim::deleteOwnBreed(coats, breedFile) && !ts2::sim::deleteOwnBreed(root, breedFile));
    CHECK(!ts2::sim::deleteOwnBreed(breeds, breeds / "petbreedbin.package"));
    pet::Breed shipped{look.ageData, look.skeleton};
    auto bytes = ts2::sim::breedPackage(shipped, {.id = 9});
    auto image = ts2::dbpf::readImage(bytes);
    for (auto& r : image.resources) {
        if (r.key.type == 0xAC598EAC) {
            r = ts2::dbpf::storeResource(r.key, ts2::propset::writeBinary(look.ageData));
        }
    }
    bytes = ts2::dbpf::writeImage(image);
    std::ofstream(breeds / "shipped.package", std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    CHECK(!ts2::sim::deleteOwnBreed(breeds, breeds / "shipped.package") && std::filesystem::exists(breeds / "shipped.package"));

    const auto packFolder = root / "PackagedSims", downloads = root / "Downloads" / "Pets";
    const auto pack = ts2::sim::packBreed(breedFile, packFolder, "My cat", "Soft");
    CHECK(pack == packFolder / "My cat.Sims2Pack" && ts2::sim::packBreed(breedFile, packFolder, "My cat", "").filename() == "My cat_1.Sims2Pack");
    const auto wholeFile = [](const std::filesystem::path& file) {
        std::ifstream in(file, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    const std::string packed = wholeFile(pack), breedBytes = wholeFile(breedFile);
    CHECK(packed.ends_with(breedBytes) && packed.find("<Type>sim</Type>") != std::string::npos && packed.find("<![CDATA[Soft]]>") != std::string::npos);
    CHECK(packed.find("<Name>" + breedFile.filename().string() + "</Name>") != std::string::npos);

    std::filesystem::create_directories(downloads);
    std::filesystem::copy_file(breedFile, downloads / "installed.package");
    std::filesystem::copy_file(breedFile, root / "elsewhere.package");
    std::filesystem::copy_file(breeds / "shipped.package", downloads / "shipped.package");
    ts2::content::useDownloads({downloads / "installed.package", downloads / "shipped.package", root / "elsewhere.package"});
    const auto isInstalled = [&](const pet::Breed& breed) { return breed.file == downloads / "installed.package" && breed.custom && breed.name == "Moggy"; };
    CHECK(std::ranges::count_if(pet::keptBreeds(breeds, cat), isInstalled) == 1);
    CHECK(std::ranges::none_of(pet::keptBreeds(breeds, cat), [&](const auto& breed) { return breed.file == root / "elsewhere.package"; }));
    CHECK(std::ranges::none_of(pet::keptCoats(coats, cat), isInstalled));
    CHECK(ts2::sim::isOwnBreed(downloads / "installed.package") && ts2::content::deleteDownload(downloads / "installed.package"));
    CHECK(std::ranges::none_of(pet::keptBreeds(breeds, cat), isInstalled));

    const auto writeBytes = [](const std::filesystem::path& file, const std::vector<std::uint8_t>& data) {
        std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    };
    auto own = shipped;
    std::ranges::find(own.ageData, "product", &Property::name)->word = 0;
    const auto mergedWith = [&](const char* secondName, const ts2::scenegraph::Link& secondCollection) {
        ts2::dbpf::PackageImage merged;
        for (const std::uint32_t group : {0x11u, 0x22u}) {
            const bool first = group == 0x11;
            auto one = ts2::dbpf::readImage(ts2::sim::breedPackage(own, {.id = 9,
                                                                        .sortIndex = 40 + static_cast<std::int32_t>(group),
                                                                        .collection = first ? pet::kBreedCollection : secondCollection,
                                                                        .name = first ? "One" : secondName}));
            for (auto& r : one.resources) {
                r.key.group = group;
                if (r.key.type == 0xAC506764) {
                    auto links = ts2::reflist::parse(r.compressed ? ts2::qfs::decompress(r.bytes) : r.bytes);
                    for (auto& link : links) {
                        link.group = link.type == 0xAC598EAC ? group : link.group;
                    }
                    r = ts2::dbpf::storeResource(r.key, ts2::reflist::write(links));
                }
                merged.dataOrder.push_back(merged.resources.size());
                merged.resources.push_back(std::move(r));
            }
        }
        return ts2::dbpf::writeImage(merged);
    };
    const auto mergedFile = downloads / "merged.package";
    writeBytes(mergedFile, mergedWith("Two", pet::kBreedCollection));
    ts2::content::useDownloads({mergedFile});
    const auto named = [&](const char* name) {
        return std::ranges::count_if(pet::keptBreeds(breeds, cat), [&](const auto& b) { return b.file == mergedFile && b.name == name; });
    };
    CHECK(named("One") == 1 && named("Two") == 1);
    CHECK(pet::nextBreedSortIndex(breeds) == 40 + 0x22 + 1);
    const auto before = std::make_unique<ts2::content::ResourceIndex>();
    ts2::content::addDownloads(*before);
    const auto* last = before->find({0xAC598EAC, 0x22, 9, 0});
    CHECK(last != nullptr);
    if (last != nullptr) {
        const auto was = before->read(*last);
        ts2::dbpf::Package::keepBytes(mergedFile);
        ts2::sim::nameBreed(mergedFile, 0x11, "A far longer name than it had");
        std::filesystem::last_write_time(mergedFile, std::filesystem::last_write_time(mergedFile) + std::chrono::seconds(2));
        CHECK(named("A far longer name than it had") == 1 && named("Two") == 1 && before->read(*last) == was);
        CHECK(!std::filesystem::exists(mergedFile.string() + ".old"));
    }
    const auto bothKinds = downloads / "breed and coat.package";
    writeBytes(bothKinds, mergedWith("", pet::kCoatCollection));
    using ts2::scenegraph::Link;
    const auto bothKeys = ts2::sim::ageDataKeys(bothKinds);
    const auto has = [&](const Link& key) { return std::ranges::any_of(bothKeys, [&](const Link& k) { return k == key; }); };
    CHECK(bothKeys.size() == 2 && has({0xAC598EAC, 0x11, 9, 0}) && has({0xAC598EAC, 0x22, 9, 0}));
    CHECK(ts2::sim::ageDataKeys(breedFile) == std::vector<Link>{pet::breedKey(listed.back())});
    CHECK(ts2::sim::ageDataKeys(root / "missing.package").empty());
    ts2::content::useDownloads({bothKinds});
    const auto from = [&](const std::vector<pet::Breed>& list, std::uint32_t group) {
        return std::ranges::count_if(list, [&](const auto& b) { return b.file == bothKinds && b.group == group; });
    };
    CHECK(from(pet::keptBreeds(breeds, cat), 0x11) == 1 && from(pet::keptBreeds(breeds, cat), 0x22) == 0);
    CHECK(from(pet::keptCoats(coats, cat), 0x22) == 1 && from(pet::keptCoats(coats, cat), 0x11) == 0);
    ts2::content::useDownloads({});

    const auto unnamed = root / "Unnamed";
    std::filesystem::create_directories(unnamed);
    writeBytes(unnamed / "merged.package", mergedWith("", pet::kBreedCollection));
    const auto nameOf = [&](std::uint32_t group) {
        const auto read = pet::readBreeds(unnamed, cat);
        const auto found = std::ranges::find(read, group, &pet::Breed::group);
        return found != read.end() ? found->name : std::string("missing");
    };
    CHECK(nameOf(0x11) == "One" && nameOf(0x22).empty());
    ts2::sim::nameBreed(unnamed / "merged.package", 0x22, "Two");
    CHECK(nameOf(0x11) == "One" && nameOf(0x22) == "Two");

    const auto creators = root / "Creators";
    std::filesystem::create_directories(creators);
    auto marked = ts2::dbpf::readImage(ts2::sim::breedPackage(shipped, {.id = 9, .sortIndex = 3}));
    for (auto& r : marked.resources) {
        if (r.key.type == 0xAC598EAC) {
            auto aged = look.ageData;
            aged.push_back(text("creatorid", player.c_str()));
            r = ts2::dbpf::storeResource(r.key, ts2::propset::writeBinary(aged));
        }
    }
    writeBytes(creators / "marked.package", ts2::dbpf::writeImage(marked));
    const auto byCreator = pet::readBreeds(creators, {8, 1, 8});
    CHECK(byCreator.size() == 1 && byCreator[0].custom && byCreator[0].product == 0);
    CHECK(ts2::sim::isOwnBreed(creators / "marked.package") && pet::nextBreedSortIndex(creators) == 4);

    CHECK(ts2::sim::deleteOwnBreed(breeds, breedFile) && !std::filesystem::exists(breedFile) && !ts2::sim::deleteOwnBreed(breeds, breedFile));
    std::filesystem::remove_all(root);
}

void strayPetsTakeABreedsLook() {
    namespace pet = ts2::scene::pet;
    using ts2::propset::Property;
    constexpr std::uint32_t kList = 0xAC506764, kAged = 0xAC598EAC, kEntry = 0x0C560F39, kCollection = 0x6C4F359D;
    const auto number = [](const char* name, std::uint32_t value) { return Property{ts2::propset::kUintType, name, value, {}, {}}; };
    const auto folder = std::filesystem::temp_directory_path() / ("neots2-breeds-test-" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(folder);
    const auto writeBreed = [&](const char* name, std::uint32_t species, std::uint32_t collectionGroup, std::uint32_t collection) {
        const auto aged = ts2::propset::writeBinary({number("product", 7), number("age", 24), number("gender", 3), number("species", species),
                                                     {ts2::propset::kStringType, "skincolor", 0, "none", {}}, number("skeletonkeyidx", 0),
                                                     number("validparts", 0x3800)});
        const auto entry = ts2::propset::writeBinary({number("binidx", 1), number("objectidx", 2)});
        const auto links = ts2::reflist::write(std::vector<ts2::scenegraph::Link>{
            {0xE519C933, 0x1C0532FA, 5, 6}, {kCollection, collectionGroup, collection, 0}, {kAged, 0xFFFFFFFF, 9, 0}});
        ts2::dbpf::PackageImage image;
        for (const auto& [type, body] : {std::pair{kAged, &aged}, std::pair{kEntry, &entry}, std::pair{kList, &links}}) {
            image.dataOrder.push_back(image.resources.size());
            image.resources.push_back(ts2::dbpf::storeResource({type, 0xFFFFFFFF, 9, 0}, *body));
        }
        const auto bytes = ts2::dbpf::writeImage(image);
        std::ofstream(folder / name, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    };
    writeBreed("cat.package", 8, 0xFF89B128, 0x2000);
    writeBreed("dog.package", 2, 0xFF89B128, 0x2000);
    writeBreed("locked_cat.package", 8, 0x4F184AA9, 0x51EA1269);
    std::ofstream(folder / "broken.package") << "DBPF";
    const pet::Wearer cat{8, 1, 8};
    const auto breeds = pet::readBreeds(folder, cat);
    CHECK(breeds.size() == 1 && breeds[0].skeleton.instance == 5);
    CHECK(pet::readBreeds(folder / "missing", cat).empty());
    std::filesystem::remove_all(folder);
    if (breeds.empty()) {
        return;
    }
    const auto look = ts2::sim::breedPetLook(breeds[0], cat, 2);
    const auto props = ts2::propset::parse(ts2::propset::writeBinary(look.ageData));
    CHECK(props.at("age") == "8" && props.at("gender") == "1" && props.at("product") == "0" && props.at("validparts") == "4294967295");
    CHECK(props.at("skincolor") == "00000002-0000-0000-0000-000000000000");
    CHECK(look.stages == std::set<std::uint32_t>({8, 16}));
    CHECK(ts2::sim::breedPetLook(breeds[0], {16, 1, 8}, 0).stages == std::set<std::uint32_t>({16}));
    bool refused = false;
    try {
        ts2::sim::breedPetLook(breeds[0], {1, 1, 8}, 0);
    } catch (const std::runtime_error&) {
        refused = true;
    }
    CHECK(refused);
}

void petLooksAreEdited() {
    using ts2::propset::Property;
    using ts2::sim::CoatMark;
    const auto number = [](const char* name, std::uint32_t value) { return Property{ts2::propset::kUintType, name, value, {}, {}}; };
    const auto text = [](const char* name, const char* value) { return Property{ts2::propset::kStringType, name, 0, value, {}}; };
    const std::vector<Property> aged{number("age", 8), text("eyecolor", "brown"), text("alteyecolor", "brown"), number("coatlayers", 2),
                                     text("coattex0", "red"), text("coatmask0", ""), number("coatmaskamt0", 255), text("coattex1", "white"),
                                     text("coatmask1", "belly"), number("coatmaskamt1", 90), number("numpsd", 0), number("numpbd", 1),
                                     text("pbd0", "cards"), number("coatflags", 1), text("coatshapemod", "short")};
    ts2::sim::PetLook look{aged, {}, {8}};
    const auto names = [&] {
        std::vector<std::string> out;
        for (const auto& p : look.ageData) {
            out.push_back(p.name);
        }
        return out;
    };
    const auto before = names();
    auto marks = ts2::sim::coatMarks(look);
    CHECK((marks == std::vector<CoatMark>{{"red", "", 255}, {"white", "belly", 90}}));
    ts2::sim::setCoatMarks(look, marks);
    CHECK(names() == before);
    marks.push_back({"black", "tail", 300});
    ts2::sim::setCoatMarks(look, marks);
    CHECK(names().size() == before.size() + 3 && names()[3] == "coatlayers" && names()[12] == "coatmaskamt2" && names()[13] == "numpsd");
    CHECK((ts2::sim::coatMarks(look)[2] == CoatMark{"black", "tail", 255}));
    ts2::sim::setCoatMarks(look, {});
    CHECK(ts2::sim::coatMarks(look).size() == 3);
    ts2::sim::setFurKind(look, 8);
    CHECK(ts2::sim::furKind(look) == 8 && ts2::sim::collars(look).empty());
    ts2::sim::setCollars(look, {"studs"});
    CHECK((ts2::sim::collars(look) == std::vector<std::string>{"studs"}));
    const auto withCollar = names();
    const auto at = std::ranges::find(withCollar, "pbd0") - withCollar.begin();
    CHECK(withCollar[at + 1] == "numpacc" && withCollar[at + 2] == "pacc0" && withCollar[at + 3] == "coatflags");
    ts2::sim::setCollars(look, {});
    CHECK(ts2::sim::collars(look).empty() && names().size() == withCollar.size() - 1);
    ts2::sim::takeCoat(look, {text("eyecolor", "blue"), text("alteyecolor", "green"), number("coatlayers", 1), text("coattex0", "grey"),
                              text("coatmask0", ""), number("coatmaskamt0", 255), number("coatflags", 2)});
    const auto props = ts2::propset::parse(ts2::propset::writeBinary(look.ageData));
    CHECK((ts2::sim::coatMarks(look) == std::vector<CoatMark>{{"grey", "", 255}}));
    CHECK(props.at("eyecolor") == "blue" && props.at("alteyecolor") == "green" && ts2::sim::furKind(look) == 8 && props.at("pbd0") == "cards");
}

void aChangedPetsDnaIsSaved() {
    namespace s = ts2::sim;
    s::World world;
    auto hood = std::make_shared<s::SavedNeighborhood>();
    hood->neighborIds = {7, 8};
    hood->neighbors[7].genes = {{s::kSkinGene, {"skin", "skin"}},     {s::kEyeGene, {"brown", "brown"}}, {s::kCoatLayersGene, {"2", "2"}},
                                {s::kCoatColourGenes, {"red", "red"}}, {s::kCoatColourGenes + 1, {"white", "white"}},
                                {s::kMeshOverlaysGene, {"0", "0"}}};
    hood->neighbors[8].genes = hood->neighbors[7].genes;
    world.setNeighborhood(hood);
    const s::Genome changed{{s::kEyeGene, {"blue", "blue"}}, {s::kCoatLayersGene, {"1", "1"}}, {s::kCoatColourGenes, {"grey", "grey"}}};
    world.changePetGenes(7, changed);
    world.changePetGenes(9, changed);
    ts2::dbpf::PackageImage package;
    for (const std::uint32_t id : {7u, 8u}) {
        package.dataOrder.push_back(package.resources.size());
        package.resources.push_back(ts2::dbpf::storeResource({ts2::types::kSimDna, 0xFFFFFFFF, id, 0}, std::vector<std::uint8_t>{1, 2}));
    }
    CHECK(s::hoodsave::saveChangedDna(package, world, {7}) == 0 && package.resources[0].bytes.size() == 2);
    CHECK(s::hoodsave::saveChangedDna(package, world, {}) == 1 && package.resources[1].bytes.size() == 2);
    const auto genes = s::genomeFromProperties(ts2::propset::parse(s::hoodsave::bodyOf(package.resources[0])));
    CHECK(genes == world.neighbor(7)->genes);
    CHECK(genes.at(s::kEyeGene).dominant == "blue" && genes.at(s::kSkinGene).dominant == "skin" && !genes.contains(s::kCoatColourGenes + 1) &&
          !genes.contains(s::kMeshOverlaysGene));

    s::SimRandom random(3);
    hood->neighborIds.insert(10);
    hood->neighbors[10].guid = 10;
    world.setNeighborhood(hood);
    world.keepMadeGenes(10, s::genomeFromColours({}, {}, {}, true, random));
    world.changePetGenes(10, changed);
    CHECK(s::hoodsave::addNewDna(package, world, {10}) == 0);
    CHECK(s::hoodsave::addNewDna(package, world, {}) == 1);
    const auto kept = s::genomeFromProperties(ts2::propset::parse(s::hoodsave::bodyOf(package.resources.back())));
    CHECK(kept == world.neighbor(10)->genes && kept.contains(s::kSkinGene) && kept.contains(s::kCoatLayersGene));
}

void coatsAreReadInBinOrder() {
    namespace pet = ts2::scene::pet;
    using ts2::propset::Property;
    constexpr std::uint32_t kList = 0xAC506764, kAged = 0xAC598EAC, kEntry = 0x0C560F39, kCollection = 0x6C4F359D;
    const auto number = [](const char* name, std::uint32_t value) { return Property{ts2::propset::kUintType, name, value, {}, {}}; };
    const auto folder = std::filesystem::temp_directory_path() / ("neots2-coats-test-" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(folder);
    const auto writeCoat = [&](const char* name, std::uint32_t product, std::uint32_t place, std::uint32_t collection) {
        const auto aged = ts2::propset::writeBinary({number("product", product), number("age", 24), number("gender", 3), number("species", 8),
                                                     number("skeletonkeyidx", 0), number("coatflags", place)});
        const auto entry = ts2::propset::writeBinary({number("binidx", 1), number("objectidx", 2), number("sortindex", place)});
        const auto links = ts2::reflist::write(std::vector<ts2::scenegraph::Link>{
            {0xE519C933, 0x1C0532FA, 5, 6}, {kCollection, collection, collection == 0xFF89B156 ? 0x0FFE4000u : 0x2000u, 0}, {kAged, 0xFFFFFFFF, 9, 0}});
        ts2::dbpf::PackageImage image;
        for (const auto& [type, body] : {std::pair{kAged, &aged}, std::pair{kEntry, &entry}, std::pair{kList, &links}}) {
            image.dataOrder.push_back(image.resources.size());
            image.resources.push_back(ts2::dbpf::storeResource({type, 0xFFFFFFFF, 9, 0}, *body));
        }
        const auto bytes = ts2::dbpf::writeImage(image);
        std::ofstream(folder / name, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    };
    writeCoat("a.package", 7, 36, 0xFF89B156);
    writeCoat("b.package", 7, 4, 0xFF89B156);
    writeCoat("c.package", 0, 1, 0xFF89B156);
    writeCoat("d.package", 0, 2, 0xFF89B156);
    writeCoat("breed.package", 7, 1, 0xFF89B128);
    std::vector<std::uint32_t> order;
    for (const auto& coat : pet::readCoats(folder, {8, 1, 8})) {
        order.push_back(ts2::sim::furKind({coat.ageData, coat.skeleton, {}}));
    }
    CHECK((order == std::vector<std::uint32_t>{2, 1, 4, 36}));
    CHECK(pet::readCoats(folder, {8, 1, 2}).empty());
    writeCoat("own_breed.package", 0, 1, 0xFF89B128);
    writeCoat("a_breed.package", 7, 9, 0xFF89B128);
    writeCoat("last_breed.package", 0xFFFF, 0, 0xFF89B128);
    std::vector<std::string> files;
    const auto breeds = pet::readBreeds(folder, {8, 1, 8});
    for (const auto& breed : breeds) {
        files.push_back(breed.file.filename().string());
    }
    CHECK((files == std::vector<std::string>{"own_breed.package", "breed.package", "a_breed.package", "last_breed.package"}));
    CHECK(breeds.size() == 4 && breeds[0].custom && !breeds[1].custom && breeds[1].product == 7 && breeds[2].sortIndex == 9 && breeds[2].id == 9);
    CHECK(!breeds.empty() && breeds[0].collection == pet::kBreedCollection && breeds[0].name.empty());
    CHECK(pet::keptBreeds(folder, {8, 1, 8}).size() == 4 && pet::keptBreeds(folder, {8, 1, 2}).empty());
    std::filesystem::remove_all(folder);
}

void aRandomBreedFitsThePet() {
    namespace pet = ts2::scene::pet;
    using ts2::propset::Property;
    const auto number = [](const char* name, std::uint32_t value) { return Property{ts2::propset::kUintType, name, value, {}, {}}; };
    const auto breedFor = [&](std::uint32_t age, std::uint32_t gender, std::uint32_t species) {
        pet::Breed breed;
        breed.ageData = {number("age", age), number("gender", gender), number("species", species)};
        return breed;
    };
    const std::vector<pet::Breed> breeds{breedFor(24, 3, 2), breedFor(16, 3, 8), breedFor(24, 1, 8), breedFor(8, 3, 8)};
    ts2::scene::OutfitRandom random(1);
    std::set<std::ptrdiff_t> drawn;
    for (int i = 0; i < 200; ++i) {
        const auto* breed = pet::randomBreed(breeds, {8, 1, 8}, random);
        CHECK(breed != nullptr);
        drawn.insert(breed != nullptr ? breed - breeds.data() : -1);
    }
    CHECK((drawn == std::set<std::ptrdiff_t>{2, 3}));
    CHECK(pet::randomBreed(breeds, {8, 2, 8}, random) == &breeds[3]);
    CHECK(pet::randomBreed(breeds, {8, 1, 4}, random) == nullptr);
    CHECK(pet::randomBreed({}, {8, 1, 8}, random) == nullptr);
}

void aPetsShapeStepsMergeAndAreCleanedWhenSaved() {
    using Kind = ts2::sim::PetStep::Kind;
    const auto lines = [](const std::vector<ts2::sim::PetStep>& steps) {
        std::string out;
        for (const auto& s : steps) {
            out += std::format("{}:{}:{:.2f} ", s.target, static_cast<int>(s.kind), s.amount);
        }
        return out;
    };
    std::vector<ts2::sim::PetStep> steps{{Kind::Modifier, "legs", 0.5}};
    CHECK(ts2::sim::petSliderValue(steps, "LEGS") == 0.5f);
    ts2::sim::addPetSlider(steps, "legs", 0.25f);
    ts2::sim::addPetSlider(steps, "neck", 0.5f);
    ts2::sim::addPetSlider(steps, "legs", -0.75f);
    CHECK(lines(steps) == "legs:4:0.75 neck:4:0.50 legs:4:-0.75 ");
    CHECK(ts2::sim::petSliderValue(steps, "legs") == 0.0f && ts2::sim::petSliderValue(steps, "neck") == 0.5f);

    CHECK(ts2::sim::addBaseShape(steps, "wolf", "snout", 0.25f) && ts2::sim::addBaseShape(steps, "wolf", "snout"));
    CHECK(!ts2::sim::addBaseShape(steps, "wolf", "snout") && ts2::sim::baseShapeWeight(steps, "wolf", "snout") == 1.0f);
    CHECK(ts2::sim::baseShapeWeight(steps, "wolf", "") == 0.0f && ts2::sim::petSliderValue(steps, "neck") == 0.0f);
    CHECK(lines(steps) == "legs:4:0.75 neck:4:0.50 legs:4:-0.75 snout;:3:1.00 wolf:1:1.00 ");
    CHECK(ts2::sim::addBaseShape(steps, "hound", "snout"));
    CHECK(lines(ts2::sim::savedPetSteps(steps)) == lines(steps));

    ts2::sim::endRegions(steps);
    ts2::sim::endRegions(steps);
    CHECK(ts2::sim::addBaseShape(steps, "hound", ""));
    ts2::sim::addPetSlider(steps, "legs", 0.5f);
    ts2::sim::addPetSlider(steps, "legs", -0.5f);
    CHECK(lines(steps) == "legs:4:0.75 neck:4:0.50 legs:4:-0.75 snout;:3:1.00 wolf:1:1.00 hound:1:1.00 :3:1.00 hound:1:1.00 legs:4:0.00 ");
    CHECK(lines(ts2::sim::savedPetSteps(steps)) == "hound:1:1.00 ");

    using ts2::propset::Property;
    ts2::sim::PetLook look{{{ts2::propset::kUintType, "age", 8, {}, {}}, {ts2::propset::kUintType, "numpsd", 1, {}, {}},
                            {ts2::propset::kStringType, "psd0", 0, "old:4:1", {}}, {ts2::propset::kUintType, "numpbd", 0, {}, {}}}, {}, {}};
    ts2::sim::setPetSteps(look, steps);
    CHECK(look.ageData.size() == 3 + steps.size() && look.ageData[1].word == steps.size() && look.ageData.back().name == "numpbd");
    CHECK(look.ageData[2].text == "legs:4:0.750000" && lines(ts2::sim::petSteps(look)) == lines(steps));

    auto kept = look;
    CHECK(ts2::sim::samePetSteps(kept, look));
    ts2::sim::cleanPetSteps(kept);
    CHECK(lines(ts2::sim::petSteps(kept)) == "hound:1:1.00 " && !ts2::sim::samePetSteps(kept, look));
    kept.ageData[2].text = "hound;1;1";
    const auto cleaned = kept;
    ts2::sim::cleanPetSteps(kept);
    CHECK(kept.ageData[2].text == "hound;1;1" && ts2::sim::samePetSteps(kept, cleaned));

    ts2::sim::setCoatShape(look, {"chow", 0.5f});
    ts2::sim::setCoatShape(look, {"collie", 0.25f});
    CHECK(ts2::sim::coatShape(look).family == "collie" && ts2::sim::coatShape(look).amount == 0.25f && look.ageData.size() == 5 + steps.size());
}

void aPetsStylesAreChanged() {
    ts2::sim::PetLook look;
    look.ageData = {{ts2::propset::kStringType, "eyecolor", 0, "11111111-0000-0000-0000-000000000000", {}},
                    {ts2::propset::kStringType, "alteyecolor", 0, "00000000-0000-0000-0000-000000000000", {}},
                    {ts2::propset::kUintType, "numpsd", 0, {}, {}},
                    {ts2::propset::kUintType, "numpacc", 0, {}, {}}};
    const std::string blue = "22222222-0000-0000-0000-000000000000";
    CHECK(ts2::sim::petEyes(look).left.empty());
    ts2::sim::setPetEyes(look, {ts2::sim::petEyes(look).right, blue});
    CHECK((ts2::sim::petEyes(look) == ts2::sim::PetEyes{"11111111-0000-0000-0000-000000000000", blue}));
    ts2::sim::setPetEyes(look, {blue, {}});
    CHECK(look.ageData[1].text == "00000000-0000-0000-0000-000000000000");
    ts2::sim::setPetEyes(look, {blue, blue});
    ts2::sim::takeCoat(look, {{ts2::propset::kStringType, "eyecolor", 0, "brown", {}}});
    CHECK((ts2::sim::petEyes(look) == ts2::sim::PetEyes{"brown", {}}));
    ts2::sim::PetLook plain;
    plain.ageData = {{ts2::propset::kStringType, "eyecolor", 0, "brown", {}}};
    ts2::sim::setPetEyes(plain, {blue, {}});
    CHECK(plain.ageData.size() == 1);
    ts2::sim::takeCoat(plain, {{ts2::propset::kStringType, "eyecolor", 0, "green", {}}, {ts2::propset::kStringType, "alteyecolor", 0, blue, {}}});
    CHECK((ts2::sim::petEyes(plain) == ts2::sim::PetEyes{"green", blue}));
    CHECK(ts2::sim::bodyOption(look, 1).empty());
    ts2::sim::setBodyOption(look, 1, blue);
    CHECK(ts2::sim::bodyOption(look, 1) == blue && ts2::sim::bodyOption(look, 0).empty());
    CHECK(look.ageData[2].name == "petbodyoption1");
    ts2::sim::setFurPieces(look, {blue, "a"});
    CHECK((ts2::sim::furPieces(look) == std::vector<std::string>{blue, "a"}));
    ts2::sim::setFurPieces(look, {});
    CHECK(ts2::sim::furPieces(look).empty() && look.ageData.back().name == "numpacc");
    ts2::sim::setCoatShape(look, {blue, 0.5f});
    CHECK(ts2::sim::coatShape(look).amount == 0.5f);
    ts2::sim::setCoatShape(look, {});
    CHECK(ts2::sim::coatShape(look).family.empty());
}

void aPetsPageListsTheSlidersThatFit() {
    namespace pet = ts2::scene::pet;
    const auto undashed = [](std::string family) {
        std::erase(family, '-');
        return family;
    };
    const std::string high = "aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa", flop = "bbbbbbbb-bbbb-bbbb-bbbb-bbbbbbbbbbbb", wolf = "cccccccc-cccc-cccc-cccc-cccccccccccc",
                      hound = "dddddddd-dddd-dddd-dddd-dddddddddddd";
    ts2::scene::CatalogBins bins;
    ts2::scene::OutfitCatalog catalog;
    const ts2::scenegraph::Link sliders{1, 2, 3, 0}, shapes{1, 2, 4, 0};
    bins.collections = {{sliders, 0, 0, 0, "PetModifiers"}, {shapes, 0, 0, 0, "PetFaceArchetypes"}};
    bins.packages.emplace_back();
    const auto addSlider = [&](std::uint32_t id, const std::string& family, std::uint32_t species, std::uint32_t page, int range, std::uint32_t parts, int sortIndex) {
        ts2::scene::FaceSlider s;
        s.key = {5, 6, id, 0};
        s.family = undashed(family);
        s.age = 24;
        s.gender = 3;
        s.species = species;
        s.part = page;
        s.validRange = range;
        s.parts = parts;
        s.images = {id, id + 100};
        catalog.faceSliders.push_back(s);
        bins.packages[0].push_back({s.key, sliders, sortIndex, std::nullopt, {0, 8, 9, 0}, id});
    };
    bins.texts[{8, 9}] = {"Small", "Large", "Flop"};
    addSlider(1, high, 2, 5, 2, 0x80, 9);
    addSlider(2, high, 2, 5, 1, 0x80, 10);
    addSlider(3, flop, 2, 5, 3, 0x200, 1);
    addSlider(4, "e", 8, 5, 3, 0, 0);
    addSlider(5, "f", 2, 0, 3, 0, 0);
    bins.packages[0].push_back({{5, 6, 99, 0}, sliders, 0, std::nullopt});
    const auto shown = pet::sliderChoices(bins, catalog, 5, {8, 1, 2}, pet::kUpEars);
    CHECK(shown.size() == 2 && shown[0].family == flop && !shown[0].enabled && shown[1].family == high && shown[1].enabled);
    CHECK(shown.size() == 2 && shown[1].images[0] == 2);
    CHECK((shown.size() == 2 && shown[0].tips == std::array<std::string, 2>{"Flop", "Flop"}));
    CHECK((shown.size() == 2 && shown[1].tips == std::array<std::string, 2>{"Small", "Large"}));
    CHECK(pet::sliderChoices(bins, catalog, 5, {8, 1, 4}, pet::kUpEars).empty());
    for (const auto& [id, family, part] : {std::tuple{7u, wolf, 2u}, {8u, wolf, 8u}, {9u, hound, 2u}}) {
        ts2::scene::CatalogPart p;
        p.key = {7, 6, id, 0};
        p.family = undashed(family);
        p.parts = part;
        p.age = 24;
        p.gender = 3;
        p.species = 2;
        catalog.faceTemplates.push_back(p);
        bins.packages[0].push_back({p.key, shapes, static_cast<std::int32_t>(id), std::nullopt});
    }
    CHECK((pet::baseShapeChoices(bins, catalog, {16, 2, 2}) == std::vector<std::string>{wolf, hound}));
    CHECK(pet::baseShapeChoices(bins, catalog, {16, 2, 8}).empty() && pet::baseShapeChoices({}, catalog, {16, 2, 2}).empty());
}

void bodyOptionsComeFromTheirCollections() {
    namespace pet = ts2::scene::pet;
    const ts2::scenegraph::Link options{1, 2, 3, 0}, others{1, 2, 4, 0};
    ts2::scene::CatalogBins bins;
    bins.collections = {{options, 0x8000, 0, 0}, {others, 0x80, 0, 0}, {others, 0x8000, 0, 0}};
    std::vector<pet::PetRecord> records;
    for (const char* family : {"1", "2", "3"}) {
        const auto id = static_cast<std::uint32_t>(records.size());
        records.push_back({{5, 6, id, 0}, {{"family", family}, {"subtype", "4"}, {"age", "24"}, {"gender", "3"}, {"species", "2"}}});
    }
    bins.packages = {{{records[1].key, options, 0, std::nullopt}, {records[2].key, others, 0, std::nullopt}, {records[0].key, options, 0, std::nullopt}}};
    CHECK((pet::bodyOptionChoices(bins, records, 4, {8, 1, 2}) == std::vector<const pet::PetRecord*>{&records[0], &records[1]}));
    CHECK(pet::bodyOptionChoices(bins, records, 5, {8, 1, 2}).empty());
}

void aPetTakesABreed() {
    using ts2::propset::Property;
    const auto number = [](const char* name, std::uint32_t value) { return Property{ts2::propset::kUintType, name, value, {}, {}}; };
    const auto text = [](const char* name, const char* value) { return Property{ts2::propset::kStringType, name, 0, value, {}}; };
    ts2::sim::PetLook look{{number("age", 8), number("gender", 2), text("eyecolor", "brown"), number("listcntOverride", 0),
                            text("petbodyoption0", "floppy"), text("alteyecolor", "brown"), number("coatlayers", 1), text("coattex0", "red"),
                            text("coatmask0", ""), number("coatmaskamt0", 255), number("numpsd", 2), text("psd0", "old:4:1"), text("psd1", "old:4:1"),
                            number("numpbd", 0), number("numpacc", 1), text("pacc0", "studs"), number("coatflags", 1), text("coatshapemod", ""),
                            {ts2::propset::kFloatType, "coatshapemodamt", 0, {}, {}}},
                           {},
                           {8, 16}};
    ts2::scene::pet::Breed breed;
    breed.ageData = {number("age", 24), number("gender", 3), text("eyecolor", "blue"), text("petbodyoption1", "curled"), text("alteyecolor", "green"),
                     number("coatlayers", 1), text("coattex0", "grey"), text("coatmask0", ""), number("coatmaskamt0", 255), number("numpsd", 1),
                     text("psd0", "new:1:1"), number("numpbd", 1), text("pbd0", "cards"), number("numpacc", 1), text("pacc0", "bow"),
                     number("coatflags", 4), text("coatshapemod", "chow"), {ts2::propset::kFloatType, "coatshapemodamt", 0x3F800000, {}, {}}};
    ts2::sim::takeBreed(look, breed);
    std::string order;
    for (const auto& p : look.ageData) {
        order += p.name + " ";
    }
    CHECK(order == "age gender eyecolor listcntOverride petbodyoption1 alteyecolor coatlayers coattex0 coatmask0 coatmaskamt0 numpsd psd0 "
                   "numpbd pbd0 numpacc pacc0 coatflags coatshapemod coatshapemodamt ");
    const auto props = ts2::propset::parse(ts2::propset::writeBinary(look.ageData));
    CHECK(props.at("age") == "8" && props.at("gender") == "2" && props.at("pacc0") == "studs" && ts2::sim::furKind(look) == 4);
    CHECK(props.at("eyecolor") == "blue" && props.at("alteyecolor") == "green" && props.at("coattex0") == "grey" && props.at("petbodyoption1") == "curled");
    CHECK(props.at("psd0") == "new:1:1" && props.at("pbd0") == "cards" && props.at("coatshapemod") == "chow");
    CHECK(look.ageData.back().word == 0x3F800000);
}

void aPetsNameTextKeepsTheTemplatesLines() {
    std::vector<std::uint8_t> definition(64 + 2 * 0x6C, 0);
    definition[64] = 140;
    definition[64 + 2 * 0x29] = 0xD0;
    definition[64 + 2 * 0x29 + 1] = 0x07;
    definition.insert(definition.end(), {0, 0, 0, 0});
    ts2::str::Record own;
    own.entries = {{1, "DogTemplate", ""}, {1, "DogTemplate", "needs text"}, {3, "Chien", ""}, {3, "DogTemplate", "needs text"}};
    const std::vector<ts2::sim::TemplateResource> templ{{{ts2::types::kObjectDefinition, 0x7F815047, 0x80, 0}, definition},
                                                        {{ts2::types::kCatalogString, 0x7F815047, 0x7D0, 0}, ts2::str::writeRecord(own)}};
    ts2::sim::NewCharacter dog;
    dog.fileName = "N002_User00143";
    dog.firstName = "Bailey";
    dog.isPet = true;
    dog.languageNames.assign(ts2::sim::kNameLanguages, {"Bailey", ""});
    dog.languageNames[2] = {"Newton", ""};
    const ts2::dbpf::PackageImage made = ts2::sim::newCharacterPackage(templ, dog, std::vector<std::uint8_t>{1});
    const auto body = [&](std::size_t i) {
        const auto& r = made.resources[i];
        return r.compressed ? ts2::qfs::decompress(r.bytes) : r.bytes;
    };
    CHECK(body(0)[64] == 141);
    const auto names = ts2::str::readRecord(body(1));
    CHECK(names && names->entries.size() == 3 * 44);
    const auto line = [&](std::size_t language, std::size_t n) { return names->entries[3 * (language - 1) + n]; };
    CHECK(line(1, 0).value == "Bailey" && line(1, 0).description.empty() && line(1, 1).value == "DogTemplate" && line(1, 1).description == "needs text");
    CHECK(line(2, 0).value == "Bailey" && line(3, 0).value == "Newton" && line(3, 2).value.empty() && line(3, 2).description == ts2::sim::kNewNameComment);
    dog.languageNames.resize(2);
    bool refused = false;
    try {
        ts2::sim::newCharacterPackage(templ, dog, std::vector<std::uint8_t>{1});
    } catch (const std::runtime_error&) {
        refused = true;
    }
    CHECK(refused);
}

// An edited bio or surname goes into the character file's names as the game's save commits them:
// in an English game line 1 or 2 of the US English names only, the other languages kept.
void editedNamesAreCommittedInTheGamesLanguage() {
    std::vector<std::uint8_t> definition(64 + 2 * 0x6C, 0);
    definition[64 + 2 * 0x29] = 0xD0;
    definition[64 + 2 * 0x29 + 1] = 0x07;
    definition.insert(definition.end(), {0, 0, 0, 0});
    ts2::dbpf::PackageImage package;
    package.resources.push_back(ts2::dbpf::storeResource({ts2::types::kObjectDefinition, 0xFFFFFFFF, 0x80, 0}, definition));
    ts2::str::Record names;
    names.entries = {{1, "Don", "c"}, {1, "Old bio.", "c"}, {1, "Lothario", "c"}, {3, "Don", "c"}, {3, "Vieille bio.", "c"}, {3, "Lothario", "c"}};
    package.resources.push_back(ts2::dbpf::storeResource({ts2::types::kCatalogString, 0xFFFFFFFF, 0x7D0, 0}, ts2::str::writeRecord(names)));
    package.dataOrder = {0, 1};
    const std::vector<std::uint8_t> file = ts2::dbpf::writeImage(package);
    const ts2::dbpf::PackageImage saved = ts2::dbpf::readImage(ts2::sim::rewriteBio(file, "Old bio.\nNEW", 1));
    CHECK(saved.resources.size() == 2);
    const auto& r = saved.resources[1];
    const auto read = ts2::str::readRecord(r.compressed ? ts2::qfs::decompress(r.bytes) : r.bytes);
    names.entries[1].value = "Old bio.\nNEW";
    CHECK(r.key.instance == 0x7D0 && read && read->entries.size() == 6);
    for (std::size_t i = 0; read && i < read->entries.size() && i < names.entries.size(); ++i) {
        CHECK(read->entries[i].language == names.entries[i].language && read->entries[i].value == names.entries[i].value &&
              read->entries[i].description == names.entries[i].description);
    }
    // A surname goes into line 2 the same way.
    const auto namesAfter = [](const std::vector<std::uint8_t>& bytes) {
        const ts2::dbpf::PackageImage image = ts2::dbpf::readImage(bytes);
        const auto& n = image.resources[1];
        return ts2::str::readRecord(n.compressed ? ts2::qfs::decompress(n.bytes) : n.bytes);
    };
    const auto values = [](const std::optional<ts2::str::Record>& r) {
        std::vector<std::string> v;
        for (const auto& e : r ? r->entries : std::vector<ts2::str::Entry>{}) {
            v.push_back(std::to_string(e.language) + ":" + e.value);
        }
        return v;
    };
    CHECK((values(namesAfter(ts2::sim::rewriteSurname(file, "Goth", 1))) ==
           std::vector<std::string>{"1:Don", "1:Old bio.", "1:Goth", "3:Don", "3:Vieille bio.", "3:Lothario"}));
    // In another language the game's commit writes that language's three lines, and US English's
    // with the same texts.
    CHECK((values(namesAfter(ts2::sim::rewriteSurname(file, "Goth", 3))) ==
           std::vector<std::string>{"1:Don", "1:Vieille bio.", "1:Goth", "3:Don", "3:Vieille bio.", "3:Goth"}));
    CHECK((values(namesAfter(ts2::sim::rewriteFirstName(file, "Dina", 1))) ==
           std::vector<std::string>{"1:Dina", "1:Old bio.", "1:Lothario", "3:Don", "3:Vieille bio.", "3:Lothario"}));
    // A language without names starts as a copy of US English's, in the game's language order.
    CHECK((values(namesAfter(ts2::sim::rewriteSurname(file, "Goth", 5))) ==
           std::vector<std::string>{"1:Don", "1:Old bio.", "1:Goth", "3:Don", "3:Vieille bio.", "3:Lothario", "5:Don", "5:Old bio.", "5:Goth"}));
    // A file whose names have no bio line is refused rather than given one.
    names.entries.resize(1);
    package.resources[1] = ts2::dbpf::storeResource({ts2::types::kCatalogString, 0xFFFFFFFF, 0x7D0, 0}, ts2::str::writeRecord(names));
    bool refused = false;
    try {
        ts2::sim::rewriteBio(ts2::dbpf::writeImage(package), "x", 1);
    } catch (const std::runtime_error&) {
        refused = true;
    }
    CHECK(refused);
}

// A name table's row in each of the 44 languages: the language's own, else US English's where the
// language is missing, shorter or empty there.
void aNameRowIsTakenInEveryLanguage() {
    const std::vector<std::vector<std::string>> lists{{"Brenda", "Ann"}, {"Brenda", "Anne"}, {}, {"Bea", ""}, {"Bea"}};
    const auto row = ts2::sim::inEveryLanguage(lists, 1);
    CHECK(row.size() == 44 && row[0] == "Ann" && row[1] == "Anne" && row[2] == "Ann" && row[3] == "Ann" && row[4] == "Ann" && row[43] == "Ann");
    CHECK(ts2::sim::inEveryLanguage(lists, 2).empty() && ts2::sim::inEveryLanguage({}, 0).empty());
}

void householdCombineRefusals() {
    using ts2::sim::CombineRefusal;
    using ts2::sim::combineRefusal;
    const ts2::sim::HouseholdLimits limits{8, 6, 10};
    const ts2::sim::HouseholdCount four{4, 0, 0, 0}, five{5, 0, 0, 0}, pets{0, 5, 0, 0}, carrying{3, 0, 2, 0};
    CHECK(combineRefusal(four, four, false, limits) == CombineRefusal::None);
    CHECK(combineRefusal(four, four, true, limits) == CombineRefusal::Away);
    CHECK(combineRefusal(four, five, false, limits) == CombineRefusal::TooMany);
    CHECK(combineRefusal(pets, pets, false, limits) == CombineRefusal::TooMany);
    CHECK(combineRefusal(ts2::sim::HouseholdCount{6, 0, 0, 0}, pets, false, limits) == CombineRefusal::TooMany);
    CHECK(combineRefusal(four, carrying, false, limits) == CombineRefusal::TooManyWithBabies);
    CHECK(combineRefusal(ts2::sim::HouseholdCount{0, 1, 0, 0}, ts2::sim::HouseholdCount{0, 2, 0, 0}, false, limits) == CombineRefusal::NoHumans);
    CHECK(combineRefusal(four, four, false, {}) == CombineRefusal::TooMany);
}

void familyNumbersFollowTheMemberLists() {
    ts2::sim::SavedNeighborhood hood;
    const auto neighbor = [](std::uint32_t guid, std::int16_t family) {
        ts2::sim::SavedNeighbor n;
        n.guid = guid;
        n.personData.assign(0xE7, 0);
        n.personData[0x3D] = family;
        return n;
    };
    hood.neighbors[1] = neighbor(0xA1, 25);
    hood.neighbors[2] = neighbor(0xA2, 24);
    hood.neighbors[3] = neighbor(0xA3, 7);
    hood.neighbors[4] = neighbor(0xA4, 0);
    hood.familyMembers[24] = {0xA1, 0xA2};
    hood.familyMembers[5] = {0xA4};
    ts2::sim::repairFamilyNumbers(hood);
    CHECK(hood.neighbors[1].personData[0x3D] == 24);
    CHECK(hood.neighbors[2].personData[0x3D] == 24);
    CHECK(hood.neighbors[3].personData[0x3D] == 0);
    CHECK(hood.neighbors[4].personData[0x3D] == 5);
}

// A made Sim's look records, as in Brenda's file: the age data's lists point into a resource list of
// its face model, an empty key, its skeleton, then each part once in the order the lists (in key
// order) first name it. The skin keeps the catalog's face, every other category but 0x400 and 0x800
// takes the Sim's own face, and categories 0x02 and 0x04 and an empty list are left out.
void madeLookRecordsListEachPartOnce() {
    ts2::sim::MadeAgeLook look;
    look.ageFlag = 0x10;
    look.gender = 1;
    look.ageNumber = 4;
    look.skinTone = "00000001-0000-0000-0000-000000000000";
    look.hairTone = "00000005-0000-0000-0000-000000000000";
    look.eyeColour = "32dee745-b6ce-419f-9e86-ae93802d2682";
    look.skeleton = {0xE519C933, 0x1C0532FA, 0xFF6B8A91, 0x3CC1ADAA};
    const ts2::dbpf::ResourceKey hair{0xEBCF3E27, 0x2C17B74A, 0x2F920455, 0}, body{0xEBCF3E27, 0x2C17B74A, 0x2F920450, 0},
        catalogFace{0xEBCF3E27, 0x2C17B74A, 0x11111111, 0};
    look.lists = {{0x10001, {hair}},       {0x10002, {catalogFace}}, {0x10008, {body}}, {0x20001, {hair}},
                  {0x800001, {hair, body}}, {0x800002, {catalogFace}}, {0x100001, {}}};
    ts2::dbpf::PackageImage package;
    ts2::sim::addMadeLookRecords(package, look);
    const std::size_t records = package.resources.size();
    ts2::dbpf::PackageImage fromTemplate;
    const ts2::dbpf::ResourceKey partKey{0xEBCF3E27, 0xFFFFFFFF, 1, 0};
    fromTemplate.resources.push_back(ts2::dbpf::storeResource(partKey, std::vector<std::uint8_t>{1, 2, 3}));
    fromTemplate.dataOrder.push_back(0);
    ts2::sim::addMadeLookRecords(fromTemplate, look);
    CHECK(fromTemplate.resources.size() == records && fromTemplate.resources[0].key == partKey);
    CHECK(fromTemplate.resources[0].bytes.size() > 3 && !ts2::dbpf::writeImage(fromTemplate).empty());
    CHECK(package.resources.size() == 3);
    const auto body0 = [&](std::size_t i) {
        const auto& r = package.resources[i];
        return r.compressed ? ts2::qfs::decompress(r.bytes) : r.bytes;
    };
    const auto aged = ts2::propset::parse(body0(0));
    CHECK(ts2::propset::number(aged, "product") == 0xFFFF && ts2::propset::number(aged, "listcnt") == 12 && ts2::propset::number(aged, "age") == 0x10);
    CHECK(aged.at("lk1") == std::to_string(0x10002) && ts2::propset::number(aged, "le0_0") == 3 && ts2::propset::number(aged, "le1_0") == 4 &&
          ts2::propset::number(aged, "le2_0") == 5 && aged.at("lk3") == std::to_string(0x80002) && ts2::propset::number(aged, "le3_0") == 4 &&
          aged.at("lk7") == std::to_string(0x800001) && aged.at("ls7") == "2" && ts2::propset::number(aged, "le7_1") == 5 &&
          aged.at("lk8") == std::to_string(0x800002) && ts2::propset::number(aged, "le8_0") == 6 &&
          aged.at("lk11") == std::to_string(0x10000002) && ts2::propset::number(aged, "le11_0") == 4 && !aged.contains("ls12"));
    const auto list = ts2::reflist::parse(body0(1));
    CHECK(list.size() == 7 && list[0].instance == ts2::sim::newFaceModelKey(4).instance && list[1].type == 0 && list[2].instance == 0xFF6B8A91 &&
          list[3].instance == hair.instance && list[4].group == 0xFFFFFFFF && list[4].instance == 1 && list[5].instance == body.instance &&
          list[6].instance == catalogFace.instance);
    const auto face = ts2::propset::parse(body0(2));
    CHECK(package.resources[2].key.type == 0xEBCF3E27 && face.at("hairtone") == look.hairTone && ts2::propset::number(face, "age") == 0x10);

    // Glasses: a face part of their own (instance 2) with their categories and a list naming their
    // model, worn after the face in every own face list.
    look.overlayCategories = {0x1327};
    ts2::dbpf::PackageImage withGlasses;
    ts2::sim::addMadeLookRecords(withGlasses, look);
    CHECK(withGlasses.resources.size() == 5);
    const auto glassesBody = [&](std::size_t i) {
        const auto& r = withGlasses.resources[i];
        return r.compressed ? ts2::qfs::decompress(r.bytes) : r.bytes;
    };
    const auto agedGlasses = ts2::propset::parse(glassesBody(0));
    CHECK(agedGlasses.at("ls1") == "2" && ts2::propset::number(agedGlasses, "le1_0") == 4 && ts2::propset::number(agedGlasses, "le1_1") == 5 &&
          agedGlasses.at("ls3") == "2" && ts2::propset::number(agedGlasses, "le3_1") == 5 && ts2::propset::number(agedGlasses, "le2_0") == 6 &&
          agedGlasses.at("ls8") == "1" && ts2::propset::number(agedGlasses, "le8_0") == 7);
    const auto glassesPart = ts2::propset::parse(glassesBody(3));
    CHECK(withGlasses.resources[3].key.instance == 2 && ts2::propset::number(glassesPart, "category") == 0x1327 &&
          ts2::propset::number(glassesPart, "parts") == 2);
    const auto glassesList = ts2::reflist::parse(glassesBody(4));
    CHECK(withGlasses.resources[4].key.instance == 2 && glassesList.size() == 2 &&
          glassesList[0].instance == ts2::sim::newFaceModelKey(4, 1).instance && glassesList[1].type == 0);

    // An adult made in Create a Sim with glasses keeps its elder face too, after its own face and
    // glasses: face, glasses, elder face, elder glasses.
    look.ageFlag = 8;
    look.ageNumber = 3;
    look.laterAges = {{0x10, 4, {0x1327}}};
    ts2::dbpf::PackageImage twoAges;
    ts2::sim::addMadeLookRecords(twoAges, look);
    CHECK(twoAges.resources.size() == 9 && twoAges.resources[5].key.instance == 3 && twoAges.resources[7].key.instance == 4);
    const auto& elder = twoAges.resources[5];
    const auto elderFace = ts2::propset::parse(elder.compressed ? ts2::qfs::decompress(elder.bytes) : elder.bytes);
    CHECK(ts2::propset::number(elderFace, "age") == 0x10 && ts2::propset::number(elderFace, "category") == 0 &&
          elderFace.at("hairtone") == "00000005-0000-0000-0000-000000000000");
    const auto& elderList = twoAges.resources[8];
    CHECK(ts2::reflist::parse(elderList.compressed ? ts2::qfs::decompress(elderList.bytes) : elderList.bytes)[0].instance ==
          ts2::sim::newFaceModelKey(4, 1).instance);
    CHECK(ts2::sim::agesFrom(0x02) == std::vector<std::uint32_t>({0x02, 0x04, 0x40, 0x08, 0x10}) && ts2::sim::agesFrom(0x20).empty());
}

void newFaceShapeClearsTheOldFace() {
    ts2::sim::MadeAgeLook look;
    look.ageFlag = 8;
    look.gender = 1;
    look.ageNumber = 3;
    look.skinTone = "00000001-0000-0000-0000-000000000000";
    look.hairTone = "00000002-0000-0000-0000-000000000000";
    look.eyeColour = "32dee745-b6ce-419f-9e86-ae93802d2682";
    look.skeleton = {0xE519C933, 0x1C0532FA, 0xFF6B8A91, 0x3CC1ADAA};
    look.lists = {{0x10001, {{0xEBCF3E27, 0x2C17B74A, 0x2F920455, 0}}}};
    look.laterAges = {{0x10, 4, {}}};
    constexpr std::uint32_t kPart = 0xEBCF3E27, kMaterial = 0x49596978, kMesh = 0xAC4F8687, kList = 0xAC506764, kShape = 0xCCCEF852;
    const ts2::dbpf::ResourceKey model{0xE519C933, 0xFFFFFFFF, 0x1234, 0x5678};
    const std::vector<std::uint8_t> own{1}, surgery{2}, again{3};
    const auto cleared = [&](bool youngAdult) {
        ts2::sim::MadeAgeLook made = look;
        if (youngAdult) {
            made.laterAges.push_back({0x40, 7, {}});
        }
        ts2::dbpf::PackageImage package;
        ts2::sim::addMadeLookRecords(package, made);
        for (const std::uint32_t type : {kMaterial, kMesh}) {
            package.resources.push_back(ts2::dbpf::storeResource({type, 0xFFFFFFFF, 9, 0}, own));
            package.dataOrder.push_back(package.resources.size() - 1);
        }
        ts2::sim::addFaceShapeRecord(package, own);
        const auto file = ts2::dbpf::writeImage(package);
        auto image = ts2::dbpf::readImage(file);
        CHECK(ts2::sim::clearFaceRecords(image, file, model) == youngAdult);
        return image;
    };
    cleared(true);
    auto image = cleared(false);
    const auto count = [&](std::uint32_t type) {
        return std::ranges::count_if(image.resources, [&](const auto& r) { return r.key.type == type; });
    };
    CHECK(count(kPart) == 0 && count(kMaterial) == 0 && count(kMesh) == 1 && count(kList) == 1 && count(kShape) == 1);
    ts2::sim::addFaceShapeRecord(image, surgery, 2);
    ts2::sim::addFaceShapeRecord(image, again, 2);
    const auto file = ts2::dbpf::writeImage(image);
    ts2::dbpf::Package package(file);
    std::map<std::uint32_t, std::vector<std::uint8_t>> shapes;
    for (const auto& entry : package.entries()) {
        if (entry.key.type == kShape) {
            shapes[entry.key.instance] = package.read(entry);
        } else if (entry.key.type == kList) {
            const auto links = ts2::reflist::parse(package.read(entry));
            CHECK(links.size() == 5 && links[0].instance == 0x1234 && links[1].type == 0 && links[2].instance == 0xFF6B8A91);
        }
    }
    CHECK(shapes == (std::map<std::uint32_t, std::vector<std::uint8_t>>{{1, own}, {2, again}}));
}

// Glasses fitted to a face: a vertex on the mask at a base face vertex takes that vertex's place on
// the Sim's face, one on the mask elsewhere moves by the average move of its 3 nearest face
// vertices, and one off the mask by the average move of its nearest vertices on the mask. A mask
// vertex counts only with alpha over half. A nearer vertex put in front of a list that isn't full
// still drops the last one, so the vertex off the mask follows the nearer tied vertex alone.
void meshOverlaysFollowTheFace() {
    const std::vector<float> base{0, 0, 0, 1, 0, 0, 0, 1, 0, 10, 10, 10};
    const std::vector<float> face{0.1f, 0, 0, 1, 0.2f, 0, 0, 1, 0.3f, 10, 10, 10};
    const std::vector<float> rest{0, 0, 0, 0.5f, 0.5f, 0, 5, 5, 5};
    const std::vector<float> mask{0, 0, 0, 0.5f, 0.5f, 0, 5, 5, 5};
    const std::vector<std::uint8_t> colours{0, 0, 0, 255, 0, 0, 0, 255, 0, 0, 0, 100};
    const auto fitted = ts2::scene::fitMeshOverlay(rest, mask, colours, base, face);
    const auto near = [](float a, float b) { return std::abs(a - b) < 1e-5f; };
    CHECK(fitted.size() == 9 && near(fitted[0], 0.1f) && fitted[1] == 0 && fitted[2] == 0);
    CHECK(near(fitted[3], 0.5f + 0.1f / 3) && near(fitted[4], 0.5f + 0.2f / 3) && near(fitted[5], 0.1f));
    CHECK(near(fitted[6], 5 + 0.1f / 3) && near(fitted[7], 5 + 0.2f / 3) && near(fitted[8], 5 + 0.1f));
    CHECK(ts2::scene::fitMeshOverlay(rest, mask, colours, base, std::vector<float>{0, 0, 0}).empty());
    CHECK(ts2::scene::fitMeshOverlay(rest, mask, std::vector<std::uint8_t>{0}, base, face).empty());
    // With no mask (a bracelet), or a mask with no vertex over half, every vertex is tied to the face:
    // the far one follows its 3 nearest base face vertices, the first of them dropped on the way.
    const auto maskless = ts2::scene::fitMeshOverlay(rest, {}, {}, base, face);
    CHECK(maskless.size() == 9 && maskless[6] == 5 && near(maskless[7], 5 + 0.2f / 3) && near(maskless[8], 5 + 0.1f));
    const std::vector<std::uint8_t> faint{0, 0, 0, 100, 0, 0, 0, 100, 0, 0, 0, 100};
    CHECK(ts2::scene::fitMeshOverlay(rest, mask, faint, base, face) == maskless);
}

// A newborn's look records: its age data, and a face part and resource list for each age, the
// elder's with grey hair. The models are keyed by their names, as in Star Curious's file.
// A new Sim's face shape names both levels of its face's nodes in the file's own group, and a face
// node copy names the Sim's own mesh and writes its data lists in the opposite order.
void newFaceModelsNameTheSimsOwnParts() {
    CHECK(ts2::sim::ownGroupName(0x6F000193, "age5_0_gmnd") == "#0x6f000193!age5_0_gmnd");
    CHECK(ts2::sim::baseFaceAgeFlag(7) == ts2::sim::baseFaceAgeFlag(3) && ts2::sim::baseFaceAgeFlag(5) == 0x20 && ts2::sim::baseFaceAgeFlag(6) == 0);
    const auto shape = ts2::rcol::read(ts2::sim::newFaceShape(5, 0x6F000001, "ss_custompart_0x1_5_0_cmpm"));
    const auto* s = std::get_if<ts2::rcol::Shape>(&shape.blocks[0]);
    CHECK(s != nullptr && s->name.name == "#0x6f000001!age5_00_shpe" && s->items.size() == 2 && s->items[1].detailLevel == 15 &&
          s->items[1].node == "#0x6f000001!age5_0LOD15_gmnd" && s->parts[0].material == "ss_custompart_0x1_5_0_cmpm");
    ts2::rcol::Resource node;
    node.links.push_back({0xAC4F8687, 0x1C0532FA, 1, 2});
    ts2::rcol::GeometryNode g;
    g.header = {"cGeometryNode", 0x7BA3838C, 12};
    g.graph.header = {"cObjectGraphNode", 0, 4};
    g.name.header = {"cSGResource", 0, 2};
    g.name.name = "buFace_tslocator_gmnd";
    node.blocks.push_back(g);
    node.blockTypes.push_back(0x7BA3838C);
    for (const char* list : {"tsNoShadow", "face"}) {
        ts2::rcol::DataList d;
        d.header = {"cDataListExtension", 0x6A836D56, 1};
        d.extension = {"cExtension", 0, 3};
        d.value.type = 7;
        d.value.name = list;
        node.blocks.push_back(d);
        node.blockTypes.push_back(0x6A836D56);
    }
    const auto copy = ts2::rcol::read(ts2::sim::newFaceNode(ts2::rcol::write(node), 5, true, 0x6F000001));
    const auto mesh = ts2::hash::scenegraphKey("age5_0LOD15_gmdc");
    CHECK(copy.links[0].group == 0xFFFFFFFF && copy.links[0].instance == mesh.instance && copy.links[0].instanceHigh == mesh.instanceHigh);
    CHECK(std::get<ts2::rcol::GeometryNode>(copy.blocks[0]).name.name == "#0x6f000001!age5_0LOD15_gmnd");
    CHECK(std::get<ts2::rcol::DataList>(copy.blocks[1]).value.name == "face" && std::get<ts2::rcol::DataList>(copy.blocks[2]).value.name == "tsNoShadow");
    // A glasses node as the catalog ships the aviators': the game's copy lists its blocks the other
    // way round but keeps the node's references to them as they were.
    auto& glasses = std::get<ts2::rcol::GeometryNode>(node.blocks[0]);
    glasses.name.name = "amAccessoryEyeglassesAviatorFrame_tslocator_gmnd";
    node.blocks.resize(1);
    node.blockTypes.resize(1);
    for (const char* list : {"tsNoShadow", "tsDesignModeEnabled", "lens", "frame"}) {
        ts2::rcol::DataList d;
        d.header = {"cDataListExtension", 0x6A836D56, 1};
        d.extension = {"cExtension", 0, 3};
        d.value.type = 7;
        d.value.name = list;
        std::get<ts2::rcol::GeometryNode>(node.blocks[0]).graph.extensions.push_back({1, 0, static_cast<std::uint32_t>(node.blocks.size())});
        node.blocks.push_back(d);
        node.blockTypes.push_back(0x6A836D56);
    }
    const auto overlay = ts2::rcol::read(ts2::sim::newOverlayNode(ts2::rcol::write(node), 3, 1, 0x6F00128F));
    const auto& overlayNode = std::get<ts2::rcol::GeometryNode>(overlay.blocks[0]);
    CHECK(overlayNode.name.name == "#0x6f00128f!age3_1_gmnd" && overlay.blocks.size() == 5);
    CHECK(std::get<ts2::rcol::DataList>(overlay.blocks[1]).value.name == "frame" && std::get<ts2::rcol::DataList>(overlay.blocks[4]).value.name == "tsNoShadow");
    CHECK(overlayNode.graph.extensions.size() == 4 && overlayNode.graph.extensions[0].index == 1 && overlayNode.graph.extensions[3].index == 4);
    bool threw = false;
    try {
        ts2::sim::newFaceNode(ts2::sim::newFaceShape(5, 1, "m"), 5, false, 1);
    } catch (const std::exception&) {
        threw = true;
    }
    CHECK(threw);
}

// A new face model is the skeleton with the grips' lists first among the model's extensions, every
// list in the opposite order, the shape reference among the top joint's children from head_ikctr
// on, and its blocks breadth first.
void newFaceModelsBuildOnTheSkeleton() {
    namespace rc = ts2::rcol;
    const auto joint = [](const char* name, std::vector<rc::Ref> children) {
        rc::TransformBlock t;
        t.transform.header = {"cTransformNode", 0x65246462, 7};
        t.transform.tree.header = {"cCompositionTreeNode", 0, 11};
        t.transform.tree.graph.header = {"cObjectGraphNode", 0, 4};
        t.transform.tree.graph.name = name;
        t.transform.tree.children = std::move(children);
        t.transform.joint = 0x7FFFFFFF;
        return t;
    };
    rc::Resource skeleton;
    rc::ResourceNode root;
    root.header = {"cResourceNode", 0xE519C933, 7};
    root.root = 1;
    root.name = {{"cSGResource", 0, 2}, "auSkel_cres"};
    root.tree.header = {"cCompositionTreeNode", 0, 11};
    root.tree.graph.header = {"cObjectGraphNode", 0, 4};
    root.tree.graph.name = "auSkel_cres";
    root.tree.children = {{1, 0, 1}};
    root.value = 2;
    skeleton.blocks = {root, joint("auskel", {{1, 0, 2}, {1, 0, 3}, {1, 0, 4}}), joint("root_trans", {}), joint("head_ikctr", {}), joint("l_hand_ikpole", {})};
    skeleton.blockTypes.assign(5, 0x65246462);
    skeleton.blockTypes[0] = 0xE519C933;
    const ts2::sim::GripAdjust grip{"glasses_grip", {0, 0.01f, 0.1f}, {0, 0.7f, 0.7f, 0}};
    const std::vector<std::string> morphs{"faceblends::happy"};
    const auto model = rc::read(ts2::sim::newFaceModel(rc::write(skeleton), 3, 0x6F000001, std::span(&grip, 1), morphs));
    const auto name = [&](std::uint32_t i) {
        const auto* t = std::get_if<rc::TransformBlock>(&model.blocks[i]);
        return t != nullptr ? t->transform.tree.graph.name : std::string(std::holds_alternative<rc::ShapeRef>(model.blocks[i]) ? "shape" : "list");
    };
    const auto& top = std::get<rc::ResourceNode>(model.blocks[0]);
    CHECK(top.name.name == "#0x6f000001!age3_0_cres" && top.value == 9 && model.links.size() == 1 && model.links[0].type == 0xFC6EB1F7);
    // Breadth first: the model, its grip list, the top joint, then the top joint's children.
    CHECK(model.blocks.size() == 7 && name(1) == "list" && name(2) == "auskel");
    CHECK(name(3) == "head_ikctr" && name(4) == "root_trans" && name(5) == "shape" && name(6) == "l_hand_ikpole");
    const auto& shape = std::get<rc::ShapeRef>(model.blocks[5]);
    CHECK(shape.names == morphs && shape.values.size() == 1 && shape.data.size() == 16 && shape.node.transform.joint == 0x7FFFFFFF);
    CHECK(std::get<rc::DataList>(model.blocks[1]).value.items[0].text == "glasses_grip");
    const ts2::sim::GripAdjust jaw{"root_trans", {1, 2, 3}, {0, 0, 1, 0}};
    const auto pet = rc::read(ts2::sim::newFaceModel(rc::write(skeleton), 3, 0x6F000001, std::span(&jaw, 1), morphs, 1, ts2::sim::PetModel{2, 14}));
    CHECK(std::get<rc::ResourceNode>(pet.blocks[0]).value == 14 && std::get<rc::ShapeRef>(pet.blocks[5]).data.size() == 32);
    const auto& placed = std::get<rc::TransformBlock>(pet.blocks[4]).transform;
    CHECK(placed.tree.graph.name == "root_trans" && placed.translation == jaw.translation && placed.rotation == jaw.rotation);
}

void teensGrowIntoYoungAdults() {
    namespace rc = ts2::rcol;
    using ts2::propset::Property;
    constexpr std::uint32_t kPart = 0xEBCF3E27, kList = 0xAC506764, kModel = 0xE519C933, kShape = 0xFC6EB1F7, kMaterial = 0x49596978, kOwn = 0xFFFFFFFF;
    ts2::dbpf::PackageImage made;
    const auto put = [&](const ts2::dbpf::ResourceKey& key, const std::vector<std::uint8_t>& body) {
        made.dataOrder.push_back(made.resources.size());
        made.resources.push_back(ts2::dbpf::storeResource(key, body));
    };
    const auto number = [](const char* name, std::uint32_t value) { return Property{ts2::propset::kUintType, name, value, {}, {}}; };
    const auto face = [&](std::uint32_t instance, std::uint32_t age, const std::string& material) {
        rc::Resource model;
        rc::ResourceNode root;
        root.header = {"cResourceNode", 0xE519C933, 7};
        root.name = {{"cSGResource", 0, 2}, "model"};
        root.tree.header = {"cCompositionTreeNode", 0, 11};
        root.tree.graph.header = {"cObjectGraphNode", 0, 4};
        model.blocks = {root};
        model.blockTypes = {kModel};
        model.links = {{kShape, kOwn, instance, 7}};
        put({kModel, kOwn, instance, 7}, rc::write(model));
        put({kShape, kOwn, instance, 7}, ts2::sim::newFaceShape(3, 0x6F000001, material));
        const auto named = ts2::hash::scenegraphKey(material + "_txmt");
        put({kMaterial, kOwn, named.instance, named.instanceHigh}, {1});
        put({kPart, kOwn, instance, 0}, ts2::propset::writeBinary({number("age", age), number("gender", 1), number("resourcekeyidx", 0), number("numoverrides", 0)}));
        const std::vector<ts2::scenegraph::Link> links{{kModel, kOwn, instance, 7}};
        put({kList, kOwn, instance, 0}, ts2::reflist::write(links));
    };
    face(1, 4, "teen");
    face(2, 8, "adult");
    put({kPart, kOwn, 3, 0}, ts2::propset::writeBinary({number("age", 8), number("gender", 1), number("resourcekeyidx", 0)}));
    put({kList, kOwn, 3, 0}, ts2::reflist::write(std::vector<ts2::scenegraph::Link>{{kModel, 5, 6, 7}}));
    const auto file = ts2::dbpf::writeImage(made);
    CHECK(!ts2::sim::withYoungAdultParts(file, 2));
    const auto grown = ts2::sim::withYoungAdultParts(file, 1);
    CHECK(grown.has_value());
    if (!grown) {
        return;
    }
    ts2::dbpf::Package package{std::span<const std::uint8_t>(*grown)};
    const auto body = [&](std::uint32_t type, std::uint32_t instance) {
        for (const auto& entry : package.entries()) {
            if (entry.key.type == type && entry.key.instance == instance) {
                return package.read(entry);
            }
        }
        return std::vector<std::uint8_t>{};
    };
    CHECK(package.entries().size() >= made.resources.size() + 4 && !body(kPart, 4).empty() && !body(kPart, 5).empty());
    const auto worn = ts2::propset::parse(body(kPart, 4));
    const auto links = ts2::reflist::parse(body(kList, 4));
    const auto teen = ts2::hash::scenegraphKey("teen_txmt");
    CHECK(worn.at("age") == "64" && worn.at("numoverrides") == "1" && worn.at("override0subset") == "face" && worn.at("override0resourcekeyidx") == "1");
    CHECK(links.size() == 2 && links[0].instance == 2 && links[1].type == kMaterial && links[1].instance == teen.instance);
    const auto other = ts2::propset::parse(body(kPart, 5));
    CHECK(other.at("age") == "64" && !other.contains("numoverrides") && ts2::reflist::parse(body(kList, 5)).front().instance == 6);
}

// A new face mesh is the catalog mesh renamed, with its face's positions and normals replaced and
// everything else kept. Vertices that don't fit are refused.
void newFaceMeshesReplaceTheFace() {
    namespace rc = ts2::rcol;
    rc::Mesh m;
    m.header = {"cGeometryDataContainer", 0xAC4F8687, 4};
    m.name = {{"cSGResource", 0, 2}, "buFace_tslocator_gmdc"};
    const auto element = [](std::uint32_t identity, float value) {
        rc::Mesh::Element e;
        e.identity = identity;
        e.blockFormat = 2;
        std::vector<float> floats(6, value);
        e.data.resize(floats.size() * sizeof(float));
        std::memcpy(e.data.data(), floats.data(), e.data.size());
        return e;
    };
    m.elements = {element(0x5B830781, 1), element(0x3B83078B, 2), element(0x89D92BA0, 3)};
    m.links.push_back({{0, 1, 2}, 2, 3, {}});
    m.groups.push_back({2, 0, "face", {0, 1, 0}, 0, {}});
    rc::Resource catalog;
    catalog.blocks = {m};
    catalog.blockTypes = {0xAC4F8687};
    const std::vector<float> positions{0.5f, 0.5f, 0.5f, 0.25f, 0.25f, 0.25f}, normals{0, 0, 1, 0, 1, 0};
    const auto made = rc::read(ts2::sim::newFaceMesh(rc::write(catalog), 5, true, 0x6F000001, positions, normals));
    const auto& out = std::get<rc::Mesh>(made.blocks[0]);
    const auto floats = [](const rc::Mesh::Element& e) {
        std::vector<float> v(e.data.size() / sizeof(float));
        std::memcpy(v.data(), e.data.data(), e.data.size());
        return v;
    };
    CHECK(out.name.name == "#0x6f000001!age5_0LOD15_gmdc" && floats(out.elements[0]) == positions && floats(out.elements[1]) == normals);
    CHECK(floats(out.elements[2]) == std::vector<float>(6, 3.0f));
    bool threw = false;
    try {
        ts2::sim::newFaceMesh(rc::write(catalog), 5, false, 1, std::vector<float>(3, 0.0f), normals);
    } catch (const std::exception&) {
        threw = true;
    }
    CHECK(threw);
}

// A new face material is the catalog face material composited with the eye and eyebrow overlays:
// SimSkin, its added properties in key order, and the composite then the base as its textures.
void newFaceMaterialsCompositeTheOverlays() {
    namespace rc = ts2::rcol;
    rc::Material m;
    m.header = {"cMaterialDefinition", 0x49596978, 11};
    m.name = {{"cSGResource", 0, 2}, "amface_s5_txmt"};
    m.description = "amface_s5";
    m.type = "SimStandardMaterial";
    m.properties = {{"reflectivity", "0"}, {"stdMatBaseTextureName", "amface-s5"}};
    m.textures = {"amface-s5"};
    rc::Resource catalog;
    catalog.blocks = {m};
    catalog.blockTypes = {0x49596978};
    ts2::sim::FaceMaterialLook look;
    look.name = ts2::sim::faceMaterialName(0x1A, 3, 0);
    look.eye = {"uuface-eye-dkblue", 0, "uuface_eye_dkblue"};
    look.brow = {"uuface-browbushy-black", 80, "uuface_browbushy_black"};
    look.eyeColour = "e1";
    look.browFamily = "b1";
    look.hairTone = "h1";
    look.skinTone = "s1";
    look.age = 3;
    const auto made = rc::read(ts2::sim::newFaceMaterial(rc::write(catalog), 0x6F000001, look));
    const auto& out = std::get<rc::Material>(made.blocks[0]);
    const auto value = [&](const char* key) {
        const auto it = std::find_if(out.properties.begin(), out.properties.end(), [&](const auto& p) { return p.first == key; });
        return it != out.properties.end() ? it->second : std::string("-");
    };
    CHECK(look.name == "ss_customPart_0x1a_3_0_cmpm" && out.name.name == "#0x6f000001!ss_customPart_0x1a_3_0_cmpm_txmt");
    CHECK(ts2::sim::faceMaterialName(0x1A, 3, 1) == "ss_customPart_0x1a_3_1_cmpm");
    CHECK(out.type == "SimSkin" && out.description == "ss_custompart_0x1a_3_0_cmpm");
    CHECK(value("compositeBaseTextureName") == "_amface_s5_uuface_eye_dkblue_uuface_browbushy_black-diffuse");
    CHECK(value("baseTexture0") == "amface-s5" && value("cafOverlay1") == "b1," && value("cafNumOverlays") == "2" && value("numTexturesToComposite") == "3");
    CHECK(std::is_sorted(out.properties.begin(), out.properties.end()) && out.textures.size() == 2 && out.textures[1] == "amface-s5");

    // A made Sim with stubble: eyebrows, eyes then the stubble in the overlay list, and the textures
    // by layer (eyes 0, stubble 60, eyebrows 80), as in a stubbled townie's file the game wrote.
    look.browFirst = true;
    look.eye = {"uuface-eye-green", 0, "uuface_eye_green"};
    look.brow = {"uuface-browcombed-brown", 80, "uuface_browcombed_brown"};
    look.facialHairFamilies = {"a739e0f6-197c-4311-8cd0-3c9b7c9ba3f5"};
    look.facialHair = {{"uuface-stubble1-brown", 60, "uuface_stubble1_brown"}};
    const auto bearded = rc::read(ts2::sim::newFaceMaterial(rc::write(catalog), 0x6F000001, look));
    const auto& b = std::get<rc::Material>(bearded.blocks[0]);
    const auto beardValue = [&](const char* key) {
        const auto it = std::find_if(b.properties.begin(), b.properties.end(), [&](const auto& p) { return p.first == key; });
        return it != b.properties.end() ? it->second : std::string("-");
    };
    CHECK(beardValue("compositeBaseTextureName") == "_amface_s5_uuface_eye_green_uuface_stubble1_brown_uuface_browcombed_brown-diffuse");
    CHECK(beardValue("baseTexture1") == "uuface-eye-green" && beardValue("baseTexture2") == "uuface-stubble1-brown" &&
          beardValue("baseTexture3") == "uuface-browcombed-brown" && beardValue("numTexturesToComposite") == "4");
    CHECK(beardValue("cafNumOverlays") == "3" && beardValue("cafOverlay0") == "b1," && beardValue("cafOverlay1") == "e1," &&
          beardValue("cafOverlay2") == "a739e0f6-197c-4311-8cd0-3c9b7c9ba3f5,");

    // A teen female's catalog face material is tfface_s1 with the adult female texture afface-s1.
    // The composite takes the material's name, as in a teen girl's file the game shipped.
    m.name.name = "tfface_s1_txmt";
    m.description = "tfface_s1";
    m.properties = {{"reflectivity", "0"}, {"stdMatBaseTextureName", "afface-s1"}};
    m.textures = {"afface-s1"};
    catalog.blocks = {m};
    ts2::sim::FaceMaterialLook teen;
    teen.name = ts2::sim::faceMaterialName(0x1B, 2, 1);
    teen.eye = {"uuface-eye-green", 0, "uuface_eye_green"};
    teen.brow = {"uuface-browcombed-black", 80, "uuface_browcombed_black"};
    teen.age = 2;
    teen.paramGender = 1;
    const auto girl = rc::read(ts2::sim::newFaceMaterial(rc::write(catalog), 0x6F000001, teen));
    const auto& g = std::get<rc::Material>(girl.blocks[0]);
    const auto girlValue = [&](const char* key) {
        const auto it = std::find_if(g.properties.begin(), g.properties.end(), [&](const auto& p) { return p.first == key; });
        return it != g.properties.end() ? it->second : std::string("-");
    };
    CHECK(girlValue("compositeBaseTextureName") == "_tfface_s1_uuface_eye_green_uuface_browcombed_black-diffuse");
    CHECK(girlValue("baseTexture0") == "afface-s1" && girlValue("baseTexture2") == "uuface-browcombed-black" && g.textures[1] == "afface-s1");
}

// A face material after a makeup change, as in a file the game saved: its old textures and overlays
// replaced, the composite named after the overlays' materials (not their textures), the name's group
// number kept, and the new name's key the one the game gave it.
void makeupChangesRewriteTheFaceMaterial() {
    namespace rc = ts2::rcol;
    rc::Material m;
    m.header = {"cMaterialDefinition", 0x49596978, 11};
    m.name = {{"cSGResource", 0, 2}, "#0x7fa2905e!ss_customFace_0xe0d5f00_3_1_cmpm_txmt"};
    m.description = "ss_customface_0xe0d5f00_3_1_cmpm";
    m.type = "SimSkin";
    m.properties = {{"baseTexture0", "afface-s1"},     {"baseTexture1", "uuface-eye-green"},  {"baseTexture2", "uuface-lip-dkpink"},
                    {"cafNumOverlays", "2"},           {"cafOverlay0", "e1,"},                {"cafOverlay1", "l1,"},
                    {"numTexturesToComposite", "3"},  {"paramAge", "3"},                     {"stdMatBaseTextureName", "afface-s1"}};
    m.textures = {"afface-s1", "afface_s1_uuface_eye_green_uuface_lip_dkpink-diffuse"};
    rc::Resource old;
    old.blocks = {m};
    old.blockTypes = {0x49596978};
    ts2::sim::FaceOverlays face;
    face.baseMaterial = "afface_s1";
    face.layers = {{"uuface-eye-green", "uuface_eye_green"}, {"uufaceonlynewmakeup-eyeshadow-nsilver", "uuface_eyeshadownsilver"}};
    face.families = {"e1", ts2::sim::dashedGuid("D0EC9CED43404899 9CCEDC8BBE80B45C"), ts2::sim::dashedGuid("d0ec9ced434048999ccedc8bbe80b45c")};
    const std::string name = ts2::sim::faceMaterialName(0x5812155A, 3, 1);
    const auto made = rc::read(ts2::sim::rewriteFaceMaterial(rc::write(old), name, face));
    const auto& out = std::get<rc::Material>(made.blocks[0]);
    const auto value = [&](const char* key) {
        const auto it = std::find_if(out.properties.begin(), out.properties.end(), [&](const auto& p) { return p.first == key; });
        return it != out.properties.end() ? it->second : std::string("-");
    };
    CHECK(out.name.name == "#0x7fa2905e!ss_customPart_0x5812155a_3_1_cmpm_txmt" && out.description == "ss_custompart_0x5812155a_3_1_cmpm");
    CHECK(value("compositeBaseTextureName") == "_afface_s1_uuface_eye_green_uuface_eyeshadownsilver-diffuse");
    CHECK(value("baseTexture2") == "uufaceonlynewmakeup-eyeshadow-nsilver" && value("numTexturesToComposite") == "3");
    CHECK(value("cafNumOverlays") == "3" && value("cafOverlay1") == "D0EC9CED43404899 9CCEDC8BBE80B45C," &&
          value("cafOverlay2") == "d0ec9ced-4340-4899-9cce-dc8bbe80b45c," && value("paramAge") == "3" && value("paramSpecies") == "0");
    CHECK(std::is_sorted(out.properties.begin(), out.properties.end()) && out.textures.size() == 2 && out.textures[1] == "afface-s1");
    const ts2::hash::ScenegraphKey key = ts2::hash::scenegraphKey(name + "_txmt");
    CHECK(key.instance == 0xFF1AA11C && key.instanceHigh == 0x18B4E25E);
}

void newbornHairFollowsBothGenes() {
    const std::string dark = "00000002-0000-0000-0000-000000000000", hidden = "000000aa-0000-0000-0000-000000000000";
    ts2::scene::BabyCatalog catalog;
    const auto tone = [&](const std::string& family, const std::string& proxy, std::uint32_t flags) {
        ts2::scene::CatalogPart part;
        part.family = ts2::scene::catalogGuid(family);
        part.proxy = ts2::scene::catalogGuid(proxy);
        part.age = 8;
        part.gender = 3;
        part.flags = flags;
        catalog.hairTones.push_back(part);
    };
    tone(dark, dark, 0);
    tone(hidden, dark, 1);
    CHECK(ts2::scene::newbornHairTone(catalog, dark, hidden, 1, 7) == dark);
    CHECK(ts2::scene::newbornHairTone(catalog, hidden, dark, 1, 7) == dark);
    CHECK(ts2::scene::newbornHairTone(catalog, hidden, hidden, 1, 7) == dark);
    CHECK(ts2::scene::newbornHairTone(catalog, "unlisted", dark, 1, 7) == "unlisted");
    CHECK(ts2::scene::newbornHairTone(catalog, "00000005-0000-0000-0000-000000000000", hidden, 1, 7) == dark);
}

void newbornSkinPartsWithoutAToneFitEverySkin() {
    ts2::scene::BabyCatalog catalog;
    ts2::scene::Newborn baby;
    baby.gender = 1;
    baby.skinTone = "ab";
    catalog.parts.push_back({{}, {{"age", "32"}, {"gender", "3"}, {"outfit", "1"}, {"category", "128"}, {"skintone", "cd"}}});
    CHECK(ts2::scene::newbornOutfit(catalog, baby).skin.empty());
    catalog.parts.push_back({{}, {{"age", "32"}, {"gender", "3"}, {"outfit", "1"}, {"category", "128"}, {"skintone", ""}}});
    CHECK(ts2::scene::newbornOutfit(catalog, baby).skin.contains(1));
}

// The eyebrows a newborn's draw picks come from the baby eyebrow overlays of its gender, tone and
// hair tone, and the draw scales over them.
void newbornBrowFamilyFollowsTheDraw() {
    ts2::scene::BabyCatalog catalog;
    const auto brow = [&](const char* family, const char* gender, const char* hairTone, const char* age = "32") {
        catalog.overlays.push_back({{}, {{"subtype", "1"}, {"age", age}, {"gender", gender}, {"hairtone", hairTone}, {"family", family}}});
    };
    brow("adult", "3", "", "8");
    brow("first", "3", "");
    brow("wrong hair", "3", "h2");
    brow("boys", "2", "");
    brow("second", "1", "h1");
    ts2::scene::Newborn baby;
    baby.gender = 1;
    baby.hairTone = "H1";
    baby.browDraw = 0;
    CHECK(ts2::scene::newbornBrowFamily(catalog, baby) == "first");
    baby.browDraw = 0x80000000u;
    CHECK(ts2::scene::newbornBrowFamily(catalog, baby) == "second");
    CHECK(ts2::scene::newbornBrowFamily({}, baby).empty());
    ts2::scene::CatalogPart download;
    download.family = ts2::scene::catalogGuid("ab");
    download.proxy = ts2::scene::catalogGuid("fb");
    catalog.hairTones = {download};
    brow("proxy", "1", "FB");
    baby.hairTone = "AB";
    CHECK(ts2::scene::newbornBrowFamily(catalog, baby) == "proxy");
}

// A newborn's file can't be made without the catalog's faces, and says so rather than writing a
// file the game can't draw.
void newbornFileNeedsTheCatalog() {
    const auto empty = std::filesystem::temp_directory_path() / ("neots2-newborn-test-" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(empty);
    {
        ts2::scene::Assets assets(empty);
        ts2::sim::NewCharacter character{"N001_User00000", "Baby", "Test", 0x1000, 0x7FD96B54};
        bool threw = false;
        try {
            (void)ts2::sim::newbornCharacterPackage(assets, {}, character, {}, ts2::sim::NewbornLookParts{});
        } catch (const std::runtime_error&) {
            threw = true;
        }
        CHECK(threw);
    }
    std::filesystem::remove_all(empty);
}

void newbornLookRecordsCoverEveryAge() {
    ts2::sim::BabyLook look;
    look.gender = 2;
    look.skinTone = "6baf064a-85ad-4e37-8d81-a987e9f8da46";
    look.hairTone = "00000001-0000-0000-0000-000000000000";
    look.eyeColour = "2d6839c5-0b7c-48a1-9c55-4bd9cc873b0f";
    look.everydayBody = {0xEBCF3E27, 0x2C17B74A, 0x4C352F51, 0};
    look.skinHair = look.skinBody = look.skinFace = look.everydayBody;
    ts2::dbpf::PackageImage package;
    ts2::sim::addBabyLookRecords(package, look);
    CHECK(package.resources.size() == 15 && package.dataOrder.size() == 15);
    const auto baby = ts2::sim::newFaceModelKey(5);
    CHECK(baby.type == 0xE519C933 && baby.group == 0xFFFFFFFF && baby.instance == 0xFF6B6530 && baby.instanceHigh == 0x21B3E6C2);
    std::size_t parts = 0;
    for (const auto& r : package.resources) {
        if (r.key.type != 0xEBCF3E27) {
            continue;
        }
        ++parts;
        const auto p = ts2::propset::parse(r.compressed ? ts2::qfs::decompress(r.bytes) : r.bytes);
        const bool elder = ts2::propset::number(p, "age") == 0x10;
        CHECK(p.at("hairtone") == (elder ? "00000005-0000-0000-0000-000000000000" : look.hairTone));
    }
    CHECK(parts == 7);

    look.skinHair.reset();
    ts2::dbpf::PackageImage bald;
    ts2::sim::addBabyLookRecords(bald, look);
    CHECK(bald.resources.size() < package.resources.size());
    for (const auto& r : bald.resources) {
        if (r.key.type == 0xAC598EAC && r.key.instance == 1) {
            const auto p = ts2::propset::parse(r.compressed ? ts2::qfs::decompress(r.bytes) : r.bytes);
            CHECK(ts2::propset::number(p, "listcnt") == 16);
        }
    }
}

void aSavedAnimateSimNamesItsClip() {
    namespace detail = ts2::sim::lot_save_detail;
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    ts2::bhav::Instruction animate;
    animate.opcode = 0x006A;
    ts2::sim::Frame frame;
    frame.group = frame.codeOwner = kObjectGroup;
    frame.instance = 0x1000;
    frame.code = std::make_shared<ts2::bhav::Behavior>(bhav({animate}));
    sim.thread.frames = {frame};
    ts2::sim::PlayingAnimation clip;
    clip.name = "a2o-wave";
    clip.lengthMs = 1000;
    clip.layer = 2;
    clip.flipped = true;
    clip.group = kObjectGroup;
    clip.tree = 0x1000;
    sim.animation = clip;

    ts2::sim::TypeOwners owners;
    owners.indexByGroup[kObjectGroup] = 5;
    owners.groupByIndex[5] = kObjectGroup;
    const std::uint32_t id = static_cast<std::uint32_t>(sim.id);
    ts2::xobj::SavedObject loaded;
    loaded.version = ts2::xobj::kWrittenVersion;
    loaded.tail.emplace();
    loaded.tail->relationshipVersion = 3;
    loaded.person.emplace();
    loaded.person->version = 2;
    loaded.person->personData.assign(ts2::xobj::kPersonDataCount, 0);
    const auto saved = [&](bool withClip) {
        ts2::dbpf::PackageImage package;
        detail::SaveState save{package, world, owners};
        save.done = {sim.id};
        save.clipHandles.last = 12;
        ts2::cobject::Record scene;
        scene.chain = ts2::cobject::Chain::Person;
        if (withClip) {
            scene = detail::sceneRecord(scene, sim, world, 100, nullptr, &save.clipHandles);
        }
        package.resources = {
            ts2::dbpf::storeResource({ts2::types::kSavedPerson, 0xFFFFFFFF, id, 0},
                                     ts2::xobj::write(ts2::sim::objectRecord(loaded, sim, owners), ts2::xobj::RecordKind::Person)),
            ts2::dbpf::storeResource({ts2::types::kSceneObject, 0xFFFFFFFF, id, 0}, ts2::cobject::writeRecord(scene)),
        };
        detail::nameAwaitedClips(save);
        const auto written = ts2::xobj::parse(detail::bodyOf(package.resources[0]), ts2::xobj::kWrittenVersion, ts2::xobj::RecordKind::Person);
        return written.tail && written.tail->stack.size() == 1 ? written.tail->stack[0].value3 : -1;
    };
    CHECK(saved(true) == 0x41A00001);
    CHECK(saved(false) == 0);
    sim.thread.frames[0].pc = 1;
    CHECK(saved(true) == 0);
    sim.thread.frames[0].pc = 0;

    sim.animation.reset();
    sim.resumedClip = ts2::sim::SimObject::ResumedClip{"a2o-wave"};
    loaded.tail->stack.resize(1);
    loaded.tail->stack[0].treeId = 0x1000;
    loaded.tail->stack[0].codeOwner = 5;
    loaded.tail->stack[0].value3 = 0x41A00000;
    CHECK(saved(true) == 0x41A00000);
    loaded.tail->stack[0].value3 = 0x42200000;
    CHECK(saved(true) == 0);
}

// A Sim's animations hang from the slot bone of the seat it sat in, by the hash of the bone's lower-case
// name, as the game's saves name "slot_barstool_0" (0x3CFD4451) for clips on a barstool. One started
// before the Sim sat (a blink) hangs from nothing, and one a save gave an anchor keeps it.
void animationsHangFromTheSeatTheyStartedIn() {
    MemoryCodeSource code;
    ts2::slot::Entry seat;
    seat.bone = 0;
    code.addObjectType(kObjectGroup, typed(0x52525252), {}, {seat});
    code.addStrings(kObjectGroup, 0x90, {"Slot_Barstool_0"});
    const auto* type = code.objectType(0x52525252);
    CHECK(type != nullptr && ts2::sim::slotAnchorName(code, *type, 0) == 0x3CFD4451);
    CHECK(type != nullptr && ts2::sim::slotAnchorName(code, *type, 1) == 0);

    ts2::sim::World world;
    auto& stool = world.create(kObjectGroup, typed(0x52525252));
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    sim.data[2] = stool.id;
    sim.anchor = {stool.id, 0x3CFD4451};
    sim.anchoredAtMs = 1000;
    const auto overlay = [](const char* name, double startMs) {
        ts2::sim::PlayingOverlay o;
        o.name = name;
        o.startMs = startMs;
        o.lengthMs = 100000;
        return o;
    };
    sim.overlays = {overlay("blink", 500), overlay("idle", 1500), overlay("kept", 1500)};
    sim.overlays[2].savedAnchor = ts2::sim::AnimationAnchor{-1, 0};
    ts2::cobject::Record loaded;
    ts2::cobject::Animation clip;
    clip.kind = ts2::cobject::Animation::Kind::Clip;
    clip.request.type = "ovl";
    loaded.animatable.animations = {clip};
    const auto record = ts2::sim::lot_save_detail::sceneRecord(loaded, sim, world, 2000, nullptr);
    const auto anchorOf = [&](const char* name) {
        for (const auto& a : record.animatable.animations) {
            if (a.request.name == name) {
                return a.request.words3;
            }
        }
        return std::array<ts2::cobject::Word, 2>{7, 7};
    };
    CHECK((anchorOf("blink") == std::array<ts2::cobject::Word, 2>{0, 0}));
    CHECK((anchorOf("idle") == std::array<ts2::cobject::Word, 2>{static_cast<ts2::cobject::Word>(stool.id), 0x3CFD4451}));
    CHECK((anchorOf("kept") == std::array<ts2::cobject::Word, 2>{0xFFFFFFFF, 0}));

    const auto fresh = ts2::sim::lot_save_detail::sceneRecord({}, sim, world, 2000, nullptr).animatable.animations;
    CHECK(fresh.size() == 3 && fresh[1].kind == ts2::cobject::Animation::Kind::Clip && fresh[1].request.name == "idle" &&
          fresh[1].request.type == "ovl" && fresh[1].instance.state == 1);
}

void aLookIsSavedInItsEntry() {
    using ts2::cobject::Word;
    const auto word = [](float v) { return std::bit_cast<Word>(v); };
    ts2::cobject::Animation entry;
    entry.kind = ts2::cobject::Animation::Kind::Attached;
    entry.request.type = "lat";
    entry.instance.savedTick = 50000;
    entry.attached[2] = 4500;
    entry.attached[6] = 1;
    ts2::cobject::Record loaded;
    loaded.animatable.animations = {entry};
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    ts2::sim::LookRequest r;
    r.id = 1;
    r.startMs = 1000;
    r.towards = 2;
    r.away = 3;
    r.remainingMs = 3000;
    r.state = ts2::sim::kLookHolding;
    r.hurryRate = 1;
    r.envelope = ts2::sim::LookEnvelope{0.001f, 1, 0, 100};
    sim.look.resume(r, {0.1f, 0.2f, 0}, 3000, 2000);
    const auto saved = [&](double nowMs) { return ts2::sim::lot_save_detail::sceneRecord(loaded, sim, world, nowMs, nullptr).animatable.animations; };
    CHECK(saved(2000).size() == 1 && saved(2000)[0].kind == ts2::cobject::Animation::Kind::None);
    sim.restoredLook = ts2::sim::SimObject::RestoredLook{1, 0, 2000};
    CHECK(saved(2000)[0].kind == ts2::cobject::Animation::Kind::Attached && saved(2000)[0].attached == entry.attached);
    sim.restoredLook->atMs = 1500;
    const auto now = saved(2000)[0];
    const std::array<Word, 12> attached{word(2.0f), word(3.0f), 4500, 9902, 3000, 0, 1, word(0.1f), word(0.2f), 0, 50000, word(3000.0f)};
    CHECK(now.attached == attached && now.instance.state == 2 && now.instance.startTick == 49000 && now.request.words1[4] == 49000);
    CHECK(now.instance.words2[0] == word(0.25f) && now.instance.weight == word(1.0f));
    CHECK(now.instance.curve && now.instance.curve->segments.size() == 3 && now.instance.curve->segments[2].length == word(100.0f));
    auto& seen = world.create(kObjectGroup, typed(0x52525252));
    sim.lookTargets = {{1, seen.id}};
    CHECK(saved(2000)[0].kind == ts2::cobject::Animation::Kind::Attached);
    world.remove(seen);
    CHECK(saved(2000)[0].kind == ts2::cobject::Animation::Kind::None);
    sim.lookTargets = {{1, -1}};
    CHECK(saved(2000)[0].kind == ts2::cobject::Animation::Kind::Attached);
    sim.look = {};
    CHECK(saved(2000)[0].kind == ts2::cobject::Animation::Kind::None);
}

void newLooksAreSaved() {
    using ts2::cobject::Word;
    namespace detail = ts2::sim::lot_save_detail;
    constexpr Word kNever = 0x7FFFFF00;
    constexpr std::uint32_t kCodeGuid = 0x53535353, kCodeGroup = 0x7F000053;
    const auto word = [](float v) { return std::bit_cast<Word>(v); };
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& seen = world.create(kObjectGroup, typed(0x52525252));
    seen.definition.name = "MailBox";
    ts2::sim::LookRequest r;
    r.id = 4;
    r.startMs = 1000;
    r.towards = 2;
    r.away = 3;
    r.holdMs = 4500;
    r.remainingMs = 3000;
    r.state = ts2::sim::kLookHolding;
    r.hurryRate = 1;
    sim.look.resume(r, {0.1f, 0.2f, 0}, 3000, 2000);
    ts2::sim::LookTarget target;
    target.request = 4;
    target.object = seen.id;
    target.pointKind = 1;
    target.slot = 2;
    target.eventTree = 0x1010;
    target.codeOwner = kCodeGroup;
    target.stackObject = seen.id;
    sim.lookTargets = {target};
    ts2::sim::TypeOwners owners;
    owners.guidByGroup = {{kCodeGroup, kCodeGuid}};
    owners.lookTarget = [](const ts2::sim::LookTarget&) { return ts2::sim::SavedLookTarget{"MailBox (2)", {0.5f, -0.25f, 1.5f}}; };
    detail::ClipHandles handles;
    handles.savedTick = 50000;
    const auto record = [&](double nowMs, const ts2::sim::TypeOwners* with) {
        ts2::cobject::Record loaded;
        loaded.chain = ts2::cobject::Chain::Person;
        return detail::sceneRecord(loaded, sim, world, nowMs, nullptr, &handles, with);
    };
    CHECK(record(2000, nullptr).animatable.animations.empty());
    const auto written = record(2000, &owners);
    CHECK(written.animatable.animations.size() == 1);
    if (written.animatable.animations.size() != 1) {
        return;
    }
    const auto& a = written.animatable.animations[0];
    CHECK(a.kind == ts2::cobject::Animation::Kind::Attached && a.resource == "MailBox (2)" && a.word == 0);
    CHECK(a.request.name == "MailBox (2)" && a.request.type == "lat" && a.request.eventObjectGuid == kCodeGuid);
    CHECK(a.request.eventTree == 0x1010 && a.request.eventObject == seen.id && a.request.hurryRate == word(1.0f));
    const std::array<Word, 15> request{word(-1.0f), 0, 0, 0, 49000, static_cast<Word>(seen.id), word(0.5f), word(-0.25f), word(1.5f),
                                       0, 0, 0, word(1.0f), 0x1002, 1};
    CHECK(a.request.words1 == request);
    CHECK(a.instance.state == 2 && a.instance.startTick == 49000 && a.instance.savedTick == 50000 && a.instance.stopTick == kNever);
    const std::array<Word, 12> attached{word(2.0f), word(3.0f), 4500, 9902, 3000, 0, 1, word(0.1f), word(0.2f), 0, 50000, word(3000.0f)};
    CHECK(a.attached == attached);
    const auto bytes = ts2::cobject::writeRecord(written);
    const auto back = ts2::cobject::readRecord(bytes);
    CHECK(back && back->animatable.animations.size() == 1 && back->animatable.animations[0].attached == attached &&
          ts2::cobject::writeRecord(*back) == bytes);
    CHECK((record(1000, &owners).animatable.animations[0].request.words1[4] == kNever));

    owners.guidByGroup.clear();
    CHECK(record(2000, &owners).animatable.animations.empty());
    sim.lookTargets[0].codeGuid = kCodeGuid + 1;
    CHECK(record(2000, &owners).animatable.animations.size() == 1);
    CHECK(record(2000, &owners).animatable.animations[0].request.eventObjectGuid == kCodeGuid + 1);
    sim.lookTargets[0].codeGuid = 0;
    owners.guidByGroup = {{kCodeGroup, kCodeGuid}};
    world.remove(seen);
    CHECK(record(2000, &owners).animatable.animations.empty());
    sim.lookTargets[0].object = -1;
    CHECK(record(2000, &owners).animatable.animations.size() == 1);
    r.state = ts2::sim::kLookDone;
    sim.look = {};
    sim.look.resume(r, {0, 0, 0}, 0, 2000);
    CHECK(record(2000, &owners).animatable.animations.empty());
}

void savedLooksNameTheirTargets() {
    MemoryCodeSource code;
    ts2::slot::Entry eyes, plain, broken;
    eyes.objectFlags = 0x20000;
    eyes.bone = 1;
    plain.x = 0.5f;
    plain.y = 0.25f;
    plain.z = 1.5f;
    broken.objectFlags = 0x20000;
    broken.bone = 9;
    code.addObjectType(0x7F000052, typed(0x52525252), {}, {}, {eyes, plain, broken});
    code.addStrings(0x7F000052, 0x90, {"root", "Head_grip,other"});
    ts2::sim::World world;
    auto& seen = world.create(0x7F000052, typed(0x52525252));
    seen.definition.name = "Statue";
    const std::string named = "Statue (" + std::to_string(seen.id) + ")";
    const std::function<std::optional<std::array<float, 3>>(std::int16_t)> none, box = [](std::int16_t) { return std::array<float, 3>{0, 0, 2}; };
    const auto at = [&](std::int16_t object, std::uint8_t kind, std::uint8_t slot, const auto& boxPoint) {
        ts2::sim::LookTarget target;
        target.object = object;
        target.pointKind = kind;
        target.slot = slot;
        return ts2::sim::lot_save_detail::savedLookTarget(world, code, target, boxPoint);
    };
    const auto camera = at(-1, 0, 0, none), middle = at(seen.id, 0, 0, box), bone = at(seen.id, 1, 0, none), offset = at(seen.id, 1, 1, none);
    CHECK(camera && camera->name == "look at camera");
    CHECK((middle && middle->name == named + " (bbox)" && middle->place == std::array<float, 3>{0, 0, 2}));
    CHECK((bone && bone->name == named + " (head_grip)" && bone->place == std::array<float, 3>{0, 0, 0}));
    CHECK((offset && offset->name == named && offset->place == std::array<float, 3>{0.5f, -0.25f, 1.5f}));
    CHECK(!at(seen.id, 0, 0, none) && !at(seen.id, 1, 2, none) && !at(seen.id, 1, 3, none) && !at(seen.id, 3, 0, none));
    CHECK(!at(seen.id, 9, 0, box) && !at(1234, 0, 0, box));
}

// A save writes the weights an object's morphs are drawn at, as the game's records keep them (an
// eaten cake slice): a new record takes the drawn list, and a loaded one keeps its own list and takes
// the drawn weights by name, whatever the case.
void savesKeepMorphWeights() {
    const auto word = [](float v) { return std::bit_cast<ts2::cobject::Word>(v); };
    ts2::sim::TypeOwners owners;
    owners.drawnMorphs = [&](std::int16_t id) {
        return id == 7 ? std::optional(std::vector<ts2::cobject::NamedWeight>{{"", "", 0}, {"cakepieceblend", "piece1", word(1.0f)}})
                       : std::nullopt;
    };
    ts2::cobject::ObjectPart made;
    ts2::sim::lot_save_detail::putDrawnMorphs(made, 7, owners);
    CHECK(made.blends.size() == 2 && made.blends[1].second == "piece1" && made.blends[1].weight == word(1.0f));
    ts2::cobject::ObjectPart loaded;
    loaded.blends = {{"CakePieceBlend", "Piece2", word(0.5f)}, {"CakePieceBlend", "Piece1", 0}};
    ts2::sim::lot_save_detail::putDrawnMorphs(loaded, 7, owners);
    CHECK(loaded.blends.size() == 2 && loaded.blends[0].weight == word(0.5f) && loaded.blends[1].weight == word(1.0f) &&
          loaded.blends[1].first == "CakePieceBlend");
    ts2::cobject::ObjectPart other = loaded;
    ts2::sim::lot_save_detail::putDrawnMorphs(other, 8, owners);
    CHECK(other.blends[1].weight == word(1.0f) && other.blends[0].weight == word(0.5f));
}

// A save writes each Sim's routing aggregate as the Sim is now. A walking Sim's holds its route as the
// game saves one that has not yet taken a step, with the pause along it the Sim was asked for. A Sim
// no longer walking loses the route it was loaded with, and one whose loaded route has not picked up
// yet keeps it.
void savesWriteRoutesInProgress() {
    ts2::sim::World world;
    auto& walker = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto& idler = world.create(kObjectGroup, typed(0x52525252, ts2::sim::kPersonType));
    auto& chair = world.create(kObjectGroup, typed(0x53535353));
    ts2::sim::Frame below, walking;
    walking.instance = 0x1016;
    walking.pc = 4;
    walking.stackObjectId = chair.id;
    walking.runningOnId = chair.id;
    walker.thread.frames = {below, walking};
    ts2::sim::Walking walk{1, kObjectGroup, 0x1016, 4, {}};
    walk.started = true;
    walk.slotOwner = chair.id;
    walk.slotNumber = 0;
    walk.slotGlobal = true;
    walk.pause = ts2::sim::Walking::Pause{idler.id, {7, -1, 9}};
    walker.walking = walk;

    ts2::lotrecords::RoutingAggregate loaded;
    loaded.packed = 0x10015;
    loaded.list = {0x16};
    idler.destinations = {0x15};
    ts2::lotrecords::RouteObject old;
    old.sim = old.other = idler.id;
    old.target = chair.id;
    old.slot = 3;
    old.tree = 0x1002;
    loaded.objects = 1;
    loaded.objectBytes = ts2::lotrecords::writeRouteObject(old);
    loaded.extra = std::array<std::uint16_t, 4>{1, 2, 3, 4};
    ts2::dbpf::PackageImage package;
    for (const auto* sim : {&walker, &idler}) {
        package.resources.push_back(ts2::dbpf::storeResource({0xBC66BAEC, 0xFFFFFFFF, static_cast<std::uint32_t>(sim->id), 0},
                                                             ts2::lotrecords::writeRoutingAggregate(sim == &idler ? loaded : ts2::lotrecords::RoutingAggregate{})));
        package.dataOrder.push_back(package.resources.size() - 1);
    }
    ts2::sim::TypeOwners owners;
    ts2::sim::lot_save_detail::SaveState save{package, world, owners};
    ts2::sim::lot_save_detail::writeRoutingAggregates(save);
    CHECK(save.counts.routes == 1);

    const auto walkerAggregate = ts2::lotrecords::readRoutingAggregate(ts2::sim::lot_save_detail::bodyOf(package.resources[0]));
    CHECK(walkerAggregate && walkerAggregate->objects == 1 && walkerAggregate->extra &&
          *walkerAggregate->extra == (std::array<std::uint16_t, 4>{static_cast<std::uint16_t>(idler.id), 7, 0xFFFF, 9}));
    const auto route = walkerAggregate ? ts2::lotrecords::readRouteObject(walkerAggregate->objectBytes) : std::nullopt;
    CHECK(route && route->sim == walker.id && route->other == walker.id && route->target == chair.id && route->slot == 1000 &&
          route->helper == 0 && route->flagA == 1 && route->flagB == 0 && route->walk == (std::array<float, 4>{}) && route->time == 0 &&
          route->tree == 0x1016 && route->owner == chair.id && route->owner2 == chair.id && route->node == 4);

    const auto idlerAggregate = ts2::lotrecords::readRoutingAggregate(ts2::sim::lot_save_detail::bodyOf(package.resources[1]));
    CHECK(idlerAggregate && idlerAggregate->objects == 0 && idlerAggregate->objectBytes.empty() && !idlerAggregate->extra &&
          idlerAggregate->packed == 0x10015 && idlerAggregate->list == std::vector<std::uint16_t>{0x15});

    // The routing primitive's frame is saved waiting on the route, as the game's saves mark it.
    ts2::xobj::SavedObject loadedRecord;
    loadedRecord.tail.emplace();
    ts2::sim::TypeOwners withGroup;
    withGroup.indexByGroup[0] = 5;
    const auto stack = ts2::sim::lot_save_detail::stackOf(loadedRecord, walker, withGroup);
    CHECK(stack && stack->size() == 2 && (*stack)[0].value3 == 0 && (*stack)[1].value3 == 1);

    // A walk to the slot Go Here's Go To Relative Position makes (on top of the object, any facing,
    // failure trees, other levels) saves slot -1 with the bytes the game saved for that walk.
    walker.walking->slotNumber = -1;
    walker.walking->slotGlobal = false;
    walker.walking->madeSlot = ts2::sim::Walking::MadeSlot{0xC000, 1.0f, -3};
    ts2::sim::lot_save_detail::writeRoutingAggregates(save);
    const auto madeAggregate = ts2::lotrecords::readRoutingAggregate(ts2::sim::lot_save_detail::bodyOf(package.resources[0]));
    const auto madeRoute = madeAggregate ? ts2::lotrecords::readRouteObject(madeAggregate->objectBytes) : std::nullopt;
    CHECK(madeRoute && madeRoute->slot == -1 &&
          madeRoute->madeSlot == (std::vector<std::uint8_t>{0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x80, 0x3F, 0x00, 0x01, 0xFD}));

    // Without its slot no route is saved, and the frame isn't saved waiting on one.
    walker.walking->madeSlot.reset();
    ts2::sim::lot_save_detail::writeRoutingAggregates(save);
    const auto noneAggregate = ts2::lotrecords::readRoutingAggregate(ts2::sim::lot_save_detail::bodyOf(package.resources[0]));
    CHECK(noneAggregate && noneAggregate->objects == 0 && !noneAggregate->extra);
    const auto noneStack = ts2::sim::lot_save_detail::stackOf(loadedRecord, walker, withGroup);
    CHECK(noneStack && noneStack->size() == 2 && (*noneStack)[1].value3 == 0);

    // A route loaded with the lot whose primitive has not run again yet, under a blocked walk's waiting
    // animation, is saved back as it was loaded, with its pause, and its frame still waiting on it.
    ts2::sim::Frame waitingAnimation;
    walker.walking.reset();
    walker.thread.frames = {below, walking, waitingAnimation};
    walker.thread.frames[1].resumedRoute = old;
    walker.thread.frames[1].resumedPause = std::array<std::int16_t, 4>{idler.id, 1, -2, 3};
    ts2::sim::lot_save_detail::writeRoutingAggregates(save);
    const auto keptAggregate = ts2::lotrecords::readRoutingAggregate(ts2::sim::lot_save_detail::bodyOf(package.resources[0]));
    CHECK(keptAggregate && keptAggregate->objects == 1 && keptAggregate->objectBytes == ts2::lotrecords::writeRouteObject(old) &&
          keptAggregate->extra && *keptAggregate->extra == (std::array<std::uint16_t, 4>{static_cast<std::uint16_t>(idler.id), 1, 0xFFFE, 3}));
    const auto keptStack = ts2::sim::lot_save_detail::stackOf(loadedRecord, walker, withGroup);
    CHECK(keptStack && keptStack->size() == 3 && (*keptStack)[1].value3 == 1 && (*keptStack)[2].value3 == 0);

    ts2::sim::Frame inner = walking;
    inner.instance = 0x1017;
    inner.pc = 2;
    walker.thread.frames = {below, walking, waitingAnimation, inner};
    const auto trees = [&] {
        ts2::sim::lot_save_detail::writeRoutingAggregates(save);
        const auto aggregate = ts2::lotrecords::readRoutingAggregate(ts2::sim::lot_save_detail::bodyOf(package.resources[0]));
        const auto routes = aggregate ? ts2::lotrecords::readRouteObjects(*aggregate) : std::nullopt;
        std::vector<std::uint16_t> out;
        for (const auto& r : routes ? *routes : std::vector<ts2::lotrecords::RouteObject>{}) {
            out.push_back(r.tree);
        }
        return out;
    };
    ts2::sim::Walking innerWalk = walk;
    innerWalk.frame = 3;
    innerWalk.tree = 0x1017;
    innerWalk.pc = 2;
    walker.walking = innerWalk;
    walker.walking->outer = walk;
    CHECK((trees() == std::vector<std::uint16_t>{0x1016, 0x1017}));
    const auto nestedStack = ts2::sim::lot_save_detail::stackOf(loadedRecord, walker, withGroup);
    CHECK(nestedStack && nestedStack->size() == 4 && (*nestedStack)[1].value3 == 1 && (*nestedStack)[2].value3 == 0 && (*nestedStack)[3].value3 == 1);
    walker.walking = innerWalk;
    walker.thread.frames[1].resumedRoute = old;
    CHECK((trees() == std::vector<std::uint16_t>{0x1002, 0x1017}));
    walker.thread.frames = {below, walking};
    walker.walking = walk;
    walker.walking->aside = idler.id;
    CHECK((trees() == std::vector<std::uint16_t>{0x1016}));
}

// An object made during play gets the scene record class the game gives its type: a Sim's is
// cPerson, a plain object's comes from OBJD field 0x63 (a painting's cObject, a book's cAnimatable).
// Its record names its model with the materials its scripts set, and a book held in a hand is saved
// at the origin with the hand's place as its drawn one and its joints as drawn, as the game saves a
// book being read.
void aNewObjectGetsTheGamesSceneRecord() {
    ts2::sim::World world;
    auto definition = typed(0xC4F7A548);
    definition.fields[ts2::objd::field::kSceneClass] = 1;
    definition.name = "Book";
    auto& book = world.create(kObjectGroup, definition);
    auto painting = typed(0x11111111);
    auto& still = world.create(kObjectGroup, painting);
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    auto other = typed(0x22222222, 6);
    auto& none = world.create(kObjectGroup, other);
    using ts2::sim::lot_save_detail::sceneChainOf;
    CHECK(sceneChainOf(book) == ts2::cobject::Chain::Animatable);
    CHECK(sceneChainOf(still) == ts2::cobject::Chain::Object);
    CHECK(sceneChainOf(sim) == ts2::cobject::Chain::Person);
    CHECK(!sceneChainOf(none));
    book.materialChanges = {{"cover", "book_cover_reference"}};
    book.data[2] = sim.id;  // in the Sim's hand
    const auto word = [](float v) { return std::bit_cast<ts2::cobject::Word>(v); };
    const ts2::cobject::Place hand{word(19.5f), word(25.5f), word(1.4f), 0, 0, 0, word(1.0f)};
    ts2::sim::TypeOwners owners;
    owners.drawnPlace = [&](std::int16_t id) { return id == book.id ? std::optional(hand) : std::nullopt; };
    const ts2::cobject::PosedJoint open{"r_open", {0, 0, word(-0.025f), 0, 0, 0, word(1.0f)}};
    owners.drawnJoints = [&](std::int16_t id) {
        return id == book.id ? std::optional(std::vector<ts2::cobject::PosedJoint>{open}) : std::nullopt;
    };
    ts2::cobject::AnimatablePart another;
    another.settings = {0x0001B3FE, 0x00000C19, 0x7FFFFF00, 0x7FFFFF00, 0, 0, 0};
    const auto record = ts2::sim::lot_save_detail::newObjectSceneRecord(ts2::cobject::Chain::Animatable, "bookReference", another, book, world,
                                                                        1000, nullptr, owners);
    CHECK(record.chain == ts2::cobject::Chain::Animatable && record.object.model == "bookReference");
    CHECK(record.object.materials.size() == 1 && record.object.materials[0].node == "bookReference" && record.object.materials[0].value == 0xC);
    // The material, then the group, as the game's own records hold them ("plumbbob_corecolor100" then "core").
    CHECK(record.object.materials[0].subsets.size() == 1 && record.object.materials[0].subsets[0].first == "book_cover_reference" &&
          record.object.materials[0].subsets[0].second == "cover");
    // A loaded record takes the material a script set since, over the one it was loaded with.
    ts2::cobject::Record loaded = record;
    loaded.object.materials[0].subsets = {{"book_cover_old", "cover"}, {"book_pages", "pages"}};
    const auto rewritten = ts2::sim::lot_save_detail::sceneRecord(loaded, book, world, 1000, nullptr, nullptr);
    const auto& subsets = rewritten.object.materials[0].subsets;
    CHECK(subsets.size() == 2 && subsets[0].first == "book_pages" && subsets[0].second == "pages" &&
          subsets[1].first == "book_cover_reference" && subsets[1].second == "cover");
    // A group loaded with a hole keeps its mask on the material a script set since.
    loaded.object.materials[0].subsets = {{"book_cover_old-cutout-sinkcountervalue-mask", "cover"}};
    const auto cut = ts2::sim::lot_save_detail::sceneRecord(loaded, book, world, 1000, nullptr, nullptr);
    CHECK(cut.object.materials[0].subsets.size() == 1 &&
          cut.object.materials[0].subsets[0].first == "book_cover_reference-cutout-sinkcountervalue-mask");

    ts2::sim::cutHole(book, {"Cover", "book_cover_reference-cutout-other-mask"});
    ts2::sim::cutHole(book, {"cover", "book_cover_reference-cutout-0"});
    ts2::sim::cutHole(book, {"back", "book_back-cutout-other-mask"});
    CHECK(book.holes.size() == 2);
    const auto closed = ts2::sim::lot_save_detail::sceneRecord(loaded, book, world, 1000, nullptr, nullptr);
    CHECK(closed.object.materials[0].subsets.size() == 2 &&
          closed.object.materials[0].subsets[0].first == "book_cover_reference-cutout-0" &&
          closed.object.materials[0].subsets[1].first == "book_back-cutout-other-mask" && closed.object.materials[0].subsets[1].second == "back");
    CHECK(record.object.place[6] == word(1.0f) && record.object.place[0] == 0);
    auto settings = ts2::sim::lot_save_detail::newAnimatableSettings();
    settings[0] = another.settings[0];
    settings[1] = another.settings[1];
    CHECK(record.animatable.scale == word(1.0f) && record.animatable.settings == settings);
    CHECK(record.animatable.places && (*record.animatable.places)[7] == hand[0] && record.animatable.place == hand);
    // Its joints hold the pose it is drawn in, below its own root at its place.
    CHECK(record.object.joints.size() == 2 && record.object.joints[0].name == "Book_objt" && record.object.joints[0].place == record.object.place);
    CHECK(record.object.joints[1].name == "r_open" && record.object.joints[1].place == open.place);
    // It writes and reads back as a record of its class.
    const auto back = ts2::cobject::readRecord(ts2::cobject::writeRecord(record));
    CHECK(back && back->chain == ts2::cobject::Chain::Animatable && back->object.model == "bookReference");
    // One with no drawn pose still starts its joints with its own root.
    const auto painted = ts2::sim::lot_save_detail::newObjectSceneRecord(ts2::cobject::Chain::Object, "paintingStill", {}, still, world, 1000,
                                                                         nullptr, ts2::sim::TypeOwners{});
    CHECK(painted.object.joints.size() == 1 && painted.object.joints[0].name == still.definition.name + "_objt" &&
          painted.object.joints[0].place == painted.object.place);
    // The settings of a part the game has just made.
    CHECK((ts2::sim::lot_save_detail::newAnimatableSettings() ==
           std::array<ts2::cobject::Word, 7>{0, 0, 0x7FFFFF00, 0x7FFFFF00, word(0.5f), 0, 0}));
}

// A save holds a hurried clip's own time, its rates and its fade curve.
void hurriedClipsSaveTheMomentTheyShow() {
    const auto near = [](double a, double b) { return std::abs(a - b) < 0.01; };
    ts2::sim::World world;
    float length = 4000;
    world.setAnimationLengths([&](const std::string&) -> std::optional<float> { return length; });
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    const auto saved = [&](float speed, double hurriedAt, double savedAt) {
        ts2::sim::PlayingAnimation clip;
        clip.name = "a-cheer";
        clip.startMs = 1000;
        clip.speed = speed;
        clip.lengthMs = length;
        clip.layer = 2;
        clip.fades = true;
        clip.fadeInMs = clip.fadeOutMs = ts2::sim::kAnimateFadeMs;
        clip.turn = -1.5f;
        clip.weight = 0.01f;
        clip.pace.hurryRate = 1;
        ts2::sim::hurryClip(clip, 3, hurriedAt);
        sim.animation = clip;
        ts2::cobject::Record loaded;
        loaded.chain = ts2::cobject::Chain::Animatable;
        loaded.animatable.animations = {ts2::cobject::Animation{}};
        const auto record = ts2::sim::lot_save_detail::sceneRecord(loaded, sim, world, savedAt, nullptr);
        const auto back = ts2::cobject::parse(ts2::cobject::writeRecord(record));
        return back.animations.empty() ? ts2::cobject::SavedAnimation{} : back.animations.front();
    };
    const auto forward = saved(1, 2000, 2500);
    CHECK(forward.hurryRate == 3 && forward.rate == 3 && forward.startedMsAgo == 1500 && forward.atMs == 2500.0f);
    CHECK(forward.turn == -1.5f && forward.weight == 0.01f && forward.fadesPast == 0 && forward.lengthMs && near(*forward.lengthMs, 2000));
    const auto backward = saved(-1, 2000, 2500);
    CHECK(backward.hurryRate == 3 && backward.rate == -3 && backward.atMs == 1500.0f);
    length = 900;
    const auto brief = saved(1, 1000, 1150);
    CHECK(brief.atMs == 450.0f && brief.fadesPast == 0.5f && brief.lengthMs && near(*brief.lengthMs, 300 + ts2::sim::kAnimateFadeMs / 2));
    length = 600;
    const auto briefest = saved(1, 1000, 1100);
    CHECK(briefest.fadesPast == 1 && briefest.lengthMs && near(*briefest.lengthMs, 200 + ts2::sim::kAnimateFadeMs));
}

void aClipsEventsAreSavedWithTheTypeOfTheirCode() {
    constexpr std::uint32_t kSofaGroup = 0x7FAE06B0, kSofaGuid = 0x0C0B1234;
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    ts2::sim::PlayingOverlay o;
    o.name = "a2o-sofa-getout";
    o.lengthMs = 100000;
    o.eventTree = 0x2053;
    o.codeOwner = kSofaGroup;
    o.stackObject = sim.id;
    sim.overlays = {o};
    ts2::sim::TypeOwners owners;
    owners.guidByGroup = {{kSofaGroup, kSofaGuid}};
    const auto saved = [&] {
        return ts2::sim::lot_save_detail::sceneRecord({}, sim, world, 2000, nullptr, nullptr, &owners).animatable.animations.at(0).request;
    };
    CHECK(saved().eventObject == sim.id && saved().eventTree == 0x2053 && saved().eventObjectGuid == kSofaGuid);
    sim.overlays[0].stackObject = 0;
    CHECK(saved().eventObject == 0 && saved().eventObjectGuid == kSofaGuid);
    sim.overlays[0].codeOwner = kObjectGroup;
    CHECK(saved().eventObjectGuid == 0x51515151);
    sim.overlays[0].eventTree = 0;
    CHECK(saved().eventObject == 0 && saved().eventObjectGuid == 0x51515151);
}

// An object's clip played until stopped is saved while it plays, and left out once Animate Stop has
// stopped it, as the game's saves keep no clip that has ended. A video game console stopped by its
// turn off came back from the save with its disc spinning.
void aStoppedLoopingClipIsNotSaved() {
    ts2::sim::World world;
    auto& console = world.create(kObjectGroup, typed(0x4D214140));
    ts2::sim::PlayingAnimation spin;
    spin.name = "o-electronicVideoGameSystem-CDSpin";
    spin.startMs = 1000;
    spin.loops = true;
    spin.lengthMs = std::numeric_limits<float>::infinity();
    console.animation = spin;
    const auto saved = [&] {
        ts2::cobject::Record loaded;
        loaded.animatable.animations = {ts2::cobject::Animation{}};
        const auto record = ts2::sim::lot_save_detail::sceneRecord(loaded, console, world, 5000, nullptr);
        return std::any_of(record.animatable.animations.begin(), record.animatable.animations.end(),
                           [&](const ts2::cobject::Animation& a) { return a.request.name == spin.name; });
    };
    CHECK(saved());
    console.animation->lengthMs = 3000;  // stopped 3 seconds in
    CHECK(!saved());
}

// An object's clip that its latest went over is saved before it while it still plays, as the game's
// saves keep a plumbob's default pose before its turn. Without it, a plumbob switched to another Sim
// while paused loaded with no pose to lower it.
void aClipUnderTheLatestIsSavedBeforeIt() {
    ts2::sim::World world;
    auto& plumbob = world.create(kObjectGroup, typed(0x0F37E5AE));
    const auto held = [](const char* name) {
        ts2::sim::PlayingAnimation clip;
        clip.name = name;
        clip.startMs = 1000;
        clip.loops = true;
        clip.lengthMs = std::numeric_limits<float>::infinity();
        return clip;
    };
    plumbob.ending = held("o-plumbob-poses-default-0");
    plumbob.animation = held("o-plumbob-spin");
    const auto names = [&] {
        ts2::cobject::Record loaded;
        loaded.animatable.animations = {ts2::cobject::Animation{}};
        std::vector<std::string> out;
        for (const auto& a : ts2::sim::lot_save_detail::sceneRecord(loaded, plumbob, world, 5000, nullptr).animatable.animations) {
            if (!a.request.name.empty()) {
                out.push_back(a.request.name);
            }
        }
        return out;
    };
    CHECK((names() == std::vector<std::string>{"o-plumbob-poses-default-0", "o-plumbob-spin"}));
    plumbob.ending->lengthMs = 2000;  // stopped 2 seconds in
    CHECK((names() == std::vector<std::string>{"o-plumbob-spin"}));
}

// A clip saved where the record held only an empty entry starts as the game makes a new clip, as
// every clip of the game's saves holds it: its places at no move with a scale of 1, the request's
// starting values, the started flag and the word after its resource name. One held until stopped
// holds its blend for the game's "until stopped" length. A load shows no clip from an entry of 0s.
void aClipBuiltFromAnEmptyEntryStartsAsTheGameMakesOne() {
    ts2::sim::World world;
    auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    ts2::sim::PlayingOverlay held;
    held.name = "a2o-pizza-carry";
    held.startMs = 1000;
    held.plays = -1;
    sim.overlays = {held};
    ts2::cobject::Record loaded;
    loaded.animatable.animations = {ts2::cobject::Animation{}};
    const auto record = ts2::sim::lot_save_detail::sceneRecord(loaded, sim, world, 2000, nullptr);
    const auto one = std::bit_cast<ts2::cobject::Word>(1.0f), minusOne = std::bit_cast<ts2::cobject::Word>(-1.0f);
    CHECK(record.animatable.animations.size() == 1);
    const auto& a = record.animatable.animations.front();
    CHECK(a.kind == ts2::cobject::Animation::Kind::Clip && a.request.name == "a2o-pizza-carry");
    CHECK(a.request.words1[0] == minusOne && a.request.words1[1] == minusOne && a.request.words1[4] == 0x7FFFFF00);
    CHECK(a.request.words1[12] == one && a.request.words1[13] == 0xFFFFFFFF && a.request.words1[14] == 1);
    CHECK((a.instance.words2 == std::array<ts2::cobject::Word, 3>{0, one, 5}));
    CHECK(a.instance.words4[0] == one && a.instance.words4[1] == 0);
    for (std::size_t place = 0; place < 3; ++place) {
        CHECK(a.instance.words4[2 + place * 8 + 6] == one && a.instance.words4[2 + place * 8 + 7] == one);
        CHECK(a.instance.words4[2 + place * 8] == 0 && a.instance.words4[2 + place * 8 + 5] == 0);
    }
    CHECK((a.instance.words5 == std::array<ts2::cobject::Word, 5>{1, 0, 0x7FFFFF00, 0x4EFFFFFE, 1}));
    CHECK(a.word == 1);
    CHECK(a.instance.curve && a.instance.curve->segments.size() == 3 && a.instance.curve->segments[1].length == 0x4EFFFFFE);
}

// Age data properties with the fields every age data the game writes holds added where missing.
std::vector<ts2::propset::Property> withLookFields(std::vector<ts2::propset::Property> props) {
    const std::string tone = "00000001-0000-0000-0000-000000000000";
    const std::vector<ts2::propset::Property> fields{{ts2::propset::kUintType, "gender", 1, {}, {}},
                                                     {ts2::propset::kUintType, "species", 1, {}, {}},
                                                     {ts2::propset::kFloatType, "stretch", std::bit_cast<std::uint32_t>(1.0f), {}, {}},
                                                     {ts2::propset::kStringType, "skincolor", 0, tone, {}},
                                                     {ts2::propset::kStringType, "haircolor", 0, tone, {}},
                                                     {ts2::propset::kStringType, "eyecolor", 0, tone, {}},
                                                     {ts2::propset::kUintType, "fitness", 0, {}, {}},
                                                     {ts2::propset::kUintType, "validparts", 0xFFFF, {}, {}},
                                                     {ts2::propset::kUintType, "activecat", 1, {}, {}},
                                                     {ts2::propset::kStringType, "creatorid", 0, tone, {}}};
    for (const auto& f : fields) {
        if (std::none_of(props.begin(), props.end(), [&](const ts2::propset::Property& p) { return p.name == f.name; })) {
            props.push_back(f);
        }
    }
    return props;
}

// A changed look keeps the Sim's skeleton: a file can name it twice, near the top without the
// key's high instance and far down with it, the age data naming the second. The game's rewrite keeps
// the top entry with the age data's key, and the age data names it there. A skeleton only named far down goes after
// the top entries.
void checkSkeletonInNewList(std::uint32_t topSkeleton, std::uint32_t at) {
    const ts2::dbpf::ResourceKey model{0xE519C933, 0xFFFFFFFF, 0xFFDF89DF, 0}, skeleton{0xE519C933, 0x1C0532FA, 0xFF6B8A91, 0x3CC1ADAA},
        hairA{0xEBCF3E27, 0x2C17B74A, 0xA, 0}, hairB{0xEBCF3E27, 0x2C17B74A, 0xB, 0}, top{0xEBCF3E27, 0x2C17B74A, 0xC, 0};
    const std::vector<ts2::propset::Property> props{{ts2::propset::kUintType, "age", 8, {}, {}},
                                                    {ts2::propset::kUintType, "skeletonkeyidx", 5, {}, {}},
                                                    {ts2::propset::kUintType, "listcnt", 2, {}, {}},
                                                    {ts2::propset::kStringType, "ls0", 0, "1", {}},
                                                    {ts2::propset::kStringType, "lk0", 0, "65537", {}},
                                                    {ts2::propset::kUintType, "le0_0", 3, {}, {}},
                                                    {ts2::propset::kStringType, "ls1", 0, "1", {}},
                                                    {ts2::propset::kStringType, "lk1", 0, "65540", {}},
                                                    {ts2::propset::kUintType, "le1_0", 4, {}, {}}};
    std::vector<std::uint8_t> list;
    const auto put = [&](std::uint32_t v) {
        for (int i = 0; i < 4; ++i) {
            list.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
        }
    };
    put(0xDEADBEEF);
    put(2);
    put(6);
    const ts2::dbpf::ResourceKey bareSkeleton{skeleton.type, skeleton.group, topSkeleton, 0};
    for (const auto& k : {model, ts2::dbpf::ResourceKey{}, bareSkeleton, hairA, top, skeleton}) {
        put(k.type);
        put(k.group);
        put(k.instance);
        put(k.instanceHigh);
    }
    ts2::dbpf::PackageImage made;
    made.resources = {ts2::dbpf::storeResource({0xAC598EAC, 0xFFFFFFFF, 1, 0}, ts2::propset::writeBinary(withLookFields(props))),
                      ts2::dbpf::storeResource({0xAC506764, 0xFFFFFFFF, 1, 0}, list)};
    made.dataOrder = {0, 1};
    ts2::sim::OutfitLook look;
    look.lists[0x10001] = {hairB};
    const auto out = ts2::sim::rewriteOutfitLook(ts2::dbpf::writeImage(made), look);
    ts2::dbpf::Package package{std::span<const std::uint8_t>(out)};
    std::optional<std::vector<ts2::propset::Property>> rewritten;
    std::vector<ts2::scenegraph::Link> refs;
    for (const auto& e : package.entries()) {
        if (e.key.type == 0xAC598EAC) {
            rewritten = ts2::propset::readBinary(package.read(e));
        } else if (e.key.type == 0xAC506764) {
            refs = ts2::reflist::parse(package.read(e));
        }
    }
    std::uint32_t index = 99;
    for (const auto& p : rewritten.value_or(std::vector<ts2::propset::Property>{})) {
        if (p.name == "skeletonkeyidx") {
            index = p.word;
        }
    }
    CHECK(refs.size() == at + 2 && index == at && refs[index].instance == skeleton.instance && refs[index].group == skeleton.group &&
          refs[index].instanceHigh == skeleton.instanceHigh);
}

void aChangedLookKeepsTheSkeleton() {
    checkSkeletonInNewList(0xFF6B8A91, 2);
    checkSkeletonInNewList(0xFFF14E1D, 3);
}

// A look only scripts changed is written as the game's household save wrote Brittany's older text
// age data: in binary with the game's fields in its order, product 0 and allowedparts 0x3F filled
// in, the skeleton from skeltype, skelgroup and skelinst, and the old resource list kept whole with
// the new parts after it.
void aScriptChangedLookKeepsTheOldList() {
    const ts2::dbpf::ResourceKey model{0xE519C933, 0xFFFFFFFF, 0xFF2A8270, 0}, skeleton{0xE519C933, 0x1C0532FA, 0xFF6C8C91, 0},
        unused{0xEBCF3E27, 0x2C17B74A, 0xC, 0}, hair{0xEBCF3E27, 0x2C17B74A, 0xA, 0}, coat{0xEBCF3E27, 0x2C17B74A, 0xB, 0};
    const std::string text =
        "<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n<cGZPropertySetString>\n"
        "<AnyString key=\"activecat\" type=\"0x0b8bea18\">1</AnyString>\n<AnyString key=\"age\" type=\"0x0b8bea18\">4</AnyString>\n"
        "<AnyString key=\"creatorid\" type=\"0x0b8bea18\">00000000-0000-0000-0000-000000000000</AnyString>\n"
        "<AnyString key=\"eyecolor\" type=\"0x0b8bea18\">00000001-0000-0000-0000-000000000000</AnyString>\n"
        "<AnyString key=\"fitness\" type=\"0x0b8bea18\">0</AnyString>\n<AnyString key=\"gender\" type=\"0x0b8bea18\">1</AnyString>\n"
        "<AnyString key=\"haircolor\" type=\"0x0b8bea18\">00000002-0000-0000-0000-000000000000</AnyString>\n"
        "<AnyString key=\"listcnt\" type=\"0x0b8bea18\">1</AnyString>\n<AnyString key=\"ls0\" type=\"0x0b8bea18\">1</AnyString>\n"
        "<AnyString key=\"lk0\" type=\"0x0b8bea18\">65537</AnyString>\n<AnyString key=\"le0_0\" type=\"0x0b8bea18\">2</AnyString>\n"
        "<AnyString key=\"skelgroup\" type=\"0xeb61e4f7\">470102778</AnyString>\n<AnyString key=\"skelinst\" type=\"0xeb61e4f7\">4285303953</AnyString>\n"
        "<AnyString key=\"skeltype\" type=\"0xeb61e4f7\">3843672371</AnyString>\n"
        "<AnyString key=\"skincolor\" type=\"0x0b8bea18\">00000004-0000-0000-0000-000000000000</AnyString>\n"
        "<AnyString key=\"species\" type=\"0x0b8bea18\">1</AnyString>\n<AnyString key=\"stretch\" type=\"0x0b8bea18\">0.9399999976</AnyString>\n"
        "<AnyString key=\"validparts\" type=\"0x0b8bea18\">65535</AnyString>\n</cGZPropertySetString>\n";
    std::vector<std::uint8_t> list;
    const auto put = [&](std::uint32_t v) {
        for (int i = 0; i < 4; ++i) {
            list.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
        }
    };
    put(0xDEADBEEF);
    put(2);
    put(4);
    for (const auto& k : {model, skeleton, hair, unused}) {
        put(k.type);
        put(k.group);
        put(k.instance);
        put(k.instanceHigh);
    }
    ts2::dbpf::PackageImage made;
    made.resources = {ts2::dbpf::storeResource({0xAC598EAC, 0xFFFFFFFF, 1, 0}, std::vector<std::uint8_t>(text.begin(), text.end())),
                      ts2::dbpf::storeResource({0xAC506764, 0xFFFFFFFF, 1, 0}, list)};
    made.dataOrder = {0, 1};
    ts2::sim::OutfitLook look;
    look.keepsResourceList = true;
    look.lists[0x10001] = {hair};
    look.lists[0x10000001] = {coat};
    const auto out = ts2::sim::rewriteOutfitLook(ts2::dbpf::writeImage(made), look);
    ts2::dbpf::Package package{std::span<const std::uint8_t>(out)};
    std::optional<std::vector<ts2::propset::Property>> rewritten;
    std::vector<ts2::scenegraph::Link> refs;
    for (const auto& e : package.entries()) {
        if (e.key.type == 0xAC598EAC) {
            rewritten = ts2::propset::readBinary(package.read(e));
        } else if (e.key.type == 0xAC506764) {
            refs = ts2::reflist::parse(package.read(e));
        }
    }
    std::vector<std::string> names;
    std::map<std::string, ts2::propset::Property> named;
    for (const auto& p : rewritten.value_or(std::vector<ts2::propset::Property>{})) {
        names.push_back(p.name);
        named[p.name] = p;
    }
    const std::vector<std::string> order{"product", "age", "gender", "species", "allowedparts", "stretch", "skincolor", "haircolor",
                                         "eyecolor", "skeletonkeyidx", "fitness", "validparts", "activecat", "creatorid", "listcnt",
                                         "ls0", "lk0", "le0_0", "ls1", "lk1", "le1_0"};
    CHECK(names == order);
    CHECK(named["product"].word == 0 && named["allowedparts"].word == 0x3F && named["age"].type == ts2::propset::kUintType && named["age"].word == 4);
    CHECK(named["stretch"].word == std::bit_cast<std::uint32_t>(0.94f) && named["skincolor"].text == "00000004-0000-0000-0000-000000000000");
    CHECK(named["skeletonkeyidx"].word == 1 && named["le0_0"].word == 2 && named["le1_0"].word == 4 && named["listcnt"].word == 2);
    CHECK(refs.size() == 5 && refs[3].instance == unused.instance && refs[4].instance == coat.instance);
}

void aGrownPetKeepsItsCoat() {
    using ts2::propset::Property;
    constexpr auto kText = ts2::propset::kStringType, kUint = ts2::propset::kUintType, kFloat = ts2::propset::kFloatType;
    const ts2::dbpf::ResourceKey young{0xE519C933, 0x1C0532FA, 0xFF32DD37, 1}, grown{0xE519C933, 0x1C0532FA, 0xFF464BED, 2}, oldFace{0xEBCF3E27, 0xFFFFFFFF, 1, 0},
        newFace{0xEBCF3E27, 0xFFFFFFFF, 5, 0};
    const std::vector<Property> props{{kUint, "product", 17, {}, {}},       {kUint, "age", 32, {}, {}},         {kUint, "gender", 1, {}, {}},
                                      {kUint, "species", 2, {}, {}},        {kUint, "allowedparts", 0x2A, {}, {}}, {kFloat, "stretch", 0x3F800000, {}, {}},
                                      {kText, "skincolor", 0, "s", {}},     {kText, "haircolor", 0, "h", {}},   {kText, "eyecolor", 0, "e", {}},
                                      {kUint, "skeletonkeyidx", 0, {}, {}}, {kUint, "fitness", 0, {}, {}},      {kUint, "validparts", 0xFFFFFFFF, {}, {}},
                                      {kUint, "activecat", 1, {}, {}},      {kText, "creatorid", 0, "c", {}},   {kUint, "listcntStd", 1, {}, {}},
                                      {kText, "lss0", 0, "1", {}},          {kText, "lks0", 0, "65538", {}},    {kUint, "les0_0", 1, {}, {}},
                                      {kUint, "listcntOverride", 0, {}, {}}, {kUint, "coatlayers", 1, {}, {}},  {kText, "coattex0", 0, "brown", {}},
                                      {kUint, "numpbd", 1, {}, {}},         {kText, "pbd0", 0, "beard", {}},    {kUint, "coatflags", 4, {}, {}}};
    std::vector<ts2::scenegraph::Link> links;
    for (const auto& k : {young, oldFace}) {
        links.push_back({k.type, k.group, k.instance, k.instanceHigh});
    }
    ts2::dbpf::PackageImage made;
    made.resources = {ts2::dbpf::storeResource({0xAC598EAC, 0xFFFFFFFF, 1, 0}, ts2::propset::writeBinary(props)),
                      ts2::dbpf::storeResource({0xAC506764, 0xFFFFFFFF, 1, 0}, ts2::reflist::write(links))};
    made.dataOrder = {0, 1};
    ts2::sim::OutfitLook look;
    look.keepsResourceList = true;
    look.skeleton = grown;
    look.properties = {{"age", "8"}, {"stretch", "1"}, {"coatlayers", "9"}};
    look.lists[0x10002] = {newFace};
    const auto out = ts2::sim::rewriteOutfitLook(ts2::dbpf::writeImage(made), look);
    ts2::dbpf::Package package{std::span<const std::uint8_t>(out)};
    std::vector<Property> rewritten;
    std::vector<ts2::scenegraph::Link> refs;
    for (const auto& e : package.entries()) {
        if (e.key.type == 0xAC598EAC) {
            rewritten = ts2::propset::readBinary(package.read(e)).value_or(std::vector<Property>{});
        } else if (e.key.type == 0xAC506764) {
            refs = ts2::reflist::parse(package.read(e));
        }
    }
    CHECK(refs.size() == 4 && refs[0].instance == young.instance && refs[2].instance == grown.instance && refs[3].instance == newFace.instance);
    std::vector<Property> expected = props;
    expected[1].word = 8;
    expected[9].word = 2;
    expected[17].word = 3;
    expected.insert(expected.end() - 1, {kUint, "numpacc", 0, {}, {}});
    CHECK(rewritten.size() == expected.size());
    for (std::size_t i = 0; i < std::min(rewritten.size(), expected.size()); ++i) {
        CHECK(rewritten[i].name == expected[i].name && rewritten[i].type == expected[i].type && rewritten[i].word == expected[i].word &&
              rewritten[i].text == expected[i].text);
    }
}

// A Sim that aged is saved with its new age data, as the game's saves hold Sims who aged with the
// face of their new age already in their files: the age and stretch change, the old age's model and
// the skeleton stay at the top of the resource list, and the old age's portrait goes.
void anAgedLookIsSavedWithItsNewAge() {
    const ts2::dbpf::ResourceKey teenModel{0xE519C933, 0xFFFFFFFF, 0xFF2A8270, 0xA717ED03}, skeleton{0xE519C933, 0x1C0532FA, 0xFF6B8A91, 0},
        teenFace{0xEBCF3E27, 0xFFFFFFFF, 1, 0}, adultFace{0xEBCF3E27, 0xFFFFFFFF, 2, 0}, teenHair{0xEBCF3E27, 0x2C17B74A, 0xA, 0},
        adultHair{0xEBCF3E27, 0x2C17B74A, 0xB, 0};
    const std::vector<ts2::propset::Property> props{{ts2::propset::kUintType, "age", 4, {}, {}},
                                                    {ts2::propset::kFloatType, "stretch", std::bit_cast<std::uint32_t>(0.94f), {}, {}},
                                                    {ts2::propset::kUintType, "skeletonkeyidx", 2, {}, {}},
                                                    {ts2::propset::kUintType, "listcnt", 2, {}, {}},
                                                    {ts2::propset::kStringType, "ls0", 0, "1", {}},
                                                    {ts2::propset::kStringType, "lk0", 0, "65537", {}},
                                                    {ts2::propset::kUintType, "le0_0", 3, {}, {}},
                                                    {ts2::propset::kStringType, "ls1", 0, "1", {}},
                                                    {ts2::propset::kStringType, "lk1", 0, "65538", {}},
                                                    {ts2::propset::kUintType, "le1_0", 4, {}, {}}};
    std::vector<std::uint8_t> list;
    const auto put = [&](std::uint32_t v) {
        for (int i = 0; i < 4; ++i) {
            list.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
        }
    };
    put(0xDEADBEEF);
    put(2);
    put(5);
    for (const auto& k : {teenModel, ts2::dbpf::ResourceKey{}, skeleton, teenHair, teenFace}) {
        put(k.type);
        put(k.group);
        put(k.instance);
        put(k.instanceHigh);
    }
    ts2::dbpf::PackageImage made;
    made.resources = {ts2::dbpf::storeResource({0xAC598EAC, 0xFFFFFFFF, 1, 0}, ts2::propset::writeBinary(withLookFields(props))),
                      ts2::dbpf::storeResource({0xAC506764, 0xFFFFFFFF, 1, 0}, list)};
    // The teen's portrait and its shadow.
    for (const std::uint32_t instance : {0x04u, 0x400u}) {
        made.resources.push_back(ts2::dbpf::storeResource({0x856DDBAC, 0xFFFFFFFF, instance, 0}, std::vector<std::uint8_t>{1, 2, 3}));
    }
    made.dataOrder = {0, 1, 2, 3};
    ts2::sim::OutfitLook look;
    look.properties = {{"age", "8"}, {"stretch", "1"}};
    look.lists[0x10001] = {adultHair};
    look.lists[0x10002] = {adultFace};
    const auto out = ts2::sim::rewriteOutfitLook(ts2::dbpf::writeImage(made), look);
    ts2::dbpf::Package package{std::span<const std::uint8_t>(out)};
    std::optional<std::vector<ts2::propset::Property>> rewritten;
    std::vector<ts2::scenegraph::Link> refs;
    std::size_t portraits = 0;
    for (const auto& e : package.entries()) {
        if (e.key.type == 0xAC598EAC) {
            rewritten = ts2::propset::readBinary(package.read(e));
        } else if (e.key.type == 0xAC506764) {
            refs = ts2::reflist::parse(package.read(e));
        }
        portraits += e.key.type == 0x856DDBAC;
    }
    std::map<std::string, ts2::propset::Property> named;
    for (const auto& p : rewritten.value_or(std::vector<ts2::propset::Property>{})) {
        named[p.name] = p;
    }
    CHECK(named["age"].word == 8);
    CHECK(named["stretch"].type == ts2::propset::kFloatType && named["stretch"].word == std::bit_cast<std::uint32_t>(1.0f));
    CHECK(named["skeletonkeyidx"].word == 2);
    CHECK(refs.size() == 5 && refs[0].instance == teenModel.instance && refs[0].instanceHigh == teenModel.instanceHigh &&
          refs[2].instance == skeleton.instance && refs[3].instance == adultHair.instance && refs[4].instance == adultFace.instance);
    CHECK(portraits == 0);
}

// A save rewrites a changed look in the age data and its resource list, as the game's did for a teen
// given a new hair: the model and skeleton entries stay first, then each part once, in the order the
// outfit lists (in key order) first name it. Other properties and records stay, but for the
// portrait of the Sim's age.
void aChangedLookRewritesTheAgeDataAndItsList() {
    ts2::sim::BabyLook baby;
    baby.gender = 2;
    baby.skinTone = "00000002-0000-0000-0000-000000000000";
    baby.hairTone = "00000003-0000-0000-0000-000000000000";
    baby.eyeColour = "00000001-0000-0000-0000-000000000000";
    baby.everydayBody = {0xEBCF3E27, 0x2C17B74A, 0x4C352F51, 0};
    ts2::dbpf::PackageImage made;
    ts2::sim::addBabyLookRecords(made, baby);
    // The baby's portrait and its shadow, and an older age's portrait.
    const std::vector<std::uint8_t> picture{1, 2, 3};
    for (const std::uint32_t instance : {0x20u, 0x2000u, 0x08u}) {
        made.resources.push_back(ts2::dbpf::storeResource({0x856DDBAC, 0xFFFFFFFF, instance, 0}, picture));
        made.dataOrder.push_back(made.resources.size() - 1);
    }
    const auto file = ts2::dbpf::writeImage(made);
    const ts2::dbpf::ResourceKey face{0xEBCF3E27, 0xFFFFFFFF, 1, 0}, hairA{0xEBCF3E27, 0x2C17B74A, 0xA, 0}, hairB{0xEBCF3E27, 0x2C17B74A, 0xB, 0};
    ts2::sim::OutfitLook look;
    look.properties = {{"haircolor", "00000004-0000-0000-0000-000000000000"}, {"fitness", "2"}};
    look.lists[0x10002] = {face};
    look.lists[0x10001] = {hairA};
    look.lists[0x4000001] = {hairB};
    look.lists[0x80001] = {hairA};
    const auto out = ts2::sim::rewriteOutfitLook(file, look);
    ts2::dbpf::Package package{std::span<const std::uint8_t>(out)};
    std::optional<std::vector<ts2::propset::Property>> props;
    std::vector<ts2::scenegraph::Link> refs;
    std::size_t records = 0;
    std::vector<std::uint32_t> portraits;
    // The compression directory isn't a record. The age data's resource list has its instance, beside
    // the outfit parts' own lists.
    constexpr std::uint32_t kDirectory = 0xE86B1EEF, kAgeData = 0xAC598EAC, kResourceList = 0xAC506764;
    std::optional<std::uint32_t> ageData;
    for (const auto& e : package.entries()) {
        if (e.key.type == kAgeData) {
            ageData = e.key.instance;
        }
    }
    for (const auto& e : package.entries()) {
        records += e.key.type != kDirectory;
        if (e.key.type == 0x856DDBAC) {
            portraits.push_back(e.key.instance);
        }
        if (e.key.type == kAgeData) {
            props = ts2::propset::readBinary(package.read(e));
        } else if (e.key.type == kResourceList && ageData && e.key.instance == *ageData) {
            refs = ts2::reflist::parse(package.read(e));
        }
    }
    // The portrait of the Sim's age and its shadow are left for the game to draw anew.
    CHECK(records == made.resources.size() - 2 && portraits == std::vector<std::uint32_t>{0x08});
    CHECK(props.has_value());
    if (!props) {
        return;
    }
    std::map<std::string, ts2::propset::Property> by;
    for (const auto& p : *props) {
        by[p.name] = p;
    }
    CHECK(by["haircolor"].text == "00000004-0000-0000-0000-000000000000" && by["fitness"].word == 2 && by["gender"].word == 2);
    CHECK(by["listcnt"].word == 4 && !by.contains("lk4"));
    // The baby's model, an empty entry and the skeleton stay, then the lists' parts in key order.
    CHECK(refs.size() == 6 && refs[3].instance == 0xA && refs[4].instance == 1 && refs[5].instance == 0xB);
    CHECK(by["lk0"].text == "65537" && by["le0_0"].word == 3 && by["lk1"].text == "65538" && by["le1_0"].word == 4);
    CHECK(by["lk2"].text == "524289" && by["le2_0"].word == 3 && by["lk3"].text == "67108865" && by["le3_0"].word == 5 && by["ls3"].text == "1");
}

void savingALotRefusesSimsMadeThisRun() {
    ts2::sim::World world;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {9};
    hood->neighbors[9] = {};
    hood->neighbors[9].guid = 0x51515151;
    world.setNeighborhood(hood);
    world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
    ts2::dbpf::PackageImage package;
    const std::array<std::int16_t, ts2::simi::kGlobalCount> globals{};
    const auto refused = [&] {
        try {
            ts2::sim::fillLotPackage(package, world, globals, 0, {}, nullptr);
        } catch (const std::runtime_error&) {
            return true;
        }
        return false;
    };
    CHECK(!refused());
    // An NPC whose neighbor was made for its type has no character file to write.
    ts2::sim::SavedNeighbor npc;
    npc.guid = 0x53535353;
    npc.forType = true;
    CHECK(world.addNeighbor(npc).has_value());
    world.create(kObjectGroup, typed(0x53535353, ts2::sim::kPersonType));
    CHECK(!refused());
    ts2::sim::SavedNeighbor baby;
    baby.guid = 0x52525252;
    const auto babyId = world.addNeighbor(baby);
    CHECK(babyId.has_value());
    world.create(kObjectGroup, typed(0x52525252, ts2::sim::kPersonType));
    CHECK(refused());
    // Saved with its character file, it can be.
    ts2::sim::TypeOwners owners;
    owners.writtenNewSims = {*babyId};
    bool saved = true;
    try {
        ts2::sim::fillLotPackage(package, world, globals, 0, owners, nullptr);
    } catch (const std::runtime_error&) {
        saved = false;
    }
    CHECK(saved);
}

// A newborn saved with its character file starts its lot record from another Sim's, with what that
// Sim was doing cleared: no queue, runs, motive changes, text or pick, blank interactions with id 0.
void saveANewbornFromAParentWith(std::size_t parentAttributes) {
    ts2::sim::World world;
    auto hood = std::make_shared<ts2::sim::SavedNeighborhood>();
    hood->neighborIds = {9};
    hood->neighbors[9].guid = 0x51515151;
    world.setNeighborhood(hood);
    const std::int32_t parentId = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType)).id;
    ts2::sim::SavedNeighbor baby;
    baby.guid = 0x52525252;
    const auto babyId = world.addNeighbor(baby);
    ts2::sim::SimObject& newborn = world.create(kObjectGroup, typed(0x52525252, ts2::sim::kPersonType));
    newborn.x = 8 * 65536;
    newborn.y = 21 * 65536 + 32768;
    newborn.level = 1;
    const std::int32_t newbornId = newborn.id;

    ts2::objt::ObjectTypeTable types;
    ts2::objt::Entry parentType;
    parentType.guid = 0x51515151;
    parentType.index = 40;
    parentType.kind = ts2::objt::kPersonKind;
    parentType.unknown[8] = 2;  // saved under fewer packs: two semi-global attributes
    types.entries.push_back(parentType);
    ts2::xobj::SavedObject parent;
    parent.version = ts2::xobj::kWrittenVersion;
    parent.attributes.assign(parentAttributes, 0);
    parent.semiAttributes.assign(2, 5);
    parent.tail.emplace();
    parent.tail->relationshipVersion = 3;
    parent.tail->value1 = 1761673217;
    parent.person.emplace();
    parent.person->version = 2;
    parent.person->personData.assign(ts2::xobj::personDataCountForVersion(parent.version), 0);
    parent.person->state.text = "Use";
    parent.person->state.pickedIconObject = 174;
    parent.person->state.entries.push_back({14, 0.5f, 100.0f});
    parent.person->state.interrupted.number = 7;
    parent.person->state.interrupted.id = 1162;
    ts2::objm::MapRecord map;
    map.objects = {{parentId, 40}};
    map.waits.assign(4, 0);
    const std::uint32_t personType = 0x50455253;
    ts2::dbpf::PackageImage package;
    package.resources = {
        ts2::dbpf::storeResource({ts2::types::kObjectMap, 0xFFFFFFFF, 1, 0}, ts2::objm::writeMapRecord(map)),
        ts2::dbpf::storeResource({ts2::types::kObjectTypeTable, 0xFFFFFFFF, 0, 0}, ts2::objt::write(types)),
        ts2::dbpf::storeResource({personType, 0xFFFFFFFF, static_cast<std::uint32_t>(parentId), 0},
                                 ts2::xobj::write(parent, ts2::xobj::RecordKind::Person)),
    };
    package.dataOrder = {0, 1, 2};
    // The parent's scene record, posed and dressed as its own body is.
    ts2::cobject::Record parentScene;
    parentScene.chain = ts2::cobject::Chain::Person;
    parentScene.object.joints.push_back({"root_trans", {}});
    parentScene.object.materials.push_back({"-1681979", 10, {{"hair", "amhairbald_skin_s2"}}});
    parentScene.animatable.settings = {0x759, 0xA9, 0x7FFFFF00, 0x7FFFFF00, 0, 1, 2};
    package.resources.push_back(ts2::dbpf::storeResource({ts2::types::kSceneObject, 0xFFFFFFFF, static_cast<std::uint32_t>(parentId), 0},
                                                         ts2::cobject::writeRecord(parentScene)));
    package.dataOrder.push_back(3);
    package.resources.push_back(ts2::dbpf::storeResource({ts2::lotrecords::kSgSystemType, 0xFFFFFFFF, 0, 0},
                                                         ts2::lotrecords::writeSgSystem({{100000, 0x1800, 1}, {}})));
    package.dataOrder.push_back(4);
    newborn.lastClip = ts2::sim::SimObject::LastClip{world.clockMs() - 40, world.clockMs() - 157, {}};
    ts2::sim::TypeOwners owners;
    ts2::objt::Entry babyType;
    babyType.guid = 0x52525252;
    babyType.index = 41;
    babyType.kind = ts2::objt::kPersonKind;
    babyType.name = "Star";
    babyType.unknown[8] = 4;  // the installed packs give a Sim four
    owners.newTypes.push_back(babyType);
    newborn.semiAttributes[3] = 9;
    owners.writtenNewSims = {*babyId};
    const std::array<std::int16_t, ts2::simi::kGlobalCount> globals{};
    const ts2::sim::LotSaveCounts counts = ts2::sim::fillLotPackage(package, world, globals, 0, owners, nullptr);
    CHECK(counts.objectsAdded == 1 && counts.objectsUnnamed == 0);
    const auto made = std::find_if(package.resources.begin(), package.resources.end(), [&](const auto& r) {
        return r.key.type == personType && r.key.instance == static_cast<std::uint32_t>(newbornId);
    });
    CHECK(made != package.resources.end());
    if (made != package.resources.end()) {
        const auto record = ts2::xobj::parse(made->compressed ? ts2::qfs::decompress(made->bytes) : made->bytes, ts2::xobj::kWrittenVersion,
                                             ts2::xobj::RecordKind::Person);
        CHECK(record.person && record.tail && record.tail->value1 == 0);
        CHECK((record.semiAttributes == std::vector<std::int16_t>{0, 0, 0, 9}));
        if (record.person) {
            const auto& s = record.person->state;
            CHECK(s.text.empty() && s.pickedIconObject == 0 && s.entries.empty() && s.queue.empty());
            CHECK(ts2::xobj::isBlank(s.interrupted) && s.interrupted.id == 0);
        }
    }
    // Its scene record places it where it stands, with no pose or materials of the parent's. Its
    // joints start with its own root at that place, as every record the game writes does.
    const auto scene = std::find_if(package.resources.begin(), package.resources.end(), [&](const auto& r) {
        return r.key.type == ts2::types::kSceneObject && r.key.instance == static_cast<std::uint32_t>(newbornId);
    });
    CHECK(scene != package.resources.end());
    if (scene != package.resources.end()) {
        const auto record = ts2::cobject::readRecord(scene->compressed ? ts2::qfs::decompress(scene->bytes) : scene->bytes);
        CHECK(record && record->chain == ts2::cobject::Chain::Person && record->object.materials.empty());
        if (record) {
            CHECK(std::bit_cast<float>(record->object.place[0]) == 21.5f && std::bit_cast<float>(record->object.place[1]) == 8.0f);
            CHECK(record->object.joints.size() == 1 && record->object.joints[0].name.ends_with("_objt") &&
                  record->object.joints[0].place == record->object.place);
            // Its first setting is the clip handle counter, past the Sims' saved one by a serial for
            // each of the lot's two Sims. The second counter stays as the lot saved it.
            CHECK(record->animatable.place == record->object.place && record->animatable.settings[0] == 0x759 + 2 &&
                  record->animatable.settings[1] == 0xA9);
            CHECK(record->animatable.settings[2] == 99960 && record->animatable.settings[3] == 99843);
            CHECK(std::bit_cast<float>(record->animatable.settings[4]) == 0.5f && record->animatable.settings[5] == 0 && record->animatable.settings[6] == 0);
        }
    }
    // It gets an empty routing aggregate, as every idle Sim has.
    const auto routing = std::find_if(package.resources.begin(), package.resources.end(), [&](const auto& r) {
        return r.key.type == 0xBC66BAEC && r.key.instance == static_cast<std::uint32_t>(newbornId);
    });
    CHECK(routing != package.resources.end());
    if (routing != package.resources.end()) {
        const auto aggregate = ts2::lotrecords::readRoutingAggregate(routing->compressed ? ts2::qfs::decompress(routing->bytes) : routing->bytes);
        CHECK(aggregate && aggregate->objects == 0 && aggregate->list.empty());
    }
}

void savingALotWritesANewbornFromAnotherSim() {
    saveANewbornFromAParentWith(8);
    saveANewbornFromAParentWith(5);
}

// Every cAnimatable and cPerson record a save writes holds the same two clip handle counters, and
// starts its joints with the object's own root, as the game's saves do. A loaded object's record that
// lacks the root gets it at the record's place.
void savingALotGivesEveryAnimatableRecordTheCountersAndARoot() {
    ts2::sim::World world;
    const std::int32_t simId = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType)).id;
    auto bookType = typed(0xC4F7A548);
    bookType.name = "Book";
    const std::int32_t bookId = world.create(kObjectGroup, bookType).id;
    ts2::objt::ObjectTypeTable types;
    ts2::objt::Entry simEntry;
    simEntry.guid = 0x51515151;
    simEntry.index = 40;
    simEntry.kind = ts2::objt::kPersonKind;
    ts2::objt::Entry bookEntry;
    bookEntry.guid = 0xC4F7A548;
    bookEntry.index = 41;
    bookEntry.kind = 4;
    types.entries = {simEntry, bookEntry};
    ts2::objm::MapRecord map;
    map.objects = {{simId, 40}, {bookId, 41}};
    map.waits.assign(4, 0);
    ts2::cobject::Record simScene;
    simScene.chain = ts2::cobject::Chain::Person;
    simScene.animatable.settings = {0x759, 0xA9, 0x7FFFFF00, 0x7FFFFF00, 0, 1, 2};
    const auto word = [](float v) { return std::bit_cast<ts2::cobject::Word>(v); };
    ts2::cobject::Record bookScene;
    bookScene.chain = ts2::cobject::Chain::Animatable;
    bookScene.object.place = {word(3.5f), word(4.5f), 0, 0, 0, 0, word(1.0f)};
    bookScene.animatable.settings = {0x700, 0x90, 0x7FFFFF00, 0x7FFFFF00, 0, 0, 0};
    ts2::dbpf::PackageImage package;
    package.resources = {
        ts2::dbpf::storeResource({ts2::types::kObjectMap, 0xFFFFFFFF, 1, 0}, ts2::objm::writeMapRecord(map)),
        ts2::dbpf::storeResource({ts2::types::kObjectTypeTable, 0xFFFFFFFF, 0, 0}, ts2::objt::write(types)),
        ts2::dbpf::storeResource({ts2::types::kSceneObject, 0xFFFFFFFF, static_cast<std::uint32_t>(simId), 0}, ts2::cobject::writeRecord(simScene)),
        ts2::dbpf::storeResource({ts2::types::kSceneObject, 0xFFFFFFFF, static_cast<std::uint32_t>(bookId), 0},
                                 ts2::cobject::writeRecord(bookScene)),
    };
    package.dataOrder = {0, 1, 2, 3};
    const std::array<std::int16_t, ts2::simi::kGlobalCount> globals{};
    ts2::sim::fillLotPackage(package, world, globals, 0, ts2::sim::TypeOwners{}, nullptr);
    const auto sceneOf = [&](std::int32_t id) -> std::optional<ts2::cobject::Record> {
        for (const auto& r : package.resources) {
            if (r.key.type == ts2::types::kSceneObject && r.key.instance == static_cast<std::uint32_t>(id)) {
                return ts2::cobject::readRecord(r.compressed ? ts2::qfs::decompress(r.bytes) : r.bytes);
            }
        }
        return std::nullopt;
    };
    const auto sim = sceneOf(simId);
    const auto book = sceneOf(bookId);
    CHECK(sim && book);
    if (sim && book) {
        CHECK(sim->animatable.settings[0] == 0x759 + 1 && sim->animatable.settings[1] == 0xA9);
        CHECK(book->animatable.settings[0] == 0x759 + 1 && book->animatable.settings[1] == 0xA9);
        CHECK(book->object.joints.size() == 1 && book->object.joints[0].name == "Book_objt" &&
              book->object.joints[0].place == bookScene.object.place);
    }
}

// A new object of a type the lot's table does not hold gets its type added at the end of the table
// and the record the game writes for an object just made, with the object's state over it.
void savingALotAddsNewTypes() {
    ts2::objt::ObjectTypeTable types;
    ts2::objt::Entry entry;
    entry.guid = 0x1000;
    entry.index = 40;
    types.entries.push_back(entry);
    ts2::sim::World world;
    const std::int32_t wasId = world.create(kObjectGroup, typed(0x1000)).id;
    ts2::sim::SimObject& made = world.create(kObjectGroup, typed(0x5000));
    made.data[0x20] = 44;
    const std::int32_t madeId = made.id;

    ts2::xobj::SavedObject record;
    record.version = ts2::xobj::kWrittenVersion;
    record.attributes.assign(8, 0);
    record.tail.emplace();
    record.tail->relationshipVersion = 3;
    ts2::objm::MapRecord map;
    map.objects = {{wasId, 40}};
    map.waits.assign(4, 0);
    ts2::dbpf::PackageImage package;
    package.resources = {
        ts2::dbpf::storeResource({ts2::types::kObjectMap, 0xFFFFFFFF, 1, 0}, ts2::objm::writeMapRecord(map)),
        ts2::dbpf::storeResource({ts2::types::kObjectTypeTable, 0xFFFFFFFF, 0, 0}, ts2::objt::write(types)),
        ts2::dbpf::storeResource({ts2::types::kSavedObject, 0xFFFFFFFF, static_cast<std::uint32_t>(wasId), 0},
                                 ts2::xobj::write(record, ts2::xobj::RecordKind::Object)),
    };
    package.dataOrder = {0, 1, 2};
    ts2::sim::TypeOwners owners;
    ts2::objt::Entry added;
    added.guid = 0x5000;
    added.index = 41;
    added.kind = 4;
    added.name = "*Disc";
    added.unknown[8] = 3;  // three semi-global attributes
    owners.newTypes.push_back(added);
    const std::array<std::int16_t, ts2::simi::kGlobalCount> globals{};
    const ts2::sim::LotSaveCounts counts = ts2::sim::fillLotPackage(package, world, globals, 0, owners, nullptr);
    CHECK(counts.typesAdded == 1 && counts.typeTable == 1 && counts.objectsAdded == 1 && counts.objectsFresh == 1);
    const auto body = [](const ts2::dbpf::StoredResource& resource) {
        return resource.compressed ? ts2::qfs::decompress(resource.bytes) : resource.bytes;
    };
    const auto table = ts2::objt::parse(body(package.resources[1]));
    CHECK(table.entries.size() == 2 && table.entries[1].guid == 0x5000 && table.entries[1].index == 41 &&
          table.entries[1].name == "*Disc");
    const auto written = ts2::objm::readMapRecord(body(package.resources[0]));
    CHECK(written && written->objects.size() == 2 && written->objects[0].first == madeId && written->objects[0].second == 41);
    // The new object's wait entry carries run flag 1, as the game's own new objects do, or the game
    // never runs its script after a load.
    CHECK(written && written->waits.size() >= static_cast<std::size_t>(madeId) && (written->waits[madeId - 1] & 0x10000) != 0 &&
          (written->waits[madeId - 1] & 0xFFFF) == 0xFFFF);
    CHECK(package.resources.size() == 5 && package.resources[3].key.instance == static_cast<std::uint32_t>(madeId));
    const auto fresh = ts2::xobj::parse(body(package.resources[3]), ts2::xobj::kWrittenVersion, ts2::xobj::RecordKind::Object);
    CHECK(fresh.header.value2 == 1 && fresh.header.value4 == -1 && fresh.attributes.size() == 8 &&
          fresh.semiAttributes.size() == 3);
    CHECK(fresh.tail && fresh.tail->relationshipVersion == 3 && fresh.tail->slots.marker == -101 && fresh.data[0x20] == 44);
}

namespace {

// An object's record as the lots the game ships save it (version 0xAD): no header value after the
// level's, a token without its three newer values, 0x58 data values and an empty tail.
std::vector<std::uint8_t> shippedObjectRecord(std::int16_t id, std::int16_t washValue) {
    std::vector<std::uint8_t> d(64, 0);
    const auto put = [&d](std::uint32_t v, int size) {
        for (int i = 0; i < size; ++i) d.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
    };
    for (int i = 0; i < 6; ++i) put(0, 4);  // reserved and location
    put(0, 4);                              // level
    put(1, 2);
    put(0, 4);
    put(0xFFFFFFFF, 4);
    put(0, 2);
    put(3, 2);  // three attributes
    for (int i = 0; i < 3; ++i) put(0, 2);
    put(0, 2);  // no semi-global attributes
    for (int i = 0; i < 8; ++i) put(0, 2);
    for (int i = 0; i < 0x58; ++i) {
        put(static_cast<std::uint16_t>(i == 0x0B ? id : i == 0x39 ? washValue : i == 0x20 ? 5 : 0), 2);
    }
    for (int i = 0; i < 8; ++i) put(0, 2);  // token source
    put(0x1000, 4);                          // token guid
    put(0, 2);
    put(0, 4);  // token properties
    put(0, 2);  // arrays
    put(0, 2);  // iterators
    put(0, 4);
    put(0, 2);  // strings
    put(0, 2);
    put(0, 4);  // stack frames
    put(0, 4);
    put(3, 4);  // relationships, none
    put(0, 4);
    put(0, 2);  // slots
    put(0, 2);  // effects
    put(0, 2);  // materials
    put(0, 4);  // timers
    return d;
}

} // namespace

// A record of the shipped version reads as the game reads it, with the wash clothes value set to
// 255 whatever was saved, and moves to the version the game writes.
void shippedObjectRecordsUpgrade() {
    const auto bytes = shippedObjectRecord(9, 7);
    const auto read = ts2::xobj::parse(bytes, ts2::xobj::kShippedVersion, ts2::xobj::RecordKind::Object);
    CHECK(read.data[0x0B] == 9 && read.data[0x20] == 5 && read.data[0x39] == 255);
    CHECK(read.attributes.size() == 3 && read.tail && read.tail->token.guid == 0x1000);
    const auto moved = ts2::xobj::upgraded(read);
    CHECK(moved && moved->version == ts2::xobj::kWrittenVersion);
    if (moved) {
        const auto written = ts2::xobj::write(*moved, ts2::xobj::RecordKind::Object);
        const auto again = ts2::xobj::parse(written, ts2::xobj::kWrittenVersion, ts2::xobj::RecordKind::Object);
        CHECK(again.data == read.data && again.attributes == read.attributes);
        CHECK(ts2::xobj::write(again, ts2::xobj::RecordKind::Object) == written);
    }
    // Any older version whose whole record is read is upgraded, but not the version the game writes.
    auto other = read;
    other.version = 0xD2;
    CHECK(ts2::xobj::upgraded(other) && ts2::xobj::upgraded(other)->version == ts2::xobj::kWrittenVersion);
    other.version = ts2::xobj::kWrittenVersion;
    CHECK(!ts2::xobj::upgraded(other));

    ts2::xobj::SavedObject sim = read;
    sim.person.emplace();
    sim.person->version = 2;
    sim.person->personData.assign(ts2::xobj::personDataCountForVersion(ts2::xobj::kShippedVersion), 4);
    const auto movedSim = ts2::xobj::upgraded(sim);
    CHECK(movedSim && movedSim->person->personData.size() == ts2::xobj::kPersonDataCount);
    CHECK(movedSim && movedSim->person->personData[0xA9] == 4 && movedSim->person->personData[0xAA] == 0);
}

// Saving a lot the game has never saved writes its objects and object map at the version the game
// writes. Its subscriptions come from the running lot, and only for objects the map lists. A
// listed object whose record cannot be moved stops the save.
void savingAShippedLotUpgradesIt() {
    ts2::objt::ObjectTypeTable types;
    ts2::objt::Entry entry;
    entry.guid = 0x1000;
    entry.index = 40;
    types.entries.push_back(entry);
    ts2::sim::World world;
    ts2::sim::SimObject& running = world.create(kObjectGroup, typed(0x1000));
    running.data[0x20] = 77;
    const std::int16_t id = running.id;
    const std::int16_t unsaved = world.create(kObjectGroup, typed(0x2000)).id;  // a type the table lacks
    world.messageSubscriptions().subscribe(0xAA, id, "CT - Listen");
    world.messageSubscriptions().subscribe(0xAA, unsaved, "CT - Other");
    world.messageSubscriptions().subscribe(0xBB, unsaved, "CT - Other");

    ts2::objm::MapRecord map;
    map.objects = {{id, 40}};
    map.waits.assign(4, 0);
    auto shippedMap = ts2::objm::writeMapRecord(map);
    shippedMap[68] = static_cast<std::uint8_t>(ts2::objm::kShippedVersion);
    shippedMap.resize(shippedMap.size() - 4);  // the shipped version ends before the subscriptions
    const auto loadedMap = ts2::objm::readMapRecord(shippedMap);
    CHECK(loadedMap && loadedMap->upgraded);

    const auto build = [&](std::vector<std::uint8_t> object) {
        ts2::dbpf::PackageImage package;
        package.resources = {
            ts2::dbpf::storeResource({ts2::types::kObjectMap, 0xFFFFFFFF, 1, 0}, shippedMap),
            ts2::dbpf::storeResource({ts2::types::kObjectTypeTable, 0xFFFFFFFF, 0, 0}, ts2::objt::write(types)),
            ts2::dbpf::storeResource({ts2::types::kSavedObject, 0xFFFFFFFF, static_cast<std::uint32_t>(id), 0},
                                     std::move(object)),
        };
        package.dataOrder = {0, 1, 2};
        return package;
    };
    const auto body = [](const ts2::dbpf::StoredResource& resource) {
        return resource.compressed ? ts2::qfs::decompress(resource.bytes) : resource.bytes;
    };
    const std::array<std::int16_t, ts2::simi::kGlobalCount> globals{};
    auto package = build(shippedObjectRecord(id, 0));
    const ts2::sim::LotSaveCounts counts = ts2::sim::fillLotPackage(package, world, globals, 0, {}, nullptr);
    CHECK(counts.objectMap == 1 && counts.objects == 1);
    const auto written = ts2::objm::readMapRecord(body(package.resources[0]));
    CHECK(written && !written->upgraded && written->objects.size() == 1 && written->waitsWithObject == 1);
    CHECK(written && written->subscriptions.size() == 1 && written->subscriptions[0].message == 0xAA &&
          written->subscriptions[0].subscribers.size() == 1 && written->subscriptions[0].subscribers[0].object == id);
    const auto object = ts2::xobj::parse(body(package.resources[2]), ts2::xobj::kWrittenVersion,
                                         ts2::xobj::RecordKind::Object);
    CHECK(object.data[0x20] == 77);  // the running object's state

    auto broken = shippedObjectRecord(id, 0);
    broken.resize(broken.size() - 10);
    auto cut = build(std::move(broken));
    bool refused = false;
    try {
        ts2::sim::fillLotPackage(cut, world, globals, 0, {}, nullptr);
    } catch (const std::exception&) {
        refused = true;
    }
    CHECK(refused);
}

// Saving a lot puts the records built from the running lot back into its package and writes every
// other resource as the lot was loaded with it.
void savingALotKeepsWhatItDoesNotFill() {
    ts2::objt::ObjectTypeTable types;
    ts2::objt::Entry entry;
    entry.guid = 0x1000;
    entry.index = 40;
    types.entries.push_back(entry);
    ts2::sim::World world;
    const std::int32_t id = world.create(kObjectGroup, typed(0x1000)).id;

    ts2::simi::Record simulator;
    simulator.globals[7] = 11;
    // Its six blocks are version 2, as in every record the game writes.
    for (std::size_t b = 0; b < 6; ++b) {
        simulator.rest[20 + b * 44] = 2;
    }
    ts2::objm::MapRecord map;
    map.objects = {{id, 40}};
    map.waits.assign(4, 0);
    const std::vector<std::uint8_t> other{1, 2, 3, 4, 5};

    ts2::dbpf::PackageImage package;
    package.resources = {
        ts2::dbpf::storeResource({ts2::simi::kType, 0xFFFFFFFF, 0, 0}, ts2::simi::writeRecord(simulator)),
        ts2::dbpf::storeResource({ts2::types::kObjectMap, 0xFFFFFFFF, 1, 0}, ts2::objm::writeMapRecord(map)),
        ts2::dbpf::storeResource({ts2::types::kObjectTypeTable, 0xFFFFFFFF, 0, 0}, ts2::objt::write(types)),
        ts2::dbpf::storeResource({ts2::types::kSavedObject, 0xFFFFFFFF, 2, 0}, other),
    };
    std::array<std::int16_t, ts2::simi::kGlobalCount> globals{};
    globals[7] = 25;
    const ts2::sim::LotSaveCounts counts = ts2::sim::fillLotPackage(package, world, globals, 0x1234, {}, nullptr);
    CHECK(counts.simulator == 1 && counts.objectMap == 1 && counts.camera == 0 && counts.keptAsLoaded == 2);

    const auto body = [](const ts2::dbpf::StoredResource& resource) {
        return resource.compressed ? ts2::qfs::decompress(resource.bytes) : resource.bytes;
    };
    const auto written = ts2::simi::readRecord(body(package.resources[0]));
    CHECK(written && written->globals[7] == 25 && written->tickRandomState == 0x1234);
    const auto writtenMap = ts2::objm::readMapRecord(body(package.resources[1]));
    CHECK(writtenMap && writtenMap->objects.size() == 1 && writtenMap->objects[0].first == id);
    // A resource the save does not fill keeps the bytes it was read with.
    CHECK(package.resources[3].bytes == other);
}

void savesWriteTheFreeCamera() {
    namespace saved = ts2::savedcamera;
    ts2::sim::World world;
    const std::array<std::int16_t, ts2::simi::kGlobalCount> globals{};
    const std::uint32_t instance = saved::instanceOf(saved::kFreeCameraName);
    CHECK(instance == 0x5129);
    const auto record = [&](const ts2::dbpf::PackageImage& package) -> std::optional<saved::Record> {
        for (const auto& r : package.resources) {
            if (r.key.type == saved::kType && r.key.instance == instance) {
                return saved::readRecord(ts2::sim::lot_save_detail::bodyOf(r));
            }
        }
        return std::nullopt;
    };
    saved::FreeState state;
    state.position = {1, 2, 3};
    ts2::sim::LotCameraView view;

    ts2::dbpf::PackageImage bare;
    ts2::sim::fillLotPackage(bare, world, globals, 0, {}, &view);
    CHECK(!record(bare));

    saved::Record loaded;
    loaded.kind = saved::kFreeKind;
    loaded.free[0] = loaded.free[2] = saved::freeView(state);
    ts2::dbpf::PackageImage package;
    package.resources = {ts2::dbpf::storeResource({saved::kType, 0xFFFFFFFF, instance, 0}, saved::writeRecord(loaded))};
    package.dataOrder = {0};
    const std::vector<std::uint8_t> bytes = package.resources[0].bytes;
    ts2::sim::fillLotPackage(package, world, globals, 0, {}, &view);
    CHECK(package.resources[0].bytes == bytes);
    view.state.storey = 1;
    view.state.wallMode = 2;
    CHECK(ts2::sim::fillLotPackage(package, world, globals, 0, {}, &view).camera == 1);
    const auto shown = record(package);
    CHECK(shown && shown->free[0]->storey == 1 && shown->free[0]->wallMode == 2 && shown->free[0]->position == loaded.free[0]->position);
    CHECK(shown && shown->free[2]->storey == -1);

    state.position = {4, 5, 6};
    view.free[0] = view.free[1] = saved::freeView(state);
    CHECK(ts2::sim::fillLotPackage(package, world, globals, 0, {}, &view).camera == 1);
    const auto written = record(package);
    CHECK(written && written->free[0]->position == view.free[0]->position && written->free[1]);
    CHECK(written && written->free[2] && written->free[2]->position == loaded.free[2]->position && !written->free[3]);

    CHECK(ts2::sim::fillLotPackage(bare, world, globals, 0, {}, &view).camera == 1);
    const auto added = record(bare);
    CHECK(added && added->kind == saved::kFreeKind && added->free[1] && !added->free[2]);
    CHECK(bare.dataOrder.size() == bare.resources.size());
}

void savesWriteHowTheLotIsLeft() {
    using namespace ts2::lotrecords;
    ts2::dbpf::PackageImage package;
    const auto record = [&] { return readViewRecord(ts2::sim::lot_save_detail::bodyOf(package.resources.at(0))); };
    const ViewRecord first{true, 1, 3}, second{false, -1, 0};
    ts2::sim::putViewRecord(package, first);
    CHECK(package.resources.size() == 1 && package.dataOrder.size() == 1 && record() == first);
    CHECK((package.resources[0].key == ts2::dbpf::ResourceKey{kViewRecordType, 0xFFFFFFFF, 2, 0}));
    ts2::sim::putViewRecord(package, second);
    CHECK(package.resources.size() == 1 && package.dataOrder.size() == 1 && record() == second);
}

void savesWriteTheNeighborhoodCamera() {
    namespace saved = ts2::savedcamera;
    ts2::camera::Config rig;
    rig.name = "Neighborhood";
    rig.levels = {{800, 45, 1, 2000, 30, 30}, {400, 45, 1, 2000, 30, 30}};
    saved::ViewState state;
    state.target = {10, 20, 30};
    state.distance = state.zoomingTo = 400;
    state.yaw = 1.5f;
    state.pitchBlend = 0.5f;
    ts2::dbpf::PackageImage hood;
    const auto bytes = [&] { return ts2::sim::lot_save_detail::bodyOf(hood.resources.at(0)); };
    CHECK(ts2::sim::putNeighborhoodCamera(hood, rig, state));
    CHECK(hood.resources.size() == 1 && hood.dataOrder.size() == 1 && hood.resources[0].key.instance == 0x262A);
    const auto shown = ts2::nhood::parseSavedCamera(bytes());
    CHECK(shown && shown->distance == 400 && shown->yaw == 1.5f && shown->pitchBlend == 0.5f && shown->target[1] == 20);
    CHECK(!ts2::sim::putNeighborhoodCamera(hood, rig, state));

    auto record = *saved::readRecord(bytes());
    record.orbit[3] = record.orbit[0];
    hood.resources[0] = ts2::dbpf::storeResource(hood.resources[0].key, saved::writeRecord(record));
    state.distance = state.zoomingTo = 800;
    CHECK(ts2::sim::putNeighborhoodCamera(hood, rig, state));
    const auto after = saved::readRecord(bytes());
    CHECK(after && after->orbit[3] && after->orbit[3]->distance == record.orbit[3]->distance);
    CHECK(after && after->orbit[0]->distance == std::bit_cast<std::uint32_t>(800.0f) && after->orbit[0]->zoomStep == 0);

    const std::vector<std::uint8_t> broken(20, 0);
    hood.resources[0] = ts2::dbpf::storeResource(hood.resources[0].key, broken);
    CHECK(!ts2::sim::putNeighborhoodCamera(hood, rig, state) && bytes() == broken);
}

// Runs `frames` frames of `frameMs` real ms each, whose ticks take no real time.
int runFrames(ts2::sim::TickPacer& pacer, bool ultra, int frames, std::int64_t frameMs, std::int64_t& watch) {
    int ticks = 0;
    for (int i = 0; i < frames; ++i) {
        watch += frameMs;
        ticks += pacer.frame(ultra, [] {}, [&] { return watch; }, [] { return 0.0; });
    }
    return ticks;
}

void ticksKeepUpWithTheSpeedClock() {
    std::int64_t watch = 0;
    ts2::sim::TickPacer normal;
    const int atNormal = runFrames(normal, false, 100, 42, watch);
    CHECK(atNormal >= 97 && atNormal <= 101);  // 4200 clock ms, a tick each 42
    // At ultra speed 60 frames a second move the clock 200 ms a frame, not 336.
    ts2::sim::TickPacer ultra;
    ultra.setSpeed(21);
    watch = 0;
    const int atUltra = runFrames(ultra, true, 100, 16, watch);
    CHECK(atUltra >= 470 && atUltra <= 482);
    // Each frame's ticks run up to three ticks past the clock, as whether one runs is decided from
    // what was owed before the last ran.
    CHECK(ultra.owedMs() > -3 * ts2::sim::TickPacer::kTickMs && ultra.owedMs() < ts2::sim::TickPacer::kTickMs);
    ultra.setSpeed(1);
    CHECK(ultra.owedMs() == 0);
    // A slow frame's ticks stop after 250 real ms.
    ts2::sim::TickPacer slow;
    slow.setSpeed(21);
    int ran = 0;
    double taken = 0;
    for (int i = 0; i < 20; ++i) {
        watch += 200;
        ran = slow.frame(true, [&] { taken += 100; }, [&] { return watch; }, [&] { return taken; });
        taken = 0;
    }
    CHECK(ran == 3);
}

void simulatorIdsCountUpAndSkipZero() {
    std::array<std::int16_t, 256> globals{};
    CHECK(ts2::sim::nextSimulatorId(globals) == 1 && ts2::sim::nextSimulatorId(globals) == 2 && globals[0x24] == 3);
    globals[0x24] = -28498;  // as saved: the counter goes negative past 0x7FFF
    CHECK(ts2::sim::nextSimulatorId(globals) == 0x90AE && globals[0x24] == -28497);
    globals[0x24] = -1;
    CHECK(ts2::sim::nextSimulatorId(globals) == 0xFFFF && globals[0x24] == 0 && ts2::sim::nextSimulatorId(globals) == 1);
}

void simulatorRecordTakesTheSimulationsGlobalsAndTickState() {
    ts2::simi::Record loaded;
    loaded.globals[0] = 8;
    loaded.globals[0x2B] = 1;
    loaded.tickRandomState = 1;
    loaded.otherRandomState = 7;
    loaded.rest[3] = 9;
    std::array<std::int16_t, 256> globals{};
    globals[0] = 9;
    globals[0x3B] = 5;
    globals[0x3C] = 6;  // past the 60 the record saves
    const ts2::simi::Record saved = ts2::sim::simulatorRecord(loaded, globals, 0x1234, 8100);
    CHECK(saved.globals[0] == 9 && saved.globals[0x2B] == 0 && saved.globals[0x3B] == 5 && saved.tickRandomState == 0x1234);
    CHECK(saved.otherRandomState == 7 && saved.rest[3] == 9);
    CHECK(ts2::simi::parse(ts2::simi::writeRecord(saved)).ticks == 8100);
    const ts2::simi::Record valued = ts2::sim::simulatorRecord(loaded, globals, 0x1234, 8100, ts2::sim::LotValueParts{6800, 34608, 19028, 28944});
    const auto parts = ts2::simi::readLotValue(ts2::simi::writeRecord(valued));
    CHECK(parts && parts->first == 6800 && parts->second == 34608 && parts->third == 19028 && parts->fourth == 28944 && valued.rest[3] == 9);
    ts2::simi::Budget budget;
    budget.add(4, 25);
    const ts2::simi::Record budgeted = ts2::sim::simulatorRecord(loaded, globals, 0x1234, 8100, std::nullopt, budget);
    CHECK(ts2::simi::budgetOf(budgeted) == budget && budgeted.rest[3] == 9);
}

// The object map a save writes: objects that are gone drop out, objects the record already lists
// keep their place, new ones go in front with the newest first, and the wait table holds the ticks
// a sleeping script still waits, 0 for an id with no object. A new object carries run flag 1.
// Households arranged for their family picture as the game arranges them at a save: Green, the
// Smiths and the Ottomases.
void familyPictureArrangesHouseholdsAsTheGame() {
    using ts2::famt::TieType;
    using Sim = ts2::sim::FamilyPictureSim;
    std::map<std::pair<int, int>, std::vector<std::int16_t>> ties;
    std::map<std::pair<int, int>, std::vector<std::int32_t>> relationships;
    ts2::sim::FamilyPictureFacts facts;
    facts.ties = [&](std::int16_t id, TieType type) {
        const auto it = ties.find({int{id}, static_cast<int>(type)});
        return it != ties.end() ? it->second : std::vector<std::int16_t>{};
    };
    facts.relationship = [&](std::int16_t from, std::int16_t to) -> std::optional<std::vector<std::int32_t>> {
        const auto it = relationships.find({int{from}, int{to}});
        return it != relationships.end() ? std::optional(it->second) : std::nullopt;
    };
    const auto marry = [&](int a, int b) {
        ties[{a, static_cast<int>(TieType::Spouse)}] = {static_cast<std::int16_t>(b)};
        ties[{b, static_cast<int>(TieType::Spouse)}] = {static_cast<std::int16_t>(a)};
        relationships[{a, b}] = {80, 2, 80};  // in love: variable 1 bit 1
        relationships[{b, a}] = {80, 2, 80};
    };
    const auto placeOf = [](const ts2::sim::FamilyPicture& p, std::int16_t id) {
        const auto it = std::find_if(p.sims.begin(), p.sims.end(), [&](const auto& s) { return s.id == id; });
        return it != p.sims.end() ? std::format("{} {}", it->slot, it->animation) : std::string("left out");
    };

    const auto green = ts2::sim::arrangeFamilyPicture({Sim{0x18, 0x7518EF1F, 0, 19, 0}, Sim{0x3E, 0x352C9AC9, 0, 19, 1}}, facts);
    CHECK(green.unknown.empty() && green.camera == "A");
    CHECK(placeOf(green, 0x18) == "2 a-solo-male-portraitPose-slot02_anim");
    CHECK(placeOf(green, 0x3E) == "3 a-solo-female-portraitPose-slot03_anim");

    // Pascal is an elder by age, and still Jenny's partner: only the first of a couple is aged 19 to 50.
    marry(0x64, 0x65);
    const auto smiths = ts2::sim::arrangeFamilyPicture(
        {Sim{0x64, 0xAD468F3C, 0, 51, 0}, Sim{0x65, 0x4D469184, 0, 19, 1}, Sim{0x66, 0x6D469423, 0, 16, 0}, Sim{0x68, 0xAD4696BB, 0, 3, 1}}, facts);
    CHECK(smiths.unknown.empty() && smiths.camera == "F");
    CHECK(placeOf(smiths, 0x65) == "2 a2a-couple-simA-portraitPose-kissCheek_anim");
    CHECK(placeOf(smiths, 0x64) == "3 a2a-couple-simB-portraitPose-kissCheek_anim");
    CHECK(placeOf(smiths, 0x66) == "1 a-solo-male-portraitPose-slot01_anim");
    CHECK(placeOf(smiths, 0x68) == "7 c-solo-portraitPose-handsInAir_anim");

    // The elder holds the toddler, as the couple already stands together.
    marry(0x5FA, 0x601);
    ties[{0x603, static_cast<int>(TieType::Child)}] = {0x5FA};
    ties[{0x5FA, static_cast<int>(TieType::Child)}] = {0x5F9, 0x5FC, 0x602};
    const auto ottomas = ts2::sim::arrangeFamilyPicture({Sim{0x5F9, 0x37E917CC, 0, 2, 1}, Sim{0x5FA, 0x57E917CC, 0, 19, 0},
                                                         Sim{0x5FC, 0x97E917CC, 0, 16, 0}, Sim{0x601, 0x37E917CD, 0, 19, 1},
                                                         Sim{0x602, 0x57E917CD, 0, 3, 1}, Sim{0x603, 0x77E917CD, 0, 51, 1}},
                                                        facts);
    CHECK(ottomas.unknown.empty() && ottomas.camera == "F");
    CHECK(placeOf(ottomas, 0x5FA) == "2 a2a-couple-simA-portraitPose-kissCheek_anim");
    CHECK(placeOf(ottomas, 0x601) == "3 a2a-couple-simB-portraitPose-kissCheek_anim");
    CHECK(placeOf(ottomas, 0x603) == "1 a2p-portraitPose-holdInArms_anim");
    CHECK(placeOf(ottomas, 0x5F9) == "1 p2a-portraitPose-holdInArms_anim");
    CHECK(placeOf(ottomas, 0x5FC) == "4 a-solo-male-portraitPose-slot04_anim");
    CHECK(placeOf(ottomas, 0x602) == "7 c-solo-portraitPose-slot07_anim");

    // A partner out of love stands alone and disgruntled, the other alone beside.
    relationships[{0x65, 0x64}] = {80, 0, 80};
    const auto sulking = ts2::sim::arrangeFamilyPicture({Sim{0x64, 0xAD468F3C, 0, 51, 0}, Sim{0x65, 0x4D469184, 0, 19, 1}}, facts);
    CHECK(placeOf(sulking, 0x65) == "2 a-solo-portraitPoseDisgruntled-slot02_anim");
    CHECK(placeOf(sulking, 0x64) == "3 a-solo-male-portraitPose-slot03_anim");

    // Pets alone take camera H, pets with a Sim camera D, each in the pets' slots.
    const auto dogs = ts2::sim::arrangeFamilyPicture({Sim{0x144, 0x181D9723, 1, 19, 0}, Sim{0x146, 0x581D9723, 1, 19, 0}}, facts);
    CHECK(dogs.unknown.empty() && dogs.camera == "H");
    CHECK(placeOf(dogs, 0x144) == "7 d-solo-portraitPose-slot07_anim");
    CHECK(placeOf(dogs, 0x146) == "6 d-solo-portraitPose-slot06_anim");
    const auto manAndDog = ts2::sim::arrangeFamilyPicture({Sim{0x143, 0xF81D9722, 0, 19, 0}, Sim{0x145, 0x381D9723, 2, 19, 0}}, facts);
    CHECK(manAndDog.unknown.empty() && manAndDog.camera == "D");
    CHECK(placeOf(manAndDog, 0x143) == "2 a-solo-male-portraitPose-slot02_anim");
    CHECK(placeOf(manAndDog, 0x145) == "7 l-solo-portraitPose-slot07_anim");

    // Households needing a rule not known yet get no picture.
    CHECK(!ts2::sim::arrangeFamilyPicture({}, facts).unknown.empty());
}

void objectMapRecordFollowsTheLotsObjects() {
    ts2::objt::ObjectTypeTable types;
    for (std::uint16_t i = 0; i < 3; ++i) {
        ts2::objt::Entry entry;
        entry.guid = 0x1000u + i;
        entry.index = static_cast<std::uint16_t>(40 + i);
        types.entries.push_back(entry);
    }
    ts2::sim::World world;
    ts2::sim::SimObject& kept = world.create(kObjectGroup, typed(0x1000));
    ts2::sim::SimObject& gone = world.create(kObjectGroup, typed(0x1001));
    ts2::sim::SimObject& sleeper = world.create(kObjectGroup, typed(0x1002));
    sleeper.thread.sleepTicks = 4;
    const std::int32_t keptId = kept.id, goneId = gone.id, sleeperId = sleeper.id;
    ts2::objm::MapRecord loaded;
    loaded.objects = {{goneId, 41}, {keptId, 40}};
    loaded.waits.assign(8, 0);
    loaded.waits[static_cast<std::size_t>(goneId) - 1] = 0x0009FFFE;
    loaded.waits[static_cast<std::size_t>(keptId) - 1] = 0x0002FFFE;  // kept, since it isn't sleeping
    loaded.buildBuyBlockers = {goneId};
    loaded.subscriptions = {{0xAA, {{goneId, "CT - Old"}}}};
    world.messageSubscriptions().subscribe(0xAA, kept.id, "CT - Listen");
    world.messageSubscriptions().subscribe(0xBB, gone.id, "CT - Old");
    world.blockBuildBuy(kept.id);
    world.remove(gone);
    world.purge();
    const ts2::objm::MapRecord saved = ts2::sim::objectMapRecord(loaded, types, world);
    CHECK((saved.objects == std::vector<std::pair<std::int32_t, std::int32_t>>{{sleeperId, 42}, {keptId, 40}}));
    CHECK(saved.waits[static_cast<std::size_t>(goneId) - 1] == 0);
    CHECK(saved.waits[static_cast<std::size_t>(keptId) - 1] == 0x0002FFFE);
    CHECK(saved.waits[static_cast<std::size_t>(sleeperId) - 1] == 0x00010003);
    CHECK(saved.waitsWithObject == 2 && saved.buildBuyBlockers == std::vector<std::int32_t>{keptId});
    CHECK(saved.subscriptions.size() == 1 && saved.subscriptions[0].message == 0xAA && saved.subscriptions[0].subscribers.size() == 1);
    CHECK(saved.subscriptions[0].subscribers[0].object == keptId && saved.subscriptions[0].subscribers[0].tree == "CT - Listen");

    // The table grows to an object past its end, and an object new at a reused id starts as a new
    // object, not from the entry the gone object left.
    ts2::sim::SimObject& atGone = world.create(kObjectGroup, typed(0x1000));  // another type at the gone id
    CHECK(atGone.id == goneId);
    for (int i = 0; i < 8; ++i) {
        world.create(kObjectGroup, typed(0x1001));
    }
    const ts2::objm::MapRecord grown = ts2::sim::objectMapRecord(loaded, types, world);
    CHECK(grown.waits.size() == 11 && grown.waitsWithObject == 11);
    CHECK(grown.waits[static_cast<std::size_t>(goneId) - 1] == 0x0001FFFF);
}

void fallbackObjectsKeepTheirPlaceInTheMap() {
    ts2::objt::ObjectTypeTable types;
    for (std::uint16_t i = 0; i < 2; ++i) {
        ts2::objt::Entry entry;
        entry.guid = 0x1000u + i;
        entry.secondGuid = 0x1000;
        entry.index = static_cast<std::uint16_t>(40 + i);
        types.entries.push_back(entry);
    }
    ts2::sim::World world;
    ts2::sim::SimObject& first = world.create(kObjectGroup, typed(0x1000));
    ts2::sim::SimObject& swapped = world.create(kObjectGroup, typed(0x1000));
    ts2::sim::SimObject& last = world.create(kObjectGroup, typed(0x1000));
    ts2::objm::MapRecord loaded;
    loaded.objects = {{first.id, 40}, {swapped.id, 41}, {last.id, 40}};
    loaded.waits.assign(3, 0x0009FFFE);
    using Listed = std::vector<std::pair<std::int32_t, std::int32_t>>;
    CHECK((ts2::sim::objectMapRecord(loaded, types, world).objects == Listed{{swapped.id, 40}, {first.id, 40}, {last.id, 40}}));
    swapped.fallbackType = true;
    const auto saved = ts2::sim::objectMapRecord(loaded, types, world);
    CHECK((saved.objects == Listed{{first.id, 40}, {swapped.id, 40}, {last.id, 40}}));
    CHECK(saved.waits[static_cast<std::size_t>(swapped.id) - 1] == 0x0001FFFF && saved.waitsWithObject == 3);
    const std::unordered_set<std::int32_t> recorded{first.id, last.id};
    CHECK((ts2::sim::objectMapRecord(loaded, types, world, &recorded).objects == Listed{{first.id, 40}, {last.id, 40}}));
}

// What sits in the slots of an object the save leaves out is left out with it, down through what
// those hold, so that a load finds nothing in the slots of a missing id. A Sim whose type the lot's
// table can't name is left out with the head holder in its slot and the ball the holder holds.
void objectMapRecordLeavesOutContentsOfLeftOutObjects() {
    ts2::objt::ObjectTypeTable types;
    for (std::uint16_t i = 0; i < 2; ++i) {
        ts2::objt::Entry entry;
        entry.guid = 0x1000u + i;
        entry.index = static_cast<std::uint16_t>(40 + i);
        types.entries.push_back(entry);
    }
    ts2::sim::World world;
    ts2::sim::SimObject& chair = world.create(kObjectGroup, typed(0x1000));
    ts2::sim::SimObject& sim = world.create(kObjectGroup, typed(0x2222, ts2::sim::kPersonType));  // no type entry
    ts2::sim::SimObject& holder = world.create(kObjectGroup, typed(0x1001));
    ts2::sim::SimObject& ball = world.create(kObjectGroup, typed(0x1001));
    ts2::sim::SimObject& plate = world.create(kObjectGroup, typed(0x1001));
    holder.data[2] = sim.id;
    ball.data[2] = holder.id;
    plate.data[2] = chair.id;  // in a saved object's slot: kept
    ts2::objm::MapRecord loaded;
    loaded.objects = {{holder.id, 41}, {chair.id, 40}};
    loaded.waits.assign(8, 0);
    const ts2::objm::MapRecord saved = ts2::sim::objectMapRecord(loaded, types, world);
    CHECK((saved.objects == std::vector<std::pair<std::int32_t, std::int32_t>>{{plate.id, 41}, {chair.id, 40}}));
    CHECK(saved.waits[static_cast<std::size_t>(holder.id) - 1] == 0 && saved.waits[static_cast<std::size_t>(ball.id) - 1] == 0);
    CHECK(saved.waitsWithObject == 2);
}

// A staircase piece's scene record holds its step's height, as the game saves it, and any other
// object stands on the floor.
void staircasePieceSceneHeightIsItsStep() {
    ts2::sim::SimObject piece;
    piece.x = 14 << 16;
    piece.y = 25 << 16;
    piece.staircase = 9;
    piece.stairHeight = 3.5625f;
    const auto floor = [](std::int32_t, float, float) { return 3.9375f; };
    CHECK(std::bit_cast<float>(ts2::sim::simScenePlace(piece, floor)[2]) == 3.5625f);
    piece.staircase = -1;
    CHECK(std::bit_cast<float>(ts2::sim::simScenePlace(piece, floor)[2]) == 3.9375f);
    piece.elevation = 2.0f;
    CHECK(std::bit_cast<float>(ts2::sim::simScenePlace(piece, floor)[2]) == 5.9375f);
    piece.data[0x2A] = 0x2000;
    CHECK(std::bit_cast<float>(ts2::sim::simScenePlace(piece, floor)[2]) == 3.9375f);
}

void anObjectHungHigherIsSavedThere() {
    ts2::sim::World world;
    ts2::sim::SimObject& picture = world.create(kObjectGroup, typed(0xC4F7A548));
    picture.x = 14 << 16;
    picture.y = 25 << 16;
    picture.tile = ts2::sim::Tile{14, 25, 1};
    ts2::objt::ObjectTypeTable types;
    ts2::objt::Entry entry;
    entry.guid = 0xC4F7A548;
    entry.index = 41;
    entry.kind = 4;
    types.entries = {entry};
    ts2::objm::MapRecord map;
    map.objects = {{picture.id, 41}};
    map.waits.assign(2, 0);
    ts2::cobject::Record scene;
    scene.chain = ts2::cobject::Chain::Object;
    scene.object.place = ts2::sim::standingScenePlace(picture, 3.0f);
    ts2::sim::TypeOwners owners;
    owners.objectHeight = [](const ts2::sim::SimObject& o) { return 3.5f + o.hangHeight; };
    const auto savedHeight = [&]() -> float {
        const auto id = static_cast<std::uint32_t>(picture.id);
        ts2::dbpf::PackageImage package;
        package.resources = {
            ts2::dbpf::storeResource({ts2::types::kObjectMap, 0xFFFFFFFF, 1, 0}, ts2::objm::writeMapRecord(map)),
            ts2::dbpf::storeResource({ts2::types::kObjectTypeTable, 0xFFFFFFFF, 0, 0}, ts2::objt::write(types)),
            ts2::dbpf::storeResource({ts2::types::kSceneObject, 0xFFFFFFFF, id, 0}, ts2::cobject::writeRecord(scene)),
        };
        package.dataOrder = {0, 1, 2};
        const std::array<std::int16_t, ts2::simi::kGlobalCount> globals{};
        ts2::sim::fillLotPackage(package, world, globals, 0, owners, nullptr);
        for (const auto& r : package.resources) {
            if (r.key.type == ts2::types::kSceneObject && r.key.instance == id) {
                const auto record = ts2::cobject::readRecord(r.compressed ? ts2::qfs::decompress(r.bytes) : r.bytes);
                return record ? std::bit_cast<float>(record->object.place[2]) : -1.0f;
            }
        }
        return -1.0f;
    };
    CHECK(savedHeight() == 3.0f);
    picture.hangHeight = 0.25f;
    picture.rehung = true;
    CHECK(savedHeight() == 3.75f);
    picture.rehung = false;
    picture.x = 15 << 16;
    CHECK(savedHeight() == 3.75f);
}

// A code source with the two money tunings and the amounts each Sim adds.
class MoneyTunings : public MemoryCodeSource {
public:
    explicit MoneyTunings(bool tuned) : tuned_(tuned) {
        constexpr std::uint32_t kInheritanceController = 0x8C9BEF69, kGroup = 0x7F859641;
        addObjectType(kGroup, typed(kInheritanceController));
        addConstants(kGroup, 0x1009, {5000, 3000, 2000, 1000, 500});
        tunings_.values = {{"money for new family", 20000}, {"money per sim for college households", 500}};
    }
    const ts2::fcns::Tunings* familyTunings() override { return tuned_ ? &tunings_ : nullptr; }

private:
    bool tuned_;
    ts2::fcns::Tunings tunings_;
};

void newHouseholdsStartWithTheGamesMoney() {
    using Sim = ts2::sim::HouseholdSim;
    constexpr std::int16_t kToddler = 2, kChild = 3, kTeen = 16, kAdult = 19, kElder = 51, kDog = 1;
    MoneyTunings code(true);
    const auto funds = [&](std::vector<Sim> sims, bool college = false) { return ts2::sim::startingFunds(code, sims, college); };
    CHECK(funds({{kAdult, 0}}) == 20000);
    CHECK(funds({{kAdult, 0}, {kAdult, 0}, {kChild, 0}}) == 27000);
    CHECK(funds({{kElder, 0}, {kTeen, 0}, {kToddler, 0}, {kAdult, kDog}}) == 24500);
    CHECK(funds({{kAdult, 0}, {kAdult, 0}, {kAdult, 0}}, true) == 1500);
    CHECK(funds({{kAdult, 0}, {kAdult, kDog}}) == 20500 && funds({{kAdult, 0}, {kChild, 0}, {kElder, 3}}) == 22500);
    CHECK(funds({{kAdult, kDog}, {kElder, 3}}) == 0 && funds({{kAdult, kDog}}, true) == 0 && funds({}) == 0);
    MoneyTunings untuned(false);
    const Sim alone[] = {{kAdult, 0}};
    CHECK(ts2::sim::startingFunds(untuned, alone, false) == 20000 && ts2::sim::startingFunds(untuned, alone, true) == 2000);
}

// Create Family's checks and the message each household gets, as the game picks it.
void householdsAreCheckedBeforeTheyAreMade() {
    using ts2::sim::madeFamilyProblem;
    using Problem = ts2::sim::MadeFamilyProblem;
    using Sims = std::vector<ts2::sim::FamilySim>;
    constexpr std::uint32_t kChild = 0x02, kTeen = 0x04, kAdult = 0x08, kElder = 0x10, kYoungAdult = 0x40;
    CHECK(madeFamilyProblem(Sims{{kAdult}}, "Lee") == Problem::None);
    CHECK(madeFamilyProblem(Sims{}, "") == Problem::NoSims);
    CHECK(madeFamilyProblem(Sims{{kElder}}, "") == Problem::NoName);
    CHECK(madeFamilyProblem(Sims{{kYoungAdult}}, "Lee?") == Problem::NameLetters);
    CHECK(madeFamilyProblem(Sims{{kAdult}, {kTeen}}, "Lee") == Problem::NoParent);
    CHECK(madeFamilyProblem(Sims{{kAdult}, {kChild, true}}, "Lee") == Problem::None);
    CHECK(madeFamilyProblem(Sims{{kElder}, {kTeen, true}}, "Lee") == Problem::None);
    CHECK(madeFamilyProblem(Sims{{kElder}, {kTeen, true}}, "") == Problem::NoAdult);
    CHECK(madeFamilyProblem(Sims{{kTeen}}, "Lee") == Problem::NoAdult);
    const Sims pets{{kAdult, false, true}, {kElder, false, true}};
    CHECK(ts2::sim::onlyPets(pets) && !ts2::sim::onlyPets(Sims{}) && !ts2::sim::onlyPets(Sims{{kAdult}, {kAdult, false, true}}));
    CHECK(madeFamilyProblem(pets, "") == Problem::None && madeFamilyProblem(pets, "Lee") == Problem::None);
    CHECK(madeFamilyProblem(pets, "Lee?") == Problem::NameLetters);
    CHECK(madeFamilyProblem(Sims{{kAdult}, {kAdult, false, true}}, "") == Problem::NoName);
    CHECK(madeFamilyProblem(Sims{{kAdult}, {kAdult, false, true}}, "Lee") == Problem::None);
    CHECK(madeFamilyProblem(Sims{{kChild}, {kAdult, false, true}}, "Lee") == Problem::NoParent);
    CHECK(madeFamilyProblem(Sims{{kChild}, {kElder, false, true}}, "Lee") == Problem::NoAdult);
}

void petTraitsAndSignsFollowEachOther() {
    using ts2::sim::nearestPetSign;
    using ts2::sim::PetTrait;
    using ts2::sim::petTrait;
    using ts2::sim::withPetTrait;
    for (std::int16_t sign = 1; sign <= 12; ++sign) {
        CHECK(nearestPetSign(ts2::sim::signPetValue(sign)) == sign);
    }
    CHECK(nearestPetSign(0) == 4);
    CHECK(nearestPetSign(0x200) == 6 && nearestPetSign(0x41) == 1);
    CHECK(petTrait(0x61, 0) == PetTrait::First && petTrait(0x61, 1) == PetTrait::Middle && petTrait(0x61, 2) == PetTrait::Second);
    CHECK(petTrait(0x3, 0) == PetTrait::First && petTrait(0x61, -1) == PetTrait::Middle && petTrait(0x61, 5) == PetTrait::Middle);
    CHECK(withPetTrait(0x61, 0, PetTrait::Second) == 0x62 && withPetTrait(0x61, 0, PetTrait::Middle) == 0x60);
    CHECK(withPetTrait(0, 4, PetTrait::First) == 0x100 && withPetTrait(0, 4, PetTrait::Second) == 0x200);
    CHECK(withPetTrait(0x3, 1, PetTrait::First) == 0x5 && withPetTrait(0x61, 5, PetTrait::First) == 0x61);

    ts2::sim::MadePet pet;
    pet.sign = 4;
    pet.traits = 0x90;
    CHECK(ts2::sim::setPetSign(pet, 2) && pet.sign == 2 && pet.traits == 0x21A);
    CHECK(ts2::sim::setPetTraits(pet, 0x200) && pet.sign == 6 && pet.traits == 0x200);
    CHECK(!ts2::sim::setPetTraits(pet, 0x200) && !ts2::sim::setPetSign(pet, 6) && pet.traits == 0x200);
    CHECK(ts2::sim::setPetSign(pet, 13) && pet.sign == 1 && pet.traits == 0x61);
}

void aMadePetsAgeAndGenderReachItsLook() {
    ts2::sim::MadePet pet;
    pet.species = 3;
    pet.look.ageData = {{ts2::propset::kUintType, "age", 8, {}, {}}, {ts2::propset::kUintType, "gender", 2, {}, {}}};
    CHECK(!ts2::sim::setPetAge(pet, 3) && !ts2::sim::setPetGender(pet, 0));
    CHECK(ts2::sim::setPetAge(pet, 4) && ts2::sim::setPetGender(pet, 1));
    CHECK(pet.look.ageData[0].word == 0x10 && pet.look.ageData[1].word == 1);
    CHECK((pet.look.stages == std::set<std::uint32_t>{0x10}));
    CHECK(ts2::sim::setPetAge(pet, 3) && (pet.look.stages == std::set<std::uint32_t>{8, 0x10}));
    const auto who = ts2::sim::petWearer(pet);
    CHECK(who.age == 8 && who.gender == 1 && who.species == 8);
}

void aPetNeedsAName() {
    using ts2::sim::petNameProblem;
    using Problem = ts2::sim::PetNameProblem;
    CHECK(petNameProblem("Rex") == Problem::None);
    CHECK(petNameProblem("") == Problem::NoName);
    CHECK(petNameProblem("Rex?") == Problem::NameLetters);
}

void aDogsLookIsMadeForTheOtherSize() {
    using ts2::propset::Property;
    using ts2::sim::resizedLook;
    constexpr int kLarge = 1, kSmall = 2;
    constexpr std::uint32_t kLargeFlag = 2, kSmallFlag = 4, kCatFlag = 8;
    const auto number = [](const char* name, std::uint32_t value) { return Property{ts2::propset::kUintType, name, value, {}, {}}; };
    const auto text = [](const std::string& name, const std::string& value) { return Property{ts2::propset::kStringType, name, 0, value, {}}; };
    const auto dog = [&](std::uint32_t species, const Property& part) {
        return ts2::sim::PetLook{{number("age", 8), number("species", species), text("coattex0", "red"), part}, {1, 2, 3, 4}, {8, 16}};
    };
    const auto resized = [&](int species, const Property& part) {
        return resizedLook(dog(species == kSmall ? kLargeFlag : kSmallFlag, part), species).ageData[3].text;
    };
    const auto everyPair = [&](std::span<const ts2::sim::DogSizePair> pairs, const std::string& name, const std::string& rest) {
        for (const auto& pair : pairs) {
            const std::string largeText = std::string(pair.largeDog) + rest, smallText = std::string(pair.smallDog) + rest;
            CHECK(resized(kSmall, text(name, largeText)) == smallText);
            CHECK(resized(kLarge, text(name, smallText)) == largeText);
        }
    };
    CHECK(ts2::sim::dogShapeStepPairs().size() == 10 && ts2::sim::dogCollarPairs().size() == 31 && ts2::sim::dogMeshOverlayPairs().size() == 8);
    everyPair(ts2::sim::dogShapeStepPairs(), "psd0", ":4:0.250000");
    everyPair(ts2::sim::dogShapeStepPairs(), "psd12", ":2:-0.500000");
    everyPair(ts2::sim::dogCollarPairs(), "pacc0", "");
    everyPair(ts2::sim::dogMeshOverlayPairs(), "pbd1", "");
    const std::string wolf = "883814d0-ee7c-47de-9361-67e2c0ca4796", ears = "16738386-34dc-4569-bd9b-beb66390abd8";
    CHECK(resized(kSmall, text("psd0", wolf + ":1:1.000000")) == wolf + ":1:1.000000");
    CHECK(resized(kSmall, text("psd0", "body;tail;:3:1.000000")) == "body;tail;:3:1.000000");
    CHECK(resized(kSmall, text("psd0", wolf + ";4;0.5")) == "d5159c21-a010-4d8f-9bc0-49b3f37f5b01:4:0.5");
    CHECK(resized(kSmall, text("psd0", "unknown:4:0.5")) == "unknown:4:0.5" && resized(kSmall, text("psd0", wolf)) == wolf);
    CHECK(resized(kSmall, text("pacc0", "studs")) == "studs" && resized(kSmall, text("coatshapemod", wolf)) == wolf);
    CHECK(resized(kSmall, text("psd0", ears + ":4:1")) == ears + ":4:1");
    CHECK(resized(kLarge, text("psd0", ears + ":4:1")) == "dcbaa3ba-79a5-4867-bcd9-20567d3a9db5:4:1");

    const auto look = resizedLook(dog(kLargeFlag, number("numpsd", 0)), kSmall);
    const auto skeleton = ts2::hash::scenegraphKey("luskel_cres");
    CHECK(look.ageData[1].word == kSmallFlag && look.ageData[2].text == "red" && look.stages.size() == 2);
    CHECK((look.skeleton == ts2::scenegraph::Link{1, 2, skeleton.instance, skeleton.instanceHigh}));
    for (const auto& [flag, species] : {std::pair{kLargeFlag, kLarge}, std::pair{kCatFlag, kSmall}, std::pair{kSmallFlag, 3}}) {
        const auto kept = resizedLook(dog(flag, text("psd0", wolf + ":4:1")), species);
        CHECK(kept.ageData[1].word == flag && kept.ageData[3].text == wolf + ":4:1" && kept.skeleton.instance == 3);
    }
}

// A new household takes the id of one without members, and the next running number.
void newHouseholdsTakeTheFirstFreeId() {
    const auto record = [](std::uint32_t id, std::int32_t number, std::vector<std::uint32_t> members) {
        ts2::fami::Family family;
        family.value4 = number;
        family.members = std::move(members);
        return ts2::dbpf::storeResource({ts2::fami::kType, 0xFFFFFFFF, id, 0}, ts2::fami::write(family));
    };
    ts2::dbpf::PackageImage hood;
    hood.resources = {record(1, 4, {0x0A000101}), record(2, 9, {}), record(0x7FFF, 7, {0x0A000102})};
    hood.dataOrder = {0, 1, 2};
    const auto freeId = [&] { return ts2::sim::freeHouseholdId(hood, ts2::sim::unloadedHouseholds(hood)); };
    CHECK(freeId() == 2);
    ts2::sim::addHousehold(hood, 2, {"Neo", {0x0A000103, 0x0A000104}, 27000, 0x38283980});
    CHECK(hood.resources.size() == 4 && hood.dataOrder.size() == 4 && freeId() == 3);
    const auto& stored = hood.resources[1];
    const auto made = ts2::fami::parse(stored.compressed ? ts2::qfs::decompress(stored.bytes) : stored.bytes);
    CHECK(made.lot == 0 && made.currentLot == 0 && made.value4 == 10 && made.value8 == 1 && made.id7 == 0x38283980);
    CHECK(made.funds == 27000 && made.funds2 == 27000 && made.members == std::vector<std::uint32_t>({0x0A000103, 0x0A000104}));
    CHECK(hood.dataOrder == std::vector<std::size_t>({1, 0, 2, 3}));
    ts2::sim::addHousehold(hood, 3, {"Lee", {0x0A000105}, 20000, 0, true});
    CHECK(hood.dataOrder == std::vector<std::size_t>({4, 1, 0, 2, 3, 5}));
    const auto student = std::ranges::find_if(hood.resources, [](const auto& r) { return r.key.type == ts2::fami::kType && r.key.instance == 3; });
    CHECK(student != hood.resources.end() && ts2::fami::parse(ts2::sim::hoodsave::bodyOf(*student)).value8 == 2);
    bool refused = false;
    try {
        ts2::sim::addHousehold(hood, 32000, {});
    } catch (const std::invalid_argument&) {
        refused = true;
    }
    CHECK(refused);
}

void shoppingCartGivesThingsBack() {
    using ts2::sim::ShoppingCart;
    ts2::sim::Inventory lot;
    const auto add = [&](std::uint32_t guid, std::uint16_t flags, std::vector<std::int16_t> values) {
        auto token = std::make_shared<ts2::sim::InventoryToken>();
        token->guid = guid;
        token->flags = flags;
        token->properties = std::move(values);
        lot.singular.push_back(token);
        return token;
    };
    const auto first = add(1, 9, {7});
    add(2, 9, {8});
    add(3, 1, {7});
    add(4, 11, {7});
    add(5, 9, {});
    const auto last = add(6, 9, {7});
    ShoppingCart cart;
    cart.update(lot, 7);
    CHECK((cart.items() == std::vector{first, last}) && !cart.canUndo());
    cart.remove(0);
    CHECK((cart.items() == std::vector{last}) && (first->flags & 4) != 0 && ShoppingCart::carriedBy(lot, 7).size() == 1);
    cart.undo();
    cart.update(lot, 7);
    CHECK((cart.items() == std::vector{last, first}) && first->flags == 9 && cart.canRedo() && !cart.canUndo());
    cart.redo();
    cart.undo();
    cart.remove(0);
    CHECK((cart.items() == std::vector{first}) && !cart.canRedo());
    std::erase(lot.singular, first);
    cart.update(lot, 7);
    CHECK(cart.items().empty());
    CHECK((cart.close() == std::vector{last}) && !cart.canUndo());
}

// A household's wardrobe takes its Sims' clothes once each, without hair and bare skin.
void newHouseholdsBringTheirClothes() {
    using ts2::scenegraph::Link;
    constexpr std::uint32_t kOutfit = 0xEBCF3E27, kGroup = 0x2C17B74A;
    const auto outfit = [](std::uint32_t instance) { return Link{kOutfit, kGroup, instance, 0}; };
    const auto key = [](std::uint32_t category, std::uint32_t part) { return category << 16 | part; };
    ts2::scene::AgeData one, other;
    one.lists = {{key(0x1, 0x1), {outfit(1)}},  {key(0x1, 0x4), {outfit(9)}},    {key(0x1, 0x10), {outfit(3)}},
                 {key(0x80, 0x8), {outfit(4)}}, {key(0x1000, 0x8), {outfit(5)}}, {key(0x400, 0x8), {outfit(6)}}};
    other.lists = {{key(0x1, 0x8), {outfit(5)}}, {key(0x40, 0x8), {outfit(2)}}};
    const ts2::scene::AgeData* const sims[] = {&one, &other};
    ts2::scene::OutfitCatalog catalog;
    const auto brought = ts2::sim::broughtOutfits(sims, catalog);
    CHECK(brought == std::vector<Link>({outfit(2), outfit(3), outfit(5), outfit(9)}));

    // Jewelry comes in every version of its family, before the clothes.
    const auto jewel = [](std::uint32_t instance) { return Link{0x0C1FE246, kGroup, instance, 0}; };
    for (const std::uint32_t instance : {1u, 2u, 3u}) {
        ts2::scene::CatalogPart part;
        part.key = jewel(instance);
        part.subtype = 8;
        part.family = instance < 3 ? "aa" : "bb";
        catalog.faceOverlays.push_back(part);
    }
    other.lists[key(0x1, 0x20)] = {jewel(2)};
    other.lists[key(0x2, 0x20)] = {jewel(3)};
    CHECK(ts2::sim::broughtOutfits(sims, catalog) == std::vector<Link>({jewel(1), jewel(2), outfit(2), outfit(3), outfit(5), outfit(9)}));

    // 18 outfits of one product: sort numbers count from the 17th on, and a number in use is skipped.
    std::vector<Link> many;
    for (std::uint32_t i = 0; i < 18; ++i) {
        many.push_back(outfit(i));
    }
    ts2::dbpf::PackageImage hood;
    ts2::sim::addWardrobe(hood, 7, std::vector<Link>{outfit(1)}, 101, [](const Link&) { return 1u; });
    ts2::sim::addWardrobe(hood, 8, many, 100, [](const Link&) { return 1u; });
    std::map<std::uint32_t, std::uint32_t> sorts;
    for (const auto& r : hood.resources) {
        if (r.key.type == ts2::sim::kWardrobeEntryType) {
            sorts[r.key.instance] = ts2::propset::number(ts2::propset::parse(r.compressed ? ts2::qfs::decompress(r.bytes) : r.bytes), "sortindex");
        }
    }
    CHECK(sorts.size() == 19 && sorts.begin()->first == 100 && sorts.rbegin()->first == 118);
    CHECK(sorts[116] == 0 && sorts[117] == 1 && sorts[118] == 2);
    ts2::sim::addWardrobe(hood, 8, {}, 100, [](const Link&) { return 1u; });
    CHECK(hood.resources.size() == 6);
}

void petsBringOnlyTheirCollars() {
    using ts2::scenegraph::Link;
    constexpr std::uint32_t kMeshOverlay = 0x0C1FE246, kTextureOverlay = 0x2C1FD8A1, kLargeDog = 2, kCat = 8, kAdult = 8, kElder = 0x10;
    const std::string studs = "11111111-0000-0000-0000-000000000001", bow = "22222222-0000-0000-0000-000000000002";
    ts2::scene::OutfitCatalog catalog;
    const auto add = [&](std::uint32_t type, std::uint32_t instance, const std::string& family, std::uint32_t age, std::uint32_t gender,
                         std::uint32_t species) {
        ts2::scene::CatalogPart part;
        part.key = Link{type, 1, instance, 0};
        part.family = ts2::scene::catalogGuid(family);
        part.age = age;
        part.gender = gender;
        part.species = species;
        catalog.faceOverlays.push_back(part);
    };
    add(kMeshOverlay, 1, studs, kAdult | kElder, 3, kLargeDog);
    add(kMeshOverlay, 2, studs, kElder, 3, kLargeDog);
    add(kMeshOverlay, 3, studs, kAdult, 1, kLargeDog);
    add(kMeshOverlay, 4, studs, kAdult, 3, kCat);
    add(kMeshOverlay, 5, bow, kAdult, 3, kLargeDog);
    add(kTextureOverlay, 6, studs, kAdult, 3, kLargeDog);
    ts2::scene::AgeData dog;
    dog.properties = {{"age", "8"}, {"gender", "2"}, {"species", "2"}, {"numpacc", "4000000000"}, {"pacc0", studs}, {"pacc2", bow}};
    dog.lists = {{0x1u << 16 | 0x8u, {Link{0xEBCF3E27, 1, 9, 0}}}};
    const ts2::scene::AgeData* const pets[] = {&dog};
    CHECK(ts2::sim::broughtOutfits(pets, catalog) == std::vector<Link>({Link{kMeshOverlay, 1, 1, 0}}));
    dog.properties["numpacc"] = "0";
    CHECK(ts2::sim::broughtOutfits(pets, catalog).empty());
}

void combinedHouseholdsKeepTheNewcomersClothes() {
    using ts2::scenegraph::Link;
    constexpr std::uint32_t kLocal = 0xFFFFFFFF;
    const auto outfit = [](std::uint32_t instance) { return Link{0xEBCF3E27, 0x2C17B74A, instance, 0}; };
    const auto productOf = [](const Link&) { return 1u; };
    ts2::dbpf::PackageImage hood;
    const auto put = [&](std::uint32_t type, std::uint32_t instance, const std::vector<std::uint8_t>& body) {
        hood.resources.push_back(ts2::dbpf::storeResource({type, kLocal, instance, 0}, body));
        hood.dataOrder.push_back(hood.resources.size() - 1);
    };
    for (const std::int16_t id : {std::int16_t{1}, std::int16_t{2}, std::int16_t{3}}) {
        ts2::sdsc::Record sim;
        sim.neighborId = id;
        sim.guid = 0x100u + static_cast<std::uint32_t>(id);
        put(ts2::sdsc::kType, static_cast<std::uint32_t>(id), ts2::sdsc::writeRecord(sim));
    }
    put(ts2::ngbh::kType, 0, ts2::ngbh::writeRecord({}));
    ts2::sim::addHousehold(hood, 7, {"Goth", {0x101, 0x102}, 20000, 0});
    ts2::sim::addHousehold(hood, 8, {"Lee", {0x102, 0x103}, 500, 0});
    ts2::sim::addWardrobe(hood, 7, std::vector<Link>{outfit(1), outfit(2)}, 100, productOf);
    ts2::sim::addWardrobe(hood, 8, std::vector<Link>{outfit(3), outfit(9)}, 200, productOf);

    std::vector<std::uint32_t> asked;
    const ts2::sim::JoiningClothes clothes{[&](const std::vector<std::uint32_t>& guids) {
                                               asked = guids;
                                               return std::vector<Link>{outfit(2), outfit(3)};
                                           },
                                           300, productOf};
    CHECK(ts2::sim::combineHouseholds(hood, 8, 7, clothes).empty());
    CHECK(asked == std::vector<std::uint32_t>{0x103});
    const auto bytes = ts2::dbpf::writeImage(hood);
    ts2::dbpf::Package package{std::span<const std::uint8_t>(bytes)};
    const auto wardrobes = ts2::content::readHouseholdWardrobes(package);
    CHECK(wardrobes.size() == 1 && wardrobes.contains(7) && wardrobes.at(7) == std::vector<Link>({outfit(1), outfit(2), outfit(3)}));
}

// Clothes households got on a lot join their wardrobes when it is saved.
void boughtClothesJoinTheSavedWardrobe() {
    using ts2::scenegraph::Link;
    const auto outfit = [](std::uint32_t instance) { return Link{0xEBCF3E27, 0x2C17B74A, instance, 0}; };
    const auto productOf = [](const Link& piece) { return piece.instance >= 100 ? 8u : 1u; };
    const auto wardrobes = [](const ts2::dbpf::PackageImage& hood) {
        const auto bytes = ts2::dbpf::writeImage(hood);
        ts2::dbpf::Package package{std::span<const std::uint8_t>(bytes)};
        return ts2::content::readHouseholdWardrobes(package);
    };
    std::vector<Link> first;
    for (std::uint32_t i = 0; i < 18; ++i) {
        first.push_back(outfit(i));
    }
    ts2::dbpf::PackageImage hood;
    ts2::sim::addHousehold(hood, 7, {"Goth", {}, 20000, 0});
    ts2::sim::addHousehold(hood, 8, {"Lee", {}, 20000, 0});
    ts2::sim::addWardrobe(hood, 7, first, 100, productOf);

    ts2::sim::World world;
    world.setFamilyWardrobes(wardrobes(hood));
    CHECK(world.addedToWardrobes().empty());
    for (const std::uint32_t piece : {20u, 5u, 100u, 20u}) {
        world.addToFamilyWardrobe(7, outfit(piece));
    }
    world.addToFamilyWardrobe(8, outfit(5));
    world.addToFamilyWardrobe(9, outfit(5));  // no such household
    CHECK(world.addedToWardrobes().at(7) == std::vector<Link>({outfit(20), outfit(100)}));
    CHECK(ts2::sim::addToWardrobes(hood, world.addedToWardrobes(), 110, productOf) == 3);

    const auto saved = wardrobes(hood);
    CHECK(saved.size() == 2 && saved.at(7) == world.familyWardrobe(7) && saved.at(8) == std::vector<Link>({outfit(5)}));
    std::map<std::uint32_t, std::uint32_t> sorts;
    for (const auto& r : hood.resources) {
        if (r.key.type == ts2::sim::kWardrobeEntryType) {
            sorts[r.key.instance] = ts2::propset::number(ts2::propset::parse(r.compressed ? ts2::qfs::decompress(r.bytes) : r.bytes), "sortindex");
        }
    }
    CHECK(sorts.size() == 21 && sorts[117] == 2 && sorts[118] == 3 && sorts[119] == 0 && sorts[120] == 0);

    // Saving again adds nothing.
    const std::size_t records = hood.resources.size();
    CHECK(ts2::sim::addToWardrobes(hood, world.addedToWardrobes(), 200, productOf) == 0 && hood.resources.size() == records);
}

} // namespace

std::vector<Test> simulationTests() {
    return {
        {"bought clothes join the saved wardrobe", boughtClothesJoinTheSavedWardrobe},
        {"pets bring only their collars", petsBringOnlyTheirCollars},
        {"combined households keep the newcomers' clothes", combinedHouseholdsKeepTheNewcomersClothes},
        {"the simulator record takes the simulation's globals and tick state", simulatorRecordTakesTheSimulationsGlobalsAndTickState},
        {"the object map record follows the lot's objects", objectMapRecordFollowsTheLotsObjects},
        {"an object with its fallback type keeps its place in the object map", fallbackObjectsKeepTheirPlaceInTheMap},
        {"object map leaves out what left-out objects hold", objectMapRecordLeavesOutContentsOfLeftOutObjects},
        {"a staircase piece's scene height is its step", staircasePieceSceneHeightIsItsStep},
        {"an object hung higher is saved there", anObjectHungHigherIsSavedThere},
        {"the object record follows the running object", theObjectRecordFollowsTheRunningObject},
        {"the object record keeps a Sim's interactions", theObjectRecordKeepsASimsInteractions},
        {"a Sim whose interactions didn't read is saved with its own", aSimWhoseInteractionsDidNotReadIsSavedWithItsOwn},
        {"only listed Sims start a new Sim's record", onlyListedSimsStartANewSimsRecord},
        {"wants saved by an older game are saved anew", wantsSavedByAnOlderGameAreSavedAnew},
        {"neighbor data tables are saved when changed", neighborDataTablesAreSavedWhenChanged},
        {"data table keys are saved in the game's order", dataTableKeysAreSavedInTheGamesOrder},
        {"saving a lot keeps what it does not fill", savingALotKeepsWhatItDoesNotFill},
        {"saving a lot gives new objects a record", savingALotGivesNewObjectsARecord},
        {"saving a lot lists only new objects with a record", savingALotListsOnlyNewObjectsWithARecord},
        {"multi-tile parts stand together on a diagonal", partsStandTogetherOnADiagonal},
        {"elevator shafts line up", elevatorShaftsLineUp},
        {"driveways and garage doors go to the road", drivewaysAndGarageDoorsGoToTheRoad},
        {"a new multi-tile object is saved with its block", aNewMultiTileObjectIsSavedWithItsBlock},
        {"saving a lot adds new types", savingALotAddsNewTypes},
        {"saving a lot tells reused ids apart", savingALotTellsReusedIdsApart},
        {"saving a lot refuses Sims made this run", savingALotRefusesSimsMadeThisRun},
        {"saving a lot keeps interaction ids apart", savingALotKeepsInteractionIdsApart},
        {"interaction ids come from the simulator counter", interactionIdsComeFromTheSimulatorCounter},
        {"saving a lot writes the Sims' descriptions", savingALotWritesTheSimsDescriptions},
        {"a saved Sim keeps skills and job", aSavedSimKeepsSkillsAndJob},
        {"lost skills come back from the lot", lostSkillsComeBackFromTheLot},
        {"person types without a neighbor get one", personTypesWithoutANeighborGetOne},
        {"the highest neighbor of a GUID counts", theHighestNeighborOfAGuidCounts},
        {"an unlinked Sim loses its businesses", anUnlinkedSimLosesItsBusinesses},
        {"saving a lot writes the changed inventories", savingALotWritesTheChangedInventories},
        {"saving a lot drops a deleted family", savingALotDropsADeletedFamily},
        {"saving a college lot splits its records", savingACollegeLotSplitsItsRecords},
        {"stored items lose the archive of another", storedItemsLoseTheArchiveOfAnother},
        {"saved items without their archive become plain", savedItemsWithoutTheirArchiveBecomePlain},
        {"a removed household takes its history along", aRemovedHouseholdTakesItsHistoryAlong},
        {"an apartment saved as a building gets its name back", anApartmentSavedAsABuildingGetsItsNameBack},
        {"a cheat raises, lowers, levels and smooths the neighborhood's ground", groundEdits},
        {"an apartment saved as a building is read as one", anApartmentSavedAsABuildingIsReadAsOne},
        {"teens grow into young adults", teensGrowIntoYoungAdults},
        {"a trip to a shop starts a new day", aTripToAShopStartsANewDay},
        {"a template's shops find their owners", aTemplatesShopsFindTheirOwners},
        {"saving a lot writes the weather", savingALotWritesTheWeather},
        {"saving a lot writes the family funds and relationships", savingALotWritesTheFamilyFundsAndRelationships},
        {"relationship lists take the game's table order", relationshipListsTakeTheGamesTableOrder},
        {"object relationship tables take the game's order", objectRelationshipTablesTakeTheGamesOrder},
        {"saving a lot adds new relationships", savingALotAddsNewRelationships},
        {"saving a lot writes changed Sims who are elsewhere", savingALotWritesChangedSimsWhoAreElsewhere},
        {"saving a lot writes a newborn's neighborhood records", savingALotWritesANewbornsNeighborhoodRecords},
        {"new character files start from their template", newCharacterFilesStartFromTheirTemplate},
        {"a made Sim's face overlays come in any order", aMadeSimsFaceOverlaysComeInAnyOrder},
        {"a pet's genes are written in order", aPetsGenesAreWrittenInOrder},
        {"stray pets take a breed's look", strayPetsTakeABreedsLook},
        {"a pet's look is edited", petLooksAreEdited},
        {"coats and breeds are read in the bin's order", coatsAreReadInBinOrder},
        {"a random breed fits the pet", aRandomBreedFitsThePet},
        {"a pet takes a breed", aPetTakesABreed},
        {"a pet's shape steps merge and are cleaned when saved", aPetsShapeStepsMergeAndAreCleanedWhenSaved},
        {"a pet's eyes, ears, tail and fur are changed", aPetsStylesAreChanged},
        {"a pet's page lists the sliders that fit", aPetsPageListsTheSlidersThatFit},
        {"body options come from their collections", bodyOptionsComeFromTheirCollections},
        {"a changed pet's DNA is saved", aChangedPetsDnaIsSaved},
        {"a breed is registered", breedsAreRegistered},
        {"the breeds and coats a player saves", petLooksAreSaved},
        {"a pet's name text keeps the template's lines", aPetsNameTextKeepsTheTemplatesLines},
        {"a made Sim's name text holds every language", aMadeSimsNameTextHoldsEveryLanguage},
        {"a kept name takes the template's name text", aKeptNameTakesTheTemplatesNameText},
        {"edited names are committed in the game's language", editedNamesAreCommittedInTheGamesLanguage},
        {"a name row is taken in every language", aNameRowIsTakenInEveryLanguage},
        {"household combine refusals", householdCombineRefusals},
        {"family numbers follow the member lists", familyNumbersFollowTheMemberLists},
        {"made look records list each part once", madeLookRecordsListEachPartOnce},
        {"a new face shape clears the old face", newFaceShapeClearsTheOldFace},
        {"newborn look records cover every age", newbornLookRecordsCoverEveryAge},
        {"a changed look rewrites the age data and its list", aChangedLookRewritesTheAgeDataAndItsList},
        {"a changed look keeps the skeleton", aChangedLookKeepsTheSkeleton},
        {"a save writes families made in play", aSaveWritesFamiliesMadeInPlay},
        {"a save lets go of an unlinked Sim", aSaveLetsGoOfAnUnlinkedSim},
        {"a grown pet keeps its coat in its file", aGrownPetKeepsItsCoat},
        {"a script-changed look keeps the old list", aScriptChangedLookKeepsTheOldList},
        {"an aged look is saved with its new age", anAgedLookIsSavedWithItsNewAge},
        {"a saved Animate Sim names its clip", aSavedAnimateSimNamesItsClip},
        {"animations hang from the seat they started in", animationsHangFromTheSeatTheyStartedIn},
        {"a clip built from an empty entry starts as the game makes one", aClipBuiltFromAnEmptyEntryStartsAsTheGameMakesOne},
        {"a clip's events are saved with the type of their code", aClipsEventsAreSavedWithTheTypeOfTheirCode},
        {"a stopped looping clip is not saved", aStoppedLoopingClipIsNotSaved},
        {"Hurried clips save the moment they show", hurriedClipsSaveTheMomentTheyShow},
        {"a clip under the latest is saved before it", aClipUnderTheLatestIsSavedBeforeIt},
        {"a new object gets the game's scene record", aNewObjectGetsTheGamesSceneRecord},
        {"A look is saved in its entry", aLookIsSavedInItsEntry},
        {"New looks are saved", newLooksAreSaved},
        {"Saved looks name their targets", savedLooksNameTheirTargets},
        {"saves keep morph weights", savesKeepMorphWeights},
        {"saves write routes in progress", savesWriteRoutesInProgress},
        {"newborn brow family follows the draw", newbornBrowFamilyFollowsTheDraw},
        {"newborn hair follows both genes", newbornHairFollowsBothGenes},
        {"newborn skin parts without a tone fit every skin", newbornSkinPartsWithoutAToneFitEverySkin},
        {"newborn file needs the catalog", newbornFileNeedsTheCatalog},
        {"saving a lot writes a newborn from another Sim", savingALotWritesANewbornFromAnotherSim},
        {"saving a lot gives every animatable record the counters and a root", savingALotGivesEveryAnimatableRecordTheCountersAndARoot},
        {"new face models name the Sim's own parts", newFaceModelsNameTheSimsOwnParts},
        {"new face models build on the skeleton", newFaceModelsBuildOnTheSkeleton},
        {"new face meshes replace the face", newFaceMeshesReplaceTheFace},
        {"new face materials composite the overlays", newFaceMaterialsCompositeTheOverlays},
        {"makeup changes rewrite the face material", makeupChangesRewriteTheFaceMaterial},
        {"mesh overlays follow the face", meshOverlaysFollowTheFace},
        {"saving a lot keeps stale types' values", savingALotKeepsStaleTypesValues},
        {"saving a lot writes the effects playing now", savingALotWritesTheEffectsPlayingNow},
        {"saving a lot writes its business outfits", savingALotWritesItsBusinessOutfits},
        {"saving a lot writes the types' values now", savingALotWritesTheTypesValuesNow},
        {"shipped object records upgrade", shippedObjectRecordsUpgrade},
        {"saving a shipped lot upgrades it", savingAShippedLotUpgradesIt},
        {"simulator ids count up and skip zero", simulatorIdsCountUpAndSkipZero},
        {"the speed clock moves at most 200 ms an update", speedClockMovesAtMost200MsAnUpdate},
        {"ticks keep up with the speed clock", ticksKeepUpWithTheSpeedClock},
        {"rooms are filled between walls", roomsAreFilledBetweenWalls},
        {"rooms a split changes", roomsChangedByASplit},
        {"the room on a side of a wall matches the wall graph", roomOnSideOfWallMatchesTheWallGraph},
        {"greenhouse rooms are mostly greenhouse walls", greenhouseRoomsAreMostlyGreenhouseWalls},
        {"broken numbers are left out", brokenNumbersAreLeftOut},
        {"diagonal walls split tiles", diagonalWallsSplitTiles},
        {"saved room grid is read by quarter", savedRoomGridIsReadByQuarter},
        {"score curves interpolate and clamp", scoreCurvesInterpolateAndClamp},
        {"only fully controlled humans obey the player", onlyFullyControlledHumansObeyThePlayer},
        {"ghosts pass through others", ghostsPassThroughOthers},
        {"selection passes to the next selectable Sim", selectionPassesToTheNextSelectableSim},
        {"family home flags are saved", familyHomeFlagsAreSaved},
        {"bulldozing a lot moves its graves", bulldozingALotMovesItsGraves},
        {"a new lot has no business", aNewLotHasNoBusiness},
        {"time speeds up while everyone sleeps", timeSpeedsUpWhileEveryoneSleeps},
        {"bulldozing an unopened lot finds its graves", bulldozingAnUnopenedLotFindsItsGraves},
        {"motives decay by their rates", motivesDecayByTheirRates},
        {"motive changes stop at their limits", motiveChangesStopAtTheirLimits},
        {"a save writes the tile lists", aSaveWritesTheTileLists},
        {"a save repairs the tile lists", aSaveRepairsTheTileLists},
        {"mood is the weighted average of the motives", moodIsTheWeightedAverageOfTheMotives},
        {"environment follows the room score", environmentFollowsTheRoomScore},
        {"footsteps and routes follow the ground", footstepsAndRoutesFollowTheGround},
        {"sounds are named after what they touch", soundsAreNamedAfterWhatTheyTouch},
        {"pets are trained for a while", petsAreTrainedForAWhile},
        {"advertisements scale by personality", advertisementsScaleByPersonality},
        {"multiplied advertisements follow the game", multipliedAdvertisementsFollowTheGame},
        {"pets advertise by personality", petsAdvertiseByPersonality},
        {"Environment advertised from another room comes to nothing", environmentElsewhereAdvertisesNothing},
        {"midnight counts the day", midnightCountsTheDay},
        {"Sims notice people in front of them", simsNoticePeopleInFront},
        {"objects lose value over the days", objectsLoseValueOverTheDays},
        {"the Sim clock advances and reads", clockAdvancesAndReads},
        {"Set Clock sets the values in range", setClockSetsValuesInRange},
        {"type signatures sum the call graph", typeSignaturesSumTheCallGraph},
        {"reset objects start over", resetObjectsStartOver},
        {"saved joints pose model bones", savedJointsPoseModelBones},
        {"Lua custom station functions", luaCustomStationFunctions},
        {"Lua offers custom station lines", luaOffersCustomStationLines},
        {"Lua endless loop is stopped", luaEndlessLoopIsStopped},
        {"Lua memory is capped", luaMemoryIsCapped},
        {"Lua error without text is reported", luaErrorWithoutTextIsReported},
        {"vertex aliases follow kind", vertexAliasesFollowKind},
        {"motives are shown as whole numbers", motivesAreShownAsWholeNumbers},
        {"family pictures arrange households as the game", familyPictureArrangesHouseholdsAsTheGame},
        {"game-wide inventory keeps the Game Tips flags", gameWideInventoryKeepsTheGameTipsFlags},
        {"game-wide store reads a new folder's record", gameWideStoreReadsANewFoldersRecord},
        {"moved lots follow the game's rules", movedLotsFollowTheGameRules},
        {"a renamed lot keeps its other texts", aRenamedLotKeepsItsOtherTexts},
        {"a household's bio is written beside its name", aHouseholdsBioIsWrittenBesideItsName},
        {"a neighborhood's name and description are written", aNeighborhoodsNameAndDescriptionAreWritten},
        {"a given aspiration is written", aGivenAspirationIsWritten},
        {"old bytes after a relationship stay", oldBytesAfterARelationshipStay},
        {"a saved lot keeps its corner heights", aSavedLotKeepsItsCornerHeights},
        {"a beach goes down to the sea floor", aBeachGoesDownToTheSeaFloor},
        {"an empty beach lot stands only at the sea", anEmptyBeachLotStandsOnlyAtTheSea},
        {"a moved beach lot takes the new shore", aMovedBeachLotTakesTheNewShore},
        {"a lot is packed as the game does", aLotIsPackedAsTheGameDoes},
        {"groups of Sims are kept", groupsOfSimsAreKept},
        {"a household is packed with its relatives", aHouseholdIsPackedWithItsRelatives},
        {"a moved house leaves its Sims for the family trees", aMovedHouseLeavesItsSimsForTheFamilyTrees},
        {"decorations place by the game's rules", decorationsPlaceByTheGameRules},
        {"lifetime benefit costs follow the game", lifetimeBenefitCostsFollowTheGame},
        {"talent badges follow their tokens", talentBadgesFollowTheirTokens},
        {"business perks are bought like the game", businessPerksAreBoughtLikeTheGame},
        {"pets learn commands and behaviors", petsLearnCommandsAndBehaviors},
        {"memories fade and score", memoriesFadeAndScore},
        {"shop prices follow the game", shopPricesFollowTheGame},
        {"script text lists are read", scriptTextListsAreRead},
        {"household wardrobes read as the game", householdWardrobesReadAsTheGame},
        {"new households start with the game's money", newHouseholdsStartWithTheGamesMoney},
        {"households are checked before they are made", householdsAreCheckedBeforeTheyAreMade},
        {"a made pet's age and gender reach its look", aMadePetsAgeAndGenderReachItsLook},
        {"pet traits and signs follow each other", petTraitsAndSignsFollowEachOther},
        {"a pet needs a name", aPetNeedsAName},
        {"a dog's look is made for the other size", aDogsLookIsMadeForTheOtherSize},
        {"new households take the first free id", newHouseholdsTakeTheFirstFreeId},
        {"new households bring their clothes", newHouseholdsBringTheirClothes},
        {"a shopping cart gives things back", shoppingCartGivesThingsBack},
        {"saves write the free camera", savesWriteTheFreeCamera},
        {"saves write how the lot is left", savesWriteHowTheLotIsLeft},
        {"saves write the neighborhood camera", savesWriteTheNeighborhoodCamera},
    };
}
