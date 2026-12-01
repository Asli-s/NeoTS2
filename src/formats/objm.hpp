#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ts2::objm {

struct ObjectMap {
    std::uint32_t unknown = 0;
    std::uint32_t version = 0;
    // Object id -> index of its entry in the lot's object type table (objt).
    std::unordered_map<std::uint32_t, std::uint32_t> typeIndexByObject;
    // The object ids in the order the list holds them, which is the order of the game's object list.
    std::vector<std::uint32_t> order;
    // The ticks each object id still waits before its thread runs again (index id - 1), as a Sleep
    // left it when the lot was saved. Negative or 0 when it doesn't wait. Empty when the map has none.
    std::vector<std::int16_t> waitTicks;
};

// Reads the object list at the start of an ObjM resource and the wait table after it. Each wait
// entry's second value is not known yet.
ObjectMap parse(std::span<const std::uint8_t> data);

// ObjM instance 2: the lot's staircases, each number with the object ids of its pieces.
struct ObjectGroups {
    std::uint32_t version = 0;
    std::map<std::uint32_t, std::vector<std::uint16_t>> objectsByKey;
};

ObjectGroups parseGroups(std::span<const std::uint8_t> data);

// The version of instance 1 the game writes. It reads older ones and saves them as this.
constexpr std::uint32_t kWrittenVersion = 0xD8;
constexpr std::uint32_t kGroupsWrittenVersion = 2;

// A script waiting for a message: the object running it and the tree's name.
struct Subscriber {
    std::int32_t object = 0;
    std::string tree;
};

struct Subscription {
    std::uint32_t message = 0;
    std::vector<Subscriber> subscribers;
};

// Every field of instance 1 as the game writes it, to be written back.
struct MapRecord {
    std::array<std::uint8_t, 64> header{};
    // Each object in the lot's list order: its id and its entry in the object type table.
    std::vector<std::pair<std::int32_t, std::int32_t>> objects;
    // The wait table by object id from 1. An id with no object holds 0.
    std::vector<std::uint32_t> waits;
    std::int32_t waitsWithObject = 0;  // how many of those ids had an object
    std::vector<std::int32_t> buildBuyBlockers;  // objects keeping build and buy mode closed, as listed
    std::string text;  // from the simulator, empty in every save seen
    std::vector<Subscription> subscriptions;
    // The version it was read at. The objects' records of the lot are at the same version.
    std::uint32_t version = 0;
    // Read at a version that saves no subscriptions, so the list is empty however many the lot's
    // scripts made since it loaded.
    bool upgraded = false;
};

// The version of the lots the game ships, which a lot keeps until the game first saves it.
constexpr std::uint32_t kShippedVersion = 0xAD;

// Reads instance 1 of the version the game writes or an older one (from 0x94). Versions up to 0xBE
// end before the subscriptions, and from 0xC5 they hold them. The versions in between are not
// known yet, so those are refused. Empty for another version, a first word that is not 0, a field
// the game writes as 0 that is not, or bytes cut short or left over.
std::optional<MapRecord> readMapRecord(std::span<const std::uint8_t> data);
std::vector<std::uint8_t> writeMapRecord(const MapRecord& record);

// Every field of instance 2 (version 2): each key with its list of object ids, in the order read.
struct GroupsRecord {
    std::array<std::uint8_t, 64> header{};
    std::vector<std::pair<std::int32_t, std::vector<std::uint16_t>>> groups;
};

std::optional<GroupsRecord> readGroupsRecord(std::span<const std::uint8_t> data);
std::vector<std::uint8_t> writeGroupsRecord(const GroupsRecord& record);

} // namespace ts2::objm
