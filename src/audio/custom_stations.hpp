#pragma once

// The player's own radio stations, kept in Music/customstation.xml: a name and the songs it plays,
// each song by its two key halves (see Bank::songId).

#include "audio/track.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ts2::audio {

struct CustomSong {
    std::uint32_t id1 = 0;
    std::uint32_t id2 = 0;
    bool operator==(const CustomSong&) const = default;
};

struct CustomStation {
    std::string name;
    std::vector<CustomSong> songs;
    bool operator==(const CustomStation&) const = default;
};

// <CustomStations><Station Name=".."><Songs><Song ID1="0x.." ID2="0x.."/>...
// Nothing for text that is not that document. A station may hold no songs, and a song with a missing
// or unreadable id is left out.
std::optional<std::vector<CustomStation>> parseCustomStations(std::string_view xml);
// The stations as the game writes them: a station without songs is not written.
std::string writeCustomStations(const std::vector<CustomStation>& stations);

// The station with that name, in any case, or null.
const CustomStation* findCustomStation(const std::vector<CustomStation>& stations, std::string_view name);
// The songs of a station that `find` knows (by the two key halves), in the station's order. A song the
// install does not have is left out, as the game's folder may hold songs of a pack that is gone.
std::vector<SampleKey> customStationSongs(const CustomStation& station,
                                          const std::function<std::optional<SampleKey>(std::uint32_t id1, std::uint32_t id2)>& find);

bool goodStationName(std::string_view name);
// With this many songs a station still takes one more.
constexpr std::size_t kMostSongsToAdd = 100;
// Puts a station at the end of the list, in place of the one at `replaced`. A name already there gets a
// number. Returns the name it was given.
std::string putCustomStation(std::vector<CustomStation>& stations, std::optional<std::size_t> replaced, CustomStation station);

} // namespace ts2::audio
