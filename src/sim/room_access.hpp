#pragma once

#include "sim/code_source.hpp"
#include "sim/route_portals.hpp"
#include "sim/world.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <vector>

namespace ts2::sim {

// A way from one room to another in the game's graph of which rooms a Sim can reach. A way without
// an owner is a wall between the rooms that doesn't stop walking. Otherwise it crosses a portal of
// the owner (a door or a stair), from the end `from` to the end `to`.
struct RoomLink {
    std::int32_t fromRoom = -1, toRoom = -1;
    std::int16_t owner = 0;
    StairPortal::End from, to;
};

// The rooms of the room map, each with the ways that leave it in the order the game adds them.
struct RoomGraph {
    std::map<std::int32_t, std::vector<RoomLink>> links;
};

// The game's graph, as it builds it from the lot. Every room of the room map is in it. Walls in
// `joining` (fences a Sim may walk over, the only room walls that don't block walking) join the
// rooms on their two sides both ways. Each portal of an object with a Portal function (OBJf entry
// 15) whose lead stands in a room and has OBJD field 0x1A at 0 links the rooms at its two ends,
// when they differ: from each slot that names its partner to that partner, and back too for a
// modular stair (OBJD type 12), a single-tile object and a door (type 8) with bit 0x10 or 0x40 of
// object data 0x0D.
RoomGraph roomGraph(const World& world, CodeSource& code, const std::vector<WallPiece>& joining);
// The same over the given portals instead of the lot's stairs and doors.
RoomGraph roomGraph(const World& world, CodeSource& code, const std::vector<WallPiece>& joining,
                    const std::vector<StairPortal>& portals);

// The two rooms `object`'s portals join, when they differ from the pair it found last time, as the
// game checks after an object's Placement before it runs its Room Changed function (OBJf 7). Only an
// object standing on the lot whose object (any part of it) has a Portal function (OBJf 15) and has
// portals counts. The ends are looked up at their points, outdoors (room 0) included: the first room
// found, then the first one unlike it, or the first again. Fewer than two ends with a room gives
// none. The pair is kept on the object's lead. `hasPortals`, when given, is set to whether the
// object counts at all.
std::optional<std::array<std::int16_t, 2>> portalRoomsChanged(World& world, CodeSource& code, const SimObject& object,
                                                              bool* hasPortals = nullptr);

// The rooms a Sim in room `start` can reach, `start` among them, as the game finds them: from room
// to room over the graph's ways, breadth first. A wall is always open. A portal is open when bits
// 0x04 and 0x08 of its owner's object data 0x16 are clear, otherwise when `portalOpens` says so
// (the game runs the Portal function's check tree on the Sim). Empty for a room the graph lacks.
std::set<std::int16_t> reachableRooms(const RoomGraph& graph, const World& world, std::int32_t start,
                                      const std::function<bool(const RoomLink&)>& portalOpens);

} // namespace ts2::sim
