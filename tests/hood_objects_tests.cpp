#include "test_support.hpp"
#include "test_resources.hpp"

#include "formats/dbpf_writer.hpp"
#include "formats/ngbh.hpp"
#include "formats/qfs.hpp"
#include "sim/hood_objects.hpp"
#include "sim/lua_runtime.hpp"

#include <filesystem>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <vector>

namespace {

namespace dbpf = ts2::dbpf;
namespace fami = ts2::fami;
namespace ngbh = ts2::ngbh;
namespace objd = ts2::objd;
namespace objf = ts2::objf;
namespace sdsc = ts2::sdsc;
namespace sim = ts2::sim;
namespace xobj = ts2::xobj;

constexpr std::uint32_t kPackageGroup = 0xFFFFFFFF, kSimGuids = 0x0D000000;
constexpr std::uint32_t kHobbyToken = 0x33F6E0FB, kBadgesToken = 0xF0A9D3DD, kBestFriendsToken = 0x1438C1DF;
constexpr std::uint32_t kHobbySeeder = 0x13F6D543, kBadgeSeeder = 0xF0AB567B, kBusinessLots = 0x70B48390;
constexpr std::size_t kSpecies = 0xBA, kFavoriteHobby = 0xD7;

void put(dbpf::PackageImage& hood, std::uint32_t type, std::uint32_t instance, const std::vector<std::uint8_t>& body) {
    hood.resources.push_back(dbpf::storeResource({type, kPackageGroup, instance, 0}, body));
    hood.dataOrder.push_back(hood.resources.size() - 1);
}

void putSim(dbpf::PackageImage& hood, std::int16_t id, std::int16_t species = 0) {
    sdsc::Record record;
    record.neighborId = id;
    record.guid = kSimGuids + static_cast<std::uint32_t>(id);
    record.personData[kSpecies] = species;
    put(hood, sdsc::kType, static_cast<std::uint32_t>(id), sdsc::writeRecord(record));
}

ngbh::Inventory holding(std::uint32_t guid) {
    ngbh::Inventory out;
    out.version = ngbh::kInventoryVersion;
    xobj::Token token;
    token.guid = guid;
    out.singular = {token};
    return out;
}

dbpf::PackageImage smallHood() {
    dbpf::PackageImage hood;
    putSim(hood, 8);
    putSim(hood, 9);
    putSim(hood, 10, 1);
    putSim(hood, 11);
    fami::Family family;
    family.members = {kSimGuids + 8, kSimGuids + 9, kSimGuids + 10};
    put(hood, fami::kType, 3, fami::write(family));
    ngbh::Record record;
    record.neighbors.emplace_back(std::int16_t{9}, holding(kHobbyToken));
    put(hood, ngbh::kType, 1, ngbh::writeRecord(record));
    return hood;
}

std::vector<std::uint8_t> bodyOf(const dbpf::PackageImage& hood, std::uint32_t type, std::uint32_t instance) {
    for (const auto& r : hood.resources) {
        if (r.key.type == type && r.key.instance == instance) {
            return r.compressed ? ts2::qfs::decompress(r.bytes) : r.bytes;
        }
    }
    CHECK(false);
    return {};
}

sim::HoodObjectsDue dueIn(const dbpf::PackageImage& hood) {
    const auto folder = std::filesystem::temp_directory_path() / ("neots2-hood-objects-" + std::to_string(std::random_device{}()));
    const auto file = folder / "T001_Neighborhood.package";
    testres::writeFile(file, dbpf::writeImage(hood));
    sim::HoodObjectsDue due;
    {
        dbpf::Package package{file};
        due = sim::hoodObjectsDue(package);
    }
    std::filesystem::remove(file);
    std::filesystem::remove(folder);
    return due;
}

void onlySimsInAFamilyWaitForAHobby() {
    const sim::HoodObjectsDue due = dueIn(smallHood());
    CHECK(due.any() && due.badges && due.bestFriends && due.withoutHobby == std::set<std::int16_t>{8});
    CHECK(due.within(due) && !due.within({}) && sim::HoodObjectsDue{}.within(due));

    dbpf::PackageImage done;
    putSim(done, 11);
    ngbh::Record record;
    record.global = holding(kBadgesToken);
    record.global.singular.push_back(holding(kBestFriendsToken).singular.front());
    put(done, ngbh::kType, 1, ngbh::writeRecord(record));
    CHECK(!dueIn(done).any());

    dbpf::PackageImage broken;
    put(broken, ngbh::kType, 1, {1, 2, 3});
    CHECK(!dueIn(broken).any());
}

objd::ObjectDefinition viewType(std::uint32_t guid) {
    constexpr std::uint16_t kGlobalType = 7, kNeighborhoodView = 2;
    objd::ObjectDefinition out = typed(guid, kGlobalType);
    out.fields[0x2A] = kNeighborhoodView;
    return out;
}

struct View {
    MemoryCodeSource code;
    sim::World world;

    explicit View(const dbpf::PackageImage& hood) {
        constexpr std::uint32_t kScriptGroup = 0x7F000101, kBrokenGroup = 0x7F000102, kBusinessGroup = 0x7F000103;
        constexpr std::uint16_t kInit = 0x1000;
        code.addStrings(sim::kGlobalGroup, 0x130, {"Hobbies"});
        Instruction script = primitiveCall(0x007E, T, F);
        script.operands[0] = 0x30;
        script.operands[1] = 0x01;
        script.operands[2] = 1;
        script.operands[4] = 0x01;
        code.add(kScriptGroup, kInit, bhav({script}));
        code.add(kBusinessGroup, kInit, bhav({script}));
        code.add(kBrokenGroup, kInit, bhav({primitiveCall(0x00FE, T, F)}));
        code.addObjectType(kScriptGroup, viewType(kHobbySeeder));
        code.addObjectType(kBusinessGroup, viewType(kBusinessLots));
        code.addObjectType(kBrokenGroup, viewType(kBadgeSeeder));
        for (const std::uint32_t group : {kScriptGroup, kBrokenGroup, kBusinessGroup}) {
            code.addFunctions(group, {objf::Function{0, kInit}});
        }
        code.definitionGuids = {kBusinessLots, kBadgeSeeder, kHobbySeeder, kHobbySeeder};

        auto runtime = std::make_shared<sim::LuaRuntime>();
        runtime->load({}, {compileScript("Hobbies", R"(
            local inventory = Inventory.new(Inventory.kTypeNeighbor, 8)
            Inventory.new(Inventory.kTypeNeighbor, 9):findToken(871817467)
            if inventory:findToken(871817467) == nil then
                inventory:addToken(871817467)
                CachedNeighbor.new(8):setPersonData(215, 204)
            end
        )")});
        CHECK(runtime->problems.empty());
        world.setScripts(runtime);
        auto saved = std::make_shared<sim::SavedNeighborhood>();
        saved->neighborIds = {8, 9, 10, 11};
        for (const std::int16_t id : saved->neighborIds) {
            saved->neighbors[id].guid = kSimGuids + static_cast<std::uint32_t>(id);
            saved->neighbors[id].personData.assign(sdsc::kWrittenPersonDataCount, 0);
        }
        saved->record = std::make_shared<const ngbh::Neighborhood>(ngbh::parse(bodyOf(hood, ngbh::kType, 1)));
        world.setNeighborhood(saved);
    }
};

void aStoppedObjectLetsTheOthersRun() {
    dbpf::PackageImage hood = smallHood();
    View view(hood);
    Vm vm(view.code, {}, &view.world);
    const sim::HoodObjectsRun run = sim::runHoodObjects(view.world, view.code, vm);
    CHECK(run.objects == 2 && run.problems.size() == 1 && run.favoriteHobbies == 1 && run.badges == 0 && run.bestFriends == 0);
    CHECK(sim::writeHoodObjects(hood, view.world) == 2);
    const auto description = sdsc::readRecord(bodyOf(hood, sdsc::kType, 8));
    CHECK(description && description->personData[kFavoriteHobby] == 204);
    const auto record = ngbh::readRecord(bodyOf(hood, ngbh::kType, 1));
    CHECK(record && record->neighbors.size() == 2 && record->neighbors.front().first == 8 &&
          record->neighbors.front().second.singular.size() == 1 && record->neighbors.front().second.singular.front().guid == kHobbyToken);
    CHECK(dueIn(hood).withoutHobby.empty());
}

void aSecondRunChangesNothing() {
    dbpf::PackageImage hood = smallHood();
    {
        View view(hood);
        Vm vm(view.code, {}, &view.world);
        sim::runHoodObjects(view.world, view.code, vm);
        CHECK(sim::writeHoodObjects(hood, view.world) > 0);
    }
    const std::vector<std::uint8_t> before = dbpf::writeImage(hood);
    View view(hood);
    Vm vm(view.code, {}, &view.world);
    const sim::HoodObjectsRun run = sim::runHoodObjects(view.world, view.code, vm);
    CHECK(run.favoriteHobbies == 0 && sim::writeHoodObjects(hood, view.world) == 0 && dbpf::writeImage(hood) == before);
}

void aBrokenDescriptionKeepsTheTokenAway() {
    dbpf::PackageImage hood = smallHood();
    for (auto& r : hood.resources) {
        if (r.key.type == sdsc::kType && r.key.instance == 8) {
            r = dbpf::storeResource(r.key, std::vector<std::uint8_t>{1, 2, 3});
        }
    }
    const std::vector<std::uint8_t> before = dbpf::writeImage(hood);
    View view(hood);
    Vm vm(view.code, {}, &view.world);
    sim::runHoodObjects(view.world, view.code, vm);
    CHECK(sim::writeHoodObjects(hood, view.world) == 0 && dbpf::writeImage(hood) == before);
}

} // namespace

std::vector<Test> hoodObjectsTests() {
    return {{"only Sims in a family wait for a favorite hobby", onlySimsInAFamilyWaitForAHobby},
            {"a neighborhood object that stops lets the others run", aStoppedObjectLetsTheOthersRun},
            {"neighborhood objects change nothing a second time", aSecondRunChangesNothing},
            {"a broken Sim description gets no hobby token", aBrokenDescriptionKeepsTheTokenAway}};
}
