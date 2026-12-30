#include "test_support.hpp"

#include "formats/qfs.hpp"
#include "sim/move_in_rules.hpp"
#include "sim/neighbor_lot_click.hpp"
#include "sim/vacation_days.hpp"
#include "sim/world.hpp"

namespace {

using namespace ts2::sim;
using Refusal = MoveInRefusal;
using Choice = ApartmentChoice;

constexpr HouseholdLimits kLimits{8, 6, 10};
constexpr HouseholdCount kCouple{2, 0, 0, 0}, kCrowd{7, 0, 0, 0}, kPets{0, 2, 0, 0};

MoveInLot lotOf(std::uint8_t type) {
    MoveInLot lot;
    lot.type = type;
    lot.value = 20000;
    return lot;
}

Refusal refusalFor(const MoveInLot& lot, const HouseholdCount& moving = kCouple, std::int64_t funds = 20000) {
    return moveInRefusal(lot, moving, funds, kLimits);
}

MoveInLot building(int apartments, std::vector<std::optional<LivingThere>> tenants) {
    MoveInLot lot = lotOf(8);
    lot.apartments = apartments;
    lot.tenants = std::move(tenants);
    return lot;
}

void householdsMoveInByLotType() {
    CHECK(refusalFor(lotOf(0)) == Refusal::None);
    CHECK(refusalFor(lotOf(0), kCouple, 19999) == Refusal::CannotAfford);
    CHECK(refusalFor(lotOf(0), kPets) == Refusal::NoHumans);
    CHECK(refusalFor(lotOf(1)) == Refusal::Community);
    CHECK(refusalFor(lotOf(2), kCouple, 0) == Refusal::None);
    CHECK(refusalFor(lotOf(2), kPets) == Refusal::NoHumans);
    CHECK(refusalFor(lotOf(3)) == Refusal::GreekHouse);
    CHECK(refusalFor(lotOf(5)) == Refusal::Hotel);
    CHECK(refusalFor(lotOf(7)) == Refusal::Unknown);
    MoveInLot left = lotOf(3);
    left.movedOutOf = true;
    CHECK(refusalFor(left) == Refusal::None);
    CHECK(refusalFor(left, kCouple, 0) == Refusal::CannotAfford);
    MoveInLot unknown = lotOf(0);
    unknown.value.reset();
    CHECK(refusalFor(unknown) == Refusal::Unknown);
    MoveInLot lived = lotOf(0);
    lived.household = LivingThere{kCouple, false};
    CHECK(refusalFor(lived, kCouple, 0) == Refusal::None);
    CHECK(refusalFor(lived, kCrowd) == Refusal::TooMany);
    lived.household->away = true;
    CHECK(refusalFor(lived) == Refusal::Away);
}

void apartmentsAreTakenOrShared() {
    const auto choice = [](const MoveInLot& lot, const HouseholdCount& moving = kCouple) { return apartmentChoice(lot, moving, kLimits); };
    const LivingThere couple{kCouple, false}, crowd{kCrowd, false}, away{kCouple, true};
    CHECK(choice(building(4, {})) == Choice::TakeEmpty);
    CHECK(choice(building(4, {couple})) == Choice::Either);
    CHECK(choice(building(4, {crowd, away, std::nullopt})) == Choice::TakeEmpty);
    CHECK(choice(building(2, {couple, crowd})) == Choice::JoinTenant);
    CHECK(choice(building(2, {crowd, crowd})) == Choice::None);
    CHECK(choice(building(0, {})) == Choice::None);
    CHECK(choice(building(4, {}), kPets) == Choice::NoHumans);
    CHECK(choice(building(4, {couple}), kPets) == Choice::JoinTenant);
    CHECK(refusalFor(building(4, {}), kCouple, 0) == Refusal::None);
    CHECK(refusalFor(building(2, {crowd, crowd})) == Refusal::NoApartment);
    CHECK(refusalFor(building(4, {}), kPets) == Refusal::NoHumans);
}

void apartmentsAreMadeFromTheirBuilding() {
    MoveHood hood;
    auto& home = hood.lots[44];
    home.id = 44;
    home.own.type = 8;
    home.own.flags = 0x1103;
    home.own.name = "Main Street Mobile Homes";
    home.entries = {{151, 7, 0x10, 0}};
    auto& house = hood.lots[9];
    house.own.name = "Main Street Mobile Homes 7";
    auto& old = hood.lots[151];
    old.own.type = 9;
    old.own.name = "Main Street Mobile Homes 7";
    old.value1 = 44;
    std::optional<std::int32_t> replaced;
    CHECK(!addApartment(hood, 9, 160, 5, replaced).empty());
    CHECK(!addApartment(hood, 44, 9, 5, replaced).empty());
    CHECK(hood.newLots.empty() && hood.changedLots.empty());
    CHECK(addApartment(hood, 44, 160, 5, replaced).empty());
    CHECK(!replaced);
    const auto& made = hood.lots.at(160);
    CHECK(made.id == 160 && made.value1 == 44 && made.entries.empty());
    CHECK(made.own.type == 9 && made.own.flags == 0x1133 && made.own.name == "Main Street Mobile Homes 5");
    CHECK(hood.lots.at(44).own.flags == 0x1123);
    ts2::dbpf::PackageImage lot;
    ts2::nhood::LotInfoRecord copied = hood.lots.at(44).own;
    copied.header[0] = 'x';
    lot.resources.push_back(ts2::dbpf::storeResource({ts2::nhood::kLotInfoType, 0xFFFFFFFF, 0, 0}, ts2::nhood::writeLotInfo(copied)));
    describeApartment(lot, made.own);
    const auto& stored = lot.resources[0];
    const auto info = ts2::nhood::readLotInfo(stored.compressed ? ts2::qfs::decompress(stored.bytes) : stored.bytes);
    CHECK(info && info->type == 9 && info->flags == 0x1133 && info->name == made.own.name && info->header[0] == 'x');
    ts2::nhood::LotDescriptionRecord wrong = made;
    wrong.own.type = 8;
    wrong.own.flags = 0x1123;
    const auto corrected = ts2::nhood::parseLotDescription(ts2::nhood::writeLotDescriptionRecord(wrong));
    CHECK(corrected.type == 9 && corrected.flags == 0x1133);
    CHECK(ts2::nhood::parseLotDescription(ts2::nhood::writeLotDescriptionRecord(hood.lots.at(44))).type == 8);
    CHECK(hood.lots.at(44).entries.size() == 2 && hood.lots.at(44).entries[1] == (std::array<std::uint32_t, 4>{160, 5, 0, 0}));
    CHECK(hood.newLots == std::set<std::int32_t>{160} && hood.changedLots == std::set<std::int32_t>{44});
    CHECK(addApartment(hood, 44, 161, 7, replaced).empty());
    CHECK(replaced == 151);
    CHECK(!hood.lots.contains(151) && hood.lots.contains(9));
    CHECK(hood.lots.at(44).entries.size() == 2 && hood.lots.at(44).entries[1][0] == 161);
}

} // namespace

std::vector<Test> moveInRulesTests() {
    return {
        {"households move in by the lot's type", householdsMoveInByLotType},
        {"apartments are taken or shared", apartmentsAreTakenOrShared},
        {"apartments are made from their building", apartmentsAreMadeFromTheirBuilding},
    };
}
