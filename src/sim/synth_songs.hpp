#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace ts2::sim {

class World;

namespace synth_songs {

// A song composed on the synthesizer.
struct Song {
    std::string name;
    std::array<std::int16_t, 3> tracks{};
    std::int16_t style = 0;
};

// Adds a song to those a neighbor composed: their data table 6, "ModularSynthSong". Its key 0 counts
// the songs, and each takes five keys after that: name, three tracks and style. False when the neighbor
// already has 22 songs, the most there can be.
bool save(World& world, std::int16_t neighbor, const Song& song);

} // namespace synth_songs
} // namespace ts2::sim
