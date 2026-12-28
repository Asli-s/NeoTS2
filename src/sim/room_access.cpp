#include "sim/room_access.hpp"

#include <algorithm>
#include <array>
#include <deque>
#include <limits>

namespace ts2::sim {

namespace {

constexpr std::uint16_t kDoorType = 8, kStairPortalType = 12;
constexpr std::size_t kRoomField = 0x1D, kDoorFlagsField = 0x0D, kLeadField = 0x13, kPortalFlagsField = 0x16;
constexpr std::size_t kNoPortalsField = 0x1A;  // OBJD: objects with it set give the graph no ways
constexpr std::int16_t kTwoWayDoorFlags = 0x50, kCheckedPortalFlags = 0x0C;

// The room at a portal end: its point's room in the room map, -1 off it.
std::int32_t roomAt(const World& world, const StairPortal::End& end) {
    return world.rooms().roomAtPosition(end.level - 1, end.x, end.y);
}

void addPortalLinks(const World& world, CodeSource& code, const std::vector<StairPortal>& portals,
                    RoomGraph& graph) {
    for (const StairPortal& p : portals) {
        const SimObject* owner = world.find(p.owner);
        const ObjectType* type = owner != nullptr ? code.objectType(owner->definition.guid()) : nullptr;
        if (type == nullptr || owner->data[kRoomField] == -1 || type->definition.field(kNoPortalsField) != 0) {
            continue;
        }
        const std::int32_t a = roomAt(world, p.from), b = roomAt(world, p.to);
        if (a == -1 || b == -1 || a == b || !graph.links.contains(a) || !graph.links.contains(b)) {
            continue;
        }
        const std::uint16_t kind = type->definition.field(objd::field::kType);
        const bool multiTile = type->definition.field(objd::field::kMultiTileMasterId) != 0;
        const bool twoWayDoor = kind == kDoorType && (owner->data[kDoorFlagsField] & kTwoWayDoorFlags) != 0;
        // Each pair links from the slot that names its partner, and back too for these.
        const bool both = kind == kStairPortalType || !multiTile || twoWayDoor;
        if (p.forward || (p.backward && both)) {
            graph.links[a].push_back({a, b, p.owner, p.from, p.to});
        }
        if (p.backward || (p.forward && both)) {
            graph.links[b].push_back({b, a, p.owner, p.to, p.from});
        }
    }
}

} // namespace

RoomGraph roomGraph(const World& world, CodeSource& code, const std::vector<WallPiece>& joining,
                    const std::vector<StairPortal>& portals) {
    RoomGraph graph;
    const RoomMap& rooms = world.rooms();
    for (const auto& [id, room] : rooms.rooms()) {
        graph.links[id];
    }
    // Rooms beside each joining wall, each once per neighbour.
    std::map<std::int32_t, std::set<std::int32_t>> neighbours;
    for (const WallPiece& wall : joining) {
        const std::int32_t left = roomOnSideOfWall(rooms, wall.from, wall.to);
        const std::int32_t right = roomOnSideOfWall(rooms, wall.to, wall.from);
        if (left == -1 || right == -1) {
            continue;
        }
        neighbours[left].insert(right);
        neighbours[right].insert(left);
    }
    for (const auto& [room, others] : neighbours) {
        if (!graph.links.contains(room)) {
            continue;
        }
        for (const std::int32_t other : others) {
            if (graph.links.contains(other)) {
                graph.links[room].push_back({room, other, 0, {}, {}});
            }
        }
    }
    addPortalLinks(world, code, portals, graph);
    return graph;
}

RoomGraph roomGraph(const World& world, CodeSource& code, const std::vector<WallPiece>& joining) {
    std::vector<StairPortal> portals = stairPortals(world, code);
    std::set<std::int16_t> doors;
    world.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& o) {
        const ObjectType* type = code.objectType(o.definition.guid());
        if (type != nullptr && type->definition.field(objd::field::kType) == kDoorType) {
            doors.insert(o.data[kLeadField] != 0 ? o.data[kLeadField] : o.id);
        }
        return false;
    });
    for (const std::int16_t lead : doors) {
        if (const SimObject* door = world.find(lead)) {
            const std::vector<StairPortal> ways = doorPortals(world, code, *door);
            portals.insert(portals.end(), ways.begin(), ways.end());
        }
    }
    return roomGraph(world, code, joining, portals);
}

std::optional<std::array<std::int16_t, 2>> roomsJoinedBy(const World& world, CodeSource& code, const SimObject& object, bool* hasPortals) {
    constexpr std::uint16_t kPortalFunction = 15;  // OBJf entry
    if (hasPortals != nullptr) {
        *hasPortals = false;
    }
    if (object.x == kOffLot || !object.tile) {
        return std::nullopt;
    }
    const std::int16_t leadId = object.data[kLeadField] > 0 ? object.data[kLeadField] : object.id;
    const SimObject* lead = world.find(leadId);
    if (lead == nullptr) {
        return std::nullopt;
    }
    bool hasPortalFunction = false;
    world.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& o) {
        if (o.id != leadId && o.data[kLeadField] != leadId) {
            return false;
        }
        const ObjectType* type = code.objectType(o.definition.guid());
        const auto* functions = type != nullptr ? code.objectFunctions(*type) : nullptr;
        hasPortalFunction = functions != nullptr && kPortalFunction < functions->size() && (*functions)[kPortalFunction].action != 0;
        return hasPortalFunction;
    });
    if (!hasPortalFunction) {
        return std::nullopt;
    }
    const ObjectType* type = code.objectType(lead->definition.guid());
    std::vector<StairPortal> portals;
    if (type != nullptr && type->definition.field(objd::field::kType) == kDoorType) {
        portals = doorPortals(world, code, *lead);
    } else {
        std::erase_if(portals = stairPortals(world, code), [&](const StairPortal& p) { return p.owner != leadId; });
    }
    if (hasPortals != nullptr) {
        *hasPortals = !portals.empty();
    }
    std::vector<std::int32_t> found;
    for (const StairPortal& p : portals) {
        for (const StairPortal::End* end : {&p.from, &p.to}) {
            const SimObject* part = world.find(end->part);
            if (part == nullptr || part->x == kOffLot) {
                continue;
            }
            if (const std::int32_t room = roomAt(world, *end); room != -1) {
                found.push_back(room);
            }
        }
    }
    if (found.size() < 2) {
        return std::nullopt;
    }
    const std::int32_t a = found.front();
    const auto other = std::find_if(found.begin(), found.end(), [&](std::int32_t r) { return r != a; });
    return std::array<std::int16_t, 2>{static_cast<std::int16_t>(a), static_cast<std::int16_t>(other != found.end() ? *other : a)};
}

std::optional<std::array<std::int16_t, 2>> portalRoomsChanged(World& world, CodeSource& code, const SimObject& object,
                                                              bool* hasPortals) {
    const auto pair = roomsJoinedBy(world, code, object, hasPortals);
    SimObject* lead = pair ? world.find(object.data[kLeadField] > 0 ? object.data[kLeadField] : object.id) : nullptr;
    if (lead == nullptr || *pair == lead->portalRooms) {
        return std::nullopt;
    }
    lead->portalRooms = *pair;
    return pair;
}

std::set<std::int16_t> reachableRooms(const RoomGraph& graph, const World& world, std::int32_t start,
                                      const std::function<bool(const RoomLink&)>& portalOpens) {
    std::set<std::int16_t> reached;
    if (start == -1 || !graph.links.contains(start)) {
        return reached;
    }
    std::set<std::int32_t> queued{start};
    std::deque<std::int32_t> queue{start};
    while (!queue.empty()) {
        const std::int32_t room = queue.front();
        queue.pop_front();
        reached.insert(static_cast<std::int16_t>(room));
        const auto& links = graph.links.at(room);
        // The game takes a room's ways from its last to its first.
        for (auto it = links.rbegin(); it != links.rend(); ++it) {
            const RoomLink& link = *it;
            if (queued.contains(link.toRoom)) {
                continue;
            }
            bool open = link.owner == 0;
            if (!open) {
                const SimObject* owner = world.find(link.owner);
                open = owner != nullptr &&
                       ((owner->data[kPortalFlagsField] & kCheckedPortalFlags) == 0 || portalOpens(link));
            }
            if (open) {
                queued.insert(link.toRoom);
                queue.push_back(link.toRoom);
            }
        }
    }
    return reached;
}

} // namespace ts2::sim
