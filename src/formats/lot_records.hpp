#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

// Small records the game rewrites on every save, as it writes them, so they can be written back.
// Each lot record starts with 64 zero bytes. What most of their fields hold is not known yet, so
// they are kept as numbers (floats as their bits). Each reader is empty for another type or
// version, a name that is not all zeros, a flag other than 0 or 1, a length written longer than
// needed, or bytes cut short or left over.
namespace ts2::lotrecords {

using Word = std::uint32_t;

// The lot's house record (HOUS 0x484F5553, version 0x55): a number, then text.
constexpr std::uint32_t kHouseType = 0x484F5553;
struct House {
    Word value = 0;
    std::string text;
};
std::optional<House> readHouse(std::span<const std::uint8_t> data);
std::vector<std::uint8_t> writeHouse(const House& house);

// Pair tables (0xACE46235, version 1): a number, then pairs of numbers or, in other instances, pairs
// of texts, in the order of the game's own map.
constexpr std::uint32_t kPairTableType = 0xACE46235;
struct PairTable {
    Word value = 0;
    bool texts = false;
    std::vector<std::pair<Word, Word>> numbers;
    std::vector<std::pair<std::string, std::string>> textPairs;
};
// `texts` says which kind the instance holds.
std::optional<PairTable> readPairTable(std::span<const std::uint8_t> data, bool texts);
std::vector<std::uint8_t> writePairTable(const PairTable& table);

// Tables of fixed-size entries (version 1): 0x0C900FDB with nine numbers per entry, 0x916DA14D (the
// curved pool corners) with four.
constexpr std::uint32_t kNineWordTableType = 0x0C900FDB;
constexpr std::uint32_t kFourWordTableType = 0x916DA14D;
struct WordTable {
    std::uint32_t type = kFourWordTableType;
    std::vector<Word> words;  // entry after entry
};
std::size_t entryWords(std::uint32_t type);  // 0 for another type
std::optional<WordTable> readWordTable(std::span<const std::uint8_t> data);
// Throws std::runtime_error for another type or words that do not make whole entries.
std::vector<std::uint8_t> writeWordTable(const WordTable& table);

// The vertex layer (cVertexLayer 0xCB4387A1, version 1): points like the fence posts' with a level,
// a place and a number.
constexpr std::uint32_t kVertexLayerType = 0xCB4387A1;
struct Vertex {
    std::int32_t level = 0;
    Word x = 0;
    Word y = 0;
    Word value = 0;
};
std::optional<std::vector<Vertex>> readVertexLayer(std::span<const std::uint8_t> data);
std::vector<std::uint8_t> writeVertexLayer(const std::vector<Vertex>& vertices);

// How the player left a lot. The defaults are those of a lot without the record.
constexpr std::uint32_t kViewRecordType = 0x8B0C79D6;
constexpr std::uint32_t kViewRecordInstance = 2;
constexpr std::uint32_t kViewRecordVersion = 3;
struct ViewRecord {
    bool paused = false;        // not a pause by a dialog or Buy mode
    std::int32_t storey = 0;    // from the ground storey
    std::int32_t wallMode = 1;  // 0 walls down, 1 cutaway, 2 walls up, 3 walls up with the roofs
    bool operator==(const ViewRecord&) const = default;
};
// Version 2 has one more number at the end, which is dropped.
std::optional<ViewRecord> readViewRecord(std::span<const std::uint8_t> data);
std::vector<std::uint8_t> writeViewRecord(const ViewRecord& record);

// An object's routing aggregate (cTSRoutingObjectAggregate 0xBC66BAEC, version 6, instance = object
// id): a packed number, a float, four 16-bit values when a flag is set, a list of 16-bit values, then
// the objects in it, a Sim's routes in progress (see RouteObject). The four values are the pause
// along the route asked for by Generic Sims Call 0x43: the caller's id, then the caller's temps 1
// to 3. Other versions come from older games. A record with more than kMostRoutes objects is not read.
constexpr std::uint32_t kRoutingAggregateType = 0xBC66BAEC;
// A limit against broken files. A Sim is on one route, rarely two.
constexpr std::size_t kMostRoutes = 16;
struct RoutingAggregate {
    Word packed = 0;  // a 16-bit number, with bit 16 set by a flag
    Word value = 0;   // a float
    std::optional<std::array<std::uint16_t, 4>> extra;
    std::vector<std::uint16_t> list;
    std::int32_t objects = 0;
    std::vector<std::uint8_t> objectBytes;  // what the game wrote for them
};
std::optional<RoutingAggregate> readRoutingAggregate(std::span<const std::uint8_t> data);
// Throws std::runtime_error for more than kMostRoutes objects or object bytes when there are none.
std::vector<std::uint8_t> writeRoutingAggregate(const RoutingAggregate& aggregate);

// A route in progress, the object a routing aggregate holds (version 3). The slot is an entry of the
// target's SLOT for 0-999, a global slot from 1000, and a slot the primitive made when negative.
// The walk numbers and time are the walk's state when saved. Tree, owner, owner2 and node place the
// routing primitive that runs the route (owner2 is the owner again, or the Sim).
struct RouteObject {
    std::int16_t sim = 0, target = 0, other = 0;
    std::int16_t slot = 0;
    std::vector<std::uint8_t> madeSlot;  // 11 bytes when slot is negative
    std::int16_t helper = 0;
    std::uint8_t flagA = 0, flagB = 0;
    std::array<float, 4> walk{};
    std::uint32_t time = 0;
    std::uint16_t tree = 0;
    std::int16_t owner = 0, owner2 = 0;
    std::uint16_t node = 0;
};
std::optional<RouteObject> readRouteObject(std::span<const std::uint8_t> data);
// The first started comes first. None when one doesn't read or bytes are left over.
std::optional<std::vector<RouteObject>> readRouteObjects(const RoutingAggregate& aggregate);
// Throws std::runtime_error for a made slot whose bytes are not 11 long, or bytes given for another slot.
std::vector<std::uint8_t> writeRouteObject(const RouteObject& route);
// The 11 bytes of a slot Go To Relative Position made, from its routing flags (bits 0-7 the sides,
// 0x4000 failure trees, 0x8000 other levels), its distance and its end facing (-3 any, -2 facing the
// object, 0-7 a side): the two flags, whether it has no sides (on top of the object), the sides, the
// distance, whether the facing is "facing the object", whether it is "any", then the facing.
std::vector<std::uint8_t> madeSlotBytes(std::uint32_t flags, float distance, std::int8_t facing);

// The lot's SG system record (cTSSGSystem 0xBA353CE1, version 4): three numbers, then pairs of numbers, one
// pair per item of the game's list. The first is the lot's clock in milliseconds, which the times of saved
// clips go by.
constexpr std::uint32_t kSgSystemType = 0xBA353CE1;
struct SgSystem {
    std::array<Word, 3> values{};
    std::vector<std::pair<Word, Word>> pairs;
};
std::optional<SgSystem> readSgSystem(std::span<const std::uint8_t> data);
std::vector<std::uint8_t> writeSgSystem(const SgSystem& system);

// A character file's archive counter (0x0F9F0C21, instance 0): the version 4, then the highest
// instance its object archive records (0x4F6FD33D) use. Unlike the lot's records it has no zero
// bytes first. The game writes it on every load and save of a Sim with archived inventory.
constexpr std::uint32_t kArchiveCounterType = 0x0F9F0C21;
std::optional<std::uint32_t> readArchiveCounter(std::span<const std::uint8_t> data);
std::vector<std::uint8_t> writeArchiveCounter(std::uint32_t lastArchive);

// The neighborhood's Sim DNA index (0x2C310F46, instance 0): the version 1, then the instance of
// every Sim DNA record (0xEBFEE33F) in the package, in ascending order. It has no zero bytes first.
constexpr std::uint32_t kDnaIndexType = 0x2C310F46;
// Empty for another version, instances not strictly ascending, or bytes cut short or left over.
std::optional<std::vector<std::uint32_t>> readDnaIndex(std::span<const std::uint8_t> data);
// Throws std::runtime_error for instances not strictly ascending or too many to write.
std::vector<std::uint8_t> writeDnaIndex(const std::vector<std::uint32_t>& instances);

// The neighborhood's 0xCC2A6A34 record (version 0xCB): one 16-bit value. Like the counter, it has no
// zero bytes first.
constexpr std::uint32_t kShortRecordType = 0xCC2A6A34;
std::optional<std::uint16_t> readShortRecord(std::span<const std::uint8_t> data);
std::vector<std::uint8_t> writeShortRecord(std::uint16_t value);

// The number a neighborhood's next outing group gets, 4 bytes on their own.
constexpr std::uint32_t kGroupCounterType = 0x0FDFB4F5;
std::optional<std::int32_t> readGroupCounter(std::span<const std::uint8_t> data);
std::vector<std::uint8_t> writeGroupCounter(std::int32_t value);

// The neighborhood's TATT record (0x54415454, version 0x55): lists of 16-bit values, each under a
// number, in the order of the game's own map.
constexpr std::uint32_t kKeyedListsType = 0x54415454;
struct KeyedLists {
    std::vector<std::pair<Word, std::vector<std::uint16_t>>> lists;
};
std::optional<KeyedLists> readKeyedLists(std::span<const std::uint8_t> data);
// Throws std::runtime_error for a list too long to write.
std::vector<std::uint8_t> writeKeyedLists(const KeyedLists& lists);

// The neighborhood's 0xAC8A7A2E record (version 10, no zero bytes first, texts with 32-bit lengths as
// the neighborhood package writes them): the neighborhood's id ("N001"), its number (unique in the
// save folder), its type (1 main, 2 university, 3 downtown, 4 suburb, 5 to 7 vacation), the template
// a sub-neighborhood was made from ("P001", empty for a main one), whether it was left at night, the
// newest pack of the game that wrote it, the pack it came with and numbers not known yet.
// readNeighborhoodInfo also reads older versions, which end sooner and get the game's defaults for the
// fields they lack.
constexpr std::uint32_t kNeighborhoodInfoType = 0xAC8A7A2E;
struct NeighborhoodInfo {
    std::string id;
    std::int32_t value1 = 0;
    Word value2 = 0;
    std::string linked;
    Word value3 = 0;  // 1 at night
    Word products = 0;  // the newest pack of the game that wrote it (17, Mansion & Garden Stuff, for the Ultimate Collection)
    Word value4 = 0;
    Word value5 = 0;
    std::array<std::uint8_t, 4> bytes{};
};
std::optional<NeighborhoodInfo> readNeighborhoodInfo(std::span<const std::uint8_t> data);
std::vector<std::uint8_t> writeNeighborhoodInfo(const NeighborhoodInfo& info);

} // namespace ts2::lotrecords
