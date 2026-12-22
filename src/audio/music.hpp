#pragma once

#include "audio/mix.hpp"
#include "audio/track.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <vector>

namespace ts2::audio {

// A station's songs in the order they play. Shuffled, every song plays once before any plays again, and
// never the same song twice in a row. Otherwise they play as listed, over and over.
class Playlist {
public:
    enum class Order { Shuffled, AsListed };
    explicit Playlist(std::vector<SampleKey> songs, std::uint32_t seed = 1, Order order = Order::Shuffled);

    [[nodiscard]] bool empty() const { return songs_.empty(); }
    // The song that take() gives next.
    [[nodiscard]] SampleKey upcoming();
    SampleKey take();

private:
    void restart();

    std::vector<SampleKey> songs_;
    Order kind_;
    std::vector<std::size_t> order_;
    std::size_t at_ = 0;
    bool started_ = false;
    std::size_t last_ = 0;
    std::mt19937 random_;
};

// Where a stereo or wall speaker is. An unknown room or storey matches no other.
struct WallPlace {
    std::optional<Vec3> position;
    std::optional<int> room;
    std::optional<int> level;
};

struct WallSource {
    WallPlace place;
    bool playing = false;
};

// The stereo a wall speaker plays, as the game picks it: the nearest playing one in the speaker's
// room, else on its storey, else anywhere. None when none plays. A stereo with no place counts as
// farthest, and a tie goes to the earlier one.
std::optional<std::size_t> nearestSource(const WallPlace& speaker, const std::vector<WallSource>& stereos);

} // namespace ts2::audio
