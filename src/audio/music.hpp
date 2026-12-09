#pragma once

#include "audio/mix.hpp"
#include "audio/track.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <vector>

namespace ts2::audio {

// A station's songs in shuffled order: every song once before any plays again, and never the same
// song twice in a row. The game's order is not known yet.
class Playlist {
public:
    explicit Playlist(std::vector<SampleKey> songs, std::uint32_t seed = 1);

    [[nodiscard]] bool empty() const { return songs_.empty(); }
    // The song that take() gives next.
    [[nodiscard]] SampleKey upcoming();
    SampleKey take();

private:
    void reshuffle();

    std::vector<SampleKey> songs_;
    std::vector<std::size_t> order_;
    std::size_t at_ = 0;
    bool started_ = false;
    std::size_t last_ = 0;
    std::mt19937 random_;
};


// Where a stereo plays, and whether it is playing a station now: what a wall speaker picks from.
struct WallSource {
    std::optional<Vec3> position;
    bool playing = false;
};

// The index of the playing stereo nearest to a wall speaker, none when no stereo is playing. A stereo
// with no place is the farthest, and a tie goes to the earlier one.
std::optional<std::size_t> nearestSource(const std::optional<Vec3>& speaker, const std::vector<WallSource>& stereos);

} // namespace ts2::audio
