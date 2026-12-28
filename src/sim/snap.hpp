#pragma once

#include "formats/slot.hpp"
#include "sim/code_source.hpp"
#include "sim/world.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace ts2::sim {

// Where Snap puts an object, and which of its checks apply.
struct SnapTarget {
    std::int32_t x = 0;  // 1/65536 tiles, as objects keep their position
    std::int32_t y = 0;
    std::int32_t level = 1;
    std::optional<std::int16_t> facing;  // none: the object keeps its own
    bool checkRoom = true;   // the same-room check (a slot skips it with flag bit 11)
    bool checkWalls = true;  // the wall check along the way (a slot skips it with flag bit 19)
};

// Whether the slot sits at a bone of its object's model (flag word 0x20000) instead of its offset.
bool isBoneSlot(const slot::Entry& slot);

// The spot routing slot `slot` of `owner` stands for: the slot's offset, or for a bone slot the
// bone's place in the model, turned with the owner's facing, on the owner's level, facing the slot's
// (or bone's) way when its flag bit 12 says so. A Sim of `radius` (see routingRadius) gets a spot that
// much further out. None for a bone slot without `bone` and for spots far beyond any lot.
[[nodiscard]] std::optional<SnapTarget> routingSlotTarget(const SimObject& owner, const slot::Entry& slot,
                                                          const std::optional<ModelBone>& bone = std::nullopt, float radius = 0);

// How much further from a slot's owner a pet stands than the slot says, in tiles, 0 for anything else.
[[nodiscard]] float routingRadius(const SimObject& object);

// `radius` as `slot` takes it: 0 with flag bit 29, inward (negative) with bit 28.
[[nodiscard]] float slotPush(const slot::Entry& slot, float radius);

// The facing a bone slot's bone gives a Sim on it: the owner's facing turned by the bone's turn, in
// steps of 45 degrees. Snap uses it with the slot's flag bit 12. A route to a bone slot always ends
// in it.
[[nodiscard]] std::int16_t boneSlotFacing(const SimObject& owner, const ModelBone& bone);

enum class SnapRefusal {
    None,
    NearWall,      // a Sim's spot is too close to a wall: placement code 8
    OffLot,        // the room check is on and the spot is off the lot: placement code 2
    NotSameRoom,
    WallInTheWay,  // a wall crosses the straight line there
};
// The checks Snap makes before moving `object` to `target` (see placementCode for the placement
// test). First a Sim without person data 0x44 bit 0x04 may not stand within 0.3 tiles of a wall
// piece on the spot's own tile (World::nearWalls). A piece with a door in it counts only within 0.3
// tiles of either end, so a Sim may stand in a doorway. Then come the room and wall-crossing checks.
SnapRefusal snapRefusal(const World& world, const SimObject& object, const SnapTarget& target);

// `level` 1 is the ground. A diagonal piece has no door, as its two sides are the same tile.
bool doorInPiece(const World& world, int x, int y, std::int32_t level, std::uint8_t side);

// Moves `object` to `target`. Its footprint is marked as changed. What sits in its slots and the
// other parts of a multi-tile object move with it (see moveContents and moveParts).
void snapTo(World& world, SimObject& object, const SnapTarget& target);
// Takes `object` out of the world with its other parts and what sits in its slots. It is in no room
// then (object data 0x1D -1).
void leaveLot(World& world, SimObject& object);

// Puts what sits in `container`'s slots, and what sits in theirs, at the container's place and
// level, as the game keeps a passenger at its car's place while the car drives.
void moveContents(World& world, const SimObject& container, int depth = 0);

// Takes an object out of the slot it is in, if any: the container's slot is emptied when it holds
// the object, and the object's data 2 and 3 become 0 and -1. Its place stays.
void takeOutOfSlot(World& world, SimObject& object);

[[nodiscard]] std::int16_t slotHolder(const World& world, const SimObject& object);

// Whether the game's locked-tile test refuses `object` at `target`: a tile the lot's locked-tile
// grid marks (the street and sidewalk) refuses it, and one it doesn't mark refuses an object with
// bit 0x400 of its data 0x28, which needs such a tile. Each part of a multi-tile object is tested at
// its own spot by its own bit. Bit 0x40 of the object's data 0x2A lets it anywhere. Not done yet:
// objects tested by their footprint's corners instead (OBJD field 0x4E and others). The refusal's
// placement code is 2 at a marked tile and 0, with no message, for an object that needs one.
[[nodiscard]] std::optional<std::int16_t> lockedTileRefusal(const World& world, const SimObject& object, const SnapTarget& target);

// Puts `object` into container slot `slot` of `container`, checked by the caller: out of its old
// slot and the world's tiles, at the container's place and level, facing the slot's way (the
// container's facing turned as the slot's bone is, to the nearest compass direction). A stair part's
// slots face up or down the stair this way.
void putInSlot(World& world, CodeSource& code, SimObject& object, SimObject& container, std::int16_t slot);

// Why the game's slot test refuses `object` in container slot `slot` of `container`, none when it
// takes it: 0x11 a multi-tile object, 0x0E no such slot, 0x0C another object holds the slot or the
// object holds the container, 0x0F container data 0x1C below the object's data 0x1B, 0x25 a slot
// kind the object's allowed heights (object data 4) don't include. The container's OBJf entry 0x34,
// which may refuse it too, is left to the caller.
[[nodiscard]] std::optional<std::int16_t> containerSlotRefusal(const World& world, const ObjectType* containerType, const SimObject& object,
                                                               const SimObject& container, std::int16_t slot);

// Removes what the slots of each removed object hold, and what theirs hold, as the game's delete
// does. One kept for an inventory loses what it holds too, as leftovers put in the fridge do. A Sim in the slot of an NPC template or a family-tree-only Sim (OBJD types 0x10 and 0x11)
// is taken out and given to `resetSim` instead.
void removeSlotContents(World& world, const std::function<void(SimObject&)>& resetSim);

// Where one part of a multi-tile object goes.
struct PartSpot {
    std::int16_t id = 0;
    std::int32_t x = kOffLot;  // kOffLot when the part would land off the lot
    std::int32_t y = kOffLot;
    std::int32_t level = 1;
    std::int16_t facing = 0;
};
// How many tiles a part of a multi-tile object stands from another, `moved`, when both face `facing`
// (0, 2, 4 or 6).
[[nodiscard]] std::array<int, 2> partOffset(const SimObject& moved, const SimObject& part, std::int16_t facing);
// Where the other parts of `moved`'s multi-tile object go when `moved` stands at `at`, as the game
// moves a multi-tile object as one: each at its offset from `moved`, turned with the facing, which
// they all take. A part's offset is its sub-index x and y (OBJD field 0x0B) and its storey (field
// 0x38). Empty for an object of one tile. Diagonal facings are not known yet and give none.
[[nodiscard]] std::vector<PartSpot> partSpots(const World& world, const SimObject& moved, const SnapTarget& at);

// Puts the other parts of `moved`'s multi-tile object where they belong around it (see partSpots).
// A part landing off the lot goes out of the world.
void moveParts(World& world, const SimObject& moved);

// The game's placement code when Snap's placement test refuses `object` at `target`, none when it
// passes: every part of a multi-tile object is tested at its own spot, in turn. 2: the spot is off
// the lot. 0x0C: another object or a Sim is in the way. A placed Sim is tested only with `testSim`,
// as a walking Sim's place is (see LotSimulation::placeTest), the way Find Location For's search and
// the Sim reset test it. Snap tests a Sim by its own rules (see World::snapBlocker).
// Other objects must stay `border` tiles clear of it.
[[nodiscard]] std::optional<std::int16_t> placementCode(const World& world, const SimObject& object, const SnapTarget& target,
                                                        bool testSim = false, float border = 0);

// The whole placement test: placementCode, then the ground, wall and room rules on every part
// (World::objectFits). A Sim is tested by placementCode alone.
[[nodiscard]] bool passesPlacementTest(const World& world, const SimObject& object, const SnapTarget& target, float border = 0);

} // namespace ts2::sim
