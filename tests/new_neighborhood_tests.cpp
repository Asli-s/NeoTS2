#include "test_support.hpp"
#include "test_resources.hpp"

#include "formats/binary_writer.hpp"
#include "formats/city_file.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/lot_records.hpp"
#include "formats/ngbh.hpp"
#include "formats/str.hpp"
#include "sim/city_import.hpp"
#include "sim/new_neighborhood.hpp"
#include "sim/template_households.hpp"

namespace {

using ts2::BinaryWriter;
namespace city = ts2::city;
namespace fs = std::filesystem;

constexpr std::uint32_t kStraight = 0x4B00, kFourWay = 0x20700;

void occupant(BinaryWriter& out) {
    out.u16(4);
    out.zeros(12);
    out.u16(2);
    out.u16(2);
    out.u32(2);
    out.zeros(8);
    out.u32(1);
    out.u32(3);
    out.u32(7);
    out.zeros(8);
    out.u32(0xA9BEE9AC);
    out.u32(1);
    out.zeros(4);
    out.zeros(12);
}

std::vector<std::uint8_t> record(const std::vector<std::uint8_t>& body) {
    BinaryWriter out;
    out.u32(static_cast<std::uint32_t>(body.size()) + 12);
    out.zeros(8);
    out.bytes(body);
    return out.take();
}

std::vector<std::uint8_t> roadBody(float x, float y, std::uint32_t piece, std::uint32_t sides) {
    BinaryWriter out;
    out.u16(8);
    occupant(out);
    out.u8(0);
    constexpr std::array<std::array<float, 2>, 4> corners{{{0, 0}, {0, 16}, {16, 16}, {16, 0}}};
    for (const auto& [dx, dy] : corners) {
        out.f32(x + dx);
        out.f32(280);
        out.f32(y + dy);
        out.f32(dx / 16);
        out.f32(dy / 16);
        out.zeros(4);
    }
    out.u32(piece);
    out.u8(0);
    out.u32(9);
    out.u8(1);
    out.u16(2);
    out.u8(0);
    out.u8(0);
    out.u32(sides);
    out.u32(0);
    out.zeros(24 + 5 * 4 + 8);
    return out.take();
}

std::vector<std::uint8_t> bridgeBody(std::uint32_t sides) {
    BinaryWriter out;
    out.u16(4);
    out.bytes(roadBody(160, 320, 0x1234, sides));
    out.f32(160);
    out.f32(300);
    out.f32(320);
    out.zeros(5);
    out.u32(0);
    return out.take();
}

std::vector<std::uint8_t> treeBody(std::uint32_t kind, float x, float y) {
    BinaryWriter out;
    out.u16(3);
    occupant(out);
    out.u32(kind);
    out.f32(x);
    out.f32(280);
    out.f32(y);
    out.zeros(8 + 1 + 5);
    return out.take();
}

std::vector<std::uint8_t> joined(const std::vector<std::vector<std::uint8_t>>& records) {
    std::vector<std::uint8_t> out;
    for (const auto& r : records) {
        out.insert(out.end(), r.begin(), r.end());
    }
    return out;
}

std::vector<std::uint8_t> cityFile(std::uint32_t corners, const std::vector<std::uint8_t>& roads, const std::vector<std::uint8_t>& bridges,
                                   const std::vector<std::uint8_t>& trees) {
    BinaryWriter view, ground;
    view.u16(1);
    view.u32(corners);
    view.u32(corners);
    ground.u16(2);
    for (std::uint32_t i = 0; i < corners * corners; ++i) {
        ground.f32(static_cast<float>(200 + i % corners));
    }
    ts2::dbpf::PackageImage image;
    const auto add = [&](std::uint32_t type, std::uint32_t group, std::uint32_t instance, const std::vector<std::uint8_t>& body) {
        image.dataOrder.push_back(image.resources.size());
        image.resources.push_back(ts2::dbpf::storeResource({type, group, instance, 0}, body));
    };
    add(0x8A91E7E3, 0xE98F9525, 3, view.take());
    add(0xA9DD6FF4, 0xE98F9525, 1, ground.take());
    add(0xC9C05C6E, 0x299B2D1B, 0, roads);
    add(0x49CC1BCD, 0x299B2D1B, 0, bridges);
    add(0xA9C05C85, 0x299B2D1B, 0, trees);
    return ts2::dbpf::writeImage(image);
}

ts2::sim::CityImport simpleImport() {
    ts2::sim::CityImport how;
    how.terrainType = "Desert";
    how.treeSeed = 0xC81F401F;
    how.plant = [] { return 0x55u; };
    how.bounds = [](std::uint32_t, const std::array<float, 3>& at, float) { return std::array<float, 4>{at[0] - 1, at[1] - 1, at[0] + 1, at[1] + 1}; };
    return how;
}

void cityRecordsAreRead() {
    auto broken = roadBody(0, 0, kStraight, 0x02000200);
    broken[0] = 99;
    const auto roads = city::readRoadTiles(joined({record(broken), record(roadBody(32, 64, kStraight, 0x02000200))}));
    CHECK(roads.size() == 1);
    CHECK(roads[0].corners[2][0] == 60 && roads[0].corners[2][1] == 100 && roads[0].corners[2][2] == 350.4f);
    CHECK(roads[0].piece == kStraight && roads[0].value == 9 && roads[0].sides == 0x02000200);
    auto cut = record(roadBody(32, 64, kStraight, 0));
    cut.resize(cut.size() - 1);
    CHECK(city::readRoadTiles(cut).empty());
    const auto bridges = city::readBridgeTiles(record(bridgeBody(0x00020002)));
    CHECK(bridges.size() == 1 && bridges[0].start == (std::array<float, 3>{200, 400, 375}) && bridges[0].road.piece == 0x1234);
    const auto trees = city::readTreeGroups(record(treeBody(6, 80, 96)));
    CHECK(trees.size() == 1 && trees[0].kind == 6 && trees[0].position == (std::array<float, 3>{100, 120, 350}));
    CHECK(city::readTreeGroups({}).empty());
}

void onlySmallCitiesAreTaken() {
    CHECK(!city::checkCity(cityFile(city::kSmallCityCorners, {}, {}, {})));
    CHECK(city::checkCity(cityFile(129, {}, {}, {})) == city::Problem::NotSmall);
    CHECK(city::checkCity({}) == city::Problem::Unreadable);
    CHECK(std::get<city::Problem>(city::readCity(cityFile(129, {}, {}, {}))) == city::Problem::NotSmall);
    CHECK(std::get<city::Problem>(city::readCity({})) == city::Problem::Unreadable);
}

void cityBecomesANeighborhood() {
    const auto file = cityFile(city::kSmallCityCorners, joined({record(roadBody(32, 64, kFourWay, 0x02020202)), record(roadBody(64, 64, kStraight, 0x00010001))}),
                               record(bridgeBody(0x00020002)), record(treeBody(6, 400, 400)));
    const auto read = city::readCity(file);
    CHECK(std::holds_alternative<city::City>(read));
    const auto land = ts2::sim::importCity(std::get<city::City>(read), simpleImport());

    CHECK(land.terrain.width == 128 && land.terrain.height == 128 && land.terrain.type == "Desert" && land.terrain.seaLevel == 312.5f);
    CHECK(land.terrain.heights[0] == 250 && land.terrain.heights[1] == 250.625f && land.terrain.heights[2] == 251.25f);

    CHECK(land.objects.roads.size() == 3);
    CHECK(land.objects.roads[0].piece == kFourWay && land.objects.roads[0].sides == 15);
    CHECK(land.objects.roads[0].corners[0][0] == 40 && land.objects.roads[0].corners[0][1] == 80);
    CHECK(land.objects.roads[1].piece == kStraight && land.objects.roads[1].sides == 5 && land.objects.roads[1].corners[0][0] == 50);
    CHECK(land.objects.roads[2].piece == kStraight && land.objects.roads[2].sides == 10 && land.objects.roads[2].corners[0][1] == 90);
    CHECK(land.objects.decorations.size() == 1);
    CHECK(land.objects.decorations[0].type == ts2::sim::kFourWayCrossing && land.objects.decorations[0].position == land.objects.roads[0].center);

    CHECK(land.objects.bridges.size() == 1);
    CHECK(land.objects.bridges[0].road.corners[1][1] == 410 && land.objects.bridges[0].road.corners[2][1] == 410);

    constexpr std::array<std::array<float, 3>, 9> kTrees{{{-3.03f, -5.52f, 249.771f}, {3.17f, 2.50f, 36.775f}, {-7.84f, 6.58f, 352.459f}, {-2.25f, -3.26f, 131.757f},
                                                          {6.23f, 5.87f, 333.532f}, {6.67f, -4.43f, 94.303f}, {0.16f, -1.87f, 106.173f},
                                                          {2.27f, 5.21f, 327.107f}, {-5.45f, 2.42f, 334.981f}}};
    CHECK(land.objects.flora.size() == kTrees.size());
    for (std::size_t i = 0; i < std::min(land.objects.flora.size(), kTrees.size()); ++i) {
        const auto& tree = land.objects.flora[i];
        CHECK(std::abs(tree.position[0] - 500 - kTrees[i][0]) < 0.02f && std::abs(tree.position[1] - 500 - kTrees[i][1]) < 0.02f);
        CHECK(std::abs(tree.angle - kTrees[i][2]) < 0.01f && tree.type == 0x55);
    }

    city::City wrong = std::get<city::City>(read);
    wrong.heights.pop_back();
    bool refused = false;
    try {
        ts2::sim::importCity(wrong, simpleImport());
    } catch (const std::runtime_error&) {
        refused = true;
    }
    CHECK(refused);
}

void newNeighborhoodIsWrittenAsTheGame() {
    const fs::path root = fs::temp_directory_path() / ("neots2-new-hood-test-" + std::to_string(std::random_device{}()));
    const auto land = ts2::sim::importCity(std::get<city::City>(city::readCity(cityFile(city::kSmallCityCorners, {}, {}, {}))), simpleImport());
    fs::create_directories(root / "N001");
    fs::create_directories(root / "n002");
    fs::create_directories(root / "N004");
    CHECK(ts2::sim::firstFreeNeighborhoodId(root) == "N003");
    CHECK(ts2::sim::firstFreeNeighborhoodId(root / "missing") == "N001");
    CHECK(ts2::sim::firstFreeNeighborhoodNumber(root) == 1);

    ts2::sim::NewNeighborhood made;
    made.id = "N001";
    made.number = 1;
    made.name = "Dry Creek";
    made.description = "Nothing here yet.";
    made.newestPack = 17;
    made.typeAttributes = {{0x100, std::uint16_t{25}}, {0x200, std::uint16_t{20}}};
    made.installedPacks = {1, 2, 3};
    const auto file = ts2::sim::newNeighborhoodPackage(made, land);
    testres::writeFile(root / "N001" / "N001_Neighborhood.package", file);

    CHECK(ts2::sim::firstFreeNeighborhoodNumber(root) == 2);
    CHECK(ts2::sim::typeAttributeCounts({root / "N001" / "N001_Neighborhood.package"}) == made.typeAttributes);
    const auto listed = ts2::content::listNeighborhoods(root);
    CHECK(listed.size() == 1 && listed[0].name == "Dry Creek" && listed[0].description == "Nothing here yet.");

    ts2::dbpf::Package package{std::span<const std::uint8_t>(file)};
    CHECK(package.entries().size() == 11);
    for (const auto& entry : package.entries()) {
        const auto body = package.read(entry);
        if (entry.key.type == ts2::lotrecords::kNeighborhoodInfoType) {
            const auto info = ts2::lotrecords::readNeighborhoodInfo(body);
            CHECK(info && info->id == "N001" && info->value1 == 1 && info->value2 == 1 && info->linked.empty() && info->products == 17);
            CHECK(info && info->value3 == 0 && info->value4 == 17);
        } else if (entry.key.type == ts2::ngbh::kType) {
            const auto record = ts2::ngbh::readRecord(body);
            CHECK(record && record->terrain == "Desert" && record->lots.empty() && record->families.empty() && record->neighbors.empty());
        } else if (entry.key.type == ts2::lotrecords::kShortRecordType) {
            CHECK(ts2::lotrecords::readShortRecord(body) == std::uint16_t{1});
        } else if (entry.key.type == ts2::nhood::kObjectsType) {
            CHECK(ts2::nhood::readObjectsRecord(body).has_value());
        }
    }

    made.type = 3;
    made.pack = 2;
    const auto downtown = ts2::sim::newNeighborhoodPackage(made, land);
    ts2::dbpf::Package second{std::span<const std::uint8_t>(downtown)};
    CHECK(second.entries().size() == 8);
    for (const auto& entry : second.entries()) {
        CHECK(entry.key.type != ts2::lotrecords::kShortRecordType);
        if (entry.key.type == ts2::lotrecords::kNeighborhoodInfoType) {
            const auto info = ts2::lotrecords::readNeighborhoodInfo(second.read(entry));
            CHECK(info && info->id == "N001" && info->value2 == 3 && info->value3 == 1 && info->value4 == 2 && info->linked.empty());
        }
    }
    std::error_code error;
    fs::remove_all(root, error);
}

void templateHouseholdsJoinByType() {
    using ts2::sim::bringsTemplateHousehold;
    constexpr std::uint32_t kUniversity = 2, kDowntown = 3, kSuburb = 4, kVacation = 6;
    constexpr std::int16_t kOrdinary = 1, kDowntownSims = 0x7FFC, kStaff = 0x7FFE, kTownies = 0x7FFF;
    for (const std::uint32_t type : {kDowntown, kVacation}) {
        for (const std::int16_t household : {std::int16_t{0}, kOrdinary, kDowntownSims, kTownies}) {
            CHECK(bringsTemplateHousehold(type, household, 1, 0));
            CHECK(!bringsTemplateHousehold(type, household, 2, 0));
        }
    }
    CHECK(bringsTemplateHousehold(kSuburb, kTownies, 3, 0));
    CHECK(bringsTemplateHousehold(kUniversity, 0, 2, 0));
    CHECK(bringsTemplateHousehold(kUniversity, kOrdinary, 3, 0));
    CHECK(!bringsTemplateHousehold(kUniversity, kDowntownSims, 1, 0));
    CHECK(bringsTemplateHousehold(kUniversity, kTownies, 1, 0));
    CHECK(!bringsTemplateHousehold(kUniversity, kTownies, 2, 0));
    CHECK(bringsTemplateHousehold(kUniversity, kStaff, 1, 49));
    CHECK(!bringsTemplateHousehold(kUniversity, kStaff, 1, 50));
    CHECK(bringsTemplateHousehold(kUniversity, kStaff, 2, 50));
    CHECK(bringsTemplateHousehold(kUniversity, 0, 1, 0, true));
    CHECK(!bringsTemplateHousehold(kUniversity, kOrdinary, 1, 0, true));
    CHECK(bringsTemplateHousehold(kUniversity, kTownies, 1, 0, true));
    CHECK(!bringsTemplateHousehold(kSuburb, kTownies, 1, 0, true));
    CHECK(bringsTemplateHousehold(kDowntown, kDowntownSims, 1, 0, true));
}

} // namespace

std::vector<Test> newNeighborhoodTests() {
    return {
        {"city records are read", cityRecordsAreRead},
        {"only small cities are taken", onlySmallCitiesAreTaken},
        {"a city becomes a neighborhood", cityBecomesANeighborhood},
        {"a new neighborhood is written as the game", newNeighborhoodIsWrittenAsTheGame},
        {"a template's households join by its type", templateHouseholdsJoinByType},
    };
}
