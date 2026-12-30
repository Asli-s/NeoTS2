#pragma once

#include "sim/code_source.hpp"
#include "sim/vm.hpp"
#include "sim/world.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ts2::sim {

// A way between levels over stairs or another portal object (a pool ladder, a diving board), as the
// game's route planner links its level grids. Each end is a bone routing slot of a part, named in the
// type's "Model - Bones" string table: "<name>[,<target>]". A stair's or door's slot without the
// target flag (bit 21) pairs with the slot whose name has the opposite suffix (_top and _bottom, _n
// and _s...). Any other object's slot without the flag leads nowhere. An object can also link a slot
// to one of another object (elevators, sectional sofas). Crossing it runs the part's Portal function
// (OBJf entry 15) on the Sim, which climbs and changes its level.
struct StairPortal {
    struct End {
        float x = 0, y = 0;  // tiles
        int level = 1;       // 1 = ground
        std::int16_t part = 0;
        std::int32_t slot = 0;  // the part's routing slot
        std::optional<std::int16_t> facing;  // the slot's: a Sim arriving to climb faces this way
        std::uint32_t seat = 0;  // the container slot the end is in (see portalSeat), 0 for the floor
    };
    End from, to;
    bool twoWay = false;      // false: only from `from` to `to`
    // Which ways the slots name each other in: a slot at `from` naming its partner at `to`
    // (forward), and back. The game keeps a pair for each, its room graph links by them.
    bool forward = false, backward = false;
    std::int16_t owner = 0;   // the stair's lead part
};

// The container slot (counted from 0) of an object as routes know it, never 0.
constexpr std::uint32_t seatKey(std::int16_t object, std::int16_t slot) {
    return static_cast<std::uint32_t>(static_cast<std::uint16_t>(object)) << 16 | static_cast<std::uint16_t>(slot + 1);
}

// The container slot of `part` that its routing slot `slot` stands for: the one at the same bone, for
// a slot flagged so (bit 25, along with bit 21). A Sim gets there over a portal only, as onto a
// sectional sofa or into a booth. 0 for any other slot.
std::uint32_t portalSeat(CodeSource& code, const SimObject& part, const slot::Entry& slot);

// Bits 22 and 23 of the routing slot a Sim enters by make it stop before the portal and start anew after it.
// They count only with bit 21.
struct PortalPace {
    bool into = true, onward = true;
};
PortalPace portalPace(CodeSource& code, const World& world, std::int16_t entryPart, std::int32_t entrySlot);

// The name a stair slot pairs with: its last suffix turned around (_n and _s, _e and _w, _ne and _sw,
// _nw and _se, _top and _bottom), empty when it has none of them.
std::string partnerSlotName(std::string_view name);

// Whether the object is a stair (OBJD types 10 to 12) or another object with a Portal function, doors
// aside.
bool isStairOrPortal(CodeSource& code, const SimObject& object);

// Every portal of the lot's stairs (OBJD types 10 to 12) and of its other objects with a Portal
// function, doors aside. Parts of one object (the same lead, object data 0x13) give their slots in
// id order, a modular stair's top part (type 12) followed by the last part down its chain (object
// data 0x50). A name met again is skipped. Ends whose bone the model lacks are left out.
std::vector<StairPortal> stairPortals(const World& world, CodeSource& code);

// The ways through a door (OBJD type 8) whose lead part is `lead`, paired from its parts' slots as a
// stair's are, but each end belongs to the part nearest to its slot. A door's two ends stand either
// side of its wall.
std::vector<StairPortal> doorPortals(const World& world, CodeSource& code, const SimObject& lead);

// Whether an object is an apartment door: a door (object data 0x3B, its category, is 0x1A) whose
// OBJD field 0x4B is 0xCC.
bool isApartmentDoor(const SimObject& object);

// Whether `sim` may cross a portal by `part`, as `check`, its Portal function's check tree in `group`,
// says. The tree runs as the Sim with the part as stack object, and the Sim's temps are kept.
// `params` are the rooms, levels, parts and routing slots of the way's two ends, and 0 for planning.
bool portalLetsThrough(Vm& vm, SimObject& sim, const SimObject& part, std::uint32_t group, std::uint16_t check,
                       std::span<const std::int16_t> params);

} // namespace ts2::sim
