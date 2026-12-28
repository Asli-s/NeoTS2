#pragma once

// The bird songs, frogs, insects and thunder of the ambience come from scores: text resources with a
// grid of sounds, each with its own chance to play when the beat comes round. No audio device in
// here: the caller plays the sounds the player asks for.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ts2::audio {

struct ScoreCell {
    std::string sound;  // the sample's file name, empty for an empty cell
    float volume = 1;
    bool varyVolume = false;  // plays up to a quarter softer
    int chance = 0;           // 0 never to 20 always
    int pitchLow = 0;         // semitones, a random step from low to high
    int pitchHigh = 0;
    int group = 0;  // only one cell of a group plays at a time, 0 for none
    // The cells (column, row) that keep this one silent while they play.
    std::vector<std::pair<int, int>> silencedBy;
};

struct AmbientScore {
    float volume = 1;
    int least = 0;  // sounds at once: below the least a cell gets a second try
    int most = 0;
    // Added to the least number of sounds.
    int moreByColumn = 0;
    int moreByRow = 0;
    int rows = 0;
    int columns = 0;
    int tempo = 0;  // beats a minute
    int beatsPerBar = 0;
    // How far from column 1, row 1 a cell may be to play.
    int reachColumns = 0;
    int reachRows = 0;
    std::vector<ScoreCell> cells;  // row by row

    [[nodiscard]] const ScoreCell& cell(int row, int column) const {
        return cells[static_cast<std::size_t>(row) * static_cast<std::size_t>(columns) + static_cast<std::size_t>(column)];
    }
};

// Reads a score's text (versions 5 to 7). Nothing for another version or a broken header.
// The columns the game doesn't play by are skipped.
std::optional<AmbientScore> readAmbientScore(std::string_view text);

class ScoreVoices {
public:
    virtual ~ScoreVoices() = default;
    // Starts a cell's sound. `pitch` multiplies the playback rate. 0 when it can't play.
    virtual std::uint32_t play(const ScoreCell& cell, float volume, float pitch) = 0;
    [[nodiscard]] virtual bool playing(std::uint32_t id) const = 0;
};

// Plays one score for as long as it is updated. Sounds it started end on their own.
class ScorePlayer {
public:
    ScorePlayer(AmbientScore score, std::uint32_t seed);
    void update(double elapsedMs, ScoreVoices& voices);

private:
    struct Place {
        int row = -1;
        int column = -1;
        bool operator==(const Place&) const = default;
    };
    struct Voice {
        Place place;
        std::uint32_t id = 0;
    };

    [[nodiscard]] bool isPlaying(Place place) const;
    [[nodiscard]] bool isGroupPlaying(int group) const;
    // 0 for a cell that stays silent, more for one that goes first.
    int rank(Place place);
    std::optional<Place> pick();
    void beat(ScoreVoices& voices);
    int random(int count);

    AmbientScore score_;
    std::mt19937 random_;
    std::vector<Voice> voices_;
    Place last_;
    int cellsInReach_ = 0;
    int beatInBar_ = 0;
    double untilBeatMs_ = 0;
};

} // namespace ts2::audio
