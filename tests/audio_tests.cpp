#include "test_support.hpp"

#include "../app/audio_options_panel.hpp"
#include "../app/listeners.hpp"
#include "audio/ambience.hpp"
#include "audio/ambient_score.hpp"
#include "audio/audio_config.hpp"
#include "audio/bank.hpp"
#include "audio/custom_stations.hpp"
#include "audio/manager.hpp"
#include "audio/mix.hpp"
#include "audio/mp3.hpp"
#include "audio/music.hpp"
#include "audio/music_switch.hpp"
#include "audio/song_settings.hpp"
#include "audio/song_titles.hpp"
#include "audio/mp3.hpp"
#include "audio/names.hpp"
#include "audio/spx.hpp"
#include "audio/stitcher.hpp"
#include "audio/time_stretch.hpp"
#include "audio/track.hpp"
#include "audio/wav.hpp"
#include "audio/xa.hpp"
#include "formats/anim.hpp"
#include "formats/dbpf_writer.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <span>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace ts2::audio;

bool near(float a, float b, float tolerance = 1e-4f) {
    return std::fabs(a - b) <= tolerance;
}

std::vector<std::uint8_t> xaResource(std::uint32_t pcmBytes, std::uint16_t channels, std::uint32_t sampleRate) {
    std::vector<std::uint8_t> data(24, 0);
    data[0] = 'X';
    data[1] = 'A';
    data[4] = static_cast<std::uint8_t>(pcmBytes);
    data[5] = static_cast<std::uint8_t>(pcmBytes >> 8);
    data[6] = static_cast<std::uint8_t>(pcmBytes >> 16);
    data[7] = static_cast<std::uint8_t>(pcmBytes >> 24);
    data[8] = 1;  // PCM
    data[10] = static_cast<std::uint8_t>(channels);
    data[11] = static_cast<std::uint8_t>(channels >> 8);
    data[12] = static_cast<std::uint8_t>(sampleRate);
    data[13] = static_cast<std::uint8_t>(sampleRate >> 8);
    data[14] = static_cast<std::uint8_t>(sampleRate >> 16);
    data[15] = static_cast<std::uint8_t>(sampleRate >> 24);
    data[22] = 16;  // bits
    return data;
}

void soundNamesHashAsTheGameFilesThem() {
    // Misc.package files the "events" set under these, and the base game's Sfx1.package a track
    // named door_open.
    CHECK(soundKey("events") == (SoundKey{0xFFD6C8B9u, 0xC48BBB17u}));
    CHECK(soundKey("aliases") == (SoundKey{0xFF1EBA43u, 0x3CF64D4Bu}));
    CHECK(soundKey("door_open") == (SoundKey{0xFFF17AC7u, 0x85519390u}));
    // Event names keep their capitals, the tracks are filed under the lowercase name (Voice4.package).
    CHECK(soundKey("vox_soc_agree_medA_afa") == (SoundKey{0xFFB1439Fu, 0x264D263Bu}));
}

void modifierListsBecomeMasks() {
    CHECK(modifierMask("destfootstep,sourcefootstep") == ((1u << 16) | (1u << 17)));
    CHECK(modifierMask("sourcefootstep, destfootstep") == ((1u << 16) | (1u << 17)));
    CHECK(modifierMask("lowlifescore") == 0);
    CHECK(modifierMask("objectquality,destsurfacetype") == ((1u << 14) | (1u << 1)));
    // The alias always runs, vox on every name starting with "vox".
    CHECK(eventMask("door_open", 0) == 1u << 20);
    CHECK(eventMask("vox_laugh", 0) == ((1u << 20) | (1u << 18)));
}

void voxSuffixesFollowAgeSexAndVoice() {
    CHECK(voxSuffix({17, 1, 0, 0, 0, 0}) == "tfa");  // a teen girl
    CHECK(voxSuffix({10, 0, 0, 0, 0, 0}) == "ca");   // a child: no sex letter
    CHECK(voxSuffix({2, 0, 0, 0, 0, 0}) == "p");     // a toddler: the age letter alone
    CHECK(voxSuffix({1, 0, 0, 0, 0, 0}) == "b");
    CHECK(voxSuffix({30, 1, 0, 1, 0, 0}) == "afb");  // adults have two voices
    CHECK(voxSuffix({30, 0, 0, 2, 0, 0}) == "ama");
    CHECK(voxSuffix({19, 0, 0, -4321, 0, 0}) == "amb");
    CHECK(voxSuffix({19, 1, 0, -4322, 0, 0}) == "afa");
    CHECK(voxSuffix({60, 0, 0, 1, 0, 0}) == "ema");  // elders have one
    CHECK(voxSuffix({30, 0, 1, 1, 0, 0}) == "amg");  // a ghost
    CHECK(voxSuffix({30, 0, 0, 1, 1, 0}) == "tma");  // person data 0xAF keeps an adult at teen age
    CHECK(voxSuffix({30, 0, 0, 1, 0, 1}) == "nda");  // a dog
    CHECK(voxSuffix({30, 0, 0, 1, 0, 3}) == "nka");  // a cat
}

void trackNamesAppendInBitOrderThenAlias() {
    NameInputs inputs;
    inputs.destSurface = "wood";
    inputs.sourceSurface = "glass";
    inputs.quality = "cheap";
    const std::uint32_t mask = modifierMask("objectquality,sourcesurfacetype,destsurfacetype");
    CHECK(trackName("glass_put", eventMask("glass_put", mask), inputs, {}) == "glass_put_wood_glass_cheap");
    // A modifier without its value leaves the name as it is, the others still run.
    inputs.sourceSurface.reset();
    CHECK(trackName("glass_put", eventMask("glass_put", mask), inputs, {}) == "glass_put_wood_cheap");
    inputs.destFootstep = "wood";
    inputs.sourceFootstep = "heel";
    const std::uint32_t step = eventMask("foot_step", modifierMask("destfootstep,sourcefootstep"));
    CHECK(trackName("foot_step", step, inputs, {}) == "foot_step_wood_heel");
    inputs.destFootstep = "snow";
    inputs.sourceFootstep.reset();
    CHECK(trackName("foot_step", step, inputs, {}) == "foot_step_snow");
    // The alias replaces the full name once, from Misc.package's own example.
    std::map<std::string, std::string> aliases{{"cine_vox_age_teen_adultmT_tfa", "cine_vox_age_teen_adultfT_tfa"}};
    NameInputs teen;
    teen.speaker = Speaker{17, 1, 0, 0, 0, 0};
    CHECK(trackName("cine_vox_age_teen_adultmT", eventMask("cine_vox_age_teen_adultmT", modifierMask("vox")), teen, aliasMap(aliases)) ==
          "cine_vox_age_teen_adultfT_tfa");
    teen.voice = "mrep";
    CHECK(trackName("vox_hello", eventMask("vox_hello", 0), teen, {}) == "vox_hello_mrep");
    // No suffix for an object that is not a person.
    CHECK(trackName("vox_hello", eventMask("vox_hello", 0), {}, {}) == "vox_hello");
}

void surfacesAndSkillsNameTracks() {
    NameInputs inputs;
    inputs.destSurface = "wood";
    inputs.sourceSurface = "glass";
    inputs.destFootstep = "grass";
    inputs.destOnGround = true;
    const std::uint32_t both = modifierMask("destsurfacetype,sourcesurfacetype"), dest = modifierMask("destsurfacetype");
    CHECK(trackName("put", both, inputs, {}) == "put_grass_glass");
    CHECK(trackName("put", dest, inputs, {}) == "put_wood");
    inputs.destOnGround = false;
    CHECK(trackName("put", both, inputs, {}) == "put_wood_glass");

    const NumberWords body = numberWords("0,ls,333, ms,666,hs,1000");
    CHECK(wordFor(body, -5) == "ls" && wordFor(body, 332) == "ls" && wordFor(body, 333) == "ms");
    CHECK(wordFor(body, 999) == "hs" && wordFor(body, 1000) == "hs");
    CHECK(!wordFor(numberWords(""), 5) && !wordFor(numberWords("0,a,10,b"), 5) && !wordFor(numberWords("x,a,10"), 5));
    SkillWords skills;
    skills[6] = numberWords("0,a,100,b,200");
    const std::uint32_t play = modifierMask("creativeskill");
    CHECK(trackName("piano", play, inputs, {}, skills) == "piano");
    inputs.skills.emplace().fill(0);
    (*inputs.skills)[6] = 150;
    CHECK(trackName("piano", play, inputs, {}, skills) == "piano_b");
    CHECK(trackName("piano", modifierMask("physicalskill"), inputs, {}, skills) == "piano");
}

struct FakeVoices : SectionVoices {
    struct Voice {
        std::uint32_t id;
        std::int16_t object;
        std::string track;
        std::uint32_t after;
        double leftMs;
        bool silent;
    };
    std::vector<Voice> voices;
    std::uint32_t nextId = 1;
    double lengthMs = 1000;

    Voice* find(std::uint32_t id) {
        const auto it = std::ranges::find(voices, id, &Voice::id);
        return it == voices.end() ? nullptr : &*it;
    }
    std::uint32_t play(std::int16_t object, const std::string& track, std::uint32_t after) override {
        if (track == "missing") {
            return 0;
        }
        voices.push_back({nextId, object, track, after, lengthMs, false});
        return nextId++;
    }
    void stop(std::uint32_t id) override {
        std::erase_if(voices, [id](const Voice& v) { return v.id == id; });
    }
    void silence(std::uint32_t id) override { find(id)->silent = true; }
    std::optional<Time> time(std::uint32_t id) const override {
        const auto it = std::ranges::find(voices, id, &Voice::id);
        return it == voices.end() ? std::nullopt : std::optional(Time{lengthMs, it->leftMs});
    }
    void run(Stitcher& stitcher, double ms) {
        for (double t = 0; t < ms; t += 50) {
            for (Voice& v : voices) {
                v.leftMs -= find(v.after) == nullptr ? 50 : 0;
            }
            std::erase_if(voices, [](const Voice& v) { return v.leftMs <= 0; });
            stitcher.update(50, *this);
        }
    }
};

void bandSectionsPlayInStep() {
    Stitcher stitcher;
    stitcher.setKinds("djb_,1,kar_,3");
    FakeVoices voices;
    using Cues = std::vector<std::int16_t>;
    stitcher.add("rock_bass_secta_c", 7, voices);
    CHECK(voices.voices.size() == 1 && voices.voices[0].after == 0);
    CHECK(stitcher.takeCues() == Cues{7});
    voices.run(stitcher, 500);
    stitcher.add("rock_bass_sectb_c", 7, voices);
    stitcher.add("rock_piano_secta_h", 8, voices);
    CHECK(voices.voices.size() == 1 && stitcher.takeCues().empty());
    voices.run(stitcher, 250);
    CHECK(voices.voices.size() == 3 && stitcher.takeCues() == Cues{8});
    CHECK(voices.voices[1].track == "rock_bass_sectb_c" && voices.voices[2].track == "rock_piano_sectb_h");
    CHECK(voices.voices[1].after == 1 && voices.voices[2].after == 1);
    voices.run(stitcher, 250);
    CHECK(voices.voices.size() == 2 && voices.find(1) == nullptr);

    stitcher.remove(7, voices);
    CHECK(voices.find(2)->silent && !voices.find(3)->silent);
    CHECK(stitcher.objects() == Cues{8});
    voices.run(stitcher, 1000);
    CHECK(voices.voices.empty() && stitcher.takeCues() == Cues{8});
    voices.run(stitcher, 500);
    stitcher.add("rock_piano_sectc_h", 8, voices);
    voices.run(stitcher, 450);
    CHECK(voices.voices.empty() && stitcher.takeCues() == Cues{8});
    voices.run(stitcher, 50);
    CHECK(voices.voices.size() == 1 && voices.voices[0].track == "rock_piano_sectc_h");
    stitcher.remove(8, voices);
    CHECK(voices.voices.empty() && stitcher.objects().empty());

    stitcher.add("djb_music_slow_seca", 1, voices);
    stitcher.add("djb_music_slow_seca", 2, voices);
    CHECK(voices.voices.size() == 1 && stitcher.objects() == Cues{1});
    CHECK((stitcher.takeCues() == Cues{1, 2}));
    stitcher.clear(voices);
    CHECK(voices.voices.empty() && stitcher.objects().empty());

    stitcher.add("missing", 5, voices);
    stitcher.update(50, voices);
    CHECK(stitcher.objects().empty() && !stitcher.takeCues().empty());
}

void distanceCurveIsTheGames() {
    CHECK(distanceGain(1, 2, 64, 1.2f) == 1);
    CHECK(distanceGain(65, 2, 64, 1.2f) == 0);
    CHECK(near(distanceGain(4, 2, 64, 1.2f), 1 / 2.2f));
    CHECK(near(distanceGain(10, 2, 64, 1.2f), 1 / (4 * 1.2f + 1)));
    CHECK(distanceGain(100, 2, 64, 0) == 1);
}

void listenerAxesDropSeparately() {
    // A camera looking north, level: side is east, the listener 1 above the target.
    const Listener listener = cameraListener({0, -10, 0}, {0, 0, 0}, {0, 0, 1}, listenerPlace({0, -10, 0}, {0, 0, 0}, 1, 0), 0.4f);
    CHECK(near(listener.side[0], 1) && near(listener.forward[1], 1) && near(listener.up[2], 1));
    CHECK(near(listener.position[2], 1));
    CHECK(near(listener.ears[1], -6) && near(listener.ears[2], 0.4f));
    // Four tiles east and four north: each axis drops on its own, the up axis hardly at all.
    const float gain = axisGain(listener, {4, 4, 1}, 2, 64, 1.2f, 1, 0.001f);
    CHECK(near(gain, (1 / 2.2f) * (1 / 2.2f)));
    const float above = axisGain(listener, {0, 0, 9}, 2, 64, 1.2f, 1, 0.001f);
    CHECK(near(above, 1 / ((8.0f / 2 - 1) * 1.2f * 0.001f + 1)));
}

void panIsEqualPowerWithScreenRightPositive() {
    const Listener listener = cameraListener({0, -10, 0}, {0, 0, 0}, {0, 0, 1}, {0, 0, 0}, 1);
    CHECK(near(azimuth(listener, {5, 0, 0}), std::numbers::pi_v<float> / 2));
    const EarGains right = panGains(std::numbers::pi_v<float> / 2);
    CHECK(near(right.right, 1) && near(right.left, 0));
    const EarGains front = panGains(0);
    CHECK(near(front.left, 0.70710678f) && near(front.right, 0.70710678f));
    // A stereo source never pans: each ear gets the same power wherever it is.
    for (float a = -3; a <= 3; a += 0.5f) {
        const auto channels = channelGains(a, 2);
        CHECK(near(channels[0].left * channels[0].left + channels[1].left * channels[1].left, 1));
        CHECK(near(channels[0].right * channels[0].right + channels[1].right * channels[1].right, 1));
    }
    // Straight ahead its left channel is in the left ear only.
    const auto ahead = channelGains(0, 2);
    CHECK(near(ahead[0].left, 1) && near(ahead[0].right, 0) && near(ahead[1].right, 1));
}

void playChanceComparesTheRoll() {
    CHECK(chanceRoll(0) == 0);
    CHECK(chanceRoll(32767) == 100);
    CHECK(chanceRoll(16383) == 49);
    // The game plays when the chance is at least the roll: a roll of 52 against 50 is dropped.
    CHECK(!chancePlays(50, 52));
    CHECK(chancePlays(50, 50));
    CHECK(chancePlays(0, 100));
    AudioRandom a(7), b(7);
    CHECK(a.next() == b.next());
}

void effectivePriorityFadesOverTheLastQuarterSecond() {
    CHECK(near(effectivePriority(100, 0.5f, 1000), 50));
    CHECK(near(effectivePriority(100, 1, 100), 40));
}

TrackSettings oneShot(float priority = 100) {
    TrackSettings s;
    s.priority = priority;
    return s;
}

Request request(std::uint32_t track, std::int16_t object, Group group = Group::Sfx) {
    Request r;
    r.track = {track, 1};
    r.event = r.track;
    r.object = object;
    r.group = group;
    return r;
}

void voiceLimitStealsOnlyLowerPriorities() {
    const std::vector<SampleKey> samples{{1, 1}};
    Tuning tuning;
    tuning.maxSoundsByGroup[0] = {1, 1, 1};
    Manager manager;
    manager.setTuning(tuning);
    // One more than the limit plays, as the count is taken before the new sound.
    CHECK(manager.start(request(1, 1), oneShot(50), samples, 0));
    CHECK(manager.start(request(2, 2), oneShot(100), samples, 0));
    // Full: the lowest one-shot is stolen only for a strictly higher priority.
    Dropped why = Dropped::None;
    CHECK(!manager.start(request(3, 3), oneShot(50), samples, 0, &why));
    CHECK(why == Dropped::NoVoice);
    CHECK(manager.start(request(4, 4), oneShot(80), samples, 0));
    (void)manager.update(0);
    CHECK(manager.instances().size() == 2);
    // Loops are never stolen.
    Manager loops;
    loops.setTuning(tuning);
    TrackSettings loop = oneShot(10);
    loop.looping = true;
    CHECK(loops.start(request(1, 1), loop, samples, 0));
    CHECK(loops.start(request(2, 2), loop, samples, 0));
    CHECK(!loops.start(request(3, 3), oneShot(1000), samples, 0));
}

void pauseDropsOneShotsAndHoldsLoops() {
    const std::vector<SampleKey> samples{{1, 1}};
    Manager manager;
    manager.setGamePaused(true);
    Dropped why = Dropped::None;
    CHECK(!manager.start(request(1, 1), oneShot(), samples, 0, &why));
    CHECK(why == Dropped::GroupPaused);
    TrackSettings loop;
    loop.looping = true;
    const auto id = manager.start(request(2, 1), loop, samples, 0);
    CHECK(id);
    CHECK(manager.start(request(3, 0, Group::Ui), oneShot(), samples, 0));
    auto outputs = manager.update(16);
    for (const auto& output : outputs) {
        CHECK(output.advancing == (output.id != *id));
    }
    // Unpaused, the loop goes on.
    manager.setGamePaused(false);
    outputs = manager.update(16);
    CHECK(outputs.size() == 2 && outputs[0].advancing);
}

void everySoundWaitsWhileThePlayerIsAway() {
    const std::vector<SampleKey> samples{{1, 1}};
    constexpr std::array kGroups{Group::Sfx, Group::Voice, Group::Music, Group::Ui, Group::Cinematic, Group::Stereo, Group::Television};
    TrackSettings fading = oneShot();
    fading.fadeOutMs = 1000;
    Manager manager;
    std::uint32_t track = 1;
    for (const Group group : kGroups) {
        CHECK(manager.start(request(track++, 0, group), fading, samples, 0));
    }
    const auto before = manager.update(16);
    manager.setAway(true);
    CHECK(manager.away());
    for (const auto& output : manager.update(16)) {
        CHECK(!output.advancing);
    }
    manager.setAway(false);
    const auto after = manager.update(16);
    CHECK(before.size() == kGroups.size() && after.size() == before.size());
    for (std::size_t i = 0; i < after.size(); ++i) {
        CHECK(after[i].advancing && near(after[i].mono.left, before[i].mono.left));
    }
}

void soundsStartedWhileAwayWait() {
    const std::vector<SampleKey> samples{{1, 1}};
    Manager manager;
    manager.setMuted(true);
    manager.setAway(true);
    Dropped why = Dropped::None;
    CHECK(!manager.start(request(1, 0, Group::Ui), oneShot(), samples, 0, &why) && why == Dropped::GroupPaused);
    TrackSettings loop;
    loop.looping = true;
    const auto held = manager.start(request(2, 1), loop, samples, 0);
    const auto song = manager.start(request(3, 0, Group::Music), oneShot(), samples, 0);
    const auto ended = manager.start(request(4, 2), loop, samples, 0);
    CHECK(held && song && ended);
    for (const auto& output : manager.update(16)) {
        CHECK(!output.advancing);
    }
    manager.end(*ended);
    manager.setGamePaused(true);
    (void)manager.update(16);
    manager.setAway(false);
    const auto outputs = manager.update(16);
    CHECK(outputs.size() == 2 && manager.find(*ended) == nullptr);
    for (const auto& output : outputs) {
        CHECK(output.advancing == (output.id == *song) && near(output.mono.left, 0));
    }
}

void groupVolumesMutesAndDippingScaleTheMix() {
    const std::vector<SampleKey> samples{{1, 1}};
    const float centre = std::sqrt(0.5f);
    Manager manager;
    CHECK(manager.start(request(1, 1), oneShot(), samples, 0));
    auto out = manager.update(0);
    CHECK(out.size() == 1 && near(out[0].mono.left, centre));
    manager.setGroupVolume(Group::Sfx, 0.5f);
    out = manager.update(0);
    CHECK(near(out[0].mono.left, centre * 0.5f));
    manager.setGroupMuted(Group::Sfx, true);
    out = manager.update(0);
    CHECK(near(out[0].mono.left, 0));
    manager.setGroupMuted(Group::Sfx, false);
    // --mute silences everything without losing the levels.
    manager.setMuted(true);
    out = manager.update(0);
    CHECK(near(out[0].mono.left, 0));
    manager.setMuted(false);
    out = manager.update(0);
    CHECK(near(out[0].mono.left, centre * 0.5f));
}

void cinematicDippingFadesAndComesBack() {
    Tuning tuning;
    tuning.sfxDippingVolume = 0.2f;
    tuning.voxDippingVolume = 0.3f;
    tuning.musicDippingVolume = 0.1f;
    tuning.dippingStartMs = 500;
    tuning.dippingStopMs = 5000;
    Manager manager;
    manager.setTuning(tuning);
    const std::vector<SampleKey> samples{{1, 1}};
    CHECK(manager.start(request(1, 1), oneShot(), samples, 0));
    const float centre = std::sqrt(0.5f);
    manager.setDipping(true);
    // Half of the start time takes the effects half way down to 0.2.
    auto out = manager.update(250);
    CHECK(near(out[0].mono.left, centre * 0.6f));
    out = manager.update(250);
    CHECK(near(out[0].mono.left, centre * 0.2f));
    // Coming back takes the stop time.
    manager.setDipping(false);
    out = manager.update(2500);
    CHECK(near(out[0].mono.left, centre * 0.6f));
    out = manager.update(2500);
    CHECK(near(out[0].mono.left, centre));
    // The stereo dips with the music, and ambience doesn't dip at all.
    Manager groups;
    groups.setTuning(tuning);
    Request stereo = request(2, 2);
    stereo.group = Group::Stereo;
    Request ambience = request(3, 3);
    ambience.group = Group::Ambience;
    CHECK(groups.start(stereo, oneShot(), samples, 0) && groups.start(ambience, oneShot(), samples, 0));
    groups.setDipping(true);
    out = groups.update(500);
    CHECK(out.size() == 2 && near(out[0].mono.left, centre * 0.1f) && near(out[1].mono.left, centre));
}

void tvSoundIsSilentPastItsRangeAndFollowsSpeed() {
    const std::vector<SampleKey> samples{{0, 0}};
    TrackSettings settings = oneShot();
    settings.positional = true;
    settings.minDistance = 4;
    settings.maxDistance = 32;
    Request tv = request(1, 5, Group::Television);
    tv.position = Vec3{100, 0, 0};
    Request effect = request(2, 6);
    effect.position = Vec3{2, 0, 0};
    Manager manager;
    Tuning tuning;
    tuning.speedPitch = {0, 0, 1, 1.1f, 1.25f};
    tuning.speedVolume = {0, 0, 1, 0.9f, 0.66f};
    manager.setTuning(tuning);
    const auto id = manager.start(tv, settings, samples, 0);
    CHECK(id && manager.start(effect, settings, samples, 0));
    manager.moveObject(6, {100, 0, 0});
    (void)manager.update(100);
    auto out = manager.update(100);
    CHECK(out.size() == 1 && out[0].id == *id && out[0].mono.left == 0 && out[0].advancing);
    manager.moveObject(5, {2, 0, 0});
    out = manager.update(100);
    CHECK(out.size() == 1 && out[0].mono.left + out[0].mono.right > 0 && out[0].tempo == 0);
    const float normal = out[0].mono.left;
    manager.setSpeedIndex(3);
    out = manager.update(100);
    CHECK(out.size() == 1 && near(out[0].mono.left, normal * 0.9f) && near(out[0].pitch, 1.1f) && out[0].tempo == 3 && out[0].advancing);
    manager.setSpeedIndex(4);
    out = manager.update(100);
    CHECK(out.size() == 1 && near(out[0].mono.left, normal * 0.66f) && near(out[0].pitch, 1.25f) && out[0].tempo == 21);
    manager.setSpeedIndex(2);
    out = manager.update(100);
    CHECK(out.size() == 1 && near(out[0].mono.left, normal) && out[0].pitch == 1 && out[0].tempo == 0);
}

Pcm tone(double hertz, double seconds, std::uint16_t channels) {
    Pcm pcm;
    pcm.sampleRate = 22050;
    pcm.channels = channels;
    const auto frames = static_cast<std::size_t>(seconds * pcm.sampleRate);
    for (std::size_t i = 0; i < frames; ++i) {
        const double wave = std::sin(2 * std::numbers::pi * hertz * static_cast<double>(i) / pcm.sampleRate);
        for (std::uint16_t c = 0; c < channels; ++c) {
            pcm.samples.push_back(static_cast<std::int16_t>(wave * 10000 / (c + 1)));
        }
    }
    return pcm;
}

void stretchedSoundKeepsItsPitch() {
    const Pcm pcm = tone(441, 30, 2);
    const double plain = 22050.0 / 48000;
    for (const double tempo : {3.0, 21.0}) {
        TimeStretch stretch;
        double position = 0;
        int rises = 0;
        float last = 0, loudest = 0, jump = 0;
        for (int i = 0; i < 48000; ++i) {
            const auto now = stretch.next(pcm, position, plain, true);
            rises += last < 0 && now[0] >= 0 ? 1 : 0;
            jump = std::max(jump, std::abs(now[0] - last));
            last = now[0];
            if (i >= 24000) {
                loudest = std::max(loudest, std::abs(now[0]));
            }
            CHECK(near(now[1], now[0] / 2, 2.0f));
            position += plain * tempo;
        }
        CHECK(rises > 430 && rises < 452);
        CHECK(loudest > 9000 && loudest < 10100);
        CHECK(jump < 700);
    }
}

void stretchedSoundReturnsToThePlainOne() {
    const Pcm pcm = tone(441, 10, 1);
    const double plain = 22050.0 / 48000;
    TimeStretch stretch;
    double position = 1000;
    for (int i = 0; i < 10000; ++i) {
        (void)stretch.next(pcm, position, plain, true);
        position += plain * 3;
    }
    CHECK(stretch.active());
    int left = 0;
    float jump = 0, last = 0, now = 0;
    while (stretch.active() && left < 10000) {
        now = stretch.next(pcm, position, plain, false)[0];
        jump = left > 0 ? std::max(jump, std::abs(now - last)) : 0;
        last = now;
        position += plain;
        ++left;
    }
    CHECK(left <= static_cast<int>(2 * TimeStretch::kHalfPiece) + 1);
    CHECK(now == soundAt(pcm, position - plain)[0]);
    CHECK(jump < 700);
}

void stretchingStaysInsideTheSound() {
    for (const std::size_t frames : {std::size_t{0}, std::size_t{1}, std::size_t{700}, std::size_t{3000}}) {
        Pcm pcm = tone(441, 1, 1);
        pcm.samples.resize(frames);
        for (const double rate : {0.0, 0.5, 3.7}) {
            TimeStretch stretch;
            double position = 0;
            for (int i = 0; i < 6000; ++i) {
                CHECK(std::isfinite(stretch.next(pcm, position, rate, true)[0]));
                position += 9.6;
            }
        }
    }
    const auto past = soundAt(tone(441, 1, 1), 1e12);
    CHECK(past[0] == 0 && past[1] == 0);
}

void musicTuningReadsItsValues() {
    Tuning tuning;
    readMusicTuning({{"defaultmusicvolume", ".7"}, {"musicpriority", "128"}, {"trackfadeouttime", "3000"},
                     {"musicmindistance", "5"}, {"musicmaxdistance", "64"}},
                    tuning);
    readManagerTuning({{"2dMusicVolumeScalar", "0.75"}}, tuning);
    CHECK(near(tuning.musicVolume, 0.7f) && near(tuning.music2dScalar, 0.75f) && near(tuning.musicPriority, 128));
    CHECK(tuning.musicFadeOutMs == 3000 && near(tuning.musicMinDistance, 5) && near(tuning.musicMaxDistance, 64));
}

void customStationsReadAndWriteTheirFile() {
    const std::vector<CustomStation> stations{{"Mine & more", {{0xFF82AD9E, 0xDEBFE7F5}, {0xFF4A6CF8, 0xA570A39F}}}, {"Empty", {}}};
    const std::string xml = writeCustomStations(stations);
    CHECK(xml.find("<Station Name=\"Mine &amp; more\">") != std::string::npos);
    CHECK(xml.find("<Song ID1=\"0xff82ad9e\" ID2=\"0xdebfe7f5\"/>") != std::string::npos);
    CHECK(xml.find("Empty") == std::string::npos);  // a station without songs is not written
    const auto back = parseCustomStations(xml);
    CHECK(back && back->size() == 1 && (*back)[0] == stations[0]);
    // The ids may come in either order, with single quotes, and a song with a bad id is left out.
    const auto loose = parseCustomStations("<?xml version=\"1.0\"?><!-- mine --><CustomStations><Station Name='A'><Songs>"
                                           "<Song ID2='2' ID1='0x10'/><Song ID1='x' ID2='3'/><Song ID1='5'/></Songs></Station></CustomStations>");
    CHECK(loose && loose->size() == 1 && (*loose)[0].songs.size() == 1 && (*loose)[0].songs[0] == (CustomSong{0x10, 2}));
    CHECK(!parseCustomStations("<Other/>") && !parseCustomStations("") && parseCustomStations("<CustomStations></CustomStations>")->empty());
}

void songSettingsReadAndWriteTheirFile() {
    // Three songs of a station, the middle one off, as a station folder's file holds them.
    const std::vector<std::uint8_t> file{0x62, 0x48, 0xEA, 0x2B, 0x02, 0x00, 0x03, 0x00, 0x00, 0x00,
                                         0xE1, 0x08, 0xA9, 0xCB, 0x08, 0x72, 0x19, 0xFF, 0x01,
                                         0xE1, 0x08, 0xA9, 0xCB, 0x79, 0x2D, 0x37, 0xFF, 0x00,
                                         0xE1, 0x08, 0xA9, 0xCB, 0x8D, 0xB8, 0x4A, 0xFF, 0x01};
    const auto settings = parseSongSettings(file);
    CHECK(settings && settings->songs.size() == 3);
    CHECK(settings->enabled(0xFF197208) && !settings->enabled(0xFF372D79) && settings->enabled(0xFF4AB88D));
    CHECK(settings->enabled(0xFF000001));  // a song the file does not list plays
    CHECK(writeSongSettings(*settings) == file);
    // A cut-short file, extra bytes, another magic or another type are refused.
    CHECK(!parseSongSettings(std::span(file).first(file.size() - 1)));
    auto longer = file;
    longer.push_back(0);
    CHECK(!parseSongSettings(longer));
    auto other = file;
    other[0] = 0;
    CHECK(!parseSongSettings(other));
    other = file;
    other[10] = 0;
    CHECK(!parseSongSettings(other) && !parseSongSettings({}));
}

void songTitlesAreFoundByTheHashOfTheDefaultText() {
    ts2::str::StringTable table;
    for (const auto& [language, text] : std::vector<std::pair<int, const char*>>{
             {1, "Techno"}, {1, "Banana Blaster"}, {3, "Techno"}, {3, "La guerre des bananes"}}) {
        ts2::str::Entry entry;
        entry.language = static_cast<std::uint8_t>(language);
        entry.value = text;
        table.entries.push_back(entry);
    }
    SongTitles titles;
    titles.add(table);
    // 0xFF82AD9E is CRC24 of "Banana Blaster", the id its song has.
    CHECK(titles.title(0xFF82AD9E, 1) && *titles.title(0xFF82AD9E, 1) == "Banana Blaster");
    CHECK(*titles.title(0xFF82AD9E, 3) == "La guerre des bananes");
    CHECK(*titles.title(0xFF82AD9E, 9) == "Banana Blaster");  // no text in that language
    CHECK(titles.title(0xFF000001, 1) == nullptr);
    // The station's own name is a row too: pop's id is the hash of "pop".
    ts2::str::StringTable pop;
    ts2::str::Entry name;
    name.value = "Pop";
    pop.entries.push_back(name);
    titles.add(pop);
    CHECK(titles.title(0xFF23C3BF, 1) && *titles.title(0xFF23C3BF, 1) == "Pop");
}

void playlistPlaysEverySongBeforeRepeatingAndNeverTwiceInARow() {
    std::vector<SampleKey> songs;
    for (std::uint32_t i = 1; i <= 5; ++i) {
        songs.push_back({i, 0});
    }
    Playlist playlist(songs, 7);
    std::vector<std::uint32_t> heard;
    for (int i = 0; i < 20; ++i) {
        const SampleKey next = playlist.upcoming();
        const SampleKey taken = playlist.take();
        CHECK(next.instance == taken.instance);
        heard.push_back(taken.instance);
    }
    for (std::size_t round = 0; round < 4; ++round) {
        std::set<std::uint32_t> once(heard.begin() + static_cast<std::ptrdiff_t>(round * 5),
                                     heard.begin() + static_cast<std::ptrdiff_t>(round * 5 + 5));
        CHECK(once.size() == 5);
    }
    for (std::size_t i = 1; i < heard.size(); ++i) {
        CHECK(heard[i] != heard[i - 1]);
    }
    CHECK(Playlist({}, 1).empty());
}

void customStationsAreFoundByNameAndPlayTheirInstalledSongs() {
    const std::vector<CustomStation> stations{{"My Mix", {{1, 2}, {3, 4}, {5, 6}}}, {"Other", {}}};
    CHECK(findCustomStation(stations, "my mix") == &stations[0]);
    CHECK(findCustomStation(stations, "OTHER") == &stations[1]);
    CHECK(findCustomStation(stations, "my") == nullptr && findCustomStation({}, "x") == nullptr);
    // Songs the install lacks are left out, and the order is the station's.
    const auto find = [](std::uint32_t id1, std::uint32_t id2) -> std::optional<SampleKey> {
        return id1 == 3 ? std::nullopt : std::optional<SampleKey>(SampleKey{id1 * 10, id2});
    };
    const auto songs = customStationSongs(stations[0], find);
    CHECK(songs.size() == 2 && songs[0].instance == 10 && songs[0].instanceHigh == 2 && songs[1].instance == 50);
    CHECK(customStationSongs(stations[1], find).empty());
}

void aStationNameIsCheckedAndNumbered() {
    CHECK(goodStationName("My Mix 2") && goodStationName("  ") && goodStationName("Rock & \"Roll\""));
    for (const char* bad : {"my_mix", "a/b", "a\\b", "a:b", "a;b", "a*b", "a?b", "<a", "a>", "a|b"}) {
        CHECK(!goodStationName(bad));
    }
    std::vector<CustomStation> stations{{"Mix", {{1, 1}}}, {"Mix1", {{2, 2}}}};
    CHECK(putCustomStation(stations, std::nullopt, {" Mix ", {{3, 3}}}) == "Mix2");
    CHECK(putCustomStation(stations, std::nullopt, {"mix", {}}) == "mix");
    CHECK(putCustomStation(stations, std::nullopt, {"  ", {}}) == "New Station");
    CHECK(putCustomStation(stations, std::nullopt, {"", {}}) == "New Station1");
    CHECK(putCustomStation(stations, 0, {"Mix", {{4, 4}}}) == "Mix");
    CHECK(stations.size() == 6 && stations.front().name == "Mix1" && (stations.back() == CustomStation{"Mix", {{4, 4}}}));
    CHECK(putCustomStation(stations, 99, {"Last", {}}) == "Last" && stations.size() == 7);
}

std::vector<std::uint8_t> wavFile(int kind, int channels, int bits, const std::vector<std::uint8_t>& sound, bool unknownSize = false) {
    std::vector<std::uint8_t> file;
    const auto text = [&](const char* name) { file.insert(file.end(), name, name + 4); };
    const auto number = [&](std::size_t value, int bytes) {
        for (int i = 0; i < bytes; ++i) {
            file.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
        }
    };
    text("RIFF");
    number(0, 4);
    text("WAVE");
    text("LIST");
    number(3, 4);
    number(0, 4);
    text("fmt ");
    number(16, 4);
    number(static_cast<std::size_t>(kind), 2);
    number(static_cast<std::size_t>(channels), 2);
    number(22050, 4);
    number(static_cast<std::size_t>(22050 * channels * bits / 8), 4);
    number(static_cast<std::size_t>(channels * bits / 8), 2);
    number(static_cast<std::size_t>(bits), 2);
    text("data");
    number(unknownSize ? 0 : sound.size(), 4);
    file.insert(file.end(), sound.begin(), sound.end());
    return file;
}

void wavFilesDecode() {
    const Pcm stereo = decodeWav(wavFile(1, 2, 16, {0x01, 0x00, 0xFF, 0xFF, 0x00, 0x80, 0xFF, 0x7F, 0x55}));
    CHECK(stereo.channels == 2 && stereo.sampleRate == 22050);
    CHECK((stereo.samples == std::vector<std::int16_t>{1, -1, -32768, 32767}));
    const Pcm mono = decodeWav(wavFile(1, 1, 8, {128, 0, 255}, true));
    CHECK(mono.channels == 1 && (mono.samples == std::vector<std::int16_t>{0, -32768, 32512}));
}

void wavRejectsWhatItCantPlay() {
    const std::vector<std::uint8_t> sound(16, 1);
    auto cut = wavFile(1, 2, 16, sound);
    cut.resize(30);
    auto other = wavFile(1, 2, 16, sound);
    other[0] = 'X';
    for (const auto& file : {wavFile(3, 2, 16, sound), wavFile(1, 2, 24, sound), wavFile(1, 0, 16, sound), wavFile(1, 6, 16, sound),
                             wavFile(1, 2, 16, {}), cut, other, std::vector<std::uint8_t>{}}) {
        bool refused = false;
        try {
            (void)decodeWav(file);
        } catch (const std::runtime_error&) {
            refused = true;
        }
        CHECK(refused);
    }
}

void aFolderGivesItsMp3AndWavFilesAsThePlayersSongs() {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "neots2-folder-songs-test";
    fs::remove_all(root);
    fs::create_directories(root / "pop");
    // A name outside the system's code page must not stop the scan.
    const fs::path odd = fs::path(u8"\u591c\u306b.mp3");
    for (const fs::path& name : {fs::path("b side.MP3"), fs::path("A Song.mp3"), fs::path("notes.txt"), fs::path("clip.wav"), odd}) {
        std::ofstream(root / "pop" / name) << "x";
    }
    const auto files = folderSongFiles(root / "pop");
    CHECK(files.size() == 4);
    CHECK(files.size() == 4 && files[0].filename() == "A Song.mp3" && files[1].filename() == "b side.MP3" && files[2].filename() == "clip.wav");
    CHECK(folderSongFiles(root / "missing").empty());
    // The ids the game wrote for two songs of these names: the name is hashed as written, not in
    // lowercase.
    CHECK(playerSongIds("TesT soNg A").id1 == 0xFFE7F282 && playerSongIds("TesT soNg B").id1 == 0xFFEB6B74);
    CHECK(playerSongIds("test song a").id1 != 0xFFE7F282);
    CHECK(playerSongIds("test song a").id2 == playerSongIds("TesT soNg A").id2 && playerSongIds("test song a").id2 != 0);
    CHECK((playerSongIds("12345678 mix 00ABcdEF") == CustomSong{0xABCDEF, 0}));
    CHECK((playerSongIds("1234abcd mix") == CustomSong{0x1234ABCD, 0}));
    CHECK(playerSongIds("00000000").id1 >= 0xFF000000 && playerSongIds("abcdef1").id2 != 0);
    CHECK(playerSongIds("12345678 00000000").id1 >= 0xFF000000 && playerSongIds("12345678 00000000").id2 != 0);
    // A folder that is not one of the game's music categories is not a station, and adds no songs.
    Bank bank;
    bank.addFolderSongs(root);
    CHECK(bank.songs("pop").empty() && bank.categories().empty());
    bank.addFolderSongs(root / "missing");
    fs::remove_all(root);
}

// The game looks in the speaker's room first, then on its storey, then anywhere, and takes the nearest.
void aWallSpeakerPicksTheNearestPlayingStereo() {
    const auto at = [](float x, float y, float z, std::optional<int> room = std::nullopt, std::optional<int> level = std::nullopt) {
        return WallPlace{Vec3{x, y, z}, room, level};
    };
    const WallPlace speaker = at(0, 0, 0, 4, 1);
    CHECK(!nearestSource(speaker, {}));
    CHECK(!nearestSource(speaker, {{at(1, 0, 0, 4, 1), false}}));
    // The nearer stereo wins, and one that isn't playing is passed over.
    CHECK(nearestSource(speaker, {{at(5, 0, 0), true}, {at(2, 0, 0), true}, {at(1, 0, 0), false}}) == 1);
    // A stereo in the speaker's room wins over a nearer one in another room, and the nearest in the room is taken.
    CHECK(nearestSource(speaker, {{at(1, 0, 0, 5, 1), true}, {at(9, 0, 0, 4, 1), true}, {at(6, 0, 0, 4, 1), true}}) == 2);
    // With none in the room, one on the speaker's storey wins over a nearer one on another.
    CHECK(nearestSource(speaker, {{at(0, 0, 3, 7, 2), true}, {at(8, 0, 0, 5, 1), true}}) == 1);
    // With none on the storey, the nearest of all, and a tie goes to the earlier stereo.
    CHECK(nearestSource(speaker, {{at(0, 0, 6, 7, 3), true}, {at(0, 0, 3, 8, 2), true}}) == 1);
    CHECK(nearestSource(speaker, {{at(2, 0, 0), true}, {at(0, 2, 0), true}}) == 0);
    // A room or storey that is not known matches none.
    CHECK(nearestSource(at(0, 0, 0), {{at(5, 0, 0), true}, {at(2, 0, 0), true}}) == 1);
    // A stereo with no place is the farthest, but still chosen when it is the only one.
    CHECK(nearestSource(speaker, {{WallPlace{}, true}, {at(9, 0, 0), true}}) == 1);
    CHECK(nearestSource(speaker, {{WallPlace{}, true}}) == 0);
    CHECK(nearestSource(WallPlace{}, {{at(1, 0, 0), true}, {at(2, 0, 0), true}}) == 0);
}

void oneSoundPausesAndFadesOut() {
    const std::vector<SampleKey> samples{{1, 1}};
    const float centre = std::sqrt(0.5f);
    Manager manager;
    const auto id = manager.start(request(1, 0, Group::Music), oneShot(), samples, 0);
    CHECK(id.has_value());
    // A pause with no fade is silent and holds at once, and resuming brings it back at once.
    manager.pause(*id, true, 0);
    auto out = manager.update(10);
    CHECK(out.size() == 1 && near(out[0].mono.left, 0) && !out[0].advancing);
    manager.pause(*id, false, 0);
    out = manager.update(10);
    CHECK(near(out[0].mono.left, centre) && out[0].advancing);
    // A fade-out takes its time, then the sound is gone.
    manager.fadeOut(*id, 1000);
    out = manager.update(500);
    CHECK(out.size() == 1 && near(out[0].mono.left, centre * 0.5f, 1e-3f));
    out = manager.update(600);
    CHECK(out.empty() && manager.find(*id) == nullptr);
}

void biquadFiltersPassTheirBand() {
    // A tone of one frequency through a filter, as the loudness of what is left once it has settled.
    const auto level = [](Biquad filter, float hz) {
        float peak = 0;
        for (int i = 0; i < 4800; ++i) {
            const float out = filter.process(std::sin(2 * std::numbers::pi_v<float> * hz * static_cast<float>(i) / 48000.0f));
            if (i > 2400) {
                peak = std::max(peak, std::fabs(out));
            }
        }
        return peak;
    };
    // The cheap stereo's band: low-pass 8500 Hz, high-pass 3500 Hz.
    CHECK(level(Biquad::lowpass(8500, 48000), 200) > 0.98f);
    CHECK(near(level(Biquad::lowpass(8500, 48000), 8500), 0.7071f, 0.02f));
    CHECK(level(Biquad::lowpass(8500, 48000), 20000) < 0.2f);
    CHECK(level(Biquad::highpass(3500, 48000), 200) < 0.01f);
    CHECK(near(level(Biquad::highpass(3500, 48000), 3500), 0.7071f, 0.02f));
    CHECK(level(Biquad::highpass(3500, 48000), 15000) > 0.95f);
    // A cutoff of 0 leaves the sound as it is.
    CHECK(near(level(Biquad::lowpass(0, 48000), 1000), 1, 1e-4f) && near(level(Biquad::highpass(0, 48000), 1000), 1, 1e-4f));
}

void dippingTuningReadsItsValues() {
    Tuning tuning;
    readDippingTuning({{"sfxdippingvolume", "0.2"}, {"voxdippingvolume", "0.3"}, {"musicdippingvolume", "0.1"},
                       {"dippingstarttime", "0.5"}, {"dippingstoptime", "5"}},
                      tuning);
    CHECK(near(tuning.sfxDippingVolume, 0.2f) && near(tuning.voxDippingVolume, 0.3f) && near(tuning.musicDippingVolume, 0.1f));
    CHECK(tuning.dippingStartMs == 500 && tuning.dippingStopMs == 5000);
    // A broken value leaves the default.
    Tuning fallback;
    readDippingTuning({{"sfxdippingvolume", "x"}}, fallback);
    CHECK(near(fallback.sfxDippingVolume, 0.5f) && fallback.dippingStopMs == 5000);
}

// 0.2 s of a 440 Hz tone, stereo 44.1 kHz at 32 kbit/s, made with ffmpeg.
const std::uint8_t kTinyMp3[] = {
    0xff, 0xfb, 0x10, 0x64, 0x00, 0x00, 0x00, 0x79, 0x06, 0xd3, 0x85, 0x30, 0x00, 0x0a, 0x00, 0x00,
    0x0d, 0x20, 0xa0, 0x00, 0x01, 0x04, 0x08, 0x33, 0x4a, 0x19, 0xa1, 0x00, 0x00, 0x00, 0x00, 0x34,
    0x83, 0x00, 0x00, 0x00, 0x12, 0xc4, 0xb3, 0x38, 0xce, 0x04, 0x00, 0x40, 0x1a, 0x13, 0x1f, 0xbb,
    0x6f, 0x87, 0x87, 0x97, 0x98, 0x43, 0xc2, 0x50, 0x15, 0xa5, 0x60, 0x0a, 0x30, 0xd6, 0x01, 0x86,
    0x83, 0xc4, 0x5d, 0x1b, 0x61, 0x75, 0xc6, 0x86, 0xaf, 0xff, 0x7c, 0x28, 0x0f, 0x80, 0x83, 0x5c,
    0x2a, 0x0a, 0xfd, 0x8a, 0x70, 0x06, 0xe0, 0x00, 0x63, 0x8c, 0x66, 0x63, 0x46, 0x3f, 0xa3, 0x8c,
    0x56, 0x1d, 0x95, 0x53, 0x53, 0x65, 0x28, 0x1e, 0xff, 0xfb, 0x12, 0x64, 0x0a, 0x03, 0xf0, 0x8f,
    0x06, 0xd5, 0xa7, 0x60, 0x00, 0x08, 0x00, 0x00, 0x0d, 0x20, 0xe0, 0x00, 0x01, 0x02, 0x44, 0x1d,
    0x58, 0x84, 0xe1, 0x82, 0x60, 0x00, 0x00, 0x34, 0x80, 0x00, 0x00, 0x04, 0xf0, 0x00, 0xf0, 0x46,
    0x14, 0x95, 0x82, 0x26, 0x9c, 0x76, 0x00, 0xf9, 0x2d, 0x61, 0xda, 0xfe, 0x69, 0x69, 0xd0, 0x72,
    0x21, 0x06, 0x34, 0x4f, 0x03, 0x43, 0x04, 0x65, 0xa4, 0xa4, 0x90, 0x05, 0x1d, 0x20, 0x98, 0x02,
    0x92, 0x37, 0x28, 0x30, 0xd9, 0x12, 0x2d, 0x80, 0x08, 0x59, 0x91, 0xab, 0x4d, 0x29, 0x74, 0x84,
    0x40, 0xe6, 0x83, 0xee, 0x7f, 0x0e, 0xcb, 0x88, 0xd1, 0x10, 0x12, 0x59, 0x28, 0x1a, 0xf0, 0x00,
    0xf0, 0xff, 0xfb, 0x10, 0x64, 0x1a, 0x83, 0xf0, 0x88, 0x07, 0x50, 0x01, 0x9b, 0x30, 0x98, 0x00,
    0x00, 0x0d, 0x20, 0x00, 0x00, 0x01, 0x01, 0xbc, 0x1b, 0x57, 0x00, 0x60, 0xc0, 0xb0, 0x00, 0x00,
    0x34, 0x80, 0x00, 0x00, 0x04, 0x4c, 0x01, 0x2b, 0x06, 0x25, 0x51, 0xd8, 0x0d, 0x91, 0xa8, 0x5d,
    0x1a, 0x70, 0x0d, 0x30, 0x00, 0x32, 0x94, 0x0e, 0xc7, 0x82, 0x9e, 0x5e, 0xd8, 0x81, 0x2b, 0x00,
    0x89, 0x3c, 0x9a, 0x00, 0x4d, 0x04, 0x86, 0xa3, 0x24, 0x0a, 0x9c, 0x5e, 0xe1, 0x82, 0x04, 0x62,
    0x08, 0x55, 0x70, 0x0d, 0x30, 0x00, 0x2b, 0x12, 0x0f, 0x47, 0x42, 0xff, 0x5e, 0xb9, 0x05, 0x65,
    0x02, 0x14, 0x4d, 0x81, 0x9f, 0x00, 0x0b, 0x1c, 0x02, 0xff, 0xfb, 0x12, 0x64, 0x2d, 0x03, 0xf0,
    0x87, 0x07, 0x50, 0x03, 0x79, 0x31, 0x08, 0x00, 0x00, 0x0d, 0x20, 0x00, 0x00, 0x01, 0x02, 0x18,
    0x1b, 0x5a, 0x83, 0x61, 0x22, 0x60, 0x00, 0x00, 0x34, 0x80, 0x00, 0x00, 0x04, 0x56, 0x00, 0x5a,
    0x4d, 0xd8, 0x03, 0x64, 0x70, 0x5d, 0x1a, 0xca, 0xac, 0xa9, 0xd1, 0x15, 0x04, 0x32, 0xae, 0x23,
    0xa4, 0x27, 0x24, 0xec, 0x48, 0x02, 0x89, 0x87, 0x60, 0x11, 0x15, 0xf0, 0x00, 0x9e, 0x21, 0x97,
    0x08, 0x21, 0x66, 0x45, 0xab, 0x47, 0x22, 0xa1, 0x80, 0x53, 0x27, 0xe7, 0x32, 0x40, 0x57, 0x28,
    0xdd, 0x44, 0x29, 0x2f, 0xce, 0xdb, 0xe8, 0x91, 0x87, 0x02, 0x19, 0xb9, 0x12, 0x9d, 0x6e, 0xbc,
    0xae, 0x37, 0xff, 0xfb, 0x10, 0x64, 0x3e, 0x83, 0xf0, 0x84, 0x07, 0x56, 0x21, 0x18, 0x18, 0x98,
    0x00, 0x00, 0x0d, 0x20, 0x00, 0x00, 0x01, 0x01, 0xf4, 0x1b, 0x42, 0x04, 0xed, 0x22, 0x60, 0x00,
    0x00, 0x34, 0x80, 0x00, 0x00, 0x04, 0x1b, 0xcd, 0x30, 0x03, 0x8c, 0xd6, 0xe7, 0x14, 0x12, 0x2b,
    0xfc, 0x6e, 0xf8, 0x28, 0x41, 0x8b, 0x09, 0xcf, 0xf7, 0x72, 0xc4, 0x34, 0xff, 0x7f, 0x8e, 0x40,
    0xa0, 0x39, 0x00, 0xc5, 0x80, 0xb2, 0x5c, 0x10, 0x96, 0x3d, 0xc1, 0xf1, 0x29, 0xde, 0x85, 0x4c,
    0x41, 0x4d, 0x45, 0x33, 0x2e, 0x31, 0x30, 0x30, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55,
    0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0xff, 0xfb, 0x12, 0x64, 0x50, 0x03,
    0xf0, 0x83, 0x07, 0x56, 0x21, 0x18, 0x18, 0x98, 0x00, 0x00, 0x0d, 0x20, 0x00, 0x00, 0x01, 0x02,
    0x08, 0x1b, 0x58, 0x81, 0x61, 0x22, 0x60, 0x00, 0x00, 0x34, 0x80, 0x00, 0x00, 0x04, 0x55, 0x55,
    0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55,
    0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55,
    0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55,
    0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55,
    0x55, 0x55, 0x55, 0xff, 0xfb, 0x10, 0x64, 0x62, 0x03, 0xf0, 0x7d, 0x06, 0xd0, 0x83, 0x79, 0x31,
    0x08, 0x00, 0x00, 0x0d, 0x20, 0x00, 0x00, 0x01, 0x01, 0xa0, 0x1b, 0x5f, 0x00, 0x3c, 0xc0, 0xb0,
    0x00, 0x00, 0x34, 0x80, 0x00, 0x00, 0x04, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55,
    0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55,
    0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55,
    0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55,
    0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0xff, 0xfb, 0x12, 0x64, 0x75,
    0x8f, 0xf0, 0x7c, 0x06, 0xd0, 0x81, 0x9b, 0x30, 0x98, 0x00, 0x00, 0x0d, 0x20, 0x00, 0x00, 0x01,
    0x02, 0x08, 0x1b, 0x48, 0x15, 0xa0, 0x00, 0x20, 0x00, 0x00, 0x34, 0x82, 0x80, 0x00, 0x04, 0x55,
    0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55,
    0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55,
    0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55,
    0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55,
    0x55, 0x55, 0x55, 0x55, 0xff, 0xfb, 0x10, 0x64, 0x88, 0x00, 0x01, 0x34, 0x0e, 0x51, 0x86, 0x68,
    0x40, 0x00, 0x00, 0x00, 0x0d, 0x20, 0xc0, 0x00, 0x00, 0x00, 0x00, 0x01, 0xa4, 0x1c, 0x00, 0x00,
    0x20, 0x00, 0x00, 0x34, 0x83, 0x80, 0x00, 0x04, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55,
    0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55,
    0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55,
    0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55,
    0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55,
};

void mp3DecodesToPcmAndRejectsGarbage() {
    const Pcm pcm = decodeMp3(kTinyMp3);
    CHECK(pcm.sampleRate == 44100 && pcm.channels == 2);
    CHECK(pcm.seconds() > 0.15 && pcm.seconds() < 0.35);
    int peak = 0;
    for (const std::int16_t s : pcm.samples) {
        peak = std::max(peak, std::abs(static_cast<int>(s)));
    }
    CHECK(peak > 1000);
    // Many songs start with an ID3 tag, which the decoder has to step over.
    std::vector<std::uint8_t> tagged = {'I', 'D', '3', 3, 0, 0, 0, 0, 0, 4, 1, 2, 3, 4};
    tagged.insert(tagged.end(), std::begin(kTinyMp3), std::end(kTinyMp3));
    CHECK(decodeMp3(tagged).samples.size() == pcm.samples.size());
    const std::uint8_t garbage[64] = {1, 2, 3};
    bool threw = false;
    try {
        (void)decodeMp3(garbage);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    CHECK(threw);
}

// A song decoded as it plays, in small pieces and again from its start, gives the samples it gives
// decoded whole.
void mp3ReadInPiecesMatchesWhole() {
    const Pcm whole = decodeMp3(kTinyMp3);
    ts2::audio::Mp3Reader reader(std::make_shared<const std::vector<std::uint8_t>>(std::begin(kTinyMp3), std::end(kTinyMp3)));
    CHECK(reader.channels() == whole.channels);
    for (int round = 0; round < 2; ++round) {
        std::vector<std::int16_t> read;
        std::int16_t piece[7 * 2];
        for (std::size_t got = 0; (got = reader.read(piece, 7)) > 0;) {
            read.insert(read.end(), piece, piece + got * 2);
        }
        CHECK(read == whole.samples);
        CHECK(reader.seek(0));
    }
    // A short one stays decoded whole.
    const Pcm opened = ts2::audio::openMp3({std::begin(kTinyMp3), std::end(kTinyMp3)});
    CHECK(!opened.mp3 && opened.samples == whole.samples && opened.frames() == whole.samples.size() / 2);
}

void spxReadsItsHeaderAndRejectsBadResources() {
    const auto fails = [](std::span<const std::uint8_t> data) {
        try {
            (void)decodeSpx(data);
        } catch (const std::exception&) {
            return true;
        }
        return false;
    };
    CHECK(fails({}));
    std::vector<std::uint8_t> stereo(15, 0);
    stereo[0] = 'S', stereo[1] = 'P', stereo[2] = 'X', stereo[3] = '1';
    stereo[4] = 2;
    CHECK(fails(stereo));
    // A valid header with no frames is an empty sound at the mode's own rate.
    std::vector<std::uint8_t> header(15, 0);
    header[0] = 'S', header[1] = 'P', header[2] = 'X', header[3] = '1';
    header[4] = 1;
    header[5] = 0x80, header[6] = 0x02;  // 640 decoded bytes
    header[9] = 2;                       // ultra-wideband, 32 kHz
    header[13] = 0x80, header[14] = 0x02;  // 640 samples a frame
    const Pcm pcm = decodeSpx(header);
    CHECK(pcm.sampleRate == 32000 && pcm.channels == 1 && pcm.samples.empty());
    // A frame whose length runs past the resource is a broken file.
    std::vector<std::uint8_t> cut = header;
    cut.push_back(40);
    CHECK(fails(cut));
    // A frame that doesn't decode still gives a frame of samples, as the game plays on past it.
    std::vector<std::uint8_t> garbage = header;
    garbage[5] = 0x00, garbage[6] = 0x05;  // 1280 decoded bytes, one frame
    garbage.push_back(3);
    garbage.insert(garbage.end(), {0xFF, 0xFF, 0xFF});
    CHECK(decodeSpx(garbage).samples.size() == 640);
}

void sliderThumbsAreTheirShareOfTheTrack() {
    // The volume bars (0 to 100, 5 shown) get the two caps; Audio Quality (1 to 4, 1 shown) a third.
    CHECK(app::AudioOptionsPanel::thumbLength(236, 105, 5, 9) == 18);
    CHECK(app::AudioOptionsPanel::thumbLength(236, 3, 1, 9) == 78);
    CHECK(app::AudioOptionsPanel::thumbLength(10, 105, 5, 9) == 10);
}

void oneInstanceRules() {
    const std::vector<SampleKey> samples{{1, 1}};
    Manager manager;
    TrackSettings single;
    single.instanceMode = 2;
    CHECK(manager.start(request(1, 5), single, samples, 0));
    Dropped why = Dropped::None;
    CHECK(!manager.start(request(1, 5), single, samples, 0, &why));
    CHECK(why == Dropped::AlreadyPlaying);
    CHECK(manager.start(request(1, 6), single, samples, 0));
    // At fast speed a voice line waits for nothing else of its object.
    manager.setSpeedIndex(3);
    CHECK(!manager.start(request(9, 5, Group::Voice), oneShot(), samples, 0, &why));
    CHECK(why == Dropped::VoiceAtSpeed);
    manager.setSpeedIndex(2);
    CHECK(manager.start(request(9, 5, Group::Voice), oneShot(), samples, 0));
}

void stopsMatchEventAndObject() {
    const std::vector<SampleKey> samples{{1, 1}};
    Manager manager;
    Request r = request(1, 5);
    r.event = soundKey("tub_fill");
    CHECK(manager.start(r, oneShot(), samples, 0));
    manager.stopEvent(soundKey("tub_fill"), 6);
    CHECK(manager.update(0).size() == 1);
    manager.stopEvent(soundKey("tub_fill"), 5);
    CHECK(manager.update(0).empty());
}

Request namedRequest(const char* event, std::int16_t object, Group group = Group::Sfx) {
    Request r = request(1, object, group);
    r.event = soundKey(event);
    r.named = true;
    return r;
}

void stopsFadeOverTheTrack() {
    const std::vector<SampleKey> samples{{1, 1}};
    Manager manager;
    TrackSettings loop = oneShot();
    loop.looping = true;
    loop.fadeOutMs = 1000;
    const auto id = manager.start(namedRequest("saw", 5), loop, samples, 0);
    CHECK(id.has_value());
    manager.stopObject(5);
    CHECK(manager.update(500).size() == 1);
    manager.stopObject(5);
    CHECK(manager.update(400).size() == 1);
    CHECK(manager.update(200).empty() && manager.find(*id) == nullptr);
}

void aHitListPlaysAllItsSamplesBeforeAnyAgain() {
    const auto played = [](const std::vector<SampleKey>& samples, std::uint32_t seed, int count) {
        Manager manager(seed);
        std::vector<std::uint32_t> out;
        for (int i = 0; i < count; ++i) {
            const auto id = manager.start(namedRequest("step", static_cast<std::int16_t>(i % 3 + 1)), oneShot(), samples, i);
            CHECK(id);
            if (id) {
                out.push_back(manager.find(*id)->sample.instance);
                manager.stop(*id);
            }
        }
        return out;
    };
    const std::vector<SampleKey> five{{1, 0}, {2, 0}, {3, 0}, {4, 0}, {5, 0}};
    std::set<std::vector<std::uint32_t>> orders;
    for (std::uint32_t seed = 1; seed < 9; ++seed) {
        const auto out = played(five, seed, 20);
        for (std::size_t round = 0; round + 5 <= out.size(); round += 5) {
            const std::vector<std::uint32_t> order(out.begin() + static_cast<std::ptrdiff_t>(round), out.begin() + static_cast<std::ptrdiff_t>(round) + 5);
            CHECK(std::set<std::uint32_t>(order.begin(), order.end()).size() == 5);
            CHECK(order.back() == 5);
            orders.insert(order);
        }
        CHECK(std::adjacent_find(out.begin(), out.end()) == out.end());
    }
    CHECK(orders.size() > 5);
    const auto two = played({{1, 0}, {2, 0}}, 4, 7);
    CHECK(two.size() == 7 && std::adjacent_find(two.begin(), two.end()) == two.end());
    Manager music(1);
    for (const std::uint32_t song : {7u, 8u, 9u}) {
        const std::vector<SampleKey> next{{song, 0}};
        const auto id = music.start(namedRequest("music", 1), oneShot(), next, 0);
        CHECK(id && music.find(*id)->sample.instance == song);
        if (id) {
            music.stop(*id);
        }
    }
    CHECK((played({{1, 0}}, 1, 3) == std::vector<std::uint32_t>{1, 1, 1}));
    CHECK((played({{1, 0}, {1, 0}}, 1, 3) == std::vector<std::uint32_t>{1, 1, 1}));
}

void eventsStartAgain() {
    const std::vector<SampleKey> samples{{1, 1}};
    const auto playing = [&](std::uint32_t mode, bool looping) {
        Manager manager;
        TrackSettings settings = oneShot();
        settings.instanceMode = mode;
        settings.looping = looping;
        CHECK(manager.start(namedRequest("chop", 5), settings, samples, 0));
        const bool again = manager.start(namedRequest("chop", 5), settings, samples, 0).has_value();
        CHECK(again == (mode != 2));
        CHECK(manager.start(namedRequest("chop", 6), settings, samples, 0));
        return manager.update(1).size();
    };
    CHECK(playing(1, false) == 2 && playing(1, true) == 2);
    CHECK(playing(2, false) == 2);
    CHECK(playing(3, false) == 3 && playing(3, true) == 2);

    Manager manager;
    TrackSettings settings = oneShot();
    settings.instanceMode = 3;
    const auto first = manager.start(namedRequest("chop", 5), settings, samples, 0);
    CHECK(manager.start(namedRequest("chop", 5), settings, samples, 0));
    manager.stopObject(5);
    CHECK(manager.update(1).size() == 1 && manager.playing(*first));
}

void soundsRiseOverTheirFadeIn() {
    const std::vector<SampleKey> samples{{1, 1}};
    const float centre = std::sqrt(0.5f);
    Manager manager;
    TrackSettings settings = oneShot();
    settings.fadeInMs = 1000;
    const auto id = manager.start(request(1, 0, Group::Music), settings, samples, 0);
    CHECK(near(manager.update(500)[0].mono.left, 0));
    manager.setPlayed(*id, 10);
    CHECK(near(manager.update(500)[0].mono.left, centre * 0.5f, 1e-3f));
    CHECK(near(manager.update(600)[0].mono.left, centre, 1e-3f));
}

void fastSpeedsCutLongSounds() {
    const std::vector<SampleKey> samples{{1, 1}};
    const auto left = [&](double played, int speed, Group group, float fastPitch = 1.5f) {
        Tuning tuning;
        tuning.speedPitch = {1, 1, 1, fastPitch, fastPitch};
        Manager manager;
        manager.setTuning(tuning);
        const auto id = manager.start(request(1, 5, group), oneShot(), samples, 0);
        manager.setLength(*id, 3000);
        manager.setPlayed(*id, played);
        manager.setSpeedIndex(speed);
        (void)manager.update(501);
        return manager.find(*id) != nullptr;
    };
    CHECK(left(900, 3, Group::Sfx) && !left(1100, 3, Group::Sfx));
    CHECK(left(100, 4, Group::Voice) && !left(200, 4, Group::Voice));
    CHECK(left(1100, 3, Group::Stereo) && left(1100, 3, Group::Sfx, 1));
}

void silencedSoundsOutliveTheirObject() {
    const std::vector<SampleKey> samples{{1, 1}};
    Manager manager;
    const auto silenced = manager.start(request(1, 5), oneShot(), samples, 0);
    const auto heard = manager.start(request(2, 5), oneShot(), samples, 0);
    CHECK(silenced && heard);
    manager.silence(*silenced);
    manager.stopObject(5);
    (void)manager.update(10);
    CHECK(manager.find(*silenced) != nullptr && manager.find(*heard) == nullptr);
}

void heldMusicStaysHeldAfterAPause() {
    const std::vector<SampleKey> samples{{1, 1}};
    Manager manager;
    const auto id = manager.start(request(1, 5, Group::Stereo), oneShot(), samples, 0);
    manager.pause(*id, true, 0);
    manager.setGamePaused(true);
    manager.setGamePaused(false);
    CHECK(!manager.update(10)[0].advancing);
    manager.pause(*id, false, 0);
    CHECK(manager.update(10)[0].advancing);
}

struct FakeGroups : MusicGroups {
    std::string log;
    std::set<Music> plays;
    static char letter(Music group) { return "-NCLBY"[static_cast<int>(group)]; }
    void add(char what, Music group) { log += {what, letter(group), ' '}; }
    void hold(Music group) override { add('h', group), plays.erase(group); }
    void carryOn(Music group) override { add('c', group); }
    void endGroup(Music group) override { add('e', group), plays.erase(group); }
    void playGroup(Music group) override { add('p', group), plays.insert(group); }
    bool groupPlays(Music group) const override { return plays.contains(group); }
    std::string take() { return std::exchange(log, {}); }
};

void musicFollowsTheScreen() {
    FakeGroups groups;
    MusicSwitch music;
    music.enter(Music::Neighborhood, groups);
    CHECK(groups.plays == std::set{Music::Neighborhood});
    groups.take();
    music.songEnded(groups);
    CHECK(groups.take() == "pN ");
    music.lotShown(groups);
    CHECK(groups.take() == "eN hN cL " && music.current() == Music::Live);
    music.enter(Music::Buy, groups);
    CHECK(groups.take() == "hL cY eY pY ");
    music.enter(Music::Build, groups);
    CHECK(groups.take().empty() && music.current() == Music::Buy);
    music.songEnded(groups);
    CHECK(groups.take() == "hY cB eB pB " && music.current() == Music::Build);
    music.enter(Music::None, groups);
    CHECK(groups.take() == "hB ");
    music.enter(Music::Buy, groups);
    CHECK(groups.take() == "hB cY eY pY ");
    music.enter(Music::Build, groups);
    music.enter(Music::Live, groups);
    CHECK(groups.take() == "hY cL ");
    music.songEnded(groups);
    CHECK(groups.take().empty());
    music.enter(Music::CreateASim, groups);
    music.enter(Music::CreateASim, groups);
    CHECK(groups.take() == "hL cC pC cC ");
}

void ownStationsPlayAsListed() {
    Playlist list({{1, 0}, {2, 0}, {3, 0}}, 7, Playlist::Order::AsListed);
    for (const std::uint32_t expected : {1u, 2u, 3u, 1u, 2u}) {
        CHECK(list.upcoming().instance == expected);
        list.take();
    }
}

void trackSettingsReadTheirKeys() {
    const TrackSettings s = trackSettings({{"0xfff7b8df", "1"}, {"0xff595ffd", "500"}, {"0xffcc156f", "1"}, {"0xffaab623", "3"},
                                           {"0xffa6a614", "16"}, {"0xff53dbf3", "512"}, {"0xffe1cf85", "50"}, {"0xff303b1b", "2"}});
    CHECK(s.looping && s.positional && s.fadeOutMs == 500);
    CHECK(s.minDistance == 3 && s.maxDistance == 16);
    CHECK(near(s.volume, 0.5f) && s.playChance == 50 && s.instanceMode == 2);
    // The fade-out time alone is not a loop.
    CHECK(!trackSettings({{"0xff595ffd", "500"}}).looping);
    const auto list = trackSettings({{"0xff3c2160", "4284577125"}, {"0xff99d2d5", "-1"}}).hitList;
    CHECK(list.instance == 0xFF617565 && list.instanceHigh == 0xFFFFFFFF);
    CHECK(trackSettings({}).hitList.instance == 0);
    CHECK(trackSettings({{"0xff3c2160", "1e300"}}).hitList.instance == 0);
    CHECK(trackSettings({}).priority == 100 && trackSettings({}).maxDistance == 64);
}

void hitListsReadTheirSamples() {
    std::vector<std::uint8_t> list{0x38, 0, 0, 0, 1, 0, 0, 0, 0x28, 0x08, 0x62, 0xFF, 0xCE, 0xF3, 0x15, 0x75};
    const auto samples = hitListSamples(list);
    CHECK(samples.size() == 1 && samples[0].instance == 0xFF620828u && samples[0].instanceHigh == 0x7515F3CEu);
    list[4] = 2;  // a count past the resource
    CHECK(hitListSamples(list).empty());
    list[0] = 1;  // instances only
    const auto old = hitListSamples(list);
    CHECK(old.size() == 2 && old[0].instance == 0xFF620828u && old[0].instanceHigh == 0 && old[1].instance == 0x7515F3CEu);
    list[0] = 2;
    CHECK(hitListSamples(list).empty());
}

void packedSegmentsKeepTheFilesOrder() {
    const auto paths = packedSegments("[Config]\r\nx = 1\r\n[PackedDBSegments]\r\n; comment\r\n"
                                      "0x00000002 = 0x086d4a89;%DataDirectory%Res\\Sound\\Sfx1.package\r\n"
                                      "0x00000001 = 0x086d4a89;%DataDirectory%Res\\Sound\\Misc.package\r\n"
                                      "0x0000001f = 0x086d4a89;%DataDirectory%res\\Locale\\%Language%\\Sound\\Misc.package\r\n"
                                      ";;0x00000041 = 0x086d4a89;%DataDirectory%Res\\Sound\\HipHop.package\r\n"
                                      "[ResourceFactories]\r\n0x0b8d821a = 0x5b945038;%DataDirectory%Res\\Sound\\No.package\r\n");
    CHECK(paths == (std::vector<std::string>{"res/sound/sfx1.package", "res/sound/misc.package"}));
}

void soundGroupsComeFromTheirSections() {
    SoundGroups groups;
    addSoundGroups(groups, "0x00000009=0x00000009\r\n[TrackDefSegments]\r\n0xEB8AB356 = 0xeb8ab356\r\n;0x00000001=0x00000001\r\n"
                           "no number\r\n0x123456789=1\r\n[sampledatasegments]\r\n0x0b8ab3cd\r\n0x0b8ab3cd=0x0b8ab3cd\r\n[Other]\r\n0x00000002=0x00000002");
    addSoundGroups(groups, "[TrackDefSegments]\n0x00000003=0x00000003\n");
    CHECK((groups.tracks == std::vector<std::uint32_t>{0xEB8AB356, 3}));
    CHECK((groups.samples == std::vector<std::uint32_t>{0x0B8AB3CD}));
}

std::filesystem::path soundDownload(const std::filesystem::path& folder, const char* name, SoundKey sound, std::uint32_t sampleGroup, bool record,
                                    std::uint8_t mark) {
    std::vector<std::uint8_t> list;
    for (const std::uint32_t number : {56u, 1u, sound.instance, sound.instanceHigh}) {
        for (int shift = 0; shift < 32; shift += 8) {
            list.push_back(static_cast<std::uint8_t>(number >> shift));
        }
    }
    const std::string_view text = "[TrackDefSegments]\n0xeb8ab356=1\n[SampleDataSegments]\n0x0b8ab3cd=1\n";
    const std::vector<std::uint8_t> sample{0xFF, 0xFB, mark}, ini(text.begin(), text.end());
    const std::filesystem::path path = folder / name;
    std::ofstream out(path, std::ios::binary);
    ts2::dbpf::PackageWriter writer(out);
    const auto add = [&](const ts2::dbpf::ResourceKey& key, const std::vector<std::uint8_t>& bytes) {
        writer.add(key, bytes, false, static_cast<std::uint32_t>(bytes.size()));
    };
    add({kSampleType, sampleGroup, sound.instance, sound.instanceHigh}, sample);
    add({0x7B1ACFCD, 0xEB8AB356, sound.instance, sound.instanceHigh}, list);
    if (record) {
        add({kSampleType, 0xADD550A7, 1, 2}, ini);
    }
    writer.finish(0);
    return path;
}

void downloadsWithAnAudioRecordAddTheirSounds() {
    const std::filesystem::path folder = std::filesystem::temp_directory_path() / "neots2-sound-downloads-test";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder / "install");
    const SoundKey horn = soundKey("a_mods_horn"), bell = soundKey("a_mods_bell"), drum = soundKey("a_mods_drum");
    const std::vector<std::filesystem::path> downloads{
        soundDownload(folder, "a.package", horn, 0x0B8AB3CD, true, 1), soundDownload(folder, "b.package", horn, 0x0B8AB3CD, true, 2),
        soundDownload(folder, "c.package", bell, 0x0B8AB3CD, false, 3), soundDownload(folder, "d.package", drum, 0x12345678, true, 4)};
    {
        Bank bank;
        bank.load(folder / "install", downloads);
        const Bank::Track* track = bank.track(horn);
        CHECK(track != nullptr);
        if (track != nullptr) {
            const auto samples = bank.samples(*track);
            CHECK(samples.size() == 1);
            CHECK((!samples.empty() && bank.readSample(samples[0]) == std::vector<std::uint8_t>{0xFF, 0xFB, 2}));
        }
        CHECK(bank.track(bell) == nullptr);
        CHECK(bank.readSample({drum.instance, drum.instanceHigh}).empty());
    }
    std::filesystem::remove_all(folder);
}

void firstPackageWinsAndLastEntryInOne() {
    const auto entry = [](std::uint32_t group, std::uint32_t instance, std::uint32_t offset) {
        ts2::dbpf::IndexEntry e;
        e.key = {0x0B9EB87E, group, instance, 7};
        e.offset = offset;
        return e;
    };
    KeyMap map;
    const std::vector<ts2::dbpf::IndexEntry> first{entry(1, 10, 100), entry(2, 10, 200), entry(1, 11, 300)};
    const std::vector<ts2::dbpf::IndexEntry> second{entry(3, 10, 400), entry(3, 12, 500)};
    addSegment(map, 0, first, 0x0B9EB87E);
    addSegment(map, 1, second, 0x0B9EB87E);
    CHECK(map.size() == 3);
    CHECK(map.at(mapKey(10, 7)).entry.offset == 200);  // the group is not part of the key
    CHECK(map.at(mapKey(12, 7)).package == 1);
}

void xaDecodesItsNibbles() {
    auto data = xaResource(56, 1, 32000);  // one block: 28 samples
    data.resize(data.size() + 15, 0);
    data[24] = 0x00;  // predictor 0, shift 8
    data[25] = 0x10;  // first nibble 1, second 0
    const Pcm pcm = decodeXa(data);
    CHECK(pcm.sampleRate == 32000);
    CHECK(pcm.channels == 1);
    CHECK(pcm.samples.size() == 28);
    CHECK(pcm.samples[0] == 4096);
    CHECK(pcm.samples[1] == 0);
}

void xaTrimsToTheHeaderSize() {
    auto data = xaResource(28, 1, 32000);  // half a block: 14 samples
    data.resize(data.size() + 15, 0);
    data[25] = 0x11;
    const Pcm pcm = decodeXa(data);
    CHECK(pcm.samples.size() == 14);
    CHECK(pcm.samples[0] == 4096 && pcm.samples[1] == 4096);
}

void xaRejectsWhatIsNotXa() {
    bool threw = false;
    try {
        const std::vector<std::uint8_t> data(24, 0);
        (void)decodeXa(data);
    } catch (const std::exception&) {
        threw = true;
    }
    CHECK(threw);
}

void footstepsAreSilentAtTheLowestQuality() {
    using ts2::audio::animationSoundPlays;
    CHECK(!animationSoundPlays("footstep_walk", 0) && !animationSoundPlays("FOOT", 0));
    CHECK(animationSoundPlays("footstep_walk", 1) && animationSoundPlays("foo", 0) && animationSoundPlays("sit_foot", 0));
}

void animationSoundMarksNameTheirSound() {
    const ts2::anim::Event sound{100, ts2::anim::kSoundEvent, "sound_name=toilet_flush; x=1"};
    CHECK(ts2::anim::soundEventName(sound) == std::optional<std::string>("toilet_flush"));
    const ts2::anim::Event event{100, ts2::anim::kSimAnticsEvent, "event=42"};
    CHECK(!ts2::anim::soundEventName(event));
}

struct ScoreVoiceLog final : ScoreVoices {
    std::vector<std::string> sounds;
    std::vector<float> volumes;
    std::vector<float> pitches;
    std::set<std::uint32_t> alive;
    bool ends = true;

    std::uint32_t play(const ScoreCell& cell, float volume, float pitch) override {
        sounds.push_back(cell.sound);
        volumes.push_back(volume);
        pitches.push_back(pitch);
        const auto id = static_cast<std::uint32_t>(sounds.size());
        if (!ends) {
            alive.insert(id);
        }
        return id;
    }
    [[nodiscard]] bool playing(std::uint32_t id) const override {
        return alive.contains(id);
    }
};

std::string scoreText(int least, int most, const std::vector<std::string>& cells, int columns = 2) {
    std::string out = "version 7\r\n#\tvol\r\n\t512\t0\t" + std::to_string(least) + '\t' + std::to_string(most) + '\t' +
                      std::to_string(cells.size() / static_cast<std::size_t>(columns)) + '\t' + std::to_string(columns) +
                      "\t60\t4\t3\t3\t2\t2\t0\t0\r\n#\tvol\r\n";
    for (const std::string& cell : cells) {
        out += cell + "\r\n";
    }
    return out;
}

std::string scoreCell(const std::string& sound, int chance, int low = 0, int high = 0, const std::string& silencedBy = {}) {
    return "\t1024\t0\t512\t512\t1\t0\t0\t4\t1\t8\t0\t0\t" + std::to_string(chance) + '\t' + std::to_string(low) + '\t' +
           std::to_string(high) + "\t0\t0\t0\t" + sound + '\t' + silencedBy;
}

void ambientScoresReadTheirGrid() {
    const auto score = readAmbientScore(
        scoreText(1, 2, {scoreCell("NONE", 0), scoreCell("frog.xa", 9, -3, 2, "(0,1)\t(1,1)"), scoreCell("owl.xa", 25)}, 1));
    CHECK(score.has_value());
    CHECK(near(score->volume, 0.5f));
    CHECK(score->rows == 3 && score->columns == 1 && score->tempo == 60 && score->beatsPerBar == 4);
    CHECK(score->cell(0, 0).sound.empty());
    CHECK(score->cell(1, 0).sound == "frog.xa");
    CHECK(score->cell(1, 0).chance == 9 && score->cell(1, 0).pitchLow == -3 && score->cell(1, 0).pitchHigh == 2);
    CHECK((score->cell(1, 0).silencedBy == std::vector<std::pair<int, int>>{{0, 1}, {1, 1}}));
    CHECK(score->cell(2, 0).chance == 20);

    CHECK(!readAmbientScore(""));
    CHECK(!readAmbientScore("version 4\n#\n\t1\t0\t1\t1\t1\t1\t60\t4\t1\t1\n"));
    CHECK(!readAmbientScore("version 7\n#\n\t1\t0\t1\t1\t65\t1\t60\t4\t1\t1\n"));
    CHECK(!readAmbientScore("version 7\n#\n\t1\t0\t1\t1\t1\t1\t0\t4\t1\t1\n"));
    CHECK(!readAmbientScore("version 7\n#\n\t1\t0\t1\n"));
    const auto cutShort = readAmbientScore("version 7\n#\n\t1\t0\t1\t1\t2\t2\t60\t4\t1\t1");
    CHECK(cutShort && cutShort->cells.size() == 4 && cutShort->cells[3].sound.empty());
}

void ambientScoresPlayOnceABarAndNeverTheSameTwice() {
    ScorePlayer player(*readAmbientScore(scoreText(1, 2, {scoreCell("a", 20), scoreCell("b", 20)})), 1);
    ScoreVoiceLog log;
    player.update(1, log);
    CHECK(log.sounds.size() == 1);
    player.update(3990, log);
    CHECK(log.sounds.size() == 1);
    for (int i = 0; i < 20; ++i) {
        player.update(4000, log);
    }
    CHECK(log.sounds.size() == 21);
    for (std::size_t i = 1; i < log.sounds.size(); ++i) {
        CHECK(log.sounds[i] != log.sounds[i - 1]);
    }
}

void ambientScoresKeepTheirLimitAndSilencedCells() {
    ScoreVoiceLog log;
    log.ends = false;
    ScorePlayer two(*readAmbientScore(scoreText(1, 2, {scoreCell("a", 20), scoreCell("b", 20), scoreCell("c", 20), scoreCell("d", 20)})), 1);
    for (int i = 0; i < 10; ++i) {
        two.update(4000, log);
    }
    CHECK(log.sounds.size() == 2);
    log.alive.clear();
    two.update(4000, log);
    two.update(4000, log);
    CHECK(log.sounds.size() > 2);

    ScoreVoiceLog alone;
    alone.ends = false;
    ScorePlayer silenced(*readAmbientScore(scoreText(1, 2, {scoreCell("a", 20, 0, 0, "(1,0)"), scoreCell("b", 20, 0, 0, "(0,0)")})), 1);
    for (int i = 0; i < 10; ++i) {
        silenced.update(4000, alone);
    }
    CHECK(alone.sounds.size() == 1);
}

void ambientScoresStepThePitchBothWays() {
    ScoreVoiceLog log;
    ScorePlayer player(*readAmbientScore(scoreText(1, 1, {scoreCell("a", 20, -12, -12), scoreCell("b", 20, 12, 12)})), 1);
    for (int i = 0; i < 4; ++i) {
        player.update(4000, log);
    }
    CHECK(log.sounds.size() >= 4);
    for (std::size_t i = 0; i < log.sounds.size(); ++i) {
        CHECK(near(log.pitches[i], log.sounds[i] == "a" ? 0.5f : 2.0f));
        CHECK(near(log.volumes[i], 0.5f));
    }
}

void ambientScoreChancesAreSharedByTheCells() {
    ScoreVoiceLog log;
    ScorePlayer player(*readAmbientScore(scoreText(0, 1, {scoreCell("a", 10), scoreCell("b", 10)})), 7);
    constexpr int kBars = 4000;
    for (int i = 0; i < kBars; ++i) {
        player.update(4000, log);
    }
    const double share = static_cast<double>(log.sounds.size()) / kBars;
    CHECK(share > 0.45 && share < 0.55);

    ScoreVoiceLog none;
    ScorePlayer never(*readAmbientScore(scoreText(1, 1, {scoreCell("a", 0), scoreCell("NONE", 20)})), 7);
    never.update(10000, none);
    CHECK(none.sounds.empty());
}

void ambientScoreGroupsPlayOneCellAtATime() {
    const auto play = [](int firstGroup, int secondGroup) {
        AmbientScore score = *readAmbientScore(scoreText(1, 2, {scoreCell("a", 20), scoreCell("b", 20)}));
        score.cells[0].group = firstGroup;
        score.cells[1].group = secondGroup;
        ScoreVoiceLog log;
        log.ends = false;
        ScorePlayer player(std::move(score), 1);
        for (int i = 0; i < 10; ++i) {
            player.update(4000, log);
        }
        return log.sounds.size();
    };
    CHECK(play(0, 0) == 2);
    CHECK(play(3, 4) == 2);
    CHECK(play(3, 3) == 1);
}

void olderAmbientScoresAreRead() {
    const std::string header = "#\n\t1024\t0\t1\t2\t1\t1\t60\t4\t3\t3\t2\t2\t5\t6\n#\n";
    const std::string cell = "\t1024\t0\t512\t512\t1\t0\t0\t4\t1\t8\t0\t0\t9\t-1\t2\t0\t7";
    for (const char* version : {"5", "6"}) {
        const auto score = readAmbientScore("version " + std::string(version) + "\n" + header + cell + "\tfrog.xa\t(0,1)\n");
        CHECK(score && score->moreByColumn == 5 && score->moreByRow == 6);
        CHECK(score && score->cells[0].sound == "frog.xa" && score->cells[0].group == 7 && score->cells[0].silencedBy.size() == 1);
    }
    const auto newest = readAmbientScore("version 7\n" + header + cell + "\t1\tfrog.xa\n");
    CHECK(newest && newest->cells[0].sound == "frog.xa" && newest->cells[0].group == 7);
}

void ambienceCurvesAreFlatAtTheirEnds() {
    const auto curve = readAmbienceCurve("0,0.2, 0.5,1, 1,0");
    CHECK(curve.points.size() == 3);
    CHECK(near(curve.at(-1), 0.2f));
    CHECK(near(curve.at(0.25f), 0.6f));
    CHECK(near(curve.at(0.75f), 0.5f));
    CHECK(near(curve.at(9), 0));
    CHECK(readAmbienceCurve("0,x").points.empty());
    CHECK(near(readAmbienceCurve("").at(0.3f), 0.3f));
}

void ambienceLayersReadTheirWordsAndCurves() {
    const auto layer = readAmbienceLayer({{"Name", "LotFrogs"},
                                          {"ANDPartitionPrimitiveIds", "iswater"},
                                          {"NOTPartitionPrimitiveIds", "isinside"},
                                          {"EnabledPrimitiveIds", "islot,lightofday,curveisnight,isRainingheavy"},
                                          {"curveisnight", "0.0,1.0,0.24,1.0,0.25,0.0"},
                                          {"FreshnessGroupId", "0xac4c5684"},
                                          {"FreshnessScoreName", "frogs"},
                                          {"FreshnessMinDistance", "5"},
                                          {"LoopSpatialMode", "2d"},
                                          {"AmbientLoopName", "frog_nite_lp"},
                                          {"LoopVolumeLerpSteps", "100"}});
    CHECK(layer.needs == kWaterMark);
    CHECK(layer.without == kInsideMark);
    CHECK(layer.enabled.size() == 3);
    CHECK(layer.enabled[1].curve.points.size() == 3);
    CHECK(layer.scoreGroup == 0xAC4C5684);
    CHECK(layer.score.sound == "frogs" && layer.score.placed);
    CHECK(near(layer.score.maxDistance(), 160));
    CHECK(layer.loop.sound == "frog_nite_lp" && !layer.loop.placed);
    CHECK(near(layer.loop.easeSteps, 100));

    AmbienceConditions now;
    now.falling = AmbienceConditions::Falling::Rain;
    now.strength = 2;
    CHECK(near(ambienceProduct(layer.enabled, now, 1, 0), 1));
    now.day = true;
    CHECK(near(ambienceProduct(layer.enabled, now, 1, 0), 0));
    CHECK(near(ambienceProduct({}, now, 1, 0.5f), 0.5f));
}

void ambienceWordsFollowWeatherAndSeason() {
    AmbienceConditions now;
    CHECK(ambienceWord("noprecipitation", now, 1) == 1);
    CHECK(ambienceWord("isnotwinter", now, 1) == 0);
    now.season = 3;
    now.falling = AmbienceConditions::Falling::Snow;
    now.strength = 1;
    CHECK(ambienceWord("iswinter", now, 1) == 1);
    CHECK(ambienceWord("issnowinglight", now, 1) == 1);
    CHECK(ambienceWord("israininglight", now, 1) == 0);
    CHECK(ambienceWord("noprecipitation", now, 1) == 0);
    CHECK(ambienceWord("pondnotfrozen", now, 1) == 1);
    now.zoom = 0.25f;
    CHECK(near(*ambienceWord("zoom", now, 1), 0.25f));
    CHECK(near(*ambienceWord("outsideness", now, 0.75f), 0.75f));
    CHECK(!ambienceWord("nonsense", now, 1));
    CHECK(ambienceWord("isneighborhood", now, 1) == 0);
    now.view = AmbienceConditions::View::Neighborhood;
    CHECK(ambienceWord("isneighborhood", now, 1) == 1 && ambienceWord("islot", now, 1) == 0);
    CHECK(near(ambienceProduct({{"zoom", {}}, {"nonsense", {}}}, now, 1, 0), 0.25f));
}

Vec3 stay(const Vec3& at) {
    return at;
}

void ambienceSquaresCountRoomsAndFindThings() {
    const AmbienceSquares squares({0, 0, 0}, {9, 3, 3}, 3,
                                  {{kInsideMark, {1, 1, 0}}, {kFloraMark, {4, 1, 0}}, {kFloraMark, {5, 2, 0}}, {kWaterMark, {8, 1, 0}}, {kFloraMark, {50, 1, 0}}},
                                  stay);
    CHECK(near(squares.outsideness({4.5f, 1.5f, 1.5f}, 3), 2.0f / 3));
    CHECK(near(squares.outsideness({400, 1, 1}, 3), 1));
    const auto found = squares.around({4.5f, 1.5f, 0}, 2);
    CHECK(found.size() == 1);
    CHECK(found[0].marks == kFloraMark);
    CHECK(near(found[0].places[0].second[0], 4.5f) && near(found[0].places[0].second[1], 1.5f));
    CHECK(squares.around({4.5f, 1.5f, 3.5f}, 10).empty());
    CHECK(AmbienceSquares({0, 0, 0}, {3000, 3000, 3}, 3, {{kFloraMark, {1, 1, 1}}}, stay).around({1, 1, 1}, 5).empty());
}

void ambienceEasesTowardItsTarget() {
    AmbienceEase ease;
    ease.aim(0.5f);
    CHECK(near(ease.value(), 0.5f));
    ease.aim(1);
    ease.step(16, 100, 0.01f);
    CHECK(near(ease.value(), 0.51f));
    ease.step(50, 10, 0);
    CHECK(near(ease.value(), 0.559f));
    ease.step(100000, 10, 0);
    CHECK(near(ease.value(), 1));
}

struct HeardAmbience : AmbienceVoices {
    std::map<std::uint32_t, AmbientSound> sounds;
    std::vector<std::string> started;
    std::uint32_t next = 1;
    std::optional<AmbientScore> score(std::uint32_t, const std::string&) override { return readAmbientScore(scoreText(1, 2, {scoreCell("a", 20), scoreCell("b", 20)})); }
    std::uint32_t start(const std::string& name, const AmbientSound& sound) {
        started.push_back(name);
        sounds[next] = sound;
        return next++;
    }
    std::uint32_t playSample(std::uint32_t, const std::string& file, const AmbientSound& sound) override { return start(file, sound); }
    std::uint32_t playLoop(const std::string& track, const AmbientSound& sound) override { return start(track, sound); }
    void change(std::uint32_t id, const AmbientSound& sound) override { sounds[id] = sound; }
    [[nodiscard]] bool playing(std::uint32_t id) const override { return sounds.contains(id); }
    void stop(std::uint32_t id) override { sounds.erase(id); }
};

void ambiencePlaysWhereItsThingsAre() {
    AmbienceRules rules;
    rules.searchRadius = readAmbienceCurve("0,20,1,8");
    rules.insideRadius = readAmbienceCurve("0,20,1,4");
    rules.layers.push_back(readAmbienceLayer({{"ANDPartitionPrimitiveIds", "isflora"},
                                              {"EnabledPrimitiveIds", "islot,noprecipitation"},
                                              {"FreshnessScoreName", "birds"},
                                              {"AmbientLoopName", "leaves"},
                                              {"FreshnessVolumePrimitives", "outsideness"}}));
    rules.layers.push_back(readAmbienceLayer({{"EnabledPrimitiveIds", "israininglight"}, {"AmbientLoopName", "rain"}, {"LoopSpatialMode", "2d"}}));
    AmbiencePlayer player(rules, 1);
    HeardAmbience voices;
    AmbienceScene scene;
    scene.squares = std::make_shared<AmbienceSquares>(Vec3{0, 0, 0}, Vec3{30, 30, 3}, 3.0f, std::vector<AmbienceSquares::Marked>{{kFloraMark, {10, 10, 0}}}, stay);
    scene.target = {12, 12, 0};
    scene.eye = {30, 30, 20};
    scene.forward = {-1, 0, 0};
    player.update(16, scene, voices);
    CHECK(voices.sounds.size() == 2);
    for (const auto& [id, sound] : voices.sounds) {
        CHECK(sound.at && near((*sound.at)[0], 10) && near((*sound.at)[1], 10));
    }
    CHECK(voices.started.size() == 2);

    scene.now.falling = AmbienceConditions::Falling::Rain;
    scene.now.strength = 1;
    player.update(16, scene, voices);
    CHECK(voices.sounds.size() == 1);
    CHECK(voices.started.back() == "rain" && !voices.sounds.begin()->second.at);
    player.update(16, scene, voices);
    CHECK(voices.started.size() == 3);

    voices.sounds.clear();
    player.update(16, scene, voices);
    CHECK(voices.started.size() == 3);
    player.update(1000, scene, voices);
    CHECK(voices.started.size() == 4);
    player.clear(voices);
    CHECK(voices.sounds.empty());

    scene.now = {};
    scene.target = {200, 200, 0};
    player.update(16, scene, voices);
    CHECK(voices.sounds.empty());
}

void neighborhoodAmbienceHasBirdsWaterAndWind() {
    AmbienceRules rules;
    rules.searchRadius = readAmbienceCurve("0,1,1,1");
    rules.neighborhoodRadius = readAmbienceCurve("0,160,1,150");
    rules.layers.push_back(readAmbienceLayer({{"EnabledPrimitiveIds", "isneighborhood,noprecipitation,isspring,issummer,isfall"},
                                              {"ANDPartitionPrimitiveIds", "isflora"},
                                              {"AmbientLoopName", "birds"}}));
    rules.layers.push_back(readAmbienceLayer({{"EnabledPrimitiveIds", "isneighborhood"},
                                              {"ANDPartitionPrimitiveIds", "iswater"},
                                              {"AmbientLoopName", "water"},
                                              {"LoopMaxLagDistance", "1"}}));
    rules.layers.push_back(readAmbienceLayer({{"EnabledPrimitiveIds", "isneighborhood"}, {"ANDPartitionPrimitiveIds", "isempty"}, {"AmbientLoopName", "wind"}}));
    AmbiencePlayer player(rules, 1);
    HeardAmbience voices;
    AmbienceScene scene;
    scene.now.view = AmbienceConditions::View::Neighborhood;
    scene.now.season = 3;
    const auto squares = [](float waterX) {
        return std::make_shared<AmbienceSquares>(Vec3{0, 0, 0}, Vec3{192, 64, 64}, 64.0f,
                                                 std::vector<AmbienceSquares::Marked>{{kFloraMark, {20, 30, 5}}, {kWaterMark, {waterX, 30, 0}}}, stay);
    };
    scene.squares = squares(80);
    scene.target = {96, 32, 0};
    player.update(16, scene, voices);
    CHECK((voices.started == std::vector<std::string>{"water", "wind"}));
    CHECK(near((*voices.sounds[1].at)[0], 80) && near((*voices.sounds[2].at)[0], 160));
    scene.now.season = 1;
    scene.squares = squares(100);
    player.update(16, scene, voices);
    CHECK(voices.started.back() == "birds");
    CHECK(near((*voices.sounds[1].at)[0], 99));
}

void changedSoundsMoveAndFade() {
    Manager manager;
    Request request;
    request.group = Group::Ambience;
    request.pitch = 1.5f;
    const SampleKey sample{1, 2};
    const auto id = manager.start(request, {}, std::span<const SampleKey>(&sample, 1), 0);
    CHECK(id.has_value());
    const auto before = manager.update(1);
    manager.change(*id, std::nullopt, 0.5f, 900);
    const auto after = manager.update(1);
    CHECK(near(before[0].pitch, 1.5f));
    CHECK(near(after[0].mono.left, before[0].mono.left / 2));
    CHECK(near(manager.find(*id)->request.lopass, 900));
}

Tuning muffleTuning() {
    Tuning tuning;
    readManagerTuning({{"PrimaryListenerLowPassFilterCurve", "0,65535,2,65535,3,22050,4,11025,32,800"},
                       {"LevelObstructionVolumeLevel", "0.4"},
                       {"LevelObstructionFilterLevel", "2000"}},
                      tuning);
    return tuning;
}

TrackSettings nearSound() {
    TrackSettings settings = oneShot();
    settings.positional = true;
    settings.minDistance = 2;
    settings.maxDistance = 64;
    return settings;
}

void distanceTakesTheTreble() {
    const std::vector<SampleKey> samples{{1, 1}};
    Manager manager;
    manager.setTuning(muffleTuning());
    Request r = request(1, 7);
    r.position = Vec3{5, 0, 0};
    const auto id = manager.start(r, nearSound(), samples, 0);
    CHECK(id.has_value());
    const auto cutoff = [&](float x) {
        manager.moveObject(7, {x, 0, 0});
        const auto out = manager.update(16);
        return out.size() == 1 ? out[0].lopass : -1.0f;
    };
    CHECK(cutoff(5) == 0);
    manager.setViewedLevel(1);
    CHECK(near(cutoff(5), 22050, 1) && near(cutoff(6), 11025, 1) && near(cutoff(34), 800, 1));
    CHECK(near(cutoff(60), 800, 1) && cutoff(1) == 0 && cutoff(4) == 0);
    manager.setPerformanceLevel(0);
    CHECK(cutoff(6) == 0);
    manager.setPerformanceLevel(2);
    manager.change(*id, Vec3{6, 0, 0}, 1, 900);
    CHECK(near(cutoff(6), 900, 1) && near(cutoff(34), 800, 1));
}

void storeysAboveTheViewAreMuffled() {
    const std::vector<SampleKey> samples{{1, 1}};
    const float centre = std::sqrt(0.5f);
    Manager manager;
    manager.setTuning(muffleTuning());
    manager.setViewedLevel(1);
    Request r = request(1, 7);
    r.position = Vec3{0, 0, 0};
    CHECK(manager.start(r, nearSound(), samples, 0));
    int room = 3, level = 2;
    const auto places = [&](std::int16_t) { return std::optional(ts2::audio::RoomAndLevel{room, level}); };
    manager.updateRooms(places);
    auto out = manager.update(16);
    CHECK(out.size() == 1 && near(out[0].mono.left, centre * 0.4f) && near(out[0].lopass, 2000, 1));
    manager.setViewedLevel(2);
    out = manager.update(100);
    CHECK(near(out[0].mono.left, centre * 0.4f));
    out = manager.update(100);
    CHECK(near(out[0].mono.left, centre * 0.52f));
    for (int i = 0; i < 100; ++i) {
        out = manager.update(100);
    }
    CHECK(near(out[0].mono.left, centre) && out[0].lopass == 0);
    manager.setPerformanceLevel(0);
    manager.setViewedLevel(1);
    for (int i = 0; i < 100; ++i) {
        out = manager.update(100);
    }
    CHECK(near(out[0].mono.left, centre * 0.4f) && out[0].lopass == 0);
    room = 0;
    manager.updateRooms(places);
    for (int i = 0; i < 100; ++i) {
        out = manager.update(100);
    }
    CHECK(near(out[0].mono.left, centre));
}

void storeysBelowTheViewAreMuffledBehindSomething() {
    const std::vector<SampleKey> samples{{1, 1}};
    const float centre = std::sqrt(0.5f);
    Manager manager;
    manager.setTuning(muffleTuning());
    manager.setViewedLevel(2);
    const auto start = [&](std::int16_t object, int room, int level) {
        Request r = request(static_cast<std::uint32_t>(object), object);
        r.position = Vec3{0, 0, 0};
        r.place = ts2::audio::RoomAndLevel{room, level};
        CHECK(manager.start(r, nearSound(), samples, 0));
    };
    start(9, 3, 1);
    start(5, 3, 1);
    start(6, 3, 2);
    start(7, 0, 1);
    CHECK(manager.nextBelowView() == 5 && manager.nextBelowView() == 9 && manager.nextBelowView() == 5);
    manager.setCovered(5, true);
    auto out = manager.update(16);
    CHECK(out.size() == 4);
    if (out.size() != 4) return;
    CHECK(near(out[0].mono.left, centre) && near(out[1].mono.left, centre * 0.4f) && near(out[2].mono.left, centre));
    manager.setViewedLevel(1);
    CHECK(!manager.nextBelowView());
    for (int i = 0; i < 100; ++i) {
        out = manager.update(100);
    }
    CHECK(near(out[1].mono.left, centre));
}

void theSecondListenerWeighsIn() {
    const std::vector<SampleKey> samples{{1, 1}};
    Tuning tuning;
    readManagerTuning({{"SecondaryListenerInfluence", "0.5"},
                       {"PrimaryListenerLowPassFilterCurve", "0,65535,40,65535"},
                       {"SecondaryListenerLowPassFilterCurve", "0,65535,2,65535,5,22050,8,11025,40,800"}},
                      tuning);
    Manager manager;
    manager.setTuning(tuning);
    manager.setViewedLevel(1);
    Request r = request(1, 7);
    r.position = Vec3{0, 0, 0};
    CHECK(manager.start(r, nearSound(), samples, 0));
    auto out = manager.update(16);
    CHECK(out.size() == 1 && out[0].lopass == 0);
    const float loud = out.at(0).mono.left;
    manager.setListener({}, Vec3{10, 0, 0});
    out = manager.update(16);
    const float far = distanceGain(10, 2, 64, tuning.rolloff);
    CHECK(near(out.at(0).lopass, 11025, 1) && near(out[0].mono.left, loud * (1 - (1 - far) * 0.5f)));
}

void theListenersFollowTheCameraAndTheSim() {
    Tuning tuning;
    tuning.listenerEase = {5, 0.1f};
    app::Listeners listeners;
    listeners.follow(tuning, {10, 0, 0}, std::nullopt, 16);
    CHECK((listeners.first() == Vec3{10, 0, 0}) && listeners.second() == listeners.first());
    listeners.follow(tuning, {20, 0, 0}, std::nullopt, 25);
    CHECK(near(listeners.first()[0], 11) && near(listeners.second()[0], 10));
    listeners.follow(tuning, {20, 0, 0}, Vec3{0, 0, 0}, 50);
    CHECK(near(listeners.first()[0], 12.8f) && near(listeners.second()[0], 9));
    listeners.reset();
    listeners.follow(tuning, {20, 0, 0}, Vec3{0, 0, 0}, 50);
    CHECK(listeners.first()[0] == 20 && listeners.second()[0] == 0);
}

void listenerTuningIsRead() {
    Tuning tuning;
    readListenerTuning({{"listenerheightscale", "0.20"}, {"primarylistenersteps", "5"}, {"primarylistenerminchange", "0.1"}, {"secondarylistenersteps", "10.7"},
                        {"secondarylistenerminchange", "0.01"}},
                       tuning);
    CHECK(near(tuning.listenerHeightScale, 0.2f) && tuning.listenerEase.steps == 5 && near(tuning.listenerEase.least, 0.1f));
    CHECK(tuning.secondListenerEase.steps == 10 && near(tuning.secondListenerEase.least, 0.01f));
    readListenerTuning({{"primarylistenersteps", "0"}}, tuning);
    CHECK(tuning.listenerEase.steps == 1);
}

void aSoundStartsMuffledWhereItsRequestSays() {
    const std::vector<SampleKey> samples{{1, 1}};
    Manager manager;
    manager.setTuning(muffleTuning());
    manager.setViewedLevel(1);
    Request r = request(1, 7);
    r.position = Vec3{0, 0, 0};
    r.place = ts2::audio::RoomAndLevel{3, 2};
    CHECK(manager.start(r, nearSound(), samples, 0));
    const auto out = manager.update(16);
    CHECK(out.size() == 1 && near(out[0].mono.left, std::sqrt(0.5f) * 0.4f) && near(out[0].lopass, 2000, 1));
}

void aFilterComesOnWithoutAJump() {
    Biquad filter = Biquad::lowpass(800, 48000);
    filter.settle(0.7f);
    CHECK(near(filter.process(0.7f), 0.7f) && near(filter.process(0.7f), 0.7f));
}

} // namespace

std::vector<Test> audioTests() {
    return {
        {"sound names hash as the game files them", soundNamesHashAsTheGameFilesThem},
        {"sound modifier lists become masks", modifierListsBecomeMasks},
        {"vox suffixes follow age, sex and voice", voxSuffixesFollowAgeSexAndVoice},
        {"track names append in bit order, then alias", trackNamesAppendInBitOrderThenAlias},
        {"surfaces and skills name tracks", surfacesAndSkillsNameTracks},
        {"band sections play in step", bandSectionsPlayInStep},
        {"the sound distance curve is the game's", distanceCurveIsTheGames},
        {"listener axes drop separately", listenerAxesDropSeparately},
        {"sound pan is equal power, screen right positive", panIsEqualPowerWithScreenRightPositive},
        {"play chance compares the roll", playChanceComparesTheRoll},
        {"effective priority fades over the last quarter second", effectivePriorityFadesOverTheLastQuarterSecond},
        {"voice limit steals only lower priorities", voiceLimitStealsOnlyLowerPriorities},
        {"pause drops one-shots and holds loops", pauseDropsOneShotsAndHoldsLoops},
        {"every sound waits while the player is away", everySoundWaitsWhileThePlayerIsAway},
        {"sounds started while away wait", soundsStartedWhileAwayWait},
        {"group volumes, mutes and dipping scale the mix", groupVolumesMutesAndDippingScaleTheMix},
        {"cinematic dipping fades and comes back", cinematicDippingFadesAndComesBack},
        {"tv sound is silent past its range and follows speed", tvSoundIsSilentPastItsRangeAndFollowsSpeed},
        {"stretched sound goes faster and keeps its pitch", stretchedSoundKeepsItsPitch},
        {"stretched sound returns to the plain one", stretchedSoundReturnsToThePlainOne},
        {"stretching stays inside the sound", stretchingStaysInsideTheSound},
        {"dipping tuning reads its values", dippingTuningReadsItsValues},
        {"biquad filters pass their band", biquadFiltersPassTheirBand},
        {"music tuning reads its values", musicTuningReadsItsValues},
        {"custom stations read and write their file", customStationsReadAndWriteTheirFile},
        {"song settings read and write their file", songSettingsReadAndWriteTheirFile},
        {"song titles are found by the hash of the default text", songTitlesAreFoundByTheHashOfTheDefaultText},
        {"a playlist plays every song before repeating", playlistPlaysEverySongBeforeRepeatingAndNeverTwiceInARow},
        {"custom stations are found by name and play their installed songs", customStationsAreFoundByNameAndPlayTheirInstalledSongs},
        {"a custom station's name is checked and numbered", aStationNameIsCheckedAndNumbered},
        {"a folder gives its mp3 and wav files as the player's songs", aFolderGivesItsMp3AndWavFilesAsThePlayersSongs},
        {"WAV files decode", wavFilesDecode},
        {"WAV rejects what it can't play", wavRejectsWhatItCantPlay},
        {"stops fade over the track", stopsFadeOverTheTrack},
        {"events start again", eventsStartAgain},
        {"a hit list plays all its samples before any again", aHitListPlaysAllItsSamplesBeforeAnyAgain},
        {"sounds rise over their fade-in", soundsRiseOverTheirFadeIn},
        {"fast speeds cut long sounds", fastSpeedsCutLongSounds},
        {"silenced sounds outlive their object", silencedSoundsOutliveTheirObject},
        {"held music stays held after a pause", heldMusicStaysHeldAfterAPause},
        {"music follows the screen", musicFollowsTheScreen},
        {"own stations play as listed", ownStationsPlayAsListed},
        {"a wall speaker picks the nearest playing stereo", aWallSpeakerPicksTheNearestPlayingStereo},
        {"one sound pauses and fades out", oneSoundPausesAndFadesOut},
        {"SPX reads its header and rejects bad resources", spxReadsItsHeaderAndRejectsBadResources},
        {"MP3 decodes to PCM and rejects garbage", mp3DecodesToPcmAndRejectsGarbage},
        {"MP3 read in pieces matches it decoded whole", mp3ReadInPiecesMatchesWhole},
        {"slider thumbs are their share of the track", sliderThumbsAreTheirShareOfTheTrack},
        {"one instance rules", oneInstanceRules},
        {"sound stops match event and object", stopsMatchEventAndObject},
        {"track settings read their keys", trackSettingsReadTheirKeys},
        {"hit lists read their samples", hitListsReadTheirSamples},
        {"packed segments keep the file's order", packedSegmentsKeepTheFilesOrder},
        {"sound groups come from their sections", soundGroupsComeFromTheirSections},
        {"downloads with an audio record add their sounds", downloadsWithAnAudioRecordAddTheirSounds},
        {"first sound package wins, last entry in one", firstPackageWinsAndLastEntryInOne},
        {"ambient scores read their grid", ambientScoresReadTheirGrid},
        {"ambient scores play once a bar and never the same twice", ambientScoresPlayOnceABarAndNeverTheSameTwice},
        {"ambient scores keep their limit and silenced cells", ambientScoresKeepTheirLimitAndSilencedCells},
        {"ambient scores step the pitch both ways", ambientScoresStepThePitchBothWays},
        {"ambient score chances are shared by the cells", ambientScoreChancesAreSharedByTheCells},
        {"ambient score groups play one cell at a time", ambientScoreGroupsPlayOneCellAtATime},
        {"older ambient scores are read", olderAmbientScoresAreRead},
        {"ambience curves are flat at their ends", ambienceCurvesAreFlatAtTheirEnds},
        {"ambience layers read their words and curves", ambienceLayersReadTheirWordsAndCurves},
        {"ambience words follow weather and season", ambienceWordsFollowWeatherAndSeason},
        {"ambience squares count rooms and find things", ambienceSquaresCountRoomsAndFindThings},
        {"ambience eases toward its target", ambienceEasesTowardItsTarget},
        {"ambience plays where its things are", ambiencePlaysWhereItsThingsAre},
        {"the neighborhood's ambience has birds, water and wind", neighborhoodAmbienceHasBirdsWaterAndWind},
        {"changed sounds move and fade", changedSoundsMoveAndFade},
        {"distance takes the treble", distanceTakesTheTreble},
        {"storeys above the view are muffled", storeysAboveTheViewAreMuffled},
        {"storeys below the view are muffled behind something", storeysBelowTheViewAreMuffledBehindSomething},
        {"the second listener weighs in", theSecondListenerWeighsIn},
        {"listener tuning is read", listenerTuningIsRead},
        {"the listeners follow the camera and the Sim", theListenersFollowTheCameraAndTheSim},
        {"a sound starts muffled where its request says", aSoundStartsMuffledWhereItsRequestSays},
        {"a filter comes on without a jump", aFilterComesOnWithoutAJump},
        {"XA decodes its nibbles", xaDecodesItsNibbles},
        {"XA trims to the header size", xaTrimsToTheHeaderSize},
        {"XA rejects what is not XA", xaRejectsWhatIsNotXa},
        {"animation sound marks name their sound", animationSoundMarksNameTheirSound},
        {"footsteps are silent at the lowest quality", footstepsAreSilentAtTheLowestQuality},
    };
}
