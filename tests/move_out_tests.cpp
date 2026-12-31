#include "test_support.hpp"
#include "test_resources.hpp"

#include "formats/fami.hpp"
#include "formats/lot_description.hpp"
#include "formats/ngbh.hpp"
#include "formats/qfs.hpp"
#include "sim/empty_apartments.hpp"
#include "sim/move_out.hpp"

#include <algorithm>
#include <filesystem>

namespace {

using namespace ts2;

constexpr std::uint32_t kGroup = 0xFFFFFFFF;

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

void putHousehold(dbpf::PackageImage& hood, std::uint32_t id, std::int32_t home, std::int32_t funds) {
    fami::Family family;
    family.lot = family.currentLot = home;
    family.funds = family.funds2 = funds;
    family.members = {101};
    put(hood, fami::kType, id, fami::write(family));
}

void putLot(dbpf::PackageImage& hood, std::int32_t id, std::uint8_t type, std::vector<std::array<std::uint32_t, 4>> tenants = {}, std::int32_t building = 0) {
    nhood::LotDescriptionRecord lot;
    lot.id = id;
    lot.own.type = type;
    lot.own.name = "Lot";
    lot.owner = 11;
    lot.value1 = building;
    lot.entries = std::move(tenants);
    put(hood, nhood::kLotDescriptionType, static_cast<std::uint32_t>(id), nhood::writeLotDescriptionRecord(lot));
}

nhood::LotDescriptionRecord lotOf(const dbpf::PackageImage& hood, std::int32_t id) {
    return nhood::readLotDescriptionRecord(body(hood, nhood::kLotDescriptionType, static_cast<std::uint32_t>(id))).value_or(nhood::LotDescriptionRecord{});
}

xobj::Token token(std::uint32_t guid, std::vector<std::int16_t> properties) {
    xobj::Token out;
    out.guid = guid;
    out.properties = std::move(properties);
    return out;
}

void aHouseIsPaidFor() {
    dbpf::PackageImage hood;
    putHousehold(hood, 3, 7, 1000);
    putLot(hood, 7, 0);
    const sim::MoveOut out{3, 7, 0, 25000, 0};
    CHECK(sim::moveHouseholdOut(hood, out).empty());
    CHECK(sim::emptyHome(hood, out));
    const auto family = fami::parse(body(hood, fami::kType, 3));
    CHECK(family.lot == 0 && family.currentLot == 0 && family.funds == 26000 && family.funds2 == 26000);
    const auto lot = lotOf(hood, 7);
    CHECK(lot.owner == 0 && (lot.own.flags & 8) != 0 && lot.own.type == 0);
    CHECK(!sim::moveHouseholdOut(hood, {4, 7, 0, 0, 0}).empty());
    dbpf::PackageImage elsewhere;
    CHECK(!sim::emptyHome(elsewhere, out));
}

void anEmptyApartmentGoes() {
    dbpf::PackageImage hood;
    putLot(hood, 8, 8, {{9, 3, 0, 0}, {10, 4, 0, 0}});
    putLot(hood, 9, 9);
    putLot(hood, 10, 9);
    putLot(hood, 11, 0);
    ngbh::Record record;
    record.lots.emplace_back(std::int16_t{9}, ngbh::Inventory{});
    record.lots.emplace_back(std::int16_t{10}, ngbh::Inventory{});
    put(hood, ngbh::kType, 1, ngbh::writeRecord(record));
    const auto folder = std::filesystem::temp_directory_path() / "neots2-empty-apartments";
    std::filesystem::create_directories(folder);
    const auto file = folder / "T001_Neighborhood.package";
    testres::writeFile(file, dbpf::writeImage(hood));
    {
        dbpf::Package package{file};
        CHECK((sim::apartments(package) == std::vector<std::int32_t>{9, 10}));
    }
    std::filesystem::remove_all(folder);
    CHECK(sim::removeEmptyApartment(hood, 9).empty());
    const auto building = lotOf(hood, 8);
    CHECK(building.entries.size() == 1 && building.entries[0][0] == 10 && (building.own.flags & 0x20) != 0);
    CHECK(std::ranges::none_of(hood.resources, [](const auto& r) { return r.key.type == nhood::kLotDescriptionType && r.key.instance == 9; }));
    CHECK(ngbh::readRecord(body(hood, ngbh::kType, 1))->lots.size() == 1);
    CHECK(!sim::removeEmptyApartment(hood, 9).empty());
}

void aDormPaysNothing() {
    dbpf::PackageImage hood;
    putHousehold(hood, 3, 7, 1000);
    CHECK(sim::moveHouseholdOut(hood, {3, 7, 2, 25000, 0}).empty());
    CHECK(fami::parse(body(hood, fami::kType, 3)).funds == 1000);
}

void anApartmentGivesItsDepositBack() {
    dbpf::PackageImage hood;
    putHousehold(hood, 3, 9, 1000);
    putLot(hood, 9, 9);
    putLot(hood, 8, 8, {{9, 3, 0, 0}, {10, 4, 0, 0}});
    ngbh::Record record;
    ngbh::Inventory inventory;
    inventory.singular = {token(0x14602CE5, {0, 2, 0, 1, 250})};
    record.lots.emplace_back(std::int16_t{9}, inventory);
    put(hood, ngbh::kType, 1, ngbh::writeRecord(record));
    const sim::MoveOut out{3, 9, 9, 99999, 8};
    CHECK(sim::moveHouseholdOut(hood, out).empty());
    CHECK(sim::emptyHome(hood, out));
    CHECK(fami::parse(body(hood, fami::kType, 3)).funds == 11250);
    const auto building = lotOf(hood, 8);
    CHECK(building.entries.size() == 1 && building.entries[0][0] == 10 && (building.own.flags & 0x20) != 0);

    putHousehold(hood, 5, 12, 1000);
    putLot(hood, 12, 8, {}, 8);
    CHECK(sim::emptyHome(hood, {5, 12, 9, 0, 8}));
    const auto left = lotOf(hood, 12);
    CHECK(left.own.type == 9 && (left.own.flags & 0x10) != 0 && left.own.name == "Lot 5");
}

void aGreekHouseLosesItsMembers() {
    dbpf::PackageImage hood;
    putHousehold(hood, 3, 7, 1000);
    putLot(hood, 7, 3);
    ngbh::Record record;
    ngbh::Inventory inventory;
    inventory.singular = {token(0x0EAA2454, {7}), token(0x0EAA2454, {6}), token(0x2EAA244C, {7}), token(0x2EAA244C, {}), token(0x12345678, {7})};
    record.neighbors.emplace_back(std::int16_t{11}, inventory);
    put(hood, ngbh::kType, 1, ngbh::writeRecord(record));
    const sim::MoveOut out{3, 7, 3, 25000, 0};
    CHECK(sim::moveHouseholdOut(hood, out).empty());
    CHECK(sim::emptyHome(hood, out));
    CHECK(fami::parse(body(hood, fami::kType, 3)).funds == 1000);
    CHECK(lotOf(hood, 7).own.type == 0);
    const auto after = ngbh::readRecord(body(hood, ngbh::kType, 1));
    CHECK(after && after->neighbors.size() == 1 && after->neighbors[0].second.singular.size() == 3);
}

} // namespace

std::vector<Test> moveOutTests() {
    return {{"a moved-out household is paid for its house", aHouseIsPaidFor},
            {"a dorm pays nothing", aDormPaysNothing},
            {"an apartment gives its deposit back", anApartmentGivesItsDepositBack},
            {"an empty apartment goes", anEmptyApartmentGoes},
            {"a Greek house loses its members", aGreekHouseLosesItsMembers}};
}
