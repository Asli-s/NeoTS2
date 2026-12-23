#pragma once

namespace ts2::sim {

class Vm;
class World;

// The objects the game puts along the sea of a beach lot when the lot is first built: a "Beach -
// Portal" on every row, which Sims cross the shore through, and an "Effect Holder - Beach Waves" every
// ten rows. They are saved with the lot, so a lot that was entered before keeps its own. Nothing for a
// lot without a beach.
void makeBeachObjects(World& world, Vm& vm);

} // namespace ts2::sim
