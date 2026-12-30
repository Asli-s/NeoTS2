#include "sim/route_portals.hpp"

#include "formats/objd.hpp"
#include "sim/route_goals.hpp"
#include "sim/snap.hpp"

#include <algorithm>
#include <cmath>
#include <map>

namespace ts2::sim {

namespace {

constexpr std::uint16_t kModelBones = 0x90;
constexpr std::uint32_t kTargetNamed = 1u << 21;  // the slot's name entry names the slot it leads to
constexpr std::uint32_t kInContainerSlot = 1u << 25;  // the slot stands for the container slot at its bone
constexpr std::size_t kLeadField = 0x13;
constexpr std::uint16_t kPortalFunction = 15;  // OBJf entry
constexpr std::uint16_t kDoorType = 8, kFirstStairType = 10, kLastStairType = 12;
constexpr std::size_t kFirstLinkField = 0x58, kSecondLinkField = 0x5D;  // see addObjectLink
constexpr std::uint16_t kStairPortalType = 12;  // a modular stair's top part
constexpr std::size_t kNextDownField = 0x50;    // the next part down a modular stair
constexpr int kMostStairParts = 64;             // broken links could make a loop

struct Entry {
    std::string name;
    StairPortal::End end;
};

bool isStair(std::uint16_t objectType) { return objectType >= kFirstStairType && objectType <= kLastStairType; }

std::uint16_t typeOf(CodeSource& code, const SimObject& object) {
    const ObjectType* type = code.objectType(object.definition.guid());
    return type != nullptr ? type->definition.field(objd::field::kType) : 0;
}

bool hasPortalFunction(CodeSource& code, const ObjectType& type) {
    const auto* functions = code.objectFunctions(type);
    return functions != nullptr && kPortalFunction < functions->size() && (*functions)[kPortalFunction].action != 0;
}

} // namespace

bool isApartmentDoor(const SimObject& object) {
    constexpr std::size_t kCategoryField = 0x3B, kApartmentDoorField = 0x4B;
    constexpr std::int16_t kDoorCategory = 0x1A;
    constexpr std::uint16_t kApartmentDoorValue = 0xCC;
    return object.data[kCategoryField] == kDoorCategory && object.definition.field(kApartmentDoorField) == kApartmentDoorValue;
}

bool portalLetsThrough(Vm& vm, SimObject& sim, const SimObject& part, std::uint32_t group, std::uint16_t check,
                       std::span<const std::int16_t> params) {
    constexpr std::size_t kPersonTypePersonData = 0x20, kInteractionAutonomousPersonData = 0xA6;
    constexpr std::int16_t kApartmentNeighbor = 8;
    constexpr std::size_t kFromSlot = 6, kToSlot = 7;
    // BUGFIX: an apartment door lets a neighbor out only for an interaction that isn't autonomous, or
    // from the room just inside the door. The building sends a visiting neighbor home with an autonomous
    // one, so from any other room it never got out and stood there with its needs running down. On
    // the way out (from routing slot 1 to 0) the interaction doesn't count as autonomous here. Locks and
    // the door's other rules still hold.
    const bool leaving = sim.personData[kPersonTypePersonData] == kApartmentNeighbor && params.size() > kToSlot &&
                         params[kFromSlot] == 1 && params[kToSlot] == 0 && isApartmentDoor(part);
    const std::int16_t autonomous = sim.personData[kInteractionAutonomousPersonData];
    if (leaving) {
        sim.personData[kInteractionAutonomousPersonData] = 0;
    }
    const RunResult r = vm.runEvent(sim, group, check, part.id, params, true);
    sim.personData[kInteractionAutonomousPersonData] = autonomous;
    return r.outcome == Outcome::True;
}

std::uint32_t portalSeat(CodeSource& code, const SimObject& part, const slot::Entry& slot) {
    constexpr std::uint32_t kFlags = kTargetNamed | kInContainerSlot;
    const ObjectType* type = code.objectType(part.definition.guid());
    if (type == nullptr || (slot.routingFlags & kFlags) != kFlags || !isBoneSlot(slot)) {
        return 0;
    }
    const auto nameOf = [&](std::int32_t bone) {
        const auto text = bone >= 0 ? code.dataName(type->group, kModelBones, static_cast<std::size_t>(bone)) : std::nullopt;
        return text ? slotJointNames(*text).front() : std::string();
    };
    const std::string name = nameOf(slot.bone);
    for (std::size_t i = 0; !name.empty() && i < type->containerSlotEntries.size() && i < 0xFFFF; ++i) {
        if (nameOf(type->containerSlotEntries[i].bone) == name) {
            return seatKey(part.id, static_cast<std::int16_t>(i));
        }
    }
    return 0;
}

PortalPace portalPace(CodeSource& code, const World& world, std::int16_t entryPart, std::int32_t entrySlot) {
    constexpr std::uint32_t kStopsBefore = 1u << 22, kStartsAfter = 1u << 23;
    const SimObject* part = world.find(entryPart);
    const ObjectType* type = part != nullptr ? code.objectType(part->definition.guid()) : nullptr;
    if (type == nullptr || entrySlot < 0 || static_cast<std::size_t>(entrySlot) >= type->routingSlots.size()) {
        return {};
    }
    const std::uint32_t flags = type->routingSlots[static_cast<std::size_t>(entrySlot)].routingFlags;
    if ((flags & kTargetNamed) == 0) {
        return {};
    }
    return {(flags & kStopsBefore) == 0, (flags & kStartsAfter) == 0};
}

std::string partnerSlotName(std::string_view name) {
    static constexpr std::pair<std::string_view, std::string_view> kSwaps[] = {
        {"_bottom", "_top"}, {"_top", "_bottom"}, {"_nw", "_se"}, {"_se", "_nw"}, {"_ne", "_sw"},
        {"_sw", "_ne"},      {"_n", "_s"},        {"_s", "_n"},   {"_e", "_w"},   {"_w", "_e"},
    };
    for (const auto& [from, to] : kSwaps) {
        if (name.size() > from.size() && name.substr(name.size() - from.size()) == from) {
            return std::string(name.substr(0, name.size() - from.size())) + std::string(to);
        }
    }
    return {};
}

namespace {

// A modular stair's top part brings its last part down (the chain of object data 0x50).
const SimObject* lastDown(const World& world, const SimObject& top) {
    const SimObject* at = &top;
    for (int i = 0; i < kMostStairParts && at->data[kNextDownField] != 0; ++i) {
        const SimObject* next = world.find(at->data[kNextDownField]);
        if (next == nullptr || next == &top) {
            break;
        }
        at = next;
    }
    return at;
}

// Where a Sim stands at routing slot `index` of `part`. None for a slot the part lacks and for one
// whose bone the model lacks.
std::optional<StairPortal::End> slotEnd(const World& world, CodeSource& code, const SimObject& part, std::int16_t index) {
    const ObjectType* type = code.objectType(part.definition.guid());
    if (type == nullptr || index < 0 || static_cast<std::size_t>(index) >= type->routingSlots.size()) {
        return std::nullopt;
    }
    const slot::Entry& slot = type->routingSlots[static_cast<std::size_t>(index)];
    std::optional<ModelBone> joint;
    if (isBoneSlot(slot)) {
        const auto text = slot.bone >= 0 ? code.dataName(type->group, kModelBones, static_cast<std::size_t>(slot.bone)) : std::nullopt;
        joint = text ? modelJoint(world, part, slotJointNames(*text).front()) : std::nullopt;
    }
    const auto spot = routingSlotTarget(part, slot, joint);
    if (!spot) {
        return std::nullopt;
    }
    return StairPortal::End{static_cast<float>(spot->x) / 65536.0f, static_cast<float>(spot->y) / 65536.0f, part.level, part.id, index,
                            spot->facing, portalSeat(code, part, slot)};
}

// A part can also lead to another object, as an elevator does to the next floor's and a sectional
// sofa to its neighbour. Scripts keep two such links, each in five fields of object data: the part's
// own slot, the other object's slot, its id and its GUID (low word first). A link to an object since
// deleted, or whose id another type took, leads nowhere.
void addObjectLink(const World& world, CodeSource& code, const SimObject& part, std::size_t field, std::vector<std::pair<StairPortal::End, StairPortal::End>>& out) {
    const std::int16_t* link = part.data.data() + field;
    const SimObject* other = link[2] > 0 ? world.find(link[2]) : nullptr;
    const std::uint32_t guid = static_cast<std::uint16_t>(link[3]) | static_cast<std::uint32_t>(static_cast<std::uint16_t>(link[4])) << 16;
    if (other == nullptr || other->definition.guid() != guid || other->x == kOffLot || other->y == kOffLot) {
        return;
    }
    const auto from = slotEnd(world, code, part, link[0]);
    const auto to = slotEnd(world, code, *other, link[1]);
    if (from && to) {
        out.emplace_back(*from, *to);
    }
}

// When all parts of a door name an end, the part nearest to its slot owns it, the first of equals.
bool ownsDoorEnd(const World& world, CodeSource& code, const std::vector<const SimObject*>& group, const SimObject& part, std::size_t index) {
    if (group.size() == 1) {
        return true;
    }
    constexpr float kRounding = 1e-5f;
    const SimObject* nearest = nullptr;
    float least = 0;
    for (const SimObject* other : group) {
        const ObjectType* type = code.objectType(other->definition.guid());
        if (type == nullptr || index >= type->routingSlots.size() || !hasPortalFunction(code, *type)) {
            continue;
        }
        const slot::Entry& slot = type->routingSlots[index];
        float x = slot.x, y = slot.y;
        if (isBoneSlot(slot)) {
            const auto text = slot.bone >= 0 ? code.dataName(type->group, kModelBones, static_cast<std::size_t>(slot.bone)) : std::nullopt;
            const auto joint = text ? modelJoint(world, *other, slotJointNames(*text).front()) : std::nullopt;
            if (!joint) {
                continue;
            }
            x = joint->x;
            y = joint->y;
        }
        const float distance = std::hypot(x, y);
        if (nearest == nullptr || distance < least - kRounding) {
            nearest = other;
            least = distance;
        }
    }
    return nearest == &part;
}

// The ways through one stair or door: the slot pairs of its parts (`group`, the same lead).
void addPortals(const World& world, CodeSource& code, std::int16_t lead, std::vector<const SimObject*> group,
                std::vector<StairPortal>& out) {
    std::sort(group.begin(), group.end(), [](const SimObject* a, const SimObject* b) { return a->id < b->id; });
    std::vector<const SimObject*> parts;
    for (const SimObject* part : group) {
        parts.push_back(part);
        if (typeOf(code, *part) == kStairPortalType) {
            if (const SimObject* end = lastDown(world, *part); end != part) {
                parts.push_back(end);
            }
        }
    }
    std::vector<Entry> entries;
    std::vector<std::pair<std::string, std::string>> pairs;
    std::vector<std::pair<StairPortal::End, StairPortal::End>> links;
    const auto known = [&](const std::string& name) {
        return std::any_of(entries.begin(), entries.end(), [&](const Entry& e) { return e.name == name; });
    };
    for (const SimObject* part : parts) {
        const ObjectType* type = code.objectType(part->definition.guid());
        if (type == nullptr) {
            continue;
        }
        const std::uint16_t kind = type->definition.field(objd::field::kType);
        // Only stairs and doors pair slots by their names' suffixes. Any other object counts the slots
        // that name their target alone: a sectional sofa's check knows its ways by those.
        const bool pairsBySuffix = isStair(kind) || kind == kDoorType;
        for (std::size_t i = 0; i < type->routingSlots.size(); ++i) {
            const slot::Entry& slot = type->routingSlots[i];
            if (!isBoneSlot(slot) || slot.bone < 0) {
                continue;
            }
            const auto text = code.dataName(type->group, kModelBones, static_cast<std::size_t>(slot.bone));
            if (!text) {
                continue;
            }
            const auto names = slotJointNames(*text);
            const std::string& own = names.front();
            const bool targetNamed = (slot.routingFlags & kTargetNamed) != 0;
            if (own.empty() || (!targetNamed && !pairsBySuffix)) {
                continue;
            }
            if (!targetNamed && known(own)) {
                if (kind == kDoorType && ownsDoorEnd(world, code, group, *part, i)) {
                    if (const auto end = slotEnd(world, code, *part, static_cast<std::int16_t>(i))) {
                        StairPortal::End& taken = std::ranges::find(entries, own, &Entry::name)->end;
                        const std::int32_t slotNumber = taken.slot;
                        taken = *end;
                        taken.slot = slotNumber;
                    }
                }
                continue;
            }
            if (!known(own)) {
                const auto joint = modelJoint(world, *part, own);
                const auto spot = joint ? routingSlotTarget(*part, slot, joint) : std::nullopt;
                const std::uint32_t seat = portalSeat(code, *part, slot);
                if (!spot || (targetNamed && (slot.routingFlags & kInContainerSlot) != 0 && seat == 0)) {
                    continue;
                }
                entries.push_back({own, {static_cast<float>(spot->x) / 65536.0f, static_cast<float>(spot->y) / 65536.0f, part->level,
                                         part->id, static_cast<std::int32_t>(i), spot->facing, seat}});
            }
            if (targetNamed) {
                if (names.size() > 1 && !names[1].empty()) {
                    pairs.emplace_back(own, names[1]);
                }
            } else if (auto partner = partnerSlotName(own); !partner.empty()) {
                pairs.emplace_back(own, std::move(partner));
            }
        }
    }
    for (const SimObject* part : group) {
        addObjectLink(world, code, *part, kFirstLinkField, links);
        addObjectLink(world, code, *part, kSecondLinkField, links);
    }
    const auto find = [&](const std::string& name) -> const Entry* {
        for (const Entry& e : entries) {
            if (e.name == name) {
                return &e;
            }
        }
        return nullptr;
    };
    for (const auto& [a, b] : pairs) {
        const Entry* ea = find(a);
        const Entry* eb = find(b);
        if (ea != nullptr && eb != nullptr && ea != eb) {
            links.emplace_back(ea->end, eb->end);
        }
    }
    for (const auto& [a, b] : links) {
        const SimObject* part = world.find(a.part);
        const ObjectType* type = part != nullptr ? code.objectType(part->definition.guid()) : nullptr;
        if (type == nullptr || !hasPortalFunction(code, *type)) {
            continue;
        }
        StairPortal p;
        p.owner = lead;
        p.from = a;
        p.to = b;
        p.forward = true;
        // On stairs and doors the end whose slot is the part's first is where the way starts, and with
        // neither it goes both ways. Any other object's pair leads only from the slot naming its
        // partner, so the way back needs a pair of its own.
        const std::uint16_t kind = type->definition.field(objd::field::kType);
        if (isStair(kind) || kind == kDoorType) {
            p.twoWay = a.slot != 0 && b.slot != 0;
            if (b.slot == 0 && a.slot != 0) {
                std::swap(p.from, p.to);
                std::swap(p.forward, p.backward);
            }
        }
        const auto again = std::find_if(out.begin(), out.end(), [&](const StairPortal& q) {
            return q.owner == p.owner && q.from.part == p.from.part && q.from.slot == p.from.slot && q.to.part == p.to.part &&
                   q.to.slot == p.to.slot;
        });
        if (again != out.end()) {
            again->forward = again->forward || p.forward;
            again->backward = again->backward || p.backward;
        } else {
            out.push_back(p);
        }
    }
}

} // namespace

bool isStairOrPortal(CodeSource& code, const SimObject& object) {
    const ObjectType* type = code.objectType(object.definition.guid());
    if (type == nullptr || object.isPerson()) {
        return false;
    }
    const std::uint16_t kind = type->definition.field(objd::field::kType);
    return isStair(kind) || (kind != kDoorType && hasPortalFunction(code, *type));
}

std::vector<StairPortal> stairPortals(const World& world, CodeSource& code) {
    // The parts of stairs and other portal objects by their lead, in id order.
    std::map<std::int16_t, std::vector<const SimObject*>> stairs;
    world.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& o) {
        if (!o.removed && o.x != kOffLot && o.y != kOffLot && isStairOrPortal(code, o)) {
            stairs[o.data[kLeadField] != 0 ? o.data[kLeadField] : o.id].push_back(&o);
        }
        return false;
    });
    std::vector<StairPortal> out;
    for (auto& [lead, group] : stairs) {
        addPortals(world, code, lead, std::move(group), out);
    }
    return out;
}

std::vector<StairPortal> doorPortals(const World& world, CodeSource& code, const SimObject& lead) {
    std::vector<const SimObject*> parts;
    world.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& o) {
        const bool ofLead = o.id == lead.id || o.data[kLeadField] == lead.id;
        if (ofLead && !o.isPerson() && !o.removed && o.x != kOffLot && o.y != kOffLot) {
            parts.push_back(&o);
        }
        return false;
    });
    std::vector<StairPortal> out;
    addPortals(world, code, lead.id, std::move(parts), out);
    return out;
}

} // namespace ts2::sim
