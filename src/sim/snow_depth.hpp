#pragma once

namespace ts2::sim {

class World;

// How deep the snow lies on the ground at point (x, y) of the game's axes, a position's y first: 0
// none, 1 light or trodden, 2 deep. 0 unless the sky is open there. Deep snow counts as 1 on a tile the
// player can't edit, in a region of walls and roofs, and under an object whose data 0x62 has bit 0x10
// or 0x20.
int snowDepth(const World& world, double x, double y);

} // namespace ts2::sim
