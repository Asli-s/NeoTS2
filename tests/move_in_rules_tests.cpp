#include "test_support.hpp"

#include "formats/qfs.hpp"
#include "sim/empty_lot.hpp"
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

NeighborLotClick visitor(std::uint8_t type) {
    NeighborLotClick click;
    click.lotType = type;
    click.atOwnLot = click.oldEnough = click.lotChanges = click.hasTaxi = true;
    return click;
}

bool shows(const NeighborLotClick& click, NeighborLotBox::Text text, NeighborLotBox::Buttons buttons) {
    const auto box = neighborLotBox(click);
    return box.text == text && box.buttons == buttons;
}

void clicksOnNeighborsLotsAskByLot() {
    using Text = NeighborLotBox::Text;
    using Buttons = NeighborLotBox::Buttons;
    auto shop = visitor(1);
    CHECK(shows(shop, Text::TravelToCommunity, Buttons::DriveWalkCancel) && neighborLotBox(shop).visits);
    shop.flies = true;
    CHECK(shows(shop, Text::TravelToCommunity, Buttons::DriveFlyCancel));
    shop.atOwnLot = false;
    CHECK(shows(shop, Text::VisitCommunity, Buttons::YesNo));
    shop.vacationPlace = true;
    CHECK(shows(shop, Text::NeedsLodging, Buttons::Ok) && !neighborLotBox(shop).visits);
    shop.hasLodging = true;
    CHECK(shows(shop, Text::VisitCommunity, Buttons::YesNo));
    shop.visited = true;
    CHECK(shows(shop, Text::Community, Buttons::Ok));
    auto alone = visitor(1);
    alone.oldEnough = false;
    CHECK(shows(alone, Text::NeedsOlderSim, Buttons::Ok));
    alone.lotChanges = false;
    CHECK(shows(alone, Text::Community, Buttons::Ok));
    auto untold = visitor(1);
    untold.hasTaxi = false;
    CHECK(shows(untold, Text::Community, Buttons::Ok));

    CHECK(shows(visitor(0), Text::Empty, Buttons::Ok) && shows(visitor(8), Text::ApartmentBuilding, Buttons::Ok));
    auto house = visitor(0);
    house.household = 3u;
    CHECK(shows(house, Text::Household, Buttons::Ok) && neighborLotBox(house).namesHousehold());
    house.householdsOwn = true;
    CHECK(shows(house, Text::PlayHousehold, Buttons::YesNo) && !neighborLotBox(house).visits);
    house.onTrip = true;
    CHECK(shows(house, Text::PlayHousehold, Buttons::YesNo));
    house.atOwnLot = false;
    CHECK(shows(house, Text::Household, Buttons::Ok));

    auto hotel = visitor(5);
    hotel.vacationPlace = true;
    hotel.atOwnLot = false;
    CHECK(shows(hotel, Text::TryLodging, Buttons::YesNo));
    hotel.household = 3u;
    CHECK(shows(hotel, Text::Household, Buttons::Ok));
    auto cabin = visitor(0);
    cabin.vacationPlace = cabin.ownVacationHome = true;
    cabin.atOwnLot = false;
    cabin.household = 3u;
    CHECK(shows(cabin, Text::TryLodging, Buttons::YesNo));
    cabin.hasLodging = true;
    const auto taken = neighborLotBox(cabin);
    CHECK(taken.text == Text::AlreadyLodging && taken.household && !taken.namesHousehold());
}

void clicksOnNeighborsLotsReadTheNeighborhood() {
    World world;
    auto hood = std::make_shared<SavedNeighborhood>();
    hood->id = 1;
    hood->lotTypes = {{4, std::uint8_t{0}}, {5, std::uint8_t{1}}, {6, std::uint8_t{0}}};
    hood->lotNeighborhoods = {{4, 1}, {5, 1}, {6, 1}};
    hood->visitedLots = {5};
    hood->familyLots = {{2, 4}, {3, 6}};
    hood->familyVacationLots = {{2, 9}};
    hood->neighborIds = {8};
    hood->neighbors[8].personData.assign(231, 0);
    hood->neighbors[8].personData[0x3D] = 3;
    hood->lotOwners = {{5, 8}};
    world.setNeighborhood(hood);
    world.setLotNumber(4);
    SimObject& sim = world.create(1, {});
    sim.personData[0x3A] = 15;
    auto click = neighborLotClick(world, 6, &sim, true);
    CHECK(click.household == 3u && click.householdsOwn && click.atOwnLot && click.hasLodging && click.hasTaxi);
    CHECK(!click.oldEnough && !click.visited && !click.vacationPlace && !click.ownVacationHome && !click.flies);
    sim.personData[0x3A] = 16;
    sim.personData[0x54] = 0x400;
    click = neighborLotClick(world, 5, &sim, false);
    CHECK(click.oldEnough && click.flies && click.visited && !click.household && click.lotType == 1 && !click.hasTaxi);
    sim.personData[0xBA] = 1;
    CHECK(!neighborLotClick(world, 5, &sim, true).oldEnough && !neighborLotClick(world, 5, nullptr, true).oldEnough);
    CHECK(world.ownersFamily(5) == 3u && !world.ownersFamily(6));
}

bool says(const EmptyLot& lot, std::uint32_t table, std::uint32_t line) {
    return emptyLotMessage(lot).text == (table << 16 | line);
}

void emptyLotsSayHowToPlayThem() {
    constexpr std::int32_t kMain = 1, kCollege = 2, kIsland = 6;
    CHECK(says({1, false, kMain}, 0x82, 0xF) && says({1, true, kCollege}, 0x82, 0xF) && says({1, false, kIsland}, 0xDD, 0x1D));
    CHECK(says({0, false, kMain}, 0x82, 0xE) && says({0, false, kCollege}, 0xC9, 0xD) && says({0, false, kIsland}, 0xDD, 0x1B));
    CHECK(says({0, true, kMain}, 0xDD, 0xB) && says({0, true, kCollege}, 0xDD, 0xB) && says({0, true, kIsland}, 0xDD, 0x1C));
    CHECK(says({5, false, kMain}, 0xDD, 0x22) && says({5, false, kIsland}, 0xDD, 0x1A));
    CHECK(says({2, false, kCollege}, 0xC9, 0x20) && says({2, false, kIsland}, 0x82, 0xE));
    for (const std::uint8_t other : {std::uint8_t{3}, std::uint8_t{7}, std::uint8_t{8}, std::uint8_t{10}}) {
        CHECK(says({other, true, kMain}, 0x82, 0xE) && says({other, false, kCollege}, 0xC9, 0xD) && says({other, false, kIsland}, 0x82, 0xE));
        CHECK(!emptyLotMessage({other, false, kMain}).communityPicture);
    }
    CHECK(emptyLotMessage({1, false, kIsland}).communityPicture && !emptyLotMessage({5, false, kIsland}).communityPicture);
}

void emptyLotsHaveACardByType() {
    for (const std::uint8_t community : {std::uint8_t{1}, std::uint8_t{7}, std::uint8_t{10}}) {
        CHECK(emptyLotCard({community, false, 1}) == EmptyLotCard::Community && emptyLotCard({community, true, 5}) == EmptyLotCard::OwnedCommunity);
    }
    CHECK(emptyLotCard({5, false, 1}) == EmptyLotCard::Lodging && emptyLotCard({5, true, 7}) == EmptyLotCard::Lodging);
    CHECK(emptyLotCard({0, false, 5}) == EmptyLotCard::VacationHome && emptyLotCard({0, true, 7}) == EmptyLotCard::VacationHome);
    CHECK(emptyLotCard({0, true, 4}) == EmptyLotCard::ForSale && emptyLotCard({0, false, 8}) == EmptyLotCard::ForSale);
    CHECK(emptyLotCard({2, false, 2}) == EmptyLotCard::ForSale && emptyLotCard({3, false, 6}) == EmptyLotCard::ForSale);
}

void vacationDaysLeftFillTheMeter() {
    Inventory lot;
    CHECK(bookedVacationDays(lot) == 0);
    lot.singular.push_back(std::make_shared<InventoryToken>(InventoryToken{1, 0, 0, 0, 2, {9, 0, 4}}));
    lot.singular.push_back(std::make_shared<InventoryToken>(InventoryToken{1, 0, 0, 0, 3, {9, 1, 6}}));
    CHECK(bookedVacationDays(lot) == 0);
    lot.singular.push_back(std::make_shared<InventoryToken>(InventoryToken{1, 0, 0, 0, 2, {9, 1, 5}}));
    CHECK(bookedVacationDays(lot) == 5);
    CHECK((vacationDays(3, 5, false) == VacationDays{2, 5, 3, 0x26, true}));
    CHECK((vacationDays(6, 5, false) == VacationDays{0, 6, 6, 0x26, true}));
    CHECK((vacationDays(-2, 5, false) == VacationDays{5, 5, 0, 0x27, true}));
    CHECK((vacationDays(0, 0, false) == VacationDays{1, 1, 0, 0x27, true}));
    CHECK(vacationDays(3, 5, true).tip == 0x28 && !vacationDays(3, 5, true).bar);
}

} // namespace

std::vector<Test> moveInRulesTests() {
    return {
        {"households move in by the lot's type", householdsMoveInByLotType},
        {"apartments are taken or shared", apartmentsAreTakenOrShared},
        {"clicks on neighbors' lots ask by lot", clicksOnNeighborsLotsAskByLot},
        {"clicks on neighbors' lots read the neighborhood", clicksOnNeighborsLotsReadTheNeighborhood},
        {"empty lots say how to play them", emptyLotsSayHowToPlayThem},
        {"empty lots have a card by type", emptyLotsHaveACardByType},
        {"vacation days left fill the meter", vacationDaysLeftFillTheMeter},
        {"apartments are made from their building", apartmentsAreMadeFromTheirBuilding},
    };
}
