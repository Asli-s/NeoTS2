#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

namespace ts2::sim {

class CheatProperties;
class LotSimulation;
struct ObjectType;
struct SimObject;

// The boolProp names of the limits below. Turning one off lifts its limit until the next lot loads.
inline constexpr std::string_view kDormLimit = "dormSpecificToolsDisabled";
inline constexpr std::string_view kApartmentLimit = "aptSubLotSpecificToolsDisabled";
inline constexpr std::string_view kApartmentBuildingLimit = "aptBaseLotSpecificToolsDisabled";

// What Buy and Build mode may not change on some types of lot.
struct BuildLimits {
    bool dorm = false;       // dorms and hotels
    bool apartment = false;  // an apartment lived in, where only the family's own rooms can change
    bool building = false;   // an apartment building
    std::vector<std::int16_t> rooms;  // the family's own rooms in the apartment
    std::int16_t door = 0;            // the family's front door, 0 when it has none

    bool apartments() const { return apartment || building; }
    // Whether things in `room` can change.
    bool mayChange(std::int32_t room) const;
    // Whether an object can't be taken or placed because it belongs to the apartment building, such as
    // doors, windows, stairs and built-in closets. `lead` is the lead part of a multi-tile object, or
    // the object itself.
    bool partOfBuilding(const SimObject& lead) const;
    // Whether a dorm or hotel keeps an object in place: its doors, windows and Build mode's objects.
    // `master` is the type the catalog lists.
    bool dormKeeps(const SimObject& object, const ObjectType& master) const;
};

// Sets the limits' boolProps for a lot of type `lotType`, as loading a lot does.
void setLimitsForLot(CheatProperties& properties, std::uint8_t lotType);

// The limits now. In an apartment or apartment building this asks the lot's scripts for the front door
// of the family being played, whose first object array lists the family's rooms.
BuildLimits buildLimits(LotSimulation& simulation, const CheatProperties& properties);

} // namespace ts2::sim
