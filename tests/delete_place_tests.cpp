#include "test_support.hpp"
#include "test_resources.hpp"

#include "content/user_props.hpp"
#include "formats/business.hpp"
#include "formats/fami.hpp"
#include "formats/lot_description.hpp"
#include "formats/neighborhood_id.hpp"
#include "formats/ngbh.hpp"
#include "formats/qfs.hpp"
#include "formats/sdsc.hpp"
#include "paths/save_folders.hpp"
#include "sim/clear_place.hpp"
#include "sim/delete_place.hpp"
#include "sim/lot_value.hpp"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace {

using namespace ts2;
namespace fs = std::filesystem;

constexpr std::uint32_t kGroup = 0xFFFFFFFF;
constexpr std::int32_t kPlace = 2;
constexpr std::uint32_t kGrave = 0xCF6FF511, kDeposit = 0x14602CE5, kMembership = 0x0EAA2454;

void put(dbpf::PackageImage& hood, std::uint32_t type, std::uint32_t instance, const std::vector<std::uint8_t>& body) {
    hood.resources.push_back(dbpf::storeResource({type, kGroup, instance, 0}, body));
    hood.dataOrder.push_back(hood.resources.size() - 1);
}

std::vector<std::uint8_t> body(const dbpf::PackageImage& hood, std::uint32_t type, std::uint32_t instance) {
    for (const auto& r : hood.resources) {
        if (r.key.type == type && r.key.instance == instance) {
            return r.compressed ? qfs::decompress(r.bytes) : r.bytes;
        }
    }
    CHECK(false);
    return {};
}

void putIdentity(dbpf::PackageImage& hood, std::int32_t id, std::int32_t type) {
    testres::Bytes bytes;
    bytes.u32(4);
    bytes.u32(4);
    for (const char c : std::string_view("T001")) {
        bytes.u8(static_cast<std::uint8_t>(c));
    }
    bytes.u32(static_cast<std::uint32_t>(id));
    bytes.u32(static_cast<std::uint32_t>(type));
    put(hood, nhoodid::kType, 1, bytes.out);
}

void putHousehold(dbpf::PackageImage& hood, std::uint32_t id, std::int32_t home, std::int32_t away = 0, std::int32_t vacation = 0) {
    fami::Family family;
    family.lot = home;
    family.currentLot = away != 0 ? away : home;
    family.vacationLot = vacation;
    family.funds = family.funds2 = 1000;
    family.members = {100 + id};
    put(hood, fami::kType, id, fami::write(family));
}

fami::Family household(const dbpf::PackageImage& hood, std::uint32_t id) {
    return fami::parse(body(hood, fami::kType, id));
}

void putSim(dbpf::PackageImage& hood, std::int16_t id, std::int16_t family) {
    sdsc::Record sim;
    sim.neighborId = id;
    sim.guid = 100u + static_cast<std::uint32_t>(family);
    sim.personData[0x3D] = family;
    put(hood, sdsc::kType, static_cast<std::uint32_t>(id), sdsc::writeRecord(sim));
}

void putLot(dbpf::PackageImage& hood, std::int32_t id, std::uint8_t type, std::int32_t owner = 0) {
    nhood::LotDescriptionRecord lot;
    lot.id = id;
    lot.own.type = type;
    lot.own.width = 3;
    lot.own.depth = 4;
    lot.own.name = "Lot";
    lot.owner = owner;
    put(hood, nhood::kLotDescriptionType, static_cast<std::uint32_t>(id), nhood::writeLotDescriptionRecord(lot));
}

xobj::Token token(std::uint32_t guid, std::vector<std::int16_t> properties) {
    xobj::Token out;
    out.guid = guid;
    out.properties = std::move(properties);
    return out;
}

struct Place {
    dbpf::PackageImage main, place;
    content::Neighborhood hood;
    std::int32_t value = 10000;

    explicit Place(std::int32_t type, const ngbh::Record& mainRecord = {}, const ngbh::Record& placeRecord = {}) {
        putIdentity(main, 1, 1);
        put(main, ngbh::kType, 1, ngbh::writeRecord(mainRecord));
        putIdentity(place, kPlace, type);
        put(place, ngbh::kType, 1, ngbh::writeRecord(placeRecord));
    }

    void lot(std::int32_t id, std::uint8_t type, std::int32_t owner = 0) {
        putLot(place, id, type, owner);
        hood.lotIds.insert(id);
        hood.lotTypes[id] = type;
        hood.lotNeighborhoods[id] = kPlace;
    }

    sim::ClearedPlace clear() {
        const sim::PlaceLotReader reader{[&](const nhood::LotDescriptionRecord&) { return value; },
                                         [](std::int32_t) { return std::optional<content::Lot>{}; }};
        return sim::clearPlace(main, place, hood, nullptr, reader);
    }
};

void householdsOfADeletedPlaceArePaid() {
    Place p(4);
    p.lot(20, 0);
    p.lot(21, 0);
    putHousehold(p.main, 3, 20);
    putHousehold(p.main, 4, 5);
    putHousehold(p.main, 6, 21, 5);
    const auto cleared = p.clear();
    CHECK(cleared.problem.empty() && cleared.households == 2 && cleared.lots == (std::vector<std::int32_t>{20, 21}));
    const auto moved = household(p.main, 3);
    CHECK(moved.lot == 0 && moved.currentLot == 0 && moved.funds == 11000 && moved.funds2 == 11000);
    CHECK(household(p.main, 4).lot == 5 && household(p.main, 4).funds == 1000);
    CHECK(household(p.main, 6).lot == 0 && household(p.main, 6).currentLot == 0);
}

void anUnreadableBusinessPaysNothing() {
    Place p(4);
    p.lot(20, 0);
    p.lot(21, 1, 11);
    put(p.place, business::kType, 20, {1, 2, 3});
    put(p.place, business::kType, 21, {1, 2, 3});
    putHousehold(p.main, 3, 20);
    putHousehold(p.main, 4, 5);
    putSim(p.main, 11, 4);
    CHECK(p.clear().problem.empty());
    CHECK(household(p.main, 3).lot == 0 && household(p.main, 3).funds == 1000);
    CHECK(household(p.main, 4).funds == 1000);
}

void aDeletedCollegePaysItsPart() {
    ngbh::Record record;
    ngbh::Inventory inventory;
    inventory.singular = {token(kMembership, {22}), token(kMembership, {9})};
    record.neighbors.emplace_back(std::int16_t{11}, inventory);
    Place p(2, record);
    p.lot(20, 0);
    p.lot(21, 2);
    p.lot(22, 3);
    putHousehold(p.main, 3, 20);
    putHousehold(p.main, 4, 21);
    putHousehold(p.main, 5, 22);
    CHECK(p.clear().problem.empty());
    CHECK(household(p.main, 3).funds == 3500);
    CHECK(household(p.main, 4).lot == 0 && household(p.main, 4).funds == 1000);
    CHECK(household(p.main, 5).lot == 0 && household(p.main, 5).funds == 1000);
    const auto after = ngbh::readRecord(body(p.main, ngbh::kType, 1));
    CHECK(after && after->neighbors.size() == 1 && after->neighbors[0].second.singular.size() == 1);
}

void aDeletedPlaceGivesDepositsBack() {
    ngbh::Record record;
    ngbh::Inventory inventory;
    inventory.singular = {token(kDeposit, {0, 2, 0, 1, 250})};
    record.lots.emplace_back(std::int16_t{21}, inventory);
    for (const bool readable : {true, false}) {
        Place p(4, {}, record);
        p.lot(20, 8);
        p.lot(21, 9);
        if (!readable) {
            put(p.place, business::kType, 21, {1, 2, 3});
        }
        putHousehold(p.main, 3, 21);
        CHECK(p.clear().problem.empty());
        CHECK(household(p.main, 3).lot == 0 && household(p.main, 3).funds == (readable ? 11250 : 1000));
    }
}

void ownersOfADeletedPlaceArePaid() {
    for (const std::int32_t type : {4, 6}) {
        Place p(type);
        p.lot(20, 1, 11);
        p.lot(21, 0, 12);
        putHousehold(p.main, 3, 5);
        putHousehold(p.main, 4, 6);
        putSim(p.main, 11, 3);
        putSim(p.main, 12, 4);
        CHECK(p.clear().problem.empty());
        CHECK(household(p.main, 3).funds == 11000 && household(p.main, 3).lot == 5);
        CHECK(household(p.main, 4).funds == (type == 6 ? 11000 : 1000));
    }
}

void gravesLeaveADeletedPlace() {
    ngbh::Record record;
    record.global.singular = {token(kGrave, {20, 31, 3, 1, kPlace, 12, 13, 0, 2}), token(kGrave, {5, 32, 3, 1, 1, 12, 13, 0, 2})};
    Place p(4, record);
    p.lot(20, 0);
    p.lot(21, 1);
    const auto cleared = p.clear();
    CHECK(cleared.problem.empty() && cleared.graves == 1);
    const auto after = ngbh::readRecord(body(p.main, ngbh::kType, 1));
    CHECK(after && after->global.singular.size() == 2);
    CHECK(after->global.singular[0].properties[0] == -1 && after->global.singular[0].properties[4] == -1);
    CHECK(after->global.singular[1].properties[0] == 5 && after->global.singular[1].properties[4] == 1);
}

void aHouseholdAwayKeepsItsPlace() {
    for (const bool vacation : {false, true}) {
        Place p(5);
        p.lot(20, 5);
        p.lot(21, 0);
        putHousehold(p.main, 3, 21);
        putHousehold(p.main, 4, 5, vacation ? 0 : 20, vacation ? 20 : 0);
        p.hood.familyNames[4] = "Goth";
        const auto before = dbpf::writeImage(p.main);
        const auto cleared = p.clear();
        CHECK(cleared.problem.find("Goth") != std::string::npos);
        CHECK(dbpf::writeImage(p.main) == before);
    }
}

void onlyAnAddedPlaceIsCleared() {
    Place primary(1);
    primary.lot(20, 0);
    CHECK(!primary.clear().problem.empty());
    Place shared(4);
    shared.lot(20, 0);
    putLot(shared.main, 20, 0);
    CHECK(!shared.clear().problem.empty());
    Place unnumbered(4);
    unnumbered.lot(40000, 0);
    CHECK(!unnumbered.clear().problem.empty());
}

struct Saves {
    fs::path root = fs::temp_directory_path() / ("neots2-delete-place-" + std::to_string(std::random_device{}()));
    fs::path user = root / "saves";
    fs::path folder = user / "Neighborhoods" / "T001";
    fs::path main = folder / "T001_Neighborhood.package";
    fs::path place = folder / "T001_Suburb001.package";
    fs::path college = folder / "T001_University001.package";

    Saves() {
        fs::create_directories(folder / "Lots");
        fs::create_directories(user / "Config");
        Place shops(4), school(2);
        putHousehold(shops.main, 3, 20);
        putSim(shops.main, 11, 3);
        putLot(shops.main, 5, 0);
        shops.lot(20, 0);
        shops.lot(21, 1);
        school.lot(30, 2);
        testres::writeFile(main, dbpf::writeImage(shops.main));
        testres::writeFile(place, dbpf::writeImage(shops.place));
        testres::writeFile(college, dbpf::writeImage(school.place));
        for (const int lot : {5, 20, 30, 200}) {
            dbpf::PackageImage saved;
            put(saved, 0x584F424A, 1, std::vector<std::uint8_t>(40, 1));
            testres::writeFile(lotFile(lot), dbpf::writeImage(saved));
        }
        for (const char* name : {"T001_Suburb001.png", "T001_Suburb001.reia", "T001_University001.png"}) {
            std::ofstream(folder / name) << "picture";
        }
        std::string xml = "<cGZPropertySetString>\r\n</cGZPropertySetString>\r\n";
        for (const char* name : {"T001_Suburb001", "T001_University001"}) {
            CHECK(content::addToStringSet(xml, "visitedNeighborhoods", name));
        }
        std::ofstream(user / "Config" / "userProps.xml", std::ios::binary) << xml;
    }
    ~Saves() {
        std::error_code error;
        fs::remove_all(root, error);
    }

    fs::path lotFile(int lot) const { return folder / "Lots" / ("T001_Lot" + std::to_string(lot) + ".package"); }
    static std::string bytes(const fs::path& file) {
        std::ifstream in(file, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }
    std::string remove(const fs::path& package) const {
        const paths::SaveFolderLock lock(user);
        return sim::deletePlace(lock, package, nullptr);
    }
    bool whole() const { return fs::exists(place) && fs::exists(lotFile(20)) && fs::exists(folder / "T001_Suburb001.png"); }
};

void onlyThePlacesFilesGo() {
    const Saves s;
    CHECK(s.remove(s.place).empty());
    CHECK(!fs::exists(s.place) && !fs::exists(s.lotFile(20)));
    CHECK(!fs::exists(s.folder / "T001_Suburb001.png") && !fs::exists(s.folder / "T001_Suburb001.reia"));
    CHECK(fs::exists(s.main) && fs::exists(s.college) && fs::exists(s.folder / "T001_University001.png"));
    CHECK(fs::exists(s.lotFile(5)) && fs::exists(s.lotFile(30)) && fs::exists(s.lotFile(200)));
    CHECK(content::readUserStringSet(s.user, "visitedNeighborhoods") == std::vector<std::string>{"T001_University001"});
    const auto hood = content::loadNeighborhood(s.main);
    CHECK(hood.families.size() == 1 && hood.families.at(3).lot == 0);
    CHECK(hood.families.at(3).funds == 1000 + sim::landValue(3, 4, 0));
    CHECK(!hood.lotNeighborhoods.contains(20) && hood.lotNeighborhoods.contains(30));
}

void otherPackagesAreNotDeletedAsPlaces() {
    const Saves s;
    const std::string before = Saves::bytes(s.main);
    const fs::path outside = s.root / "T001" / "T001_Suburb001.package", foreign = s.folder / "T002_Suburb001.package";
    fs::create_directories(outside.parent_path());
    fs::copy_file(s.place, outside);
    fs::copy_file(s.place, foreign);
    for (const fs::path& package : {s.main, s.lotFile(20), outside, foreign, s.folder, s.folder / "T001_Suburb009.package"}) {
        CHECK(!s.remove(package).empty());
    }
    CHECK(s.whole() && fs::exists(outside) && fs::exists(foreign) && Saves::bytes(s.main) == before);
}

void aPlaceSharingALotStays() {
    const Saves s;
    const std::string before = Saves::bytes(s.main);
    fs::copy_file(s.place, s.folder / "T001_Suburb002.package");
    CHECK(!s.remove(s.place).empty());
    CHECK(s.whole() && Saves::bytes(s.main) == before);
}

void aFailedDeletionChangesNothing() {
    const Saves s;
    const std::string before = Saves::bytes(s.main);
    std::ofstream(s.lotFile(21), std::ios::binary) << "not a package";
    CHECK(!s.remove(s.place).empty());
    CHECK(s.whole() && Saves::bytes(s.main) == before);
    CHECK(content::readUserStringSet(s.user, "visitedNeighborhoods").size() == 2);
}

} // namespace

std::vector<Test> deletePlaceTests() {
    return {{"households of a deleted place are paid", householdsOfADeletedPlaceArePaid},
            {"a deleted place's unreadable business pays nothing", anUnreadableBusinessPaysNothing},
            {"a deleted college pays its part", aDeletedCollegePaysItsPart},
            {"a deleted place gives deposits back", aDeletedPlaceGivesDepositsBack},
            {"owners of a deleted place's lots are paid", ownersOfADeletedPlaceArePaid},
            {"graves leave a deleted place", gravesLeaveADeletedPlace},
            {"a place with a household away there stays", aHouseholdAwayKeepsItsPlace},
            {"only an added place is cleared", onlyAnAddedPlaceIsCleared},
            {"only a deleted place's files go", onlyThePlacesFilesGo},
            {"other packages are not deleted as places", otherPackagesAreNotDeletedAsPlaces},
            {"a place sharing a lot stays", aPlaceSharingALotStays},
            {"a failed deletion of a place changes nothing", aFailedDeletionChangesNothing}};
}
