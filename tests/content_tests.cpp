// Content found in the install: products, neighborhoods, UI data and lot lists.
#include "test_support.hpp"
#include "test_resources.hpp"

#include "content/added_packages.hpp"
#include "content/script_includes.hpp"
#include "content/custom_picture.hpp"
#include "content/pencil_sketch.hpp"
#include "content/awning_edit.hpp"
#include "content/awnings.hpp"
#include "content/cameras.hpp"
#include "content/catalog_sort.hpp"
#include "content/date_meter.hpp"
#include "content/download_index.hpp"
#include "content/family_friends.hpp"
#include "content/family_snapshot.hpp"
#include "content/floor_edit.hpp"
#include "content/ground_paints.hpp"
#include "content/storeys.hpp"
#include "content/stair_plan.hpp"
#include "content/lot_bin.hpp"
#include "content/lot_build_save.hpp"
#include "content/lot_content.hpp"
#include "content/missing_walls.hpp"
#include "content/cliff_paint.hpp"
#include "content/paint_brush.hpp"
#include "content/seabed_paint.hpp"
#include "formats/terrain.hpp"
#include "formats/roofs.hpp"
#include "formats/lot_grid.hpp"
#include "formats/lot_records.hpp"
#include "formats/qfs.hpp"
#include "formats/stringmap.hpp"
#include "formats/walllayer.hpp"
#include "formats/wallgraph.hpp"
#include "formats/world_db.hpp"
#include "formats/array3d.hpp"
#include "content/terrain_brush.hpp"
#include "content/terrain_edit.hpp"
#include "content/text_tokens.hpp"
#include "content/wall_manager.hpp"
#include "content/material_scripts.hpp"
#include "content/custom_sets.hpp"
#include "content/download_scripts.hpp"
#include "content/downloads.hpp"
#include "content/nhood_catalog.hpp"
#include "content/recolour_catalog.hpp"
#include "content/resource_index.hpp"
#include "content/lot_snapshots.hpp"
#include "content/neighborhood.hpp"
#include "formats/sdsc.hpp"
#include "formats/srel.hpp"
#include "content/round_pool_corner.hpp"
#include "content/save_folder.hpp"
#include "content/delete_neighborhood.hpp"
#include "content/save_writer.hpp"
#include "content/graphics_options.hpp"
#include "content/photo_album.hpp"
#include "content/snapshot_files.hpp"
#include "content/story_album.hpp"
#include "content/user_props.hpp"
#include "settings/screen_choice.hpp"
#include "content/wants.hpp"
#include "content/ui_queue.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/long_path.hpp"
#include "formats/propset.hpp"
#include "formats/resource_types.hpp"
#include "sim/index_code_source.hpp"
#include "sim/object_snow.hpp"
#include "parse_float.hpp"
#include "paths/any_case.hpp"
#include "paths/names.hpp"
#include "paths/save_folders.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <thread>
#include <tuple>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <share.h>
#include <sys/stat.h>
#endif

namespace {

void gameFilesAreFoundInAnyCase() {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "neots2_any_case";
    std::error_code error;
    fs::remove_all(root, error);
    fs::create_directories(root / "ui" / "fonts");
    std::ofstream(root / "ui" / "fonts" / "fontstyle.ini") << "x";
    const fs::path found = ts2::paths::anyCase(root / "UI" / "Fonts" / "FontStyle.ini");
    CHECK(fs::is_regular_file(found) && fs::equivalent(found, root / "ui" / "fonts" / "fontstyle.ini"));
    CHECK(ts2::paths::anyCase(root / "UI" / "None") == root / "UI" / "None");
    CHECK(ts2::paths::anyCase({}).empty());
    fs::remove_all(root, error);
}

void stepsSoundLikeTheFirstPaintNearby() {
    using namespace ts2::content;
    Lot lot;
    CHECK(!PaintsUnderfoot(lot).sound(0, 0, {}));
    lot.terrainTextures.emplace();
    lot.terrainTextures->canvas = "Desert";
    lot.terrainTextures->paints = {"Gone", "Cliff", "Gravel"};
    const std::map<std::string, std::string> sounds{{"desert", "dirt"}, {"cliff", ""}, {"gravel", "gravel"}};
    CHECK(PaintsUnderfoot(lot).sound(2, 2, sounds) == "dirt");
    constexpr std::uint32_t kTiles = 6, kPoints = kTiles * 4 + 1;
    ts2::terrain::Array2D bare{1, kPoints, kPoints, 1, std::vector<std::uint8_t>(kPoints * kPoints)};
    auto everywhere = bare, corner = bare, spot = bare;
    everywhere.elements.assign(everywhere.elements.size(), 255);
    corner.elements[0] = 1;
    spot.elements[8 * kPoints + 12] = 1;
    lot.flatGrids = {{kFirstPaintMapInstance, everywhere}, {kFirstPaintMapInstance + 1, corner}, {kFirstPaintMapInstance + 2, spot}};
    const PaintsUnderfoot paints(lot);
    CHECK(paints.sound(0, 0, sounds) == "" && paints.sound(1, 1, sounds) == "" && paints.sound(2, 0, sounds) == "dirt");
    for (int y = 0; y < static_cast<int>(kTiles); ++y) {
        for (int x = 2; x < static_cast<int>(kTiles); ++x) {
            CHECK(paints.sound(x, y, sounds) == (x >= 2 && x <= 4 && y >= 1 && y <= 3 ? "gravel" : "dirt"));
        }
    }
    CHECK(paints.sound(-5, 99, sounds) == "dirt" && !paints.sound(5, 5, {}));
    lot.flatGrids[kFirstPaintMapInstance + 1].elements.resize(3);
    lot.flatGrids[kFirstPaintMapInstance + 2] = {1, 3, 3, 1, std::vector<std::uint8_t>(9, 1)};
    CHECK(PaintsUnderfoot(lot).sound(5, 5, sounds) == "dirt");
}

// The build catalog scripts: pattern materials keyed in lowercase, wall styles and roof patterns.
void buildScriptsReadPatternsAndWallStyles() {
    ts2::content::BuildScripts b;
    b.addPatterns("# comment\r\nwallPattern \"deckredwood\"\r\nmaterial \"wall_deckRedwoodAlpha_base\"\r\nnotInCatalog\r\n", true);
    b.addPatterns("floorPattern \"sidewalk\"\nmaterial \"floor_sidewalk\"\n", false);
    b.addPatterns("floorPattern \"Road_Asphalt\"\nroutingCost 4\nfloorPattern \"broken\"\nroutingCost -2\nfloorPattern \"worse\"\nroutingCost nan\n", false);
    b.addPatterns("floorPattern \"deckRedwood\"\nsurfaceType \"wdeck\"\n", false);
    CHECK(b.floorSurfaces == (std::map<std::string, std::string>{{"deckredwood", "wdeck"}}));
    b.addGroundPaints("terrainPaint \"lotTexture-Dirt\"\nterrainTypeSoundSuffix \"grass\"\nterrainPaint \"cliff\"\nbrushWidth 3\n");
    CHECK(b.groundSounds == (std::map<std::string, std::string>{{"lottexture-dirt", "grass"}, {"cliff", ""}}));
    CHECK(b.floorRoutingCosts == (std::map<std::string, float>{{"road_asphalt", 4.0f}}));
    b.addPatterns("wallPattern \"Blank\"\nmaterial \"wall_wallBoard\"\nnotInCatalog\ncrapScore 0.1\ndefault\n", true);
    CHECK(b.defaultWallPattern == "blank" && b.defaultFloorPattern.empty());
    b.addPatterns("floorPattern \"floor_plywoodFoundation\"\nmaterial \"floor_plywoodFoundation\"\nnotInCatalog\ndefault\n", false);
    CHECK(b.defaultFloorPattern == "floor_plywoodfoundation" && b.defaultWallPattern == "blank");
    b.addWallStyles("wall 16\ndefaultPattern \"deckRedwood\"\nwallThickness none\nverticalSpan floorToFloorBasedCeiling\n"
                    "wall 4\nnotRendered\nwall 1\nwallThickness standard\n"
                    "wall 301\nstageWall\nwall 23\nverticalSpan floorToFloor\nmayAttachObjects false\ndeleteTool levelRoom\n"
                    "wall 3\nverticalSpan floorToRoof\ndeleteTools roof partition\n");
    CHECK(b.wallStyles[23].deleteTools == ts2::content::WallStyle::kDeleteLevelRoom &&
          b.wallStyles[3].deleteTools == (ts2::content::WallStyle::kDeleteRoof | ts2::content::WallStyle::kDeletePartition) &&
          b.wallStyles[1].deleteTools == 0x0F);
    CHECK(!b.wallStyles[23].mayAttachObjects && b.wallStyles[301].mayAttachObjects);
    // Room walls (nWorld.GetNumWallSections): drawn and floor to floor. Fences and unknown styles are not.
    CHECK(b.isRoomWall(1) && b.isRoomWall(23));
    CHECK(!b.isRoomWall(4) && !b.isRoomWall(16) && !b.isRoomWall(3) && !b.isRoomWall(301));
    CHECK(!b.isRoomWall(2) && !b.isRoomWall(0x8D0EB171));
    CHECK(b.wallPatterns.at("deckredwood") == "wall_deckRedwoodAlpha_base" && b.floorPatterns.at("sidewalk") == "floor_sidewalk");
    CHECK(!b.wallStyles.at(16).thick && b.wallStyles.at(16).belowFloor && b.wallStyles.at(16).defaultPattern == "deckredwood");
    CHECK(!b.wallStyles.at(4).rendered && b.wallStyles.at(1).thick && !b.wallStyles.at(1).belowFloor);
    CHECK(b.wallStyles.at(3).toRoof && !b.wallStyles.at(1).toRoof && !b.wallStyles.at(16).toRoof);
    // The base game's default roof, pattern 0.
    b.addRoofPatterns("version 1\nroofPattern 0\nrooftop \"roof-manor\"\nrooftopbump \"roof-manor-bump\"\nmayUseBump true\n"
                      "roofunder \"roof-manor-under\"\nroofedges \"roof-manor-edges\"\nrooftrim \"roof-manor-trim\"\nnotInCatalog\ndefault");
    const auto& manor = b.roofPatterns.at(0);
    CHECK(!manor.inCatalog && manor.textIndex == -1);
    b.addRoofPatterns("catalogTextResource build 141\nroofPattern 9\ncatalogTextIndex 4\nnotInCatalog\n");
    CHECK(b.roofPatterns.at(9).texts == (ts2::content::CatalogTextTable{"build", 141}));
    CHECK(!b.roofPatterns.at(9).inCatalog && b.roofPatterns.at(9).textIndex == 4);
    CHECK(manor.top == "roof-manor" && manor.under == "roof-manor-under" && manor.edges == "roof-manor-edges" && manor.trim == "roof-manor-trim");
    CHECK(b.defaultRoofPattern == 0u);
    b.addRoofKinds("version 1\ncatalogTextResource build 140\nbuildTipIndex 15\nroof 5\nroofFloorPattern \"CCC26098\"\n"
                   "thumbnailResource 0x499db772 0xe9261500\ncatalogTextIndex 5\nroof 4\nroofSlope steep\n");
    b.addRoofKinds("version 1\ncatalogTextResource build 140\nroof 26\nroofSlope .35\ncatalogTextIndex 29\nroof 5\nroofFloorPattern \"other\"\n"
                   "thumbnailResource 0x499db772 0xe9261501\ncatalogTextIndex 6\n");
    CHECK((b.roofKindOrder == std::vector<std::uint32_t>{5, 4, 26}));
    const auto& mansard = b.roofKinds.at(5);
    CHECK(mansard.texts == (ts2::content::CatalogTextTable{"build", 140}) && b.roofKinds.size() == 3);
    CHECK(mansard.floorPattern == "ccc26098" && mansard.textIndex == 5 && mansard.tip == 15 && !mansard.slope);
    CHECK(mansard.thumbnailGroup == 0x499DB772 && mansard.thumbnailInstance == 0xE9261500);
    CHECK(!b.roofKinds.at(4).slope && b.roofKinds.at(26).slope == 0.35f && b.roofKinds.at(26).tip == 0);
    // Each deck, foundation, pool and stage product's top floor, by its id.
    b.addPlatforms("version 2\nfoundation 0\nwallStyle 23\nfloorPattern \"floor_plywoodFoundation\"\ndeck 1\nwallStyle 16\n"
                   "floorPattern \"deckDarkRedwood\"\npool 3\nfloorPattern \"floor_poolRoundedLipBlue\"\nstage 4\nfloorPattern \"loftSmallBirchPlanks\"\n");
    CHECK(b.platformFloors.at(0) == "floor_plywoodfoundation" && b.platformFloors.at(1) == "deckdarkredwood");
    CHECK(b.platformFloors.at(3) == "floor_poolroundedlipblue" && b.platformFloors.at(4) == "loftsmallbirchplanks" && b.platformFloors.size() == 4);
    b.addPlatforms("catalogTextResource mydecks 1\ndeck 1\nwallStyle 99\nfloorPattern \"other\"\ndeck 50\nwallStyle 98\n");
    CHECK(b.platforms.at(1).wallStyle == 16 && b.platformFloors.at(1) == "deckdarkredwood" && b.platforms.at(1).texts.file.empty());
    CHECK(b.platforms.at(50).wallStyle == 98 && b.platforms.at(50).texts == (ts2::content::CatalogTextTable{"mydecks", 1}));
    // Fireplaces by id, keys in any case, the text table and tip of the lines above each.
    b.addFireplaces("version 1\ncatalogTextResource build 144\nbuildTipIndex 22\nfireplace 0\nmantle \"Fireplace - Loft - Mantle\"\n"
                    "chimneyhearth \"Fireplace - Loft - Chimney\"\nChimneyTopFP \"Fireplace - Loft - Chimney Cap - Footprint\"\n"
                    "catalogTextIndex 0\ncatalogTextResource build 310\nfireplace 8\nmantle \"Fireplace - Stove - Romantic\"\ncatalogTextIndex 8\n");
    const auto& loft = b.fireplaces.at(0);
    CHECK(loft.mantle == "Fireplace - Loft - Mantle" && loft.chimney == "Fireplace - Loft - Chimney" && loft.top.empty());
    CHECK(loft.topFootprint == "Fireplace - Loft - Chimney Cap - Footprint" && loft.textFile == "build" && loft.textTable == 144);
    CHECK(loft.textIndex == 0 && loft.tip == 22 && b.fireplaces.at(8).textTable == 310 && b.fireplaces.at(8).textIndex == 8);
    // Staircases by id, the first product to give an id keeping it.
    b.addStaircases("version 1\ncatalogTextResource build 139\nbuildTipIndex 8\nmodularStairs 0\nobjectID landing     0xAC400DE1\n"
                    "objectID placeholder 0x0C400DDD\nobjectID step        0x0C400DE0\nobjectID topStep     0xAC400DDE\n"
                    "objectID bottomStep  0xCC7CB8C5\ncatalogTextIndex 1\nmodularStairs 22\nobjectID topStep 0x2CABE323\nnotInCatalog\n");
    b.addStaircases("version 1\nmodularStairs 0\nobjectID topStep 0x12345678\ncatalogTextIndex 9\n");
    const auto& wooden = b.staircases.at(0);
    CHECK(wooden.landing == 0xAC400DE1 && wooden.placeholder == 0x0C400DDD && wooden.step == 0x0C400DE0);
    CHECK(wooden.topStep == 0xAC400DDE && wooden.bottomStep == 0xCC7CB8C5 && wooden.textFile == "build" && wooden.textTable == 139);
    CHECK(wooden.textIndex == 1 && wooden.tip == 8 && wooden.inCatalog && !b.staircases.at(22).inCatalog && b.staircases.size() == 2);
    // Tool proxies by tool id, each block with its own picture, text table, index and tip.
    b.addToolProxies("version 1\nuserToolProxy 0xaae62c5b\nthumbnailResource 0x499db772 0xe9261341\ncatalogTextResource build 128\n"
                     "buildTipIndex 20  # must come before catalogTextIndex\ncatalogTextIndex 2\nuserToolProxy 0xec606749\n"
                     "catalogTextResource build 146\ncatalogTextIndex 0\n");
    const auto& level = b.toolProxies.at(0xAAE62C5B);
    CHECK(level.thumbnailGroup == 0x499DB772 && level.thumbnailInstance == 0xE9261341 && level.textFile == "build" && level.textTable == 128);
    CHECK(level.textIndex == 2 && level.tip == 20 && b.toolProxies.at(0xEC606749).tip == 0 && b.toolProxies.at(0xEC606749).textTable == 146);
    // Sculpt brushes in first-seen order, a later product's brush of the same name replacing it.
    b.addSculptBrushes("version 1\ncatalogTextResource build 128\nsculptBrush \"Raise\"\nprofileTextureID 0x6b96e0a2\n"
                       "operationName \"Raise\"\nsculptBrushStrength 0.0002\nbuildTipIndex 19\ncatalogTextIndex 0\n"
                       "thumbnailResource 0x499db772 0xe9261349\nsculptBrush \"Lower\"\noperationName \"Lower\"\ncatalogTextIndex 1\n");
    b.addSculptBrushes("version 1\ncatalogTextResource build 128\nsculptBrush \"Smooth\"\noperationName \"Smooth\"\n"
                       "sculptBrushStrength 0.00002\ncatalogTextIndex 3\nsculptBrush \"Raise\"\nprofileTextureID 0x6b96e0a2\nsculptBrushStrength 0.0002\n");
    const auto& brushes = b.sculptBrushes;
    using Operation = ts2::content::BuildScripts::SculptBrush::Operation;
    CHECK(brushes.size() == 3 && brushes[0].name == "Raise" && brushes[1].operation == Operation::Lower && brushes[2].operation == Operation::Smooth);
    CHECK(brushes[0].profile == 0x6B96E0A2 && brushes[0].strength == 0.0002f && brushes[0].textIndex == -1 && brushes[2].textTable == 128);

    // Building tips carry over to the products that follow.
    b.addPlatformCatalog("version 2\nbuildTipIndices 4 4\nfoundation 0\ncatalogTextIndices 0 1\nbuildTipIndices 5 5\ndeck 1\n"
                         "catalogTextIndices 2 3\ndeck 2\ncatalogTextIndices 4 5\nbuildTipIndices 23 23\npool 3\ncatalogTextIndex 6\n");
    b.addPlatformCatalog("version 2\nbuildTipIndices 29 29\nstage 4\ncatalogTextIndices 7 8\nbuildTipIndices 35\npool 5\n"
                         "catalogTextIndex 9\nfoundation 0\ncatalogTextIndices 20 21\n");
    const auto& kinds = b.platformCatalog;
    CHECK(kinds.size() == 11 && kinds[0].product == 0 && kinds[1].variant == 1 && kinds[1].textIndex == 1 && kinds[1].tip == 4);
    CHECK(kinds[5].product == 2 && kinds[5].textIndex == 5 && kinds[5].tip == 5 && kinds[7].textIndex == 6 && kinds[7].tip == 23);
    CHECK(kinds[8].kind == ts2::content::BuildScripts::Platform::Kind::Stage && kinds[9].textIndex == 8 && kinds[9].tip == 29);
    CHECK(kinds[10].key == 10 && kinds[10].product == 5 && kinds[10].textIndex == 9 && kinds[10].tip == 35);
    b.addFences("version 1\ncatalogTextResource build 143\nfence 2\nrailModel \"fencePicketRail\"\nnotInCatalog\ndefault\n"
                "fence 7\ncatalogTextIndex 4\n");
    b.addFences("fence 2\ncatalogTextIndex 1\n");
    CHECK(b.fences.size() == 2 && b.fences[0].texts.file == "build" && b.fences[0].texts.table == 143);
    CHECK(b.fences[0].id == 2 && !b.fences[0].inCatalog && b.fences[0].textIndex == -1);
    ts2::content::BuildScripts picket;
    picket.addFences("fence 2\nrailModel \"rail\"\ndiagRailModel \"diagonal\"\npostModel \"post\"\n");
    CHECK(picket.fences.size() == 1 && picket.fences[0].rail == "rail" && picket.fences[0].diagonalRail == "diagonal" && picket.fences[0].post == "post");
    CHECK(b.fences[1].id == 7 && b.fences[1].inCatalog && b.fences[1].textIndex == 4);
}

// The build catalog's sort leaves items of one key in the order the game's does, which isn't the
// order they came in. The expected order is the game's sort run on the same list.
void catalogSortMatchesTheGame() {
    std::vector<int> keys, items;
    for (int i = 0; i < 40; ++i) {
        keys.push_back(i * 7 % 5);
        items.push_back(i);
    }
    ts2::content::catalogSort(items, [&](int i) { return keys[static_cast<std::size_t>(i)]; });
    const std::vector<int> expected{35, 30, 25, 20, 15, 10, 0, 5, 38, 8, 33, 13, 28, 23, 18, 3, 36, 31, 1, 26,
                                    21, 6, 11, 16, 39, 9, 34, 14, 29, 4, 24, 19, 27, 12, 32, 2, 17, 7, 37, 22};
    CHECK(items == expected);
    std::vector<int> few{3, 1, 2}, none;
    ts2::content::catalogSort(few, [](int i) { return i; });
    ts2::content::catalogSort(none, [](int i) { return i; });
    CHECK((few == std::vector<int>{1, 2, 3}) && none.empty());
}

// A click's staircase on a flat two-storey lot builds as the game's saved staircases stand: a landing on
// the top tile, the top step on the top storey, 15 steps down a quarter tile and 0.1875 apart, a cut-out
// on the top storey at each tile's middle step and a landing at the foot turned back.
// The game's brush picks image columns by summing in single precision along a row, so the large brush's
// middle corner takes column 15, not 16, as it did in the game.
void terrainBrushPicksPixelsAsTheGame() {
    ts2::content::BrushImage image;
    image.width = image.height = 32;
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 32; ++x) {
            image.pixels.push_back(static_cast<std::uint8_t>(x));
        }
    }
    std::vector<int> columns;
    int calls = 0;
    ts2::content::stampBrush(image, 10.0f, 20, 20, {1, 1, 60, 60}, [&](std::int32_t x, std::int32_t y, std::uint8_t pixel) {
        ++calls;
        if (y == 20) {
            columns.push_back(x * 100 + pixel);
        }
    });
    CHECK(calls == 100);
    CHECK((columns == std::vector<int>{1500, 1603, 1706, 1809, 1912, 2015, 2119, 2222, 2325, 2428}));
    // The smaller brushes: 5 corners across at radius 5.5 and one at radius 1.
    calls = 0;
    columns.clear();
    ts2::content::stampBrush(image, 5.5f, 20, 20, {1, 1, 60, 60}, [&](std::int32_t x, std::int32_t y, std::uint8_t pixel) {
        ++calls;
        if (y == 20) {
            columns.push_back(x * 100 + pixel);
        }
    });
    CHECK(calls == 25 && (columns == std::vector<int>{1804, 1910, 2016, 2121, 2227}));
    calls = 0;
    ts2::content::stampBrush(image, 1.0f, 20, 20, {1, 1, 60, 60}, [&](std::int32_t, std::int32_t, std::uint8_t pixel) {
        ++calls;
        CHECK(pixel == 16);
    });
    CHECK(calls == 1);
    // Raise and lower move one terrain step for a small strength, smooth keeps flat ground.
    CHECK(ts2::content::raisedHeight(0.0f, 100, 0.0002f, 0.1875f) == 0.1875f);
    CHECK(ts2::content::loweredHeight(0.375f, 255, 0.00002f, 0.1875f) == 0.1875f);
    CHECK(!ts2::content::raisedHeight(0.0f, 0, 0.0002f, 0.1875f));
    CHECK(!ts2::content::smoothedHeight(5, 5, 10.0f, 0.1875f, [](std::int32_t, std::int32_t) { return 0.375f; }));
    CHECK(ts2::content::smoothedHeight(5, 5, 10.0f, 0.1875f, [](std::int32_t x, std::int32_t y) { return x == 5 && y == 5 ? 1.5f : 0.0f; }) ==
          1.125f);
}

void staircaseBuildsAsTheGameDoes() {
    using namespace ts2::content;
    StairWorld w;
    const auto inLot = [](std::int32_t x, std::int32_t y) { return x >= 0 && x < 16 && y >= 0 && y < 16; };
    w.hasFloor = [&](const StairTile& t) { return inLot(t.x, t.y) && (t.level == 0 || !(t.x == 5 && t.y >= 6)); };
    w.cornerHeight = [](const StairTile& c) { return c.level == 1 ? 3.0f : 0.0f; };
    w.floorHeight = [](const StairPoint& p) { return p.level == 1 ? 3.0f : 0.0f; };
    w.tileInLot = [&](const StairTile& t) { return inLot(t.x, t.y) && t.level >= 0 && t.level <= 1; };
    w.cornerInLot = [](const StairTile& c) { return c.x >= 0 && c.x <= 16 && c.y >= 0 && c.y <= 16; };
    w.cornerWet = [](std::int32_t, std::int32_t) { return false; };
    w.stageQuarter = [](const StairTile&, std::uint8_t) { return false; };
    w.stageTile = [](const StairTile&) { return false; };
    w.stageCorner = [](const StairTile&) { return false; };
    w.poolBelow = [](const StairTile&) { return false; };
    w.pieceBlocked = [](std::uint32_t, const StairTile&, int) { return false; };
    w.wallOn = [](float, float, float, float, std::int32_t) { return false; };
    w.roomWalls = [] { return std::vector<StairWorld::Wall>{}; };
    w.cornerMay = [](const StairTile&, float) { return true; };
    w.setCorner = [](const StairTile&, float) {};
    const StairProduct product{1, 2, 3, 4, 5, 45};
    const StairTile top{5, 5, 1};
    CHECK(pickStairEdge(w, top, 2, 0.5f, 0.9f) == 2);
    std::vector<StairPiece> pieces;
    const AddStairPiece add = [&](const StairPiece& p) {
        pieces.push_back(p);
        return true;
    };
    std::vector<StairError> errors;
    CHECK(buildStairsDown(w, product, top, 2, true, &add, errors) && errors.empty());
    CHECK(pieces.size() == 22);
    CHECK(pieces.front().guid == 1 && pieces.front().at.x == 5.5f && pieces.front().at.y == 5.5f && pieces.front().at.level == 1);
    CHECK(pieces[1].guid == 4 && pieces[1].at.y == 6.25f && pieces[1].at.level == 1 && pieces[1].height == 2.8125f && pieces[1].price == 45);
    CHECK(pieces[2].guid == 3 && pieces[2].at.y == 6.5f && pieces[2].at.level == 0 && pieces[2].height == 2.625f && pieces[2].step);
    CHECK(pieces[4].guid == 2 && pieces[4].at.y == 6.75f && pieces[4].at.level == 1 && pieces[4].wallFlags == 0 && !pieces[4].step);
    CHECK(pieces[9].guid == 2 && pieces[9].wallFlags == 0x400);
    const auto& bottom = pieces[pieces.size() - 2];
    CHECK(bottom.guid == 5 && bottom.at.y == 10.0f && bottom.at.level == 0 && bottom.height == 0.0f);
    CHECK(pieces.back().guid == 1 && pieces.back().at.y == 10.5f && pieces.back().facing == 4 && pieces.front().facing == 0);
    // A wall across the run stops it.
    w.roomWalls = [] { return std::vector<StairWorld::Wall>{{4, 8, 7, 8, 0}}; };
    pieces.clear();
    errors.clear();
    CHECK(!buildStairsDown(w, product, top, 2, true, &add, errors) && !errors.empty() && errors.front().code == 0x77);
}

// Animate Sim from the adult list: a Sim reads its own age's list at the same entry, the entry's
// kind dropped from the name, and the adult entry when its age's names nothing the game has.
void animateSimUsesItsAgesList() {
    Instruction animate;
    animate.opcode = 0x006A;
    animate.trueTarget = T;
    animate.falseTarget = E;
    animate.operands[3] = 32;
    animate.operands[6] = 0x81;
    MemoryCodeSource code;
    code.addStrings(kObjectGroup, 0x81, {"a-idle-breatheloop(idle)"});
    code.addStrings(kObjectGroup, 0x8A, {"t-idle-breatheloop(idle)"});
    code.addStrings(kObjectGroup, 0x8B, {""});
    code.addStrings(kObjectGroup, 0x82, {"c-missing(idle)"});
    code.add(kObjectGroup, 0x1000, bhav({animate}));
    ts2::sim::World world;
    world.setAnimationLengths([](const std::string& name) -> std::optional<float> {
        if (name == "a-idle-breatheloop" || name == "t-idle-breatheloop") return 1000.0f;
        return std::nullopt;
    });
    Vm vm(code, {}, &world);
    const auto plays = [&](std::int16_t age) {
        auto& sim = world.create(kObjectGroup, typed(0x51515151, ts2::sim::kPersonType));
        sim.personData[0x3A] = age;
        vm.run(sim, kObjectGroup, 0x1000);
        return sim.animation ? sim.animation->name : std::string();
    };
    CHECK(plays(19) == "a-idle-breatheloop");
    CHECK(plays(16) == "t-idle-breatheloop");
    CHECK(plays(51) == "a-idle-breatheloop");
    CHECK(plays(5) == "a-idle-breatheloop");

    using ts2::content::ageAnimationList;
    using ts2::content::objectClipNames;
    using Names = std::vector<std::string>;
    CHECK((objectClipNames("a2o-plate-grasp", {0, 30}) == Names{"a2o-plate-grasp"}));
    CHECK((objectClipNames("a2o-plate-grasp", {0, 10}) == Names{"c2o-plate-grasp"}));
    CHECK((objectClipNames("c2o-homework-grasp", {0, 30}) == Names{"a2o-homework-grasp"}));
    CHECK((objectClipNames("a2o-plate-grasp", {0, 17}) == Names{"t2o-plate-grasp", "a2o-plate-grasp"}));
    CHECK((objectClipNames("plate-grasp", {0, 60}) == Names{"e2o-plate-grasp", "a2o-plate-grasp"}));
    CHECK((objectClipNames("a2o-ball-grasp", {3, 60}) == Names{"g2o-ball-grasp", "f2o-ball-grasp"}));
    CHECK((objectClipNames("a2o-ball-grasp", {1, 30}) == Names{"d2o-ball-grasp"}));
    CHECK(ageAnimationList(0x81, 0) == 0x91 && ageAnimationList(0x81, 2) == 0x89 && ageAnimationList(0x81, 3) == 0x82 &&
          ageAnimationList(0x81, 15) == 0x82 && ageAnimationList(0x81, 18) == 0x8A && ageAnimationList(0x81, 50) == 0x81 &&
          ageAnimationList(0x81, 51) == 0x8B && ageAnimationList(0x86, 16) == 0x86);
    CHECK(ageAnimationList(0x81, 51, 0, true) == 0x81 && ageAnimationList(0x8D, 30) == 0x8D && ageAnimationList(0x8C, 30, 1) == 0x8C);
    for (const int each : {0x81, 0x8D}) {
        const auto list = static_cast<std::uint8_t>(each);
        CHECK(ageAnimationList(list, 18, 1) == 0x99 && ageAnimationList(list, 30, 1) == 0x8D && ageAnimationList(list, 51, 1) == 0x9C);
        CHECK(ageAnimationList(list, 18, 2) == 0x99 && ageAnimationList(list, 30, 2) == 0x9B && ageAnimationList(list, 51, 2) == 0x9D);
        CHECK(ageAnimationList(list, 18, 3) == 0x9A && ageAnimationList(list, 30, 3) == 0x8C && ageAnimationList(list, 51, 3) == 0x9E);
        CHECK(ageAnimationList(list, 51, 1, true) == 0x8D && ageAnimationList(list, 51, 2, true) == 0x9B);
        CHECK(ageAnimationList(list, 51, 3, true) == 0x8C && ageAnimationList(list, 3, 3, true) == 0x9A);
    }
    CHECK(ageAnimationList(0x8C, 51, 3) == 0x9E && ageAnimationList(0x82, 30, 1) == 0x82);
    const auto prefixes = [](std::int16_t mySpecies, std::int16_t myAge, std::int16_t species, std::int16_t age) {
        std::string all;
        for (const std::string& prefix : ts2::content::socialPrefixes({mySpecies, myAge}, {species, age})) {
            if (const std::string entry = " " + prefix; all.find(entry) == std::string::npos) {
                all += entry;
            }
        }
        return all;
    };
    CHECK(prefixes(0, 30, 0, 3) == " a2c-");
    CHECK(prefixes(0, 60, 0, 17) == " e2t- a2t- e2a- a2a-");
    CHECK(prefixes(1, 30, 0, 3) == " d2c- d2a-");
    CHECK(prefixes(0, 30, 1, 30) == " a2d-");
    CHECK(prefixes(0, 30, 2, 30) == " a2l- a2d-");
    CHECK(prefixes(0, 30, 3, 30) == " a2f- a2l- a2d-");
    CHECK(prefixes(0, 3, 1, 3) == " c2w- c2k- c2l- c2f- c2d-");
    CHECK(prefixes(0, 17, 3, 3) == " t2k- a2k- t2w- a2w- t2f- t2l- t2d- a2f- a2l- a2d-");
    CHECK(prefixes(3, 60, 2, 60) == " g2j- f2j- g2l- f2l- g2f- g2d- f2f- f2d-");
    using ts2::content::objectAnimationList;
    CHECK(objectAnimationList(0, 30) == 0x86 && objectAnimationList(0, 51) == 0x190 && objectAnimationList(0, 16) == 0x191 &&
          objectAnimationList(0, 3) == 0x192 && objectAnimationList(0, 2) == 0x193 && objectAnimationList(0, 1) == 0x194);
    CHECK(objectAnimationList(1, 30) == 0x195 && objectAnimationList(1, 10) == 0x197 && objectAnimationList(1, 60) == 0x19A &&
          objectAnimationList(2, 30) == 0x199 && objectAnimationList(2, 10) == 0x197 && objectAnimationList(2, 60) == 0x19B &&
          objectAnimationList(3, 30) == 0x196 && objectAnimationList(3, 10) == 0x198 && objectAnimationList(3, 60) == 0x19C &&
          objectAnimationList(4, 30) == 0x86 && objectAnimationList(-1, 30) == 0x86);
    CHECK(ts2::content::animationName("a-x(idle)") == "a-x" && ts2::content::animationName("a-x") == "a-x" &&
          ts2::content::animationName("(idle)").empty());
    CHECK(ts2::content::animationName("a-x ") == "a-x" && ts2::content::animationName(" ").empty());
    CHECK(ts2::content::animationName("a-x_anim") == "a-x" && ts2::content::animationName("a-x_anim(idle)") == "a-x" &&
          ts2::content::animationName("a-x_Anim") == "a-x_Anim");
}

void objectsStandOnTheirStoreyWhenGridsStartBelowTheGround() {
    // A one-tile lot whose grids start a level below the ground: -3 there, the ground at 0 and a
    // foundation floor at 0.75.
    ts2::content::Lot lot;
    ts2::array3d::Array3D heights;
    heights.width = heights.height = 2;
    heights.levels = 3;
    heights.elementSize = 4;
    for (const float h : {-3.0f, 0.0f, 0.75f}) {
        for (int corner = 0; corner < 4; ++corner) {
            std::uint8_t bytes[4];
            std::memcpy(bytes, &h, 4);
            heights.elements.insert(heights.elements.end(), bytes, bytes + 4);
        }
    }
    lot.grids.emplace(ts2::content::kFloorHeightGridInstance, heights);
    lot.roomGraph.emplace();
    lot.roomGraph->firstLevel = -1;
    const ts2::scene::Heights grid(lot);
    CHECK(ts2::content::gridLevel(lot, 0) == 0 && grid.tile(ts2::content::gridLevel(lot, 0), 0.5f, 0.5f) == -3.0f);
    CHECK(ts2::content::gridLevel(lot, 1) == 1 && grid.tile(ts2::content::gridLevel(lot, 1), 0.5f, 0.5f) == 0.0f);
    CHECK(ts2::content::gridLevel(lot, 2) == 2 && grid.tile(ts2::content::gridLevel(lot, 2), 0.5f, 0.5f) == 0.75f);
    // Walls, fences and roofs save their level counted from the ground storey (0).
    CHECK(ts2::content::gridIndex(lot, 1) == 2 && ts2::content::gridIndex(lot, -1) == 0);
    // Sun shadows count levels from the ground storey too.
    ts2::array3d::Array3D floors;
    floors.width = floors.height = 1;
    floors.levels = 3;
    floors.elementSize = 8;
    floors.elements.assign(3 * 8, 0);
    lot.grids.emplace(ts2::content::kFloorGridInstance, floors);
    CHECK(ts2::content::groundGridLevel(lot) == 1);
    // The top storey comes from the saved bounds, counted from the ground storey.
    CHECK(ts2::content::topGridLevel(lot) == -1);
    lot.worldBounds.emplace();
    lot.worldBounds->maxLevel = 1;
    CHECK(ts2::content::topGridLevel(lot) == 2);
    lot.worldBounds->maxLevel = 2;  // past the grid in a broken save
    CHECK(ts2::content::topGridLevel(lot) == -1);
    lot.worldBounds.reset();
    const auto shadowIn = ts2::scene::lotshadow::fromLot(lot, {});
    CHECK(shadowIn.levels == 2 && shadowIn.corner(0, 0, 0) == 0.0f && shadowIn.corner(0, 0, 1) == 0.75f);
    auto awnings = floors;
    awnings.elements.assign(3 * 8, 0xFF);
    awnings.elements[2 * 8] = 1;
    lot.grids.emplace(ts2::content::kAwningGridInstance, awnings);
    const auto shaded = ts2::scene::lotshadow::fromLot(lot, {});
    CHECK(shaded.awnings.size() == 1 && shaded.awnings[0].level == 1 && shaded.awnings[0].x == 0 && shaded.awnings[0].y == 0);
    lot.grids.erase(ts2::content::kAwningGridInstance);
    // The lighting's view starts at the ground storey: no grid levels or walls below it.
    lot.roomGraph->points = {{1, 0, 0, -1}, {2, 1, 0, -1}, {3, 0, 0, 0}, {4, 1, 0, 0}};
    lot.roomGraph->walls = {{1, 1, 0, 2, 0}, {2, 3, 0, 4, 0}};
    const auto lit = ts2::content::fromGroundStorey(lot);
    CHECK(lit.grids.at(ts2::content::kFloorGridInstance).levels == 2 && ts2::content::groundGridLevel(lit) == 0);
    CHECK(ts2::scene::Heights(lit).tile(0, 0.5f, 0.5f) == 0.0f && ts2::content::gridLevel(lit, 2) == 1);
    CHECK(lit.roomGraph->firstLevel == 0 && lit.roomGraph->points.size() == 2 && lit.roomGraph->walls.size() == 1 &&
          lit.roomGraph->walls[0].id == 2);
    // Grids starting at the ground storey (most lots), or no room graph at all.
    lot.roomGraph->firstLevel = 0;
    CHECK(ts2::content::gridLevel(lot, 2) == 1);
    lot.roomGraph.reset();
    CHECK(ts2::content::gridLevel(lot, 1) == 0);
    // Broken saved values stay in a safe range.
    lot.roomGraph.emplace();
    lot.roomGraph->firstLevel = std::numeric_limits<std::int32_t>::max();
    CHECK(ts2::content::gridLevel(lot, std::numeric_limits<std::int32_t>::min()) < 0);
    CHECK(grid.tile(ts2::content::gridLevel(lot, std::numeric_limits<std::int32_t>::min()), 0.5f, 0.5f) < -3.0f);
}

void outsideGridCoversUnderFloorsAndRoofs() {
    // Two tiles on three storeys (heights 0, 3, 6), and a deck on storey 1 over the first tile.
    ts2::content::Lot lot;
    ts2::array3d::Array3D heights, surface, floors;
    heights.width = 3;
    heights.height = 2;
    heights.levels = 3;
    heights.elementSize = 4;
    for (const float h : {0.0f, 3.0f, 6.0f}) {
        for (int corner = 0; corner < 6; ++corner) {
            std::uint8_t bytes[4];
            std::memcpy(bytes, &h, 4);
            heights.elements.insert(heights.elements.end(), bytes, bytes + 4);
        }
    }
    surface.width = floors.width = 2;
    surface.height = floors.height = 1;
    surface.levels = floors.levels = 3;
    surface.elementSize = 4;
    floors.elementSize = 8;
    surface.elements.assign(2 * 3 * 4, std::uint8_t{1});
    floors.elements.assign(2 * 3 * 8, std::uint8_t{0});
    std::fill_n(floors.elements.begin() + 2 * 8, 8, std::uint8_t{1});  // storey 1, first tile
    lot.grids.emplace(ts2::content::kFloorHeightGridInstance, heights);
    lot.grids.emplace(ts2::content::kSurfaceGridInstance, surface);
    lot.grids.emplace(ts2::content::kFloorGridInstance, floors);
    const ts2::sim::OutsideGrid open(lot, {});
    CHECK(open.width() == 2 && open.height() == 1 && open.levels() == 3);
    CHECK(open.tile(1, 0, 0) == 0xF && open.tile(0, 0, 0) == 0x10 && open.tile(0, 1, 0) == 0xF && open.tile(1, 1, 0) == 0xF);
    CHECK(open.open(1, 0.5f, 0.5f) == true && open.open(0, 0.5f, 0.5f) == false && !open.open(0, 2.5f, 0.5f) &&
          !open.open(0, std::nanf(""), 0.5f) && !open.open(7, 0.5f, 0.5f));
    ts2::array3d::Array3D rooms;
    rooms.width = 2;
    rooms.height = 1;
    rooms.levels = 3;
    rooms.elementSize = 8;
    for (int quarter = 0; quarter < 2 * 3 * 4; ++quarter) {
        rooms.elements.insert(rooms.elements.end(), {std::uint8_t{1}, std::uint8_t{0}});
    }
    const ts2::sim::OutsideGrid walled(lot, ts2::sim::RoomMap(rooms, 0));
    CHECK(walled.tile(0, 0, 0) == 0 && walled.tile(0, 1, 0) == 0xF && walled.tile(1, 0, 0) == 0xF && walled.tile(1, 1, 0) == 0);
    CHECK(walled.tile(2, 0, 0) == 0);
    // Snow lies on what stands in the open, and under the deck too, as no walls close it off.
    ts2::sim::World world;
    ts2::sim::SimObject thing;
    thing.data.fill(0);
    const ts2::sim::SnowReach snow(lot, world);
    CHECK(snow.open(0, 1.5f, 0.5f) && !snow.open(0, 0.5f, 0.5f) && !snow.open(-1, 0.5f, 0.5f));
    CHECK(!snow.liesOn(world, thing) && !snow.shelters(thing));  // off the lot
    CHECK(snow.unsheltered(0, 1.5f, 0.5f) && !snow.unsheltered(0, 0.5f, 0.5f));
    thing.x = 32768;  // along the lot's y
    thing.y = 3 * 32768;
    CHECK(snow.liesOn(world, thing));
    thing.y = 32768;
    CHECK(snow.liesOn(world, thing));
    CHECK(snow.shelters(thing));
    thing.data[0x3B] = 0x67;
    CHECK(!snow.liesOn(world, thing));
    thing.data[0x3B] = 0;
    thing.data[0x62] = 0x08;
    CHECK(!snow.liesOn(world, thing));
    // A gable over the first tile, its eaves on storey 2, covers the deck. Its overhang doesn't reach the second tile.
    lot.roofs.push_back({1, 0, 0, 2, 1, 1, 2, 3, 0});
    const ts2::sim::OutsideGrid roofed(lot, {});
    CHECK(roofed.tile(1, 0, 0) == 0x10 && roofed.tile(1, 1, 0) == 0xF);
    // A broken roof is left out.
    lot.roofs.back().x1 = std::nanf("");
    CHECK(ts2::sim::OutsideGrid(lot, {}).tile(1, 0, 0) == 0xF);
}

void aDeepPondReachesTheStoreysAboveIt() {
    ts2::content::Lot lot;
    ts2::array3d::Array3D heights, surface, floors;
    heights.width = 3;
    heights.height = 2;
    heights.levels = 3;
    heights.elementSize = 4;
    const auto put = [](std::vector<std::uint8_t>& out, float v) {
        std::uint8_t bytes[4];
        std::memcpy(bytes, &v, 4);
        out.insert(out.end(), bytes, bytes + 4);
    };
    for (const float h : {0.0f, 3.0f, 6.0f}) {
        for (int corner = 0; corner < 6; ++corner) {
            put(heights.elements, h);
        }
    }
    surface.width = floors.width = 2;
    surface.height = floors.height = 1;
    surface.levels = floors.levels = 3;
    surface.elementSize = 4;
    floors.elementSize = 8;
    surface.elements.assign(2 * 3 * 4, std::uint8_t{1});
    floors.elements.assign(2 * 3 * 8, std::uint8_t{0});
    std::fill_n(floors.elements.begin() + 2 * 8, 8, std::uint8_t{1});  // storey 1, first tile
    lot.grids.emplace(ts2::content::kFloorHeightGridInstance, heights);
    lot.grids.emplace(ts2::content::kSurfaceGridInstance, surface);
    lot.grids.emplace(ts2::content::kFloorGridInstance, floors);
    const auto storeyOne = [&](float level) {
        ts2::terrain::Array2D water;
        water.width = 3;
        water.height = 2;
        water.elementSize = 4;
        for (int corner = 0; corner < 6; ++corner) {
            put(water.elements, level);
        }
        lot.flatGrids.insert_or_assign(ts2::content::kWaterHeightGridInstance, water);
        const ts2::sim::OutsideGrid outside(lot, {});
        return std::pair<int, int>{outside.tile(1, 0, 0), outside.tile(1, 1, 0)};
    };
    CHECK((storeyOne(1.0f) == std::pair<int, int>{0xF, 0xF}));
    CHECK((storeyOne(3.5f) == std::pair<int, int>{0x10, 0xF}));
}

void lightFilesAreReadAsTheGame() {
    // Macros, overrides by light name in any case, conditions and state modifiers.
    const auto l = ts2::content::readLightingText(
        "seti lightsOff 0\n"
        "define Four(lightName)\n"
        "  lightAttribOverride &lightName diffusionSourceIntensity 1   # four\n"
        "  lightAttribOverride &{lightName} diffusionSourceFloorIntensityScale .65\n"
        "enddef\n"
        "define Amber(lightName)\n"
        "  lightAttribOverride &lightName diffusionSourceColor (1,0.85,0.7)\n"
        "  lightAttribOverride &lightName color(.5,.6,.7)\n"
        "enddef\n"
        "create Four(MyLamp_light)\n"
        "create Amber (MyLamp_light)\n"
        "lightAttribOverride MyLamp_light diffusionSourceMin (0,.2)\n"
        "lightAttribOverride MyLamp_light diffusionSourceIsDirectional 1\n"
        "if ($lightsOff)\n"
        "  create Four(Hidden_light)\n"
        "else\n"
        "  create Four(Shown_light)\n"
        "endif\n"
        "lightingState day\n"
        "  modifiers insideObjects .8 .7 .35 .5\n"
        "  diffParam insideAmbientColor (.85, .75, .75)\n"
        "  skylight (1, 1, 1) 0.5\n"
        "  portalSaturation 0.6\n"
        "  projectiveShadowStrength 0.73\n"
        "end\n"
        "lightingState dusk : day\n"
        "  modifiers insideObjects 2 3\n"
        "end\n"
        "lightingState dark\n"
        "  skylight (0.2, 0.2, 0.4)\n"
        "end\n"
        "lightingState plain\n"
        "end\n"
        "include \"elsewhere.txt\"\n");
    const auto* lamp = l.light("mylamp_LIGHT");
    CHECK(lamp != nullptr);
    if (lamp) {
        CHECK(lamp->diffusionIntensity == 1.0f && lamp->diffusionFloorScale == 0.65f);
        CHECK((lamp->diffusionColor == std::array<float, 3>{1, 0.85f, 0.7f}));
        CHECK((lamp->color == std::array<float, 3>{0.5f, 0.6f, 0.7f}));
        CHECK((lamp->diffusionMin == std::array<float, 2>{0, 0.2f} && lamp->diffusionDirectional == true));
        CHECK(!lamp->diffusionFalloff);
    }
    CHECK(l.light("hidden_light") == nullptr && l.light("shown_light") != nullptr);
    const auto& day = l.states.at("day").modifiers.at("insideObjects");
    CHECK(day.practicalStrength == 0.8f && day.diffusionStrength == 0.7f && day.practicalFalloff == 0.35f && day.diffusionFalloff == 0.5f);
    const auto& dusk = l.states.at("dusk").modifiers.at("insideObjects");
    CHECK(dusk.practicalStrength == 2 && dusk.diffusionStrength == 3 && dusk.diffusionFalloff == 0.5f);
    CHECK((l.states.at("day").diffParams.at("insideAmbientColor") == std::vector<float>{0.85f, 0.75f, 0.75f}));
    // A skylight line marks the state (its strength may be left out), and states inherit it.
    CHECK(l.states.at("day").hasSkylight && l.states.at("dusk").hasSkylight && l.states.at("dusk").portalSaturation == 0.6f);
    CHECK(l.states.at("dark").hasSkylight && (l.states.at("dark").skylight == std::array<float, 3>{0.2f, 0.2f, 0.4f}));
    CHECK(!l.states.at("plain").hasSkylight && l.states.at("plain").portalSaturation == 1);
    CHECK(l.states.at("dusk").projectiveShadowStrength == 0.73f && l.states.at("plain").projectiveShadowStrength == 1);

    // Macros that create themselves or multiply stop at the limits instead of running away.
    const auto bomb = ts2::content::readLightingText(
        "define A(x)\n create A(&x)\n create A(&x)\n lightAttribOverride &x intensity 1\nenddef\n"
        "create A(boom_light)\n");
    CHECK(bomb.light("boom_light") != nullptr);
    // An argument repeated in the macro's own create grows 8 times per level: lines past 64 KB
    // are left out instead of taking all memory.
    const auto growth = ts2::content::readLightingText(
        "define G(x)\n lightAttribOverride &x intensity 1\n create G(&x&x&x&x&x&x&x&x)\nenddef\n"
        "create G(grow_light)\n");
    CHECK(growth.light("grow_light") != nullptr);
    // Long lines that double at every level stop at the byte budget (64 MB), far short of the
    // lines and line length the other limits allow.
    const std::string wide(30000, 'w');
    const auto doubling = ts2::content::readLightingText(
        "define D(x)\n lightAttribOverride &x intensity 1\n create D(&x)\n create D(&x)\nenddef\n"
        "create D(" + wide + ")\n");
    CHECK(doubling.light(wide) != nullptr);
}

void objectDaylightMatchesTheGame() {
    ts2::content::Lighting lighting;
    auto& day = lighting.states["day"];
    day.skylight = {0.5f, 0.5f, 0.5f};
    day.lights["sun"] = {{1.5f, 1.2f, 2}, {0.97f, 0.94f, 0.83f}, 2};
    day.lights["sky"] = {{-1.5f, -1.2f, 2}, {0.8f, 0.8f, 0.73f}, 0.5f};
    day.lights["fill1"] = {{1, 1, -1}, {1, 0.8f, 0.9f}, 0.5f};
    const auto l = ts2::scene::objectDaylight(lighting);
    CHECK(l && l->lights.size() == 3);
    auto near = [](const std::array<float, 3>& a, std::array<float, 3> b) {
        return std::abs(a[0] - b[0]) < 1e-4f && std::abs(a[1] - b[1]) < 1e-4f && std::abs(a[2] - b[2]) < 1e-4f;
    };
    CHECK(near(l->ambient, {0.5f, 0.5f, 0.5f}));
    CHECK(near(l->lights[0].color, {0.94f, 0.88f, 0.66f}));  // sun
    CHECK(near(l->lights[1].color, {0.25f, 0.15f, 0.2f}));   // fill1
    CHECK(near(l->lights[2].color, {0.15f, 0.15f, 0.115f})); // sky
    CHECK(near(l->lights[0].direction, {0.5409f, 0.4327f, 0.7212f}));
    CHECK(!ts2::scene::objectDaylight(ts2::content::Lighting{}));
    // At night the skylight taken off is the night's: the sun the game drew on a winter lot at 7 pm.
    ts2::content::Lighting::State night;
    night.skylight = {0.1875f, 0.1875f, 0.225f};
    night.lights["sun"] = {{-1.5f, -1, 2}, {0.45f, 0.45f, 1}, 0.6f};
    const auto n = ts2::scene::outdoorLighting(night);
    CHECK(n.lights.size() == 1 && near(n.lights[0].color, {0.1575f, 0.1575f, 0.465f}));

    // Sims outdoors also get simFill1 and simFill2, all sorted by brightness as the game drew them on
    // the Smiths' lot: sun, simFill2, simFill1, fill1, sky.
    day.lights["simFill1"] = {{1, -1.2f, 1}, {1, 0.95f, 0.89f}, 0.5f};
    day.lights["simFill2"] = {{-2, 2, 1}, {1, 0.95f, 0.89f}, 1.75f};
    const auto withSims = ts2::scene::objectDaylight(lighting);
    CHECK(withSims && withSims->lights.size() == 3 && withSims->simLights.size() == 2);
    if (!withSims) return;
    const auto sims = ts2::scene::withSimLights(*withSims);
    CHECK(sims.lights.size() == 5 && sims.simLights.empty());
    if (sims.lights.size() == 5) {
        CHECK(near(sims.lights[0].color, {0.94f, 0.88f, 0.66f}) && near(sims.lights[1].color, {0.875f, 0.7875f, 0.6825f}));
        CHECK(near(sims.lights[2].color, {0.25f, 0.225f, 0.195f}) && near(sims.lights[3].color, {0.25f, 0.15f, 0.2f}));
    }
}

// Packages shared between indexes act as if each index had added them itself: the same resources in
// the same order, the same overrides either way, and each index reading the files on its own.
void sharedPackagesActLikeAddedOnes() {
    namespace fs = std::filesystem;
    using ts2::content::ResourceIndex;
    const fs::path root = fs::temp_directory_path() / ("neots2-shared-test-" + std::to_string(std::random_device{}()));
    fs::create_directories(root);
    constexpr std::uint32_t kType = 0x53545223, kGroup = 0x7FA7DC7C, kOwnGroup = 0x12345;
    auto write = [&](const char* name, std::vector<std::pair<std::pair<std::uint32_t, std::uint32_t>, std::uint8_t>> items) {
        std::vector<testres::Resource> resources;
        for (const auto& [where, mark] : items) {
            resources.push_back({{kType, where.first, where.second, 0}, {mark}});
        }
        const auto bytes = testres::package(resources);
        std::ofstream(root / name, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        return root / name;
    };
    const fs::path base = write("base.package", {{{kGroup, 1}, 10}, {{kGroup, 2}, 11}, {{kGroup, 3}, 12}});
    const fs::path modA = write("a.package", {{{kGroup, 2}, 20}, {{kGroup, 4}, 21}, {{0xFFFFFFFF, 5}, 22}});
    const fs::path modB = write("b.package", {{{kGroup, 4}, 30}, {{kGroup, 6}, 31}});
    const fs::path later = write("later.package", {{{kGroup, 6}, 40}, {{kGroup, 7}, 41}, {{kGroup, 2}, 42}});

    auto mods = std::make_shared<ResourceIndex::SharedPackages>();
    ResourceIndex added, shared, second;
    added.addPackage(base);
    shared.addPackage(base);
    for (const fs::path& mod : {modA, modB}) {
        const ts2::dbpf::Package file(mod);
        added.addIndexed(mod, fs::file_size(mod), file.entries(), kOwnGroup);
        mods->add(mod, fs::file_size(mod), file.entries(), kOwnGroup);
    }
    shared.addShared(mods);
    second.addShared(mods);
    added.addPackage(later);
    shared.addPackage(later);

    CHECK(shared.packageCount() == added.packageCount());
    CHECK(shared.stats().entriesSeen == added.stats().entriesSeen && shared.stats().overridden == added.stats().overridden);
    const auto& expected = added.resources();
    const auto& got = shared.resources();
    CHECK(expected.size() == 7 && got.size() == expected.size());
    if (got.size() == expected.size()) {
        for (std::size_t i = 0; i < got.size(); ++i) {
            CHECK(got[i].entry.key == expected[i].entry.key);
            CHECK(shared.read(got[i]) == added.read(expected[i]));
            CHECK(shared.packagePath(got[i].package) == added.packagePath(expected[i].package));
            const std::size_t number = shared.packageNumber(got[i].package);
            CHECK(number < shared.packageCount() && shared.packagePath(number) == shared.packagePath(got[i].package));
            const auto* found = shared.find(got[i].entry.key);
            CHECK(found != nullptr && shared.read(*found) == shared.read(got[i]));
        }
    }
    // Mods override what came before, and what comes after overrides them. A package's own resources
    // take the group it was given.
    const auto mark = [&](ResourceIndex& index, std::uint32_t group, std::uint32_t instance) {
        const auto* found = index.find({kType, group, instance, 0});
        return found != nullptr ? static_cast<int>(index.read(*found).at(0)) : -1;
    };
    CHECK(mark(shared, kGroup, 2) == 42 && mark(shared, kGroup, 4) == 30 && mark(shared, kGroup, 6) == 40 && mark(shared, kOwnGroup, 5) == 22);
    CHECK(mark(shared, 0xFFFFFFFF, 5) == -1 && mark(shared, kGroup, 99) == -1);
    // Another index taking the same packages doesn't see what the first added.
    CHECK(mark(second, kGroup, 6) == 31 && mark(second, kGroup, 2) == 20 && mark(second, kGroup, 1) == -1 && second.resources().size() == 4);

    // More packages than may stay open at once still read.
    auto many = std::make_shared<ResourceIndex::SharedPackages>();
    for (std::uint32_t i = 0; i < 40; ++i) {
        const std::string name = "many" + std::to_string(i) + ".package";
        const fs::path file = write(name.c_str(), {{{kGroup, 100 + i}, static_cast<std::uint8_t>(i)}});
        const ts2::dbpf::Package read(file);
        many->add(file, fs::file_size(file), read.entries(), kOwnGroup);
    }
    ResourceIndex wide;
    wide.addShared(many);
    bool all = true;
    for (int round = 0; round < 2; ++round) {
        for (std::uint32_t i = 0; i < 40; ++i) {
            all = all && mark(wide, kGroup, 100 + i) == static_cast<int>(i);
        }
    }
    CHECK(all);
    std::error_code ignored;
    wide = ResourceIndex{};
    added = ResourceIndex{};
    shared = ResourceIndex{};
    second = ResourceIndex{};
    fs::remove_all(root, ignored);
}

// A mod's material script takes the blocks over naked Sims away by leaving their texture out.
void censorBlocksFollowTheirMaterial() {
    using ts2::content::drawsCensorBlocks;
    const std::string shipped = "# a \"CensorTexture\"\ndefine CensorCompositingMaterial()\r\n   stage\r\n      texture \"CensorTexture\"\r\n   end\r\nenddef\r\n";
    CHECK(drawsCensorBlocks(shipped) == true);
    CHECK(drawsCensorBlocks("define CensorCompositingMaterial()\n#   texture \"CensorTexture\"\nenddef\nother \"CensorTexture\"\n") == false);
    CHECK(drawsCensorBlocks("#<\ndefine CensorCompositingMaterial()\n#>\ndefine Other()\nenddef") == std::nullopt);
    CHECK(drawsCensorBlocks("define CensorCompositingMaterial()\n#<\n texture \"CensorTexture\"\n#>") == false);
    CHECK(drawsCensorBlocks("") == std::nullopt);
}

void materialScriptsDefineMaterials() {
    ts2::content::ScriptMaterials made;
    ts2::content::readScriptMaterials("materialDefinition \"Rock\"\r\n#   setDefinition Other\r\n   setDefinition StandardMaterial # as before\r\n"
                                      "   addParam stdMatDiffCoef (0.8, 0.7, .5)\r\nend\r\naddParam stray 1\n"
                                      "#<\nmaterialDefinition Hidden\nend\n#>\nmaterialDefinition $made\n setDefinition Null\nend\n",
                                      made);
    CHECK(made.size() == 1 && made.contains("rock"));
    CHECK(made["rock"].type == "StandardMaterial" && made["rock"].properties.size() == 1);
    CHECK(made["rock"].properties["stdMatDiffCoef"] == "0.8,0.7,.5");
    ts2::content::readScriptMaterials("materialDefinition ROCK\n setDefinition Null", made);
    CHECK(made["rock"].type == "Null" && made["rock"].properties.empty());
    ts2::content::readScriptMaterials("materialDefinition", made);
    CHECK(made.size() == 1);
}

void customContentInUseOnALot() {
    ts2::content::Lot lot;
    lot.floorPatterns[1] = {"000004d2", 1};
    lot.wallPatterns[1] = {"0000162e", 1};
    lot.savedWallCoverings.push_back({});
    lot.savedWallCoverings.back().type = 77;
    CHECK(ts2::content::usesCovering(lot, false, 1234) && ts2::content::usesCovering(lot, true, 5678));
    CHECK(!ts2::content::usesCovering(lot, true, 1234) && !ts2::content::usesCovering(lot, false, 5678));
    CHECK(ts2::content::usesFence(lot, 77) && !ts2::content::usesFence(lot, 78));

    ts2::terrain::LotTexture texture;
    texture.paints = {"Gravel", "Clover"};
    lot.terrainTextures = texture;
    ts2::terrain::Array2D bare, laid;
    bare.elements = {0, 0};
    laid.elements = {0, 9};
    lot.flatGrids[ts2::content::kFirstPaintMapInstance] = bare;
    lot.flatGrids[ts2::content::kFirstPaintMapInstance + 1] = laid;
    CHECK(!ts2::content::hasGroundPaint(lot, "gravel") && ts2::content::hasGroundPaint(lot, "clover"));
}

std::vector<std::uint8_t> effectsFile(const std::string& name, std::uint32_t flags) {
    std::vector<std::uint8_t> out;
    const auto put = [&](std::uint32_t v, int bytes) {
        for (int i = 0; i < bytes; ++i) {
            out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
        }
    };
    const auto text = [&](const std::string& s) {
        put(static_cast<std::uint32_t>(s.size()), 4);
        out.insert(out.end(), s.begin(), s.end());
    };
    put(0, 2);
    for (int type = 0; type < ts2::effects::kBlockTypes; ++type) {
        put(0, 4);
    }
    put(3, 2);
    put(1, 4);
    put(flags, 4);
    put(1, 2);
    for (int i = 0; i < 6; ++i) {
        put(0, 4);
    }
    text(name);
    put(0, 4);
    text("end");
    put(0xFFFFFFFF, 4);
    return out;
}

void effectsJoinWithDownloads() {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / ("neots2-effects-test-" + std::to_string(std::random_device{}()));
    fs::create_directories(root);
    const auto save = [&](const char* name, const std::vector<std::uint8_t>& bytes) {
        std::ofstream(root / name, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        return root / name;
    };
    constexpr std::uint32_t kType = ts2::effects::kEffectsType, kGroup = 0xEA5118B1;
    const fs::path high = save("a.package", testres::package({{{kType, kGroup, 9, 0}, effectsFile("glow", 9)}}));
    const fs::path low = save("b.package", testres::package({{{kType, kGroup, 4, 0}, effectsFile("Glow", 4)}, {{kType, kGroup, 5, 0}, {1, 2, 3}}}));
    const fs::path first = save("c.package", testres::package({{{kType, 7, 1, 0}, effectsFile("spark", 1)}}));
    const fs::path replacing = save("d.package", testres::package({{{kType, 7, 1, 0}, effectsFile("smoke", 2)}}));
    ts2::content::useDownloads({high, low, first, replacing});
    ts2::content::EffectsFiles files(root);
    const auto* joined = files.all();
    CHECK(joined != nullptr);
    if (joined != nullptr) {
        const auto* glow = joined->find("glow");
        CHECK(glow != nullptr && glow->flags == 9);
        CHECK(!joined->knows("spark") && joined->knows("smoke"));
    }
    ts2::content::useDownloads({});
    ts2::content::EffectsFiles none(root);
    CHECK(none.all() == nullptr);
    std::error_code ignored;
    fs::remove_all(root, ignored);
}

void downloadedColoursListAndDelete() {
    constexpr std::uint32_t kMaterialOverride = 0x4C697E5A;
    namespace fs = std::filesystem;
    static const fs::path root = fs::temp_directory_path() / ("neots2-delete-test-" + std::to_string(std::random_device{}()));
    fs::create_directories(root);
    constexpr std::uint32_t kGroup = 0x1C050000;
    const auto save = [&](const char* name, const std::vector<std::uint8_t>& bytes) {
        std::ofstream(root / name, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        return root / name;
    };
    const auto colour = [](const std::string& name) {
        const std::string xml = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<cGZPropertySetString>\n"
                                "  <AnyString key=\"modelName\" type=\"0x0b8bea18\">chair_cres</AnyString>\n"
                                "  <AnyString key=\"subsetName\" type=\"0x0b8bea18\">seat</AnyString>\n"
                                "  <AnyString key=\"name\" type=\"0x0b8bea18\">" + name + "</AnyString>\n"
                                "  <AnyString key=\"family\" type=\"0x0b8bea18\">" + name + "-family</AnyString>\n</cGZPropertySetString>\n";
        return std::vector<std::uint8_t>(xml.begin(), xml.end());
    };
    const fs::path red = save("red.package", testres::package({{{kMaterialOverride, kGroup, 1, 0}, colour("red")}}));
    const fs::path blue = save("blue.package", testres::package({{{kMaterialOverride, kGroup, 2, 0}, colour("blue")}}));
    const fs::path shipped = save("shipped.package", testres::package({{{kMaterialOverride, kGroup, 2, 0}, colour("old")}}));
    const fs::path other = save("other.package", testres::package({{{kMaterialOverride, kGroup, 3, 0}, colour("other")}}));
    ts2::content::useDownloads({blue, red});

    ts2::content::ResourceIndex index;
    index.addPackage(shipped);
    CHECK(ts2::content::addDownloads(index) == 2);
    CHECK(index.customPackage({kMaterialOverride, kGroup, 1, 0}) == red);
    CHECK(!index.customPackage({kMaterialOverride, kGroup, 2, 0}));
    CHECK(!index.customPackage({kMaterialOverride, kGroup, 9, 0}));

    CHECK(ts2::content::customSets(kMaterialOverride).size() == 2);
    auto colours = ts2::content::loadRecolourCatalog({});
    const auto* found = colours.find("chair", "seat", "red");
    CHECK(found != nullptr && found->custom == red);

    CHECK(!ts2::content::deleteDownload(other) && fs::exists(other));
    CHECK(!ts2::content::deleteDownload(shipped) && fs::exists(shipped));
    const auto version = ts2::content::downloadsVersion();
    CHECK(ts2::content::deleteDownload(red) && !fs::exists(red) && fs::exists(blue));
    CHECK(ts2::content::downloadsVersion() != version);
    CHECK(ts2::content::downloadDeleted(red) && !ts2::content::downloadDeleted(blue));
    CHECK(!ts2::content::deleteDownload(red));
    const auto* held = index.find({kMaterialOverride, kGroup, 1, 0});
    CHECK(held != nullptr && index.read(*held) == colour("red"));

    std::array<std::size_t, 8> taken{};
    std::vector<std::thread> threads;
    for (std::size_t& count : taken) {
        threads.emplace_back([&count] {
            ts2::content::ResourceIndex own;
            count = ts2::content::addDownloads(own);
        });
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
    CHECK(std::ranges::count(taken, std::size_t{1}) == 8);
    ts2::content::ResourceIndex after;
    CHECK(ts2::content::addDownloads(after) == 1);
    CHECK(ts2::content::customSets(kMaterialOverride).size() == 1);
    colours.removeCustom(red);
    CHECK(colours.find("chair", "seat", "red") == nullptr && colours.find("chair", "seat", "blue") != nullptr);

    ts2::content::useDownloads({});
    std::error_code ec;
    fs::remove_all(root, ec);
}

void downloadsStampChangesWithDownloadsNotWithSaves() {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / ("neots2-stamp-test-" + std::to_string(std::random_device{}()));
    const fs::path mod = root / "Downloads" / "mod.package", script = root / "Downloads" / "lights.nlo";
    const fs::path hood = root / "Neighborhoods" / "N001" / "N001_Neighborhood.package", list = root / "Neighborhoods" / "NeighborhoodManager.package";
    fs::create_directories(mod.parent_path());
    fs::create_directories(hood.parent_path());
    const auto save = [](const fs::path& file, std::uint32_t resources) {
        std::vector<testres::Resource> all;
        for (std::uint32_t i = 0; i < resources; ++i) {
            all.push_back({{1, 2, i, 0}, {1, 2, 3}});
        }
        const auto bytes = testres::package(all);
        std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    };
    const auto stamp = [&] {
        ts2::content::loadDownloads(root, {});
        return ts2::content::downloadsStamp();
    };
    save(mod, 1);
    save(hood, 1);
    save(list, 1);
    const auto first = stamp();
    CHECK(stamp() == first);
    save(hood, 2);
    save(list, 2);
    CHECK(stamp() == first);
    save(mod, 2);
    const auto changed = stamp();
    CHECK(changed != first);
    std::ofstream(script) << "x";
    CHECK(stamp() != changed);

    ts2::content::useDownloads({});
    std::error_code error;
    fs::remove_all(root, error);
}

void downloadedFencesKeepTheirFlags() {
    constexpr std::uint32_t kFence = 0x2CB230B8, kGroup = 0x1C050000;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / ("neots2-fences-test-" + std::to_string(std::random_device{}()));
    fs::create_directories(root);
    const auto fence = [](const std::string& guid, const std::string& flag, const std::string& value) {
        const std::string xml = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<cGZPropertySetString>\n"
                                "  <AnyUint32 key=\"guid\" type=\"0xeb61e4f7\">" + guid + "</AnyUint32>\n"
                                "  <AnyUint32 key=\"" + flag + "\" type=\"0xeb61e4f7\">" + value + "</AnyUint32>\n</cGZPropertySetString>\n";
        return std::vector<std::uint8_t>(xml.begin(), xml.end());
    };
    const auto bytes = testres::package({{{kFence, kGroup, 1, 0}, fence("0x1000", "maywalkover", "1")},
                                         {{kFence, kGroup, 2, 0}, fence("0x2000", "isgreenhouse", "1")},
                                         {{kFence, kGroup, 3, 0}, fence("0x3000", "ishalfwall", "1")},
                                         {{kFence, kGroup, 4, 0}, fence("0x4000", "maywalkover", "0")}});
    const fs::path file = root / "fences.package";
    std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    using Guids = std::set<std::uint32_t>;
    CHECK(ts2::content::loadWalkOverFences({}).empty());
    ts2::content::useDownloads({file});
    CHECK(ts2::content::loadWalkOverFences({}) == Guids{0x1000});
    CHECK(ts2::content::loadGreenhouseFences({}) == Guids{0x2000});
    CHECK(ts2::content::loadFencesWith({}, "ishalfwall") == Guids{0x3000});
    CHECK((ts2::content::loadFencesWith({}, "guid") == Guids{0x1000, 0x2000, 0x3000, 0x4000}));
    ts2::content::useDownloads({});
    CHECK(ts2::content::loadWalkOverFences({}).empty());
    std::error_code ec;
    fs::remove_all(root, ec);
}

void coloursAreListedOnceWhateverTheirFamily() {
    constexpr std::uint32_t kMaterialOverride = 0x4C697E5A, kGroup = 0x1C050000;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / ("neots2-colours-test-" + std::to_string(std::random_device{}()));
    fs::create_directories(root);
    const auto colour = [](const std::string& model, const std::string& name, const std::string& family) {
        const std::string xml = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<cGZPropertySetString>\n"
                                "  <AnyString key=\"modelName\" type=\"0x0b8bea18\">" + model + "</AnyString>\n"
                                "  <AnyString key=\"subsetName\" type=\"0x0b8bea18\">base</AnyString>\n"
                                "  <AnyString key=\"name\" type=\"0x0b8bea18\">" + name + "</AnyString>\n"
                                "  <AnyString key=\"family\" type=\"0x0b8bea18\">" + family + "</AnyString>\n</cGZPropertySetString>\n";
        return std::vector<std::uint8_t>(xml.begin(), xml.end());
    };
    const auto bytes = testres::package({{{kMaterialOverride, kGroup, 1, 0}, colour("drive_cres", "red", "first")},
                                         {{kMaterialOverride, kGroup, 2, 0}, colour("drive_cres", "yellow", "second")},
                                         {{kMaterialOverride, kGroup, 3, 0}, colour("Drive", "Red", "third")},
                                         {{kMaterialOverride, kGroup, 4, 0}, colour("drive_cres", "yellow", "fourth")}});
    std::ofstream(root / "drive.package", std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    ts2::content::useDownloads({root / "drive.package"});
    const auto listed = ts2::content::loadRecolourCatalog({}).materials("drive").size();
    ts2::content::useDownloads({});
    std::error_code ec;
    fs::remove_all(root, ec);
    CHECK(listed == 2);
}

void stripsLeaveCustomColoursOutWhenTheyAreOff() {
    using ts2::content::RecolourStrip;
    const std::vector<RecolourStrip> all{{"seat", {{"m", "seat", "a", "a", {}}, {"m", "seat", "b", "b", "mine.package"}, {"m", "seat", "c", "c", {}}}, 2},
                                         {"legs", {{"m", "legs", "d", "d", "mine.package"}, {"m", "legs", "e", "e", "mine.package"}}, 1},
                                         {"wood", {{"m", "wood", "f", {}, {}, true}, {"m", "wood", "g", "g", "mine.package"}}, 2, {}},
                                         {"cloth", {{"m", "cloth", "h", {}, {}, true}, {"m", "cloth", "i", "i", "mine.package"}}, 0, {}}};
    auto strips = all;
    ts2::content::leaveOutCustomColours(strips);
    CHECK(strips[0].choices.size() == 3 && strips[0].chosen == 2);
    ts2::content::allowCustomContent(false);
    ts2::content::leaveOutCustomColours(strips);
    ts2::content::allowCustomContent(true);
    CHECK(strips[0].choices.size() == 2 && strips[0].chosen == 1 && strips[0].choices[1].material == "c");
    CHECK(strips[1].choices.size() == 1 && strips[1].chosen == 0 && strips[1].choices[0].material == "e");
    CHECK(strips.size() == 3 && strips[2].choices.size() == 1 && strips[2].chosen == 1);
}

void downloadsComeInWindowsOrder() {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / ("neots2-order-test-" + std::to_string(std::random_device{}()));
    const std::vector<std::u8string> expected{u8"abC.package",    u8"abdc.package", u8"ab^c.package",  u8"ab_c.package",      u8"zzAmod.package",
                                              u8"zz_mod.package", u8"[z].package",  u8"_late.package", u8"\u00c9a.package", u8"\u00e9b.package"};
    for (auto name = expected.rbegin(); name != expected.rend(); ++name) {
        testres::writeFile(root / fs::path(*name), testres::package({}));
    }
    std::vector<std::u8string> names;
    for (const auto& path : ts2::content::downloadPackages(root)) {
        names.push_back(path.filename().u8string());
    }
    CHECK(names == expected);
    CHECK(ts2::paths::windowsCapital(u'\u00ff') == u'\u0178' && ts2::paths::windowsCapital(u'\u0451') == u'\u0401' && ts2::paths::windowsCapital(u'\u00f7') == u'\u00f7');
    std::error_code ec;
    fs::remove_all(root, ec);
}

// A save folder's Downloads load as the game loads them: by name, files and folders together, the
// last one winning, with their own resources filed under the group of their file name.
void downloadsLoadInTheGamesOrder() {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / ("neots2-downloads-test-" + std::to_string(std::random_device{}()));
    fs::path downloads = root / "Downloads";
    constexpr std::uint32_t kType = 0x53545223, kUiText = 0x7FA7DC7C;
    auto write = [&](const fs::path& relative, std::uint32_t group, std::uint8_t mark) {
        fs::create_directories((downloads / relative).parent_path());
        const auto bytes = testres::package({{{kType, group, 0x99, 0}, {mark}}});
        std::ofstream(downloads / relative, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    };
    write("mmm_root.package", kUiText, 2);
    write("AAA_folder/in_a.PACKAGE", kUiText, 1);
    write("zzz_folder/deep/in_z.package", kUiText, 3);
    write("Thumbnails/left_out.package", kUiText, 9);
    write("skins.files/left_out.package", kUiText, 9);
    write("skins.sgfiles/left_out.package", kUiText, 9);
    fs::create_directories(downloads / "notes");
    std::ofstream(downloads / "notes" / "readme.txt") << "not a package";

    const auto packages = ts2::content::downloadPackages(root);
    CHECK(packages.size() == 3);
    if (packages.size() == 3) {
        CHECK(packages[0].filename() == "in_a.PACKAGE" && packages[1].filename() == "mmm_root.package" && packages[2].filename() == "in_z.package");
    }

    ts2::content::useDownloads(packages);
    ts2::content::ResourceIndex index;
    CHECK(ts2::content::addDownloads(index) == 3);
    const auto* found = index.find({kType, kUiText, 0x99, 0});
    CHECK(found != nullptr && index.read(*found) == std::vector<std::uint8_t>{3});

    // A package's own resources join the group its file name gives, whatever the letter case.
    CHECK(ts2::content::packageNameGroup("Downloads/UIText.package") == kUiText);
    CHECK(ts2::content::packageNameGroup("uitext.bundle.package") == kUiText);
    write("uitext.package", 0xFFFFFFFF, 4);
    ts2::content::useDownloads({downloads / "uitext.package"});
    ts2::content::ResourceIndex own;
    CHECK(ts2::content::addDownloads(own) == 1);
    const auto* mine = own.find({kType, kUiText, 0x99, 0});
    CHECK(mine != nullptr && own.read(*mine) == std::vector<std::uint8_t>{4});

    // The game refuses a package with index minor version 0. It is left out, and the rest load.
    auto refused = testres::package({{{kType, kUiText, 0x99, 0}, {5}}});
    refused[60] = 0;
    std::ofstream(downloads / "refused.package", std::ios::binary).write(reinterpret_cast<const char*>(refused.data()), static_cast<std::streamsize>(refused.size()));
    ts2::content::useDownloads({downloads / "mmm_root.package", downloads / "refused.package"});
    ts2::content::ResourceIndex rest;
    CHECK(ts2::content::addDownloads(rest) == 1);
    const auto* kept = rest.find({kType, kUiText, 0x99, 0});
    CHECK(kept != nullptr && rest.read(*kept) == std::vector<std::uint8_t>{2});

    CHECK(ts2::content::downloadPackages(root / "no such folder").empty());

    // The game walks the whole save folder, leaving out these folder names at any depth.
    {
        const fs::path keptDownloads = downloads;
        downloads = root / "whole";
        write("Collections/set.package", kUiText, 6);
        write("Downloads/mod.package", kUiText, 6);
        write("Downloads/Lots/left_out.package", kUiText, 9);
        write("Downloads/Characters/left_out.package", kUiText, 9);
        write("LotCatalog/left_out.package", kUiText, 9);
        write("Neighborhoods/N001/N001_Neighborhood.package", kUiText, 6);
        write("Neighborhoods/N001/Characters/left_out.package", kUiText, 9);
        write("Neighborhoods/N001/Lots/left_out.package", kUiText, 9);
        write("Neighborhoods/N001/Thumbnails/left_out.package", kUiText, 9);
        write("SavedSims/part.package", kUiText, 6);
        const auto whole = ts2::content::downloadPackages(downloads);
        CHECK(whole.size() == 4);
        if (whole.size() == 4) {
            CHECK(whole[0].filename() == "set.package" && whole[1].filename() == "mod.package" &&
                  whole[2].filename() == "N001_Neighborhood.package" && whole[3].filename() == "part.package");
        }
        downloads = keptDownloads;
    }

    // A saved index gives the same result without reading a package again, and only a package
    // that changed is read anew.
    const fs::path indexFile = root / "data" / "downloads.index";
    const fs::path other = root / "second";
    downloads = other / "Downloads";
    write("a.package", kUiText, 6);
    write("b.package", kUiText, 7);
    ts2::content::loadDownloads(other, indexFile);
    ts2::content::ResourceIndex first;
    CHECK(ts2::content::addDownloads(first) == 2 && fs::exists(indexFile));
    // A file's own content is not looked at while its size and time match: this one is damaged.
    const auto bTime = fs::last_write_time(downloads / "b.package");
    const auto bSize = fs::file_size(downloads / "b.package");
    {
        std::ofstream broken(downloads / "b.package", std::ios::binary);
        broken << std::string(static_cast<std::size_t>(bSize), 'x');
    }
    fs::last_write_time(downloads / "b.package", bTime);
    ts2::content::loadDownloads(other, indexFile);
    ts2::content::ResourceIndex second;
    CHECK(ts2::content::addDownloads(second) == 2);
    // Once its time changes it is read, refused and left out, and the saved index remembers.
    fs::last_write_time(downloads / "b.package", bTime + std::chrono::hours(1));
    ts2::content::loadDownloads(other, indexFile);
    ts2::content::ResourceIndex third;
    CHECK(ts2::content::addDownloads(third) == 1);
    const auto* left = third.find({kType, kUiText, 0x99, 0});
    CHECK(left != nullptr && third.read(*left) == std::vector<std::uint8_t>{6});

    write("b.package", kUiText, 7);
    CHECK(fs::file_size(downloads / "b.package") == bSize);
    fs::last_write_time(downloads / "b.package", bTime + std::chrono::hours(1));
    for (int start = 0; start < 2; ++start) {
        ts2::content::loadDownloads(other, indexFile);
        ts2::content::ResourceIndex readable;
        CHECK(ts2::content::addDownloads(readable) == 2);
    }
    {
        std::ofstream(downloads / "b.package", std::ios::binary) << "no package";
    }

    // A damaged saved index only means the packages are read again.
    {
        std::ofstream(indexFile, std::ios::binary | std::ios::trunc) << "NDLI damaged";
    }
    ts2::content::loadDownloads(other, indexFile);
    ts2::content::ResourceIndex fourth;
    CHECK(ts2::content::addDownloads(fourth) == 1);

    const ts2::content::IndexedPackage saved{"folder/x.package", 100, -5, true, {{{1, 2, 3, 4}, 96, 4, true, 8}}};
    const auto bytes = ts2::content::writeDownloadIndex(std::span(&saved, 1));
    const auto back = ts2::content::readDownloadIndex(bytes);
    CHECK(back.size() == 1 && back[0].path == saved.path && back[0].size == 100 && back[0].modified == -5 && back[0].usable);
    CHECK(back.size() == 1 && back[0].entries.size() == 1 && back[0].entries[0].key == saved.entries[0].key && back[0].entries[0].compressed && back[0].entries[0].uncompressedSize == 8);
    for (std::size_t cut = 0; cut < bytes.size(); ++cut) {
        CHECK(ts2::content::readDownloadIndex(std::span(bytes).first(cut)).empty());
    }

    ts2::content::useDownloads({});
    std::error_code ignored;
    fs::remove_all(root, ignored);
}

// A Downloads package on a path past Windows' old limit of 260 characters is found and read, and
// its path keeps the form players know.
void downloadsOnLongPathsLoad() {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / ("neots2-longpath-test-" + std::to_string(std::random_device{}()));
    fs::path folder = root / "Downloads";
    while (folder.string().size() < 300) {
        folder /= std::string(40, 'd');
    }
    std::error_code ignored;
    fs::create_directories(ts2::files::longPath(folder), ignored);
    const auto bytes = testres::package({{{0x53545223, 0x7FA7DC7C, 0x99, 0}, {7}}});
    std::ofstream(ts2::files::longPath(folder / "deep.package"), std::ios::binary)
        .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));

    const auto packages = ts2::content::downloadPackages(root);
    CHECK(packages.size() == 1);
    if (packages.size() == 1) {
        CHECK(packages[0].filename() == "deep.package" && packages[0].string().size() > 300 && packages[0].string().rfind("\\\\?\\", 0) != 0);
    }
    ts2::content::useDownloads(packages);
    ts2::content::ResourceIndex index;
    CHECK(ts2::content::addDownloads(index) == 1);
    const auto* found = index.find({0x53545223, 0x7FA7DC7C, 0x99, 0});
    CHECK(found != nullptr && index.read(*found) == std::vector<std::uint8_t>{7});
    ts2::content::useDownloads({});
    // From the deepest folder up, as a short path doesn't reach past the limit.
    for (fs::path at = folder;; at = at.parent_path()) {
        fs::remove_all(ts2::files::longPath(at), ignored);
        if (at == root) {
            break;
        }
    }
    CHECK(!fs::exists(root));
}

// A custom neighborhood decoration in Downloads keeps its catalog entry in its own package, in
// group 0xFFFFFFFF, and the game places it by that entry's guid. Its model name has a group in it.
void downloadsAddNeighborhoodDecorations() {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / ("neots2-hood-decor-test-" + std::to_string(std::random_device{}()));
    fs::create_directories(root / "Downloads" / "Hood");
    auto entry = [](std::uint32_t guid, const char* model) {
        return ts2::propset::writeBinary({{ts2::propset::kStringType, "type", 0, "canh", {}},
                                          {ts2::propset::kUintType, "guid", guid, {}, {}},
                                          {ts2::propset::kStringType, "modelname", 0, model, {}},
                                          {ts2::propset::kStringType, "sort", 0, "landmark", {}}});
    };
    auto write = [&](const char* name, std::uint32_t guid, const char* model) {
        const auto bytes = testres::package({{{0x6D619378, 0xFFFFFFFF, 0x4FB4782F, 0}, entry(guid, model)}});
        std::ofstream(root / "Downloads" / "Hood" / name, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    };
    // Two packages with the same key, as real ones have, each keep their own entry.
    write("dutch.package", 0x7AC2A2D1, "##0x1C050000!dutch01-neighborhoodbuildingres1");
    write("duarn.package", 0x2DB0CF51, "##0x1C050000!duarn01-neighborhoodbuildingres1");

    ts2::content::useDownloads(ts2::content::downloadPackages(root));
    const auto types = ts2::content::neighborhoodObjectTypes({});
    const auto dutch = types.find(0x7AC2A2D1);
    CHECK(dutch != types.end() && dutch->second.model == "##0x1C050000!dutch01-neighborhoodbuildingres1" && dutch->second.sort == "landmark");
    CHECK(!dutch->second.allowedOnLot && !dutch->second.removedByLot && !dutch->second.allowedOnRoad);
    CHECK(types.contains(0x2DB0CF51));

    ts2::content::useDownloads({});
    CHECK(ts2::content::neighborhoodObjectTypes({}).empty());
    std::error_code ignored;
    fs::remove_all(root, ignored);
}

// The decorations bin lists the newest product's entries first, each guid once where it comes
// first, and leaves out entries hidden from the catalog and entries with a sort it doesn't know.
void decorationCatalogOrder() {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / ("neots2-decor-order-test-" + std::to_string(std::random_device{}()));
    auto entry = [](std::uint32_t guid, const char* name, const char* sort, std::uint32_t shown) {
        return ts2::propset::writeBinary({{ts2::propset::kStringType, "name", 0, name, {}},
                                          {ts2::propset::kUintType, "guid", guid, {}, {}},
                                          {ts2::propset::kUintType, "showincatalog", shown, {}, {}},
                                          {ts2::propset::kStringType, "sort", 0, sort, {}}});
    };
    auto pack = [&](const fs::path& folder, const std::vector<testres::Resource>& entries) {
        fs::create_directories(root / folder / "TSData" / "Res" / "Objects");
        std::ofstream(root / folder / "TSData" / "Res" / "Objects" / "objects.package").put('\0');
        const fs::path catalog = root / folder / "TSData" / "Res" / "Catalog" / "CANHObjects";
        fs::create_directories(catalog);
        const auto bytes = testres::package(entries);
        std::ofstream(catalog / "catcanhobjects.bundle.package", std::ios::binary)
            .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    };
    constexpr std::uint32_t kEntry = 0x6D619378;
    pack("Double Deluxe/Base", {{{kEntry, 1, 1, 0}, entry(1, "Birch", "flora", 1)},
                                {{kEntry, 1, 2, 0}, entry(2, "Police Car", "misc", 0)},
                                {{kEntry, 1, 3, 0}, entry(3, "Old Ginko", "flora", 1)},
                                {{kEntry, 1, 4, 0}, entry(5, "Unknown", "nonsense", 1)}});
    pack("Apartment Life", {{{kEntry, 1, 5, 0}, entry(4, "Pond", "FLORA", 1)}, {{kEntry, 1, 6, 0}, entry(3, "Ginko", "flora", 1)}});

    std::vector<std::string> listed;
    for (const auto& e : ts2::content::decorationCatalog(ts2::content::findProducts(root))) {
        listed.push_back(std::to_string(e.guid) + " " + std::to_string(e.sort) + " " + e.name);
    }
    CHECK((listed == std::vector<std::string>{"4 0 Pond", "3 0 Ginko", "1 0 Birch"}));
    std::error_code ignored;
    fs::remove_all(root, ignored);
}

void installedPacksAreFound() {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "neots2-install-test";
    fs::remove_all(root);
    auto pack = [&](const fs::path& folder) {
        fs::create_directories(root / folder / "TSData" / "Res" / "Objects");
        std::ofstream(root / folder / "TSData" / "Res" / "Objects" / "objects.package").put('\0');
    };
    auto codes = [&] {
        std::string out;
        for (const auto& product : ts2::content::findProducts(root)) {
            out += product.code + " ";
        }
        return out;
    };
    for (const char* folder : {"Legacy/Base", "Legacy/EP4", "Legacy/SP8", "Legacy/EP9"}) {
        pack(folder);
    }
    CHECK(codes() == "base ep4 sp8 sp9 ");
    // Base game, Pets (ep4, bit 6), IKEA Home Stuff (sp8, bit 15), Mansion & Garden (sp9, bit 17) and the always-set bit 12.
    CHECK(ts2::content::installedPacksMask(ts2::content::findProducts(root)) == (1u | 1u << 6 | 1u << 15 | 1u << 17 | 0x1000u));
    fs::remove_all(root);
    for (const char* folder : {"Double Deluxe/Base", "Fun with Pets/SP9", "Seasons"}) {
        pack(folder);
    }
    CHECK(codes() == "base ep5 sp9 ");
    fs::remove_all(root);
    for (const char* folder : {"The Sims 2", "The Sims 2 Apartment Life", "The Sims 2 Bon Voyage", "The Sims 2 Celebration! Stuff",
                               "The Sims 2 Family Fun Stuff", "The Sims 2 FreeTime", "The Sims 2 Glamour Life Stuff",
                               "The Sims 2 H&M\xC2\xAE Fashion Stuff", "The Sims 2 IKEA\xC2\xAE Home Stuff",
                               "The Sims 2 Kitchen & Bath Interior Design Stuff", "The Sims 2 Mansion and Garden Stuff",
                               "The Sims 2 Nightlife", "The Sims 2 Open For Business", "The Sims 2 Pets", "The Sims 2 Seasons",
                               "The Sims 2 Teen Style Stuff", "The Sims 2 University"}) {
        pack(fs::path(std::u8string(reinterpret_cast<const char8_t*>(folder))));
    }
    CHECK(codes() == "base ep1 ep2 ep3 sp1 sp2 ep4 ep5 sp4 sp5 ep6 sp6 ep7 sp7 sp8 ep8 sp9 ");
    fs::remove_all(root);
    // Mansion & Garden's sound files say EP9.
    for (const auto& [folder, sound] : {std::pair{"Mine", "TSAudioPackedEP4.ini"}, std::pair{"Other", "tsaudiolocaleep9.INI"},
                                        std::pair{"University", "TSAudioUnpackedSP6.ini"}}) {
        pack(folder);
        fs::create_directories(root / folder / "TSData" / "Sys");
        std::ofstream(root / folder / "TSData" / "Sys" / sound).put('\0');
    }
    CHECK(codes() == "ep4 sp6 sp9 ");
    fs::remove_all(root);
    const fs::path assets = fs::path("Super Collection.app") / "Contents" / "Assets";
    pack(assets);
    CHECK(codes() == "base ");
    CHECK(ts2::content::findProducts(root / assets).at(0).code == "base");
    fs::remove_all(root);
    pack(fs::path("Old.app") / "Contents" / "Home");
    CHECK(codes() == "base ");
    fs::remove_all(root);
    // The Mac App Store edition keeps its packs in Contents/Assets/Expansion Packs, each named by its folder.
    pack(assets);
    for (const char* folder : {"Bon Voyage", "Family Fun Stuff", "Glamour Life Stuff", "Nightlife", "Open for Business", "Pets",
                               "Seasons", "University"}) {
        pack(assets / "Expansion Packs" / folder);
    }
    CHECK(codes() == "base ep1 ep2 ep3 sp1 sp2 ep4 ep5 ep6 ");
    CHECK(ts2::content::findProducts(root / "Super Collection.app").size() == 9);
    fs::remove_all(root);

    // Catalog bundles with objects (the Holiday packs' H05/H06) belong to their product.
    // globalcatbin and the localized bins are not object sources.
    auto file = [&](const fs::path& relative) {
        fs::create_directories((root / relative).parent_path());
        std::ofstream(root / relative).put('\0');
    };
    file("Double Deluxe/Base/TSData/Res/Catalog/Bins/H05.bundle.package");
    file("Double Deluxe/Base/TSData/Res/Catalog/Bins/globalcatbin.bundle.package");
    file("Double Deluxe/Base/TSData/Res/Locale/Japanese/Bins/H05.bundle.package");
    std::vector<std::string> bundles;
    for (const auto& product : ts2::content::findProducts(root)) {
        for (const auto& b : product.objectBundles) {
            bundles.push_back(product.code + " " + b.filename().string());
        }
    }
    CHECK((bundles == std::vector<std::string>{"base H05.bundle.package"}));
    fs::remove_all(root);
}

// A catalog bundle's resource wins over an object package's with the same key, as the Holiday
// snowman's model names do over the Pets car emitter's that share its group.
void catalogBundlesWinOverObjectPackages() {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "neots2-bundle-order-test";
    fs::remove_all(root);
    const ts2::dbpf::ResourceKey key{0x53545223, 0x7F6D32BE, 0x85, 0};
    auto write = [&](const fs::path& relative, std::uint8_t value) {
        fs::create_directories((root / relative).parent_path());
        std::ofstream out(root / relative, std::ios::binary);
        ts2::dbpf::PackageWriter writer(out);
        const std::uint8_t bytes[1] = {value};
        writer.add(key, bytes, false, 1);
        writer.finish(0);
    };
    write("Double Deluxe/Base/TSData/Res/Catalog/Bins/H05.bundle.package", 1);
    write("Double Deluxe/Base/TSData/Res/Objects/objects.package", 2);
    ts2::content::ResourceIndex index;
    for (const auto& path : ts2::content::objectLoadOrder(ts2::content::findProducts(root))) {
        index.addPackage(path);
    }
    const auto* found = index.find(key);
    CHECK(found != nullptr && index.read(*found) == std::vector<std::uint8_t>{1});
    fs::remove_all(root);
}

void packagesAddedToTheCatalogAreRead() {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / ("neots2-added-test-" + std::to_string(std::random_device{}()));
    const fs::path base = root / "Double Deluxe/Base/TSData/Res", seasons = root / "Seasons/TSData/Res";
    const ts2::dbpf::ResourceKey key{0x42484156, 0x7F000001, 0x1000, 0}, newer{0x42484156, 0x7F000001, 0x1001, 0};
    testres::writeFile(base / "Objects/objects.package", testres::package({{{0x42484156, 0x7F000001, 0x1000, 0}, {1}}, {{0x42484156, 0x7F000001, 0x1001, 0}, {1}}}));
    testres::writeFile(seasons / "Objects/objects.package", testres::package({}));
    testres::writeFile(base / "Catalog/zCEP-EXTRA/Deep/fix.package", testres::package({{{0x42484156, 0x7F000001, 0x1000, 0}, {2}}, {{0x42484156, 0x7F000001, 0x1001, 0}, {2}}}));
    testres::writeFile(seasons / "Catalog/b.PACKAGE", testres::package({{{0x42484156, 0x7F000001, 0x1001, 0}, {3}}}));
    testres::writeFile(base / "Catalog/zCEP-EXTRA/broken.package", {'x'});
    testres::writeFile(base / "Catalog/Materials/mine.package", testres::package({}));
    testres::writeFile(base / "Catalog/Materials/materials.package", testres::package({}));
    testres::writeFile(base / "Catalog/Bins/globalcatbin.bundle.package", testres::package({}));
    testres::writeFile(base / "Catalog/Extra.files/loose.package", testres::package({}));
    testres::writeFile(base / "Catalog/readme.txt", {});

    const auto products = ts2::content::findProducts(root);
    std::vector<std::string> names;
    for (const auto& path : ts2::content::addedPackages(products)) {
        names.push_back(path.filename().string());
    }
    CHECK((names == std::vector<std::string>{"mine.package", "broken.package", "fix.package", "b.PACKAGE"}));
    testres::writeFile(seasons / "Catalog/Materials/materials.package", testres::package({}));
    names.clear();
    for (const auto& path : ts2::content::catalogPackages(products, "Materials")) {
        names.push_back(path.filename().string());
    }
    CHECK((names == std::vector<std::string>{"materials.package", "mine.package", "broken.package", "fix.package", "b.PACKAGE", "materials.package"}));

    ts2::content::ResourceIndex index;
    for (const auto& path : ts2::content::objectLoadOrder(products)) {
        index.addPackage(path);
    }
    ts2::content::addAddedPackages(index, products);
    const auto valueOf = [&](const ts2::dbpf::ResourceKey& k) {
        const auto* found = index.find(k);
        return found ? index.read(*found) : std::vector<std::uint8_t>{};
    };
    CHECK(valueOf(key) == std::vector<std::uint8_t>{2} && valueOf(newer) == std::vector<std::uint8_t>{3});
    CHECK(!index.customPackage(key));
    const std::vector<fs::path> both{base / "Catalog/zCEP-EXTRA/Deep/fix.package", seasons / "Catalog/b.PACKAGE"};
    const ts2::content::LastCopies last(both, std::array{key.type});
    CHECK(last.isIn(0, both[0], key) && !last.isIn(0, both[0], newer) && last.isIn(1, both[1], newer));

    const auto colour = [](const std::string& name) {
        const std::string xml = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<cGZPropertySetString>\n"
                                "  <AnyString key=\"modelName\" type=\"0x0b8bea18\">chair_cres</AnyString>\n"
                                "  <AnyString key=\"subsetName\" type=\"0x0b8bea18\">seat</AnyString>\n"
                                "  <AnyString key=\"name\" type=\"0x0b8bea18\">" + name + "</AnyString>\n"
                                "  <AnyString key=\"family\" type=\"0x0b8bea18\">" + name + "-family</AnyString>\n</cGZPropertySetString>\n";
        return std::vector<std::uint8_t>(xml.begin(), xml.end());
    };
    constexpr std::uint32_t kMaterialOverride = 0x4C697E5A;
    testres::writeFile(base / "Sims3D/_EnableColorOptionsMMAT.package",
                       testres::package({{{kMaterialOverride, 0x1C050000, 1, 0}, colour("sims3d")}, {{kMaterialOverride, 0x1C050000, 2, 0}, colour("new")}}));
    testres::writeFile(base / "Sims3D/Chairs.PACKAGE", testres::package({{{kMaterialOverride, 0x1C050000, 3, 0}, colour("early")}, {{kMaterialOverride, 0x1C050000, 4, 0}, colour("capital")}}));
    testres::writeFile(base / "Sims3D/_chairs.package", testres::package({{{kMaterialOverride, 0x1C050000, 3, 0}, colour("late")}}));
    testres::writeFile(base / "Sims3D/Deep/unread.package", testres::package({{{kMaterialOverride, 0x1C050000, 5, 0}, colour("deep")}}));
    testres::writeFile(base / "Catalog/Materials/materials.package", testres::package({{{kMaterialOverride, 0x1C050000, 2, 0}, colour("old")}}));
    testres::writeFile(base / "Catalog/Materials/mine.package", testres::package({{{kMaterialOverride, 0xFFFFFFFF, 1, 0}, colour("mine")}}));
    testres::writeFile(base / "Catalog/zCEP-EXTRA/Deep/fix.package", testres::package({{{kMaterialOverride, 0xFFFFFFFF, 1, 0}, colour("fix")}}));
    const auto colours = ts2::content::loadRecolourCatalog(products);
    for (const char* name : {"old", "early", "deep"}) {
        CHECK(colours.find("chair", "seat", name) == nullptr);
    }
    for (const char* name : {"sims3d", "new", "mine", "fix", "capital", "late"}) {
        const auto* found = colours.find("chair", "seat", name);
        CHECK(found != nullptr && found->custom.empty());
    }
    std::error_code ec;
    fs::remove_all(root, ec);
}

void lotLightingFilesGoOverTheGames() {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / ("neots2-lot-lighting-test-" + std::to_string(std::random_device{}()));
    const auto write = [](const fs::path& path, const std::string& text) { testres::writeFile(path, {text.begin(), text.end()}); };
    const fs::path base = root / "Double Deluxe/Base/TSData/Res", later = root / "Double Deluxe/EP2/TSData/Res";
    for (const fs::path& res : {base, later}) {
        testres::writeFile(res / "Objects/objects.package", testres::package({}));
    }
    write(base / "Lights/Lighting.txt", "set strength 1\nset other 1\nlightingState day\nportalSaturation 0.5\nskylight (1,1,1) 1\nend\n");
    write(later / "Lights/Lighting.txt", "set strength 2\n");
    write(base / "Lights/mine.txt", "set strength 8\n");
    write(later / "Lights/Mine.txt", "set strength 9\nlightingState day\nportalSaturation 1\nend\n");
    write(base / "Lights/old.txt", "set strength 7\n");
    write(base / "secret.txt", "set strength 6\n");

    const auto products = ts2::content::findProducts(root);
    const auto with = [&](std::string_view name) {
        const auto file = ts2::content::lotLightingFile(products, name);
        return ts2::content::readLighting(products, file.value_or(fs::path()));
    };
    CHECK(with("none.txt").number("strength", 0) == 2 && with("old.txt").number("strength", 0) == 7);
    const auto mine = with("mine.TXT");
    CHECK(mine.number("strength", 0) == 9 && mine.number("other", 0) == 1);
    CHECK(mine.states.at("day").portalSaturation == 1 && mine.states.at("day").hasSkylight);
    for (const char* name : {"", "..", "../secret.txt", "..\\secret.txt", "C:secret.txt", "clear"}) {
        CHECK(!ts2::content::lotLightingFile(products, name));
    }
    CHECK(!ts2::content::lotLightingFile(products, std::string(5000, 'a')));
    std::error_code error;
    fs::remove_all(root, error);
}

void downloadedScriptsAddItems() {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / ("neots2-script-mods-test-" + std::to_string(std::random_device{}()));
    const fs::path res = root / "install/Double Deluxe/Base/TSData/Res", mods = root / "user/Downloads";
    const auto write = [](const fs::path& path, const std::string& text) { testres::writeFile(path, {text.begin(), text.end()}); };
    testres::writeFile(res / "Objects/objects.package", testres::package({}));
    write(res / "Catalog/Scripts/fireplaces.txt", "fireplace 3\nmantle \"game\"\n");
    write(res / "Catalog/Scripts/walls.txt", "wall 1\ndefaultPattern \"blank\"\n");
    write(res / "Lights/Lighting.txt", "set strength 1\ndefine Eight(x)\nlightAttribOverride &{x} intensity 1\nenddef\nlightAttribOverride game_light intensity 1\n");
    write(mods / "a/Stairs.TXT", "modularStairs 700\nobjectID landing 0xAC400DE1\nobjectID topStep 0x2\ncatalogTextIndex 4\n");
    write(mods / "a/fire.txt", "fireplace 3\nmantle \"taken\"\nfireplace 9\nmantle \"mine\"\n");
    write(mods / "a/both.txt", "catalogTextResource \"mine\" 5\nfence 201\nrailModel \"rail\"\nfenceArch 202\narchCenterModel \"arch\"\n");
    write(mods / "a/later.txt", "fireplace 9\nfireplace 10\nmantle \"other\"\nfence 0x20\nrailModel \"rail\"\nfence 203\n");
    write(mods / "a/taken.txt", "fence 1\nrailModel \"rail\"\nfence 90\nrailModel \"rail\"\nfenceArch 201\narchCenterModel \"arch\"\n");
    write(mods / "a/walls.txt", "wall 90\ndefaultPattern \"mine\"\nmayCutAway false\nwall 1\nwallThickness none\nwall 4000000000\nwallThickness none\n");
    write(mods / "a/spaced.txt", "create Eight (spaced_light)\nset strength 9\n");
    write(mods / "a/readme.txt", "Fence by me.\nfence 5 is new\nwall 6 is new\nfireplace\nmantle included\nCreate a folder (if needed)\n");
    write(mods / "lamp.nlo", "if (missing)\nlightAttribOverride mine_light intensity 2\n");
    write(mods / "lamp2.txt", "lightAttribOverride other_light intensity 2\nlightAttribOverride game_light intensity 7\nset strength 9\n");
    write(mods / "world.txt", "lightingState day\nend\nset strength 9\n");
    write(root / "user/Config/fence.txt", "fence 300\nrailModel \"rail\"\n");
    ts2::content::loadDownloads(root / "user", {});
    CHECK(ts2::content::downloadTexts().size() == 11);

    const auto products = ts2::content::findProducts(root / "install");
    const auto scripts = ts2::content::loadBuildScripts(products);
    CHECK(scripts.staircases.size() == 1 && scripts.staircases.at(700).landing == 0xAC400DE1 && scripts.staircases.at(700).textTable == 139);
    CHECK(scripts.fireplaces.size() == 3 && scripts.fireplaces.at(3).mantle == "game" && scripts.fireplaces.at(9).mantle == "mine");
    CHECK(scripts.wallStyles.size() == 2 && scripts.wallStyles.at(1).thick && scripts.wallStyles.at(90).texts.table == 129 && !scripts.wallStyles.at(90).cutAway);
    CHECK(scripts.fences.size() == 1 && scripts.fences[0].id == 201 && scripts.fences[0].texts.table == 5);
    CHECK(scripts.arches.size() == 1 && scripts.arches[0].id == 202 && scripts.arches[0].center == "arch");
    const auto lighting = ts2::content::readLighting(products);
    CHECK(lighting.light("game_light") != nullptr && lighting.light("other_light") != nullptr && lighting.light("mine_light") == nullptr);
    CHECK(lighting.light("spaced_light") != nullptr && lighting.light("game_light")->intensity == 1);
    CHECK(lighting.number("strength", 0) == 1);

    ts2::walllayer::setScriptFences({});
    ts2::content::useDownloads({});
    CHECK(ts2::content::downloadedScripts()->staircases.empty());
    std::error_code error;
    fs::remove_all(root, error);
}

void scriptsIncludeFolders() {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / ("neots2-includes-test-" + std::to_string(std::random_device{}()));
    const fs::path res = root / "Double Deluxe/Base/TSData/Res";
    const auto write = [&](const fs::path& path, const std::string& text) { testres::writeFile(res / path, {text.begin(), text.end()}); };
    testres::writeFile(res / "Objects/objects.package", testres::package({}));
    write("Catalog/Scripts/secret.txt", "secret\n");
    write("Catalog/Scripts/s/main.txt", "first\nWILDINCLUDE \"My Folder\\*.*\" SubFolders # all\nsinclude \"none.txt\"\n"
                                        "include \"MAIN.txt\"\nwildInclude \"..\\*.txt\"\ninclude \"../secret.txt\"\nlast");
    write("Catalog/Scripts/s/My Folder/b.txt", "b\n");
    write("Catalog/Scripts/s/My Folder/A", "a");
    write("Catalog/Scripts/s/My Folder/aa/c.txt", "c\n");
    CHECK(ts2::content::readScript(res / "Catalog/Scripts/s/main.txt") == "first\na\nb\nc\nlast\n");
    CHECK(ts2::content::readScript(res / "Catalog/Scripts/s/none.txt").empty());
    CHECK(ts2::content::wildIncludes(res / "Catalog/Scripts/s/main.txt", "my folder/?.TXT", false).size() == 1);

    write("Catalog/Scripts/walls.txt", "catalogTextResource build 129\nwall 1\ndefaultPattern \"blank\"\nwildInclude \"Scriptorium_Walls\\*.*\"\n");
    write("Catalog/Scripts/Scriptorium_Walls/a.txt", "catalogTextResource \"mine\" 5\nwall 900\ndefaultPattern \"mine\"\nwall 1\ndefaultPattern \"taken\"\n"
                                                     "FENCE 201\nRailModel \"rail\"\nWall 902\ndefaultPattern \"after\"\n");
    const auto scripts = ts2::content::loadBuildScripts(ts2::content::findProducts(root));
    CHECK(scripts.wallStyles.size() == 3 && scripts.wallStyles.at(1).defaultPattern == "blank" && scripts.wallStyles.at(1).texts.table == 129);
    CHECK(scripts.wallStyles.at(900).texts.file == "mine" && scripts.wallStyles.at(902).defaultPattern == "after");
    CHECK(scripts.fences.size() == 1 && scripts.fences[0].id == 201 && scripts.fences[0].rail == "rail" && scripts.fences[0].texts.table == 5);

    CHECK(ts2::walllayer::isFence(201) && ts2::walllayer::isFence(2) && !ts2::walllayer::isFence(900) && !ts2::walllayer::isFence(1));
    ts2::walllayer::setScriptFences({});

    write("Lights/Lighting.txt", "wildInclude \"Scriptorium_CustomLights\\*.nlo\"\n");
    write("Lights/Scriptorium_CustomLights/lamp.nlo", "LightAttribOverride mine_light intensity 2\n");
    write("Lights/Scriptorium_CustomLights/lamp.txt", "lightAttribOverride other_light intensity 2\n");
    const auto lighting = ts2::content::readLighting(ts2::content::findProducts(root));
    CHECK(lighting.light("mine_light") != nullptr && lighting.light("other_light") == nullptr);
    std::error_code ec;
    fs::remove_all(root, ec);
}

void aFamilyOfMissingSimsLivesNowhere() {
    const auto folder = std::filesystem::temp_directory_path() / "neots2-missing-members" / "T001";
    const auto file = folder / "T001_Neighborhood.package";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    ts2::sdsc::Record sim;
    sim.neighborId = 4;
    sim.guid = 0x400;
    const auto family = [](std::int32_t lot, std::vector<std::uint32_t> members) {
        ts2::fami::Family f;
        f.lot = f.currentLot = lot;
        f.members = std::move(members);
        return ts2::fami::write(f);
    };
    const auto load = [&](const std::vector<std::uint8_t>& otherSim) {
        testres::writeFile(file, testres::package({{{ts2::sdsc::kType, 0xFFFFFFFF, 4, 0}, ts2::sdsc::writeRecord(sim)},
                                                   {{ts2::sdsc::kType, 0xFFFFFFFF, 5, 0}, otherSim},
                                                   {{ts2::fami::kType, 0xFFFFFFFF, 0, 0}, family(0, {})},
                                                   {{ts2::fami::kType, 0xFFFFFFFF, 1, 0}, family(11, {0x900, 0x400})},
                                                   {{ts2::fami::kType, 0xFFFFFFFF, 2, 0}, family(12, {0x900})},
                                                   {{ts2::fami::kType, 0xFFFFFFFF, 32767, 0}, family(0, {0x900})}}));
        return ts2::content::loadNeighborhood(file);
    };
    ts2::sdsc::Record other = sim;
    other.neighborId = 5;
    other.guid = 0x500;
    const auto hood = load(ts2::sdsc::writeRecord(other));
    CHECK(hood.families.size() == 3 && hood.families.contains(0) && !hood.families.contains(2));
    CHECK(hood.families.at(1).members == std::vector<std::uint32_t>{0x400});
    CHECK(hood.families.at(32767).members.size() == 1);
    CHECK(hood.emptyFamilies == std::set<std::uint32_t>{2});
    {
        ts2::dbpf::Package package{file};
        const auto families = ts2::content::loadFamilies(package);
        CHECK(families.size() == 3 && !families.contains(2) && families.at(1).members.size() == 1);
    }
    const auto unsure = load({1, 2, 3});
    CHECK(unsure.families.size() == 4 && unsure.families.at(1).members.size() == 2 && unsure.emptyFamilies.empty());
    std::filesystem::remove_all(folder);
}

void onlyListedRelationshipsLoad() {
    const auto folder = std::filesystem::temp_directory_path() / "neots2-listed-relationships" / "T001";
    const auto file = folder / "T001_Neighborhood.package";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    ts2::sdsc::Record sim;
    sim.neighborId = 4;
    sim.guid = 0x400;
    sim.relationships = {5};
    testres::writeFile(file, testres::package({{{ts2::sdsc::kType, 0xFFFFFFFF, 4, 0}, ts2::sdsc::writeRecord(sim)},
                                               {{ts2::sdsc::kType, 0xFFFFFFFF, 7, 0}, {1, 2, 3}},
                                               {{ts2::srel::kType, 0xFFFFFFFF, 0x40005, 0}, ts2::srel::writeRecord({{10}})},
                                               {{ts2::srel::kType, 0xFFFFFFFF, 0x40006, 0}, ts2::srel::writeRecord({{20}})},
                                               {{ts2::srel::kType, 0xFFFFFFFF, 0x70004, 0}, ts2::srel::writeRecord({{30}})}}));
    const auto hood = ts2::content::loadNeighborhood(file);
    CHECK(hood.relationships.size() == 2 && hood.relationships.contains({std::int16_t{4}, std::int16_t{5}}));
    CHECK(hood.relationships.contains({std::int16_t{7}, std::int16_t{4}}));
    std::filesystem::remove_all(folder);
}

namespace savefolder {

namespace fs = std::filesystem;

void write(const fs::path& file, const std::string& text) {
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << text;
}

std::string read(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

// A package with a whole header and no resources, then the text.
void ship(const fs::path& file, const std::string& text) {
    std::string header(96, '\0');
    header.replace(0, 5, "DBPF\x01");
    write(file, header + text);
}

std::string shipped(const fs::path& file) {
    const std::string all = read(file);
    return all.size() < 96 ? all : all.substr(96);
}

int count(const fs::path& folder) {
    std::error_code error;
    int n = 0;
    for (fs::recursive_directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
        ++n;
    }
    return n;
}

// Three packs, a folder the install holds beyond the known packs, and a file outside the install.
fs::path makeInstall(const fs::path& root) {
    const fs::path install = root / "install";
    for (const char* pack : {"Double Deluxe/Base", "Seasons", "Apartment Life", "Backup"}) {
        write(install / pack / "TSData/Res/Objects/objects.package", "x");
        write(install / pack / "TSData/Res/UserData/Config/broadcast.ini", pack);
        write(install / pack / "TSData/Res/UserData/Storytelling/story.jpg", pack);
    }
    ship(install / "Double Deluxe/Base/TSData/Res/UserData/Neighborhoods/N001/N001_Neighborhood.package", "n1");
    ship(install / "Seasons/TSData/Res/UserData/Neighborhoods/G001/G001_Neighborhood.package", "g1");
    ship(install / "Backup/TSData/Res/UserData/Neighborhoods/X001/X001_Neighborhood.package", "x1");
    write(install / "Seasons/TSData/Res/UserData/Accessory.cache", "acc");
    write(install / "Seasons/TSData/Res/UserData/properties.txt", "not copied");
    write(root / "outside/secret.txt", "secret");
    return install;
}

// A Windows junction (a folder link anyone can make) at `link`, leading to `target`.
bool junction(const fs::path& link, const fs::path& target) {
#ifdef _WIN32
    fs::create_directories(link.parent_path());
    const std::wstring command = L"cmd /c mklink /J \"" + link.native() + L"\" \"" + target.native() + L"\" >nul";
    return _wsystem(command.c_str()) == 0 && fs::exists(link);
#else
    (void)link;
    (void)target;
    return false;
#endif
}

// Fills the way the game does, with the folder that holds the save folder made and its lock held.
ts2::content::SaveFolderFill fillFolder(const fs::path& install, const fs::path& folder) {
    const fs::path named = ts2::paths::saveFolderPath(folder);
    std::error_code error;
    if (!named.empty()) {
        fs::create_directories(named.parent_path(), error);
    }
    const ts2::paths::SaveFolderLock lock(folder);
    return ts2::content::fillNewSaveFolder(install, lock);
}

void damagedGameFilesFillNoSaveFolder() {
    const fs::path root = fs::temp_directory_path() / ("neots2-save-test-" + std::to_string(std::random_device{}()));
    const fs::path install = makeInstall(root), saves = root / "saves";
    const fs::path sim = install / "Seasons/TSData/Res/UserData/Neighborhoods/G001/Characters/G001_User00001.PACKAGE";
    write(sim, std::string(4096, '\0'));
    fs::create_directories(saves);
    auto fill = fillFolder(install, saves);
    CHECK(!fill.filled && fill.damaged && fill.problem.find("G001_User00001") != std::string::npos);
    CHECK(count(saves) == 0 && !fs::exists(root / "saves.neots2-setup"));

    ship(sim, "sim");
    fill = fillFolder(install, saves);
    CHECK(fill.filled && !fill.damaged && fill.problem.empty());
    CHECK(shipped(saves / "Neighborhoods/G001/Characters/G001_User00001.PACKAGE") == "sim");
    std::error_code error;
    fs::remove_all(root, error);
}

} // namespace savefolder

// An empty save folder gets every known pack's shipped folders, the newest pack's copy of a shared
// file, and Storytelling from the base game only. Nothing comes from outside the install or from
// folders that aren't packs.
void newSaveFolderIsFilledAsTheGame() {
    using namespace savefolder;
    const fs::path root = fs::temp_directory_path() / ("neots2-save-test-" + std::to_string(std::random_device{}()));
    const fs::path install = makeInstall(root);
    const fs::path saves = root / "saves";
    fs::create_directories(saves);
    const bool linked = junction(install / "Seasons/TSData/Res/UserData/Neighborhoods/Link", root / "outside");
    std::vector<fs::path> locked;
    for (const auto& item : fs::recursive_directory_iterator(install)) {
        if (item.path().filename() == "broadcast.ini") {
            locked.push_back(item.path());
            fs::permissions(item.path(), fs::perms::owner_write, fs::perm_options::remove);
        }
    }
    CHECK(locked.size() > 1);

    const auto fill = fillFolder(install, saves);
    for (const fs::path& file : locked) {
        fs::permissions(file, fs::perms::owner_write, fs::perm_options::add);
    }
    CHECK(fill.filled && fill.problem.empty());
    CHECK(shipped(saves / "Neighborhoods/N001/N001_Neighborhood.package") == "n1");
    CHECK(shipped(saves / "Neighborhoods/G001/G001_Neighborhood.package") == "g1");
    CHECK(read(saves / "Config/broadcast.ini") == "Apartment Life");
    CHECK(read(saves / "Storytelling/story.jpg") == "Double Deluxe/Base");
    CHECK(read(saves / "Accessory.cache") == "acc");
    CHECK(fs::is_directory(saves / "Thumbnails") && fs::is_empty(saves / "Thumbnails"));
    CHECK(fs::is_directory(saves / "LotCatalog") && fs::is_empty(saves / "LotCatalog"));
    CHECK(!fs::exists(saves / "Neighborhoods/X001") && !fs::exists(saves / "Neighborhoods/Link"));
    CHECK(!fs::exists(saves / "properties.txt"));
    CHECK(!fs::exists(root / "saves.neots2-setup"));
    CHECK(!ts2::paths::saveFolderBusy(saves));
#ifdef _WIN32
    // Only Windows deletes the lock file when the lock ends. Elsewhere the empty file stays.
    CHECK(!fs::exists(root / "saves.neots2-lock"));
    CHECK(linked);
#endif

    // A second start changes nothing, even where a player changed a file.
    write(saves / "Config/broadcast.ini", "mine");
    const int before = count(saves);
    CHECK(!fillFolder(install, saves).filled);
    CHECK(read(saves / "Config/broadcast.ini") == "mine" && count(saves) == before);
    std::error_code error;
    fs::remove_all(root, error);
}

// Only a missing or empty folder is filled. A folder with anything in it (here a save folder whose
// neighborhoods were moved away) and the original games' own folders are left exactly as they are.
void saveFoldersInUseAreLeftAlone() {
    using namespace savefolder;
    const fs::path root = fs::temp_directory_path() / ("neots2-save-test-" + std::to_string(std::random_device{}()));
    const fs::path install = makeInstall(root);

    const fs::path used = root / "used";
    write(used / "Downloads/chair.package", "cc");
    auto fill = fillFolder(install, used);
    CHECK(!fill.filled && fill.problem.empty() && count(used) == 2);

    const fs::path games = root / "EA Games" / "The Sims 2";
    fill = fillFolder(install, games);
    CHECK(!fill.filled && !fill.problem.empty() && !fs::exists(games));
    fs::create_directories(games);
    fill = fillFolder(install, games / "");
    CHECK(!fill.filled && !fill.problem.empty() && count(games) == 0);

    // A path that only leads into "EA Games" through a junction or from the working folder.
    if (junction(root / "shortcut", root / "EA Games")) {
        fill = fillFolder(install, root / "shortcut" / "The Sims 2");
        CHECK(!fill.filled && !fill.problem.empty() && count(games) == 0);
    }
    const fs::path working = fs::current_path();
    fs::current_path(root / "EA Games");
    fill = fillFolder(install, "the sims 2");
    fs::current_path(working);
    CHECK(!fill.filled && !fill.problem.empty() && count(games) == 0);

    // A save folder moved elsewhere and linked back is played as it is, with nothing put through
    // the link, even when the folder it leads to is empty.
    fs::create_directories(root / "moved");
    if (junction(root / "linked", root / "moved")) {
        CHECK(ts2::paths::inspectSaveFolder(root / "linked") == ts2::paths::SaveFolderState::Linked);
        CHECK(!ts2::paths::lacksNeighborhoods(root / "linked"));
        fill = fillFolder(install, root / "linked");
        CHECK(!fill.filled && fill.problem.empty() && count(root / "moved") == 0);
    }

    // A folder players make in "EA Games" themselves is theirs, and filled as any other.
    CHECK(fillFolder(install, root / "EA Games" / "My Saves").filled);
    CHECK(shipped(root / "EA Games" / "My Saves" / "Neighborhoods/N001/N001_Neighborhood.package") == "n1");

    // Saves are kept apart from the install.
    fill = fillFolder(install, install / "saves");
    CHECK(!fill.filled && !fill.problem.empty() && !fs::exists(install / "saves"));

    const fs::path missing = root / "new" / "saves";
    CHECK(fillFolder(install, missing).filled);
    std::error_code error;
    fs::remove_all(root, error);
}

// Leftovers of a fill that stopped are cleared and the fill done again. A UserData folder that
// leads out of the install stops the fill, and the save folder stays empty.
void stoppedOrBrokenFillsLeaveTheFolderAlone() {
    using namespace savefolder;
    const fs::path root = fs::temp_directory_path() / ("neots2-save-test-" + std::to_string(std::random_device{}()));
    const fs::path install = makeInstall(root);
    const fs::path saves = root / "saves";
    fs::create_directories(saves);
    write(root / "saves.neots2-setup/Collections/half.package", "half");
    write(root / "saves.neots2-setup.neots2-mark", "");
    CHECK(fillFolder(install, saves).filled);
    CHECK(!fs::exists(saves / "Collections/half.package") && !fs::exists(root / "saves.neots2-setup"));
    CHECK(!fs::exists(root / "saves.neots2-setup.neots2-mark") && !fs::exists(saves / ".neots2-staging"));

    // A player's own folder named like a copy folder, without NeoTS2's mark, is never cleared.
    write(root / "kept.neots2-setup/Neighborhoods/N001/N001_Neighborhood.package", "mine");
    const auto kept = fillFolder(install, root / "kept");
    CHECK(!kept.filled && !kept.problem.empty());
    CHECK(read(root / "kept.neots2-setup/Neighborhoods/N001/N001_Neighborhood.package") == "mine");
    CHECK(!fillFolder(install, root / "kept.neots2-setup").filled);

    const fs::path userData = install / "Apartment Life/TSData/Res/UserData";
    std::error_code error;
    fs::remove_all(userData, error);
    write(root / "elsewhere/Neighborhoods/Z001/Z001_Neighborhood.package", "z1");
    if (junction(userData, root / "elsewhere")) {
        const fs::path other = root / "other";
        fs::create_directories(other);
        const auto fill = fillFolder(install, other);
        CHECK(!fill.filled && !fill.problem.empty() && count(other) == 0);
        CHECK(!fs::exists(root / "other.neots2-setup"));
    }
    fs::remove_all(root, error);
}

// A player who removed the base game's neighborhoods from the install and changed a pack's gets
// exactly what the install holds. With no neighborhoods shipped at all, the rest is still copied.
void moddedInstallsAreCopiedAsTheyAre() {
    using namespace savefolder;
    const fs::path root = fs::temp_directory_path() / ("neots2-save-test-" + std::to_string(std::random_device{}()));
    const fs::path install = makeInstall(root);
    std::error_code error;
    fs::remove_all(install / "Double Deluxe/Base/TSData/Res/UserData/Neighborhoods", error);
    ship(install / "Seasons/TSData/Res/UserData/Neighborhoods/G001/G001_Neighborhood.package", "my own");
    const fs::path saves = root / "saves";
    CHECK(fillFolder(install, saves).filled);
    CHECK(!fs::exists(saves / "Neighborhoods/N001"));
    CHECK(shipped(saves / "Neighborhoods/G001/G001_Neighborhood.package") == "my own");

    for (const char* pack : {"Seasons", "Backup"}) {
        fs::remove_all(install / pack / "TSData/Res/UserData/Neighborhoods", error);
    }
    const fs::path bare = root / "bare";
    CHECK(fillFolder(install, bare).filled);
    CHECK(!fs::exists(bare / "Neighborhoods") && read(bare / "Config/broadcast.ini") == "Apartment Life");
    fs::remove_all(root, error);
}

// The packs' thumbnail packages become one package per file name, in the game's pack order. Every
// thumbnail is filed under group 0xFFFFFFFF. A later pack's thumbnail replaces an earlier one with
// the same type and instance when their high instances match or one is 0, and the stored bytes and
// compression stay as shipped.
void thumbnailsAreMergedAsTheGame() {
    using namespace savefolder;
    const fs::path root = fs::temp_directory_path() / ("neots2-save-test-" + std::to_string(std::random_device{}()));
    const fs::path install = makeInstall(root);
    using Key = ts2::dbpf::ResourceKey;
    constexpr std::uint32_t kThumb = 0xAC2950C1;
    struct Shipped {
        Key key;
        std::string bytes;
        bool compressed = false;
    };
    const auto ship = [&](const char* pack, const char* file, const std::vector<Shipped>& resources) {
        const fs::path path = install / pack / "TSData/Res/UserData/Thumbnails" / file;
        fs::create_directories(path.parent_path());
        std::ofstream out(path, std::ios::binary);
        ts2::dbpf::PackageWriter writer(out);
        for (const Shipped& r : resources) {
            writer.add(r.key, std::span(reinterpret_cast<const std::uint8_t*>(r.bytes.data()), r.bytes.size()), r.compressed, 50);
        }
        writer.finish(0);
    };
    write(install / "University Life/EP1/TSData/Res/Objects/objects.package", "x");
    ship("Double Deluxe/Base", "ObjectThumbnails.package", {{{kThumb, 0x6C2A22C3, 1, 0}, "base1"}, {{kThumb, 0x6C2A22C3, 2, 0}, "base2", true}});
    ship("University Life/EP1", "ObjectThumbnails.package", {{{kThumb, 0xFFFFFFFF, 3, 0}, "ep1-3"}});
    ship("Seasons", "objectthumbnails.package",
         {{{kThumb, 0xFFFFFFFF, 3, 0x7F}, "seasons3"}, {{kThumb, 0xFFFFFFFF, 1, 0x55}, "seasons1"}, {{kThumb, 0xFFFFFFFF, 4, 1}, "seasons4"}});
    ship("Apartment Life", "ObjectThumbnails.package", {{{kThumb, 0xFFFFFFFF, 4, 2}, "al4"}});
    ship("Backup", "ObjectThumbnails.package", {{{kThumb, 0xFFFFFFFF, 9, 0}, "not a pack"}});

    const fs::path saves = root / "saves";
    CHECK(fillFolder(install, saves).filled);
    CHECK(count(saves / "Thumbnails") == 1);
    ts2::dbpf::Package merged(saves / "Thumbnails/ObjectThumbnails.package");
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::string> found;
    for (const auto& entry : merged.entries()) {
        if (entry.key.type == kThumb) {
            const auto bytes = merged.readRaw(entry);
            found[{entry.key.instance, entry.key.instanceHigh}] = std::string(bytes.begin(), bytes.end());
            CHECK(entry.key.group == 0xFFFFFFFF);
            CHECK(entry.compressed == (entry.key.instance == 2));
        }
    }
    const std::map<std::pair<std::uint32_t, std::uint32_t>, std::string> expected = {
        {{1, 0x55}, "seasons1"}, {{2, 0}, "base2"}, {{3, 0x7F}, "seasons3"}, {{4, 1}, "seasons4"}, {{4, 2}, "al4"}};
    CHECK(found == expected);
    merged.close();

    // A broken thumbnail package stops the fill, and the save folder stays as it was.
    write(install / "Seasons/TSData/Res/UserData/Thumbnails/CASThumbnails.package", "not a package");
    const fs::path other = root / "other";
    fs::create_directories(other);
    const auto broken = fillFolder(install, other);
    CHECK(!broken.filled && !broken.problem.empty() && count(other) == 0);
    std::error_code error;
    fs::remove_all(root, error);
}

// The packs' shipped lots are numbered from 1 in the game's pack order and each pack's file name
// order. Each lot is kept as it is up to its last used part, with version 1.2 and the pack's game
// number plus 1 in the header at 0x40. Character files follow their lot to its new number.
void lotCatalogIsImportedAsTheGame() {
    using namespace savefolder;
    const fs::path root = fs::temp_directory_path() / ("neots2-save-test-" + std::to_string(std::random_device{}()));
    const fs::path install = makeInstall(root);
    const auto lot = [&](const char* pack, const char* file, const std::string& bytes) {
        const fs::path path = install / pack / "TSData/Res/UserData/LotCatalog" / file;
        fs::create_directories(path.parent_path());
        {
            std::ofstream out(path, std::ios::binary);
            ts2::dbpf::PackageWriter writer(out);
            writer.add({0x0C560F39, 1, 2, 0}, std::span(reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()), false, 0);
            writer.finish(0);
        }
        std::ofstream(path, std::ios::binary | std::ios::app) << "spare";  // bytes past the package's last part
        return path;
    };
    lot("Seasons", "cx_00000002.package", "seasons2");
    lot("Seasons", "cx_00000001.package", "seasons1");
    lot("Double Deluxe/Base", "cx_00000001.package", "base1");
    ship(install / "Seasons/TSData/Res/UserData/LotCatalog/cx_Character_cx_00000002_1234abcd.package", "sim");
    ship(install / "Seasons/TSData/Res/UserData/LotCatalog/cx_Character_cx_00000009_1234abcd.package", "no lot");
    write(install / "Seasons/TSData/Res/UserData/LotCatalog/notes.txt", "not a lot");
    lot("Backup", "cx_00000001.package", "not a pack");

    const fs::path saves = root / "saves";
    CHECK(fillFolder(install, saves).filled);
    const fs::path catalog = saves / "LotCatalog";
    CHECK(count(catalog) == 4);
    const auto check = [&](const char* file, const std::string& bytes, std::uint8_t stamp) {
        const std::string data = read(catalog / file);
        CHECK(data.size() > 0x44 && data.find("spare") == std::string::npos);
        CHECK(data.size() > 8 && data[8] == 2 && data[0x40] == static_cast<char>(stamp) && data[0x42] == 1);
        ts2::dbpf::Package package(catalog / file);
        CHECK(package.entries().size() == 1);
        const auto raw = package.readRaw(package.entries()[0]);
        CHECK(std::string(raw.begin(), raw.end()) == bytes);
    };
    check("cx_00000001.package", "base1", 1);
    check("cx_00000002.package", "seasons1", 8);
    check("cx_00000003.package", "seasons2", 8);
    CHECK(shipped(catalog / "cx_Character_cx_00000003_1234abcd.package") == "sim");

    // A broken lot stops the fill, and the save folder stays as it was.
    write(install / "Seasons/TSData/Res/UserData/LotCatalog/cx_00000005.package", "not a package");
    const fs::path other = root / "other";
    fs::create_directories(other);
    const auto broken = fillFolder(install, other);
    CHECK(!broken.filled && !broken.problem.empty() && count(other) == 0);
    std::error_code error;
    fs::remove_all(root, error);
}

// When the player asks, a save folder with files but no neighborhoods gets the install's shipped ones
// and nothing else changes. A folder with neighborhoods is left alone, and an install that ships
// none leaves the folder as it was.
void neighborhoodsAreAddedOnlyWhenMissing() {
    using namespace savefolder;
    const fs::path root = fs::temp_directory_path() / ("neots2-save-test-" + std::to_string(std::random_device{}()));
    const fs::path install = makeInstall(root);
    const auto add = [&](const fs::path& folder) {
        const ts2::paths::SaveFolderLock lock(folder);
        return ts2::content::addShippedNeighborhoods(install, lock);
    };

    const fs::path missing = root / "missing";
    write(missing / "Downloads/chair.package", "cc");
    CHECK(ts2::paths::lacksNeighborhoods(missing));
    CHECK(add(missing).filled);
    CHECK(shipped(missing / "Neighborhoods/N001/N001_Neighborhood.package") == "n1");
    CHECK(shipped(missing / "Neighborhoods/G001/G001_Neighborhood.package") == "g1");
    CHECK(!fs::exists(missing / "Neighborhoods/X001") && !fs::exists(missing / "Config"));
    CHECK(read(missing / "Downloads/chair.package") == "cc" && count(missing) == 7);
    CHECK(!fs::exists(root / "missing.neots2-neighborhoods") && !ts2::paths::lacksNeighborhoods(missing));

    const fs::path empty = root / "empty";
    write(empty / "Config/userProps.xml", "mine");
    fs::create_directories(empty / "Neighborhoods");
    CHECK(add(empty).filled && shipped(empty / "Neighborhoods/N001/N001_Neighborhood.package") == "n1");
    CHECK(read(empty / "Config/userProps.xml") == "mine");

    const fs::path played = root / "played";
    write(played / "Neighborhoods/N009/N009_Neighborhood.package", "mine");
    CHECK(!ts2::paths::lacksNeighborhoods(played));
    const auto left = add(played);
    CHECK(!left.filled && left.problem.empty() && count(played) == 3);

    std::error_code error;
    for (const char* pack : {"Double Deluxe/Base", "Seasons", "Backup"}) {
        fs::remove_all(install / pack / "TSData/Res/UserData/Neighborhoods", error);
    }
    const fs::path bare = root / "bare";
    write(bare / "Downloads/chair.package", "cc");
    const auto none = add(bare);
    CHECK(!none.filled && !none.problem.empty() && !fs::exists(bare / "Neighborhoods") && count(bare) == 2);
    fs::remove_all(root, error);
}

// One NeoTS2 at a time plays with a save folder, however its path is spelled, and a fill never
// starts on a folder another NeoTS2 holds.
void oneNeoTS2PerSaveFolder() {
    using namespace savefolder;
    const fs::path root = fs::temp_directory_path() / ("neots2-save-test-" + std::to_string(std::random_device{}()));
    const fs::path install = makeInstall(root);
    const fs::path saves = root / "saves";
    fs::create_directories(saves);
    {
        const ts2::paths::SaveFolderLock first(saves);
        CHECK(first.held() && !first.busy() && first.folder() == saves);
        const ts2::paths::SaveFolderLock again(saves / "");
        CHECK(!again.held() && again.busy());
        CHECK(!ts2::content::fillNewSaveFolder(install, again).filled && fs::is_empty(saves));
#ifdef _WIN32
        CHECK(ts2::paths::SaveFolderLock(root / "SAVES").busy());
        if (junction(root / "link", saves)) {
            CHECK(ts2::paths::SaveFolderLock(root / "link").busy());
        }
#endif
    }
    CHECK(fillFolder(install, saves).filled);
#ifdef _WIN32
    // Held the way another program would hold it: open, shared with no one.
    int held = -1;
    _wsopen_s(&held, (root / "other.neots2-lock").c_str(), _O_CREAT | _O_WRONLY, _SH_DENYRW, _S_IREAD | _S_IWRITE);
    CHECK(held != -1);
    const auto blocked = fillFolder(install, root / "other");
    CHECK(!blocked.filled && !blocked.problem.empty() && !fs::exists(root / "other"));
    _close(held);
#endif
    // Anything but a plain file where the lock goes is never used as one.
    fs::create_directories(root / "odd.neots2-lock");
    const ts2::paths::SaveFolderLock odd(root / "odd");
    CHECK(!odd.held() && !odd.busy());
    std::error_code error;
    fs::remove_all(root, error);
}

void lotNumberComesFromThePackageName() {
    CHECK(ts2::content::lotNumber("Neighborhoods/N001/Lots/N001_Lot18.package") == 18);
    CHECK(ts2::content::lotNumber("N002_Lot7.package") == 7);
    CHECK(!ts2::content::lotNumber("N001_Lot.package"));
    CHECK(!ts2::content::lotNumber("N001_Lot1x.package"));
    CHECK(!ts2::content::lotNumber("N001_Neighborhood.package"));
    CHECK(!ts2::content::lotNumber("N001_Lot12345678901.package"));  // too long to be a lot number
}

void characterFilesIgnoreAppleDoubleSidecars() {
    const std::filesystem::path root = std::filesystem::temp_directory_path() / ("neots2-character-files-" + std::to_string(std::random_device{}()));
    const std::filesystem::path neighborhood = root / "Neighborhoods/N001";
    const std::filesystem::path characters = neighborhood / "Characters";
    const auto write = [](const std::filesystem::path& file, const std::string& text) {
        std::filesystem::create_directories(file.parent_path());
        std::ofstream output(file, std::ios::binary);
        output.write(text.data(), static_cast<std::streamsize>(text.size()));
    };
    write(characters / "N001_User00000.package", "a real package would be here");
    write(characters / "._N001_User00000.package", std::string{"\x00\x05\x16\x07", 4});
    write(characters / "._N001_User00001.package", "not an AppleDouble file");
    write(characters / "note.txt", "not a package");
    // Names the system's code page can't hold are read too, a sidecar among them.
    const std::filesystem::path wide = characters / std::filesystem::path(u8"N001_User\u4E2D.package");
    write(wide, "a real package would be here");
    write(characters / std::filesystem::path(u8"._\u4E2D.package"), std::string{"\x00\x05\x16\x07", 4});
    const auto files = ts2::content::characterFiles(neighborhood);
    CHECK(files.size() == 3);
    CHECK(std::find(files.begin(), files.end(), characters / "N001_User00000.package") != files.end());
    CHECK(std::find(files.begin(), files.end(), characters / "._N001_User00001.package") != files.end());
    CHECK(std::find(files.begin(), files.end(), wide) != files.end());
    std::error_code error;
    std::filesystem::remove_all(root, error);
}

void resourceIndexLeavesOutAppleDoubleSidecars() {
    const std::filesystem::path root = std::filesystem::temp_directory_path() / ("neots2-sidecar-index-" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(root);
    const ts2::dbpf::ResourceKey key{0xAC2950C1, 0x6C2A22C3, 1, 0};
    {
        std::ofstream out(root / "objects.package", std::ios::binary);
        ts2::dbpf::PackageWriter writer(out);
        const std::string bytes = "resource";
        writer.add(key, std::span(reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()), false, 0);
        writer.finish(0);
        std::ofstream sidecar(root / "._objects.package", std::ios::binary);
        sidecar.write("\x00\x05\x16\x07", 4);
    }
    ts2::content::ResourceIndex index;
    CHECK(!index.addPackage(root / "._objects.package"));
    CHECK(index.addPackage(root / "objects.package"));
    CHECK(index.packageCount() == 1 && index.packagePath(0) == root / "objects.package");
    const auto* found = index.find(key);
    CHECK(found && found->package == 0);
    std::error_code error;
    std::filesystem::remove_all(root, error);
}

// An object definition in an override package replaces the definition of the same GUID, read
// before or after it, so the type runs the code of the override's group. A multi-tile master and its
// parts move with it. An override whose GUID nothing else defines is left out.
void overridesReplaceDefinitionsOfTheirGuid() {
    const std::filesystem::path root = std::filesystem::temp_directory_path() / ("neots2-overrides-" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(root);
    constexpr std::uint32_t kOld = 0x7F000001, kNew = 0x7F000002;
    constexpr std::uint32_t kPhone = 0x4C7C5B50, kMaster = 0x13BB746A, kPart = 0xF3BB7466, kUnknown = 0x12121212;
    constexpr std::uint32_t kPlainMaster = 0x0A000021, kPlainPart = 0x0A000022, kPlainFirst = 0x0A000023;
    const auto definition = [](std::uint32_t guid, std::uint16_t type, std::uint16_t multiTile, std::uint16_t subIndex) {
        std::vector<std::uint8_t> bytes(64 + 2 * 0x48, 0);
        const auto set = [&](std::size_t field, std::uint16_t v) {
            bytes[64 + 2 * field] = static_cast<std::uint8_t>(v);
            bytes[64 + 2 * field + 1] = static_cast<std::uint8_t>(v >> 8);
        };
        set(ts2::objd::field::kType, type);
        set(ts2::objd::field::kGuid1, static_cast<std::uint16_t>(guid));
        set(ts2::objd::field::kGuid2, static_cast<std::uint16_t>(guid >> 16));
        set(ts2::objd::field::kMultiTileMasterId, multiTile);
        set(ts2::objd::field::kMultiTileSubIndex, subIndex);
        set(0x3F, multiTile == 1 && subIndex == 0 ? 1 : 0);  // the lead part, which object 2 has none of
        return bytes;
    };
    const auto write = [&](const char* name, std::uint32_t group, std::uint16_t phoneType, bool unknown) {
        std::ofstream out(root / name, std::ios::binary);
        ts2::dbpf::PackageWriter writer(out);
        writer.add({ts2::types::kObjectDefinition, group, 0x41A7, 0}, definition(kPhone, phoneType, 0, 0), false, 0);
        writer.add({ts2::types::kObjectDefinition, group, 0x41A8, 0}, definition(kMaster, 4, 1, 0xFFFF), false, 0);
        writer.add({ts2::types::kObjectDefinition, group, 0x41A9, 0}, definition(kPart, 4, 1, 0), false, 0);
        writer.add({ts2::types::kObjectDefinition, group, 0x41B0, 0}, definition(kPlainMaster, 4, 2, 0xFFFF), false, 0);
        writer.add({ts2::types::kObjectDefinition, group, 0x41B1, 0}, definition(kPlainPart, 4, 2, 1), false, 0);
        writer.add({ts2::types::kObjectDefinition, group, 0x41B2, 0}, definition(kPlainFirst, 4, 2, 0), false, 0);
        if (unknown) {
            writer.add({ts2::types::kObjectDefinition, group, 0x41AA, 0}, definition(kUnknown, 4, 0, 0), false, 0);
        }
        writer.finish(0);
    };
    write("overrides.package", kNew, 4, true);
    write("objects.package", kOld, 7, false);
    {
        ts2::content::ResourceIndex index;
        CHECK(index.addPackage(root / "overrides.package"));
        CHECK(index.addPackage(root / "objects.package"));
        ts2::sim::IndexCodeSource code(index);
        code.setOverridePackages([](std::size_t package) { return package == 0; });
        const auto* phone = code.objectType(kPhone);
        CHECK(phone != nullptr && phone->group == kNew && phone->definition.field(ts2::objd::field::kType) == 4);
        CHECK(code.objectType(kUnknown) == nullptr);
        const auto* master = code.objectType(kMaster);
        const auto parts = master != nullptr ? code.multiTileParts(*master) : std::vector<const ts2::sim::ObjectType*>{};
        CHECK(master != nullptr && master->group == kNew && parts.size() == 1 && parts[0] == code.objectType(kPart));
        CHECK(parts.size() == 1 && parts[0]->group == kNew && code.multiTileMaster(*parts[0]) == master);
        CHECK(std::ranges::count(code.objectDefinitionGuids(), kPhone) == 1);
        // Without a part marked as lead, the one on the first tile leads.
        const auto* plain = code.objectType(kPlainMaster);
        const auto plainParts = plain != nullptr ? code.multiTileParts(*plain) : std::vector<const ts2::sim::ObjectType*>{};
        CHECK(plainParts.size() == 2 && plainParts[0] == code.objectType(kPlainFirst));
    }
    std::error_code error;
    std::filesystem::remove_all(root, error);
}

// The names of things in the game's data are read in US English whatever language the game is in. Only
// the texts the player sees are in its language.
void dataNamesStayEnglish() {
    const std::filesystem::path root = std::filesystem::temp_directory_path() / ("neots2-data-names-" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(root);
    constexpr std::uint32_t kBoard = 0x7F5BA5F7;
    constexpr std::uint16_t kObjectAnimations = 0x86;
    constexpr std::uint8_t kEnglish = 1, kPortuguese = 35;
    {
        ts2::str::Record names;
        names.entries = {{kEnglish, "o2a-divingBoard-dive", "in English"}, {kEnglish, "o2a-divingBoard-loop", ""},
                         {kPortuguese, "a2o-divingBoard-dive", "in Portuguese"}};
        std::ofstream out(root / "board.package", std::ios::binary);
        ts2::dbpf::PackageWriter writer(out);
        writer.add({ts2::types::kStringTable, kBoard, kObjectAnimations, 0}, ts2::str::writeRecord(names), false, 0);
        writer.finish(0);
    }
    const std::uint8_t before = ts2::str::textLanguage();
    ts2::str::setTextLanguage(kPortuguese);
    {
        ts2::content::ResourceIndex index;
        CHECK(index.addPackage(root / "board.package"));
        ts2::sim::IndexCodeSource code(index);
        CHECK(code.string(kBoard, kObjectAnimations, 0) == "a2o-divingBoard-dive");
        CHECK(code.dataName(kBoard, kObjectAnimations, 0) == "o2a-divingBoard-dive");
        CHECK(code.dataName(kBoard, kObjectAnimations, 1) == "o2a-divingBoard-loop" && !code.dataName(kBoard, kObjectAnimations, 2));
        CHECK(code.stringDescription(kBoard, kObjectAnimations, 0) == "in English");
    }
    ts2::str::setTextLanguage(before);
    std::error_code error;
    std::filesystem::remove_all(root, error);
}

// A Sim of a character file runs the trees of the NPC template (OBJD type 0x10) it was made from
// (OBJD 0x46-0x47), for people, pets and NPCs, even when its character file carries trees of its
// own. One made from an ordinary Sim type keeps its own. TemplatePerson stands in when that template
// has none. A Sim whose template is missing keeps its own trees. A Sim type the game's own packages
// define (an NPC such as Santa) keeps its own trees and interaction table. Other objects without
// trees get none.
void simsRunTheirTemplatesTrees() {
    const std::filesystem::path root = std::filesystem::temp_directory_path() / ("neots2-person-trees-" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(root);
    constexpr std::uint32_t kTemplate = 0x7FEDFE16, kSim = 0x7F1A1C8E, kChair = 0x7F000123;
    constexpr std::uint32_t kDogTemplate = 0x7F593B25, kDog = 0x7F1A1C8F, kLoneSim = 0x7F1A1C90, kOwnSim = 0x7F1A1C91;
    constexpr std::uint32_t kTemplatePersonGuid = 0x7FD96B54, kSmallDogGuid = 0x111D8FFF, kNpc = 0x7F10F98A;
    constexpr std::uint32_t kHelper = 0x7F1A1C92;
    const auto definition = [](std::uint32_t guid, std::uint16_t type, std::uint32_t original) {
        std::vector<std::uint8_t> bytes(64 + 2 * 0x48, 0);
        const auto set = [&](std::size_t field, std::uint16_t v) {
            bytes[64 + 2 * field] = static_cast<std::uint8_t>(v);
            bytes[64 + 2 * field + 1] = static_cast<std::uint8_t>(v >> 8);
        };
        set(ts2::objd::field::kType, type);
        set(ts2::objd::field::kGuid1, static_cast<std::uint16_t>(guid));
        set(ts2::objd::field::kGuid2, static_cast<std::uint16_t>(guid >> 16));
        set(0x46, static_cast<std::uint16_t>(original));
        set(0x47, static_cast<std::uint16_t>(original >> 16));
        return bytes;
    };
    std::vector<std::uint8_t> tree(64 + 12, 0);
    tree[64] = 0x00;
    tree[65] = 0x80;  // format 0x8000, no instructions
    {
        std::ofstream out(root / "objects.package", std::ios::binary);
        ts2::dbpf::PackageWriter writer(out);
        writer.add({ts2::types::kObjectDefinition, kTemplate, 0x80, 0}, definition(kTemplatePersonGuid, 16, 0), false, 0);
        writer.add({ts2::types::kBehavior, kTemplate, 0x1000, 0}, tree, false, 0);
        writer.add({ts2::types::kObjectDefinition, kDogTemplate, 0x80, 0}, definition(kSmallDogGuid, 16, 0), false, 0);
        writer.add({ts2::types::kBehavior, kDogTemplate, 0x1002, 0}, tree, false, 0);
        writer.add({ts2::types::kObjectDefinition, kNpc, 0x80, 0}, definition(0xF036D5C3, 2, kTemplatePersonGuid), false, 0);
        writer.add({ts2::types::kBehavior, kNpc, 0x1003, 0}, tree, false, 0);
        writer.add({ts2::types::kObjectDefinition, kChair, 0x80, 0}, definition(0x12345678, 4, 0), false, 0);
        writer.finish(0);
    }
    std::filesystem::create_directories(root / "Characters");
    {
        std::ofstream out(root / "Characters" / "N001_User00001.package", std::ios::binary);
        ts2::dbpf::PackageWriter writer(out);
        writer.add({ts2::types::kObjectDefinition, kSim, 0x80, 0}, definition(0xB263764F, 2, kTemplatePersonGuid), false, 0);
        writer.add({ts2::types::kBehavior, kSim, 0x1003, 0}, tree, false, 0);  // a copy the game doesn't run
        writer.add({ts2::types::kObjectDefinition, kOwnSim, 0x80, 0}, definition(0x17DDADE4, 2, 0x12340001), false, 0);
        writer.add({ts2::types::kBehavior, kOwnSim, 0x1003, 0}, tree, false, 0);
        writer.add({ts2::types::kObjectDefinition, kDog, 0x80, 0}, definition(0x17DDADE2, 2, kSmallDogGuid), false, 0);
        writer.add({ts2::types::kObjectDefinition, kLoneSim, 0x80, 0}, definition(0x17DDADE3, 2, 0x12340000), false, 0);
        writer.add({ts2::types::kObjectDefinition, kHelper, 0x80, 0}, definition(0x17DDADE5, 2, 0xF036D5C3), false, 0);
        writer.add({ts2::types::kBehavior, kHelper, 0x1004, 0}, tree, false, 0);
        writer.finish(0);
    }
    {
        ts2::content::ResourceIndex index;
        CHECK(index.addPackage(root / "objects.package"));
        CHECK(index.addPackage(root / "Characters" / "N001_User00001.package"));
        ts2::sim::IndexCodeSource code(index);
        CHECK(code.behavior(kNpc, 0x1003) != nullptr && code.behavior(kNpc, 0x1000) == nullptr);
        CHECK(code.ownCodeGroup(kNpc) == kNpc && code.ownCodeGroup(kSim) == kTemplate);
        // Made from an ordinary Sim type, not an NPC template: its own trees.
        CHECK(code.ownCodeGroup(kHelper) == kHelper && code.behavior(kHelper, 0x1004) != nullptr);
        CHECK(code.behavior(kSim, 0x1000) != nullptr);
        CHECK(code.behavior(kSim, 0x1002) == nullptr);
        CHECK(code.behavior(kDog, 0x1002) != nullptr);
        CHECK(code.behavior(kDog, 0x1000) == nullptr);
        CHECK(code.behavior(kLoneSim, 0x1000) != nullptr);
        CHECK(code.behavior(kChair, 0x1000) == nullptr);
        CHECK(code.behavior(kSim, 0x1001) == nullptr);
        CHECK(code.behavior(kSim, 0x1003) == nullptr);
        CHECK(code.behavior(kSim, 0x1000) != nullptr);
        CHECK(code.behavior(kOwnSim, 0x1003) != nullptr);
        CHECK(code.behavior(kOwnSim, 0x1000) == nullptr);
    }
    std::error_code error;
    std::filesystem::remove_all(root, error);
}

void portraitImageIsTheLifeStageFlag() {
    CHECK(ts2::content::portraitImage(1, false) == 0x20u);   // baby
    CHECK(ts2::content::portraitImage(2, false) == 0x01u);   // toddler
    CHECK(ts2::content::portraitImage(3, false) == 0x02u);   // child
    CHECK(ts2::content::portraitImage(16, false) == 0x04u);  // teen
    CHECK(ts2::content::portraitImage(19, false) == 0x08u);  // adult
    CHECK(ts2::content::portraitImage(51, false) == 0x10u);  // elder
    CHECK(!ts2::content::portraitImage(0, false));
    CHECK(!ts2::content::portraitImage(-1, false));
    CHECK(ts2::content::portraitImage(19, true) == 0x40u);  // young adult
    CHECK(ts2::content::portraitImage(16, true) == 0x04u);
}

// Rows the game showed for Dina's needs (whole motives) and the two Calientes' moods.
void needsBarRowsMatchTheGame() {
    const std::pair<int, int> seen[] = {{59, 49}, {58, 48}, {88, 58}, {49, 46}, {39, 43}, {78, 55}, {56, 48}};
    for (const auto& [value, row] : seen) {
        CHECK(ts2::content::meterRow(value, -100, 100, 62) == row);
    }
    CHECK(ts2::content::meterRow(100, -100, 100, 62) == 61);
    CHECK(ts2::content::meterRow(-100, -100, 100, 62) == 0);
    CHECK(ts2::content::meterRow(500, -100, 100, 62) == 61);  // kept within the range
    CHECK(ts2::content::meterRow(0, 0, 0, 62) == 0);          // no range
    CHECK(ts2::content::meterRow(0, -100, 100, 0) == 0);      // no picture
}

void moodRowsMatchTheGame() {
    CHECK(ts2::content::moodRow(45, 200) == 55);
    CHECK(ts2::content::moodRow(59, 200) == 41);
    CHECK(ts2::content::moodRow(100, 200) == 0);
    CHECK(ts2::content::moodRow(-100, 200) == 199);
    CHECK(ts2::content::moodRow(-300, 200) == 199);
    CHECK(ts2::content::moodRow(0, 0) == 0);
}

// The mood meter the game showed for Nina (held value 50: gradient column 98 of 131).
// What can't be had is grey: 0.3 red, 0.6 green, 0.1 blue, alpha kept.
void greyedWeighsTheColours() {
    ts2::tga::Pixels p{2, 1, {200, 100, 50, 255, 0, 0, 0, 7}};
    const auto g = ts2::content::greyed(p);
    CHECK(g.rgba[0] == 125 && g.rgba[1] == 125 && g.rgba[2] == 125 && g.rgba[3] == 255);  // 60 + 60 + 5
    CHECK(g.rgba[4] == 0 && g.rgba[7] == 7);
}

// The cache of drawn object pictures: a missing or broken file has none.
void objectThumbnailsWithoutACache() {
    ts2::content::ObjectThumbnails none({});
    CHECK(!none.picture(0x7F765BD9, "moneyTree", 256));
    const std::filesystem::path broken = std::filesystem::temp_directory_path() / "neots2-broken-thumbnails.package";
    {
        std::ofstream out(broken, std::ios::binary);
        out << "DBPF but not really";
    }
    ts2::content::ObjectThumbnails bad(broken);
    CHECK(!bad.picture(0x7F765BD9, "moneyTree", 256));
    std::filesystem::remove(broken);
}

// A drawn picture's key, as the game filed the racecar toy box's (group 0x7FE0E7BF, model
// "toyBoxRacecar"): the CRC of "2145445823toyboxracecar". Models without a name or named
// "embedded" are never cached.
void objectThumbnailKeys() {
    CHECK(ts2::content::ObjectThumbnails::key(0x7FE0E7BF, "toyBoxRacecar") == 0xAC4E8AB2u);
    CHECK(!ts2::content::ObjectThumbnails::key(0x7FE0E7BF, ""));
    CHECK(!ts2::content::ObjectThumbnails::key(0x7FE0E7BF, "Embedded"));
}

// The needs arrows: the newest average of the last 10 values minus the oldest.
void needTrendCountsArrows() {
    ts2::content::NeedTrend trend;
    CHECK(trend.arrows() == 0);
    trend.add(50);
    trend.add(50);
    CHECK(trend.arrows() == 0);   // averages 50, 50
    trend.add(53);
    CHECK(trend.arrows() == 1);   // average 51 (51.0): 1 up
    trend.add(41);
    CHECK(trend.arrows() == -1);  // average 48.5 rounds away from zero to 49: 1 down
    trend.add(20);
    CHECK(trend.arrows() == -3);  // average 42.8 -> 43: 7 down
    trend.clear();
    for (int i = 0; i < 10; ++i) {
        trend.add(-10 - i);
    }
    CHECK(trend.arrows() == -3);  // averages from -10 to -14.5, rounded to -15: 5 down
    for (int i = 0; i < 10; ++i) {
        trend.add(0);
    }
    CHECK(trend.arrows() == 3);   // only the last 10 averages count: from -13.5 (-14) up to 0
}

void moodMeterPicksAColumn() {
    CHECK(ts2::content::meterRow(50, -100, 100, 131) == 98);
    CHECK(ts2::content::moodMeterValue(50, 19) == 50);
    CHECK(ts2::content::moodMeterValue(-20, 75) == 100);  // platinum: full
    CHECK(ts2::content::moodMeterValue(-20, 74) == -20);
    CHECK(ts2::content::isPlatinum(75) && !ts2::content::isPlatinum(74));
    ts2::tga::Pixels fill{2, 2, {9, 9, 9, 255, 9, 9, 9, 0, 9, 9, 9, 128, 9, 9, 9, 255}};
    ts2::tga::Pixels gradient{2, 2, {1, 2, 3, 255, 4, 5, 6, 255, 7, 8, 9, 255, 10, 11, 12, 255}};
    const auto painted = ts2::content::paintColumns(fill, gradient, 1);
    CHECK(painted.rgba == (std::vector<std::uint8_t>{4, 5, 6, 255, 0, 0, 0, 0, 5, 5, 6, 128, 10, 11, 12, 255}));
    // A fill taller than the gradient keeps its own last row.
    ts2::tga::Pixels tall{1, 3, {9, 9, 9, 255, 9, 9, 9, 255, 9, 9, 9, 255}};
    ts2::tga::Pixels flat{1, 2, {1, 2, 3, 255, 4, 5, 6, 255}};
    CHECK(ts2::content::paintColumns(tall, flat, 0).rgba == (std::vector<std::uint8_t>{1, 2, 3, 255, 4, 5, 6, 255, 9, 9, 9, 255}));

    ts2::content::MeterMove move;
    using Frame = ts2::content::MeterMove::Frame;
    move.set(20, true, 1000);
    CHECK(move.at(1000, 8) == (Frame{20, 20, 1.0f, std::nullopt}));
    move.set(50, true, 2000);
    CHECK(move.at(2000, 8) == (Frame{20, 50, 0.0f, 0}));
    CHECK(move.at(2750, 8) == (Frame{20, 50, 0.5f, 750 / 33 % 8}));
    CHECK(move.at(2750, 0) == (Frame{20, 50, 0.5f, std::nullopt}));
    CHECK(move.at(3501, 8) == (Frame{50, 50, 1.0f, std::nullopt}));
    move.set(20, true, 4000);
    move.set(0, true, 4750);
    CHECK(move.at(4850, 8) == (Frame{35, 0, 100.0f / 1500.0f, 5}));
    move.set(10, false, 4900);
    CHECK(move.at(4900, 8) == (Frame{10, 10, 1.0f, std::nullopt}));
    CHECK(ts2::content::meterRowBetween(20, 50, 0.5f, -100, 100, 200) == 135);
    CHECK(ts2::content::meterRowBetween(100, 100, 1.0f, -100, 100, 200) == 199);
}

void aDatesScoreFillsItsMeter() {
    using ts2::content::dateLevel;
    const std::vector<std::int16_t> levels{100, 200, 300, 425, 650, 950, 1000, 7, 8, 9, 1000};
    const auto curve = ts2::content::dateScoreCurve(levels);
    CHECK(curve.points.size() == 8);
    CHECK(curve.at(-50) == 0.0f && curve.at(0) == 0.0f);
    CHECK(std::abs(curve.at(50) - 0.5f / 7) < 1e-5f);
    CHECK(std::abs(curve.at(800) - 5.5f / 7) < 1e-5f);
    CHECK(std::abs(curve.at(5000) - 1) < 1e-5f);
    CHECK(dateLevel(curve.at(0)) == 0 && dateLevel(curve.at(100)) == 0 && dateLevel(curve.at(101)) == 1);
    CHECK(dateLevel(curve.at(250)) == 2 && dateLevel(curve.at(420)) == 3 && dateLevel(curve.at(960)) == 6 && dateLevel(curve.at(1000)) == 6);
    CHECK(dateLevel(-1) == 0 && dateLevel(9) == 6);
    CHECK(ts2::content::dateScoreCurve(std::vector<std::int16_t>{1, 2, 3}).points.empty());
    CHECK(ts2::content::dateTimeLeft(125) == "02:05");
    CHECK(ts2::content::dateTimeLeft(0) == "00:00");

    ts2::content::MeterMove move(500);
    move.set(100, false, 1000);
    move.set(200, true, 1000);
    CHECK(move.at(1250, 0).t == 0.5f);
    CHECK(move.at(1501, 0).from == 200);
}

// The age bar counts the stage as its duration plus one day and the days left plus one, at most
// the whole stage. The picture follows the life stage.
void ageBarFollowsTheStage() {
    using ts2::content::ageProgress;
    CHECK(ageProgress(3, 3).lived == 0 && ageProgress(3, 3).length == 4);
    CHECK(ageProgress(3, 0).lived == 3);
    CHECK(ageProgress(3, 9).lived == 0);                                     // more days left than the stage has
    CHECK(ageProgress(-1, 0).length == 65536 && ageProgress(-1, 0).lived == 65535);  // read unsigned
    CHECK(ts2::content::barFill(1, 4, 48) == 12);
    CHECK(ts2::content::barFill(0, 4, 48) == 0 && ts2::content::barFill(5, 4, 48) == 48 && ts2::content::barFill(1, 0, 48) == 0);
    CHECK(ts2::content::ageStage(1) == -1 && ts2::content::ageStage(2) == 0 && ts2::content::ageStage(3) == 1);
    CHECK(ts2::content::ageStage(16) == 2 && ts2::content::ageStage(19) == 3 && ts2::content::ageStage(51) == 4);
}

// The age tooltip names the days left of the stage, the last day with its own text, and an
// elder's age in days. Babies have none.
void ageTipFollowsTheStage() {
    using ts2::content::ageTip;
    const auto is = [](ts2::content::AgeTip t, std::uint16_t entry, int days) { return t.entry == entry && t.days == days; };
    {
        using ts2::content::needsLayout;
        using Layout = ts2::content::NeedsLayout;
        using Kind = ts2::content::NeedsKind;
        const auto usual = [](std::int16_t stage, std::int16_t species) { return needsLayout(stage, species, Kind::Usual); };
        CHECK(usual(1, 0) == Layout::Grown && usual(2, 0) == Layout::Toddler && usual(3, 0) == Layout::Child);
        CHECK(usual(15, 0) == Layout::Child && usual(16, 0) == Layout::Grown && usual(51, 0) == Layout::Grown);
        CHECK(usual(18, 1) == Layout::YoungPet && usual(19, 3) == Layout::GrownPet);
        CHECK(needsLayout(2, 0, Kind::PlantSim) == Layout::PlantSim && needsLayout(19, 0, Kind::Servo) == Layout::Servo);
        CHECK(needsLayout(18, 3, Kind::SpectralCat) == Layout::SpectralCat);
        CHECK(ageTip(19, false, 28, 4, 0).table == 0x83 && ts2::content::kServoAgeTip.table == 0xDA);
    }
    CHECK(is(ageTip(19, false, 28, 4, 0), 0x2C, 5));   // adult, 5 days left
    CHECK(is(ageTip(19, false, 28, 0, 0), 0x30, 1));   // adult, last day
    CHECK(is(ageTip(16, false, 14, 2, 0), 0x2D, 3));   // teen
    CHECK(is(ageTip(3, false, 7, 6, 0), 0x2E, 7));     // child
    CHECK(is(ageTip(2, false, 3, 0, 0), 0x33, 1));     // toddler, last day
    CHECK(is(ageTip(2, true, 3, 2, 0), 0x3E, 3));      // PlantSim toddler
    CHECK(is(ageTip(2, true, 3, 0, 0), 0x3F, 1));
    CHECK(is(ageTip(51, false, 9, 6, 70), 0x34, 73));  // elder: 70 days before, 3 as an elder
    CHECK(is(ageTip(1, false, 3, 0, 0), 0, 0));        // baby
    CHECK(is(ageTip(19, false, -1, -1, 0), 0x2C, 0));  // 65536 days left wraps to 0 in 16 bits
}

void lotBinGoesByNeighborhoodType() {
    using ts2::content::inLotBin;
    using ts2::content::LotBinView;
    const auto empty = [](std::int32_t hood, std::uint8_t type) { return inLotBin(LotBinView::All, hood, type, std::nullopt); };
    for (const std::uint8_t type : std::initializer_list<std::uint8_t>{2, 3, 4, 6, 7, 10}) {
        CHECK(!empty(1, type) && !empty(3, type) && !empty(6, type) && empty(2, type));
    }
    for (const std::uint8_t type : std::initializer_list<std::uint8_t>{8, 9}) {
        CHECK(empty(1, type) && empty(4, type) && !empty(2, type) && !empty(5, type) && !empty(7, type));
    }
    CHECK(empty(1, 0) && empty(2, 1) && empty(6, 5));
    CHECK(inLotBin(LotBinView::Unoccupied, 1, 0, std::nullopt) && !inLotBin(LotBinView::Occupied, 1, 0, std::nullopt));
    CHECK(inLotBin(LotBinView::Occupied, 1, 0, 1u) && inLotBin(LotBinView::All, 1, 0, 1u) && !inLotBin(LotBinView::Unoccupied, 1, 0, 1u));
    CHECK(!inLotBin(LotBinView::All, 1, 0, 2u) && !inLotBin(LotBinView::Occupied, 2, 0, 1u) && inLotBin(LotBinView::Occupied, 2, 0, 2u));
    CHECK(!inLotBin(LotBinView::All, 5, 0, 1u) && inLotBin(LotBinView::Occupied, 5, 0, 1u));
}

void agePictureFollowsStageKindAndCollege() {
    using ts2::content::ageWindow;
    using ts2::content::NeedsKind;
    CHECK(ageWindow(1, NeedsKind::Usual, 0) == 0 && ageWindow(2, NeedsKind::Usual, 0) == 0xAD8A9F0B);
    CHECK(ageWindow(19, NeedsKind::Usual, 0x20) == 0xAD8A9F0E && ageWindow(51, NeedsKind::Usual, 0) == 0xAD8A9F0F);
    for (const std::int16_t flags : std::initializer_list<std::int16_t>{0x40, 0x1000, 0x2000}) {
        CHECK(ageWindow(19, NeedsKind::Usual, flags) == 0xAD8A9F1A && ageWindow(51, NeedsKind::Usual, flags) == 0xAD8A9F1B);
        CHECK(ageWindow(16, NeedsKind::Usual, flags) == 0xAD8A9F0D);
    }
    CHECK(ageWindow(51, NeedsKind::Servo, 0x40) == 0xAD8A9F1C);
    CHECK(ageWindow(2, NeedsKind::PlantSim, 0) == 0xAD8A9F1D && ageWindow(8, NeedsKind::PlantSim, 0) == 0);
    CHECK(ageWindow(19, NeedsKind::PlantSim, 0x40) == 0xAD8A9F1E && ageWindow(51, NeedsKind::PlantSim, 0) == 0xAD8A9F1F);
}

// The pet panel's age picture goes by species and age group, and its tooltip has its own texts for
// puppies, kittens, adults and elders.
void petAgeFollowsSpeciesAndStage() {
    using ts2::content::petAgeTip;
    using ts2::content::petAgeWindow;
    const auto is = [](ts2::content::AgeTip t, std::uint16_t entry, int days) { return t.entry == entry && t.days == days; };
    CHECK(petAgeWindow(1, 2) == 0xBD8A9F0B && petAgeWindow(2, 19) == 0xBD8A9F0E && petAgeWindow(2, 51) == 0xBD8A9F0F);
    CHECK(petAgeWindow(3, 18) == 0xAD8A9F0B && petAgeWindow(3, 50) == 0xAD8A9F0E && petAgeWindow(3, 51) == 0xAD8A9F0F);
    CHECK(petAgeWindow(0, 19) == 0 && petAgeWindow(4, 19) == 0);
    CHECK(is(petAgeTip(1, 2, 7, 3, 0), 0x36, 4));     // puppy, 4 days left
    CHECK(is(petAgeTip(2, 2, 7, 0, 0), 0x38, 1));     // puppy, last day
    CHECK(is(petAgeTip(3, 2, 7, 3, 0), 0x37, 4));     // kitten
    CHECK(is(petAgeTip(3, 2, 7, 0, 0), 0x39, 1));
    CHECK(is(petAgeTip(1, 19, 20, 9, 0), 0x3A, 10));  // adult
    CHECK(is(petAgeTip(3, 19, 20, 0, 0), 0x3B, 1));
    CHECK(is(petAgeTip(2, 51, 9, 6, 70), 0x3D, 73));  // elder: 70 days before, 3 as an elder
    CHECK(is(petAgeTip(0, 19, 20, 9, 0), 0, 0));
}

void satisfactionPicksItsNeedle() {
    using ts2::content::satisfactionNeedle;
    CHECK(satisfactionNeedle(-101) == 0 && satisfactionNeedle(-100) == 1 && satisfactionNeedle(-81) == 1 && satisfactionNeedle(-80) == 2);
    CHECK(satisfactionNeedle(-20) == 5 && satisfactionNeedle(-6) == 5 && satisfactionNeedle(-5) == 6 && satisfactionNeedle(5) == 6);
    CHECK(satisfactionNeedle(6) == 7 && satisfactionNeedle(20) == 7 && satisfactionNeedle(81) == 11 && satisfactionNeedle(100) == 11);
    CHECK(satisfactionNeedle(101) == 0);
}

// Stepped bars: personality pips are 8 pixels each of 80 (a full bar draws 79), the fitness bar
// moves a pixel at a time and stops one short of its 79.
void steppedBarsFillAsTheGame() {
    using ts2::content::barPixels;
    CHECK(barPixels(0, 0, 1000, 10, 80) == 0 && barPixels(99, 0, 1000, 10, 80) == 0);
    CHECK(barPixels(500, 0, 1000, 10, 80) == 40 && barPixels(799, 0, 1000, 10, 80) == 56);
    CHECK(barPixels(1000, 0, 1000, 10, 80) == 79 && barPixels(5000, 0, 1000, 10, 80) == 79);
    CHECK(barPixels(-30, 0, 1000, 10, 80) == 0);
    CHECK(barPixels(500, 0, 1000, 1000, 79) == 39 && barPixels(13, 0, 1000, 1000, 79) == 1);
    CHECK(barPixels(1000, 0, 1000, 1000, 79) == 78);
    CHECK(barPixels(5, 5, 5, 10, 80) == 0);
    CHECK(ts2::content::nearestZodiacSign(800, 300, 300, 500, 600) == 1);     // Aries exactly
    CHECK(ts2::content::nearestZodiacSign(300, 700, 300, 500, 700) == 12);
    std::vector<std::int16_t> person(0x47);
    person[6] = 800;
    person[2] = person[5] = 300;
    person[7] = 500;
    person[3] = 600;
    CHECK(ts2::content::missingZodiacSign(person) == std::int16_t{1});
    person[0x46] = 13;
    CHECK(ts2::content::missingZodiacSign(person) == std::int16_t{1});
    person[0x46] = 12;
    CHECK(!ts2::content::missingZodiacSign(person) && !ts2::content::missingZodiacSign({}));
    CHECK(ts2::content::nearestZodiacSign(0, 0, 0, 0, 0) == 4);      // ties with sign 11: the first wins
}

// Live panel texts: money with the simoleon sign and commas, hours on a 12-hour clock.
void livePanelTextsAsTheGame() {
    using namespace ts2::content;
    CHECK(moneyText(0) == "\xC2\xA7" "0" && moneyText(154) == "\xC2\xA7" "154");
    CHECK(moneyText(1234) == "\xC2\xA7" "1,234" && moneyText(1234567) == "\xC2\xA7" "1,234,567");
    CHECK(moneyText(-5000) == "-\xC2\xA7" "5,000");
    CHECK(groupedNumber(1000) == "1,000" && groupedNumber(-250) == "-250" && groupedNumber(0) == "0");
    CHECK(hourText(0) == "12 am" && hourText(9) == "9 am" && hourText(12) == "12 pm" && hourText(13) == "1 pm");
    CHECK(hourText(25) == "1 am" && hourText(-1) == "11 pm");
    CHECK(timeText(15, 22) == "3:22 pm" && timeText(0, 5) == "12:05 am" && timeText(24, 60) == "12:00 am");
    // Other languages, as the game's own rules write them. The spaces are no-break spaces.
    constexpr std::uint8_t kUk = 2, kFrench = 3, kItalian = 5, kDanish = 8, kNorwegian = 10, kFinnish = 11, kHungarian = 28;
    CHECK(timeText(9, 5, kItalian) == "09:05" && hourText(9, kItalian) == "09:00" && timeText(9, 5, kUk) == "09:05");
    CHECK(timeText(9, 5, kFinnish) == "9.05" && hourText(21, kHungarian) == "21.00" && timeText(9, 5, kDanish) == "09.05");
    CHECK(timeText(18, 29, 0xFF) == "18:29");
    constexpr std::uint8_t kThai = 19;
    CHECK(weekStartsOnSunday(1) && weekStartsOnSunday(kUk) && weekStartsOnSunday(kThai));
    CHECK(!weekStartsOnSunday(kFrench) && !weekStartsOnSunday(kItalian) && !weekStartsOnSunday(0));
    CHECK(moneyText(1234, kItalian) == "\xC2\xA7\xC2\xA0" "1.234" && moneyText(-1234, kItalian) == "-\xC2\xA7\xC2\xA0" "1.234");
    CHECK(moneyText(1234567, kFrench) == "1\xC2\xA0" "234\xC2\xA0" "567\xC2\xA0\xC2\xA7");
    CHECK(moneyText(-1234, kDanish) == "\xC2\xA7\xC2\xA0-1.234" && moneyText(-1234, kNorwegian) == "-1\xC2\xA0" "234\xC2\xA7");
    CHECK(moneyText(1234, kUk) == "\xC2\xA7" "1,234" && groupedNumber(-1234, kItalian) == "-1.234");
    CHECK(fullName("Bella", "Goth") == "Bella Goth" && fullName("", "Goth") == "Goth" && fullName("Bella", "", 15) == "Bella");
    CHECK(fullName("Bella", "Goth", 15) == "Goth Bella" && fullName("Bella", "Goth", 18) == "GothBella");
    CHECK(fullName("Bella", "Goth", 17) == "Goth\xC2\xB7" "Bella" && fullName("Bella", "Goth", 13) == "Bella Goth");
    CHECK(formatted("%s to %s", {"9 am", "3 pm"}) == "9 am to 3 pm");
    CHECK(formatted("GPA %d.%d", {"3"}) == "GPA 3.");
    CHECK(formatted("100%", {}) == "100%");
}

// WantTuning's object categories: id and pictures from each entry. Broken entries are skipped.
void wantCategoriesAreRead() {
    const auto c = ts2::content::parseWantCategories(
        "<category id=\"10076\" name=\"Lemonade Stand\" primaryIcon=\"0xc0001065\" secondaryIcon=\"0x00000000\"/>\n"
        "<category name=\"no id\" primaryIcon=\"0x1\"/><category id=\"12\" primaryIcon=\"oops\"/><category id=\"7");
    CHECK(c.size() == 2 && c.at(10076).primaryIcon == 0xC0001065 && c.at(10076).secondaryIcon == 0);
    CHECK(c.at(12).primaryIcon == 0);
}

// A want about objects names them: each token is put in whole, though $Object starts all three.
// The defaults of what a want definition leaves out, what its event makes it about, and the mods'
// definitions: one with the package's key replaces it, another is added.
void wantDefinitionsAreRead() {
    const auto bytes = [](std::string_view text) { return std::vector<std::uint8_t>(text.begin(), text.end()); };
    std::vector<std::string> problems;
    const auto bare = ts2::content::readWantDefinition(bytes(R"(<AnyUint32 key="id">0x11</AnyUint32><AnySint32 key="score">-5</AnySint32>)"), problems);
    CHECK(bare.guid == 0x11 && bare.isFear && bare.feedbackTree == "CT - Handle Feedback" && bare.gameVersionFlags == 1 && bare.integerMultiplier == 1);
    CHECK(bare.argument == ts2::content::WantArgument::None && problems.empty());
    const auto about = [&](std::string_view kind, std::string_view event) {
        const std::string text = "<AnyUint32 key=\"id\">1</AnyUint32><AnyString key=\"objectType\">" + std::string(kind) + "</AnyString><AnyBoolean key=\"" +
                                 std::string(event) + "\">True</AnyBoolean><AnyString key=\"feedbackTree\" />";
        return ts2::content::readWantDefinition(bytes(text), problems);
    };
    CHECK(about("None", "eventRequiresSim").argument == ts2::content::WantArgument::Sim);
    CHECK(about("None", "eventRequiresObject").argument == ts2::content::WantArgument::Object);
    CHECK(about("Career", "eventRequiresSim").argument == ts2::content::WantArgument::Career);
    CHECK(about("None", "eventRequiresSim").feedbackTree.empty());

    const auto definition = [&](int id, int score) {
        return bytes("<AnyUint32 key=\"id\">" + std::to_string(id) + "</AnyUint32><AnySint32 key=\"score\">" + std::to_string(score) + "</AnySint32>");
    };
    const auto key = [](std::uint32_t instance) { return ts2::dbpf::ResourceKey{ts2::types::kWantDefinition, 1, instance, 0}; };
    ts2::dbpf::PackageImage image;
    image.resources.push_back(ts2::dbpf::storeResource(key(1), definition(1, 100)));
    image.resources.push_back(ts2::dbpf::storeResource(key(2), definition(2, 200)));
    image.dataOrder = {0, 1};
    const auto written = ts2::dbpf::writeImage(image);
    const auto path = std::filesystem::temp_directory_path() / "neots2_want_definitions_test.package";
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(written.data()), static_cast<std::streamsize>(written.size()));
    const std::vector<ts2::content::WantResource> mods{{key(2), definition(2, 250)}, {key(3), definition(3, 300)}, {{ts2::types::kWantTree, 1, 4, 0}, bytes("x")}};
    const auto defs = ts2::content::loadWantDefinitions(path, mods).byGuid;
    CHECK(defs.size() == 3 && defs.at(1).score == 100 && defs.at(2).score == 250 && defs.at(3).score == 300);
    std::error_code removed;
    std::filesystem::remove(path, removed);
}

void wantTreesComeByTheirId() {
    const auto tree = [](std::string_view id) {
        const std::string text = "<tree><cGZPropertySetString><AnyUint32 key=\"id\">" + std::string(id) +
                                 "</AnyUint32></cGZPropertySetString><wantNode key=\"root\"><cGZPropertySetString>"
                                 "<AnyUint32 key=\"wantId\">1</AnyUint32></cGZPropertySetString></wantNode></tree>";
        return std::vector<std::uint8_t>(text.begin(), text.end());
    };
    const auto key = [](std::uint32_t instance) { return ts2::dbpf::ResourceKey{ts2::types::kWantTree, 1, instance, 0}; };
    ts2::dbpf::PackageImage image;
    image.resources.push_back(ts2::dbpf::storeResource(key(1), tree("0xF0000001")));
    image.resources.push_back(ts2::dbpf::storeResource(key(2), tree("0x20")));
    image.resources.push_back(ts2::dbpf::storeResource(key(3), tree("0x30")));
    image.dataOrder = {0, 1, 2};
    const auto written = ts2::dbpf::writeImage(image);
    const auto path = std::filesystem::temp_directory_path() / "neots2_want_trees_test.package";
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(written.data()), static_cast<std::streamsize>(written.size()));
    const std::vector<ts2::content::WantResource> mods{{key(4), tree("0x10")}};
    std::vector<std::uint32_t> ids;
    for (const auto& t : ts2::content::loadWantTrees(path, mods)) {
        ids.push_back(t.id);
    }
    CHECK((ids == std::vector<std::uint32_t>{0x10, 0x20, 0x30, 0xF0000001}));
    std::error_code removed;
    std::filesystem::remove(path, removed);
}

void wantNamesTakeTheirObject() {
    using ts2::content::nameWithObject;
    CHECK(nameWithObject("Buy $ObjectType", "a Painting", "Paintings", "") == "Buy a Painting");
    CHECK(nameWithObject("Own 3 $ObjectTypePlural", "a Painting", "Paintings", "") == "Own 3 Paintings");
    CHECK(nameWithObject("$Object, $ObjectType", "a Stereo", "Stereos", "Boom Box") == "Boom Box, a Stereo");
    CHECK(nameWithObject("Buy This", "a", "b", "c") == "Buy This");
    CHECK(nameWithObject("Own $objecttypeplural", "a", "Paintings", "c") == "Own Paintings");
    CHECK(ts2::content::replaceToken("Level $value, $Value", "$Value", "$value5") == "Level $value5, $value5");
    const auto constant = [](int id, int index) { return id == 4097 && index == 7 ? std::optional(std::int16_t{20}) : std::nullopt; };
    CHECK(ts2::content::putConstants("Had $Constant:4097:7 First Dates", constant) == "Had 20 First Dates");
    CHECK(ts2::content::putConstants("$constant:4097:8 $constant", constant) == "$constant:4097:8 $constant");
}

void wantBadgesShowTheLevel() {
    using ts2::content::skillNameLine;
    using ts2::content::wantBadge;
    using ts2::content::WantArgument;
    CHECK(skillNameLine(0x09) == 1 && skillNameLine(0x0B) == 4 && skillNameLine(0x0C) == 3 && skillNameLine(0x0F) == 7);
    CHECK(skillNameLine(0) == 0 && skillNameLine(0x0D) == 0 && skillNameLine(0x13) == 0 && skillNameLine(-1) == 0);
    constexpr std::uint32_t kOwn = 0xC0050125;
    CHECK(wantBadge(WantArgument::Skill, 0x0F, 1, kOwn) == 0xC0050411);
    CHECK(wantBadge(WantArgument::Career, 0x1234, 10, kOwn) == 0xC0050450);
    CHECK(wantBadge(WantArgument::Skill, 0x0F, 20, kOwn) == 0xC0050455 && wantBadge(WantArgument::Skill, 0x0F, 50, kOwn) == 0xC0050460);
    CHECK(wantBadge(WantArgument::Skill, 0x0F, 0, kOwn) == kOwn && wantBadge(WantArgument::Skill, 0x0F, 11, kOwn) == kOwn);
    CHECK(wantBadge(WantArgument::Skill, 0x0F, -1, kOwn) == kOwn && wantBadge(WantArgument::Object, 5, 3, kOwn) == kOwn);
    CHECK(wantBadge(WantArgument::None, 0, 0, kOwn) == kOwn);
    CHECK(wantBadge(WantArgument::Skill, 0, 0, kOwn) == 0 && wantBadge(WantArgument::Sim, 0, 3, kOwn) == 0);
    CHECK(wantBadge(WantArgument::Object, 0, 3, kOwn) == kOwn && wantBadge(WantArgument::Skill, 0, 3, kOwn) == 0xC0050415);
}

// WantTuning's influence curve, read and inverted as the game keeps it (levels by points),
// and the influence bar's value from it: a level 0..5 times 0.2, as 0..100.
void influenceCurveIsReadAndInverted() {
    const auto curve = ts2::content::parseInfluenceCurve(
        "<influence>\n<influenceTuning curve = \"(0;0) (1;2000) (2;4000) (3;6000) (4;8000) (5;10000)\"/>");
    CHECK(curve && curve->points.size() == 6 && curve->points[5].second == 10000.0f);
    const auto levels = curve->inverse();
    CHECK(levels.points[1].first == 2000.0f && levels.points[1].second == 1.0f);
    CHECK(levels.at(-5) == 0.0f && levels.at(3000) == 1.5f && levels.at(20000) == 5.0f && levels.at(2000) == 1.0f);
    CHECK(ts2::content::influenceMeterValue(&levels, 0) == 0);
    CHECK(ts2::content::influenceMeterValue(&levels, 3000) == 30);
    CHECK(ts2::content::influenceMeterValue(&levels, 10000) == 100 && ts2::content::influenceMeterValue(&levels, 12000) == 100);
    CHECK(ts2::content::influenceMeterValue(&levels, -100) == 0);
    CHECK(ts2::content::influenceMeterValue(nullptr, 30) == 40);
    CHECK(!ts2::content::parseInfluenceCurve("<influenceTuning curve = \"(0;x)\"/>"));
    CHECK(!ts2::content::parseInfluenceCurve("no curve"));
}

// A want's icon is placed 2 pixels in on a transparent 44 x 44 picture (as the game showed it).
void wantIconIsPlacedOnItsPicture() {
    ts2::tga::Pixels icon{2, 1, {1, 2, 3, 255, 4, 5, 6, 128}};
    const auto out = ts2::content::placed(icon, 4, 2, 2, 0);
    CHECK(out.width == 4 && out.height == 2 && out.rgba.size() == 32);
    CHECK(out.rgba[8] == 1 && out.rgba[11] == 255 && out.rgba[12] == 4 && out.rgba[15] == 128);
    CHECK(out.rgba[3] == 0 && out.rgba[19] == 0);
    const auto cut = ts2::content::placed(icon, 4, 2, 3, -1);  // partly outside: cut
    CHECK(cut.rgba.size() == 32 && cut.rgba[31] == 0);
    CHECK(ts2::content::placed(ts2::tga::Pixels{9, 9, {1}}, 2, 2, 0, 0).rgba == std::vector<std::uint8_t>(16, 0));
}

// Thumbnails show the middle of a portrait: 180 square of a 256 picture, 38 off each side (90 of 128).
// A portrait's shadow: black, its outline blurred, at most 210 of 255 opaque (matched against the
// silhouette a character file keeps beside its portrait).
void portraitShadowIsItsBlurredOutline() {
    ts2::tga::Pixels portrait{256, 256, std::vector<std::uint8_t>(256 * 256 * 4, 255)};
    const auto full = ts2::content::portraitSilhouette(portrait);
    CHECK(full.width == 256 && full.rgba[0] == 0 && full.rgba[3] == 210 && full.rgba[(128 * 256 + 128) * 4 + 3] == 210);
    // Half opaque (the left half): sharp in the portrait, soft in its shadow.
    for (std::uint32_t y = 0; y < 256; ++y) {
        for (std::uint32_t x = 128; x < 256; ++x) {
            portrait.rgba[(y * 256 + x) * 4 + 3] = 0;
        }
    }
    const auto half = ts2::content::portraitSilhouette(portrait);
    const auto alpha = [&](std::uint32_t x) { return half.rgba[(100 * 256 + x) * 4 + 3]; };
    CHECK(alpha(0) == 210 && alpha(255) == 0 && alpha(120) > alpha(128) && alpha(128) > alpha(136) && alpha(136) > 0);
    CHECK(ts2::content::portraitSilhouette(ts2::tga::Pixels{4, 4, {1}}).rgba.empty());  // broken: nothing
    // Larger than any portrait: refused rather than blurred.
    const ts2::tga::Pixels huge{2048, 2048, std::vector<std::uint8_t>(2048u * 2048u * 4u, 255)};
    CHECK(ts2::content::portraitSilhouette(huge).rgba.empty() && ts2::content::portraitCrop(huge).rgba.empty());
}

// A Sim's thumbnail is scaled as the game scales it: a Catmull-Rom cubic across, then down, in 14-bit
// fixed point, edges repeated. This 12 x 12 picture scaled to 5 x 4 gives the game's numbers.
void cubicScaleIsTheGamesFilter() {
    ts2::tga::Pixels picture{12, 12, {}};
    for (std::uint32_t y = 0; y < 12; ++y) {
        for (std::uint32_t x = 0; x < 12; ++x) {
            picture.rgba.insert(picture.rgba.end(), {static_cast<std::uint8_t>((x * 37 + y * 11) % 256), static_cast<std::uint8_t>((x * x + 3 * y) % 256),
                                                     static_cast<std::uint8_t>((x + y) % 5 ? 255 : 0), static_cast<std::uint8_t>(x < 9 ? 255 : 64)});
        }
    }
    const std::vector<std::uint8_t> expected{
        46, 7, 221, 255, 139, 15, 186, 255, 189, 36, 221, 255, 63, 68, 185, 208, 143, 112, 222, 60,
        80, 16, 192, 255, 179, 24, 216, 255, 135, 45, 191, 255, 81, 77, 218, 208, 180, 121, 186, 60,
        116, 25, 202, 255, 191, 33, 200, 255, 72, 54, 210, 255, 120, 86, 195, 208, 205, 130, 215, 60,
        152, 33, 216, 255, 155, 41, 207, 255, 56, 62, 194, 255, 162, 94, 217, 208, 148, 138, 180, 60};
    const auto out = ts2::content::cubicScaled(picture, 5, 4);
    CHECK(out.width == 5 && out.height == 4 && out.rgba == expected);
    // A flat picture stays flat.
    const auto flat = ts2::content::cubicScaled(ts2::tga::Pixels{256, 256, std::vector<std::uint8_t>(256 * 256 * 4, 200)}, 36, 36);
    CHECK(flat.rgba.size() == 36 * 36 * 4 && std::all_of(flat.rgba.begin(), flat.rgba.end(), [](std::uint8_t v) { return v >= 199 && v <= 201; }));
    CHECK(ts2::content::cubicScaled(ts2::tga::Pixels{4, 4, {1}}, 2, 2).rgba.empty());  // broken: nothing
    CHECK(ts2::content::cubicScaled(picture, 0, 4).rgba.empty());
}

void thumbnailsFitTheirWindow() {
    const auto red = [](std::uint32_t width, std::uint32_t height) {
        ts2::tga::Pixels p{width, height, {}};
        for (std::uint32_t i = 0; i < width * height; ++i) {
            p.rgba.insert(p.rgba.end(), {200, 0, 0, 255});
        }
        return p;
    };
    const auto small = ts2::content::thumbnailFit(red(40, 43), 50, 50);
    CHECK(small.width == 50 && small.height == 50);
    const auto alpha = [&](std::uint32_t x, std::uint32_t y) { return small.rgba[(y * 50 + x) * 4 + 3]; };
    CHECK(alpha(5, 3) == 255 && alpha(4, 3) == 0 && alpha(5, 2) == 0 && alpha(44, 45) == 255 && alpha(45, 45) == 0);
    const auto wide = ts2::content::thumbnailFit(red(100, 20), 50, 50);
    CHECK(wide.width == 50 && wide.height == 50 && wide.rgba[3] == 255 && wide.rgba[(49 * 50 + 49) * 4 + 3] == 255);
    ts2::tga::Pixels clear{64, 64, {}};
    for (std::uint32_t i = 0; i < 64 * 64; ++i) {
        clear.rgba.insert(clear.rgba.end(), {255, 255, 255, 0});
    }
    const auto none = ts2::content::thumbnailFit(clear, 50, 50);
    CHECK(none.rgba.size() == 50 * 50 * 4 && std::all_of(none.rgba.begin(), none.rgba.end(), [](std::uint8_t v) { return v == 0; }));
    CHECK(ts2::content::thumbnailFit(ts2::tga::Pixels{60, 60, {1}}, 50, 50).rgba.empty());
}

// Thumbnail pictures are scaled by area (colour weighted by alpha) and cut to the thumbnail's
// rounded shape (alpha only). Drawn portraits are made straight alpha.
// The queue's icons: a row from the row's place, one icon width and margin apart. Nested ones are in a
// column under the first, which then shows its nest cutout, each nested one but the last joined.
void queueIconsAreLaidOutAsTheGame() {
    using ts2::content::queueSlots;
    ts2::content::QueueLayout layout{50, 10, 4, 51, 52, -4};
    const auto row = queueSlots({false, false, false}, layout);
    CHECK(row.size() == 3 && row[0].x == 50 && row[1].x == 105 && row[2].x == 160 && row[2].y == 10);
    CHECK(!row[0].joined && !row[0].nested);
    const auto mixed = queueSlots({false, true, true, false}, layout);
    CHECK(mixed[0].joined && mixed[0].x == 50);
    CHECK(mixed[1].nested && mixed[1].x == 50 && mixed[1].y == 58 && mixed[1].joined);
    CHECK(mixed[2].nested && mixed[2].y == 110 && !mixed[2].joined);
    CHECK(!mixed[3].nested && mixed[3].x == 105 && !mixed[3].joined);

    // Sliding: a share of the distance each step, at least a pixel, landing within a pixel.
    using ts2::content::slideStep;
    CHECK(slideStep(105, 50, 16, 4, 1) == 105 - 16 * 55 * 0.02f / 4);  // 4.4 pixels left
    CHECK(slideStep(50.5f, 50, 16, 4, 1) == 50);                       // within a pixel
    CHECK(slideStep(60, 50, 1, 4, 1) == 59);                           // too small a step: one pixel
    CHECK(slideStep(60, 50, 500, 4, 1) == 50);                         // would pass it
    CHECK(slideStep(60, 50, 16, 0, 1) == slideStep(60, 50, 16, 1, 1));  // no steps counts as one

    using ts2::content::uiConstant;
    const std::vector<std::string> lines{"kLocationX=50", "kLocationY=10", "kIconMarginX=4x", "kIcon=7"};
    CHECK(uiConstant(lines, "kLocationX") == 50 && uiConstant(lines, "kLocationY") == 10);
    CHECK(!uiConstant(lines, "kIconMarginX") && !uiConstant(lines, "kLocation") && uiConstant(lines, "kIcon") == 7);
}

void thumbnailPicturesAreScaledAndMasked() {
    ts2::tga::Pixels two{2, 1, {0, 0, 0, 0, 200, 100, 50, 255}};
    const auto one = ts2::content::scaled(two, 1, 1);
    CHECK(one.width == 1 && one.rgba == (std::vector<std::uint8_t>{200, 100, 50, 128}));  // the clear pixel adds no colour
    const auto up = ts2::content::scaled(ts2::tga::Pixels{1, 1, {9, 9, 9, 9}}, 3, 2);
    CHECK(up.rgba.size() == 24 && up.rgba[20] == 9);
    CHECK(ts2::content::scaled(two, 0, 5).rgba.empty() && ts2::content::scaled(two, 100000, 1).rgba.empty());
    ts2::tga::Pixels shape{2, 1, {0, 0, 0, 255, 0, 0, 0, 0}};
    const auto cut = ts2::content::masked(ts2::tga::Pixels{2, 1, {10, 20, 30, 255, 10, 20, 30, 255}}, shape);
    CHECK(cut.rgba == (std::vector<std::uint8_t>{10, 20, 30, 255, 10, 20, 30, 0}));
    const auto straight = ts2::content::unpremultiplied(ts2::tga::Pixels{2, 1, {50, 25, 0, 128, 7, 7, 7, 0}});
    CHECK(straight.rgba == (std::vector<std::uint8_t>{100, 50, 0, 128, 7, 7, 7, 0}));
    CHECK(ts2::content::masked(two, ts2::tga::Pixels{1, 1, {0, 0, 0, 0}}).rgba == two.rgba);  // sizes differ: as it is
    const auto faded = ts2::content::fadedToShape(ts2::tga::Pixels{3, 1, {10, 20, 30, 255, 100, 200, 51, 255, 10, 20, 30, 255}},
                                                  ts2::tga::Pixels{3, 1, {0, 0, 0, 255, 0, 0, 0, 128, 0, 0, 0, 0}});
    CHECK(faded.rgba == (std::vector<std::uint8_t>{10, 20, 30, 255, 50, 100, 25, 128, 0, 0, 0, 0}));
    CHECK(ts2::content::fadedToShape(two, ts2::tga::Pixels{1, 1, {0, 0, 0, 0}}).rgba == two.rgba);
    // A want's badge covers the bottom right corner of its picture, by its alpha.
    const ts2::tga::Pixels wantBase{100, 100, std::vector<std::uint8_t>(100 * 100 * 4, 200)};
    const ts2::tga::Pixels wantBadge{1, 1, {10, 20, 30, 255}};
    const auto wanted = ts2::content::wantBalloonPicture(wantBase, wantBadge, 100);
    CHECK(wanted.rgba[(38 * 100 + 38) * 4] == 200 && wanted.rgba[(38 * 100 + 38) * 4 + 3] == 200);
    CHECK(wanted.rgba[(39 * 100 + 38) * 4] == 200);
    CHECK(wanted.rgba[(39 * 100 + 39) * 4] == 10 && wanted.rgba[(99 * 100 + 99) * 4 + 3] == 255);
    const auto wantedAlone = ts2::content::wantBalloonPicture(ts2::tga::Pixels{}, ts2::tga::Pixels{}, 8);
    CHECK(wantedAlone.width == 8 && wantedAlone.rgba[3] == 0);
    // A score's text sits at the left, centred in height, on a clear white square.
    const auto score = ts2::content::headlineTextPicture(ts2::tga::Pixels{1, 2, {9, 9, 9, 200, 9, 9, 9, 100}}, 2);
    const auto scoreAt = [&](std::size_t x, std::size_t y, std::size_t channel) { return score.rgba[(y * 256 + x) * 4 + channel]; };
    CHECK(score.width == 256 && score.height == 256);
    CHECK(scoreAt(0, 127, 3) == 200 && scoreAt(0, 128, 3) == 100 && scoreAt(0, 127, 0) == 255);
    CHECK(scoreAt(0, 126, 3) == 0 && scoreAt(1, 127, 3) == 0 && scoreAt(1, 127, 1) == 255);
    const ts2::tga::Pixels wide{512, 1, std::vector<std::uint8_t>(512 * 4, 255)};
    const auto shrunk = ts2::content::headlineTextPicture(wide, 2);
    CHECK(shrunk.width == 256 && shrunk.rgba[(127 * 256 + 255) * 4 + 3] != 0);
    CHECK(ts2::content::headlineTextPicture(ts2::tga::Pixels{}, 70).width == 256);
}

void numbersAreReadWholeOrFromTheStart() {
    CHECK(ts2::parseFloat("1.25") == 1.25f && ts2::parseFloat("-0.5") == -0.5f);
    CHECK(!ts2::parseFloat("1.25x") && !ts2::parseFloat("") && !ts2::parseFloat(" 1") && !ts2::parseFloat("x"));
    std::size_t length = 0;
    CHECK(ts2::parseLeadingFloat("1.25x", &length) == 1.25f && length == 4);
    CHECK(ts2::parseLeadingFloat("2", &length) == 2.0f && length == 1);
    CHECK(!ts2::parseLeadingFloat("x1") && !ts2::parseLeadingFloat(""));
}

void userOptionsAreReadAsTheGameSavesThem() {
    // Laid out as the game writes Config/userProps.xml.
    const auto props = ts2::content::parseUserProps(
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<cGZPropertySetString>\n"
        "  <AnyBoolean key=\"edgeScrolling\" type=\"0xcba908e1\">true</AnyBoolean>\n"
        "  <AnyFloat32 key=\"horzedgescrollrate\" type=\"0xabc78708\">0.5</AnyFloat32>\n"
        "  <AnyBoolean key=\"rotateCameraSims1Mode\" type=\"0xcba908e1\">false</AnyBoolean>\n"
        "  <AnyStringSet key=\"visitedNeighborhoods\" type=\"0xad9a861e\">\n    <Element>N001_Neighborhood</Element>\n  </AnyStringSet>\n"
        "  <AnyStringSet key=\"visitedNeighborhoodsNoCollege\" type=\"0xad9a861e\"/>\n"
        "  <AnyBoolean key=\"quickTips\" type=\"0xcba908e1\">yes</AnyBoolean>\n</cGZPropertySetString>\n");
    CHECK(props.flag("edgeScrolling") == true && props.flag("rotateCameraSims1Mode") == false);
    CHECK(props.values.at("horzedgescrollrate") == "0.5" && !props.values.contains("visitedNeighborhoods"));
    CHECK(!props.flag("quickTips") && !props.flag("missing") && !props.values.contains("visitedNeighborhoodsNoCollege"));
    // A file cut short keeps what came before the break.
    const auto cut = ts2::content::parseUserProps("<AnyBoolean key=\"a\" type=\"0x1\">true</AnyBoolean><AnyBoolean key=\"b\" type=\"0x1\">tr");
    CHECK(cut.flag("a") == true && !cut.values.contains("b"));
    CHECK(ts2::content::parseUserProps("<Any").values.empty() && ts2::content::parseUserProps("<Any key=\"x\">").values.empty());
    CHECK(ts2::content::readUserProps("no such folder").values.empty());
}

void neoTs2SettingsKeepToTheirOwnFile() {
    const auto folder = std::filesystem::temp_directory_path() / "neots2-props-test";
    std::error_code error;
    std::filesystem::remove_all(folder, error);
    CHECK(ts2::content::saveNeoProps(folder, {{"fullscreen", {"true", true}}, {"frameLimit", {"60", false}}}));
    const auto own = ts2::content::readNeoProps(folder);
    CHECK(own.flag("fullscreen") == true && own.values.at("frameLimit") == "60");
    // A later change edits the one setting in place, and the game's file isn't touched.
    CHECK(ts2::content::saveNeoProps(folder, {{"frameLimit", {"30", false}}}));
    const auto changed = ts2::content::readNeoProps(folder);
    CHECK(changed.flag("fullscreen") == true && changed.values.at("frameLimit") == "30");
    CHECK(!std::filesystem::exists(folder / "Config" / "userProps.xml"));
    std::filesystem::remove_all(folder, error);
}

void launcherAndGameShareTheScreenChoice() {
    using namespace ts2::settings;
    std::error_code error;
    const auto folder = std::filesystem::temp_directory_path(error) / "neots2-screen-choice-test";
    std::filesystem::remove_all(folder, error);
    CHECK(readScreenChoice(folder) == ScreenChoice{});
    CHECK(ts2::content::saveUserProps(folder, {{"edgeScrolling", {"false", true}}}));
    CHECK(saveScreenSize(folder, 1920, 1080) && saveFullscreen(folder, true));
    CHECK((readScreenChoice(folder) == ScreenChoice{1920, 1080, true}));
    const auto props = ts2::content::readUserProps(folder);
    CHECK(props.flag("edgeScrolling") == false && props.values.at("activeDeviceDisplayMode") == "1920x1080x32x0");
    const auto fileText = [&] {
        std::ifstream in(folder / "Config" / "userProps.xml", std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    const std::string asText = "  <AnyString key=\"activeDeviceDisplayMode\" type=\"0x0b8bea18\">1920x1080x32x0</AnyString>\r\n";
    CHECK(fileText().find(asText) != std::string::npos);
    std::string numbered = "<a>\r\n  <AnyUint32 key=\"activeDeviceDisplayMode\" type=\"0xeb61e4f7\">1x1</AnyUint32>\r\n"
                           "  <AnyBoolean key=\"other\" type=\"0xcba908e1\">true</AnyBoolean>\r\n</cGZPropertySetString>\r\n";
    CHECK(setUserString(numbered, "activeDeviceDisplayMode", "1920x1080x32x0"));
    CHECK(numbered == "<a>\r\n  <AnyBoolean key=\"other\" type=\"0xcba908e1\">true</AnyBoolean>\r\n" + asText + "</cGZPropertySetString>\r\n");
    const WindowRoom room{2556, 1321, 2560, 1440};
    using Sizes = std::vector<std::array<int, 2>>;
    CHECK((screenSizeRows({{1920, 1440}, {1600, 900}, {640, 480}, {1600, 900}, {2560, 1440}}, room) == Sizes{{1600, 900}, {2560, 1440}}));
    CHECK((screenSizeRows({{1920, 1440}, {1600, 900}}, {}) == Sizes{{1600, 900}, {1920, 1440}}));
    CHECK(saveScreenSize(folder, 1600, 900) && saveFullscreen(folder, false));
    CHECK((readScreenChoice(folder) == ScreenChoice{1600, 900, false}));
    for (const char* broken : {"640x480x32x0", "1920", "1920x", "x1080", "99999999999x1080"}) {
        CHECK(ts2::content::saveUserProps(folder, {{"activeDeviceDisplayMode", {broken, false}}}));
        CHECK(readScreenChoice(folder).width == 0);
    }
    CHECK(offersScreenSize(800, 600) && offersScreenSize(3840, 2160) && !offersScreenSize(1080, 1920) && !offersScreenSize(640, 480));
    std::filesystem::remove_all(folder, error);
}

void graphicsOptionButtonsPickTheGamesSettings() {
    using ts2::content::buttonForSetting;
    using ts2::content::GraphicsGroup;
    const auto group = [](std::string_view option) -> const GraphicsGroup& {
        return *std::find_if(std::begin(ts2::content::kGraphicsGroups), std::end(ts2::content::kGraphicsGroups),
                             [&](const GraphicsGroup& g) { return g.option == option; });
    };
    CHECK(buttonForSetting(group("Shadows"), 1) == 0x91u && buttonForSetting(group("Shadows"), 3) == 0x93u);
    // Sim/Object Detail's Low is the rules' Medium, and UI Transparency On is OpaqueUI Off.
    CHECK(buttonForSetting(group("ObjectDetail"), 2) == 0x61u);
    CHECK(buttonForSetting(group("OpaqueUI"), 0) == 0x22u && buttonForSetting(group("OpaqueUI"), 1) == 0x21u);
    // A number from a broken file shows no button.
    CHECK(buttonForSetting(group("Shadows"), 9) == 0u && buttonForSetting(group("Reflection"), -1) == 0u);
    // A saved Smooth Edges choice is a level, or off.
    using ts2::content::savedSmoothEdges;
    CHECK(savedSmoothEdges("1") == 1 && savedSmoothEdges("2") == 2 && savedSmoothEdges("4") == 4 && savedSmoothEdges("8") == 8);
    using ts2::content::savedAmbientOcclusion;
    CHECK(savedAmbientOcclusion("0") == 0 && savedAmbientOcclusion("3") == 3);
    CHECK(savedAmbientOcclusion("4") == 0 && savedAmbientOcclusion("-1") == 0 && savedAmbientOcclusion("x") == 0 && savedAmbientOcclusion("") == 0);
    CHECK(savedSmoothEdges("3") == 1 && savedSmoothEdges("16") == 1 && savedSmoothEdges("-4") == 1 && savedSmoothEdges("4x") == 1 && savedSmoothEdges("") == 1);
}

void optionCaptionsAreReadAsTheGameReadsThem() {
    using Kind = ts2::content::OptionControl::Kind;
    // Captions as the Game Options panel writes them.
    const auto edge = ts2::content::parseOptionCaption("radio:edgeScrolling:bool:0:1");
    CHECK(edge && edge->kind == Kind::Radio && edge->isBool && edge->savedKey() == "edgeScrolling");
    CHECK(edge->savedValue(1) == "false" && edge->savedValue(2) == "true" && edge->savedValue(3).empty());
    CHECK(edge->buttonFor("true") == 2u && edge->buttonFor("false") == 1u && !edge->buttonFor("1"));
    const auto skirt = ts2::content::parseOptionCaption("radioOption:LotSkirtSizeIncrease:int:0:1:2:3");
    CHECK(skirt && skirt->kind == Kind::RadioOption && skirt->savedKey() == "optionLotSkirtSizeIncrease");
    CHECK(skirt->savedValue(4) == "3" && skirt->buttonFor("2") == 3u);
    const auto neighbors = ts2::content::parseOptionCaption("radioOption:EnableLotImpostersInLot:bool:0:1");
    CHECK(neighbors && neighbors->savedValue(2) == "1" && neighbors->buttonFor("1") == 2u);
    const auto fade = ts2::content::parseOptionCaption("radio:neighborhoodPropFadeDistance:int:0:25:50:100:500");
    CHECK(fade && !fade->isBool && fade->buttonFor("50") == 3u && fade->savedValue(5) == "500" && !fade->buttonFor("x"));
    // Other captions, and ones that could put markup into the saved file, are left out.
    CHECK(!ts2::content::parseOptionCaption("Lot View Options") && !ts2::content::parseOptionCaption("radio:a:bool"));
    CHECK(!ts2::content::parseOptionCaption("check:a:bool:0:1") && !ts2::content::parseOptionCaption("radio:a:float:0:1"));
    CHECK(!ts2::content::parseOptionCaption("radio:a\"b:bool:0:1") && !ts2::content::parseOptionCaption("radio:a:int:0:<x>"));
    CHECK(!ts2::content::parseOptionCaption("radio:a:int:0:1:2:3:4:5:6:7:8:9:10:11:12:13:14:15:16"));
}

void graphicsRulesOptionsGiveTheirSettingsProps() {
    // Laid out as the game's Graphics Rules.sgr writes them.
    const std::string_view rules = "seti Off 0\nseti On  1\n"
                                   "option EnableLotImpostersInLot\n        setting $On\n                boolProp enableLotImpostersInLot true\n"
                                   "        setting $Off\n                boolProp enableLotImpostersInLot false\nend\n\n"
                                   "option LotSkirtSizeIncrease\n        setting 0\n                uintProp lotSkirtSizeIncrease 5   # small\n"
                                   "        setting 1\n                uintProp lotSkirtSizeIncrease 9\nend\n";
    CHECK(ts2::content::graphicsOptionProps(rules, "LotSkirtSizeIncrease", 0).at("lotSkirtSizeIncrease") == "5");
    CHECK(ts2::content::graphicsOptionProps(rules, "LotSkirtSizeIncrease", 1).at("lotSkirtSizeIncrease") == "9");
    CHECK(ts2::content::graphicsOptionProps(rules, "EnableLotImpostersInLot", 0).at("enableLotImpostersInLot") == "false");
    CHECK(ts2::content::graphicsOptionProps(rules, "LotSkirtSizeIncrease", 7).empty());
    CHECK(ts2::content::graphicsOptionProps(rules, "Missing", 0).empty());
    ts2::content::UserProps saved;
    CHECK(!ts2::content::savedOptionProp(saved, rules, "LotSkirtSizeIncrease", "lotSkirtSizeIncrease"));
    saved.values["optionLotSkirtSizeIncrease"] = "1";
    saved.values["optionEnableLotImpostersInLot"] = "99999999999999999999";
    CHECK(ts2::content::savedOptionProp(saved, rules, "LotSkirtSizeIncrease", "lotSkirtSizeIncrease") == "9");
    CHECK(!ts2::content::savedOptionProp(saved, rules, "EnableLotImpostersInLot", "enableLotImpostersInLot"));
}

void userOptionsAreSavedKeepingTheRestOfTheFile() {
    std::string xml = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\r\n<cGZPropertySetString>\r\n"
                      "  <AnyBoolean key=\"edgeScrolling\" type=\"0xcba908e1\">true</AnyBoolean>\r\n"
                      "  <AnyStringSet key=\"visitedNeighborhoods\" type=\"0xad9a861e\">\r\n    <Element>N001_Neighborhood</Element>\r\n  </AnyStringSet>\r\n"
                      "  <AnyUint32 key=\"optionLotSkirtSizeIncrease\" type=\"0xeb61e4f7\">0</AnyUint32>\r\n</cGZPropertySetString>\r\n";
    const std::string before = xml;
    CHECK(ts2::content::setUserProp(xml, "edgeScrolling", "false", true));
    CHECK(ts2::content::setUserProp(xml, "optionLotSkirtSizeIncrease", "2", false));
    CHECK(ts2::content::setUserProp(xml, "rotateCameraSims1Mode", "true", true));
    auto expected = before;
    expected.replace(expected.find(">true<") + 1, 4, "false");
    expected.replace(expected.find(">0</AnyUint32>") + 1, 1, "2");
    expected.insert(expected.rfind("</cGZ"), "  <AnyBoolean key=\"rotateCameraSims1Mode\" type=\"0xcba908e1\">true</AnyBoolean>\r\n");
    CHECK(xml == expected);
    const auto props = ts2::content::parseUserProps(xml);
    CHECK(props.flag("edgeScrolling") == false && props.flag("rotateCameraSims1Mode") == true);
    CHECK(props.values.at("optionLotSkirtSizeIncrease") == "2");
    // Nothing that isn't a plain word goes in, and a file without its list is left alone.
    CHECK(ts2::content::setUserProp(xml, "frameLimit", "-2", false) && xml.find("\"frameLimit\" type=\"0xeb61e4f7\">-2<") != std::string::npos);
    CHECK(!ts2::content::setUserProp(xml, "edgeScrolling", "<x>", true) && !ts2::content::setUserProp(xml, "a b", "1", false));
    std::string broken = "<cGZPropertySetString>";
    CHECK(!ts2::content::setUserProp(broken, "a", "1", false) && broken == "<cGZPropertySetString>");
    // A text setting (the speaker mode) is added as the game's AnyString and then replaced in place.
    CHECK(ts2::content::setUserString(xml, "SoundOutputMode", "5.1"));
    CHECK(xml.find("  <AnyString key=\"SoundOutputMode\" type=\"0x0b8bea18\">5.1</AnyString>\r\n") != std::string::npos);
    CHECK(ts2::content::setUserString(xml, "SoundOutputMode", "stereo"));
    CHECK(ts2::content::parseUserProps(xml).values.at("SoundOutputMode") == "stereo" && xml.find("SoundOutputMode") == xml.rfind("SoundOutputMode"));
    CHECK(!ts2::content::setUserString(xml, "SoundOutputMode", "<x>") && !ts2::content::setUserString(broken, "a", "b"));
}

void customPicturesFillCropOrFit() {
    using namespace ts2::content;
    using Place = std::array<std::uint32_t, 4>;
    const auto to = [](std::uint32_t w, std::uint32_t h, PictureFormat format) { return placePicture(w, h, 340, 542, format).to; };
    CHECK((to(156, 243, PictureFormat::Fill) == Place{0, 0, 340, 542}));
    CHECK((to(156, 243, PictureFormat::Fit) == Place{92, 149, 156, 243} && to(156, 243, PictureFormat::Crop) == Place{92, 149, 156, 243}));
    CHECK((to(800, 200, PictureFormat::Fit) == Place{0, 228, 340, 85} && to(200, 800, PictureFormat::Fit) == Place{102, 0, 135, 542}));
    CHECK((to(1000, 800, PictureFormat::Fit) == Place{0, 135, 340, 272}));
    const auto cut = placePicture(800, 200, 340, 542, PictureFormat::Crop);
    CHECK((cut.from == Place{230, 0, 340, 200} && cut.to == Place{0, 171, 340, 200}));
    const auto cover = placePicture(496, 746, 340, 542, PictureFormat::Crop);
    CHECK((cover.from == Place{14, 0, 467, 746} && cover.to == Place{0, 0, 340, 542}));
    ts2::tga::Pixels steps{1, 746, {}};
    for (std::uint32_t y = 0; y < 746; ++y) {
        steps.rgba.insert(steps.rgba.end(), {static_cast<std::uint8_t>(y), static_cast<std::uint8_t>(y >> 8), 0, 255});
    }
    const auto shrunk = pictureOnCanvas(steps, 1, 542, PictureFormat::Fill, 0);
    const auto rowAt = [&](std::size_t y) { return shrunk.rgba[y * 4] | shrunk.rgba[y * 4 + 1] << 8; };
    CHECK(rowAt(0) == 0 && rowAt(1) == 2 && rowAt(317) == 436 && rowAt(541) == 745);
    const ts2::tga::Pixels dot{1, 1, {9, 8, 7, 255}};
    const auto canvas = pictureOnCanvas(dot, 3, 1, PictureFormat::Fit, 0xFFF5DFD0);
    CHECK((canvas.rgba == std::vector<std::uint8_t>{0xF5, 0xDF, 0xD0, 255, 9, 8, 7, 255, 0xF5, 0xDF, 0xD0, 255}));
    const ts2::tga::Pixels faint{1, 1, {9, 8, 7, 40}};
    CHECK((pictureOnCanvas(faint, 3, 1, PictureFormat::Fit, 0xFFF5DFD0).rgba ==
           std::vector<std::uint8_t>{0xF5, 0xDF, 0xD0, 255, 9, 8, 7, 40, 0xF5, 0xDF, 0xD0, 255}));
    CHECK(pictureOnCanvas({}, 2, 2, PictureFormat::Fill, 0xFF010203).rgba[0] == 1);
}

void folderPicturesAreListed() {
    namespace fs = std::filesystem;
    const auto folder = fs::temp_directory_path() / "neots2_custom_pictures_test";
    fs::remove_all(folder);
    fs::create_directories(folder / "sub.png");
    const std::vector<std::uint8_t> targa{0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 1, 0, 24, 0x20, 1, 2, 3, 4, 5, 6};
    const auto write = [&](const fs::path& name, const std::vector<std::uint8_t>& bytes) {
        std::ofstream(folder / name, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    };
    for (const char* name : {"b.tga", "A.TGA", "c.jpeg", "d.gif", "notes.txt"}) {
        write(name, targa);
    }
    write("broken.png", std::vector<std::uint8_t>(30, 'x'));
    const auto files = ts2::content::pictureFiles(folder);
    CHECK(files.size() == 3 && files[0].filename() == "A.TGA" && files[1].filename() == "b.tga" && files[2].filename() == "c.jpeg");
    if (!files.empty()) {
        const auto read = ts2::content::readPictureFile(files[0], {600, 4, 4});
        CHECK(!read.tooLarge && read.picture.width == 2 && read.picture.height == 1);
        CHECK(ts2::content::readPictureFile(files[0], {600, 1, 4}).tooLarge && ts2::content::readPictureFile(files[0], {10, 4, 4}).tooLarge);
    }
    CHECK(ts2::content::pictureFiles(folder / "none").empty());

    std::vector<std::uint8_t> jpeg{0xFF, 0xD8};
    for (int i = 0; i < 2; ++i) {
        jpeg.insert(jpeg.end(), {0xFF, 0xE1, 0xFF, 0xFF});
        jpeg.resize(jpeg.size() + 0xFFFD);
    }
    jpeg.insert(jpeg.end(), {0xFF, 0xC0, 0, 11, 8, 0, 1, 0, 1, 1, 1, 0x11, 0});
    write("late size.jpg", jpeg);
    CHECK(ts2::content::pictureFiles(folder).size() == 4);

    std::vector<std::uint8_t> bitmap{'B', 'M', 58, 0, 0, 0, 0, 0, 0, 0, 54, 0, 0, 0, 40, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 32};
    bitmap.resize(54);
    bitmap.insert(bitmap.end(), {1, 2, 3, 9});
    write("masked.bmp", bitmap);
    write("masked.tga", {0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0, 32, 0x28, 1, 2, 3, 9});
    CHECK((ts2::content::readPictureFile(folder / "masked.bmp", {600, 4, 4}).picture.rgba == std::vector<std::uint8_t>{3, 2, 1, 255}));
    CHECK((ts2::content::readPictureFile(folder / "masked.tga", {600, 4, 4}).picture.rgba == std::vector<std::uint8_t>{3, 2, 1, 9}));
#ifdef _WIN32
    write(std::wstring{L'x', static_cast<wchar_t>(0xD800), L'.', L't', L'g', L'a'}, targa);
    CHECK(ts2::content::pictureFiles(folder).size() == 7);
#endif
    fs::remove_all(folder);
}

void drawingsArePencilSketches() {
    ts2::tga::Pixels picture;
    picture.width = 40;
    picture.height = 30;
    for (unsigned y = 0; y < picture.height; ++y) {
        for (unsigned x = 0; x < picture.width; ++x) {
            const std::uint8_t tone = x < 20 ? 0 : 200;
            picture.rgba.insert(picture.rgba.end(), {tone, tone, tone, 9});
        }
    }
    const auto drawn = ts2::content::pencilSketch(picture);
    const auto at = [&](unsigned x, unsigned y) { return drawn.rgba[(y * drawn.width + x) * 4]; };
    CHECK(drawn.rgba.size() == picture.rgba.size() && drawn.rgba[3] == 255);
    CHECK(at(0, 0) == 102 && at(39, 29) == 222 && at(12, 15) == 102 && at(30, 15) == 222);
    int dark = 0;
    for (unsigned x = 0; x < drawn.width; ++x) {
        dark += at(x, 15) == 70 ? 1 : 0;
    }
    CHECK(dark >= 1 && dark <= 2 && (at(19, 15) == 70 || at(20, 15) == 70));
    CHECK(ts2::content::pencilSketch({}).rgba.empty());
}

void familySnapshotShowsTheFamilyInTheMiddle() {
    const auto plain = [](std::uint32_t width, std::uint32_t height, std::array<std::uint8_t, 4> colour) {
        ts2::tga::Pixels picture{width, height, {}};
        for (std::size_t i = 0; i < std::size_t{width} * height; ++i) {
            picture.rgba.insert(picture.rgba.end(), colour.begin(), colour.end());
        }
        return picture;
    };
    const auto background = plain(60, 45, {200, 100, 50, 0});
    const auto family = plain(32, 32, {0, 0, 100, 128});
    const auto shown = ts2::content::familySnapshot(background, &family, 120);
    CHECK(shown && shown->width == 160 && shown->height == 120 && shown->rgba.size() == std::size_t{160} * 120 * 4);
    const auto at = [&](std::size_t x, std::size_t y) {
        const std::uint8_t* pixel = shown->rgba.data() + (y * 160 + x) * 4;
        return std::array<int, 4>{pixel[0], pixel[1], pixel[2], pixel[3]};
    };
    const std::array<int, 4> beside{200, 100, 50, 255}, over{100, 50, 125, 255};
    CHECK(at(0, 0) == beside && at(19, 60) == beside && at(140, 119) == beside);
    CHECK(at(20, 0) == over && at(139, 119) == over && at(80, 60) == over);

    const auto alone = ts2::content::familySnapshot(background, nullptr, 120);
    CHECK(alone && alone->rgba == plain(160, 120, {200, 100, 50, 255}).rgba);
    const ts2::tga::Pixels broken{32, 32, {1, 2, 3}};
    CHECK(!ts2::content::familySnapshot(broken, &family, 120) && !ts2::content::familySnapshot(background, &broken, 120));
    CHECK(!ts2::content::familySnapshot(background, &family, 0) && !ts2::content::familySnapshot(background, &family, 100000));
}

void visitedNeighborhoodsAndStoryAlbumsAreReadAsTheGameWritesThem() {
    std::string xml = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\r\n<cGZPropertySetString>\r\n"
                      "  <AnyStringSet key=\"visitedNeighborhoods\" type=\"0xad9a861e\">\r\n    <Element>N001_Neighborhood</Element>\r\n  </AnyStringSet>\r\n"
                      "  <AnyStringSet key=\"visitedNeighborhoodsNoCollege\" type=\"0xad9a861e\"/>\r\n</cGZPropertySetString>\r\n";
    CHECK(ts2::content::stringSet(xml, "visitedNeighborhoods") == std::vector<std::string>{"N001_Neighborhood"});
    CHECK(ts2::content::stringSet(xml, "visitedNeighborhoodsNoCollege").empty());
    CHECK(ts2::content::addToStringSet(xml, "visitedNeighborhoods", "N003_University001"));
    CHECK(xml.find("    <Element>N001_Neighborhood</Element>\r\n    <Element>N003_University001</Element>\r\n  </AnyStringSet>") != std::string::npos);
    // An empty list, written as one tag, and a missing one are made as the game writes them.
    CHECK(ts2::content::addToStringSet(xml, "visitedNeighborhoodsNoCollege", "N003_Neighborhood"));
    CHECK(ts2::content::stringSet(xml, "visitedNeighborhoodsNoCollege") == std::vector<std::string>{"N003_Neighborhood"});
    CHECK(ts2::content::addToStringSet(xml, "visitedNeighborhoodsNoDowntown", "N002_Neighborhood"));
    CHECK(xml.find("  <AnyStringSet key=\"visitedNeighborhoodsNoDowntown\" type=\"0xad9a861e\">\r\n    <Element>N002_Neighborhood</Element>\r\n  </AnyStringSet>\r\n</cGZ") !=
          std::string::npos);
    CHECK(!ts2::content::addToStringSet(xml, "visitedNeighborhoods", "<x>"));
    // An album's pages: the snapshot beside the entry file and the text resource of a shipped album.
    const std::string album = "<StoryCreator><ExchangeMetadata><Album><ID>0x00000026</ID>"
                              "<Entry><Snapshot>snapshot_00000026_2ecf5b4e.jpg</Snapshot><Text><![CDATA[]]></Text>"
                              "<TextResourceId>0x00cb000b</TextResourceId></Entry>"  // a text resource id, leakcheck: ok
                              "<Entry><Snapshot>../x.jpg</Snapshot><Text><![CDATA[Mine]]></Text></Entry>"
                              "<Entry><Snapshot>b.jpg</Snapshot><Text><![CDATA[Mine]]></Text><TextResourceId>0x00000000</TextResourceId></Entry>"
                              "</Album></ExchangeMetadata></StoryCreator>";
    const auto pages = ts2::content::parseStoryAlbum(album, "Storytelling");
    CHECK(pages.size() == 2);
    CHECK(pages[0].picture == std::filesystem::path("Storytelling") / "snapshot_00000026_2ecf5b4e.jpg" && pages[0].text.empty() &&
          pages[0].textResource == 0x00cb000b);  // leakcheck: ok
    CHECK(pages[1].text == "Mine" && pages[1].textResource == 0);

    // A neighborhood's albums in the save folder's Storytelling folder: entry files and pictures of
    // those numbers only.
    const std::filesystem::path stories = std::filesystem::temp_directory_path() / ("neots2-albums-test-" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(stories);
    for (const char* name : {"webentry_00000002.xml", "WebEntry_2D7B3372.xml", "snapshot_2d7b3372_4d7d86a8.jpg", "thumbnail_2d7b3372_4d7d86a8.jpg",
                             "webentry_00000003.xml", "snapshot_00000003_0de3054c.jpg", "webentry_00000002.album", "snapshot_2d7b3372.jpg"}) {
        std::ofstream(stories / name) << "x";
    }
    std::vector<std::string> found;
    for (const auto& f : ts2::content::storyAlbumFiles(stories, {2, 0x2d7b3372, 0})) {
        found.push_back(f.filename().string());
    }
    std::sort(found.begin(), found.end());
    const std::vector<std::string> expected{"WebEntry_2D7B3372.xml", "snapshot_2d7b3372_4d7d86a8.jpg", "thumbnail_2d7b3372_4d7d86a8.jpg",
                                            "webentry_00000002.xml"};
    CHECK(found == expected);

    const ts2::tga::Pixels view{200, 150, std::vector<std::uint8_t>(std::size_t{200} * 150 * 4, 200)};
    CHECK(ts2::content::storeSnapshot(stories / "made", 0x2d7b3372, 0x4d7d86a9, view, 50));
    CHECK(std::filesystem::file_size(stories / "made" / "snapshot_2d7b3372_4d7d86a9.jpg") > 100);
    CHECK(std::filesystem::file_size(stories / "made" / "thumbnail_2d7b3372_4d7d86a9.jpg") > 100);
    CHECK(!ts2::content::storeSnapshot(stories / "made", 0x2d7b3372, 0x4d7d86a9, view, 50));
    for (const bool likeGame : {false, true}) {
        const auto read = ts2::content::readPhoto(stories / "made" / "snapshot_2d7b3372_4d7d86a9.jpg", likeGame);
        CHECK(read && read->width == 200 && read->height == 150 && read->rgba.size() == view.rgba.size() && std::abs(read->rgba[0] - 200) < 4);
    }
    CHECK(!ts2::content::storeSnapshot(stories / "made", 1, 2, {200, 150, {}}, 50) &&
          !std::filesystem::exists(stories / "made" / "thumbnail_00000001_00000002.jpg"));
    ts2::tga::Pixels wide{160, 90, std::vector<std::uint8_t>(std::size_t{160} * 90 * 4, 200)};
    for (std::size_t y = 0; y < 90; ++y) {
        for (std::size_t x = 0; x < 20; ++x) {
            std::fill_n(wide.rgba.begin() + static_cast<std::ptrdiff_t>((y * 160 + x) * 4), 4, std::uint8_t{0});
            std::fill_n(wide.rgba.begin() + static_cast<std::ptrdiff_t>((y * 160 + 159 - x) * 4), 4, std::uint8_t{0});
        }
    }
    const auto part = ts2::content::albumPart(wide);
    CHECK(part.width == 120 && part.height == 90 && part.rgba == std::vector<std::uint8_t>(std::size_t{120} * 90 * 4, 200));
    CHECK(ts2::content::albumPart(view).rgba == view.rgba && ts2::content::albumPart({160, 90, {}}).width == 160);
    CHECK(ts2::content::storeSnapshot(stories / "wide", 1, 2, wide, 90));
    const auto wideRead = ts2::content::readPhoto(stories / "wide" / "snapshot_00000001_00000002.jpg");
    CHECK(wideRead && wideRead->width == 120 && wideRead->height == 90);
    const auto small = ts2::content::readPhoto(stories / "wide" / "thumbnail_00000001_00000002.jpg");
    CHECK(small && small->width == 128 && small->height == 96 && small->rgba[0] > 180);
    for (const std::uint32_t side : {8192u, 8200u}) {
        const ts2::tga::Pixels strip{side, 1, std::vector<std::uint8_t>(std::size_t{side} * 4, 200)};
        CHECK(ts2::content::storeSnapshot(stories / "long", 1, side, strip, 90));
        CHECK(ts2::content::readPhoto(ts2::content::photoPicture(stories / "long", {0, 1, side})).has_value() == (side == 8192));
    }
    using ts2::content::AlbumPhoto;
    const auto made = stories / "made";
    CHECK(ts2::content::photoPlace(7) == 't' && ts2::content::photoPlace(1) == 'n');
    CHECK(ts2::content::storeSnapshot(made, 0x2d7b3372, 1, view, 90, 'n') && ts2::content::storeSnapshot(made, 0x2d7b3372, 2, view, 90, 't') &&
          ts2::content::storeSnapshot(made, 0x2d7b3373, 3, view, 90, 'n'));
    CHECK(std::filesystem::exists(made / "tthumbnail_2d7b3372_00000002.jpg"));
    std::filesystem::last_write_time(made / "nthumbnail_2d7b3372_00000001.jpg", std::filesystem::file_time_type::clock::now() + std::chrono::hours(1));
    const auto photos = ts2::content::cameraPhotos(made, 0x2d7b3372);
    CHECK(photos.size() == 2 && photos[0].number == 1 && photos[1].number == 2 && photos[1].place == 't');
    const auto copy = ts2::content::copyPhoto(made, photos[1], 0x99);
    CHECK(copy && copy->album == 0x99 && std::filesystem::exists(made / "tsnapshot_00000099_00000002.jpg"));
    CHECK(!ts2::content::copyPhoto(made, AlbumPhoto{'n', 5, 6}, 0x99));
    ts2::content::PhotoAlbum ordered;
    ordered.number = 0x99;
    ordered.title = "A ]]> B";
    ordered.photos = {*copy, AlbumPhoto{'n', 0x99, 1}};
    CHECK(ts2::content::writePhotoAlbum(made, ordered));
    const auto back = ts2::content::readPhotoAlbum(made, 0x99);
    CHECK(back.size() == 2 && back[0].place == 't' && back[0].number == 2 && back[1].album == 0x99 && back[1].number == 1);
    CHECK(ts2::content::readPhotoAlbum(made, 0x98).empty());

    ts2::content::StoryAlbum story;
    story.number = 0x77;
    story.family = 12;
    story.lot = 0x1f;
    story.familyName = "Broke & <Co>";
    story.linkName = "a]]>b";
    story.lotName = "&amp;";
    story.title = "The \"Title\"";
    story.blog = true;
    story.entries.push_back(ts2::content::entryFor({0, 0x77, 5}));
    story.entries.back().text = "One</Text></Entry><Entry> & two]]>\n<Snapshot>";
    story.entries.push_back(ts2::content::entryFor({'m', 0x77, 6}));
    story.entries.back().textResource = 0x00cb000b;  // a text resource id, leakcheck: ok
    story.keywords = {"cars", "</KeywordList>"};
    story.uploadDescription = "last";
    story.clientEnvironment = "\r\n    <LanguageCode>en-us</LanguageCode>\r\n    <SKU>14726</SKU>\r\n  ";
    CHECK(!ts2::content::hasAlbum(made, 0x77));
    CHECK(ts2::content::writeAlbum(made, story) && ts2::content::hasAlbum(made, 0x77));
    const auto kept = ts2::content::readAlbum(made, 0x77);
    CHECK(kept && kept->family == 12 && kept->lot == 0x1f && kept->familyName == story.familyName && kept->linkName == story.linkName);
    CHECK(kept && kept->lotName == "&amp;" && kept->title == story.title && kept->blog && kept->keywords == story.keywords);
    CHECK(kept && kept->uploadDescription == "last" && kept->entries.size() == 2);
    CHECK(kept && kept->entries[0].text == story.entries[0].text && kept->entries[0].timeStamp == story.entries[0].timeStamp);
    CHECK(kept && kept->entries[1].textResource == story.entries[1].textResource && ts2::content::photoOf(kept->entries[1])->place == 'm');
    CHECK(ts2::content::parseAlbum("<Album><Title>a &lt; b</Title></Album>").title == "a < b");
    CHECK(kept && *kept == story);
    const auto fromGame = ts2::content::parseAlbum("<StoryCreator><ClientEnvironment>\n<SKU>1</SKU></ClientEnvironment><ExchangeMetadata><Album></Album></ExchangeMetadata></StoryCreator>");
    CHECK(fromGame.whole && fromGame.clientEnvironment == "\n<SKU>1</SKU>");
    const auto damaged = ts2::content::parseAlbum("<Album><Entry><Snapshot>me &amp; you.jpg</Snapshot></Entry><Entry><Snapshot>a/b.jpg</Snapshot></Entry></Album>");
    CHECK(!damaged.whole && damaged.entries.size() == 1 && damaged.entries[0].snapshot == "me & you.jpg");
    CHECK(!ts2::content::parseAlbum("<Album><Entry><Snapshot>a.jpg</Snapshot></Entry>").whole && ts2::content::parseAlbum("<Album></Album>").whole);
    CHECK(!ts2::content::parseAlbum("<Album><Entry><Snapshot>a.jpg</Snapshot><Text><![CDATA[</Entry></Album>").whole);
    ts2::content::StoryAlbum named = damaged;
    named.number = 0x79;
    named.whole = true;
    CHECK(ts2::content::writeAlbum(made, named) && ts2::content::readAlbum(made, 0x79) == named);
    CHECK(ts2::content::keepAlbumCopy(made, 0x79) && std::filesystem::exists(made / "webentry_00000079.xml.bak") && !ts2::content::keepAlbumCopy(made, 0x7A));
    std::ofstream(made / "webentry_00000078.xml") << "x";
    CHECK(ts2::content::hasAlbum(made, 0x78) && !ts2::content::readAlbum(made, 0x78));

    CHECK(ts2::content::storeSnapshot(made, 0x77, 9, view, 90) && ts2::content::playerSnapshots(made, 0x77).size() == 1);
    CHECK(!ts2::content::isPhotoCopy(made, {0, 0x77, 9}));
    std::filesystem::last_write_time(made / "snapshot_00000077_00000009.jpg", std::filesystem::file_time_type::clock::now() - std::chrono::hours(1));
    const auto taken = ts2::content::copyPhoto(made, {0, 0x77, 9}, 0x79);
    CHECK(taken && ts2::content::isPhotoCopy(made, *taken) && !ts2::content::isPhotoCopy(made, {0, 0x77, 9}));
    ts2::content::removePhoto(made, *copy);
    CHECK(!std::filesystem::exists(made / "tsnapshot_00000099_00000002.jpg") && !std::filesystem::exists(made / "tthumbnail_00000099_00000002.jpg"));
    CHECK((ts2::content::snapshotSize(1) == std::array{1280u, 720u} && ts2::content::snapshotSize(2) == std::array{1920u, 1080u} &&
           ts2::content::snapshotSize(7) == std::array{3840u, 2160u}));
    CHECK(!ts2::content::snapshotHelpShown(stories, 0x1b));
    ts2::content::rememberSnapshotHelp(stories, 0x1b);
    ts2::content::rememberSnapshotHelp(stories, 0x2d7b3372);
    ts2::content::rememberSnapshotHelp(stories, 0x1b);
    CHECK(ts2::content::snapshotHelpShown(stories, 0x1b) && ts2::content::snapshotHelpShown(stories, 0x2d7b3372) &&
          !ts2::content::snapshotHelpShown(stories, 0x1c));
    {
        std::ifstream in(stories / "Storytelling" / "AlbumHelpHistory.inf", std::ios::binary);
        const std::string history{std::istreambuf_iterator<char>(in), {}};
        CHECK(history == "\r\n\r\n[0000001b]\r\nHelpHistory=1\r\n\r\n[2d7b3372]\r\nHelpHistory=1\r\n");
    }
    std::error_code removed;
    std::filesystem::remove_all(stories, removed);
}

namespace saves {

namespace fs = std::filesystem;

std::vector<std::uint8_t> package(std::uint32_t instance, std::size_t size, std::uint8_t fill) {
    ts2::dbpf::PackageImage image;
    std::vector<std::uint8_t> body(size, fill);
    for (std::size_t i = 0; i < size; i += 7) {
        body[i] = static_cast<std::uint8_t>(i);
    }
    image.resources.push_back(ts2::dbpf::storeResource({0x584F424A, 0xFFFFFFFF, instance, 0}, body));
    image.dataOrder = {0};
    return ts2::dbpf::writeImage(image);
}

std::vector<std::uint8_t> bytesOf(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void put(const fs::path& path, std::span<const std::uint8_t> bytes) {
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

void put(const fs::path& path, std::string_view text) {
    std::ofstream(path, std::ios::binary) << text;
}

// Any save work file left anywhere under the folder, or beside it.
bool workFilesLeft(const fs::path& folder) {
    for (const auto& entry : fs::recursive_directory_iterator(folder)) {
        if (ts2::paths::isWorkName(entry.path().filename())) {
            return true;
        }
    }
    return fs::exists(ts2::content::saveJournalPath(folder));
}

struct Folder {
    fs::path root = fs::temp_directory_path() / ("neots2-save-writer-test-" + std::to_string(std::random_device{}()));
    fs::path saves = root / "saves";
    fs::path lot = saves / "Neighborhoods/N001/Lots/N001_Lot1.package";
    fs::path sim = saves / "Neighborhoods/N001/Characters/N001_User00001.package";
    std::vector<std::uint8_t> oldLot = package(1, 900, 3);
    std::vector<std::uint8_t> newLot = package(1, 1200, 4);
    std::vector<std::uint8_t> oldSim = package(2, 300, 5);
    std::vector<std::uint8_t> newSim = package(2, 500, 6);

    Folder() {
        fs::create_directories(lot.parent_path());
        fs::create_directories(sim.parent_path());
        put(lot, oldLot);
        put(sim, oldSim);
    }
    ~Folder() {
        std::error_code error;
        fs::remove_all(root, error);
    }
};

} // namespace saves

namespace fs = std::filesystem;

// A save replaces and makes packages only inside the save folder's Neighborhoods, and leaves no
// work files behind.
void saveWriterReplacesItsTargets() {
    saves::Folder f;
    const fs::path newSim = f.saves / "Neighborhoods/N001/Characters/N001_User00002.package";
    {
        const ts2::paths::SaveFolderLock lock(f.saves);
        ts2::content::SaveWriter writer(lock);
        writer.add(f.lot, f.newLot, ts2::content::SaveTarget::Replace);
        writer.add(f.sim, f.newSim, ts2::content::SaveTarget::Replace);
        writer.add(newSim, f.oldSim, ts2::content::SaveTarget::Create);
        writer.commit();
    }
    CHECK(saves::bytesOf(f.lot) == f.newLot);
    CHECK(saves::bytesOf(f.sim) == f.newSim);
    CHECK(saves::bytesOf(newSim) == f.oldSim);
    CHECK(!saves::workFilesLeft(f.saves));
}

void saveWriterMakesANeighborhoodsMissingFolders() {
    saves::Folder f;
    const fs::path hoods = f.saves / "Neighborhoods";
    fs::create_directories(hoods / "N002");
    const fs::path sim = hoods / "N002/Characters/N002_User00000.package", lot = hoods / "N002/Lots/N002_Lot1.package";
    const ts2::paths::SaveFolderLock lock(f.saves);
    ts2::content::SaveWriter writer(lock);
    writer.add(sim, f.oldSim, ts2::content::SaveTarget::Create);
    writer.add(lot, f.oldLot, ts2::content::SaveTarget::Create);
    for (const fs::path& wrong : {hoods / "N002/Other/a.package", hoods / "N003/Characters/a.package", hoods / "Characters/a.package",
                                  hoods / "N002/Deeper/Characters/a.package", f.root / "Characters/a.package"}) {
        bool refused = false;
        try {
            writer.add(wrong, f.oldSim, ts2::content::SaveTarget::Create);
        } catch (const ts2::content::SaveError&) {
            refused = true;
        }
        CHECK(refused && !fs::exists(wrong.parent_path()));
    }
    writer.commit();
    CHECK(saves::bytesOf(sim) == f.oldSim && saves::bytesOf(lot) == f.oldLot);
}

// A save can delete a package (a bulldozed lot's) along with the packages it replaces. Failing at
// any move puts the deleted package back, and so does the next start after a crash part way.
void saveWriterDeletesAPackage() {
    {
        saves::Folder f;
        {
            const ts2::paths::SaveFolderLock lock(f.saves);
            ts2::content::SaveWriter writer(lock);
            writer.add(f.sim, f.newSim, ts2::content::SaveTarget::Replace);
            writer.remove(f.lot);
            writer.commit();
        }
        CHECK(!fs::exists(f.lot));
        CHECK(saves::bytesOf(f.sim) == f.newSim);
        CHECK(!saves::workFilesLeft(f.saves));
    }
    for (int failAt = 1; failAt <= 3; ++failAt) {
        saves::Folder f;
        bool failed = false;
        {
            const ts2::paths::SaveFolderLock lock(f.saves);
            ts2::content::SaveWriter writer(lock);
            writer.add(f.sim, f.newSim, ts2::content::SaveTarget::Replace);
            writer.remove(f.lot);
            writer.failAtMoveForTests(failAt);
            try {
                writer.commit();
            } catch (const ts2::content::SaveError&) {
                failed = true;
            }
        }
        CHECK(failed);
        CHECK(saves::bytesOf(f.lot) == f.oldLot && saves::bytesOf(f.sim) == f.oldSim);
        CHECK(!saves::workFilesLeft(f.saves));
    }
    {  // stopped after the lot was moved aside, before the journal was marked done
        saves::Folder f;
        fs::rename(f.lot, ts2::content::oldPackagePath(f.lot));
        saves::put(ts2::content::saveJournalPath(f.saves), "NeoTS2 save journal 1\ndelete N001/Lots/N001_Lot1.package\nend\n");
        const ts2::paths::SaveFolderLock lock(f.saves);
        const auto r = ts2::content::recoverInterruptedSave(lock);
        CHECK(r.problem.empty() && r.restored == 1);
        CHECK(saves::bytesOf(f.lot) == f.oldLot && !saves::workFilesLeft(f.saves));
    }
    {  // a missing package, or one given to add, is refused
        saves::Folder f;
        const ts2::paths::SaveFolderLock lock(f.saves);
        ts2::content::SaveWriter writer(lock);
        int refused = 0;
        try {
            writer.remove(f.saves / "Neighborhoods/N001/Lots/N001_Lot2.package");
        } catch (const ts2::content::SaveError&) {
            ++refused;
        }
        try {
            writer.add(f.lot, f.newLot, ts2::content::SaveTarget::Delete);
        } catch (const ts2::content::SaveError&) {
            ++refused;
        }
        CHECK(refused == 2);
    }
}

// A save can delete a package straight inside the save folder's LotCatalog (a placed catalog lot's),
// and the next start after a crash part way puts it back. It can't write there, or delete deeper.
void saveWriterDeletesALotCatalogPackage() {
    {
        saves::Folder f;
        const fs::path catalog = f.saves / "LotCatalog/cx_00000025.package";
        fs::create_directories(catalog.parent_path());
        saves::put(catalog, f.oldLot);
        {
            const ts2::paths::SaveFolderLock lock(f.saves);
            ts2::content::SaveWriter writer(lock);
            writer.add(f.sim, f.newSim, ts2::content::SaveTarget::Replace);
            writer.remove(catalog);
            writer.commit();
        }
        CHECK(!fs::exists(catalog) && saves::bytesOf(f.sim) == f.newSim);
        CHECK(!saves::workFilesLeft(f.saves));
    }
    {  // stopped after the catalog package was moved aside
        saves::Folder f;
        const fs::path catalog = f.saves / "LotCatalog/cx_00000025.package";
        fs::create_directories(catalog.parent_path());
        saves::put(ts2::content::oldPackagePath(catalog), f.oldLot);
        saves::put(ts2::content::saveJournalPath(f.saves), "NeoTS2 save journal 1\ndelete-catalog cx_00000025.package\nend\n");
        const ts2::paths::SaveFolderLock lock(f.saves);
        const auto r = ts2::content::recoverInterruptedSave(lock);
        CHECK(r.problem.empty() && r.restored == 1);
        CHECK(saves::bytesOf(catalog) == f.oldLot && !saves::workFilesLeft(f.saves));
    }
    {  // a catalog line naming a folder is not one NeoTS2 wrote
        saves::Folder f;
        saves::put(ts2::content::saveJournalPath(f.saves), "NeoTS2 save journal 1\ndelete-catalog a/cx_00000025.package\nend\n");
        const ts2::paths::SaveFolderLock lock(f.saves);
        CHECK(!ts2::content::recoverInterruptedSave(lock).problem.empty());
    }
    {
        saves::Folder f;
        const fs::path catalog = f.saves / "LotCatalog/cx_00000026.package";
        fs::create_directories(catalog.parent_path());
        {
            const ts2::paths::SaveFolderLock lock(f.saves);
            ts2::content::SaveWriter writer(lock);
            writer.add(catalog, f.newLot, ts2::content::SaveTarget::Create);
            writer.remove(f.lot);
            writer.commit();
        }
        CHECK(saves::bytesOf(catalog) == f.newLot && !fs::exists(f.lot) && !saves::workFilesLeft(f.saves));
    }
    {
        saves::Folder f;
        const fs::path catalog = f.saves / "LotCatalog/cx_00000026.package";
        fs::create_directories(catalog.parent_path());
        saves::put(catalog, f.newLot);
        saves::put(ts2::content::saveJournalPath(f.saves), "NeoTS2 save journal 1\ncreate-catalog cx_00000026.package\nend\n");
        const ts2::paths::SaveFolderLock lock(f.saves);
        CHECK(ts2::content::recoverInterruptedSave(lock).problem.empty());
        CHECK(!fs::exists(catalog) && !saves::workFilesLeft(f.saves));
    }
    {
        saves::Folder f;
        const fs::path catalog = f.saves / "LotCatalog/cx_00000025.package";
        const fs::path deeper = f.saves / "LotCatalog/a/cx_00000026.package";
        fs::create_directories(deeper.parent_path());
        saves::put(catalog, f.oldLot);
        saves::put(deeper, f.oldLot);
        const ts2::paths::SaveFolderLock lock(f.saves);
        ts2::content::SaveWriter writer(lock);
        int refused = 0;
        for (const auto& attempt : {std::function<void()>([&] { writer.add(catalog, f.newLot, ts2::content::SaveTarget::Replace); }),
                                    std::function<void()>([&] { writer.add(f.saves / "LotCatalog/a/cx_1.package", f.newLot, ts2::content::SaveTarget::Create); }),
                                    std::function<void()>([&] { writer.remove(deeper); })}) {
            try {
                attempt();
            } catch (const ts2::content::SaveError&) {
                ++refused;
            }
        }
        CHECK(refused == 3);
    }
}

// A package another program holds open can't be moved aside on Windows. The save is undone and says
// why, so the player can close that program, often the game itself.
void saveWriterSaysWhenAnotherProgramHoldsAPackage() {
#ifdef _WIN32
    saves::Folder f;
    std::string message;
    {
        std::ifstream held(f.lot, std::ios::binary);  // opened without delete sharing, as other programs do
        const ts2::paths::SaveFolderLock lock(f.saves);
        ts2::content::SaveWriter writer(lock);
        writer.add(f.lot, f.newLot, ts2::content::SaveTarget::Replace);
        try {
            writer.commit();
        } catch (const ts2::content::SaveError& e) {
            message = e.what();
        }
    }
    CHECK(message.find("another program has it open") != std::string::npos);
    CHECK(saves::bytesOf(f.lot) == f.oldLot);
    CHECK(!saves::workFilesLeft(f.saves));
#endif
}

// Anything a save shouldn't touch is refused before a byte is written.
void saveWriterRefusesWrongTargets() {
    saves::Folder f;
    const ts2::paths::SaveFolderLock lock(f.saves);
    ts2::content::SaveWriter writer(lock);
    auto refused = [&](const fs::path& target, std::span<const std::uint8_t> bytes, ts2::content::SaveTarget kind) {
        try {
            writer.add(target, std::vector<std::uint8_t>(bytes.begin(), bytes.end()), kind);
        } catch (const ts2::content::SaveError&) {
            return true;
        }
        return false;
    };
    using ts2::content::SaveTarget;
    saves::put(f.saves / "Outside.package", f.oldLot);
    saves::put(f.saves / "Neighborhoods/N001/notes.txt", "notes");
    saves::put(f.saves / "Neighborhoods/N001/Text.package", "not a package");
    CHECK(refused(f.saves / "Outside.package", f.newLot, SaveTarget::Replace));                     // outside Neighborhoods
    CHECK(refused(f.saves / "Neighborhoods/../Outside.package", f.newLot, SaveTarget::Replace));     // led outside
    CHECK(refused(f.root / "N001_Lot1.package", f.newLot, SaveTarget::Create));                       // outside the save folder
    CHECK(refused(f.saves / "Neighborhoods/N001/notes.txt", f.newLot, SaveTarget::Replace));          // not a package name
    CHECK(refused(f.saves / "Neighborhoods/N001/Text.package", f.newLot, SaveTarget::Replace));       // not a package inside
    CHECK(refused(f.saves / "Neighborhoods/N001/Lots/N001_Lot2.package", f.newLot, SaveTarget::Replace));  // missing
    CHECK(refused(f.lot, f.newLot, SaveTarget::Create));                                              // already there
    CHECK(refused(f.saves / "Neighborhoods/N009/N009_Neighborhood.package", f.newLot, SaveTarget::Create));  // no such folder
    const std::vector<std::uint8_t> broken(f.newLot.begin(), f.newLot.end() - 3);
    CHECK(refused(f.lot, broken, SaveTarget::Replace));                                               // not a whole package
    CHECK(!refused(f.lot, f.newLot, SaveTarget::Replace));
    CHECK(refused(f.lot, f.newLot, SaveTarget::Replace));                                             // twice in one save
    {
        const ts2::paths::SaveFolderLock second(f.saves);  // another NeoTS2: busy, not held
        ts2::content::SaveWriter other(second);
        bool notHeld = false;
        try {
            other.add(f.sim, f.newSim, SaveTarget::Replace);
        } catch (const ts2::content::SaveError&) {
            notHeld = true;
        }
        CHECK(!second.held() && notHeld);
    }
    CHECK(saves::bytesOf(f.saves / "Outside.package") == f.oldLot);
    CHECK(saves::bytesOf(f.lot) == f.oldLot);
}

// A save that fails at any of its moves puts every target back as it was.
void saveWriterUndoesAFailedSave() {
    for (int failAt = 1; failAt <= 4; ++failAt) {
        saves::Folder f;
        bool failed = false;
        {
            const ts2::paths::SaveFolderLock lock(f.saves);
            ts2::content::SaveWriter writer(lock);
            writer.add(f.lot, f.newLot, ts2::content::SaveTarget::Replace);
            writer.add(f.sim, f.newSim, ts2::content::SaveTarget::Replace);
            writer.failAtMoveForTests(failAt);
            try {
                writer.commit();
            } catch (const ts2::content::SaveError&) {
                failed = true;
            }
        }
        CHECK(failed);
        CHECK(saves::bytesOf(f.lot) == f.oldLot);
        CHECK(saves::bytesOf(f.sim) == f.oldSim);
        CHECK(!saves::workFilesLeft(f.saves));
    }
}

// After a crash part way through a save, the next start puts every target back as it was, or keeps
// the new save once the journal says it was done. A journal it can't trust leaves everything alone.
void deletedNeighborhoodsGoWithTheirPlaces() {
    saves::Folder f;
    const auto hood = f.saves / "Neighborhoods" / "N001", other = f.saves / "Neighborhoods" / "N002";
    const auto props = f.saves / "Config" / "userProps.xml";
    fs::create_directories(other);
    fs::create_directories(props.parent_path());
    saves::put(hood / "N001_Neighborhood.package", "main");
    saves::put(hood / "N001_University001.package", "college");
    saves::put(other / "N002_Neighborhood.package", "other");
    std::string xml = "<cGZPropertySetString>\r\n</cGZPropertySetString>\r\n";
    CHECK(ts2::content::addToStringSet(xml, "visitedNeighborhoods", "N001_Neighborhood"));
    CHECK(ts2::content::addToStringSet(xml, "visitedNeighborhoods", "N002_Neighborhood"));
    CHECK(ts2::content::addToStringSet(xml, "visitedNeighborhoods", "N001_University001"));
    CHECK(ts2::content::addToStringSet(xml, "visitedNeighborhoodsNoNeighborhoodForEP16", "N001_Neighborhood"));
    saves::put(props, xml);
    {
        const ts2::paths::SaveFolderLock lock(f.saves);
        CHECK(!ts2::content::deleteNeighborhood(lock, f.saves / "Neighborhoods").problem.empty());
        CHECK(!ts2::content::deleteNeighborhood(lock, f.saves / "Neighborhoods" / "N009").problem.empty());
        CHECK(fs::exists(hood) && fs::exists(other));
        const auto deleted = ts2::content::deleteNeighborhood(lock, hood);
        CHECK(deleted.problem.empty() && !fs::exists(hood) && fs::exists(deleted.leftover / "N001_University001.package"));
        CHECK(fs::exists(other / "N002_Neighborhood.package"));
        CHECK(ts2::content::recoverInterruptedSave(lock).problem.empty() && !fs::exists(deleted.leftover));
    }
    CHECK(ts2::content::readUserStringSet(f.saves, "visitedNeighborhoods") == std::vector<std::string>{"N002_Neighborhood"});
    const auto after = saves::bytesOf(props);
    CHECK(std::string(after.begin(), after.end()) ==
          "<cGZPropertySetString>\r\n  <AnyStringSet key=\"visitedNeighborhoods\" type=\"0xad9a861e\">\r\n    <Element>N002_Neighborhood</Element>\r\n"
          "  </AnyStringSet>\r\n  <AnyStringSet key=\"visitedNeighborhoodsNoNeighborhoodForEP16\" type=\"0xad9a861e\"/>\r\n</cGZPropertySetString>\r\n");
}

void interruptedSavesAreUndone() {
    using ts2::content::newPackagePath;
    using ts2::content::oldPackagePath;
    const std::string listed = "NeoTS2 save journal 1\nreplace N001/Lots/N001_Lot1.package\nreplace N001/Characters/N001_User00001.package\n";
    auto recover = [](const saves::Folder& f) {
        const ts2::paths::SaveFolderLock lock(f.saves);
        return ts2::content::recoverInterruptedSave(lock);
    };
    {  // stopped between the two moves of the first target
        saves::Folder f;
        fs::rename(f.lot, oldPackagePath(f.lot));
        saves::put(newPackagePath(f.lot), f.newLot);
        saves::put(newPackagePath(f.sim), f.newSim);
        saves::put(ts2::content::saveJournalPath(f.saves), listed + "end\n");
        const auto r = recover(f);
        CHECK(r.problem.empty() && r.restored == 1);
        CHECK(saves::bytesOf(f.lot) == f.oldLot && saves::bytesOf(f.sim) == f.oldSim && !saves::workFilesLeft(f.saves));
    }
    {  // stopped after both targets were swapped, before the journal was marked done
        saves::Folder f;
        fs::rename(f.lot, oldPackagePath(f.lot));
        saves::put(f.lot, f.newLot);
        fs::rename(f.sim, oldPackagePath(f.sim));
        saves::put(f.sim, f.newSim);
        saves::put(ts2::content::saveJournalPath(f.saves), listed + "end\n");
        const auto r = recover(f);
        CHECK(r.problem.empty() && r.restored == 2);
        CHECK(saves::bytesOf(f.lot) == f.oldLot && saves::bytesOf(f.sim) == f.oldSim && !saves::workFilesLeft(f.saves));
    }
    {  // stopped after the journal was marked done: the new save stays
        saves::Folder f;
        fs::rename(f.lot, oldPackagePath(f.lot));
        saves::put(f.lot, f.newLot);
        saves::put(ts2::content::saveJournalPath(f.saves), listed + "end\ndone\n");
        const auto r = recover(f);
        CHECK(r.problem.empty() && r.restored == 0);
        CHECK(saves::bytesOf(f.lot) == f.newLot && saves::bytesOf(f.sim) == f.oldSim && !saves::workFilesLeft(f.saves));
    }
    {  // stopped while the journal was being written: no move had started
        saves::Folder f;
        saves::put(newPackagePath(f.lot), f.newLot);
        saves::put(ts2::content::saveJournalPath(f.saves), "NeoTS2 save journal 1\nreplace N001/Lots/N0");
        const auto r = recover(f);
        CHECK(r.problem.empty() && saves::bytesOf(f.lot) == f.oldLot && !saves::workFilesLeft(f.saves));
    }
    {  // stopped before the journal: only new packages beside the targets
        saves::Folder f;
        saves::put(newPackagePath(f.sim), f.newSim);
        const auto r = recover(f);
        CHECK(r.problem.empty() && r.cleaned == 1 && saves::bytesOf(f.sim) == f.oldSim && !saves::workFilesLeft(f.saves));
    }
    for (const std::string journal : {std::string("not a journal\n"), std::string("NeoTS2 save journal 1\nreplace ../../Other.package\nend\n"),
                                      std::string("NeoTS2 save journal 1\nreplace N001/Lots/notes.txt\nend\n")}) {
        saves::Folder f;
        fs::rename(f.lot, oldPackagePath(f.lot));
        saves::put(f.lot, f.newLot);
        saves::put(ts2::content::saveJournalPath(f.saves), journal);
        const auto r = recover(f);
        CHECK(!r.problem.empty());
        CHECK(saves::bytesOf(f.lot) == f.newLot && saves::bytesOf(oldPackagePath(f.lot)) == f.oldLot);  // untouched
        const ts2::paths::SaveFolderLock lock(f.saves);
        ts2::content::SaveWriter writer(lock);
        writer.add(f.sim, f.newSim, ts2::content::SaveTarget::Replace);
        bool refused = false;
        try {
            writer.commit();
        } catch (const ts2::content::SaveError&) {
            refused = true;
        }
        CHECK(refused && saves::bytesOf(f.sim) == f.oldSim);
    }
}

void anApartmentSharesItsBuilding() {
    using namespace ts2;
    using Body = std::vector<std::uint8_t>;
    constexpr std::uint32_t kLocal = 0xFFFFFFFF;
    const dbpf::ResourceKey floors{types::kArray3D, kLocal, content::kFloorGridInstance, 0}, lists{types::kArray3D, kLocal, content::kListGridInstance, 0};
    const dbpf::ResourceKey bounds{types::kWorldDatabase, kLocal, 0, 0}, sims{types::kSavedPerson, kLocal, 5, 0};
    const dbpf::ResourceKey walls{types::kWallGraph, kLocal, content::kWallGraphInstance, 0}, standIns{lotrecords::kPairTableType, kLocal, 0, 0};
    const auto lot = [&](std::uint8_t own, std::uint8_t building, std::int32_t top) {
        dbpf::PackageImage image;
        const auto put = [&](const dbpf::ResourceKey& key, const Body& body) {
            image.resources.push_back(dbpf::storeResource(key, body));
            image.dataOrder.push_back(image.resources.size() - 1);
        };
        put(sims, Body(20, own));
        put(floors, Body(100, building));
        put(lists, Body(30, own));
        put(standIns, Body(12, own));
        put(bounds, worlddb::writeRecord({{0, 0, 0, 29, 29, top}, std::nullopt}));
        return image;
    };
    const auto bodyAt = [](const dbpf::PackageImage& image, const dbpf::ResourceKey& key) {
        const auto r = std::ranges::find(image.resources, key, &dbpf::StoredResource::key);
        return r == image.resources.end() ? Body{} : r->compressed ? qfs::decompress(r->bytes) : r->bytes;
    };
    const dbpf::PackageImage loaded = lot(1, 1, 4), other = lot(2, 1, 4);
    dbpf::PackageImage saved = lot(1, 3, 4);
    saved.resources.push_back(dbpf::storeResource(walls, Body(40, 6)));
    saved.dataOrder.push_back(saved.resources.size() - 1);
    CHECK(content::sameBuilding(loaded, other) && !content::sameBuilding(loaded, saved));
    CHECK(content::sameLotBounds(loaded, saved) && !content::sameLotBounds(loaded, lot(1, 1, 5)));

    dbpf::PackageImage updated = other;
    content::copyBuilding(updated, saved);
    CHECK(content::sameBuilding(updated, saved) && updated.resources.size() == other.resources.size() + 1);
    CHECK(bodyAt(updated, floors) == Body(100, 3) && bodyAt(updated, walls) == Body(40, 6) && bodyAt(updated, standIns) == Body(12, 1));
    CHECK(bodyAt(updated, sims) == Body(20, 2) && bodyAt(updated, lists) == Body(30, 2));
    const dbpf::PackageImage back = dbpf::readImage(dbpf::writeImage(updated));
    CHECK(content::sameBuilding(back, saved) && bodyAt(back, sims) == Body(20, 2));
}

// The lot's walls, coverings, pattern maps and floor grid go back into its package, and a wall layer
// it lacks is added.
void buildDataIsPutBackIntoTheLotPackage() {
    using namespace ts2;
    const auto bodyOf = [](const dbpf::StoredResource& r) { return r.compressed ? qfs::decompress(r.bytes) : r.bytes; };
    std::vector<walllayer::Entry> coverings{{7, 1, 0, 0xFFFF}};
    std::map<std::uint16_t, stringmap::Entry> walls{{0, {"blank", 1}}}, floors{{0, {"0000abcd", 4}}};
    lotgrid::Grid grid{true, 2, 2, 1, std::vector<std::uint8_t>(8, 0)};
    dbpf::PackageImage image;
    image.resources.push_back(dbpf::storeResource({types::kWallLayer, 0xFFFFFFFF, content::kWallCoveringLayerInstance, 0}, walllayer::write(coverings)));
    image.resources.push_back(dbpf::storeResource({types::kPatternMap, 0xFFFFFFFF, content::kWallPatternMapInstance, 0}, stringmap::write(walls)));
    image.resources.push_back(dbpf::storeResource({types::kPatternMap, 0xFFFFFFFF, content::kFloorPatternMapInstance, 0}, stringmap::write(floors)));
    image.resources.push_back(dbpf::storeResource({types::kArray3D, 0xFFFFFFFF, content::kFloorGridInstance, 0}, lotgrid::writeGrid(grid)));
    // A grid the lot holds at another size stays as it was.
    image.resources.push_back(dbpf::storeResource({types::kArray3D, 0xFFFFFFFF, 9, 0}, lotgrid::writeGrid(grid)));
    const auto keptGrid = image.resources.back().bytes;
    // The stages' sides, which the wall manager edits with the other layers.
    image.resources.push_back(dbpf::storeResource({types::kWallGraph, 0xFFFFFFFF, content::kStageWallGraphInstance, 0}, std::vector<std::uint8_t>(8, 7)));

    content::Lot lot;
    lot.savedWallCoverings = {{7, 1, 1, 0}};
    lot.wallPatterns = {{0, {"blank", 1}}, {1, {"00001234", 1}}};
    lot.floorPatterns = floors;
    array3d::Array3D floor;
    floor.width = floor.height = floor.levels = 1;
    floor.elementSize = 2;
    floor.elements = {1, 0, 2, 0, 3, 0, 4, 0};
    lot.grids.emplace(content::kFloorGridInstance, floor);
    array3d::Array3D other = floor;
    other.elements.resize(4);
    lot.grids.emplace(9, other);

    wallgraph::WallGraph emptyLayer;
    emptyLayer.rooms = {0};
    lot.wallLayers.emplace(0x19, emptyLayer);
    lot.wallLayers.emplace(content::kStageWallGraphInstance, emptyLayer);
    // Five records rewritten, the missing layer added, and with the stages' sides their coverings and
    // pattern map, which the package lacks.
    CHECK(content::putBuildRecords(image, lot) == 8);
    CHECK(image.resources.size() == 9 && image.resources[6].key.type == types::kWallGraph && image.resources[6].key.instance == 0x19);
    CHECK(image.resources[7].key.type == types::kWallLayer && image.resources[7].key.instance == content::kStageWallLayerInstance);
    CHECK(image.resources[8].key.type == types::kPatternMap && image.resources[8].key.instance == content::kStageWallPatternMapInstance);
    const auto layer = walllayer::parse(bodyOf(image.resources[0]));
    CHECK(layer.size() == 1 && layer[0].wall == 7 && layer[0].left == 1 && layer[0].right == 0);
    const auto patterns = stringmap::parse(bodyOf(image.resources[1]));
    CHECK(patterns.size() == 2 && patterns.at(1).name == "00001234");
    const auto floorBack = lotgrid::readGrid(bodyOf(image.resources[3]));
    CHECK(floorBack && floorBack->cells == floor.elements && floorBack->width == 2);
    CHECK(image.resources[4].bytes == keptGrid);
    CHECK(bodyOf(image.resources[5]) == wallgraph::write(emptyLayer));

    // The first roof adds the roofs' record. Unchanged roofs keep the record the lot came with, and
    // taking the last one down empties it.
    roofs::Roof gable;
    gable.id = 1;
    gable.x1 = gable.y1 = 4;
    gable.type = 4;
    gable.slope = 0.5f;
    lot.roofs = {gable};
    CHECK(content::putBuildRecords(image, lot) > 0 && image.resources.size() == 10);
    CHECK(image.resources[9].key.type == roofs::kType && roofs::parse(bodyOf(image.resources[9])) == lot.roofs);
    auto older = roofs::write(lot.roofs);
    older.push_back(0);
    image.resources[9] = dbpf::storeResource(image.resources[9].key, older);
    (void)content::putBuildRecords(image, lot);
    CHECK(bodyOf(image.resources[9]) == older);
    lot.roofs.clear();
    (void)content::putBuildRecords(image, lot);
    CHECK(roofs::parse(bodyOf(image.resources[9])).empty());

    // A lot from before there were awnings gets their grid with its first one.
    lot.grids.emplace(content::kAwningGridInstance, content::emptyAwningGrid(2, 2, 1));
    (void)content::putBuildRecords(image, lot);
    const auto awnings = image.resources.size() == 11 ? lotgrid::readGrid(bodyOf(image.resources[10])) : std::nullopt;
    CHECK(awnings && image.resources[10].key.instance == content::kAwningGridInstance && awnings->width == 2 && awnings->cells == std::vector<std::uint8_t>(32, 0xFF));
}

void olderWallGraphsTakeTheLotsSize() {
    using namespace ts2;
    constexpr std::size_t kVersionAt = 68;
    constexpr std::uint32_t kRoomGraph = 5;
    wallgraph::WallGraph graph;
    graph.width = 182;
    graph.height = 172;
    graph.levels = 1;
    graph.rooms = {0};
    const auto current = wallgraph::write(graph);
    auto older = current;
    older[kVersionAt] = 2;
    dbpf::PackageImage image;
    const auto add = [&](std::uint32_t type, std::uint32_t instance, const std::vector<std::uint8_t>& body) {
        image.resources.push_back(dbpf::storeResource({type, 0xFFFFFFFF, instance, 0}, body));
        image.dataOrder.push_back(image.resources.size() - 1);
    };
    add(types::kWallGraph, kRoomGraph, older);
    add(types::kWallGraph, content::kWallGraphInstance, older);
    add(types::kWallGraph, content::kLayerGraphInstances[0], current);
    add(types::kArray3D, content::kFloorHeightGridInstance, lotgrid::writeGrid({true, 41, 31, 1, std::vector<std::uint8_t>(41 * 31 * 4, 0)}));

    const auto file = std::filesystem::temp_directory_path() / ("neots2-older-walls-test-" + std::to_string(std::random_device{}()) + ".package");
    {
        const auto bytes = dbpf::writeImage(image);
        std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    const content::Lot lot = content::loadLot(file);
    std::filesystem::remove(file);
    CHECK(lot.roomGraph && lot.roomGraph->width == 41 && lot.roomGraph->height == 31 && lot.roomGraph->levels == 1);
    CHECK(lot.layerGraphs.at(content::kLayerGraphInstances[0]).width == 182);
    CHECK(content::putBuildRecords(image, lot) > 0);
    int checked = 0;
    for (const auto& r : image.resources) {
        if (r.key.type != types::kWallGraph) {
            continue;
        }
        const auto saved = wallgraph::parse(r.compressed ? qfs::decompress(r.bytes) : r.bytes);
        const bool layer = r.key.instance == content::kLayerGraphInstances[0];
        CHECK(saved.version == 3 && saved.width == (layer ? 182 : 41) && saved.height == (layer ? 172 : 31));
        ++checked;
    }
    CHECK(checked == static_cast<int>(std::size(content::kWallLayerInstances)));
}

void aStoreyOpensAsTheGame() {
    using namespace ts2;
    const auto grid = [](std::uint32_t side, std::uint32_t levels, std::size_t size, std::uint8_t fill) {
        array3d::Array3D g;
        g.width = g.height = side;
        g.levels = levels;
        g.elementSize = levels == 0 ? 0 : size;
        g.elements.assign(static_cast<std::size_t>(side) * side * levels * size, fill);
        return g;
    };
    content::Lot lot;
    lot.worldBounds = content::WorldBounds{0, 0, 0, 1, 1, 0};
    wallgraph::WallGraph graph;
    graph.levels = 1;
    graph.rooms = {0};
    lot.roomGraph = graph;
    lot.wallLayers.emplace(5, graph);
    lot.grids.emplace(content::kFloorGridInstance, grid(2, 1, 8, 7));
    lot.grids.emplace(content::kFloorTurnGridInstance, grid(2, 1, 2, 0x22));
    lot.grids.emplace(content::kSurfaceGridInstance, grid(2, 1, 4, 0));
    lot.grids.emplace(content::kLockedTileGridInstance, grid(2, 1, 1, 0));
    lot.grids.at(content::kLockedTileGridInstance).elements[3] = 1;
    lot.grids.emplace(content::kPlatformRegionGridInstance, grid(2, 0, 16, 0));
    auto heights = grid(3, 1, 4, 0);
    const float raised = 0.75f;
    std::memcpy(heights.elements.data() + 4, &raised, sizeof raised);
    lot.grids.emplace(content::kFloorHeightGridInstance, heights);
    lot.listGrids.emplace(content::kListGridInstance, array3d::ListGrid{2, 2, 1, {{5, 6}, {}, {}, {}}});

    dbpf::PackageImage image;
    const auto add = [&](std::uint32_t type, std::uint32_t instance, const std::vector<std::uint8_t>& body) {
        image.resources.push_back(dbpf::storeResource({type, 0xFFFFFFFF, instance, 0}, body));
    };
    for (const auto& [instance, g] : lot.grids) {
        add(types::kArray3D, instance, lotgrid::writeGrid({true, g.width, g.height, g.levels, g.elements}));
    }
    add(types::kArray3D, content::kListGridInstance,
        lotgrid::writeGrid({true, 2, 2, 1, {2, 0, 0, 0, 5, 0, 0, 0, 6, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}}));
    add(types::kWallGraph, 5, wallgraph::write(graph));
    worlddb::Record world;
    world.values = {0, 0, 0, 1, 1, 0};
    world.text = "name";
    lot.lightingFile = "name";
    add(types::kWorldDatabase, 0, worlddb::writeRecord(world));

    CHECK(!content::openStoreysTo(lot, 0));
    CHECK(content::openStoreysTo(lot, 1));
    CHECK(lot.worldBounds->maxLevel == 1 && lot.roomGraph->levels == 2 && lot.wallLayers.at(5).levels == 2);
    CHECK(lot.grids.at(content::kFloorHeightGridInstance).f32(1, 0, 0, 0) == 3.0f);
    CHECK(lot.grids.at(content::kFloorHeightGridInstance).f32(1, 0, 1, 0) == 3.75f);
    CHECK(lot.grids.at(content::kFloorGridInstance).i16(0, 1, 1, 3) == 0x0707 && lot.grids.at(content::kFloorGridInstance).i16(1, 1, 1, 3) == 0);
    CHECK(lot.grids.at(content::kFloorTurnGridInstance).elements.back() == 0x11);
    CHECK(lot.grids.at(content::kSurfaceGridInstance).elements.back() == 1);
    CHECK((lot.grids.at(content::kLockedTileGridInstance).elements == std::vector<std::uint8_t>{0, 0, 0, 1, 0, 0, 0, 1}));
    CHECK(lot.grids.at(content::kPlatformRegionGridInstance).levels == 1 && lot.grids.at(content::kPlatformRegionGridInstance).elements == std::vector<std::uint8_t>(64, 0xFF));
    CHECK(lot.listGrids.at(content::kListGridInstance).cells.size() == 8);

    // A save writes the new storey, and reading it gives the same lot.
    CHECK(content::putBuildRecords(image, lot) > 0);
    for (const auto& r : image.resources) {
        const auto body = r.compressed ? qfs::decompress(r.bytes) : r.bytes;
        if (r.key.type == types::kArray3D && r.key.instance == content::kListGridInstance) {
            const auto lists = array3d::parseLists(body);
            CHECK(lists.levels == 2 && lists.cells == lot.listGrids.at(content::kListGridInstance).cells);
        } else if (r.key.type == types::kArray3D) {
            const auto g = array3d::parse(body);
            CHECK(g.levels == lot.grids.at(r.key.instance).levels && g.elements == lot.grids.at(r.key.instance).elements);
        } else if (r.key.type == types::kWorldDatabase) {
            const auto written = worlddb::readRecord(body);
            CHECK(written && written->values == (std::array<std::int32_t, 6>{0, 0, 0, 1, 1, 1}) && written->text == "name");
        }
    }

    content::Lot dug = lot;
    CHECK(content::openStoreyBelow(dug) && !content::openStoreyBelow(dug));
    CHECK(dug.worldBounds->minLevel == -1 && dug.roomGraph->firstLevel == -1 && dug.roomGraph->levels == 3 && dug.wallLayers.at(5).firstLevel == -1);
    CHECK(content::groundGridLevel(dug) == 1);
    CHECK(dug.grids.at(content::kFloorHeightGridInstance).f32(0, 0, 1, 0) == -2.25f && dug.grids.at(content::kFloorHeightGridInstance).f32(1, 0, 1, 0) == 0.75f);
    CHECK(dug.grids.at(content::kFloorGridInstance).i16(0, 1, 1, 3) == 0 && dug.grids.at(content::kFloorGridInstance).i16(1, 1, 1, 3) == 0x0707);
    CHECK(dug.grids.at(content::kLockedTileGridInstance).elements[3] == 1 && dug.grids.at(content::kSurfaceGridInstance).elements[0] == 1);
    CHECK(dug.grids.at(content::kPlatformRegionGridInstance).levels == 2 && dug.listGrids.at(content::kListGridInstance).cells[4].size() == 2);
    CHECK(content::storeyBelowEmpty(dug) && !content::storeyBelowEmpty(lot));
    const auto lowestSaved = [&](const content::Lot& built) {
        auto package = image;
        CHECK(content::putBuildRecords(package, built) > 0);
        for (const auto& r : package.resources) {
            if (r.key.type == types::kWorldDatabase) {
                return worlddb::readRecord(r.compressed ? qfs::decompress(r.bytes) : r.bytes)->values[2];
            }
        }
        return 99;
    };
    CHECK(lowestSaved(dug) == 0);
    auto relit = lot;
    relit.lightingFile = "night.txt";
    auto relitImage = image, sameImage = image;
    CHECK(content::putBuildRecords(relitImage, relit) == content::putBuildRecords(sameImage, lot) + 1);
    auto onlyRelit = image;
    CHECK(content::putLightingFile(onlyRelit, lot) == 0 && content::putLightingFile(onlyRelit, relit) == 1 && content::putLightingFile(onlyRelit, relit) == 0);
    dug.grids.at(content::kFloorGridInstance).elements[0] = 1;
    CHECK(!content::storeyBelowEmpty(dug) && lowestSaved(dug) == -1);
    dug.grids.at(content::kFloorGridInstance).elements[0] = 0;
    content::closeStoreyBelow(dug);
    CHECK(dug.worldBounds->minLevel == 0 && dug.roomGraph->firstLevel == 0 && dug.roomGraph->levels == 2);
    CHECK(dug.grids.at(content::kFloorHeightGridInstance).elements == lot.grids.at(content::kFloorHeightGridInstance).elements);
    CHECK(dug.listGrids.at(content::kListGridInstance).cells == lot.listGrids.at(content::kListGridInstance).cells);

    // Building opens five storeys at most, and a lot whose grids don't agree on its storeys stays as it is.
    content::Lot deep = lot;
    deep.worldBounds->minLevel = deep.roomGraph->firstLevel = -1000000;
    CHECK(!content::openStoreysTo(deep, 9));
    CHECK(content::openStoreysTo(lot, 9) && lot.worldBounds->maxLevel == content::kHighestOpenedLevel);
    CHECK(lot.grids.at(content::kFloorHeightGridInstance).f32(4, 0, 1, 0) == 12.75f);
    CHECK(!content::openStoreysTo(lot, 9));
    CHECK(content::openStoreysTo(lot, 9, 5) && lot.worldBounds->maxLevel == 5 && lot.roomGraph->levels == 6);
    content::Lot tall = lot;
    CHECK(content::openStoreysTo(tall, 99, content::kHighestAllowedLevel + 1) && tall.roomGraph->levels == 15 && content::openStoreyBelow(tall) && tall.roomGraph->levels == 16);
    lot.worldBounds->maxLevel = 2;
    CHECK(!content::openStoreysTo(lot, 3) && lot.grids.at(content::kFloorGridInstance).levels == 6);
}

// A package being read can be moved aside, as a save moves a character file it replaces, and goes on
// reading the file it opened.
void anOpenPackageCanBeMovedAside() {
    const std::filesystem::path folder = std::filesystem::temp_directory_path() / "neots2-open-package";
    std::filesystem::remove_all(folder);
    const std::filesystem::path file = folder / "N002_User00211.package", moved = folder / "N002_User00211.package.neots2-old";
    testres::writeFile(file, testres::package({{{0x1, 0, 1, 0}, {1, 2, 3}}, {{0x1, 0, 2, 0}, {4, 5}}}));
    {
        ts2::dbpf::Package open(file);
        CHECK(open.read(open.entries().at(0)) == (std::vector<std::uint8_t>{1, 2, 3}));
        std::error_code error;
        std::filesystem::rename(file, moved, error);
        CHECK(!error);
        CHECK(open.read(open.entries().at(1)) == (std::vector<std::uint8_t>{4, 5}));
    }
    std::error_code error;
    std::filesystem::remove_all(folder, error);
}

// The neighborhoods of a folder come in reverse name order, as the game adds them. A neighborhood's
// list starts with the first of its prefix. Its main neighborhood takes the head when it comes and
// puts that one last, and the others follow in their order.
// Arcs go to friends both ways and relatives who know the Sim back.
void friendsAndRelativesAreFound() {
    const auto relationship = [](std::int32_t flags, std::int32_t kin, std::int32_t forever) {
        std::vector<std::int32_t> values(10);
        values[1] = flags;
        values[3] = kin;
        values[9] = forever;
        return values;
    };
    const std::vector<ts2::content::FriendNeighbor> neighbors{{1, 101, 5}, {2, 102, 5}, {3, 103, 6}, {4, 104, 7}, {5, 105, 8},
                                                              {6, 106, 0}, {7, 107, 9}, {8, 108, 9}};
    ts2::content::RelationshipMap r;
    const auto both = [&](std::int16_t a, std::int16_t b, const std::vector<std::int32_t>& there, const std::vector<std::int32_t>& back) {
        r[{a, b}] = there;
        r[{b, a}] = back;
    };
    both(1, 2, relationship(0x10, 1, 0), relationship(0x10, 1, 0));  // in the family
    both(1, 3, relationship(0x10, 0, 0), relationship(0, 0, 1));     // a friend, the other way forever
    both(2, 4, relationship(0, 0, 0), relationship(0, 4, 0));        // kin by one side's record
    both(1, 5, relationship(0x20, 0, 0), relationship(0, 0, 0));     // a friend on one side only
    both(1, 6, relationship(0x10, 0, 0), relationship(0x10, 0, 0));  // a friend without a family
    r[{std::int16_t{1}, std::int16_t{7}}] = relationship(0, 4, 0);                               // kin who never met the Sim
    both(1, 8, relationship(0, 4, 0), {});                           // or whose record is empty
    CHECK((ts2::content::friendsAndRelatives({101, 102}, neighbors, r) == std::set<std::uint32_t>{103, 104}));
    CHECK((ts2::content::friendsAndRelatives({103}, neighbors, r) == std::set<std::uint32_t>{101}));
    CHECK(ts2::content::friendsAndRelatives({999}, neighbors, r).empty());
}

void neighborhoodsAreListedInTheGamesOrder() {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / ("neots2-hood-order-" + std::to_string(std::random_device{}()));
    fs::create_directories(root / "N002");
    const auto identity = [](std::string_view prefix, std::int32_t id, std::int32_t type) {
        std::vector<std::uint8_t> bytes;
        const auto u32 = [&](std::uint32_t v) {
            for (int i = 0; i < 4; ++i) {
                bytes.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
            }
        };
        u32(4);  // version 4: prefix, id and type
        u32(static_cast<std::uint32_t>(prefix.size()));
        bytes.insert(bytes.end(), prefix.begin(), prefix.end());
        u32(static_cast<std::uint32_t>(id));
        u32(static_cast<std::uint32_t>(type));
        ts2::dbpf::PackageImage image;
        image.resources.push_back(ts2::dbpf::storeResource({ts2::nhoodid::kType, 0xFFFFFFFF, 1, 0}, bytes));
        image.dataOrder = {0};
        return ts2::dbpf::writeImage(image);
    };
    const auto put = [&](const char* name, std::int32_t id, std::int32_t type) {
        const auto bytes = identity("N002", id, type);
        std::ofstream(root / "N002" / name, std::ios::binary)
            .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    };
    put("N002_Downtown001.package", 38, 3);
    put("N002_Neighborhood.package", 2, 1);
    put("n002_suburb001.package", 12, 4);
    put("N002_Suburb002.package", 13, 4);
    put("N002_University001.package", 27, 2);
    std::vector<std::int32_t> order;
    const auto records = ts2::content::neighborhoodRecords(root);
    for (const auto& r : records) {
        order.push_back(r.id);
    }
    CHECK((order == std::vector<std::int32_t>{27, 13, 12, 2, 38}));
    ts2::content::Neighborhood loaded;
    MemoryCodeSource noCode;
    const auto hood = ts2::sim::savedNeighborhood(loaded, noCode, records);
    CHECK(hood->neighborhoodLists->size() == 1 &&
          (hood->neighborhoodLists->at("N002") == std::vector<std::int32_t>{2, 13, 12, 27, 38}));
    CHECK(hood->allNeighborhoods->size() == 5);
    std::error_code ec;
    fs::remove_all(root, ec);
}

void packNeighborhoodsTakeFreeIdsAndTheirAlbumsFollow() {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / ("neots2-hood-ids-" + std::to_string(std::random_device{}()));
    const auto put = [&](std::string_view prefix, std::int32_t id) {
        std::vector<std::uint8_t> bytes;
        const auto u32 = [&](std::uint32_t v) {
            for (int i = 0; i < 4; ++i) {
                bytes.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
            }
        };
        u32(4);  // version 4: prefix, id and type
        u32(static_cast<std::uint32_t>(prefix.size()));
        bytes.insert(bytes.end(), prefix.begin(), prefix.end());
        u32(static_cast<std::uint32_t>(id));
        u32(1);
        ts2::dbpf::PackageImage image;
        image.resources.push_back(ts2::dbpf::storeResource({ts2::nhoodid::kType, 0xFFFFFFFF, 1, 0}, bytes));
        image.dataOrder = {0};
        const auto file = ts2::dbpf::writeImage(image);
        const fs::path folder = root / std::string(prefix);
        fs::create_directories(folder);
        std::ofstream(folder / (std::string(prefix) + "_Neighborhood.package"), std::ios::binary)
            .write(reinterpret_cast<const char*>(file.data()), static_cast<std::streamsize>(file.size()));
    };
    put("E001", 1);
    put("F001", 1);
    put("G001", 5);
    put("N001", 1);
    put("N002", 2);
    put("N003", 3);
    std::map<std::string, std::int32_t> ids;
    for (const auto& r : ts2::content::neighborhoodRecords(root)) {
        ids[r.prefix] = r.id;
    }
    CHECK((ids == std::map<std::string, std::int32_t>{{"E001", 6}, {"F001", 4}, {"G001", 5}, {"N001", 1}, {"N002", 2}, {"N003", 3}}));
    const auto f001 = ts2::content::neighborhoodIdentity(root / "F001" / "F001_Neighborhood.package");
    CHECK(f001 && f001->id == 4);

    const fs::path stories = root / "F001" / "Storytelling";
    fs::create_directories(stories);
    const auto write = [&](const char* name, std::string_view text) {
        std::ofstream(stories / name, std::ios::binary).write(text.data(), static_cast<std::streamsize>(text.size()));
    };
    write("webentry_00000001.album", "<ID>0x00000001</ID>\r\n<Snapshot>snapshot_00000001_0000000a.jpg</Snapshot>");
    write("snapshot_00000001_0000000a.jpg", "s");
    write("thumbnail_00000001_0000000a.jpg", "t");
    write("snapshot_143a8037_0000000b.jpg", "other");
    CHECK(ts2::content::importShippedStoryAlbums(root) == 1);
    std::ifstream in(stories / "webentry_00000004.xml", std::ios::binary);
    const std::string xml{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    CHECK(xml == "<ID>0x00000004</ID>\r\n<Snapshot>snapshot_00000004_0000000a.jpg</Snapshot>\r\n");
    CHECK(fs::exists(stories / "snapshot_00000004_0000000a.jpg") && fs::exists(stories / "thumbnail_00000004_0000000a.jpg"));
    CHECK(fs::exists(stories / "snapshot_143a8037_0000000b.jpg") && !fs::exists(stories / "webentry_00000001.album"));
    CHECK(ts2::content::importShippedStoryAlbums(root) == 0);
    in.close();
    std::error_code ec;
    fs::remove_all(root, ec);
}

// An index reads a package a save replaced again: kept resources at their new places, a dropped
// one gone, a new one found, all under the package's own group.
void aReplacedPackageIsReadAgain() {
    const std::filesystem::path folder = std::filesystem::temp_directory_path() / "neots2-replaced-package";
    std::filesystem::remove_all(folder);
    const std::filesystem::path file = folder / "N002_User00211.package";
    testres::writeFile(file, testres::package({{{0x1, 0xFFFFFFFF, 1, 0}, {1, 2, 3}}, {{0x1, 0xFFFFFFFF, 2, 0}, {4, 5}}}));
    ts2::content::ResourceIndex index;
    index.addPackage(file, 0x7F000001);
    const auto* kept = index.find({0x1, 0x7F000001, 2, 0});
    CHECK(kept != nullptr && index.read(*kept) == (std::vector<std::uint8_t>{4, 5}));
    std::error_code error;
    std::filesystem::rename(file, folder / "old.package", error);
    CHECK(!error);
    testres::writeFile(file, testres::package({{{0x1, 0xFFFFFFFF, 3, 0}, {7, 7, 7, 7}}, {{0x1, 0xFFFFFFFF, 2, 0}, {8, 9, 10}}}));
    index.refreshPackage(file);
    kept = index.find({0x1, 0x7F000001, 2, 0});
    const auto* added = index.find({0x1, 0x7F000001, 3, 0});
    CHECK(kept != nullptr && index.read(*kept) == (std::vector<std::uint8_t>{8, 9, 10}));
    CHECK(added != nullptr && index.read(*added) == (std::vector<std::uint8_t>{7, 7, 7, 7}));
    CHECK(index.find({0x1, 0x7F000001, 1, 0}) == nullptr && index.resources().size() == 2);
    std::filesystem::remove_all(folder, error);
}

void aPackageInMemoryIsReadLikeAFile() {
    const std::filesystem::path folder = std::filesystem::temp_directory_path() / "neots2-memory-package";
    std::filesystem::remove_all(folder);
    ts2::content::ResourceIndex index;
    index.addPackage("made pet.package", testres::package({{{0x1, 0xFFFFFFFF, 1, 0}, {1, 2, 3}}}), 0x7F000001);
    for (std::uint32_t i = 0; i < 20; ++i) {
        const auto file = folder / (std::to_string(i) + ".package");
        testres::writeFile(file, testres::package({{{0x1, 0x5, i, 0}, {static_cast<std::uint8_t>(i)}}}));
        index.addPackage(file);
    }
    for (int pass = 0; pass < 2; ++pass) {
        const auto* held = index.find({0x1, 0x7F000001, 1, 0});
        CHECK(held != nullptr && index.read(*held) == (std::vector<std::uint8_t>{1, 2, 3}));
        for (std::uint32_t i = 0; i < 20; ++i) {
            const auto* r = index.find({0x1, 0x5, i, 0});
            CHECK(r != nullptr && index.read(*r).size() == 1);
        }
    }
    index = {};
    std::error_code error;
    std::filesystem::remove_all(folder, error);
}

// A package read again doesn't take over a key that a package loaded after it holds.
void aReplacedPackageKeepsTheLoadOrder() {
    const std::filesystem::path folder = std::filesystem::temp_directory_path() / "neots2-replaced-order";
    std::filesystem::remove_all(folder);
    const std::filesystem::path first = folder / "first.package", later = folder / "later.package";
    const ts2::scenegraph::Link sharedLink{0x1, 0x5, 9, 0};
    testres::writeFile(first, testres::package({{{0x1, 0x5, 1, 0}, {1}}}));
    testres::writeFile(later, testres::package({{sharedLink, {2, 2}}}));
    ts2::content::ResourceIndex index;
    index.addPackage(first, 0x7F000001);
    index.addPackage(later, 0x7F000002);
    std::error_code error;
    std::filesystem::rename(first, folder / "old.package", error);
    CHECK(!error);
    testres::writeFile(first, testres::package({{{0x1, 0x5, 1, 0}, {1}}, {sharedLink, {3, 3, 3}}}));
    index.refreshPackage(first);
    const auto* found = index.find({0x1, 0x5, 9, 0});
    CHECK(found != nullptr && index.read(*found) == (std::vector<std::uint8_t>{2, 2}));
    std::filesystem::remove_all(folder, error);
}

// Thousands of resources, most of them then dropped by a package read again, still find every
// one that is left and none that went.
void manyResourcesStayFoundAfterDrops() {
    const std::filesystem::path folder = std::filesystem::temp_directory_path() / "neots2-many-resources";
    std::filesystem::remove_all(folder);
    const std::filesystem::path file = folder / "many.package";
    constexpr std::uint32_t kCount = 5000;
    std::vector<testres::Resource> all, kept;
    for (std::uint32_t i = 0; i < kCount; ++i) {
        all.push_back({{0x1, 0x5, i, i % 7}, {static_cast<std::uint8_t>(i)}});
        if (i % 3 == 0) {
            kept.push_back(all.back());
        }
    }
    testres::writeFile(file, testres::package(all));
    ts2::content::ResourceIndex index;
    index.addPackage(file);
    bool found = true;
    for (std::uint32_t i = 0; i < kCount; ++i) {
        found = found && index.find({0x1, 0x5, i, i % 7}) != nullptr;
    }
    CHECK(found && index.resources().size() == kCount);
    std::error_code error;
    std::filesystem::rename(file, folder / "old.package", error);
    CHECK(!error);
    testres::writeFile(file, testres::package(kept));
    index.refreshPackage(file);
    bool right = true;
    for (std::uint32_t i = 0; i < kCount; ++i) {
        const auto* resource = index.find({0x1, 0x5, i, i % 7});
        right = right && (i % 3 == 0 ? resource != nullptr && index.read(*resource) == std::vector<std::uint8_t>{static_cast<std::uint8_t>(i)} : resource == nullptr);
    }
    CHECK(right && index.resources().size() == kept.size());
    std::filesystem::remove_all(folder, error);
}

// A wall levels the ground and pond water under it, and undo puts them back.
void wallsLevelTheGroundUnderThem() {
    using namespace ts2::content;
    constexpr std::uint32_t kSide = 8, kCorners = kSide + 1;
    Lot lot;
    lot.worldBounds = WorldBounds{0, 0, 0, kSide - 1, kSide - 1, 1};
    // Ground rising a quarter a tile along x, the storey above three higher, pond water half under it.
    ts2::array3d::Array3D heights;
    heights.width = heights.height = kCorners;
    heights.levels = 2;
    heights.elementSize = 4;
    ts2::terrain::Array2D water;
    water.width = water.height = kCorners;
    water.elementSize = 4;
    const auto put = [](std::vector<std::uint8_t>& out, float v) {
        const auto bits = std::bit_cast<std::uint32_t>(v);
        for (int i = 0; i < 4; ++i) {
            out.push_back(static_cast<std::uint8_t>(bits >> (8 * i)));
        }
    };
    for (std::uint32_t level = 0; level < 2; ++level) {
        for (std::uint32_t x = 0; x < kCorners; ++x) {
            for (std::uint32_t y = 0; y < kCorners; ++y) {
                put(heights.elements, 0.25f * static_cast<float>(x) + 3.0f * static_cast<float>(level));
                // The water grid runs along x first.
                if (level == 0) {
                    put(water.elements, 0.25f * static_cast<float>(y) - 0.5f);
                }
            }
        }
    }
    lot.grids[kFloorHeightGridInstance] = heights;
    lot.flatGrids[kWaterHeightGridInstance] = water;
    std::map<std::uint32_t, ts2::wallgraph::WallGraph> graphs;
    for (const std::uint32_t instance : {5u, 6u, 7u, 22u, 24u}) {
        ts2::wallgraph::WallGraph g;
        g.width = g.height = static_cast<std::int32_t>(kSide);
        g.levels = 2;
        g.rooms = {0};
        graphs[instance] = g;
    }
    std::map<std::uint32_t, ts2::array3d::Array3D> grids;
    std::vector<ts2::walllayer::Entry> coverings;
    std::map<std::uint16_t, ts2::stringmap::Entry> patterns;
    BuildScripts scripts;
    scripts.addWallStyles("wall 1\ndefaultPattern \"blank\"\nrequiresFlatBottom true\nrequiresFlatTop true\n");
    WallManager walls(graphs, grids, coverings, patterns, {0, 0, 0, kSide - 1, kSide - 1, 1}, scripts);
    TerrainChanges changes;
    TerrainEdit edit(lot, walls, scripts, {}, changes, std::nullopt);
    std::vector<TerrainRefusal> refusals;
    // A wall from (2, 2) to (3, 2) levels its far corner to the start's height, and the storey above
    // with it. The water there goes half under the new ground.
    CHECK(edit.flattenSection({2, 2, 3, 2, 0}, 0.5f, 1, refusals) && refusals.empty());
    CHECK(edit.height({3, 2, 0}) == 0.5f && edit.height({3, 2, 1}) == 3.5f && edit.height({2, 2, 0}) == 0.5f);
    CHECK(lot.flatGrids.at(kWaterHeightGridInstance).f32(3, 2) == 0.0f);
    CHECK(changes.heights().size() == 2 && changes.water().size() == 1);
    // Undo puts the ground and the water back, redo levels them again.
    changes.toggle(lot);
    CHECK(edit.height({3, 2, 0}) == 0.75f && edit.height({3, 2, 1}) == 3.75f && lot.flatGrids.at(kWaterHeightGridInstance).f32(3, 2) == 0.25f);
    changes.toggle(lot);
    CHECK(edit.height({3, 2, 0}) == 0.5f);
    // The lot's edge stays as it is.
    refusals.clear();
    CHECK(!edit.flattenSection({2, 0, 3, 0, 0}, 0.5f, 1, refusals) && !refusals.empty() && refusals.front().code == 0x63);
    CHECK(edit.height({3, 0, 0}) == 0.75f);
    CHECK(edit.flattenLotSteps() == 258);
    TerrainChanges flat;
    TerrainEdit flatten(lot, walls, scripts, {}, flat, std::nullopt);
    flatten.flattenLot();
    for (std::int32_t x = 0; x <= 8; ++x) {
        for (std::int32_t y = 0; y <= 8; ++y) {
            const bool edge = x == 0 || y == 0 || x == 8 || y == 8;
            CHECK(flatten.height({x, y, 0}) == (edge ? 0.25f * static_cast<float>(x) : 0.0f));
        }
    }
    CHECK(flatten.height({5, 5, 1}) == 3.0f && flatten.flattenLotSteps() == 0);
    flat.toggle(lot);
    CHECK(flatten.height({5, 5, 0}) == 1.25f && flatten.height({5, 5, 1}) == 4.25f && flatten.height({3, 2, 0}) == 0.5f);
    TerrainChanges alone;
    TerrainEdit deck(lot, walls, scripts, {}, alone, std::nullopt);
    deck.putCornerAlone({5, 5, 1}, 3.5f);
    CHECK(deck.height({5, 5, 1}) == 3.5f && deck.height({5, 5, 0}) == 1.25f);
    deck.putCornerAlone({5, 5, 1}, 1.5f);
    CHECK(deck.height({5, 5, 1}) == 1.5f && deck.height({5, 5, 0}) == 0.75f);
    deck.putCornerAlone({40, 5, 1}, 1.5f);
    CHECK(alone.heights().size() == 2);
    alone.toggle(lot);
    CHECK(deck.height({5, 5, 1}) == 4.25f && deck.height({5, 5, 0}) == 1.25f);
}

void theGroundMakesRoomForASunkenTub() {
    using namespace ts2::content;
    constexpr std::uint32_t kSide = 8, kCorners = kSide + 1;
    Lot lot;
    lot.worldBounds = WorldBounds{0, 0, 0, kSide - 1, kSide - 1, 1};
    ts2::array3d::Array3D heights;
    heights.width = heights.height = kCorners;
    heights.levels = 2;
    heights.elementSize = 4;
    for (std::uint32_t i = 0; i < 2 * kCorners * kCorners; ++i) {
        const auto bits = std::bit_cast<std::uint32_t>(i < kCorners * kCorners ? -0.9375f : -0.1875f);
        for (int b = 0; b < 4; ++b) {
            heights.elements.push_back(static_cast<std::uint8_t>(bits >> (8 * b)));
        }
    }
    lot.grids[kFloorHeightGridInstance] = heights;
    ts2::array3d::Array3D regions;
    regions.width = regions.height = kSide;
    regions.levels = 1;
    regions.elementSize = 16;
    regions.elements.assign(std::size_t{kSide} * kSide * 16, 0xFF);
    for (std::size_t q = 0; q < 4; ++q) {
        const auto cell = regions.at(0, 3, 4);
        std::fill_n(cell.begin() + static_cast<std::ptrdiff_t>(q * 4), 4, std::uint8_t{0});
        cell[q * 4] = 1;
    }
    lot.grids[kPlatformRegionGridInstance] = regions;
    std::map<std::uint32_t, ts2::wallgraph::WallGraph> graphs;
    for (const std::uint32_t instance : {5u, 6u, 7u, 22u, 24u}) {
        ts2::wallgraph::WallGraph g;
        g.width = g.height = static_cast<std::int32_t>(kSide);
        g.levels = 2;
        g.rooms = {0};
        graphs[instance] = g;
    }
    std::map<std::uint32_t, ts2::array3d::Array3D> grids;
    std::vector<ts2::walllayer::Entry> coverings;
    std::map<std::uint16_t, ts2::stringmap::Entry> patterns;
    const BuildScripts scripts;
    const WallManager walls(graphs, grids, coverings, patterns, {0, 0, 0, kSide - 1, kSide - 1, 1}, scripts);
    TerrainChanges changes;
    TerrainEdit edit(lot, walls, scripts, {}, changes, std::nullopt);
    edit.setFloorAllowed([](const TerrainCorner& t) { return t.level == 1; });
    edit.sinkUnderTub({5, 5, 0});
    CHECK(changes.empty());
    edit.sinkUnderTub({3, 4, 0});
    CHECK(changes.heights().size() == 4);
    for (const auto& c : {TerrainCorner{3, 4, 0}, TerrainCorner{4, 4, 0}, TerrainCorner{3, 5, 0}, TerrainCorner{4, 5, 0}}) {
        CHECK(edit.height(c) == -1.125f && edit.height({c.x, c.y, 1}) == -0.1875f);
    }
    changes.toggle(lot);
    CHECK(edit.height({3, 4, 0}) == -0.9375f);
    changes.toggle(lot);
    TerrainChanges again;
    TerrainEdit(lot, walls, scripts, {}, again, std::nullopt).sinkUnderTub({3, 4, 0});
    CHECK(again.empty());
}

void lightBlockersShareSectionsWithWalls() {
    using namespace ts2::content;
    constexpr std::int32_t kSide = 8;
    std::map<std::uint32_t, ts2::wallgraph::WallGraph> graphs;
    for (const std::uint32_t instance : {5u, 6u, 7u, 22u, 24u, 26u}) {
        ts2::wallgraph::WallGraph g;
        g.width = g.height = kSide;
        g.levels = 1;
        g.rooms = {0};
        graphs[instance] = g;
    }
    std::map<std::uint32_t, ts2::array3d::Array3D> grids;
    std::vector<ts2::walllayer::Entry> coverings;
    std::map<std::uint16_t, ts2::stringmap::Entry> patterns;
    BuildScripts scripts;
    scripts.addWallStyles("wall 1\ndefaultPattern \"blank\"\n");
    WallManager walls(graphs, grids, coverings, patterns, {0, 0, 0, kSide - 1, kSide - 1, 0}, scripts);
    const WallSegment side{2, 2, 3, 2, 0};
    const auto counts = [&] {
        walls.save();
        return std::array<std::size_t, 4>{graphs[5].walls.size(), graphs[7].walls.size(), graphs[24].walls.size(), graphs[26].walls.size()};
    };
    CHECK(walls.addLightBlocker(side) && !walls.addLightBlocker(side.reversed()) && !walls.addLightBlocker({2, 0, 3, 0, 0}));
    CHECK((counts() == std::array<std::size_t, 4>{0, 1, 0, 1}) && !walls.has(side));
    CHECK(walls.add(1, "blank", "blank", side));
    CHECK((counts() == std::array<std::size_t, 4>{1, 1, 1, 1}));
    CHECK(walls.removeLightBlocker(side) && !walls.removeLightBlocker(side));
    CHECK((counts() == std::array<std::size_t, 4>{1, 1, 1, 0}));
    CHECK(walls.addLightBlocker(side) && walls.remove(side));
    CHECK((counts() == std::array<std::size_t, 4>{0, 1, 0, 1}));
    CHECK(walls.removeLightBlocker(side.reversed()));
    CHECK((counts() == std::array<std::size_t, 4>{0, 0, 0, 0}));
}

void seabedRulesComeFromTheInstallsSettings() {
    const auto rules = ts2::content::readSeabedRules("[WaterRenderParameters]\r\n;MaxBeachWidth=9\r\nShallowPaintDepthMax = 4\r\nBeachIntensityFactor=2.5\r\nMaxBeachWidth=x\r\n");
    CHECK(rules.shallowMax == 4.0f && rules.beachIntensity == 2.5f && rules.beachWidth == 1.5f && rules.deepMin == 0.5f);
    const auto broken = ts2::content::readSeabedRules("ShallowPaintDepthMin=3\nBeachPaintPeakDepth=7\nMaxBeachWidth=0\n");
    CHECK(broken.shallowMin == 0.0f && broken.beachPeak == -0.1f && broken.beachWidth == 1.5f);
}

void digsPondsAndPaintsTheirBeds() {
    using namespace ts2::content;
    constexpr std::uint32_t kSide = 8, kCorners = kSide + 1, kPoints = kSide * 4 + 1;
    const auto floats = [](std::size_t count, float v) {
        std::vector<std::uint8_t> out;
        const auto bits = std::bit_cast<std::uint32_t>(v);
        for (std::size_t i = 0; i < count * 4; ++i) {
            out.push_back(static_cast<std::uint8_t>(bits >> (8 * (i % 4))));
        }
        return out;
    };
    Lot lot;
    lot.worldBounds = WorldBounds{0, 0, 0, kSide - 1, kSide - 1, 0};
    ts2::array3d::Array3D heights;
    heights.width = heights.height = kCorners;
    heights.levels = 1;
    heights.elementSize = 4;
    heights.elements = floats(std::size_t{kCorners} * kCorners, 0.0f);
    lot.grids[kFloorHeightGridInstance] = heights;
    lot.flatGrids[kWaterHeightGridInstance] = {1, kCorners, kCorners, 4, floats(std::size_t{kCorners} * kCorners, -0.5f)};
    lot.terrainTextures = ts2::terrain::LotTexture{7, kSide, kSide, "canvas", {"terrain-cliff", "Terrain-Seabed-Deep"}};
    ts2::terrain::Array2D lists{1, kPoints, kPoints, 3, std::vector<std::uint8_t>(std::size_t{kPoints} * kPoints * 3, 0xFF)};
    const std::size_t middle = std::size_t{16} * kPoints + 16;
    lists.elements[middle * 3] = 0;
    lot.flatGrids[kByteListGridInstance] = lists;
    ts2::terrain::Array2D cliff{1, kPoints, kPoints, 1, std::vector<std::uint8_t>(std::size_t{kPoints} * kPoints, 0)};
    const auto noPaint = cliff;
    cliff.elements[middle] = 200;
    lot.flatGrids[kFirstPaintMapInstance] = cliff;
    lot.flatGrids[kFirstPaintMapInstance + 1] = noPaint;
    const Lot before = lot;

    std::map<std::uint32_t, ts2::wallgraph::WallGraph> graphs;
    for (const std::uint32_t instance : {5u, 6u, 7u, 22u, 24u}) {
        ts2::wallgraph::WallGraph g;
        g.width = g.height = static_cast<std::int32_t>(kSide);
        g.levels = 1;
        g.rooms = {0};
        graphs[instance] = g;
    }
    std::map<std::uint32_t, ts2::array3d::Array3D> grids;
    std::vector<ts2::walllayer::Entry> coverings;
    std::map<std::uint16_t, ts2::stringmap::Entry> patterns;
    BuildScripts scripts;
    scripts.addWallStyles("wall 1\nsubmersible false\nrequiresFlatBottom false\nrequiresFlatTop false\nwall 2\nrequiresFlatBottom false\nrequiresFlatTop false\n");
    WallManager walls(graphs, grids, coverings, patterns, {0, 0, 0, kSide - 1, kSide - 1, 0}, scripts);
    CHECK(walls.add(1, "", "", {2, 2, 3, 2, 0}) && walls.add(2, "", "", {5, 6, 6, 6, 0}));
    TerrainChanges changes;
    TerrainEdit edit(lot, walls, scripts, {}, changes, std::nullopt);
    std::vector<TerrainRefusal> refusals;
    CHECK(edit.check({3, 2, 0}, -0.1875f, TerrainEdit::kTerrainToolFlags, &refusals));
    CHECK(!edit.check({3, 2, 0}, -0.1875f, TerrainEdit::kWaterToolFlags, &refusals) && refusals.size() == 1 && refusals.front().code == 0x1E);
    CHECK(edit.check({5, 6, 0}, -0.1875f, TerrainEdit::kWaterToolFlags, nullptr));

    TerrainObject placed;
    TerrainEdit planted(lot, walls, scripts, [&](std::int32_t x, std::int32_t y, std::int32_t level) {
        return x == 5 && y == 5 && level == 0 ? std::vector<TerrainObject>{placed} : std::vector<TerrainObject>{};
    }, changes, std::nullopt);
    const auto digs = [&](std::uint16_t placement, bool bought, std::int32_t x, std::int32_t y, std::uint32_t flags) {
        placed.placement = placement;
        placed.bought = bought;
        refusals.clear();
        const bool allowed = planted.check({x, y, 0}, -0.1875f, flags, &refusals);
        CHECK(allowed || refusals.front().code == 0x62);
        return allowed;
    };
    CHECK(!digs(0x102, true, 5, 5, TerrainEdit::kWaterToolFlags) && !digs(0x102, true, 6, 6, TerrainEdit::kWaterToolFlags));
    CHECK(digs(0x102, true, 7, 6, TerrainEdit::kWaterToolFlags) && digs(0x102, true, 5, 5, TerrainEdit::kTerrainToolFlags));
    CHECK(digs(0x102, false, 5, 5, TerrainEdit::kWaterToolFlags) && digs(0x106, true, 5, 5, TerrainEdit::kWaterToolFlags));
    CHECK(digs(0x4102, true, 5, 5, TerrainEdit::kWaterToolFlags) && !digs(0x2, true, 5, 5, TerrainEdit::kWaterToolFlags));

    SeabedPaint seabed;
    seabed.remember(lot);
    CHECK(seabed.follow(lot, {}).empty());
    const auto water = [&](std::int32_t x, std::int32_t y) { return lot.flatGrids.at(kWaterHeightGridInstance).f32(x, y).value_or(99.0f); };
    edit.digGround({4, 4, 0}, -2.0f);
    CHECK(water(4, 4) == -0.5f);
    edit.floodPond({{4, 4, 0}});
    CHECK(water(4, 4) == -0.3f && water(5, 4) == -0.4f && water(5, 5) == -0.4f && water(6, 4) == -0.5f);
    CHECK(changes.heights().size() == 1 && changes.water().size() == 9);

    CHECK(seabed.follow(lot, {}).size() == 16);
    CHECK((lot.terrainTextures->paints == std::vector<std::string>{"terrain-cliff", "Terrain-Seabed-Deep", "terrain-seabed-shallow", "terrain-beach"}));
    const auto paint = [&](std::uint32_t n, std::int32_t x, std::int32_t y) { return static_cast<int>(lot.flatGrids.at(kFirstPaintMapInstance + n).byte(x, y)); };
    CHECK(paint(0, 16, 16) == 200 && paint(2, 16, 16) == 26 && paint(1, 16, 16) == 28 && paint(3, 16, 16) == 0);
    const auto listed = lot.flatGrids.at(kByteListGridInstance).elements;
    CHECK(listed[middle * 3] == 0 && listed[middle * 3 + 1] == 2 && listed[middle * 3 + 2] == 1);
    CHECK(paint(3, 13, 16) == 111 && paint(2, 13, 16) == 63 && paint(1, 13, 16) == 0 && paint(3, 8, 16) == 0);
    CHECK(seabed.follow(lot, {}).empty());

    const std::vector<std::uint8_t> saved = ts2::terrain::writeByteLists(lot.flatGrids.at(kByteListGridInstance));
    CHECK(ts2::terrain::parseByteLists(saved).elements == listed);
    const auto bodyOf = [](const ts2::dbpf::StoredResource& r) { return r.compressed ? ts2::qfs::decompress(r.bytes) : r.bytes; };
    ts2::dbpf::PackageImage image;
    image.resources.push_back(ts2::dbpf::storeResource({ts2::types::kLotTexture, 0xFFFFFFFF, 0, 0}, ts2::terrain::writeLotTexture(*before.terrainTextures)));
    image.resources.push_back(ts2::dbpf::storeResource({ts2::types::kArray2D, 0xFFFFFFFF, kByteListGridInstance, 0}, ts2::terrain::writeByteLists(lists)));
    CHECK(putBuildRecords(image, before) == 2 && image.resources.size() == 4);
    CHECK(putBuildRecords(image, lot) == 6 && image.resources.size() == 6);
    CHECK(ts2::terrain::parseLotTexture(bodyOf(image.resources[0])).paints == lot.terrainTextures->paints && bodyOf(image.resources[1]) == saved);
    CHECK(image.resources[5].key.instance == kFirstPaintMapInstance + 3 && ts2::terrain::parseArray2D(bodyOf(image.resources[5])).elements == lot.flatGrids.at(kFirstPaintMapInstance + 3).elements);

    changes.toggle(lot);
    CHECK(edit.height({4, 4, 0}) == 0.0f && water(4, 4) == -0.5f && water(5, 5) == -0.5f);
    CHECK(seabed.follow(lot, {}).size() == 16 && paint(2, 16, 16) == 0 && paint(1, 16, 16) == 0 && paint(3, 13, 16) == 0 && paint(0, 16, 16) == 200);
}

void steepGroundIsPaintedAsCliff() {
    using namespace ts2::content;
    constexpr std::int32_t kSide = 6, kCorners = kSide + 1, kPoints = kSide * 4 + 1;
    const auto rules = readCliffRules("[CliffTunables]\r\nCliffAngleMin=38\r\nCliffAngleMax=52\r\n");
    CHECK(rules.angleMin == 38.0f && rules.angleMax == 52.0f);
    CHECK(readCliffRules("CliffAngleMin=60\nCliffAngleMax=52\n").angleMin == 35.0f);
    const auto grid = [&](const auto& at) {
        std::vector<std::uint8_t> out(std::size_t{kCorners} * kCorners * 4);
        for (std::int32_t a = 0; a < kCorners; ++a) {
            for (std::int32_t b = 0; b < kCorners; ++b) {
                const float v = at(a, b);
                std::memcpy(&out[static_cast<std::size_t>(a * kCorners + b) * 4], &v, 4);
            }
        }
        return out;
    };
    Lot lot;
    ts2::array3d::Array3D heights;
    heights.width = heights.height = kCorners;
    heights.levels = 1;
    heights.elementSize = 4;
    const auto flat = grid([](std::int32_t, std::int32_t) { return 0.0f; });
    heights.elements = flat;
    lot.grids[kFloorHeightGridInstance] = heights;
    lot.flatGrids[kWaterHeightGridInstance] = {1, kCorners, kCorners, 4, grid([](std::int32_t, std::int32_t) { return -9.0f; })};
    lot.terrainTextures = ts2::terrain::LotTexture{7, kSide, kSide, "canvas", {"grass"}};
    lot.flatGrids[kByteListGridInstance] = {1, kPoints, kPoints, 3, std::vector<std::uint8_t>(std::size_t{kPoints} * kPoints * 3, 0xFF)};
    lot.flatGrids[kFirstPaintMapInstance] = {1, kPoints, kPoints, 1, std::vector<std::uint8_t>(std::size_t{kPoints} * kPoints, 200)};
    for (std::size_t i = 0; i < std::size_t{kPoints} * kPoints; ++i) {
        lot.flatGrids[kByteListGridInstance].elements[i * 3] = 0;
    }
    const auto paint = [&](std::uint32_t n, std::int32_t x, std::int32_t y) { return static_cast<int>(lot.flatGrids.at(kFirstPaintMapInstance + n).byte(x, y)); };
    const auto ground = [&](const std::vector<std::uint8_t>& elements) { lot.grids[kFloorHeightGridInstance].elements = elements; };

    CliffPaint cliffs;
    cliffs.remember(lot, rules);
    CHECK(!cliffs.follow(lot, rules) && lot.terrainTextures->paints.size() == 1);
    ground(grid([](std::int32_t x, std::int32_t) { return static_cast<float>(x); }));
    CHECK(cliffs.follow(lot, rules) && lot.terrainTextures->paints[1] == "terrain-cliff");
    CHECK(paint(1, 0, 0) == 119 && paint(1, 13, 10) == 119 && paint(1, kPoints - 1, kPoints - 1) == 119 && paint(0, 13, 10) == 136);
    ground(flat);
    CHECK(cliffs.follow(lot, rules) && paint(1, 13, 10) == 0 && paint(0, 13, 10) == 136);
    CHECK(!cliffs.follow(lot, rules));

    ground(grid([](std::int32_t x, std::int32_t y) { return x == 3 && y == 3 ? 4.0f : 0.0f; }));
    CHECK(cliffs.follow(lot, rules));
    CHECK(paint(1, 12, 12) == 0 && paint(1, 10, 10) == 255 && paint(1, 7, 12) == 0 && paint(1, 17, 12) == 0);

    lot.flatGrids[kWaterHeightGridInstance].elements = grid([](std::int32_t, std::int32_t) { return 5.0f; });
    ground(flat);
    CHECK(cliffs.follow(lot, rules) && paint(1, 10, 10) == 0);
    ground(grid([](std::int32_t x, std::int32_t) { return x >= 3 ? 2.0f : 0.0f; }));
    CHECK(!cliffs.follow(lot, rules) && paint(1, 10, 10) == 0);

    ground(grid([](std::int32_t x, std::int32_t) { return x >= 3 ? 3e38f : -3e38f; }));
    (void)cliffs.follow(lot, rules);
    CHECK(paint(1, 10, 10) == 0);
}

// The terrain paint brush: what it lays, where it won't, what it takes away and what undo puts back.
void paintBrushWorksAsTheGames() {
    using namespace ts2::content;
    constexpr std::uint32_t kSide = 4, kCorners = kSide + 1, kPoints = kSide * 4 + 1;
    const auto grid = [](const auto& at) {
        std::vector<std::uint8_t> out(std::size_t{kCorners} * kCorners * 4);
        for (std::uint32_t y = 0; y < kCorners; ++y) {
            for (std::uint32_t x = 0; x < kCorners; ++x) {
                const float v = at(x, y);
                std::memcpy(&out[(std::size_t{y} * kCorners + x) * 4], &v, 4);
            }
        }
        return out;
    };
    Lot lot;
    lot.worldBounds = WorldBounds{0, 0, 0, kSide - 1, kSide - 1, 0};
    ts2::array3d::Array3D heights;
    heights.width = heights.height = kCorners;
    heights.levels = 1;
    heights.elementSize = 4;
    heights.elements = grid([](std::uint32_t, std::uint32_t) { return 0.0f; });
    lot.grids[kFloorHeightGridInstance] = heights;
    ts2::array3d::Array3D floors;
    floors.width = floors.height = kSide;
    floors.levels = 1;
    floors.elementSize = 8;
    floors.elements.assign(std::size_t{kSide} * kSide * 8, 0);
    lot.grids[kFloorGridInstance] = floors;
    lot.flatGrids[kWaterHeightGridInstance] = {1, kCorners, kCorners, 4, grid([](std::uint32_t x, std::uint32_t) { return x == 4 ? 1.0f : -1.0f; })};
    lot.terrainTextures = ts2::terrain::LotTexture{7, kSide, kSide, "canvas", {"terrain-cliff", "grass", "sand", "rock"}};
    lot.flatGrids[kByteListGridInstance] = {1, kPoints, kPoints, 3, std::vector<std::uint8_t>(std::size_t{kPoints} * kPoints * 3, 0xFF)};
    for (std::uint32_t n = 0; n < 4; ++n) {
        lot.flatGrids[kFirstPaintMapInstance + n] = {1, kPoints, kPoints, 1, std::vector<std::uint8_t>(std::size_t{kPoints} * kPoints)};
    }
    const auto strength = [&](std::uint32_t n, std::int32_t x, std::int32_t y) { return static_cast<int>(lot.flatGrids.at(kFirstPaintMapInstance + n).byte(x, y)); };
    const auto listed = [&](std::int32_t x, std::int32_t y) {
        const auto& e = lot.flatGrids.at(kByteListGridInstance).elements;
        const std::size_t at = (static_cast<std::size_t>(y) * kPoints + static_cast<std::size_t>(x)) * 3;
        return std::array<int, 3>{e[at], e[at + 1], e[at + 2]};
    };
    const BrushImage image{2, 2, {100, 100, 100, 100}};
    PaintChanges changes;
    int paid = 0;
    const auto pay = [&] { return ++paid > 0; };
    const auto dab = [&](const std::string& paint, std::int32_t x, std::int32_t y) { return dabPaint(lot, image, {paint, 0.5f, x, y, 1}, pay, changes); };

    const Lot before = lot;
    CHECK(dab("Grass", 5, 5).changed && strength(1, 5, 5) == 100 && paid > 0);
    CHECK(lot.terrainTextures->paints.size() == 4);
    CHECK(dab("sand", 5, 5).changed && strength(1, 5, 5) == 99 && strength(2, 5, 5) == 100);
    dab("rock", 5, 5);
    CHECK((listed(5, 5) == std::array<int, 3>{1, 2, 3}) && strength(1, 5, 5) == 98 && strength(2, 5, 5) == 99);
    dab("moss", 5, 5);
    CHECK(lot.terrainTextures->paints.size() == 5 && (listed(5, 5) == std::array<int, 3>{4, 2, 3}));
    CHECK(strength(1, 5, 5) == 0 && strength(4, 5, 5) == 100 && strength(2, 5, 5) == 98);
    dab("moss", 5, 5);
    dab("moss", 5, 5);
    CHECK(strength(4, 5, 5) == 255);

    dab("terrain-cliff", 9, 9);
    dab("grass", 9, 9);
    CHECK(strength(0, 9, 9) == 99 && dab("", 9, 9).changed && strength(0, 9, 9) == 99 && strength(1, 9, 9) == 0);
    CHECK((listed(9, 9) == std::array<int, 3>{0, 255, 255}));
    paid = 0;
    CHECK(!dab("", 2, 9).changed && paid == 0);

    const auto after = lot;
    changes.toggle(lot);
    CHECK(lot.flatGrids.at(kByteListGridInstance).elements == before.flatGrids.at(kByteListGridInstance).elements);
    CHECK(strength(0, 9, 9) == 0 && strength(2, 5, 5) == 0 && strength(4, 5, 5) == 0);
    changes.toggle(lot);
    CHECK(lot.flatGrids.at(kByteListGridInstance).elements == after.flatGrids.at(kByteListGridInstance).elements);
    CHECK(strength(4, 5, 5) == 255 && strength(0, 9, 9) == 99);

    // Under water, wholly under a floor and past the lot's last tile no paint goes on.
    const auto wet = dab("grass", 15, 5);
    CHECK(!wet.changed && wet.refused && wet.refused->first == 3 && wet.refused->second == 1);
    auto& laid = lot.grids[kFloorGridInstance].elements;
    laid[(2 * kSide + 1) * 8] = laid[(2 * kSide + 1) * 8 + 2] = laid[(2 * kSide + 1) * 8 + 4] = 1;
    CHECK(dab("grass", 10, 6).changed);
    laid[(2 * kSide + 1) * 8 + 6] = 1;
    CHECK(!dab("grass", 10, 6).changed);
    CHECK(!dab("grass", 5, 16).changed && !dab("grass", 5000, 5000).changed);
    CHECK(!dabPaint(lot, image, {"grass", 0.5f, 5, 9, 1}, [] { return false; }, changes).affordable && strength(1, 5, 9) == 0);

    lot.terrainTextures->paints.resize(kByteListGridInstance - kFirstPaintMapInstance, "full");
    CHECK(!dab("one more", 5, 9).changed && lot.terrainTextures->paints.size() == kByteListGridInstance - kFirstPaintMapInstance);

    const auto rules = readPaintBrushRules("[PaintBrushParameters]\nPaintBrushStrength=0.5\nPaintBrushApplicationInterval=25\n");
    CHECK(rules.strength == 0.5f && rules.interval == 25 && readPaintBrushRules("").interval == 100);
    CHECK(readPaintBrushRules("PaintBrushApplicationInterval=-1e30").interval == 0);
}

// A wall over a pool's water is refused, one along its edge is not.
void roundPoolCornersKeepTheirRules() {
    using namespace ts2::content;
    constexpr std::uint32_t kSide = 12, kCorners = kSide + 1;
    Lot lot;
    lot.worldBounds = WorldBounds{0, 0, -1, kSide - 1, kSide - 1, 1};
    ts2::wallgraph::WallGraph rooms;
    rooms.firstLevel = -1;
    lot.roomGraph = rooms;
    ts2::array3d::Array3D heights;
    heights.width = heights.height = kCorners;
    heights.levels = 3;
    heights.elementSize = 4;
    heights.elements.assign(std::size_t{kCorners} * kCorners * 3 * 4, 0);
    lot.grids[kFloorHeightGridInstance] = heights;
    ts2::array3d::Array3D regions;
    regions.width = regions.height = kSide;
    regions.levels = 3;
    regions.elementSize = 16;
    regions.elements.assign(std::size_t{kSide} * kSide * 3 * 16, 0xFF);
    const auto dig = [&](std::int32_t x, std::int32_t y, std::uint8_t product) {
        for (std::size_t q = 0; q < 4; ++q) {
            auto cell = regions.at(0, x, y);
            cell[q * 4] = product;
            cell[q * 4 + 1] = cell[q * 4 + 2] = cell[q * 4 + 3] = product == 0xFF ? 0xFF : 0;
        }
        lot.grids[kPlatformRegionGridInstance] = regions;
    };
    dig(5, 3, 3);
    dig(6, 3, 3);
    std::map<std::uint32_t, ts2::wallgraph::WallGraph> graphs;
    for (const std::uint32_t instance : {5u, 6u, 7u, 22u, 24u}) {
        ts2::wallgraph::WallGraph g;
        g.width = g.height = static_cast<std::int32_t>(kSide);
        g.levels = 3;
        g.firstLevel = -1;
        g.rooms = {0};
        graphs[instance] = g;
    }
    std::map<std::uint32_t, ts2::array3d::Array3D> grids;
    std::vector<ts2::walllayer::Entry> coverings;
    std::map<std::uint16_t, ts2::stringmap::Entry> patterns;
    BuildScripts scripts;
    scripts.wallStyles[1].deleteTools = WallStyle::kDeletePartition;
    WallManager walls(graphs, grids, coverings, patterns, {0, 0, -1, kSide - 1, kSide - 1, 1}, scripts);
    TerrainChanges changes;
    const TerrainObjects objects = [](std::int32_t x, std::int32_t y, std::int32_t) {
        return x == 9 && y == 9 ? std::vector<TerrainObject>(1) : std::vector<TerrainObject>{};
    };
    const TerrainEdit edit(lot, walls, scripts, objects, changes, std::nullopt);
    const auto code = [&](std::int32_t x, std::int32_t y, std::int32_t direction) {
        const auto refusal = edit.roundCornerRefusal({x, y, direction}, 0);
        return refusal ? refusal->code : -1;
    };
    CHECK(code(6, 5, 0) == -1 && code(6, 5, 2) == -1);
    CHECK(code(6, 5, 4) == 0 && code(6, 5, 6) == 0);
    CHECK(code(6, 4, 0) == 0x87);
    CHECK(code(9, 9, 0) == 0x0C);
    CHECK(code(0, 5, 0) == 0x02);

    CHECK(!curvedPoolAtCorner(lot, 6, 2));
    const auto first = addCurvedPool(lot, {6, 2, 4});
    CHECK(first.id == 1);
    for (std::int32_t x = 5; x <= 6; ++x) {
        dig(x, 1, 5);
        dig(x, 2, 5);
        dig(x, 3, 0xFF);
    }
    CHECK(code(6, 4, 0) == -1);
    lot.curvedPools[0].direction = 0;
    CHECK(code(6, 4, 0) == 0);
    lot.curvedPools[0].direction = 4;
    CHECK(code(7, 4, 0) == 0);
    CHECK(curvedPoolOnTile(lot, 5, 1) == first && curvedPoolOnTile(lot, 6, 2) == first && !curvedPoolOnTile(lot, 7, 2));
    CHECK(curvedPoolAtCorner(lot, 7, 3) == first && !curvedPoolAtCorner(lot, 8, 3));

    CHECK(walls.add(1, "", "", {6, 7, 6, 8, 0}));
    CHECK(code(6, 8, 0) == 0x46 && code(7, 8, 0) == 0x85 && code(8, 8, 0) == -1);

    Lot loaded;
    readCurvedPools(loaded, curvedPoolRecord(lot.curvedPools));
    CHECK(loaded.curvedPools == lot.curvedPools);
    CHECK(addCurvedPool(loaded, {2, 9, 6}).id == 3);
    removeCurvedPool(loaded, first);
    CHECK(loaded.curvedPools.size() == 1 && loaded.curvedPools[0].id == 3);
    CHECK(addCurvedPool(loaded, first).id == 1);
}

void poolsDigTheGroundAndItsWater() {
    using namespace ts2::content;
    constexpr std::uint32_t kSide = 8, kCorners = kSide + 1;
    Lot lot;
    lot.worldBounds = WorldBounds{0, 0, -1, kSide - 1, kSide - 1, 1};
    ts2::wallgraph::WallGraph rooms;
    rooms.firstLevel = -1;
    lot.roomGraph = rooms;
    ts2::array3d::Array3D heights;
    heights.width = heights.height = kCorners;
    heights.levels = 3;
    heights.elementSize = 4;
    ts2::terrain::Array2D water;
    water.width = water.height = kCorners;
    water.elementSize = 4;
    const auto put = [](std::vector<std::uint8_t>& out, float v) {
        const auto bits = std::bit_cast<std::uint32_t>(v);
        for (int i = 0; i < 4; ++i) {
            out.push_back(static_cast<std::uint8_t>(bits >> (8 * i)));
        }
    };
    for (std::uint32_t level = 0; level < 3; ++level) {
        for (std::uint32_t x = 0; x < kCorners; ++x) {
            for (std::uint32_t y = 0; y < kCorners; ++y) {
                put(heights.elements, 0.25f * static_cast<float>(x) + 3.0f * static_cast<float>(level) - 3.0f);
                if (level == 0) {
                    put(water.elements, x == 7 && y == 7 ? 9.0f : 0.25f * static_cast<float>(y) - 0.5f);
                }
            }
        }
    }
    lot.grids[kFloorHeightGridInstance] = heights;
    lot.flatGrids[kWaterHeightGridInstance] = water;
    ts2::array3d::Array3D regions;
    regions.width = regions.height = kSide;
    regions.levels = 3;
    regions.elementSize = 16;
    regions.elements.assign(std::size_t{kSide} * kSide * 3 * 16, 0xFF);
    for (std::size_t q = 0; q < 4; ++q) {
        auto cell = regions.at(0, 3, 3);
        cell[q * 4] = 3;
        cell[q * 4 + 1] = cell[q * 4 + 2] = cell[q * 4 + 3] = 0;
    }
    lot.grids[kPlatformRegionGridInstance] = regions;
    lot.curvedPools.push_back({2, 5, 0});
    std::map<std::uint32_t, ts2::wallgraph::WallGraph> graphs;
    for (const std::uint32_t instance : {5u, 6u, 7u, 22u, 24u}) {
        ts2::wallgraph::WallGraph g;
        g.width = g.height = static_cast<std::int32_t>(kSide);
        g.levels = 3;
        g.firstLevel = -1;
        g.rooms = {0};
        graphs[instance] = g;
    }
    std::map<std::uint32_t, ts2::array3d::Array3D> grids;
    std::vector<ts2::walllayer::Entry> coverings;
    std::map<std::uint16_t, ts2::stringmap::Entry> patterns;
    BuildScripts scripts;
    WallManager walls(graphs, grids, coverings, patterns, {0, 0, -1, kSide - 1, kSide - 1, 1}, scripts);
    TerrainChanges changes;
    const TerrainObjects objects = [](std::int32_t x, std::int32_t y, std::int32_t) {
        std::vector<TerrainObject> on;
        if (x == 5 && (y == 1 || y == 2 || y == 3)) {
            TerrainObject o;
            o.placement = y == 2 ? 0x200 : 0;
            o.hidden = y == 3 ? 1 : 0;
            on.push_back(o);
        }
        return on;
    };
    TerrainEdit edit(lot, walls, scripts, objects, changes, std::nullopt);
    CHECK(edit.poolRefusal({5, 1, 0}) == 0x0C && !edit.poolRefusal({5, 2, 0}) && !edit.poolRefusal({5, 3, 0}));
    CHECK(edit.poolRefusal({6, 6, 0}) == 0x1E);
    CHECK(edit.poolRefusal({3, 5, 0}).has_value() != edit.poolRefusal({0, 5, 0}).has_value());

    edit.platformAdded({3, 3, 0}, 0.5f);
    CHECK(edit.height({3, 3, 0}) == 0.75f && edit.height({3, 3, -1}) == -2.25f);
    edit.platformAdded({3, 3, 0}, 0.5f, true);
    CHECK(edit.height({3, 3, 0}) == 0.5f && edit.height({3, 3, -1}) == -2.5f && edit.height({3, 3, 1}) == 3.5f);
    CHECK(lot.flatGrids.at(kWaterHeightGridInstance).f32(3, 3) == 0.0f);
    changes.toggle(lot);
    CHECK(edit.height({3, 3, 0}) == 0.75f && edit.height({3, 3, -1}) == -2.25f && lot.flatGrids.at(kWaterHeightGridInstance).f32(3, 3) == 0.25f);
}

void wallsStayOffPoolWater() {
    using namespace ts2::content;
    constexpr std::uint32_t kSide = 8;
    Lot lot;
    lot.worldBounds = WorldBounds{0, 0, -1, kSide - 1, kSide - 1, 1};
    ts2::wallgraph::WallGraph rooms;
    rooms.firstLevel = -1;
    lot.roomGraph = rooms;
    // A pool on tiles 2..4 both ways, its region one storey under the ground.
    ts2::array3d::Array3D regions;
    regions.width = regions.height = kSide;
    regions.levels = 3;
    regions.elementSize = 16;
    regions.elements.assign(std::size_t{kSide} * kSide * 3 * 16, 0xFF);
    for (std::int32_t x = 2; x <= 4; ++x) {
        for (std::int32_t y = 2; y <= 4; ++y) {
            auto cell = regions.at(0, x, y);
            for (std::size_t q = 0; q < 4; ++q) {
                cell[q * 4] = 3;
                cell[q * 4 + 1] = cell[q * 4 + 2] = cell[q * 4 + 3] = 0;
            }
        }
    }
    lot.grids[kPlatformRegionGridInstance] = regions;
    std::map<std::uint32_t, ts2::wallgraph::WallGraph> graphs;
    for (const std::uint32_t instance : {5u, 6u, 7u, 22u, 24u}) {
        ts2::wallgraph::WallGraph g;
        g.width = g.height = static_cast<std::int32_t>(kSide);
        g.levels = 3;
        g.firstLevel = -1;
        g.rooms = {0};
        graphs[instance] = g;
    }
    std::map<std::uint32_t, ts2::array3d::Array3D> grids;
    std::vector<ts2::walllayer::Entry> coverings;
    std::map<std::uint16_t, ts2::stringmap::Entry> patterns;
    BuildScripts scripts;
    WallManager walls(graphs, grids, coverings, patterns, {0, 0, -1, kSide - 1, kSide - 1, 1}, scripts);
    TerrainChanges changes;
    TerrainEdit edit(lot, walls, scripts, {}, changes, std::nullopt);
    std::vector<TerrainRefusal> refusals;
    // Across the water, straight and diagonal, the message at the first side's quarter.
    CHECK(edit.overPool({3, 3, 4, 3, 0}, refusals) && refusals.size() == 1 && refusals.front().code == 0x46);
    CHECK(std::abs(refusals.front().x - 3.5f) < 1e-5f && std::abs(refusals.front().y - (2.5f + 1.0f / 3.0f)) < 1e-5f);
    CHECK(edit.overPool({3, 3, 4, 4, 0}, refusals));
    // Along the edge, and on the pool's own storey.
    refusals.clear();
    CHECK(!edit.overPool({2, 2, 3, 2, 0}, refusals) && !edit.overPool({2, 5, 2, 4, 0}, refusals) && !edit.overPool({3, 3, 4, 3, -1}, refusals));
    CHECK(refusals.empty());
}

// The wall checks: sides off the lot, the lot's outer ring, diagonals and pond water.
void wallChecksRefuseLikeTheGame() {
    using namespace ts2::content;
    constexpr std::uint32_t kSide = 8, kCorners = kSide + 1;
    Lot lot;
    lot.worldBounds = WorldBounds{0, 0, 0, kSide - 1, kSide - 1, 1};
    // Flat ground at 0 with pond water at 1 over it.
    ts2::terrain::Array2D water;
    water.width = water.height = kCorners;
    water.elementSize = 4;
    for (std::uint32_t i = 0; i < kCorners * kCorners; ++i) {
        const auto bits = std::bit_cast<std::uint32_t>(1.0f);
        for (int b = 0; b < 4; ++b) {
            water.elements.push_back(static_cast<std::uint8_t>(bits >> (8 * b)));
        }
    }
    lot.flatGrids[kWaterHeightGridInstance] = water;
    std::map<std::uint32_t, ts2::wallgraph::WallGraph> graphs;
    for (const std::uint32_t instance : {5u, 6u, 7u, 22u, 24u}) {
        ts2::wallgraph::WallGraph g;
        g.width = g.height = static_cast<std::int32_t>(kSide);
        g.levels = 2;
        g.rooms = {0};
        graphs[instance] = g;
    }
    std::map<std::uint32_t, ts2::array3d::Array3D> grids;
    std::vector<ts2::walllayer::Entry> coverings;
    std::map<std::uint16_t, ts2::stringmap::Entry> patterns;
    BuildScripts scripts;
    scripts.addWallStyles("wall 1\n");
    WallManager walls(graphs, grids, coverings, patterns, {0, 0, 0, kSide - 1, kSide - 1, 1}, scripts);
    TerrainChanges changes;
    TerrainEdit edit(lot, walls, scripts, {}, changes, std::nullopt);
    // Every quarter is held up from below until the support test at the end.
    bool heldUp = true;
    edit.setHeldUp([&](const TileQuarter&) { return heldUp; });
    const WallRules wall{}, fence{WallRules::Kind::Fence, true, false}, greenhouse{WallRules::Kind::Fence, false, false};
    std::vector<TerrainRefusal> refusals;
    const auto code = [&](const WallSegment& s, const WallRules& rules) {
        refusals.clear();
        return edit.checkWall(s, rules, refusals) ? 0 : refusals.empty() ? -1 : refusals.front().code;
    };
    // Along the lot's edge a wall has a side off the lot, a fence needs only one side on it.
    CHECK(code({0, 3, 0, 4, 0}, wall) == 0x40);
    CHECK(code({0, 3, 0, 4, 0}, fence) == 0x47);
    // A wall beside the outer ring of tiles is refused, in pond water or not.
    CHECK(code({1, 0, 1, 1, 0}, wall) == 0x45);
    CHECK(code({3, 3, 4, 3, 0}, wall) == 0);
    // A fence may not stand in pond water, and a greenhouse fence may not go diagonally.
    CHECK(code({3, 3, 4, 3, 0}, fence) == 0x47);
    CHECK(code({3, 3, 4, 4, 0}, greenhouse) == 0x4C && refusals.size() == 2);
    // On the storey above the water is no matter.
    CHECK(code({3, 3, 4, 3, 1}, fence) == 0);
    // A locked tile keeps a wall off both its sides, a fence needs one side free.
    ts2::array3d::Array3D locked;
    locked.width = locked.height = kSide;
    locked.levels = 2;
    locked.elementSize = 1;
    locked.elements.assign(std::size_t{kSide} * kSide * 2, 0);
    locked.at(1, 5, 5)[0] = 1;
    lot.grids[kLockedTileGridInstance] = locked;
    CHECK(code({5, 5, 6, 5, 1}, wall) == 0x45);
    CHECK(code({5, 5, 6, 5, 1}, fence) == 0);
    // A wall on an edge that has one already is refused first for that, which the wall tool passes
    // over. A diagonal may not cross another.
    CHECK(walls.add(1, "", "", {2, 5, 3, 5, 1}) && walls.add(1, "", "", {5, 2, 6, 3, 1}));
    CHECK(code({3, 5, 2, 5, 1}, wall) == 0x41 && code({2, 5, 3, 5, 1}, fence) == 0x41);
    CHECK(code({6, 2, 5, 3, 1}, wall) == 0x4C);
    // A Sim on a side tile is in the way, a hidden one is not.
    std::uint16_t hidden = 0;
    TerrainEdit withSim(lot, walls, scripts, [&](std::int32_t x, std::int32_t y, std::int32_t level) {
        std::vector<TerrainObject> out;
        if (x == 4 && y == 6 && level == 1) {
            TerrainObject sim;
            sim.sim = true;
            sim.hidden = hidden;
            sim.type = 2;
            sim.x = 4.5f;
            sim.y = 6.5f;
            out.push_back(sim);
        }
        return out;
    }, changes, std::nullopt);
    withSim.setHeldUp([](const TileQuarter&) { return true; });
    refusals.clear();
    CHECK(!withSim.checkWall({4, 6, 5, 6, 1}, wall, refusals) && refusals.size() == 1 && refusals.front().code == 0x4B);
    hidden = 2;
    refusals.clear();
    CHECK(withSim.checkWall({4, 6, 5, 6, 1}, wall, refusals) || refusals.empty() || refusals.front().code != 0x4B);
    // An object keeps walls off its tile's diagonals unless its wall flags (data 0x0D) let them, and
    // off a side whose bit is set, turned with it.
    std::uint16_t wallFlags = 0;
    std::int32_t direction = 0;
    std::vector<std::array<float, 4>> footprint;
    bool byBox = false;
    TerrainEdit withObject(lot, walls, scripts, [&](std::int32_t x, std::int32_t y, std::int32_t level) {
        std::vector<TerrainObject> out;
        if (x == 4 && y == 6 && level == 1) {
            TerrainObject o;
            o.x = 4.5f;
            o.y = 6.5f;
            o.direction = direction;
            o.wallFlags = wallFlags;
            o.footprint = footprint;
            o.byBox = byBox;
            out.push_back(o);
        }
        return out;
    }, changes, std::nullopt);
    withObject.setHeldUp([](const TileQuarter&) { return true; });
    const auto objectCode = [&](const WallSegment& s) {
        refusals.clear();
        return withObject.checkWall(s, wall, refusals) ? 0 : refusals.front().code;
    };
    CHECK(objectCode({4, 6, 5, 7, 1}) == 0x0C && objectCode({4, 6, 4, 7, 1}) == 0);
    wallFlags = 0x20 | 0x80 | 0x100;
    CHECK(objectCode({4, 6, 5, 7, 1}) == 0 && objectCode({5, 7, 4, 7, 1}) == 0x0C);
    // A quarter turn moves the side to the next edge.
    direction = 2;
    CHECK(objectCode({5, 6, 5, 7, 1}) == 0 && objectCode({4, 7, 4, 6, 1}) == 0x0C);
    // A one tile diagonal its footprint reaches is in the way. A corner piece past the tile's middle
    // reaches only the diagonal through that corner.
    direction = 0;
    wallFlags = 0x20 | 0x80;
    footprint = {{4.6f, 6.6f, 5.0f, 7.0f}};
    CHECK(objectCode({4, 6, 5, 7, 1}) == 0x0C && objectCode({5, 6, 4, 7, 1}) == 0);
    // A door tested by its box is in the way of a wall when a wall dividing rooms already runs inside
    // that box.
    footprint = {{4.0f, 6.0f, 5.0f, 8.0f}};
    wallFlags = 0x20 | 0x80 | 0x100;
    CHECK(objectCode({5, 6, 5, 7, 1}) == 0);
    CHECK(walls.add(1, "", "", {4, 7, 5, 7, 1}));
    CHECK(objectCode({5, 6, 5, 7, 1}) == 0);
    byBox = true;
    CHECK(objectCode({5, 6, 5, 7, 1}) == 0x0C);
    // Upstairs with nothing below a wall needs support, which a flat topped hip roof a storey down
    // gives three tiles in from its edge.
    heldUp = false;
    CHECK(code({3, 4, 4, 4, 1}, wall) == 0x48);
    ts2::roofs::Roof roof;
    roof.type = 6;
    roof.x0 = 0;
    roof.y0 = 0;
    roof.x1 = 8;
    roof.y1 = 8;
    lot.roofs.push_back(roof);
    CHECK(code({3, 4, 4, 4, 1}, wall) == 0 && code({2, 4, 3, 4, 1}, wall) == 0x48);
}

struct FlatLot {
    static constexpr std::uint32_t kSide = 8;
    ts2::content::Lot lot;
    std::map<std::uint32_t, ts2::wallgraph::WallGraph> graphs;
    std::map<std::uint32_t, ts2::array3d::Array3D> grids;
    std::vector<ts2::walllayer::Entry> coverings;
    std::map<std::uint16_t, ts2::stringmap::Entry> patterns;
    ts2::content::BuildScripts scripts;
    ts2::content::TerrainChanges changes;
    FlatLot() {
        lot.worldBounds = ts2::content::WorldBounds{0, 0, 0, kSide - 1, kSide - 1, 0};
        for (const std::uint32_t instance : {5u, 6u, 7u, 19u, 22u, 24u}) {
            ts2::wallgraph::WallGraph g;
            g.width = g.height = static_cast<std::int32_t>(kSide);
            g.levels = 1;
            g.rooms = {0};
            graphs[instance] = g;
        }
    }
};

void archesKeepTheirEndsClear() {
    using namespace ts2::content;
    FlatLot flat;
    flat.scripts.addWallStyles("wall 1\n");
    constexpr std::int32_t kLast = static_cast<std::int32_t>(FlatLot::kSide) - 1;
    WallManager walls(flat.graphs, flat.grids, flat.coverings, flat.patterns, {0, 0, 0, kLast, kLast, 0}, flat.scripts);
    std::optional<TerrainObject> placed;
    TerrainEdit edit(flat.lot, walls, flat.scripts, [&](std::int32_t x, std::int32_t y, std::int32_t level) {
        const bool here = placed && level == 0 && x == static_cast<std::int32_t>(placed->x) && y == static_cast<std::int32_t>(placed->y);
        return here ? std::vector<TerrainObject>{*placed} : std::vector<TerrainObject>{};
    }, flat.changes, std::nullopt);
    const WallRules arch{WallRules::Kind::FenceArch, false, false, true};
    std::vector<TerrainRefusal> refusals;
    const auto code = [&](const WallSegment& s) {
        refusals.clear();
        return edit.checkWall(s, arch, refusals) ? 0 : refusals.empty() ? -1 : refusals.front().code;
    };
    const auto put = [&](float x, float y, std::vector<std::array<float, 4>> footprint) {
        placed = TerrainObject{};
        placed->x = x;
        placed->y = y;
        placed->footprint = std::move(footprint);
    };
    const WallSegment section{3, 3, 4, 3, 0};
    CHECK(code(section) == 0 && code({3, 3, 4, 4, 0}) == 0x4C);
    CHECK(code({1, 0, 1, 1, 0}) == 0x45 && code({1, 3, 1, 4, 0}) == 0 && code({0, 3, 0, 4, 0}) == 0x40);
    put(4.0f, 3.0f, {});
    CHECK(code(section) == 0);
    placed->placement = 0x2000;
    CHECK(code(section) == 0x4F && refusals.size() == 1 && refusals.front().x == 4.0f);
    placed->inSlot = true;
    CHECK(code(section) == 0);
    put(3.5f, 3.5f, {{3.3f, 3.0f, 3.7f, 3.9f}});
    CHECK(code(section) == 0);
    put(3.5f, 3.5f, {{3.3f, 3.0f, 4.0f, 3.9f}});
    CHECK(code(section) == 0x0C);
    put(4.5f, 3.5f, {{4.02f, 3.0f, 5.0f, 4.0f}});
    CHECK(code(section) == 0x0C && code({4, 3, 3, 3, 0}) == 0x0C);
    placed->placement = 0x400;
    CHECK(code(section) == 0);
    placed->placement = 0;
    placed->hidden = 1;
    CHECK(code(section) == 0);
    placed->hidden = 0;
    placed->inSlot = true;
    CHECK(code(section) == 0);
    placed.reset();
    edit.setHiddenPosts([](const TerrainCorner& c) { return c == TerrainCorner{3, 3, 0}; });
    CHECK(code(section) == 0x0C && code({4, 3, 5, 3, 0}) == 0);
    CHECK(walls.add(1, "", "", {5, 3, 5, 4, 0}) && code({4, 3, 5, 3, 0}) == 0x50);
}

void archesLevelTheirGround() {
    using namespace ts2::content;
    FlatLot flat;
    constexpr std::uint32_t kCorners = FlatLot::kSide + 1, kArch = 26;
    constexpr std::int32_t kLast = static_cast<std::int32_t>(FlatLot::kSide) - 1;
    flat.scripts.fenceArches.insert(kArch);
    ts2::array3d::Array3D heights;
    heights.width = heights.height = kCorners;
    heights.levels = 1;
    heights.elementSize = 4;
    heights.elements.assign(std::size_t{kCorners} * kCorners * 4, 0);
    flat.lot.grids[kFloorHeightGridInstance] = heights;
    std::vector<ts2::walllayer::Entry> arches;
    WallManager walls(flat.graphs, flat.grids, flat.coverings, flat.patterns, {0, 0, 0, kLast, kLast, 0}, flat.scripts);
    walls.setArches(&arches);
    TerrainEdit edit(flat.lot, walls, flat.scripts, {}, flat.changes, std::nullopt);
    edit.digGround({4, 3, 0}, 0.1875f);
    const WallRules arch{WallRules::Kind::FenceArch, false, false, true};
    std::vector<TerrainRefusal> refusals;
    CHECK(!edit.checkWall({3, 3, 4, 3, 0}, arch, refusals) && refusals.size() == 1 && refusals.front().code == 0x49);
    refusals.clear();
    CHECK(edit.flattenSection({3, 3, 4, 3, 0}, 0.0f, kArch, refusals) && edit.height({4, 3, 0}) == 0.0f);
    CHECK(edit.checkWall({3, 3, 4, 3, 0}, arch, refusals) && refusals.empty());
    CHECK(edit.check({4, 3, 0}, 0.1875f, TerrainEdit::kWallFlags, &refusals));
    CHECK(walls.add(kArch, "", "", {3, 3, 4, 3, 0}));
    CHECK(!edit.check({4, 3, 0}, 0.1875f, TerrainEdit::kWallFlags, &refusals) && refusals.size() == 1 && refusals.front().code == 0x5C);
    CHECK(edit.check({6, 6, 0}, 0.1875f, TerrainEdit::kWallFlags, nullptr));
}

void platformsKeepOffTheStreet() {
    using namespace ts2::content;
    FlatLot flat;
    constexpr std::int32_t kLast = static_cast<std::int32_t>(FlatLot::kSide) - 1;
    const WallManager walls(flat.graphs, flat.grids, flat.coverings, flat.patterns, {0, 0, 0, kLast, kLast, 0}, flat.scripts);
    ts2::array3d::Array3D locked;
    locked.width = locked.height = FlatLot::kSide;
    locked.levels = 1;
    locked.elementSize = 1;
    locked.elements.assign(std::size_t{FlatLot::kSide} * FlatLot::kSide, 0);
    locked.at(0, 5, 5)[0] = 1;
    flat.lot.grids[kLockedTileGridInstance] = locked;
    const TerrainEdit edit(flat.lot, walls, flat.scripts, {}, flat.changes, std::nullopt);
    CHECK(edit.platformCornerAllowed({1, 1, 0}) && !edit.platformCornerAllowed({0, 3, 0}) && !edit.platformCornerAllowed({3, 0, 0}));
    CHECK(edit.platformCornerAllowed({7, 7, 0}) && !edit.platformCornerAllowed({8, 3, 0}) && !edit.platformCornerAllowed({3, 8, 0}));
    CHECK(!edit.platformCornerAllowed({5, 5, 0}) && !edit.platformCornerAllowed({5, 5, 1}) && edit.platformCornerAllowed({6, 6, 0}));
}

void halfWallRunsPutUpPosts() {
    using namespace ts2::content;
    constexpr std::uint32_t kSide = 8, kNoSpacing = 0xD5D75E5E, kEveryCorner = 0x0F911C64;
    std::map<std::uint32_t, ts2::wallgraph::WallGraph> graphs;
    for (const std::uint32_t instance : {5u, 24u, 25u}) {
        ts2::wallgraph::WallGraph g;
        g.width = g.height = static_cast<std::int32_t>(kSide);
        g.levels = 1;
        g.rooms = {0};
        graphs[instance] = g;
    }
    std::map<std::uint32_t, ts2::array3d::Array3D> grids;
    std::vector<ts2::walllayer::Entry> coverings;
    std::map<std::uint16_t, ts2::stringmap::Entry> patterns;
    BuildScripts scripts;
    WallManager walls(graphs, grids, coverings, patterns, {0, 0, 0, kSide - 1, kSide - 1, 0}, scripts);
    walls.setFences([](std::uint32_t style) -> std::optional<WallManager::Fence> {
        if (style == kNoSpacing) {
            return WallManager::Fence{true, 0};
        }
        if (style == kEveryCorner) {
            return WallManager::Fence{true, 1, 1.0f};
        }
        return std::nullopt;
    });
    std::vector<ts2::fencepostlayer::Post> posts;
    walls.setPosts(&posts);
    const auto run = [&](std::uint32_t style, float ax, float ay, float bx, float by, int count) {
        const float sx = (bx - ax) / static_cast<float>(count), sy = (by - ay) / static_cast<float>(count);
        for (int i = 0; i < count; ++i) {
            const float x = ax + sx * static_cast<float>(i), y = ay + sy * static_cast<float>(i);
            CHECK(walls.add(style, "blank", "blank", {x, y, x + sx, y + sy, 0}));
        }
        return walls.addRunPosts(style, ax, ay, bx, by, 0, count, [](float, float) { return true; }).added;
    };
    // Three tiles of a half wall with no post spacing: posts at its two ends only.
    CHECK(run(kNoSpacing, 1, 1, 4, 1, 3).size() == 2);
    CHECK(posts.size() == 2 && posts[0].x == 1 && posts[1].x == 4);
    // A second run turning at its end keeps the post there, and puts one at its own far end.
    CHECK(run(kNoSpacing, 4, 1, 4, 3, 2).size() == 1);
    // With a spacing of one, every corner gets a post.
    CHECK(run(kEveryCorner, 1, 5, 4, 5, 3).size() == 4);
    // Kept in order of level, then x, then y.
    CHECK(std::is_sorted(posts.begin(), posts.end(), [](const auto& a, const auto& b) { return std::tuple{a.level, a.x, a.y} < std::tuple{b.level, b.x, b.y}; }));
    // A straight corner between two runs needs no post, a corner where they turn does.
    CHECK(!walls.needsPost(2, 1, 0) && walls.needsPost(4, 1, 0));
    CHECK(walls.removePost(4, 3, 0) && !walls.removePost(4, 3, 0) && posts.size() == 6);
    // A corner's post is that of the fence there, and a corner with none has no post style.
    CHECK(walls.postStyleAt(4, 1, 0) == kNoSpacing && !walls.postStyleAt(7, 7, 0) && walls.postAt(1, 1, 0).has_value());
    // A taller half wall reaching a corner's post makes it its own, and the post as it was comes back.
    CHECK(walls.add(kEveryCorner, "blank", "blank", {4, 1, 5, 1, 0}) && walls.add(kEveryCorner, "blank", "blank", {5, 1, 6, 1, 0}));
    const auto changes = walls.addRunPosts(kEveryCorner, 4, 1, 6, 1, 0, 2, [](float, float) { return true; });
    CHECK(changes.replaced.size() == 1 && changes.replaced[0].fence == kNoSpacing && walls.postAt(4, 1, 0)->fence == kEveryCorner);

}

void missingFencesBecomeTheirStandInOrGo() {
    using namespace ts2::content;
    constexpr std::uint32_t kSide = 8;
    constexpr std::uint32_t kGone = 0x0A000001, kSwapped = 0x0A000002, kHalf = 0x0A000003, kKept = 0x0A000004, kPicket = ts2::walllayer::kPicketFence;
    Lot lot;
    lot.worldBounds = WorldBounds{0, 0, 0, kSide - 1, kSide - 1, 1};
    for (const std::uint32_t instance : {5u, 6u, 7u, 22u, 24u, 25u, 31u}) {
        ts2::wallgraph::WallGraph g;
        g.width = g.height = static_cast<std::int32_t>(kSide);
        g.levels = 2;
        g.rooms = {0};
        lot.wallLayers[instance] = g;
    }
    lot.roomGraph = lot.wallLayers.at(5);
    for (const std::uint32_t instance : {9u, 10u, 11u}) {
        ts2::array3d::Array3D g;
        g.width = g.height = kSide;
        g.levels = 2;
        g.elementSize = 8;
        g.elements.assign(std::size_t{kSide} * kSide * 2 * 8, 0);
        lot.grids[instance] = g;
    }
    BuildScripts scripts;
    scripts.addWallStyles("wall 1\ndefaultPattern \"blank\"\n");
    const auto fences = [](bool all) {
        return [all](std::uint32_t style) -> std::optional<WallManager::Fence> {
            WallManager::Fence fence;
            fence.halfWall = style == kHalf;
            return style == kPicket || style == kKept || (all && style >= ts2::walllayer::kFirstFenceGuid) ? std::optional(fence) : std::nullopt;
        };
    };
    {
        WallManager walls(lot.wallLayers, lot.grids, lot.savedWallCoverings, lot.wallPatterns, {0, 0, 0, kSide - 1, kSide - 1, 1}, scripts);
        walls.setFences(fences(true));
        for (const auto& s : {WallSegment{1, 1, 2, 1, 0}, {2, 1, 2, 2, 0}, {2, 2, 1, 2, 0}, {1, 2, 1, 1, 0}}) {
            CHECK(walls.add(kGone, "", "", s));
        }
        for (const auto& s : {WallSegment{4, 4, 5, 4, 0}, {5, 4, 5, 5, 0}, {5, 5, 4, 5, 0}, {4, 5, 4, 4, 0}}) {
            CHECK(walls.add(kSwapped, "", "", s));
        }
        CHECK(walls.add(kHalf, "blue", "red", {1, 6, 2, 6, 0}) && walls.add(kKept, "", "", {6, 1, 7, 1, 0}) && walls.add(1, "blue", "blank", {3, 6, 4, 6, 0}));
        walls.save();
    }
    refreshRoomWalls(lot);
    lot.standInWalls = {{kSwapped, kPicket}, {kHalf, kPicket}, {kKept, kPicket}, {1, 99}};
    lot.fencePosts = {{0, 1, 1, kGone}, {0, 4, 4, kSwapped}, {0, 6, 1, kKept}, {0, 1, 2, kKept}};
    CHECK(lot.roomGraph->rooms.size() == 3 && lot.wallCoverings.size() == 11 && lot.wallLayers.at(25).walls.size() == 1);
    const Lot before = lot;
    CHECK(!replaceMissingWalls(lot, scripts, fences(true)) && lot.savedWallCoverings.size() == 11 && lot.fencePosts.size() == 4);
    CHECK(!replaceMissingWalls(lot, BuildScripts{}, fences(false)) && lot.savedWallCoverings.size() == 11);
    CHECK(replaceMissingWalls(lot, scripts, fences(false)));
    const auto count = [&](std::uint32_t style) { return std::ranges::count(lot.wallCoverings, style, &ts2::walllayer::Entry::type); };
    CHECK(lot.wallCoverings.size() == 7 && count(kPicket) == 5 && count(kKept) == 1 && count(1) == 1);
    CHECK(lot.roomGraph->rooms.size() == 2 && lot.roomGraph->walls.size() == 7 && lot.wallLayers.at(24).walls.size() == 7);
    CHECK(lot.wallLayers.at(25).walls.empty() && lot.wallLayers.at(22).walls.size() == 1);
    CHECK(lot.fencePosts.size() == 1 && lot.fencePosts.front().fence == kKept);
    CHECK(std::ranges::none_of(lot.wallPatterns, [](const auto& p) { return p.second.name == "red"; }));
    CHECK(std::ranges::any_of(lot.wallPatterns, [](const auto& p) { return p.second.name == "blue"; }));
    CHECK(!replaceMissingWalls(lot, scripts, fences(false)));
    lot = before;
    lot.standInWalls.clear();
    CHECK(replaceMissingWalls(lot, scripts, fences(false)) && lot.wallCoverings.size() == 2 && lot.roomGraph->rooms.size() == 1);
    lot = before;
    lot.fencePosts.push_back({0, 3, 3, kKept});
    lot.fencePosts.push_back({0, 3, 6, kKept});
    lot.fencePosts.push_back({1, 6, 1, kKept});
    lot.fencePosts.push_back({0, std::numeric_limits<float>::quiet_NaN(), 1, kKept});
    CHECK(replaceMissingWalls(lot, scripts, fences(true)) && lot.fencePosts.size() == 4 && lot.savedWallCoverings.size() == 11);
    CHECK(!replaceMissingWalls(lot, scripts, fences(true)));
}

void repaintedSideKeepsPatternIdsApart() {
    using namespace ts2::content;
    std::map<std::uint32_t, ts2::wallgraph::WallGraph> graphs;
    std::map<std::uint32_t, ts2::array3d::Array3D> grids;
    std::vector<ts2::walllayer::Entry> coverings;
    std::map<std::uint16_t, ts2::stringmap::Entry> patterns;
    graphs[24].width = graphs[24].height = 8;
    graphs[24].levels = 1;
    graphs[24].rooms = {0};
    BuildScripts scripts;
    scripts.addWallStyles("wall 1\ndefaultPattern \"blank\"\n");
    WallManager walls(graphs, grids, coverings, patterns, {0, 0, 0, 7, 7, 0}, scripts);
    const WallSegment side{1, 1, 2, 1, 0};
    CHECK(walls.add(1, "blue", "red", side) && patterns.size() == 2 && patterns.at(0).name == "blue" && patterns.at(1).name == "red");
    CHECK(walls.setSidePattern(side, "green") && walls.sidePattern(side) == "green");
    CHECK(patterns.size() == 2 && patterns.at(1).name == "red" && patterns.at(2).name == "green" && patterns.at(2).uses == 1);
    CHECK(walls.setSidePattern(side, "green") && patterns.at(2).name == "green" && patterns.at(2).uses == 1);
    CHECK(walls.setSidePattern(side.reversed(), "green") && patterns.size() == 1 && patterns.at(2).uses == 2);
    CHECK(walls.setSidePattern(side, "blue") && patterns.at(0).name == "blue" && patterns.at(2).uses == 1);
}

void platformSidesArePaintedApart() {
    using namespace ts2::content;
    std::map<std::uint32_t, ts2::wallgraph::WallGraph> graphs;
    std::map<std::uint32_t, ts2::array3d::Array3D> grids;
    std::vector<ts2::walllayer::Entry> coverings, stageCoverings;
    std::map<std::uint16_t, ts2::stringmap::Entry> patterns, stagePatterns;
    for (const std::uint32_t graph : {24u, 28u}) {
        graphs[graph].width = graphs[graph].height = 8;
        graphs[graph].levels = 1;
        graphs[graph].rooms = {0};
    }
    BuildScripts scripts;
    scripts.addWallStyles("wall 1\ndefaultPattern \"blank\"\n");
    WallManager walls(graphs, grids, coverings, patterns, {0, 0, 0, 7, 7, 0}, scripts);
    const WallSegment side{1, 1, 2, 1, 0};
    CHECK(!walls.stageSidePattern(side) && !walls.setStageSidePattern(side, "green"));
    walls.setStageSides(&stageCoverings, &stagePatterns);
    CHECK(!walls.stageSidePattern(side));
    CHECK(walls.addStageSide(side, "wood", "wood") && walls.add(1, "blue", "red", side));
    CHECK(walls.setStageSidePattern(side.reversed(), "green"));
    CHECK(walls.stageSidePattern(side) == "wood" && walls.stageSidePattern(side.reversed()) == "green");
    CHECK(stagePatterns.size() == 2 && stagePatterns.at(0).uses == 1 && stagePatterns.at(1).name == "green");
    CHECK(walls.sidePattern(side) == "blue" && walls.sidePattern(side.reversed()) == "red" && patterns.size() == 2);
    const auto kept = walls.removeStageSide(side);
    CHECK(kept && kept->left == "wood" && kept->right == "green" && stagePatterns.empty() && !walls.stageSidePattern(side));
}

// Fences go in the rooms' graph and the graph of every wall, with no patterns, and greenhouse fences
// also hold up the storey above. A fence arch goes in its own graph and layer only, with a post at
// every corner of its run, in its own style.
void fencesAndArchesGoInTheirGraphs() {
    using namespace ts2::content;
    constexpr std::uint32_t kSide = 8, kFence = 0xECE5E3C5, kGreenhouse = 0x724E0F1B, kArch = 26;
    std::map<std::uint32_t, ts2::wallgraph::WallGraph> graphs;
    for (const std::uint32_t instance : {5u, 6u, 7u, 19u, 24u}) {
        ts2::wallgraph::WallGraph g;
        g.width = g.height = static_cast<std::int32_t>(kSide);
        g.levels = 1;
        g.rooms = {0};
        graphs[instance] = g;
    }
    std::map<std::uint32_t, ts2::array3d::Array3D> grids;
    std::vector<ts2::walllayer::Entry> coverings, arches;
    std::map<std::uint16_t, ts2::stringmap::Entry> patterns;
    BuildScripts scripts;
    scripts.addFenceArches("fenceArch 26\narchPostModel \"post\"\n");
    WallManager walls(graphs, grids, coverings, patterns, {0, 0, 0, kSide - 1, kSide - 1, 0}, scripts);
    walls.setFences([](std::uint32_t style) -> std::optional<WallManager::Fence> {
        if (style == kFence || style == kGreenhouse) {
            return WallManager::Fence{false, 1, 1.0f, false, style == kGreenhouse};
        }
        return std::nullopt;
    });
    walls.setArches(&arches);
    std::vector<ts2::fencepostlayer::Post> posts;
    walls.setPosts(&posts);
    const auto in = [&](std::uint32_t instance, const WallSegment& s) {
        walls.save();
        const auto& g = graphs.at(instance);
        return !g.walls.empty() && std::any_of(g.walls.begin(), g.walls.end(), [&](const auto& w) {
            const ts2::wallgraph::PointIndex points(g);
            const auto* a = points(w.from);
            return a != nullptr && ((a->x == s.ax && a->y == s.ay) || (a->x == s.bx && a->y == s.by));
        });
    };
    const WallSegment fence{1, 1, 2, 1, 0}, greenhouse{1, 3, 2, 3, 0};
    CHECK(walls.add(kFence, "", "", fence) && walls.add(kGreenhouse, "", "", greenhouse));
    CHECK(in(24, fence) && in(5, fence) && !in(6, fence) && !in(7, fence) && in(6, greenhouse));
    CHECK(coverings.size() == 2 && coverings[0].left == 0xFFFF && coverings[0].right == 0xFFFF && patterns.empty());
    // Three arch sections in a row, then their posts.
    for (float x = 1; x < 4; ++x) {
        CHECK(walls.add(kArch, "", "", {x, 5, x + 1, 5, 0}));
    }
    CHECK(in(19, {1, 5, 2, 5, 0}) && !in(24, {1, 5, 2, 5, 0}) && walls.archOn({3, 5, 2, 5, 0}));
    CHECK(arches.size() == 3 && arches[0].type == kArch && arches[0].left == 601 && arches[0].right == 21600);
    CHECK(walls.addRunPosts(kArch, 1, 5, 4, 5, 0, 3, [](float, float) { return true; }).added.size() == 4);
    CHECK(walls.postAt(2, 5, 0)->fence == kArch && walls.postStyleAt(2, 5, 0) == kArch);
    // Taking one out takes its style with it, and the fence comes out of its graphs.
    CHECK(walls.remove({2, 5, 3, 5, 0}) && arches.size() == 2 && !walls.archOn({2, 5, 3, 5, 0}));
    CHECK(walls.remove(fence) && coverings.size() == 1 && !in(5, fence));
}

void floorsTakeTheirPatterns() {
    using namespace ts2::content;
    Lot lot;
    auto& floors = lot.grids[kFloorGridInstance];
    floors.width = floors.height = 2;
    floors.levels = 1;
    floors.elementSize = 8;
    floors.elements.assign(2 * 2 * 8, 0);
    auto& turns = lot.grids[kFloorTurnGridInstance];
    turns.width = turns.height = 2;
    turns.levels = 1;
    turns.elementSize = 2;
    turns.elements.assign(2 * 2 * 2, 0x33);  // every quarter turned
    lot.floorPatterns[1] = {"6cea13d8", 1};
    floors.at(0, 1, 0)[2] = 1;  // quarter 1 of tile (1, 0) has the boards
    // A new pattern over the boards and a bare quarter: the map gains it under the smallest free id, the
    // old one, used no more, leaves it, and both quarters are laid unturned. What was there comes back for undo.
    const auto was = setFloors(lot, {{0, 1, 0, 1, "136226EE", 1}, {0, 1, 0, 2, "136226ee", 1}, {0, 9, 9, 0, "136226ee", 1}});
    CHECK(was.size() == 2);
    CHECK(was.size() == 2 && was[0].pattern == "6cea13d8" && was[0].turn == 3 && was[1].pattern.empty());
    CHECK(floorPatternAt(lot, 0, 1, 0, 1) == "136226EE" && floorPatternAt(lot, 0, 1, 0, 2) == "136226EE");
    CHECK(lot.floorPatterns.size() == 1 && lot.floorPatterns.contains(2) && lot.floorPatterns.at(2).uses == 2);
    CHECK(turns.at(0, 1, 0)[0] == 0x13 && turns.at(0, 1, 0)[1] == 0x31);
    // Undo puts them back.
    setFloors(lot, was);
    CHECK(floorPatternAt(lot, 0, 1, 0, 1) == "6cea13d8" && floorPatternAt(lot, 0, 1, 0, 2).empty() && turns.at(0, 1, 0)[0] == 0x33);
    CHECK(lot.floorPatterns.size() == 1 && lot.floorPatterns.at(1).name == "6cea13d8" && lot.floorPatterns.at(1).uses == 1);
}

// A floor laid on a storey above the ground levels the corners of the tiles round it to its own height,
// and those on the storeys above move with them.
void floorsLevelTheCornersRoundThem() {
    using namespace ts2::content;
    Lot lot;
    auto& heights = lot.grids[kFloorHeightGridInstance];
    heights.width = 31;
    heights.height = 31;
    heights.levels = 3;
    heights.elementSize = 4;
    heights.elements.assign(31 * 31 * 3 * 4, 0);
    const auto put = [&](std::int32_t level, std::int32_t x, std::int32_t y, float z) { std::memcpy(heights.at(level, x, y).data(), &z, sizeof z); };
    for (std::int32_t x = 0; x < 31; ++x) {
        for (std::int32_t y = 0; y < 31; ++y) {
            put(1, x, y, x <= 28 ? 0.9375f : 3.0f);
            put(2, x, y, x <= 28 ? 3.9375f : 6.0f);
        }
    }
    const std::vector<FloorQuarter> laid{{1, 27, 18, 0, "stone", 1}, {1, 27, 18, 1, "stone", 1}};
    const auto was = levelAroundFloors(lot, laid, 0);
    CHECK(heights.f32(1, 29, 18, 0) == 0.9375f && heights.f32(2, 29, 18, 0) == 3.9375f);
    CHECK(heights.f32(1, 29, 17, 0) == 0.9375f && heights.f32(1, 29, 20, 0) == 0.9375f);
    // Only the corners of the tiles round it: the next column and row stay.
    CHECK(heights.f32(1, 30, 18, 0) == 3.0f && heights.f32(1, 29, 21, 0) == 3.0f && heights.f32(1, 29, 16, 0) == 3.0f);
    CHECK(was.size() == 8);
    // Floors on the ground storey and floors taken up change nothing.
    CHECK(levelAroundFloors(lot, {{0, 27, 18, 0, "stone", 1}, {1, 29, 25, 0, "", 1}}, 0).empty());
    setCornerHeights(lot, was);
    CHECK(heights.f32(1, 29, 18, 0) == 3.0f && heights.f32(2, 29, 20, 0) == 6.0f);
}

void halfWallsGoInTheirLayers() {
    using namespace ts2::content;
    constexpr std::uint32_t kSide = 8, kHalfWall = 0xD5D75E5E;
    std::map<std::uint32_t, ts2::wallgraph::WallGraph> graphs;
    for (const std::uint32_t instance : {5u, 6u, 7u, 22u, 24u, 25u, 31u}) {
        ts2::wallgraph::WallGraph g;
        g.width = g.height = static_cast<std::int32_t>(kSide);
        g.levels = 1;
        g.rooms = {0};
        graphs[instance] = g;
    }
    std::map<std::uint32_t, ts2::array3d::Array3D> grids;
    // The stage's platform region (4) on the quarters of tile (5, 5) and (6, 5).
    ts2::array3d::Array3D regions;
    regions.width = regions.height = kSide;
    regions.levels = 1;
    regions.elementSize = 16;
    regions.elements.assign(kSide * kSide * 16, 0xFF);
    for (const std::uint32_t x : {5u, 6u}) {
        const std::size_t at = (static_cast<std::size_t>(x) * kSide + 5) * 16;
        for (std::size_t q = 0; q < 4; ++q) {
            const std::int32_t stage = 4;
            std::memcpy(regions.elements.data() + at + q * 4, &stage, sizeof stage);
        }
    }
    grids[0x14] = regions;
    std::vector<ts2::walllayer::Entry> coverings;
    std::map<std::uint16_t, ts2::stringmap::Entry> patterns;
    BuildScripts scripts;
    scripts.addWallStyles("wall 1\ndefaultPattern \"blank\"\n");
    WallManager walls(graphs, grids, coverings, patterns, {0, 0, 0, kSide - 1, kSide - 1, 0}, scripts);
    // Unknown to the manager until it is told which styles are half walls.
    CHECK(!walls.add(kHalfWall, "blank", "blank", {1, 1, 2, 1, 0}));
    walls.setFences([](std::uint32_t style) { return style == kHalfWall ? std::optional<WallManager::Fence>({true, 0}) : std::nullopt; });
    CHECK(walls.add(kHalfWall, "blank", "blank", {1, 1, 2, 1, 0}));
    // Both ends beside the stage.
    CHECK(walls.add(kHalfWall, "blank", "blank", {6, 5, 6, 6, 0}));
    walls.save();
    const auto count = [&](std::uint32_t instance) { return graphs.at(instance).walls.size(); };
    CHECK(count(24) == 2 && count(5) == 2 && count(25) == 1 && count(31) == 1);
    CHECK(count(6) == 0 && count(7) == 0 && count(22) == 0);
    CHECK(coverings.size() == 2 && coverings.front().type == kHalfWall);
    CHECK(walls.remove({6, 6, 6, 5, 0}) && walls.remove({1, 1, 2, 1, 0}));
    walls.save();
    CHECK(count(24) == 0 && count(5) == 0 && count(25) == 0 && count(31) == 0 && coverings.empty());
}

// Walls closing a square make a room inside it, and taking one out joins it with the outdoors again.
void wallsClosingALoopMakeARoom() {
    using namespace ts2::content;
    constexpr std::uint32_t kSide = 8;
    std::map<std::uint32_t, ts2::wallgraph::WallGraph> graphs;
    for (const std::uint32_t instance : {5u, 6u, 7u, 22u, 24u}) {
        ts2::wallgraph::WallGraph g;
        g.width = g.height = static_cast<std::int32_t>(kSide);
        g.levels = 1;
        g.rooms = {0};
        graphs[instance] = g;
    }
    std::map<std::uint32_t, ts2::array3d::Array3D> grids;
    for (const std::uint32_t instance : {9u, 10u, 11u}) {
        ts2::array3d::Array3D grid;
        grid.width = grid.height = kSide;
        grid.levels = 1;
        grid.elementSize = 8;
        grid.elements.assign(kSide * kSide * 8, 0);
        grids[instance] = grid;
    }
    std::vector<ts2::walllayer::Entry> coverings;
    std::map<std::uint16_t, ts2::stringmap::Entry> patterns;
    BuildScripts scripts;
    scripts.addWallStyles("wall 1\ndefaultPattern \"blank\"\n");
    WallManager walls(graphs, grids, coverings, patterns, {0, 0, 0, kSide - 1, kSide - 1, 0}, scripts);
    const std::array<std::array<float, 2>, 9> loop{{{2, 2}, {3, 2}, {4, 2}, {4, 3}, {4, 4}, {3, 4}, {2, 4}, {2, 3}, {2, 2}}};
    for (std::size_t i = 0; i + 1 < loop.size(); ++i) {
        CHECK(walls.add(1, "blank", "blank", {loop[i][0], loop[i][1], loop[i + 1][0], loop[i + 1][1], 0}));
    }
    walls.save();
    const auto roomAt = [&](std::int32_t x, std::int32_t y, std::uint8_t q) {
        RoomGrid grid(grids.at(9), 0, {0, 0, 0, kSide - 1, kSide - 1, 0});
        return grid.roomAt({x, y, 0, q});
    };
    for (const std::uint8_t q : std::array<std::uint8_t, 4>{1, 2, 4, 8}) {
        CHECK(roomAt(2, 2, q) == 1 && roomAt(3, 3, q) == 1);
        CHECK(roomAt(1, 1, q) == 0 && roomAt(5, 5, q) == 0 && roomAt(2, 4, q) == 0);
    }
    const auto& rooms = graphs.at(5);
    CHECK(rooms.rooms == (std::vector<std::int32_t>{0, 1}) && rooms.walls.size() == 8 && rooms.points.size() == 8);
    CHECK(std::ranges::all_of(rooms.walls, [](const auto& w) { return (w.leftRoom == 0) != (w.rightRoom == 0); }));
    CHECK(coverings.size() == 8 && patterns.size() == 1 && patterns.begin()->second.uses == 16);
    CHECK(walls.remove({4, 3, 4, 4, 0}));
    walls.save();
    for (const std::uint8_t q : std::array<std::uint8_t, 4>{1, 2, 4, 8}) {
        CHECK(roomAt(2, 2, q) == 0 && roomAt(3, 3, q) == 0);
    }
    CHECK(graphs.at(5).rooms == (std::vector<std::int32_t>{0}) && graphs.at(5).walls.size() == 7 && coverings.size() == 7);
}

// A 4 by 4 awning has sloped corners, straight edges and flat middle tiles, as the game saves them, and
// posts at both ends of each corner's slope.
void awningsTakeTheirShapesFromTheTilesAround() {
    using namespace ts2::content;
    using Point = std::array<std::int32_t, 2>;
    using Posts = std::vector<std::array<float, 2>>;
    BuildScripts scripts;
    scripts.addAwnings("version 1\nawning 2\nQCrossModel \"cross\"\nTileModel \"tile\"\nPoleModel \"pole\"\n");
    CHECK(scripts.awnings.at(2)[static_cast<std::size_t>(AwningModel::Pole)] == "pole");
    CHECK(scripts.awnings.at(2)[static_cast<std::size_t>(AwningModel::Tile)] == "tile");

    constexpr std::uint32_t kSide = 8;
    ts2::array3d::Array3D grid;
    grid.width = grid.height = kSide;
    grid.levels = 1;
    grid.elementSize = 8;
    grid.elements.assign(kSide * kSide * 8, 0xFF);
    for (std::int32_t x = 1; x <= 4; ++x) {
        for (std::int32_t y = 1; y <= 4; ++y) {
            const auto cell = grid.at(0, x, y);
            std::fill(cell.begin(), cell.begin() + 4, std::uint8_t{0});
            cell[0] = 2;
        }
    }
    std::set<std::pair<Point, Point>> walls;
    const Awnings awnings(grid, [&](const Point& a, const Point& b, std::int32_t) { return walls.contains({a, b}) || walls.contains({b, a}); });
    CHECK(awnings.awningAt({1, 1, 0}) == 2 && awnings.awningAt({0, 1, 0}) == -1 && awnings.awningAt({-1, 99, 0}) == -1);
    CHECK(awnings.shapeAt({0, 1, 0}) == -1 && awnings.shapeAt({2, 2, 0}) == 0);
    CHECK(awnings.shapeAt({1, 4, 0}) == 14 && awnings.shapeAt({1, 1, 0}) == 15 && awnings.shapeAt({4, 1, 0}) == 16 && awnings.shapeAt({4, 4, 0}) == 17);
    CHECK(awnings.shapeAt({2, 4, 0}) == 6 && awnings.shapeAt({1, 2, 0}) == 7 && awnings.shapeAt({2, 1, 0}) == 8 && awnings.shapeAt({4, 2, 0}) == 9);
    CHECK(awningPiece(14).model == AwningModel::QCap && awningPiece(17).direction == 6);
    CHECK(awningPiece(19).model == AwningModel::HExt && awningPiece(19).direction == 6);

    constexpr float kIn = 1.0f / 16;
    CHECK(awnings.posts({2, 2, 0}).empty() && awnings.posts({2, 4, 0}).empty() && awnings.posts({0, 0, 0}).empty());
    CHECK((awnings.posts({1, 4, 0}) == Posts{{1 + kIn, 4 - kIn}, {2 + kIn, 5 - kIn}}));
    // A wall on the far side of the corner tile holds the awning up instead.
    walls.insert({{1, 4}, {2, 4}});
    CHECK(awnings.posts({1, 4, 0}).empty());
    walls.clear();
    // With another awning's corner next but one, the two share the post between them.
    grid.at(0, 1, 2)[4] = 15;
    grid.at(0, 1, 2)[5] = grid.at(0, 1, 2)[6] = grid.at(0, 1, 2)[7] = 0;
    CHECK((awnings.posts({1, 4, 0}) == Posts{{2 + kIn, 5 - kIn}}));
    // A shape number past the last one is worked out again.
    grid.at(0, 1, 2)[4] = 200;
    CHECK(awnings.shapeAt({1, 2, 0}) == 7);
}

void aLotHasTwoPicturesAStoreyAndOneWithItsRoof() {
    std::vector<std::uint32_t> made;
    for (const auto& picture : ts2::content::lotSnapshots(3)) {
        made.push_back(ts2::content::lotSnapshotInstance(picture));
    }
    CHECK((made == std::vector<std::uint32_t>{0x35CA0000, 0x35CA0001, 0x35CA0004, 0x35CA0005, 0x35CA0008, 0x35CA0009, 0x35CA000C, 0x35CA000D, 0x35CA0002}));
    CHECK(ts2::content::lotSnapshots(0).size() == 3 && ts2::content::lotSnapshots(-1).empty() && ts2::content::lotSnapshots(1 << 20).empty());
    CHECK((ts2::content::lotSnapshotInstance({.storey = 1, .wallsUp = true}, 2) == 0x35CA0205));
}

void aLotsNewPicturesTakeTheOldOnesPlaces() {
    constexpr std::uint32_t kPicture = 0x856DDBAC;
    const std::vector<std::uint8_t> old{1, 2, 3}, other{4, 5}, drawn{6, 7, 8, 9};
    ts2::dbpf::PackageImage lot;
    lot.resources.push_back(ts2::dbpf::storeResource({kPicture, 0xFFFFFFFF, 0x35CA0002, 0}, old));
    lot.resources.push_back(ts2::dbpf::storeResource({kPicture, 7, 0x35CA0000, 0}, other));
    lot.dataOrder = {1, 0};
    ts2::content::putLotSnapshots(lot, {{0x35CA0000, drawn}, {0x35CA0002, drawn}});
    CHECK(lot.resources.size() == 3 && (lot.dataOrder == std::vector<std::size_t>{1, 0, 2}));
    CHECK(lot.resources[0].bytes == drawn && lot.resources[1].bytes == other && lot.resources[2].bytes == drawn);
    CHECK(lot.resources[2].key.instance == 0x35CA0000 && lot.resources[2].key.group == 0xFFFFFFFF);
}

void cameraFilesFollowTheirIncludes() {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / ("neots2-cameras-test-" + std::to_string(std::random_device{}()));
    const fs::path shipped = root / "shipped", save = root / "save" / "Cameras";
    fs::create_directories(shipped);
    fs::create_directories(save);
    const auto write = [](const fs::path& file, const std::string& text) { std::ofstream(file, std::ios::binary) << text; };
    const auto live = [](const char* rest) { return std::string("camera \"Live\" Live\r\n") + rest + "\r\n"; };
    write(shipped / "cameras.txt", "version 1\r\nsinclude \"userCameras.txt\"\r\ninclude \"LiveCamera.txt\" # the lot's\r\ninclude \"Missing.txt\"\r\n");
    write(shipped / "LiveCamera.txt", live("zoom 0 (70 3)\r\nfov (45 45)\r\nclip (1 0.1) (2000 2000)\r\nsetparam constraintwidth -10"));
    write(shipped / "LiveCamera_old.txt", live("setparam constraintwidth 5"));
    write(shipped / "userCameras.txt", live("setparam constraintwidth 7\r\nsetparam pivotheightabovefloor 2"));
    const auto read = [](const fs::path& folder, std::optional<ts2::camera::Config> camera = std::nullopt) {
        ts2::content::readCamera(folder, "live", camera);
        return camera;
    };
    const auto first = read(shipped);
    CHECK(first && first->levels.size() == 2 && first->param("constraintwidth", 0) == -10 && first->param("pivotheightabovefloor", 0) == 2);

    CHECK(!read(save) && read(save, first)->param("constraintwidth", 0) == -10);
    write(root / "save" / "outside.txt", live("setparam constraintwidth 99"));
    write(save / "cameras.txt", "include \"cameras.txt\"\ninclude \"../outside.txt\"\ninclude \"..\\outside.txt\"\ninclude \"" + (root / "save" / "outside.txt").generic_string() +
                                    "\"\ninclude\ninclude \"mods\\mod.txt\"\n");
    fs::create_directories(save / "mods");
    write(save / "mods" / "mod.txt", live("zoom 0 (45 3)"));
    const auto second = read(save, first);
    CHECK(second && second->levels.size() == 2 && second->levels[0].distance == 45 && second->levels[0].fov == 45 && second->param("constraintwidth", 0) == -10);
    std::error_code ignored;
    fs::remove_all(root, ignored);
}

void aLotsPicturesAreTakenFromItsFront() {
    const auto cameras = ts2::camera::parse(
        "camera \"LotSnapshot_W_0\" SmoothSims1\nzoom 0 (50.0)\nfov (32.2)\nclip (6) (5000)\npitch (30) (40)\norientation 0 (180)\n"
        "camera \"LotSnapshot_0\" SmoothSims1\nzoom 0 (50.0)\n");
    const auto find = [&](const std::string& name) {
        const auto at = std::ranges::find(cameras, name, &ts2::camera::Config::name);
        return at == cameras.end() ? std::nullopt : std::optional(*at);
    };
    const auto west = ts2::content::lotSnapshotCamera(0, find), other = ts2::content::lotSnapshotCamera(3, find);
    CHECK(west && west->name == "LotSnapshot_W_0" && other && other->name == "LotSnapshot_0");
    CHECK(!ts2::content::lotSnapshotCamera(9, [](const std::string&) { return std::optional<ts2::camera::Config>(); }));
    ts2::content::WorldBounds bounds;
    bounds.maxX = 39;
    bounds.maxY = 29;
    CHECK(!ts2::content::lotSnapshotView(*other, bounds, 0));
    const auto view = ts2::content::lotSnapshotView(*west, bounds, 2);
    CHECK((view && view->target == std::array<float, 3>{20, 15, 2} && view->fov == 60 && view->nearClip == 1 && view->farClip == 100));
    CHECK(std::abs(view->eye[0] - (20 - 40.9576f)) < 0.01f && std::abs(view->eye[1] - 15) < 0.01f && std::abs(view->eye[2] - 30.6788f) < 0.01f);
}

// The awning tool's changes: the awnings beside a change take new shapes, another kind may not touch, and
// each change can be taken back and done again.
void awningsArePutAndTaken() {
    using namespace ts2::content;
    using Point = std::array<std::int32_t, 2>;
    BuildScripts scripts;
    scripts.addAwnings("catalogTextResource build 300\nbuildTipIndex 28\nawning 1\nnotInCatalog\nawning 2\ncatalogTextIndex 6\n");
    CHECK(scripts.awningKinds.size() == 2 && !scripts.awningKinds[0].inCatalog && scripts.awningKinds[1].id == 2);
    CHECK(scripts.awningKinds[1].textIndex == 6 && scripts.awningKinds[1].tip == 28);
    CHECK(scripts.awningKinds[1].texts == (CatalogTextTable{"build", 300}));

    constexpr std::uint32_t kSide = 10;
    auto grid = emptyAwningGrid(kSide, kSide, 1);
    std::set<std::pair<Point, Point>> fences;
    const auto noWall = [](const Point&, const Point&, std::int32_t) { return false; };
    const auto anyWall = [&](const Point& a, const Point& b, std::int32_t) { return fences.contains({a, b}) || fences.contains({b, a}); };
    const auto shape = [&](std::int32_t x, std::int32_t y) { return static_cast<std::int32_t>(grid.u32(0, x, y, 1)); };
    const auto empty = grid.elements;

    AwningEdit first(grid, noWall, anyWall);
    CHECK(first.put({2, 2}, {4, 4}, 0, 2) && first.fit() && first.changes().size() == 4);
    CHECK(shape(2, 3) == 14 && shape(2, 2) == 15 && shape(3, 2) == 16 && shape(3, 3) == 17);
    const auto small = grid.elements;

    // Another kind beside it is refused, even with a fence between, and so is one on top of it.
    fences = {{{4, 2}, {4, 3}}, {{4, 3}, {4, 4}}};
    AwningEdit other(grid, noWall, anyWall);
    CHECK(!other.put({4, 2}, {6, 4}, 0, 3));
    other.revert();
    CHECK(grid.elements == small);
    CHECK(!other.put({3, 3}, {5, 5}, 0, 3));
    other.revert();
    CHECK(!other.put({8, 8}, {11, 9}, 0, 3));
    other.revert();
    CHECK(grid.elements == small);

    // The same kind joins it, and the tiles that were its corners become sides. A fence stops the new
    // shapes past the tiles right beside the change.
    fences.clear();
    AwningEdit wider(grid, noWall, anyWall);
    CHECK(wider.put({4, 2}, {6, 4}, 0, 2) && wider.fit() && wider.changes().size() == 8);
    CHECK(shape(3, 3) == 6 && shape(3, 2) == 8 && shape(5, 3) == 17);
    const auto joined = grid.elements;
    applyAwnings(grid, wider.changes(), true);
    CHECK(grid.elements == small);
    fences = {{{3, 2}, {3, 3}}, {{3, 3}, {3, 4}}};
    AwningEdit fenced(grid, noWall, anyWall);
    CHECK(fenced.put({4, 2}, {6, 4}, 0, 2) && fenced.changes().size() == 6);
    fenced.revert();
    applyAwnings(grid, wider.changes(), false);
    CHECK(grid.elements == joined);

    // Shapes are worked out again for the whole lot when its walls change.
    for (std::size_t b = 4; b < 8; ++b) {
        grid.at(0, 2, 2)[b] = 0;
    }
    CHECK(reshapeAwnings(grid, noWall).empty() && grid.elements == joined);

    fences.clear();
    AwningEdit gone(grid, noWall, anyWall);
    gone.take({1, 1}, {7, 7}, 0);
    CHECK(gone.fit() && gone.changes().size() == 8 && grid.elements == empty);
}

} // namespace

std::vector<Test> contentTests() {
    return {
        {"a package in memory is read like a file", aPackageInMemoryIsReadLikeAFile},
        {"a replaced package keeps the load order", aReplacedPackageKeepsTheLoadOrder},
        {"many resources stay found after drops", manyResourcesStayFoundAfterDrops},
        {"walls closing a loop make a room", wallsClosingALoopMakeARoom},
        {"floors take their patterns", floorsTakeTheirPatterns},
        {"floors level the corners round them", floorsLevelTheCornersRoundThem},
        {"half walls go in their layers", halfWallsGoInTheirLayers},
        {"half wall runs put up posts", halfWallRunsPutUpPosts},
        {"walls level the ground under them", wallsLevelTheGroundUnderThem},
        {"the ground makes room for a sunken tub", theGroundMakesRoomForASunkenTub},
        {"light blockers share sections with walls", lightBlockersShareSectionsWithWalls},
        {"walls stay off pool water", wallsStayOffPoolWater},
        {"pools dig the ground and its water", poolsDigTheGroundAndItsWater},
        {"paint brush works as the game's", paintBrushWorksAsTheGames},
        {"round pool corners keep their rules", roundPoolCornersKeepTheirRules},
        {"digs ponds and paints their beds", digsPondsAndPaintsTheirBeds},
        {"seabed rules come from the install's settings", seabedRulesComeFromTheInstallsSettings},
        {"steep ground is painted as cliff", steepGroundIsPaintedAsCliff},
        {"wall checks refuse like the game", wallChecksRefuseLikeTheGame},
        {"arches keep their ends clear", archesKeepTheirEndsClear},
        {"arches level their ground", archesLevelTheirGround},
        {"platforms keep off the street", platformsKeepOffTheStreet},
        {"save writer replaces its targets", saveWriterReplacesItsTargets},
        {"save writer refuses wrong targets", saveWriterRefusesWrongTargets},
        {"save writer says when another program holds a package", saveWriterSaysWhenAnotherProgramHoldsAPackage},
        {"save writer makes a neighborhood's missing folders", saveWriterMakesANeighborhoodsMissingFolders},
        {"save writer deletes a package", saveWriterDeletesAPackage},
        {"save writer deletes a LotCatalog package", saveWriterDeletesALotCatalogPackage},
        {"save writer undoes a failed save", saveWriterUndoesAFailedSave},
        {"interrupted saves are undone", interruptedSavesAreUndone},
        {"deleted neighborhoods go with their places", deletedNeighborhoodsGoWithTheirPlaces},
        {"Animate Sim uses its age's list", animateSimUsesItsAgesList},
        {"option captions are read as the game reads them", optionCaptionsAreReadAsTheGameReadsThem},
        {"the launcher and the game share the screen choice", launcherAndGameShareTheScreenChoice},
        {"graphics option buttons pick the game settings", graphicsOptionButtonsPickTheGamesSettings},
        {"NeoTS2 settings keep to their own file", neoTs2SettingsKeepToTheirOwnFile},
        {"user options are saved keeping the rest of the file", userOptionsAreSavedKeepingTheRestOfTheFile},
        {"drawings are pencil sketches", drawingsArePencilSketches},
        {"custom pictures fill, crop or fit", customPicturesFillCropOrFit},
        {"a folder's pictures are listed", folderPicturesAreListed},
        {"visited neighborhoods and story albums are read as the game writes them", visitedNeighborhoodsAndStoryAlbumsAreReadAsTheGameWritesThem},
        {"Graphics Rules options give their settings' properties", graphicsRulesOptionsGiveTheirSettingsProps},
        {"Installed packs are found", installedPacksAreFound},
        {"Catalog bundles win over object packages", catalogBundlesWinOverObjectPackages},
        {"packages added to the catalog are read", packagesAddedToTheCatalogAreRead},
        {"scripts include folders", scriptsIncludeFolders},
        {"strips leave custom colours out when they are off", stripsLeaveCustomColoursOutWhenTheyAreOff},
        {"Downloads come in the order Windows lists them", downloadsComeInWindowsOrder},
        {"Downloaded scripts add items", downloadedScriptsAddItems},
        {"Lot lighting files go over the game's", lotLightingFilesGoOverTheGames},
        {"Downloads load in the game's order", downloadsLoadInTheGamesOrder},
        {"custom content in use on a lot is found", customContentInUseOnALot},
        {"material scripts define materials", materialScriptsDefineMaterials},
        {"downloaded colours are listed and can be deleted", downloadedColoursListAndDelete},
        {"downloads stamp changes with downloads, not with saves", downloadsStampChangesWithDownloadsNotWithSaves},
        {"downloaded fences keep their flags", downloadedFencesKeepTheirFlags},
        {"a colour is listed once whatever its family", coloursAreListedOnceWhateverTheirFamily},
        {"Censor blocks follow their material", censorBlocksFollowTheirMaterial},
        {"Downloads on long paths load", downloadsOnLongPathsLoad},
        {"Downloads add neighborhood decorations", downloadsAddNeighborhoodDecorations},
        {"Decorations bin catalog order", decorationCatalogOrder},
        {"Shared packages act like added ones", sharedPackagesActLikeAddedOnes},
        {"Objects' daylight matches the game", objectDaylightMatchesTheGame},
        {"Light files are read as the game reads them", lightFilesAreReadAsTheGame},
        {"objects stand on their storey when grids start below the ground", objectsStandOnTheirStoreyWhenGridsStartBelowTheGround},
        {"build scripts read patterns and wall styles", buildScriptsReadPatternsAndWallStyles},
        {"steps sound like the first paint nearby", stepsSoundLikeTheFirstPaintNearby},
        {"fences and arches go in their graphs", fencesAndArchesGoInTheirGraphs},
        {"missing fences become their stand-in or go", missingFencesBecomeTheirStandInOrGo},
        {"a repainted side keeps pattern ids apart", repaintedSideKeepsPatternIdsApart},
        {"the build catalog's sort matches the game's", catalogSortMatchesTheGame},
        {"a staircase builds as the game does", staircaseBuildsAsTheGameDoes},
        {"the terrain brush picks pixels as the game does", terrainBrushPicksPixelsAsTheGame},
        {"lot number comes from the package name", lotNumberComesFromThePackageName},
        {"character files leave out AppleDouble sidecars", characterFilesIgnoreAppleDoubleSidecars},
        {"a resource index leaves out AppleDouble sidecars", resourceIndexLeavesOutAppleDoubleSidecars},
        {"names in the data stay US English", dataNamesStayEnglish},
        {"Sims run their template's trees", simsRunTheirTemplatesTrees},
        {"overrides replace definitions of their GUID", overridesReplaceDefinitionsOfTheirGuid},
        {"portrait image is the life stage flag", portraitImageIsTheLifeStageFlag},
        {"needs bar rows match the game", needsBarRowsMatchTheGame},
        {"mood rows match the game", moodRowsMatchTheGame},
        {"greyed weighs the colours", greyedWeighsTheColours},
        {"object thumbnails without a cache", objectThumbnailsWithoutACache},
        {"object thumbnail keys", objectThumbnailKeys},
        {"need trend counts arrows", needTrendCountsArrows},
        {"mood meter picks a column", moodMeterPicksAColumn},
        {"age bar follows the stage", ageBarFollowsTheStage},
        {"age tip follows the stage", ageTipFollowsTheStage},
        {"lot bin goes by neighborhood type", lotBinGoesByNeighborhoodType},
        {"age picture follows stage, kind and college", agePictureFollowsStageKindAndCollege},
        {"pet age follows species and stage", petAgeFollowsSpeciesAndStage},
        {"a roommate's satisfaction picks its needle", satisfactionPicksItsNeedle},
        {"stepped bars fill as the game", steppedBarsFillAsTheGame},
        {"live panel texts as the game", livePanelTextsAsTheGame},
        {"want categories are read", wantCategoriesAreRead},
        {"want names take their object", wantNamesTakeTheirObject},
        {"want badges show the level", wantBadgesShowTheLevel},
        {"want definitions are read", wantDefinitionsAreRead},
        {"want trees come by their id", wantTreesComeByTheirId},
        {"influence curve is read and inverted", influenceCurveIsReadAndInverted},
        {"want icon is placed on its picture", wantIconIsPlacedOnItsPicture},
        {"thumbnail pictures are scaled and masked", thumbnailPicturesAreScaledAndMasked},
        {"queue icons are laid out as the game", queueIconsAreLaidOutAsTheGame},
        {"portrait shadow is its blurred outline", portraitShadowIsItsBlurredOutline},
        {"cubic scale is the game's filter", cubicScaleIsTheGamesFilter},
        {"thumbnails fit their window", thumbnailsFitTheirWindow},
        {"outside grid covers under floors and roofs", outsideGridCoversUnderFloorsAndRoofs},
        {"a deep pond reaches the storeys above it", aDeepPondReachesTheStoreysAboveIt},
        {"new save folder is filled as the game", newSaveFolderIsFilledAsTheGame},
        {"damaged game files fill no save folder", savefolder::damagedGameFilesFillNoSaveFolder},
        {"a family of missing Sims lives nowhere", aFamilyOfMissingSimsLivesNowhere},
        {"only listed relationships load", onlyListedRelationshipsLoad},
        {"save folders in use are left alone", saveFoldersInUseAreLeftAlone},
        {"stopped or broken fills leave the folder alone", stoppedOrBrokenFillsLeaveTheFolderAlone},
        {"modded installs are copied as they are", moddedInstallsAreCopiedAsTheyAre},
        {"one NeoTS2 per save folder", oneNeoTS2PerSaveFolder},
        {"thumbnails are merged as the game", thumbnailsAreMergedAsTheGame},
        {"lot catalog is imported as the game", lotCatalogIsImportedAsTheGame},
        {"neighborhoods are added only when missing", neighborhoodsAreAddedOnlyWhenMissing},
        {"user options are read as the game saves them", userOptionsAreReadAsTheGameSavesThem},
        {"numbers are read whole or from the start", numbersAreReadWholeOrFromTheStart},
        {"build data is put back into the lot package", buildDataIsPutBackIntoTheLotPackage},
        {"an apartment shares its building", anApartmentSharesItsBuilding},
        {"a storey opens as the game opens it", aStoreyOpensAsTheGame},
        {"older wall graphs take the lot's size", olderWallGraphsTakeTheLotsSize},
        {"an open package can be moved aside", anOpenPackageCanBeMovedAside},
        {"a replaced package is read again", aReplacedPackageIsReadAgain},
        {"a household's friends and relatives are found", friendsAndRelativesAreFound},
        {"neighborhoods are listed in the game's order", neighborhoodsAreListedInTheGamesOrder},
        {"pack neighborhoods take free ids and their albums follow", packNeighborhoodsTakeFreeIdsAndTheirAlbumsFollow},
        {"awnings take their shapes from the tiles around", awningsTakeTheirShapesFromTheTilesAround},
        {"awnings are put and taken", awningsArePutAndTaken},
        {"a lot has two pictures a storey and one with its roof", aLotHasTwoPicturesAStoreyAndOneWithItsRoof},
        {"a lot's new pictures take the old ones' places", aLotsNewPicturesTakeTheOldOnesPlaces},
        {"a lot's pictures are taken from its front", aLotsPicturesAreTakenFromItsFront},
        {"camera files follow their includes", cameraFilesFollowTheirIncludes},
        {"a date's score fills its meter", aDatesScoreFillsItsMeter},
        {"effects join with downloads", effectsJoinWithDownloads},
        {"game files are found in any case", gameFilesAreFoundInAnyCase},
        {"family snapshot shows the family in the middle", familySnapshotShowsTheFamilyInTheMiddle},
        {"platform sides are painted apart from walls", platformSidesArePaintedApart},
    };
}
