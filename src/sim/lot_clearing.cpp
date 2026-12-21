#include "sim/lot_clearing.hpp"

#include "sim/code_source.hpp"
#include "sim/lot_value.hpp"
#include "sim/world.hpp"

#include <limits>

namespace ts2::sim {

std::vector<std::int16_t> objectsLeftBehind(const World& world, CodeSource& code, bool furnishings) {
    constexpr std::size_t kContainerField = 0x02, kLeadField = 0x13, kCategoryField = 0x3B;
    constexpr std::size_t kMadeOnLoadField = 0x2A;  // OBJD
    constexpr std::uint16_t kEveryLot = 1;
    constexpr std::int16_t kCar = 103, kUnfinishedCar = 199;
    constexpr std::uint32_t kPlumbBob = 0xF37E5AE0;
    std::vector<std::int16_t> out;
    world.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& o) {
        const std::int16_t category = o.data[kCategoryField];
        const bool leaves = o.isPerson() || category == kCar || category == kUnfinishedCar;
        const bool remade = (o.definition.field(kMadeOnLoadField) & kEveryLot) != 0;
        const bool held = o.data[kContainerField] > 0 && world.find(o.data[kContainerField]) != nullptr;
        const bool part = o.definition.field(objd::field::kMultiTileMasterId) != 0 && o.data[kLeadField] > 0 && o.data[kLeadField] != o.id;
        if (!part && (leaves || (!held && (remade || (furnishings && isFurnishing(o, code))))) && o.definition.guid() != kPlumbBob) {
            out.push_back(o.id);
        }
        return false;
    });
    return out;
}

bool householdIsOnLot(const World& world) {
    constexpr std::size_t kFamily = 0x3D;  // person data
    const auto household = world.lotHousehold();
    return household && world.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& o) {
        return o.isPerson() && static_cast<std::uint16_t>(o.personData[kFamily]) == *household;
    }) != nullptr;
}

} // namespace ts2::sim
