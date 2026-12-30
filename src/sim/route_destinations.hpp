#pragma once

#include "formats/slot.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>

namespace ts2::sim {

struct SimObject;
struct Walking;
class WallTiles;
class World;

// When a Sim has to make way for another (it is asked to move, or it steps aside itself), the router
// makes a "Destination - For Go Here & Shoo" object where the moving Sim stands and gives it a
// routing slot of its own in place of the type's slot 0. The moving Sim then walks to that slot.

// The routing slot for `mover` making way for `other`, none for other modes:
//   mode 1  1 to 3 tiles away (best 1), in directions 1, 2, 6 and 7 of the destination's facing.
//   mode 2  the same, 1 to 6 tiles away, without the wall sides, for a Sim Snap asks to move.
//   mode 0  a 0.0625 to 0.3 tile sidestep on `other`'s forward diagonal, on the mover's side, ending
//           facing `other`. None when `other` is off the lot or over 2 tiles away.
std::optional<slot::Entry> makeWaySlot(int mode, const SimObject& mover, const SimObject& other);

// The most destinations one Sim keeps at once. Another is refused while it has this many.
inline constexpr std::size_t kMaxDestinations = 16;

// Removes the destinations `owner` made that nothing uses any more: none of its queued or running
// interactions is on one and none of its routes leads to one. With `force` (the Sim is reset or
// removed), all of them. Destinations already gone are dropped from the list.
void cleanUpDestinations(World& world, SimObject& owner, bool force);

// As a Sim walks, its router keeps an unseen "Routing - Eye Attractor" object ahead on the path. The
// Sim's Along Route tree gets its id, and the Sim looks at it when nothing more interesting is near.
constexpr std::uint32_t kEyeAttractorGuid = 0xAC3FB057;

// Where the eye attractor of a Sim `walked` tiles along its walk goes: the farthest point ahead it
// sees in a straight line, trying every half tile from 2 tiles on and stopping at the first one behind
// a wall or fence. The first point is taken even when it can't be seen.
std::pair<float, float> eyeAttractorSpot(const WallTiles& walls, int level, const Walking& walk, float walked);

// The eye attractor a saved route names, 0 when that object is gone or is something else.
std::int16_t savedEyeAttractor(const World& world, std::int16_t id);

// Removes the eye attractor `id` and sets it to 0.
void dropEyeAttractor(World& world, std::int16_t& id);

// Removes the eye attractors of the Sim's walk and of the routes waiting behind it.
void dropEyeAttractors(World& world, SimObject& sim);

} // namespace ts2::sim
