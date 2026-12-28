#pragma once

// A track's settings (the 0x0B9EB87E resource beside its hit list) and the sound tuning property
// sets in Misc.package, as the mixer uses them.

#include "audio/ambience.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace ts2::audio {

// The track settings keys, each 0xFF000000 | CRC24 of the setting's name.
namespace track_key {
constexpr std::uint32_t kLooping = 0xFFF7B8DF;       // nonzero: the track loops
constexpr std::uint32_t kPositional = 0xFFCC156F;    // nonzero: it plays from its object's place
constexpr std::uint32_t kMinDistance = 0xFFAAB623;   // full volume up to here, in tiles
constexpr std::uint32_t kMaxDistance = 0xFFA6A614;   // silent past here, in tiles
constexpr std::uint32_t kPriority = 0xFF050A94;
constexpr std::uint32_t kVolume = 0xFF53DBF3;        // in 1/1024
constexpr std::uint32_t kVolume2 = 0xFF90AAC8;       // in 1/1024, multiplies the other
constexpr std::uint32_t kFadeOut = 0xFF595FFD;       // fade-out time in ms
constexpr std::uint32_t kFadeIn = 0xFFFF4E79;     // fade-in time in ms
constexpr std::uint32_t kPlayChance = 0xFFE1CF85;    // in percent, 0 always plays
constexpr std::uint32_t kInstanceMode = 0xFF303B1B;  // see TrackSettings::instanceMode
constexpr std::uint32_t kRolloffScale = 0xFF0150F2;  // scales the distance drop, 0 counts as 1
constexpr std::uint32_t kKeepPlaying = 0xFFFBD55D;   // nonzero: never stolen or cut off
constexpr std::uint32_t kHitList = 0xFF3C2160;       // instance of the hit list it plays
constexpr std::uint32_t kHitListHigh = 0xFF99D2D5;   // its instance high, any when missing
} // namespace track_key

// One sample or hit list, in the index's fields.
struct SampleKey {
    std::uint32_t instance = 0;
    std::uint32_t instanceHigh = 0;
    bool operator==(const SampleKey&) const = default;
};

struct TrackSettings {
    bool looping = false;
    bool positional = false;
    float minDistance = 2;
    float maxDistance = 64;
    float priority = 100;
    float volume = 1;  // the two volume settings multiplied
    std::uint32_t fadeOutMs = 0;
    std::uint32_t fadeInMs = 0;
    std::uint32_t playChance = 0;
    // What a start does when its event's sound still plays on the object: 1 cuts the old one off, 2 keeps
    // it and starts nothing, anything else plays both, and only a looping or paused one ends.
    std::uint32_t instanceMode = 0;
    float rolloffScale = 1;
    bool keepPlaying = false;
    SampleKey hitList;  // often its own key, sometimes another track's, instance 0 when it names none
};

// The settings from a track's property set, keyed by the setting keys written as hex numbers.
// Missing or unreadable values keep their defaults.
TrackSettings trackSettings(const std::map<std::string, std::string>& properties);

// The samples of a hit list (0x7B1ACFCD): a version, a count, then each sample's instance and
// instance high. A version 1 list has only the instances, and their instance high stays 0. Empty for a
// list cut short or of another version. At most kMaxHitListSamples are read.
constexpr std::size_t kMaxHitListSamples = 4096;
std::vector<SampleKey> hitListSamples(std::span<const std::uint8_t> data);

// The sound groups as the game numbers them.
enum class Group : int { Sfx = 0, Voice = 1, Ambience = 2, Stereo = 3, Music = 4, Ui = 5, Cinematic = 6, Television = 7, Stitcher = 8 };
constexpr int kGroupCount = 9;

using GroupLimits = std::array<std::array<int, 3>, kGroupCount>;
constexpr GroupLimits noGroupLimits() {
    GroupLimits out{};
    for (auto& levels : out) {
        levels = {-1, -1, -1};
    }
    return out;
}

// The sound manager's tuning (Misc.package property set 0xFF11CE39) and the listener's
// (0xFFD94C49). Missing values keep the defaults below: no voice limit, no speed change.
struct Tuning {
    static constexpr float kNoLowpass = 65535;  // in Hz
    // Voices that may play at each performance level (0 low, 1 medium, 2 high), -1 for no limit.
    std::array<int, 3> maxSounds{-1, -1, -1};
    // The same per group, three levels for each group in group order.
    GroupLimits maxSoundsByGroup = noGroupLimits();
    // Pitch and volume by the simulator's speed index (2 normal, 3 fast, 4 fastest).
    std::array<float, 5> speedPitch{1, 1, 1, 1, 1};
    std::array<float, 5> speedVolume{1, 1, 1, 1, 1};
    float secondaryListenerInfluence = 0;
    float rolloffAspectRatio = 1;  // the up axis's share of the distance drop
    float attenuationPositionsScalar = 0;
    // The low-pass cutoff in Hz by the tiles a sound is past its minimum distance, for each listener. The lower one
    // counts.
    AmbienceCurve distanceLowpass;
    AmbienceCurve secondDistanceLowpass;
    // For a sound behind a storey, the cutoff in Hz.
    float obstructedVolume = 1;
    float obstructedLowpass = kNoLowpass;
    // Listener tuning, with the game's own defaults.
    float rolloff = 1.8f;
    float listenerMinHeight = 2;
    float listenerToCameraOffset = 0;
    float listenerHeightScale = 0.25f;  // tiles up for each tile the camera zooms out
    // Over how many steps a listener eases to its place, and by how many tiles at least.
    struct Ease {
        float steps, least;
    };
    Ease listenerEase{5, 0.01f}, secondListenerEase{10, 0.01f};
    float sfxDippingVolume = 0.5f;
    float voxDippingVolume = 0.5f;
    float musicDippingVolume = 0.1f;
    double dippingStartMs = 500;
    double dippingStopMs = 5000;
    // Music, from the music manager's set (0xFFFA7BF6) and the sound manager's 2dMusicVolumeScalar.
    float musicVolume = 0.7f;
    float music2dScalar = 0.75f;
    float musicPriority = 128;
    float musicMinDistance = 5;
    float musicMaxDistance = 64;
    std::uint32_t musicFadeOutMs = 3000;
    std::uint32_t musicPauseFadeMs = 3000;
};

// How fast Sims are animated at each simulator speed index. A sound that has played more than one part in
// that many of its length is cut off when the speed changes to it.
constexpr std::array<double, 5> kAnimationSpeeds{1, 1, 1, 3, 21};

// Fills `tuning` from the sound manager's property set.
void readManagerTuning(const std::map<std::string, std::string>& properties, Tuning& tuning);
// Fills `tuning` from the listener's property set.
void readListenerTuning(const std::map<std::string, std::string>& properties, Tuning& tuning);
void readDippingTuning(const std::map<std::string, std::string>& properties, Tuning& tuning);
void readMusicTuning(const std::map<std::string, std::string>& properties, Tuning& tuning);

} // namespace ts2::audio
