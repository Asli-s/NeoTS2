#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace ts2::sim {

class CodeSource;
class World;
struct SimObject;

// What a sound's name says of the objects in it: a plate set down on wood sounds different from one
// set down on glass. Each word comes from an object's sound strings (STR# 0x94) and is empty when it has none.
struct SoundWords {
    std::optional<std::string> destSurface;    // entry 0 of what is touched
    std::optional<std::string> sourceSurface;  // entry 1 of what touches it
    std::optional<std::string> quality;        // entry 2 of either
    std::optional<std::string> voice;          // a person's own entry 2, such as the Grim Reaper's
    // The Sim reaches for nothing that stands on or in another object. A sound that names both
    // surfaces then takes the ground's word for the one touched.
    bool onGround = false;
};

// Whether scripts have silenced this sound of an object or a Sim: all of them with bit 0x02 of object
// data 0x22, only voices (names that start with "vox") with bit 0x10.
bool soundMuted(const SimObject& object, std::string_view sound);

// The high-pass cutoff in Hz a stereo's music plays through, from entry 3 of its sound strings, written
// "hipass=6000" as the MP3 player's is. 0 when it has none.
float musicHighPass(CodeSource& code, const SimObject& object);

// The words for a sound `object` makes. An object gives its own. For a Sim they are those of what
// Reach/Put moves and where it goes, else of the object it sits in, else of the one its last
// animation was aimed at.
SoundWords soundWords(const World& world, CodeSource& code, const SimObject& object);

} // namespace ts2::sim
