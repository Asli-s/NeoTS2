#include "sim/lot_residents.hpp"

#include "formats/fami.hpp"
#include "sim/move_in_rules.hpp"
#include "sim/world.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>

namespace ts2::sim {

namespace {

constexpr std::size_t kPersonTypeField = 0x20, kAge = 0x3A, kFamily = 0x3D, kHomeLot = 0x43, kNpcFlags = 0x54, kYoungAdult = 0xAF;

// A hotel's family is the first one staying there. A lot without a family counts as family 0's.
std::optional<std::uint32_t> familyOfLot(const World& world, std::int32_t lot) {
    const auto& trip = world.lotTrip();
    const auto family = trip.ownsLot              ? world.familyAtHomeOn(trip.homeLot)
                        : world.lotType() == lot_type::kHotel ? world.familyStayingAt(lot)
                                                    : world.familyAtHomeOn(lot);
    if (family) {
        return family;
    }
    return world.hasFamily(0) ? std::optional<std::uint32_t>(0) : std::nullopt;
}

} // namespace

int stageOf(std::int16_t age) {
    static constexpr std::array<std::int16_t, 5> kLastAges{1, 2, 15, 18, 50};
    return static_cast<int>(std::ranges::lower_bound(kLastAges, age) - kLastAges.begin());
}

std::map<std::int16_t, SimAsSaved> simsAsSaved(const World& world) {
    std::map<std::int16_t, SimAsSaved> out;
    world.nextAfter(0, [&](const SimObject& o) {
        if (o.isPerson()) {
            out[o.id] = {o.personData[kPersonTypeField] == 0, stageOf(o.personData[kAge])};
        }
        return false;
    });
    return out;
}

void countInHousehold(World& world) {
    const auto family = world.playedFamily();
    if (!family) {
        return;
    }
    const auto members = world.familyMemberGuids(*family);
    world.nextAfter(0, [&](SimObject& o) {
        if (o.isPerson() && std::ranges::find(members, o.definition.guid()) != members.end()) {
            o.personData[kPersonTypeField] = 0;
        }
        return false;
    });
}

std::vector<std::int16_t> simsWhoLeft(const World& world, const std::map<std::int16_t, SimAsSaved>& saved,
                                      const std::function<bool(const SimObject&)>& hasCharacterFile) {
    constexpr std::int16_t kRoommate = 0x800;
    std::vector<std::int16_t> out;
    const auto lot = world.lotNumber();
    const auto& trip = world.lotTrip();
    if (!lot || (trip.onTrip && trip.ownsLot && world.lotVisited(*lot))) {
        return out;
    }
    const auto family = familyOfLot(world, *lot);
    const auto leaves = [&](const SimObject& sim) {
        const std::int16_t id = world.neighborIdWithGuid(sim.definition.guid());
        const auto before = saved.find(sim.id);
        const bool lives = (sim.personData[kPersonTypeField] == 0 && id != 0 && family &&
                            world.neighborPersonValue(id, kFamily) == static_cast<std::int32_t>(*family)) ||
                           (sim.personData[kNpcFlags] & kRoommate) != 0;
        if (before != saved.end() && before->second.ofHousehold && !lives && world.lotType() != lot_type::kHotel) {
            return true;
        }
        const std::int16_t own = sim.personData[kFamily];
        if (own == 0) {
            if (sim.personData[kHomeLot] != *lot) {
                return true;
            }
        } else if (own < static_cast<std::int16_t>(fami::kFirstGameFamily)) {
            const auto lots = world.familyLotIds(static_cast<std::uint32_t>(own));
            if (lots && lots->home == 0) {
                return true;
            }
        }
        if (id == 0) {
            return false;
        }
        const int stage = before != saved.end() ? before->second.stage : stageOf(sim.personData[kAge]);
        return stage != stageOf(world.neighborPersonValue(id, kAge)) || sim.personData[kYoungAdult] != world.neighborPersonValue(id, kYoungAdult);
    };
    world.nextAfter(0, [&](const SimObject& o) {
        if (o.isPerson() && hasCharacterFile(o) && leaves(o)) {
            out.push_back(o.id);
        }
        return false;
    });
    return out;
}

} // namespace ts2::sim
