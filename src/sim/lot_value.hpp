#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace ts2::sim {

class CodeSource;
class World;
struct SimObject;

// A lot's value parts in the order its SIMI saves them after the funds (see simi::LotValue). The
// game works them out again whenever it enters Live mode, also as a lot loads, at midnight and in a save.
struct LotValueParts {
    std::int32_t land = 0;
    std::int32_t furnishings = 0;
    std::int32_t buildObjects = 0;
    std::int32_t building = 0;
};

// What the parts add up to for the household playing the lot: the land, the objects and 0.8 of the
// building, its fraction dropped.
std::int32_t lotValue(const LotValueParts& parts);

// What a lot and the business on it are worth: for the lot being played (`played`) the value it last
// worked out (see LotSimulation::enterLiveMode), else the one it was saved with. In a college (`neighborhoodType` 2)
// only part of it counts. None when it can't be read.
std::optional<std::int32_t> lotWorth(const World& world, CodeSource& code, std::int16_t neighborhoodType, std::int32_t lot, bool played);

// The land's value for a lot of `width` x `depth` neighborhood tiles (10 lot tiles each) as its lot
// info gives them, with a road on each side set in `roadSides`. A road on side 0 or 2 takes a row
// off the width and one on side 1 or 3 takes a row off the depth. With w x h lot tiles left, the
// value is w x h x 0.065 rounded to the nearest whole number (halves to even), times 100, less 1000.
std::int32_t landValue(std::int32_t width, std::int32_t depth, std::uint8_t roadSides);

// An object's current value (object data 0x29), object data 0x69 when object data 0x6A has bit 1, or 0 when
// it has bit 2. Halved when it or another of its parts is broken (object data 0x0F).
std::int32_t saleValue(const SimObject& object, bool partBroken = false);

// What midnight does to an object. Its age since the birth date in object data 0x2D to 0x2F goes into
// object data 0x12 (whole years) and 0x30 (months). Then its current value (object data 0x29) falls by
// OBJD field 0x23, or 0x24 when that is 0, but not below field 0x26, unless field 0x25 is set or
// `keepsValue` is. Last, object data 0x53 counts down by one. Of a multi-tile object only the lead
// loses value and counts down, by its master's fields.
void passDay(SimObject& object, CodeSource& code, std::span<const std::int16_t> globals, bool keepsValue);

// The sale values of the lot's placed objects. Sims (type 2) and objects without a build type (OBJD
// field 0x45) whose object data 0x2B lacks bit 0x10 are furnishings. Other objects with a build type and
// modular stair pieces (type 11 or 12) are build objects. Objects off the lot, of type 7 or with bit
// 0x400 in OBJD field 0x28 are left out, and so are the parts of a multi-tile object but its lead.
struct ObjectsValue {
    std::int32_t buildObjects = 0;
    std::int32_t furnishings = 0;
    // The modular stair pieces counted. The caller adds their railings (see railingsOf).
    std::vector<std::int16_t> stairPieces;
    // Whether one of them makes the lot count as having a house: an object on a tile that isn't
    // locked whose own OBJD field 0x27, 0x28 or 0x45 isn't 0.
    bool house = false;
    bool telephone = false, baby = false, computer = false;
};
ObjectsValue objectsValue(const World& world, CodeSource& code);
// Whether an object counts among the furnishings, as above.
bool isFurnishing(const SimObject& object, CodeSource& code);

// How many railings a stair piece is charged for, by the model type its object function "Get Model
// Type" (OBJf 0x30) leaves in temp 0: one for 2 and 3, two for 4, none for the rest.
std::int32_t railingsOf(std::int16_t modelType);

} // namespace ts2::sim
