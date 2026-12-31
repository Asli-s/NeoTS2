#pragma once

namespace ts2::sim {

class CodeSource;
class Vm;
class World;

// A lot holds one object of each global type: OBJD field 9 (the object type) is 7 and bit 1 of OBJD
// field 0x2A is set. These are the controllers of aging, motives, phone calls, the lot's loading and
// others, out of the world. As a lot loads, after its saved objects and before their Load functions,
// the game deletes all but the first of each type in its object list and makes those missing, in the
// order of its object definitions. A save that lost some gets them back this way, and the Lot Load
// controller among them makes the household's Sims that have no object on the lot yet. Create a Sim's
// lots have none of the types whose OBJD field 0x1A isn't 0. Bit 2 marks those of the neighborhood view
// (see runHoodObjects).
void makeGlobalObjects(World& world, CodeSource& code, Vm& vm);

} // namespace ts2::sim
