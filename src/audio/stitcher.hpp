#pragma once

// Bands, the DJ booth and karaoke play their music in sections, and the game keeps every player of
// one kind in step: a section starts exactly when the ones before it end, and a player who joins
// waits for that moment. No audio device in here: the audio system plays the sections it asks for.

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ts2::audio {

// What the stitcher asks of the audio system.
class SectionVoices {
public:
    virtual ~SectionVoices() = default;
    // Starts a section on an object, once the voice `after` has ended (0: now). 0 when it can't play.
    virtual std::uint32_t play(std::int16_t object, const std::string& track, std::uint32_t after) = 0;
    virtual void stop(std::uint32_t id) = 0;
    // Lets a voice run to its end unheard.
    virtual void silence(std::uint32_t id) = 0;
    // A voice's length and what is left of it, in ms. Nothing once it has ended, a length of 0 while
    // its sample is still being read.
    struct Time {
        double lengthMs = 0;
        double leftMs = 0;
    };
    [[nodiscard]] virtual std::optional<Time> time(std::uint32_t id) const = 0;
};

class Stitcher {
public:
    Stitcher();
    // The kinds of the "Stitchers" tuning, such as "djb_,1,kar_,3": the first four letters of the
    // tracks and how many may play. All other tracks are a band's, of 8 players.
    void setKinds(std::string_view list);

    // Adds a section to an object's part. The first one starts at once, a part keeps the last three.
    void add(const std::string& track, std::int16_t object, SectionVoices& voices);
    // The object leaves, whatever it was playing.
    void remove(std::int16_t object, SectionVoices& voices);
    void clear(SectionVoices& voices);
    void update(double elapsedMs, SectionVoices& voices);

    // The objects whose part began or fell silent since the last call. The game then sets their
    // attribute 25 to 1, which the scripts of the instruments wait for.
    [[nodiscard]] std::vector<std::int16_t> takeCues();
    // The objects playing a part.
    [[nodiscard]] std::vector<std::int16_t> objects() const;

private:
    struct Player {
        std::int16_t object = 0;  // 0: free
        std::deque<std::string> sections;
        std::uint32_t voice = 0;  // the section playing now
        std::uint32_t next = 0;   // the one that waits for its end
        std::string held;         // the next one while nobody plays, to start on the beat
        bool sounding = false;
    };
    struct Kind {
        std::string prefix;  // empty: takes every track
        std::vector<Player> players;
        double periodMs = 0;  // the first section's length, which the others share. 0 until known
        double leftMs = 0;    // until the next sections start
        bool running = false;
        bool prepared = false;  // the next sections are picked
    };

    void prepare(Kind& kind, SectionVoices& voices);
    void change(Kind& kind, SectionVoices& voices);
    void reset(Kind& kind, SectionVoices& voices);
    void follow(const Kind& kind);
    std::string sameSection(std::int16_t object, const std::string& track);

    std::vector<Kind> kinds_;
    std::vector<std::int16_t> cues_;
    // The player the others follow, and the section letter it last played.
    std::int16_t leader_ = 0;
    char letter_ = 0;
};

} // namespace ts2::audio
