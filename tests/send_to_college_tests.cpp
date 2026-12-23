#include "test_support.hpp"

#include "formats/fami.hpp"
#include "formats/lot_description.hpp"
#include "formats/qfs.hpp"
#include "formats/sdsc.hpp"
#include "sim/send_to_college.hpp"

namespace {

using namespace ts2;

constexpr std::uint32_t kGroup = 0xFFFFFFFF;

void put(dbpf::PackageImage& hood, std::uint32_t type, std::uint32_t instance, const std::vector<std::uint8_t>& body) {
    hood.resources.push_back(dbpf::storeResource({type, kGroup, instance, 0}, body));
    hood.dataOrder.push_back(hood.resources.size() - 1);
}

void putSim(dbpf::PackageImage& hood, std::int16_t id, std::uint32_t guid, std::int16_t family) {
    sdsc::Record sim;
    sim.neighborId = id;
    sim.guid = guid;
    sim.personData[0x3D] = family;
    sim.personData[0x43] = 5;
    put(hood, sdsc::kType, static_cast<std::uint16_t>(id), sdsc::writeRecord(sim));
}

void putFamily(dbpf::PackageImage& hood, std::uint32_t id, std::int32_t lot, std::vector<std::uint32_t> members) {
    fami::Family family;
    family.lot = family.currentLot = lot;
    family.members = std::move(members);
    put(hood, fami::kType, id, fami::write(family));
}

const dbpf::StoredResource* stored(const dbpf::PackageImage& hood, std::uint32_t type, std::uint32_t instance) {
    for (const auto& r : hood.resources) {
        if (r.key.type == type && r.key.instance == instance) {
            return &r;
        }
    }
    return nullptr;
}

std::vector<std::uint8_t> body(const dbpf::PackageImage& hood, std::uint32_t type, std::uint32_t instance) {
    const auto* r = stored(hood, type, instance);
    CHECK(r != nullptr);
    return r == nullptr ? std::vector<std::uint8_t>{} : r->compressed ? qfs::decompress(r->bytes) : r->bytes;
}

void teensWhoCanGo() {
    content::Neighborhood hood;
    hood.record.emplace();
    const auto add = [&](std::int16_t id, std::int16_t family, std::int16_t grade, std::int16_t age = 16) -> std::vector<std::int16_t>& {
        auto& sim = hood.neighbors[id];
        sim.guid = 0x1000u + static_cast<std::uint32_t>(id);
        sim.personData.assign(231, 0);
        sim.personData[0x38] = grade;
        sim.personData[0x3A] = age;
        sim.personData[0x3D] = family;
        return sim.personData;
    };
    hood.families[1].lot = hood.families[1].currentLot = 7;
    hood.families[2].lot = 8;
    hood.families[2].currentLot = 9;
    hood.families[3].value8 = 2;
    hood.families[32767].members = {1};
    hood.lotOwners = {{7, 5}};
    add(1, 1, 2);
    add(2, 1, 1);
    add(3, 1, 9, 32);
    add(4, 2, 9);
    add(5, 1, 9);
    add(6, 3, 9);
    add(7, 32767, 0);
    add(8, 1, 9)[0x44] = 1;
    add(9, 1, 9)[0xA5] = 1;
    add(10, 1, 9);
    xobj::Token won;
    won.guid = 0x4ECDB7A1;
    won.properties = {750, 1000};
    auto hidden = won;
    hidden.flags = 1;
    hood.record->neighbors[1].singular = {won, hidden, won};
    const auto sims = sim::collegeBound(hood, nullptr, [](std::uint32_t guid) { return guid != 0x100A; });
    CHECK(sims.size() == 2);
    if (sims.size() == 2) {
        CHECK(sims[0].neighbor == 1 && sims[0].household && sims[0].brings == 2000 + 3500);
        CHECK(sims[1].neighbor == 7 && !sims[1].household && sims[1].brings == 2000);
    }
    fcns::Tunings tunings;
    tunings.values = {{"money per sim for college households", 500}, {"minimum grade for college admission", 3}};
    const auto strict = sim::collegeBound(hood, &tunings, [](std::uint32_t) { return true; });
    CHECK(strict.size() == 2 && strict[0].neighbor == 7 && strict[0].brings == 500 && strict[1].neighbor == 10);
}

void sentSimsMakeAHousehold() {
    dbpf::PackageImage hood;
    putFamily(hood, 1, 7, {101, 102});
    putFamily(hood, 2, 8, {103});
    putSim(hood, 11, 101, 1);
    putSim(hood, 12, 102, 1);
    putSim(hood, 13, 103, 2);
    nhood::LotDescriptionRecord home;
    home.id = 8;
    home.owner = 13;
    put(hood, nhood::kLotDescriptionType, 8, nhood::writeLotDescriptionRecord(home));
    const std::vector<sim::CollegeBound> sims{{12, 102, true, 500}, {13, 103, true, 1250}};
    const sim::SentToCollege sent = sim::sendToCollege(hood, "Newbie", sims, 77);
    CHECK(sent.household == 3 && sent.left == std::set<std::uint32_t>({1, 2}) && sent.emptyHomes.empty());
    const auto made = fami::parse(body(hood, fami::kType, 3));
    CHECK(made.value8 == 2 && made.funds == 1750 && made.funds2 == 1750 && made.id7 == 77 && made.lot == 0);
    CHECK(made.members == std::vector<std::uint32_t>({102, 103}));
    CHECK(fami::parse(body(hood, fami::kType, 1)).members == std::vector<std::uint32_t>({101}));
    CHECK(stored(hood, fami::kType, 2) == nullptr);
    const auto moved = sdsc::readRecord(body(hood, sdsc::kType, 13));
    CHECK(moved && moved->personData[0x3D] == 3 && moved->personData[0x43] == 0);
    const auto left = nhood::readLotDescriptionRecord(body(hood, nhood::kLotDescriptionType, 8));
    CHECK(left && left->owner == 0 && (left->own.flags & 8) != 0);
}

void aHomeElsewhereIsNamed() {
    dbpf::PackageImage hood;
    putFamily(hood, 1, 70, {101});
    putSim(hood, 11, 101, 1);
    const std::vector<sim::CollegeBound> sims{{11, 101, true, 500}};
    CHECK(sim::sendToCollege(hood, "Newbie", sims, 1).emptyHomes == std::set<std::int32_t>({70}));
    dbpf::PackageImage none;
    bool refused = false;
    try {
        sim::sendToCollege(none, "Newbie", sims, 1);
    } catch (const std::runtime_error&) {
        refused = true;
    }
    CHECK(refused);
}

} // namespace

std::vector<Test> sendToCollegeTests() {
    return {{"teens who can go to college", teensWhoCanGo},
            {"sims sent to college make a household", sentSimsMakeAHousehold},
            {"a home left empty elsewhere is named", aHomeElsewhereIsNamed}};
}
