#include "audio/ambient_score.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <set>

namespace ts2::audio {
namespace {

// Broken files: the game's own grid is 64 by 64, and no score is near these sizes or tempos.
constexpr int kMaxSide = 64;
constexpr int kMaxTempo = 6000;
constexpr int kMaxBeatsPerBar = 1024;
constexpr int kMaxPitchStep = 12;
constexpr int kMaxMoreSounds = 4096;
constexpr std::size_t kMaxText = 1024 * 1024;
constexpr std::size_t kMaxSilencedBy = 256;
// The longest wait one update catches up with, so a stall can't run thousands of beats.
constexpr double kMaxCatchUpMs = 10000;
constexpr int kMaxBeatsAtOnce = 64;

constexpr int kAlways = 20;
constexpr int kRankAlways = 100;
// How often a cell plays by its chance, out of 32768 and shared by all cells in reach.
constexpr std::array<int, kAlways> kChances{0,     600,   1500,  3000,  7500,  12000, 15000,  18000,  21000,  25500,
                                            32767, 36000, 45000, 58000, 67500, 90000, 120000, 210000, 300000, 40000000};

std::string_view takeLine(std::string_view& text) {
    const std::size_t end = text.find('\n');
    const std::string_view line = text.substr(0, end);
    text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
    return line;
}

std::string_view takeWord(std::string_view& line) {
    constexpr std::string_view kBlank = " \t\r";
    const std::size_t start = line.find_first_not_of(kBlank);
    if (start == std::string_view::npos) {
        line = {};
        return {};
    }
    line.remove_prefix(start);
    const std::size_t end = std::min(line.find_first_of(kBlank), line.size());
    const std::string_view word = line.substr(0, end);
    line.remove_prefix(end);
    return word;
}

std::optional<int> number(std::string_view word) {
    int value = 0;
    const auto [end, error] = std::from_chars(word.data(), word.data() + word.size(), value);
    if (error != std::errc{} || end != word.data() + word.size()) {
        return std::nullopt;
    }
    return value;
}

template <std::size_t Count>
std::optional<std::array<int, Count>> takeNumbers(std::string_view& line) {
    std::array<int, Count> out{};
    for (int& value : out) {
        const std::optional<int> read = number(takeWord(line));
        if (!read) {
            return std::nullopt;
        }
        value = *read;
    }
    return out;
}

// "(column,row)".
std::optional<std::pair<int, int>> readPlace(std::string_view word) {
    if (word.size() < 5 || word.front() != '(' || word.back() != ')') {
        return std::nullopt;
    }
    word = word.substr(1, word.size() - 2);
    const std::size_t comma = word.find(',');
    if (comma == std::string_view::npos) {
        return std::nullopt;
    }
    const std::optional<int> column = number(word.substr(0, comma));
    const std::optional<int> row = number(word.substr(comma + 1));
    if (!column || !row) {
        return std::nullopt;
    }
    return std::pair{*column, *row};
}

float volumeOf(int value) {
    return static_cast<float>(std::clamp(value, 0, 1024)) / 1024.0f;
}

// Version 7 has a last number, for stereo, that the older versions lack.
ScoreCell readCell(std::string_view line, bool hasStereo) {
    ScoreCell cell;
    const auto numbers = takeNumbers<17>(line);
    if (!numbers || (hasStereo && !number(takeWord(line)))) {
        return cell;
    }
    const std::string_view sound = takeWord(line);
    if (sound.empty() || sound == "NONE") {
        return cell;
    }
    cell.sound = sound;
    cell.volume = volumeOf((*numbers)[0]);
    cell.varyVolume = (*numbers)[1] != 0;
    cell.chance = std::clamp((*numbers)[12], 0, kAlways);
    cell.pitchLow = std::clamp((*numbers)[13], -kMaxPitchStep, kMaxPitchStep);
    cell.pitchHigh = std::clamp((*numbers)[14], -kMaxPitchStep, kMaxPitchStep);
    cell.group = (*numbers)[16];
    while (cell.silencedBy.size() < kMaxSilencedBy) {
        const std::optional<std::pair<int, int>> place = readPlace(takeWord(line));
        if (!place) {
            break;
        }
        cell.silencedBy.push_back(*place);
    }
    return cell;
}

} // namespace

std::optional<AmbientScore> readAmbientScore(std::string_view text) {
    if (text.size() > kMaxText) {
        return std::nullopt;
    }
    std::string_view versionLine = takeLine(text);
    if (takeWord(versionLine) != "version") {
        return std::nullopt;
    }
    const std::string_view version = takeWord(versionLine);
    if (version != "7" && version != "6" && version != "5") {
        return std::nullopt;
    }
    takeLine(text);  // the column names
    std::string_view header = takeLine(text);
    const auto numbers = takeNumbers<10>(header);
    if (!numbers) {
        return std::nullopt;
    }
    AmbientScore score;
    // The first two are numbers the game doesn't play by.
    if (const auto more = takeNumbers<4>(header)) {
        score.moreByColumn = std::clamp((*more)[2], -kMaxMoreSounds, kMaxMoreSounds);
        score.moreByRow = std::clamp((*more)[3], -kMaxMoreSounds, kMaxMoreSounds);
    }
    score.volume = volumeOf((*numbers)[0]);
    score.least = (*numbers)[2];
    score.most = (*numbers)[3];
    score.rows = (*numbers)[4];
    score.columns = (*numbers)[5];
    score.tempo = (*numbers)[6];
    score.beatsPerBar = (*numbers)[7];
    score.reachColumns = std::clamp((*numbers)[8], 0, kMaxSide);
    score.reachRows = std::clamp((*numbers)[9], 0, kMaxSide);
    if (score.rows < 1 || score.rows > kMaxSide || score.columns < 1 || score.columns > kMaxSide || score.tempo < 1 ||
        score.tempo > kMaxTempo || score.beatsPerBar < 1 || score.beatsPerBar > kMaxBeatsPerBar) {
        return std::nullopt;
    }
    takeLine(text);  // the column names
    score.cells.resize(static_cast<std::size_t>(score.rows) * static_cast<std::size_t>(score.columns));
    for (ScoreCell& cell : score.cells) {
        cell = readCell(takeLine(text), version == "7");
    }
    return score;
}

ScorePlayer::ScorePlayer(AmbientScore score, std::uint32_t seed) : score_(std::move(score)), random_(seed) {
    int differentSounds = 0;
    std::set<int> groups;
    for (int row = 0; row < score_.rows; ++row) {
        for (int column = 0; column < score_.columns; ++column) {
            if (std::abs(row - 1) <= score_.reachRows && std::abs(column - 1) <= score_.reachColumns &&
                !score_.cell(row, column).sound.empty()) {
                ++cellsInReach_;
                const int group = score_.cell(row, column).group;
                differentSounds += group == 0 || groups.insert(group).second ? 1 : 0;
            }
        }
    }
    // The score plays around column 1, row 1, so each weight counts twice over the grid's other cells.
    const int more = 2 * score_.moreByColumn / std::max(score_.columns - 1, 1) + 2 * score_.moreByRow / std::max(score_.rows - 1, 1);
    score_.least = std::min(std::clamp(score_.least, -kMaxMoreSounds, kMaxMoreSounds) + more, differentSounds);
    beatInBar_ = score_.beatsPerBar > 2 ? score_.beatsPerBar - 1 : score_.beatsPerBar;
}

int ScorePlayer::random(int count) {
    return std::uniform_int_distribution<int>(0, std::max(count, 1) - 1)(random_);
}

bool ScorePlayer::isPlaying(Place place) const {
    return std::any_of(voices_.begin(), voices_.end(), [&](const Voice& voice) { return voice.place == place; });
}

bool ScorePlayer::isGroupPlaying(int group) const {
    return std::any_of(voices_.begin(), voices_.end(),
                       [&](const Voice& voice) { return score_.cell(voice.place.row, voice.place.column).group == group; });
}

int ScorePlayer::rank(Place place) {
    const ScoreCell& cell = score_.cell(place.row, place.column);
    if (cell.sound.empty() || cell.chance == 0 || place == last_ || isPlaying(place) ||
        (cell.group != 0 && isGroupPlaying(cell.group))) {
        return 0;
    }
    for (const auto& [column, row] : cell.silencedBy) {
        if (isPlaying({row, column})) {
            return 0;
        }
    }
    if (cell.chance == kAlways) {
        return kRankAlways;
    }
    return random(32768) < kChances[static_cast<std::size_t>(cell.chance)] / std::max(cellsInReach_, 1) ? 1 : 0;
}

std::optional<ScorePlayer::Place> ScorePlayer::pick() {
    const int firstRow = std::max(1 - score_.reachRows, 0);
    const int lastRow = std::min(1 + score_.reachRows, score_.rows - 1);
    const int firstColumn = std::max(1 - score_.reachColumns, 0);
    const int lastColumn = std::min(1 + score_.reachColumns, score_.columns - 1);
    if (firstRow > lastRow || firstColumn > lastColumn) {
        return std::nullopt;
    }
    // The search starts anywhere in reach and wraps round, the first of the highest rank wins.
    const int startRow = std::clamp(random(score_.reachRows * 2 + 1) + 1 - score_.reachRows, firstRow, lastRow);
    const int startColumn =
        std::clamp(random(score_.reachColumns * 2 + 1) + 1 - score_.reachColumns, firstColumn, lastColumn);
    const int rows = lastRow - firstRow + 1;
    const int columns = lastColumn - firstColumn + 1;
    std::optional<Place> best;
    int bestRank = 0;
    for (int i = 0; i < rows; ++i) {
        for (int j = 0; j < columns; ++j) {
            const Place place{firstRow + (startRow - firstRow + i) % rows,
                              firstColumn + (startColumn - firstColumn + j) % columns};
            if (const int found = rank(place); found > bestRank) {
                bestRank = found;
                best = place;
            }
        }
    }
    return best;
}

void ScorePlayer::beat(ScoreVoices& voices) {
    const bool playsNow = beatInBar_ == score_.beatsPerBar - 1 || beatInBar_ == score_.beatsPerBar - 6;
    const int playing = static_cast<int>(voices_.size());
    if (playsNow && playing < score_.most) {
        std::optional<Place> place = pick();
        if (!place && playing < score_.least) {
            place = pick();
        }
        if (place) {
            const ScoreCell& cell = score_.cell(place->row, place->column);
            float volume = cell.volume * score_.volume;
            if (cell.varyVolume) {
                volume *= 1.0f - static_cast<float>(random(256)) / 1024.0f;
            }
            // BUGFIX: the original plays a step down as the same step up.
            const int steps =
                cell.pitchLow <= cell.pitchHigh ? cell.pitchLow + random(cell.pitchHigh - cell.pitchLow + 1) : 0;
            const float pitch = std::exp2(static_cast<float>(steps) / 12.0f);
            if (const std::uint32_t id = voices.play(cell, volume, pitch)) {
                voices_.push_back({*place, id});
                last_ = *place;
            }
        }
    }
    // BUGFIX: a cell marked as looping plays once like the others, but in the original it counts as
    // playing for ever after, and the score falls silent one sound at a time.
    std::erase_if(voices_, [&](const Voice& voice) { return !voices.playing(voice.id); });
    beatInBar_ = beatInBar_ >= score_.beatsPerBar ? 1 : beatInBar_ + 1;
}

void ScorePlayer::update(double elapsedMs, ScoreVoices& voices) {
    untilBeatMs_ -= std::clamp(elapsedMs, 0.0, kMaxCatchUpMs);
    for (int beats = 0; untilBeatMs_ <= 0 && beats < kMaxBeatsAtOnce; ++beats) {
        beat(voices);
        untilBeatMs_ += 60000.0 / score_.tempo;
    }
    untilBeatMs_ = std::max(untilBeatMs_, 0.0);
}

} // namespace ts2::audio
