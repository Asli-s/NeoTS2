#include "sim/build_limits.hpp"

#include "sim/cheats.hpp"
#include "sim/lot_simulation.hpp"

#include <algorithm>
#include <array>

namespace ts2::sim {

namespace {

constexpr std::size_t kCategoryField = 0x3B;
constexpr std::uint32_t kApartmentController = 0xD4B48AA2;
constexpr const char* kFamilyDoorTree = "CT - Apartment - Current Family Apartment Door";

} // namespace

bool BuildLimits::mayChange(std::int32_t room) const {
    return !apartment || std::ranges::find(rooms, room) != rooms.end();
}

bool BuildLimits::partOfBuilding(const SimObject& lead) const {
    if (!apartments()) {
        return false;
    }
    static constexpr std::array<std::int16_t, 12> kCategories{0x09, 0x13, 0x16, 0x1A, 0x51, 0x68, 0x6B, 0x76, 0x93, 0xA7, 0xCA, 0xCB};
    constexpr std::int16_t kApartmentCategory = 0x58;
    // The secret door bookcase and the two closets.
    static constexpr std::array<std::uint32_t, 3> kBuiltIn{0xB4C1CFC0, 0xD4FD644A, 0xB582692A};
    // The pool slide, diving board, ladder and wall lamp.
    static constexpr std::array<std::uint32_t, 4> kPoolParts{0x9231472B, 0x6CB01BD4, 0x8C91BB94, 0xEFBF0DA5};
    const std::int16_t category = lead.data[kCategoryField];
    const std::uint32_t guid = lead.definition.guid();
    return std::ranges::find(kCategories, category) != kCategories.end() || std::ranges::find(kBuiltIn, guid) != kBuiltIn.end() ||
           (apartment && (category == kApartmentCategory || std::ranges::find(kPoolParts, guid) != kPoolParts.end()));
}

bool BuildLimits::dormKeeps(const SimObject& object, const ObjectType& master) const {
    constexpr int kDoor = 8, kWindow = 9;  // object types
    constexpr std::size_t kBuildType = 0x45;
    static constexpr std::array<int, 3> kBuildTypes{0x01, 0x08, 0x80};
    if (!dorm) {
        return false;
    }
    const int type = object.definition.field(objd::field::kType);
    return type == kDoor || type == kWindow || std::ranges::find(kBuildTypes, static_cast<int>(master.definition.field(kBuildType))) != kBuildTypes.end();
}

void setLimitsForLot(CheatProperties& properties, std::uint8_t lotType) {
    constexpr std::uint8_t kDorm = 2, kHotel = 5, kBuilding = 8, kApartment = 9;
    properties.set(kDormLimit, lotType == kDorm || lotType == kHotel);
    properties.set(kApartmentLimit, lotType == kApartment);
    properties.set(kApartmentBuildingLimit, lotType == kBuilding);
}

BuildLimits buildLimits(LotSimulation& simulation, const CheatProperties& properties) {
    BuildLimits limits;
    limits.dorm = properties.get(kDormLimit);
    limits.apartment = properties.get(kApartmentLimit);
    limits.building = properties.get(kApartmentBuildingLimit);
    if (!limits.apartments()) {
        return limits;
    }
    World& world = simulation.world();
    const std::int16_t controller = world.firstWithGuid(kApartmentController, false);
    const auto temps = controller != 0 ? simulation.askObjectTree(controller, kFamilyDoorTree) : std::nullopt;
    if (const SimObject* door = temps ? world.find((*temps)[0]) : nullptr) {
        limits.door = door->id;
        if (!door->arrays.empty()) {
            limits.rooms = door->arrays.front();
        }
    }
    return limits;
}

} // namespace ts2::sim
