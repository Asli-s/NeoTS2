#pragma once

#include <array>
#include <cstdint>
#include <filesystem>

namespace ts2::sim {
class LotSimulation;
}

// simrun ... --try-objects <file> <Sim> <x> <y> <level> <ticks> <choice ticks>: tries every object type in the
// file (one GUID in hex on each line) on the running lot and prints each new script error it brings. Each
// object is made, put at the tile, run for some ticks, asked for the Sim's pie menu, used by the Sim for each
// choice of the menu, and deleted. 0 choice ticks leaves the choices out.
// A line "@<id> <daily> <flags> <lifetime>" tries every choice of an object or Sim on the lot instead, with that
// relationship both ways before each one.
struct TryObjects {
    std::filesystem::path list;
    std::int16_t sim = 0;
    std::array<int, 3> tile{};
    int ticks = 0, choiceTicks = 0;
};
int tryObjects(ts2::sim::LotSimulation& simulation, const TryObjects& options);
