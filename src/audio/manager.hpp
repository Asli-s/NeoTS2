#pragma once

// The game's sound manager rules without any audio device: which requests start, which voices are
// stolen for them, what pauses them and how loud each is and in which ear. The audio system feeds
// it requests and the listener and plays what it says.

#include "audio/mix.hpp"
#include "audio/names.hpp"
#include "audio/track.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace ts2::audio {

// An object's room (object data 0x1D) and storey (1 the ground).
using RoomAndLevel = std::pair<int, int>;

// A request to start a sound.
struct Request {
    SoundKey track;       // the resolved track's key
    SoundKey event;       // the event's own name's key, which a stop names
    std::int16_t object = 0;  // the object it plays on, 0 for none
    Group group = Group::Sfx;
    std::optional<Vec3> position;  // where its object is, none for no place
    float lopass = 0;  // filter cutoffs in Hz, 0 for none
    float hipass = 0;
    std::uint32_t after = 0;  // the voice whose end starts this one, 0 to start now
    float volume = 1;         // times the track's own
    float pitch = 1;          // the playback rate
    // A named event's sound: what it does to the one its event last started on its object is up to the
    // track (see TrackSettings::instanceMode).
    bool named = false;
    std::optional<RoomAndLevel> place;
};

// Why a request did not start, for the log.
enum class Dropped { None, VoiceAtSpeed, AlreadyPlaying, Chance, GroupPaused, NoVoice, NoSample };

// Footsteps don't play at the lowest sound quality (AudioPerformance 0).
bool animationSoundPlays(std::string_view name, int performanceLevel);

class MuffleEase {
public:
    // The first aim is taken at once.
    void step(double elapsedMs);
    void aim(float target);
    [[nodiscard]] float value() const { return value_; }

private:
    float value_ = 1;
    float target_ = 1;
    bool aimed_ = false;
};

class Manager {
public:
    struct Instance {
        std::uint32_t id = 0;
        Request request;
        TrackSettings settings;
        SampleKey sample;
        double startMs = 0;
        double lengthMs = 0;  // 0 until its sample is decoded
        double playedMs = 0;
        bool gamePaused = false;
        bool held = false;  // paused on its own, whatever the game does (see pause)
        bool outOfRange = false;
        float fade = 1;        // the pause fade, 1 heard, 0 silent
        float risen = 1;       // how far the track's fade-in is, from 0 to 1
        float primaryGain = 1;  // the distance drop to the listener, for the steal rule
        bool stopped = false;   // to be removed
        bool endWhenSilent = false;  // stopped once its fade has run out
        bool unheard = false;        // runs to its end in silence
        bool covered = false;        // something is between it and the camera
        // Its event has started again and left it to play out. Nothing stops or pauses it any more.
        bool loose = false;
        MuffleEase storeyVolume;
        MuffleEase storeyLowpass;  // a share of Tuning::kNoLowpass
    };

    // What a voice plays with this update.
    struct Output {
        std::uint32_t id = 0;
        EarGains mono;                       // for a one-channel sample
        std::array<EarGains, 2> stereo{};    // for a two-channel sample, by source channel
        float pitch = 1;
        float lopass = 0;  // in Hz, 0 for none
        float tempo = 0;  // how many times faster the sound goes by, 0 when its pitch says that
        bool advancing = true;  // false while paused and faded out
    };

    explicit Manager(std::uint32_t seed = 1) : random_(seed) {}

    void setTuning(const Tuning& tuning) { tuning_ = tuning; }
    void setGroupVolume(Group group, float volume);
    void setGroupMuted(Group group, bool muted);
    void setMuted(bool muted);
    // Cinematic dip: effects, voices, music and the stereo fall to the tuning's levels and come back.
    void setDipping(bool on);
    // The sound quality option's AudioPerformance, 0 to 2.
    void setPerformanceLevel(int level);
    // The simulator's speed index: 2 normal, 3 fast, 4 fastest. A change to a fast one fades out the
    // effects and voices that are past their share of it (see kAnimationSpeeds).
    void setSpeedIndex(int index);
    // Pauses or resumes every sound but music, UI and cinematic ones, with each track's fade-out
    // time. While paused, new one-shots outside the stereo, music, TV and stitcher groups are dropped
    // and new others start paused.
    void setGamePaused(bool paused);
    [[nodiscard]] bool gamePaused() const { return gamePaused_; }
    // While another program is in front every sound waits, without a fade. New ones are dropped or wait as
    // in setGamePaused.
    void setAway(bool away) { away_ = away; }
    [[nodiscard]] bool away() const { return away_; }
    // The second listener weighs in on how loud and clear a sound is, not on its direction.
    void setListener(const Listener& listener, const std::optional<Vec3>& second = std::nullopt) {
        listener_ = listener;
        secondListener_ = second.value_or(listener.position);
    }
    [[nodiscard]] const Listener& listener() const { return listener_; }
    // The storey a lot is seen at (1 the ground), none off a lot. How the neighborhood's sounds lose their treble
    // is not known yet.
    void setViewedLevel(std::optional<int> level) { viewedLevel_ = level; }
    // The next object in turn that sounds from a storey below the view, for setCovered.
    [[nodiscard]] std::optional<std::int16_t> nextBelowView();
    void setCovered(std::int16_t object, bool covered);

    // Starts a sound, as the game's start rules allow: its id, or none with the reason it was
    // dropped. Every one of `samples` plays once, in a shuffled order, before any plays again, whichever
    // objects ask for them.
    std::optional<std::uint32_t> start(const Request& request, const TrackSettings& settings, std::span<const SampleKey> samples,
                                       double nowMs, Dropped* why = nullptr);
    // Ends the sounds an event started on an object (0 for sounds with no object).
    void stopEvent(SoundKey event, std::int16_t object);
    // Ends every sound of one object, as Stop All Sounds does, but for silenced ones, whose end others wait for.
    void stopObject(std::int16_t object);
    // Ends one sound: it fades out over its track's fade-out time, or stops at once when that is 0.
    void end(std::uint32_t id);
    // Stops one sound at once.
    void stop(std::uint32_t id);
    // Ends every sound, each by its own fade-out.
    void endAll();
    // Stops every sound outside the music group.
    void stopAllButMusic();
    // Pauses or resumes one sound, fading over `fadeMs` (0 at once).
    void pause(std::uint32_t id, bool paused, double fadeMs);
    // Fades one sound out over `fadeMs` and then removes it.
    void fadeOut(std::uint32_t id, double fadeMs);
    // Lets one sound run to its end unheard, for a sound that starts after it.
    void silence(std::uint32_t id);

    // A decoded sample's length, and how far a voice has played, from the mixer.
    void setLength(std::uint32_t id, double lengthMs);
    void setPlayed(std::uint32_t id, double playedMs);
    void moveObject(std::int16_t object, const Vec3& position);
    // None keeps the last.
    void updateRooms(const std::function<std::optional<RoomAndLevel>(std::int16_t object)>& roomOf);
    // Moves one sound that plays, and sets its volume and its low-pass cutoff (0 for none).
    void change(std::uint32_t id, const std::optional<Vec3>& position, float volume, float lopass);

    // Applies distance, range and pause fades for `elapsedMs` since the last update, and returns
    // what each voice plays with. Stopped sounds are dropped first.
    std::vector<Output> update(double elapsedMs);

    [[nodiscard]] const std::vector<Instance>& instances() const { return instances_; }
    [[nodiscard]] const Instance* find(std::uint32_t id) const;
    // Whether a sound is still there and not ended.
    [[nodiscard]] bool playing(std::uint32_t id) const;

private:
    [[nodiscard]] bool groupPaused(Group group) const;
    // Whether it plays on that object and can still be stopped, so not one that ends or plays out.
    [[nodiscard]] bool playsFor(const Instance& instance, std::int16_t object) const;
    static void end(Instance& instance);
    [[nodiscard]] static float distanceTo(const Instance& instance, const Vec3& listener);
    [[nodiscard]] float gainAt(const Request& request, const TrackSettings& settings) const;
    // Makes room for a new sound of `group` with that priority: false when the limit leaves none.
    bool makeRoom(Group group, float priority);
    [[nodiscard]] Output output(Instance& instance, double elapsedMs);
    [[nodiscard]] bool obstructed(const Instance& instance) const;
    [[nodiscard]] bool belowView(const Instance& instance) const;
    // In Hz, 0 for none.
    [[nodiscard]] float distantLowpass(const Instance& instance, float distance, float secondDistance) const;

    struct HitList {
        std::vector<SampleKey> samples;
        std::vector<SampleKey> order;
        std::size_t next = 0;
        std::optional<SampleKey> last;
    };
    SampleKey nextSample(SoundKey track, std::span<const SampleKey> samples);

    std::vector<Instance> instances_;
    std::map<SoundKey, HitList> hitLists_;
    Tuning tuning_;
    Listener listener_;
    Vec3 secondListener_{};
    std::int16_t lastBelow_ = 0;
    AudioRandom random_;
    int level_ = 1;
    int speedIndex_ = 2;
    bool gamePaused_ = false;
    bool away_ = false;
    std::optional<int> viewedLevel_;
    std::uint32_t nextId_ = 1;
    std::array<float, kGroupCount> groupVolume_{1, 1, 1, 1, 1, 1, 1, 1, 1};
    std::array<bool, kGroupCount> groupMuted_{};
    std::array<float, kGroupCount> duck_{1, 1, 1, 1, 1, 1, 1, 1, 1};
    std::array<float, kGroupCount> duckTarget_{1, 1, 1, 1, 1, 1, 1, 1, 1};
    // Where each dip started, so the ramp takes the whole dipping time.
    std::array<float, kGroupCount> duckFrom_{1, 1, 1, 1, 1, 1, 1, 1, 1};
    bool muted_ = false;
};

} // namespace ts2::audio
