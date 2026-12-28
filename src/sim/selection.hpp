#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace ts2::sim {

class CodeSource;
class World;
struct SimObject;

// Whether the player can select this Sim: bit 0 of Selection Flags (person data 0x9E), or for a
// Sim with a person type (person data 0x20) bit 3 too.
bool isSelectable(const SimObject& sim);

// Whether control passes over this Sim: bit 1 of Selection Flags, which a baby has. The game also
// disables the Sim's household thumbnail while it is set, so clicking it does nothing.
bool passedOver(const SimObject& sim);

// A human (person data 0xBA at 0) with Selection Flags bit 3 and person data 0x54 bit 11 clear.
bool obeysPlayer(const SimObject& sim);

// The lot's selectable Sims in the order the game passes control in: humans before pets (person
// data 0xBA), then the larger life stage (person data 0x3A) x 1000 - days left (0x5B) + the stage's
// length (0x9C) first, then catalog names (line 0 of the catalog strings) A to Z, then the higher GUID.
std::vector<std::int16_t> selectionOrder(World& world, CodeSource& code);

// The Sim control passes to after the selected one (global 3): the next in selection order that
// Selection Flags bit 1 doesn't pass over, starting again from the first after the last. From the
// first when no Sim is selected, and 0 when none can be.
std::int16_t nextSelected(World& world, CodeSource& code, std::span<const std::int16_t> globals);

// The game's check after every lot update: when no Sim is selected (global 3), or the selected one
// isn't selectable or has Selection Flags bit 1, control passes to the next Sim in selection order
// that lacks bit 1, from the start when there is no selected Sim. A Sim moved in fresh has never been
// selected, so this picks the first Sim of a new household.
void keepSelection(World& world, CodeSource& code, std::span<std::int16_t> globals);

// Bit 0 of person data 0x9F, on a Sim with object data 0x22 at 0.
bool keepsPlayGoing(const World& world);

// Motive 11, the sleep state, is not below 0.
bool anyoneAwake(const World& world);

// The speed before is kept in global 0x12. It speeds up only once, so a speed the player picks
// meanwhile stays.
void speedThroughSleep(const World& world, std::span<std::int16_t> globals);

// Whether the queue shows an interaction with this picture: the object type `guid` when it is set,
// else the object `object`. With neither it leaves the interaction out.
bool queueShows(const World& world, std::int16_t object, std::uint32_t guid);

// Marks the interactions the selected Sim's queue (global 3) shows as having their name shown (see
// QueuedInteraction::nameShown). Run after every lot update and before a save, as the game's queue
// reads the names even while paused.
void markShownNames(World& world, std::span<const std::int16_t> globals);

} // namespace ts2::sim
