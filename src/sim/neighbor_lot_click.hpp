#pragma once

#include <cstdint>
#include <optional>

namespace ts2::sim {

class World;
struct SimObject;

struct NeighborLotClick {
    std::uint8_t lotType = 0;
    bool visited = false;  // lot flag 0x40, another household stays there
    // The household living there. In a vacation neighborhood else one staying there, else the owner's.
    std::optional<std::uint32_t> household;
    bool householdsOwn = false;
    // The household being played.
    bool onTrip = false;
    bool atOwnLot = false;
    bool hasLodging = false;
    bool ownVacationHome = false;
    // The selected Sim.
    bool oldEnough = false;  // a human teen or older
    bool flies = false;
    bool lotChanges = false;
    bool vacationPlace = false;
    bool hasTaxi = false;
};

NeighborLotClick neighborLotClick(const World& world, std::int32_t lot, const SimObject* picker, bool hasTaxi);

struct NeighborLotBox {
    enum class Text : std::uint8_t {
        VisitCommunity,
        Community,
        Empty,
        PlayHousehold,
        Household,
        ApartmentBuilding,
        TravelToCommunity,
        NeedsOlderSim,
        TryLodging,
        NeedsLodging,
        AlreadyLodging,
    };
    enum class Buttons : std::uint8_t { Ok, YesNo, DriveWalkCancel, DriveFlyCancel };
    Text text = Text::Community;
    Buttons buttons = Buttons::Ok;
    bool visits = false;     // a yes calls the taxi, else it opens the lot
    bool household = false;
    bool namesHousehold() const { return text == Text::PlayHousehold || text == Text::Household; }
};

NeighborLotBox neighborLotBox(const NeighborLotClick& click);

} // namespace ts2::sim
