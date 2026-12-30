#include "sim/neighbor_lot_click.hpp"

#include "sim/move_in_rules.hpp"
#include "sim/world.hpp"

namespace ts2::sim {

namespace {

using Box = NeighborLotBox;

Box communityBox(const NeighborLotClick& click) {
    if (!click.lotChanges || (click.oldEnough && !click.hasTaxi) || click.visited) {
        return {Box::Text::Community};
    }
    if (!click.oldEnough) {
        return {Box::Text::NeedsOlderSim};
    }
    if (click.atOwnLot) {
        return {Box::Text::TravelToCommunity, click.flies ? Box::Buttons::DriveFlyCancel : Box::Buttons::DriveWalkCancel, true};
    }
    if (!click.vacationPlace || click.hasLodging) {
        return {Box::Text::VisitCommunity, Box::Buttons::YesNo, true};
    }
    if (click.lotType == lot_type::kHotel || click.ownVacationHome) {
        return {Box::Text::TryLodging, Box::Buttons::YesNo, true};
    }
    return {Box::Text::NeedsLodging};
}

} // namespace

NeighborLotClick neighborLotClick(const World& world, std::int32_t lot, const SimObject* picker, bool hasTaxi) {
    constexpr std::size_t kAge = 0x3A, kPersonFlags = 0x54, kSpecies = 0xBA;  // person data
    constexpr std::int16_t kChildYears = 15, kFlies = 0x400;
    NeighborLotClick click;
    click.lotType = world.placedLotType(lot).value_or(0);
    click.visited = world.lotVisited(lot);
    click.onTrip = world.lotTrip().onTrip;
    click.lotChanges = world.transitionsEnabled();
    click.hasTaxi = hasTaxi;
    const auto open = world.openNeighborhood();
    click.vacationPlace = open && world.isVacationPlace(*open);

    const auto owner = world.ownersFamily(lot);
    click.household = world.familyAtHomeOn(lot);
    if (!click.household && click.vacationPlace) {
        click.household = world.familyStayingAt(lot);
        if (!click.household) {
            click.household = owner;
        }
    }
    const auto ownLot = [&world](std::optional<std::uint32_t> family, std::int32_t id) {
        const auto lots = family ? world.familyLotIds(*family) : std::nullopt;
        return lots && id != 0 && (lots->home == id || lots->vacation == id);
    };
    click.householdsOwn = ownLot(click.household, lot);
    if (const auto playing = world.playedFamily()) {
        const auto lots = world.familyLotIds(*playing);
        click.hasLodging = lots && lots->vacation > 0;
        click.atOwnLot = ownLot(playing, world.lotNumber().value_or(0));
        click.ownVacationHome = click.vacationPlace && click.lotType == lot_type::kResidential && owner == playing;
    }
    if (picker != nullptr) {
        click.oldEnough = picker->personData[kSpecies] == 0 && picker->personData[kAge] > kChildYears;
        click.flies = (picker->personData[kPersonFlags] & kFlies) != 0;
    }
    return click;
}

NeighborLotBox neighborLotBox(const NeighborLotClick& click) {
    const bool lodging = click.lotType == lot_type::kHotel && !(click.vacationPlace && click.household);
    if (click.lotType == lot_type::kCommunity || lodging || (click.ownVacationHome && !click.hasLodging)) {
        return communityBox(click);
    }
    if (!click.household) {
        return {click.lotType == lot_type::kApartments ? Box::Text::ApartmentBuilding : Box::Text::Empty};
    }
    const bool plays = (!click.onTrip || click.atOwnLot) && click.lotChanges && click.oldEnough && click.householdsOwn;
    if (plays) {
        return {Box::Text::PlayHousehold, Box::Buttons::YesNo, false, true};
    }
    return {click.ownVacationHome ? Box::Text::AlreadyLodging : Box::Text::Household, Box::Buttons::Ok, false, true};
}

} // namespace ts2::sim
