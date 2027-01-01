#include "audio/system.hpp"

#include "audio/bank.hpp"
#include "audio/custom_stations.hpp"
#include "audio/manager.hpp"
#include "audio/mp3.hpp"
#include "audio/music.hpp"
#include "audio/music_switch.hpp"
#include "audio/song_settings.hpp"
#include "audio/spx.hpp"
#include "audio/stitcher.hpp"
#include "audio/time_stretch.hpp"
#include "audio/wav.hpp"
#include "audio/xa.hpp"
#include "content/downloads.hpp"
#include "diag/log.hpp"
#include "formats/str.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ts2::audio {

namespace {

constexpr int kOutputRate = 48000;
constexpr int kOutputChannels = 2;
// The mixer's voices. The data's limits keep far fewer playing, this only guards a broken file.
constexpr std::size_t kMaxVoices = 64;
// Frames mixed per pass of the device callback.
constexpr std::size_t kMixFrames = 1024;
constexpr std::size_t kMaxCacheBytes = 64u << 20;
constexpr std::size_t kMaxDecodeJobs = 256;
// Sample frames of a kept MP3 a voice holds decoded at a time, about a third of a second.
constexpr std::size_t kStreamFrames = 16384;

std::uint64_t sampleId(SampleKey key) {
    return mapKey(key.instance, key.instanceHigh);
}

std::chrono::steady_clock::time_point now() {
    return std::chrono::steady_clock::now();
}

// The sound group an event plays in, by its name.
Group eventGroup(std::string_view name) {
    return name.starts_with("vox") ? Group::Voice : name.starts_with("cine") ? Group::Cinematic : Group::Sfx;
}

// The decoded part of a kept MP3 that a voice plays, read on as the voice moves on.
struct Stream {
    std::unique_ptr<Mp3Reader> reader;
    std::vector<std::int16_t> window;  // kStreamFrames frames
    std::uint64_t first = 0;           // the window's first frame
    std::size_t count = 0;             // frames in it
    std::uint64_t next = 0;            // the frame the reader reads next
};

// Puts frame `frame` in the window, with the frame before it, so a voice reading two neighbouring
// frames never refills back and forth. Reading on keeps that frame from the old window.
void refill(Stream& s, std::uint64_t frame, std::size_t channels) {
    const std::uint64_t start = frame > 0 ? frame - 1 : 0;
    std::size_t kept = 0;
    if (start >= s.first && start < s.first + s.count && s.next == s.first + s.count) {
        kept = static_cast<std::size_t>(s.first + s.count - start);
        const auto from = s.window.begin() + static_cast<std::ptrdiff_t>((start - s.first) * channels);
        std::copy(from, from + static_cast<std::ptrdiff_t>(kept * channels), s.window.begin());
    } else if (start != s.next) {
        if (!s.reader->seek(start)) {
            s.count = 0;
            return;
        }
        s.next = start;
    }
    s.first = start;
    s.count = kept + s.reader->read(s.window.data() + kept * channels, kStreamFrames - kept);
    s.next = s.first + s.count;
}

// One voice as the device callback sees it. Gains move from the last pass's to this one's across a
// pass, so a change is never a click.
struct MixVoice {
    const Pcm* pcm = nullptr;
    std::unique_ptr<Stream> stream;  // for a kept MP3
    std::uint32_t id = 0;
    double position = 0;  // in sample frames
    double step = 1;      // sample frames gone by per output frame
    double rate = 1;      // the same for what is heard, less than `step` while stretched
    bool stretched = false;
    TimeStretch stretch;  // for sounds that go by faster than their pitch rises
    std::uint32_t after = 0;    // the voice whose end starts this one, 0 once it plays
    std::size_t endedAt = 0;    // the frame of the pass its end fell on
    bool loop = false;
    bool advancing = true;
    bool ended = false;
    std::array<EarGains, 3> gains{};  // mono, stereo left channel, stereo right channel
    std::array<EarGains, 3> lastGains{};
    bool hipassed = false;
    float lopass = 0;  // 0 for none
    bool lowpassStarts = false;
    std::array<Biquad, 2> lowpass, highpass;  // by source channel
};

EarGains lerp(const EarGains& a, const EarGains& b, float t) {
    return {a.left + (b.left - a.left) * t, a.right + (b.right - a.right) * t};
}

float heardLowpass(float hz) {
    return hz < kOutputRate / 2.0f ? hz : 0.0f;
}

// Moves the cutoff by a limited share each update, so a jump of the camera doesn't click.
void moveLowpass(MixVoice& v, float hz) {
    constexpr float kMostStep = 1.25f;
    constexpr float kOpen = kOutputRate / 2.0f;
    const float wanted = heardLowpass(hz);
    if (wanted == v.lopass) {
        return;
    }
    const float from = v.lopass > 0 ? v.lopass : kOpen;
    const float to = std::clamp(wanted > 0 ? wanted : kOpen, from / kMostStep, from * kMostStep);
    v.lowpassStarts = v.lowpassStarts || v.lopass == 0;
    v.lopass = heardLowpass(to);
    for (Biquad& filter : v.lowpass) {
        filter.reshape(Biquad::lowpass(v.lopass, kOutputRate));
    }
}

float filtered(MixVoice& v, std::size_t channel, float sample) {
    const float high = v.hipassed ? v.highpass[channel].process(sample) : sample;
    if (v.lowpassStarts) {
        v.lowpass[channel].settle(high);
    }
    return v.lowpass[channel].process(high);
}

// Frame `frame` of a voice's sound, its first two channels into `out`. Silence where a kept MP3
// can't be read.
void frameAt(MixVoice& v, std::uint64_t frame, float* out) {
    const std::size_t channels = v.pcm->channels;
    const std::size_t taken = std::min<std::size_t>(channels, 2);
    if (!v.stream) {
        for (std::size_t c = 0; c < taken; ++c) {
            out[c] = static_cast<float>(v.pcm->samples[static_cast<std::size_t>(frame) * channels + c]);
        }
        return;
    }
    Stream& s = *v.stream;
    if (frame < s.first || frame >= s.first + s.count) {
        refill(s, frame, channels);
    }
    if (frame < s.first || frame >= s.first + s.count) {
        out[0] = out[1] = 0;
        return;
    }
    const auto at = static_cast<std::size_t>(frame - s.first) * channels;
    for (std::size_t c = 0; c < taken; ++c) {
        out[c] = static_cast<float>(s.window[at + c]);
    }
}

void setVoiceSpeed(MixVoice& v, const Manager::Output& output) {
    const double plain = static_cast<double>(v.pcm->sampleRate) / kOutputRate;
    v.rate = plain * output.pitch;
    v.stretched = output.tempo > 0 && !v.stream;
    v.step = v.stretched ? plain * output.tempo : v.rate;
}

// Mixes `frames` of one voice into `out` (interleaved left, right). Marks it ended at its end.
void mixVoice(MixVoice& v, float* out, std::size_t frames) {
    const Pcm& pcm = *v.pcm;
    const std::size_t channels = pcm.channels;
    const auto length = static_cast<std::size_t>(pcm.frames());
    if (length == 0) {
        v.ended = true;
        return;
    }
    const bool filters = v.hipassed || v.lopass > 0;
    for (std::size_t i = 0; i < frames; ++i) {
        if (v.position >= static_cast<double>(length)) {
            if (!v.loop) {
                v.ended = true;
                v.endedAt = i;
                break;
            }
            v.position = std::fmod(v.position, static_cast<double>(length));
        }
        const auto a = static_cast<std::size_t>(v.position);
        const std::size_t b = a + 1 < length ? a + 1 : v.loop ? 0 : a;
        const auto t = static_cast<float>(v.position - static_cast<double>(a));
        const float ramp = static_cast<float>(i) / static_cast<float>(frames);
        float fa[2] = {}, fb[2] = {};
        if (!v.stream && (v.stretched || v.stretch.active())) {
            const auto now = v.stretch.next(pcm, v.position, v.rate, v.stretched);
            fa[0] = fb[0] = now[0];
            fa[1] = fb[1] = now[1];
        } else {
            frameAt(v, a, fa);
            frameAt(v, b, fb);
        }
        if (channels == 1) {
            float s = fa[0] + (fb[0] - fa[0]) * t;
            if (filters) {
                s = filtered(v, 0, s);
            }
            const EarGains g = lerp(v.lastGains[0], v.gains[0], ramp);
            out[i * 2] += s * g.left;
            out[i * 2 + 1] += s * g.right;
        } else {
            float l = fa[0] + (fb[0] - fa[0]) * t;
            float r = fa[1] + (fb[1] - fa[1]) * t;
            if (filters) {
                l = filtered(v, 0, l);
                r = filtered(v, 1, r);
            }
            const EarGains gl = lerp(v.lastGains[1], v.gains[1], ramp);
            const EarGains gr = lerp(v.lastGains[2], v.gains[2], ramp);
            out[i * 2] += l * gl.left + r * gr.left;
            out[i * 2 + 1] += l * gl.right + r * gr.right;
        }
        v.lowpassStarts = false;
        v.position += v.step;
    }
    v.lastGains = v.gains;
}

// Mixes one pass of every voice. A voice that waits for another starts on the frame where that one ends.
void mixVoices(std::span<MixVoice> voices, float* out, std::size_t frames) {
    const auto plays = [](const MixVoice& v) { return v.pcm != nullptr && !v.ended && v.advancing; };
    for (MixVoice& voice : voices) {
        if (plays(voice) && voice.after == 0) {
            mixVoice(voice, out, frames);
        }
    }
    for (MixVoice& voice : voices) {
        if (!plays(voice) || voice.after == 0) {
            continue;
        }
        const auto first = std::ranges::find_if(voices, [&](const MixVoice& v) { return v.pcm != nullptr && v.id == voice.after; });
        if (first != voices.end() && !first->ended) {
            continue;
        }
        const std::size_t start = first != voices.end() ? std::min(first->endedAt, frames) : 0;
        voice.after = 0;
        mixVoice(voice, out + start * kOutputChannels, frames - start);
    }
}

Pcm decodeSample(std::vector<std::uint8_t> bytes) {
    const auto startsWith = [&](std::string_view mark) { return bytes.size() >= mark.size() && std::memcmp(bytes.data(), mark.data(), mark.size()) == 0; };
    if (startsWith("XA")) {
        return decodeXa(bytes);
    }
    if (startsWith("SPX1")) {
        return decodeSpx(bytes);
    }
    if (startsWith("RIFF")) {
        return decodeWav(bytes);
    }
    if (startsWith("ID3") || (bytes.size() >= 2 && bytes[0] == 0xFF && (bytes[1] & 0xE0) == 0xE0)) {
        return openMp3(std::move(bytes));
    }
    throw std::runtime_error("format not supported yet");
}

} // namespace

struct System::Impl : SectionVoices, AmbienceVoices, MusicGroups {
    Bank bank;
    Manager manager;
    Stitcher stitcher;
    // Where each object playing a part of the music is.
    struct PartPlace {
        Vec3 at{};
        std::optional<RoomAndLevel> room;
    };
    std::map<std::int16_t, PartPlace> partPlaces;
    // Players told at once, as nothing plays without a device.
    std::vector<std::int16_t> cuesWithoutDevice;
    std::thread loader;
    std::atomic<bool> loaded{false};
    bool started = false;  // set on the main thread once loading is seen done
    int performanceLevel = 1;

    // The decoder thread: samples asked for, and samples done (empty for one that failed).
    std::thread decoder;
    std::mutex decodeMutex;
    std::condition_variable decodeWake;
    std::deque<SampleKey> jobs;
    std::vector<std::pair<std::uint64_t, std::shared_ptr<const Pcm>>> decoded;
    bool quit = false;

    // Main thread only.
    std::unordered_map<std::uint64_t, std::shared_ptr<const Pcm>> cache;
    std::size_t cacheBytes = 0;
    std::unordered_set<std::uint64_t> pending;
    std::unordered_set<std::uint64_t> failed;
    std::array<std::shared_ptr<const Pcm>, kMaxVoices> slotPcm;
    std::unordered_map<std::uint32_t, std::size_t> slotOf;
    // The sounds of movies by voice, which come decoded and from no package. `seekMs` is where the voice is to go on.
    struct MovieVoice {
        std::shared_ptr<const Pcm> pcm;
        std::optional<double> seekMs;
    };
    std::unordered_map<std::uint32_t, MovieVoice> movies;
    [[nodiscard]] std::shared_ptr<const Pcm> soundOf(const Manager::Instance& instance) const;
    std::set<std::string> missed;
    // The music states by category name: whether it plays, is held where it is, has played a song, and
    // its current song.
    struct MusicState {
        bool active = false;
        bool held = false;
        bool played = false;
        std::uint32_t id = 0;
        double retryAtMs = 0;
    };
    std::map<std::string, MusicState> music;
    MusicSwitch musicSwitch;
    // The songs of each station in the order they play, by its name in lowercase.
    std::map<std::string, Playlist> playlists;
    std::random_device songSeed;
    Playlist& playlistOf(const std::string& station);
    // The song played from its row in the options, and whether the music is held for it.
    std::uint32_t previewSong = 0;
    std::uint32_t previewId = 0;
    bool previewing = false;
    std::optional<std::uint32_t> creditsId;  // 0 when the song could not start
    void preview(std::optional<SampleKey> song);
    // The songs that are off, by station name in lowercase, read from the station's settings file when first needed.
    std::filesystem::path musicFolder;
    std::map<std::string, SongSettings> songSettings;
    std::vector<CustomStation> customStations;
    // The station file could not be read, so it is never written over.
    bool customStationsUnread = false;
    void saveCustomStations();
    std::string titleOf(const CustomSong& song) const {
        return bank.findSong(song.id1, song.id2) ? bank.songTitle(song.id1, str::textLanguage()) : std::string();
    }
    SongSettings& settingsOf(const std::string& station);
    std::vector<SampleKey> playableSongs(std::string_view station);
    void saveSettings(const std::string& station);
    // The stereos playing a station, one per object: each plays its station's songs one after another.
    struct StereoPlay {
        Request request;
        std::string station;
        std::uint32_t id = 0;
        bool played = false;
        double retryAtMs = 0;
        // A wall speaker, which no other speaker picks.
        bool wall = false;
        // The object's room and storey now, by which a wall speaker picks its stereo.
        std::optional<int> room;
        std::optional<int> level;
    };
    std::vector<StereoPlay> stereos;
    bool stereosHeld = false;
    // The ambience of the lot or neighborhood shown, none while there is none to hear.
    AmbiencePlayer ambience;
    std::optional<AmbienceScene> ambienceScene;
    std::map<std::pair<std::uint32_t, std::string>, std::optional<AmbientScore>> scores;
    // The songs decoded ahead, which the cache trim keeps.
    std::unordered_set<std::uint64_t> upcoming;
    std::chrono::steady_clock::time_point lastUpdate = now();
    std::chrono::steady_clock::time_point startTime = now();

    // Shared with the device callback.
    SDL_AudioStream* stream = nullptr;
    bool deviceFailed = false;
    std::mutex mixMutex;
    std::array<MixVoice, kMaxVoices> voices;
    std::array<float, kMixFrames * kOutputChannels> mixBuffer{};
    std::array<std::int16_t, kMixFrames * kOutputChannels> outBuffer{};

    ~Impl() override;
    std::uint32_t play(std::int16_t object, const std::string& track, std::uint32_t after) override;
    void stop(std::uint32_t id) override { manager.end(id); }
    void silence(std::uint32_t id) override { manager.silence(id); }
    [[nodiscard]] std::optional<Time> time(std::uint32_t id) const override;
    std::optional<AmbientScore> score(std::uint32_t group, const std::string& name) override;
    std::uint32_t playSample(std::uint32_t group, const std::string& file, const AmbientSound& sound) override;
    std::uint32_t playLoop(const std::string& track, const AmbientSound& sound) override;
    void change(std::uint32_t id, const AmbientSound& sound) override { manager.change(id, sound.at, sound.volume, sound.lowpass); }
    [[nodiscard]] bool playing(std::uint32_t id) const override { return manager.playing(id); }
    double nowMs() const { return std::chrono::duration<double, std::milli>(now() - startTime).count(); }
    void openDevice();
    void startDecoder();
    void decodeLoop();
    void askDecode(SampleKey key);
    void takeDecoded();
    void trimCache();
    void syncMixer(const std::vector<Manager::Output>& outputs);
    // The loader thread writes the bank's until it is done.
    [[nodiscard]] const Tuning& currentTuning() const {
        static const Tuning defaults;
        return started ? bank.tuning() : defaults;
    }
    void hold(Music group) override { holdFor(group, true, currentTuning().musicPauseFadeMs); }
    void carryOn(Music group) override { holdFor(group, false, currentTuning().musicPauseFadeMs); }
    void endGroup(Music group) override;
    void playGroup(Music group) override;
    [[nodiscard]] bool groupPlays(Music group) const override;
    void holdFor(Music group, bool held, double fadeMs);
    void updateMusic();
    void updateStereos();
    template <typename Which>
    void endStereos(Which which);
    void startStation(const Event& event, const std::string& station, bool wall);
    void startWallSpeaker(const Event& event);
    std::uint32_t startTrack(const Request& request, std::string_view name);
    static void SDLCALL feed(void* userdata, SDL_AudioStream* stream, int additional, int total);
};

System::Impl::~Impl() {
    if (loader.joinable()) {
        loader.join();
    }
    {
        std::lock_guard lock(decodeMutex);
        quit = true;
    }
    decodeWake.notify_all();
    if (decoder.joinable()) {
        decoder.join();
    }
    if (stream != nullptr) {
        SDL_DestroyAudioStream(stream);
    }
}

void System::Impl::openDevice() {
    if (stream != nullptr || deviceFailed) {
        return;
    }
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        diag::warnOnce(std::string("no audio device: ") + SDL_GetError());
        deviceFailed = true;
        return;
    }
    const SDL_AudioSpec spec{SDL_AUDIO_S16, kOutputChannels, kOutputRate};
    stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, &Impl::feed, this);
    if (stream == nullptr) {
        diag::warnOnce(std::string("no audio device: ") + SDL_GetError());
        deviceFailed = true;
        return;
    }
    SDL_ResumeAudioStreamDevice(stream);
}

void System::Impl::feed(void* userdata, SDL_AudioStream* stream, int additional, int) {
    auto* self = static_cast<Impl*>(userdata);
    std::lock_guard lock(self->mixMutex);
    auto frames = static_cast<std::size_t>(std::max(additional, 0)) / (kOutputChannels * sizeof(std::int16_t));
    while (frames > 0) {
        const std::size_t pass = std::min(frames, kMixFrames);
        std::fill_n(self->mixBuffer.begin(), pass * kOutputChannels, 0.0f);
        mixVoices(self->voices, self->mixBuffer.data(), pass);
        for (std::size_t i = 0; i < pass * kOutputChannels; ++i) {
            const float sample = self->mixBuffer[i];
            self->outBuffer[i] = std::isfinite(sample) ? static_cast<std::int16_t>(std::clamp(sample, -32768.0f, 32767.0f)) : std::int16_t{0};
        }
        SDL_PutAudioStreamData(stream, self->outBuffer.data(), static_cast<int>(pass * kOutputChannels * sizeof(std::int16_t)));
        frames -= pass;
    }
}

void System::Impl::startDecoder() {
    decoder = std::thread([this] { decodeLoop(); });
}

void System::Impl::decodeLoop() {
    for (;;) {
        SampleKey key;
        {
            std::unique_lock lock(decodeMutex);
            decodeWake.wait(lock, [this] { return quit || !jobs.empty(); });
            if (quit) {
                return;
            }
            key = jobs.front();
            jobs.pop_front();
        }
        std::shared_ptr<const Pcm> pcm;
        auto bytes = bank.readSample(key);
        if (!bytes.empty()) {
            try {
                pcm = std::make_shared<const Pcm>(decodeSample(std::move(bytes)));
            } catch (const std::exception& ex) {
                diag::warnOnce(std::string("sound sample: ") + ex.what());
            }
        }
        std::lock_guard lock(decodeMutex);
        decoded.emplace_back(sampleId(key), std::move(pcm));
    }
}

void System::Impl::askDecode(SampleKey key) {
    const std::uint64_t id = sampleId(key);
    if (cache.contains(id) || failed.contains(id) || !pending.insert(id).second) {
        return;
    }
    {
        std::lock_guard lock(decodeMutex);
        if (jobs.size() >= kMaxDecodeJobs) {
            pending.erase(id);
            return;
        }
        jobs.push_back(key);
    }
    decodeWake.notify_one();
}

void System::Impl::takeDecoded() {
    std::vector<std::pair<std::uint64_t, std::shared_ptr<const Pcm>>> done;
    {
        std::lock_guard lock(decodeMutex);
        done.swap(decoded);
    }
    // Before the new samples go in: a song is a large part of the cache, and trimming after would drop it
    // before any voice holds it, so it would be decoded again and again.
    trimCache();
    for (auto& [id, pcm] : done) {
        pending.erase(id);
        if (!pcm || pcm->frames() == 0 || pcm->channels == 0) {
            failed.insert(id);
            diag::info("audio: a sample could not be decoded");
            continue;
        }
        cacheBytes += pcm->bytes();
        cache[id] = std::move(pcm);
    }
}

void System::Impl::trimCache() {
    // Samples no voice plays go first, the cache is only kept to start a sound again at once.
    for (auto it = cache.begin(); it != cache.end() && cacheBytes > kMaxCacheBytes;) {
        if (it->second.use_count() == 1 && !upcoming.contains(it->first)) {
            cacheBytes -= it->second->bytes();
            it = cache.erase(it);
        } else {
            ++it;
        }
    }
}

std::shared_ptr<const Pcm> System::Impl::soundOf(const Manager::Instance& instance) const {
    if (const auto movie = movies.find(instance.id); movie != movies.end()) {
        return movie->second.pcm;
    }
    const auto cached = cache.find(sampleId(instance.sample));
    return cached != cache.end() ? cached->second : nullptr;
}

void System::Impl::syncMixer(const std::vector<Manager::Output>& outputs) {
    std::unordered_map<std::uint32_t, const Manager::Output*> byId;
    for (const auto& output : outputs) {
        byId.emplace(output.id, &output);
    }
    std::vector<std::shared_ptr<const Pcm>> released;
    std::vector<std::uint32_t> ended;
    std::vector<std::pair<std::uint32_t, double>> played;
    // A song's reader indexes the whole file first, which the mixer must not wait for.
    std::unordered_map<std::uint32_t, std::unique_ptr<Stream>> streams;
    for (const auto& output : outputs) {
        const Manager::Instance* instance = slotOf.contains(output.id) ? nullptr : manager.find(output.id);
        const auto sound = instance != nullptr ? soundOf(*instance) : nullptr;
        if (!sound || !sound->mp3) {
            continue;
        }
        try {
            auto kept = std::make_unique<Stream>();
            kept->reader = std::make_unique<Mp3Reader>(sound->mp3);
            kept->window.resize(kStreamFrames * sound->channels);
            streams.emplace(output.id, std::move(kept));
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("sound sample: ") + ex.what());
        }
    }
    {
        std::lock_guard lock(mixMutex);
        for (std::size_t slot = 0; slot < kMaxVoices; ++slot) {
            MixVoice& voice = voices[slot];
            if (voice.pcm == nullptr) {
                continue;
            }
            const auto it = byId.find(voice.id);
            if (it == byId.end() || voice.ended) {
                if (voice.ended) {
                    ended.push_back(voice.id);
                }
                slotOf.erase(voice.id);
                voice = MixVoice{};
                released.push_back(std::move(slotPcm[slot]));
                continue;
            }
            const Manager::Output& output = *it->second;
            voice.gains = {output.mono, output.stereo[0], output.stereo[1]};
            voice.advancing = output.advancing;
            setVoiceSpeed(voice, output);
            moveLowpass(voice, output.lopass);
            if (const auto movie = movies.find(voice.id); movie != movies.end() && movie->second.seekMs) {
                voice.position = *std::exchange(movie->second.seekMs, std::nullopt) * voice.pcm->sampleRate / 1000.0;
            }
            played.emplace_back(voice.id, voice.position * 1000.0 / voice.pcm->sampleRate);
        }
        // New voices whose sample is decoded.
        for (const auto& output : outputs) {
            // A sound that just ended is still among the outputs until the manager hears of it.
            if (slotOf.contains(output.id) || std::find(ended.begin(), ended.end(), output.id) != ended.end()) {
                continue;
            }
            const Manager::Instance* instance = manager.find(output.id);
            auto sound = instance != nullptr ? soundOf(*instance) : nullptr;
            if (!sound) {
                continue;
            }
            const auto free = std::find_if(voices.begin(), voices.end(), [](const MixVoice& v) { return v.pcm == nullptr; });
            if (free == voices.end()) {
                ended.push_back(output.id);
                continue;
            }
            const auto slot = static_cast<std::size_t>(free - voices.begin());
            slotPcm[slot] = std::move(sound);
            MixVoice& voice = *free;
            voice.pcm = slotPcm[slot].get();
            if (const auto movie = movies.find(output.id); movie != movies.end() && movie->second.seekMs) {
                voice.position = *std::exchange(movie->second.seekMs, std::nullopt) * voice.pcm->sampleRate / 1000.0;
            }
            if (voice.pcm->mp3) {
                const auto made = streams.find(output.id);
                if (made != streams.end()) {
                    voice.stream = std::move(made->second);
                } else {
                    voice.ended = true;
                }
            }
            voice.id = output.id;
            voice.after = instance->request.after;
            voice.loop = instance->settings.looping;
            voice.hipassed = instance->request.hipass > 0;
            voice.lopass = heardLowpass(output.lopass);
            for (std::size_t channel = 0; channel < 2; ++channel) {
                voice.lowpass[channel] = Biquad::lowpass(voice.lopass, kOutputRate);
                voice.highpass[channel] = Biquad::highpass(instance->request.hipass, kOutputRate);
            }
            voice.gains = voice.lastGains = {output.mono, output.stereo[0], output.stereo[1]};
            voice.advancing = output.advancing;
            setVoiceSpeed(voice, output);
            slotOf.emplace(output.id, slot);
        }
    }
    for (const auto& [id, ms] : played) {
        manager.setPlayed(id, ms);
    }
    for (const std::uint32_t id : ended) {
        manager.stop(id);
    }
    std::erase_if(movies, [this](const auto& movie) { return !manager.playing(movie.first); });
}

std::uint32_t System::Impl::startTrack(const Request& request, std::string_view name) {
    const Bank::Track* track = bank.track(request.track);
    if (track == nullptr) {
        if (missed.size() < 4096 && missed.insert(std::string(name)).second) {
            diag::info("audio: no track for " + std::string(name));
        }
        return 0;
    }
    const auto id = manager.start(request, track->settings, bank.samples(*track), nowMs());
    if (!id) {
        return 0;
    }
    const Manager::Instance* instance = manager.find(*id);
    askDecode(instance->sample);
    return *id;
}

// A section of a band's, DJ's or karaoke singer's music. Every one plays with the same settings, not its track's.
std::uint32_t System::Impl::play(std::int16_t object, const std::string& name, std::uint32_t after) {
    const Bank::Track* track = bank.track(soundKey(name));
    if (track == nullptr) {
        if (missed.size() < 4096 && missed.insert(name).second) {
            diag::info("audio: no track for " + name);
        }
        return 0;
    }
    Request request;
    request.track = soundKey(name);
    request.object = object;
    request.group = Group::Stitcher;
    request.after = after;
    if (const auto place = partPlaces.find(object); place != partPlaces.end()) {
        request.position = place->second.at;
        request.place = place->second.room;
    }
    TrackSettings settings;
    settings.positional = true;
    settings.minDistance = 4;
    settings.maxDistance = 32;
    settings.priority = 32;
    const auto id = manager.start(request, settings, bank.samples(*track), nowMs());
    if (!id) {
        return 0;
    }
    askDecode(manager.find(*id)->sample);
    return *id;
}

std::optional<AmbientScore> System::Impl::score(std::uint32_t group, const std::string& name) {
    const auto [kept, added] = scores.try_emplace({group, name});
    if (!added) {
        return kept->second;
    }
    auto& found = kept->second;
    found = bank.ambientScore(group, name);
    if (!found) {
        diag::warnOnce("audio: the ambience score " + name + " is not readable");
    } else {
        diag::info("audio: the ambience plays the score " + name);
    }
    return found;
}

namespace {

Request ambienceRequest(SoundKey track, const AmbientSound& sound) {
    Request request;
    request.track = track;
    request.event = track;
    request.group = Group::Ambience;
    request.position = sound.at;
    request.lopass = sound.lowpass;
    request.volume = sound.volume;
    request.pitch = sound.pitch;
    return request;
}

void placeAmbience(TrackSettings& settings, const AmbientSound& sound) {
    settings.positional = sound.at.has_value();
    if (sound.at) {
        settings.minDistance = sound.minDistance;
        settings.maxDistance = sound.maxDistance;
    }
}

} // namespace

std::uint32_t System::Impl::playSample(std::uint32_t group, const std::string& file, const AmbientSound& sound) {
    const auto sample = bank.ambientSample(group, file);
    if (!sample) {
        return 0;
    }
    TrackSettings settings;
    settings.priority = 32;
    settings.fadeOutMs = 2000;
    placeAmbience(settings, sound);
    const Request request = ambienceRequest({sample->instance, sample->instanceHigh}, sound);
    const auto id = manager.start(request, settings, std::span<const SampleKey>(&*sample, 1), nowMs());
    if (!id) {
        return 0;
    }
    askDecode(*sample);
    return *id;
}

std::uint32_t System::Impl::playLoop(const std::string& name, const AmbientSound& sound) {
    const Bank::Track* track = bank.track(soundKey(name));
    if (track == nullptr) {
        diag::warnOnce("audio: no track for the ambience " + name);
        return 0;
    }
    TrackSettings settings = track->settings;
    placeAmbience(settings, sound);
    const auto id = manager.start(ambienceRequest(soundKey(name), sound), settings, bank.samples(*track), nowMs());
    if (!id) {
        return 0;
    }
    diag::info("audio: the ambience plays the loop " + name);
    askDecode(manager.find(*id)->sample);
    return *id;
}

std::optional<SectionVoices::Time> System::Impl::time(std::uint32_t id) const {
    const Manager::Instance* instance = manager.find(id);
    if (instance == nullptr || instance->stopped) {
        return std::nullopt;
    }
    return Time{instance->lengthMs, instance->lengthMs - instance->playedMs};
}

namespace {

std::string lowerCase(std::string_view text) {
    std::string out(text);
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

constexpr std::uintmax_t kMaxSettingsBytes = 1u << 20;
constexpr std::uintmax_t kMaxCustomStationsBytes = 4u << 20;
constexpr const char* kCustomStationsFile = "customstation.xml";

} // namespace

SongSettings& System::Impl::settingsOf(const std::string& station) {
    const auto found = songSettings.find(station);
    if (found != songSettings.end()) {
        return found->second;
    }
    SongSettings settings;
    std::error_code error;
    const std::filesystem::path file = musicFolder / station / "settings";
    if (!musicFolder.empty() && std::filesystem::exists(file, error) && std::filesystem::file_size(file, error) <= kMaxSettingsBytes) {
        std::ifstream in(file, std::ios::binary);
        const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (auto read = parseSongSettings(bytes)) {
            settings = std::move(*read);
        } else {
            diag::warnOnce("audio: the settings file of station " + station + " is not readable, so all its songs play");
        }
    }
    return songSettings.emplace(station, std::move(settings)).first->second;
}

std::vector<SampleKey> System::Impl::playableSongs(std::string_view station) {
    // A name no music category has is one of the player's own stations.
    if (bank.songs(station).empty()) {
        if (const CustomStation* own = findCustomStation(customStations, station)) {
            return customStationSongs(*own, [&](std::uint32_t id1, std::uint32_t id2) { return bank.findSong(id1, id2); });
        }
    }
    const SongSettings& settings = settingsOf(lowerCase(station));
    std::vector<SampleKey> out;
    for (const SampleKey& song : bank.songs(station)) {
        if (settings.enabled(bank.songId(song))) {
            out.push_back(song);
        }
    }
    return out;
}

// The file lists every song of the station, so a song a pack adds later shows up as on.
void System::Impl::saveSettings(const std::string& station) {
    if (musicFolder.empty()) {
        return;
    }
    SongSettings& settings = settingsOf(station);
    for (const SampleKey& song : bank.songs(station)) {
        settings.songs.emplace(bank.songId(song), true);
    }
    // Replaced only once fully written, as the game reads this file too.
    std::error_code error;
    const std::filesystem::path folder = musicFolder / station;
    std::filesystem::create_directories(folder, error);
    const std::filesystem::path written = folder / "settings.neots2-new";
    const auto bytes = writeSongSettings(settings);
    bool saved = false;
    {
        std::ofstream out(written, std::ios::binary | std::ios::trunc);
        saved = out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())) && out.flush();
    }
    if (saved) {
        std::filesystem::rename(written, folder / "settings", error);
        saved = !error;
    }
    if (!saved) {
        std::filesystem::remove(written, error);
        diag::warnOnce("audio: the settings file of station " + station + " cannot be saved");
    }
}

void System::Impl::saveCustomStations() {
    if (musicFolder.empty()) {
        return;
    }
    if (customStationsUnread) {
        diag::warnOnce("audio: the player's radio stations are not saved, as the station file there can't be read");
        return;
    }
    std::error_code error;
    std::filesystem::create_directories(musicFolder, error);
    const std::filesystem::path file = musicFolder / kCustomStationsFile, written = musicFolder / "customstation.neots2-new";
    const std::string xml = writeCustomStations(customStations);
    bool saved = false;
    {
        std::ofstream out(written, std::ios::binary | std::ios::trunc);
        saved = out.write(xml.data(), static_cast<std::streamsize>(xml.size())) && out.flush();
    }
    if (saved) {
        // The game replaces a read-only file as well.
        std::filesystem::permissions(file, std::filesystem::perms::owner_write, std::filesystem::perm_options::add, error);
        std::filesystem::rename(written, file, error);
        saved = !error;
    }
    if (!saved) {
        std::filesystem::remove(written, error);
        diag::warnOnce("audio: the player's radio stations cannot be saved");
    }
}

// A station has one list of songs, and whatever plays the station takes the next one from it. So two
// stereos on one station play different songs.
Playlist& System::Impl::playlistOf(const std::string& station) {
    const auto found = playlists.find(station);
    if (found != playlists.end()) {
        return found->second;
    }
    const bool own = bank.songs(station).empty();
    std::vector<SampleKey> songs = playableSongs(station);
    if (songs.empty()) {
        diag::warnOnce("audio: no songs to play for station " + station);
    }
    return playlists.try_emplace(station, std::move(songs), songSeed(), own ? Playlist::Order::AsListed : Playlist::Order::Shuffled).first->second;
}

namespace {

// The music category of a group of one song, none for the stereos.
const char* categoryOf(Music group) {
    switch (group) {
    case Music::Neighborhood: return "nhood";
    case Music::CreateASim: return "cas";
    case Music::Build: return "build";
    case Music::Buy: return "buy";
    default: return nullptr;
    }
}

// How long a stereo takes to come up and to go quiet.
constexpr std::uint32_t kStereoFadeMs = 100;

} // namespace

void System::Impl::holdFor(Music group, bool held, double fadeMs) {
    if (group == Music::Live) {
        stereosHeld = held;
        for (const StereoPlay& play : stereos) {
            manager.pause(play.id, held, fadeMs);
        }
    } else if (const char* category = categoryOf(group)) {
        MusicState& state = music[category];
        state.held = held;
        manager.pause(state.id, held, fadeMs);
    }
}

void System::Impl::endGroup(Music group) {
    if (group == Music::Live) {
        for (const StereoPlay& play : stereos) {
            manager.fadeOut(play.id, kStereoFadeMs);
        }
        stereos.clear();
        stereosHeld = false;
    } else if (const char* category = categoryOf(group)) {
        manager.fadeOut(music[category].id, currentTuning().musicFadeOutMs);
        music[category] = {};
    }
}

void System::Impl::playGroup(Music group) {
    if (const char* category = categoryOf(group)) {
        music[category].active = true;
    }
}

bool System::Impl::groupPlays(Music group) const {
    if (group == Music::Live) {
        return !stereosHeld && std::ranges::any_of(stereos, [](const StereoPlay& play) { return play.id != 0; });
    }
    const char* category = categoryOf(group);
    const auto state = category != nullptr ? music.find(category) : music.end();
    return state != music.end() && state->second.id != 0 && !state->second.held;
}

void System::Impl::updateMusic() {
    upcoming.clear();
    if (const char* category = categoryOf(musicSwitch.current())) {
        MusicState& state = music[category];
        if (state.id != 0 && !manager.playing(state.id)) {
            state.id = 0;
            musicSwitch.songEnded(*this);
        }
    }
    for (auto& [category, state] : music) {
        if (state.id != 0 && !manager.playing(state.id)) {
            state.id = 0;
        }
        if (!state.active) {
            continue;
        }
        Playlist& playlist = playlistOf(category);
        if (playlist.empty()) {
            continue;
        }
        if (state.id != 0) {
            upcoming.insert(sampleId(playlist.upcoming()));
        }
        if (state.id != 0 || state.held || nowMs() < state.retryAtMs) {
            continue;
        }
        const Tuning& tuning = bank.tuning();
        TrackSettings settings;
        settings.volume = tuning.musicVolume * tuning.music2dScalar;
        settings.priority = tuning.musicPriority;
        settings.fadeOutMs = tuning.musicFadeOutMs;
        // Only the first song comes up slowly. The menu's never does.
        settings.fadeInMs = state.played || category == "splash" ? 0 : tuning.musicFadeOutMs;
        settings.keepPlaying = true;
        Request request;
        request.track = soundKey("music:" + category);
        request.event = request.track;
        request.group = Group::Music;
        const SampleKey song = playlist.upcoming();
        if (const auto id = manager.start(request, settings, std::span<const SampleKey>(&song, 1), nowMs())) {
            playlist.take();
            state.id = *id;
            state.played = true;
            diag::info("audio: music " + category + " plays one of " + std::to_string(bank.songs(category).size()) + " songs");
            askDecode(song);
            // The next song decodes while this one plays.
            askDecode(playlist.upcoming());
        } else {
            state.retryAtMs = nowMs() + 1000;
        }
    }
}

void System::Impl::startStation(const Event& event, const std::string& station, bool wall) {
    // A last word "cheap" plays the station through a narrow band.
    constexpr std::string_view kCheap = "_cheap";
    const bool cheap = station.ends_with(kCheap);
    const std::string name = lowerCase(cheap ? station.substr(0, station.size() - kCheap.size()) : station);
    if (playlistOf(name).empty()) {
        return;
    }
    // A stereo plays one station: choosing another replaces it.
    endStereos([&](const StereoPlay& play) { return play.request.object == event.object; });
    Request request;
    request.track = soundKey(event.name);
    request.event = request.track;
    request.object = event.object;
    request.group = Group::Stereo;
    request.position = event.position;
    if (cheap) {
        request.lopass = 8500;
        request.hipass = 3500;
    }
    if (event.hipass > 0) {
        request.hipass = event.hipass;
    }
    stereos.push_back({request, name, 0, false, 0, wall, event.room, event.level});
}

// A wall speaker plays the station of the stereo nearestSource picks, with songs of its own, as in
// the game. The stereo's script turns the speaker off with it. With no stereo playing it stays silent.
void System::Impl::startWallSpeaker(const Event& event) {
    std::vector<WallSource> sources;
    std::vector<const StereoPlay*> owners;
    for (const StereoPlay& play : stereos) {
        if (!play.wall) {
            sources.push_back({{play.request.position, play.room, play.level}, true});
            owners.push_back(&play);
        }
    }
    const auto pick = nearestSource({event.position, event.room, event.level}, sources);
    if (!pick) {
        return;
    }
    const std::string station = owners[*pick]->station;
    diag::info("audio: wall speaker on object " + std::to_string(event.object) + " plays the station of object " +
               std::to_string(owners[*pick]->request.object));
    startStation(event, station, true);
}

template <typename Which>
void System::Impl::endStereos(Which which) {
    std::erase_if(stereos, [&](const StereoPlay& play) {
        if (!which(play)) {
            return false;
        }
        manager.fadeOut(play.id, kStereoFadeMs);
        return true;
    });
}

void System::Impl::updateStereos() {
    const Tuning& tuning = bank.tuning();
    TrackSettings settings;
    settings.positional = true;
    settings.minDistance = tuning.musicMinDistance;
    settings.maxDistance = tuning.musicMaxDistance;
    settings.volume = tuning.musicVolume;
    settings.priority = tuning.musicPriority;
    settings.fadeOutMs = tuning.musicFadeOutMs;
    settings.keepPlaying = true;
    for (StereoPlay& play : stereos) {
        if (play.id != 0 && !manager.playing(play.id)) {
            diag::info("audio: stereo on object " + std::to_string(play.request.object) + " has stopped its song");
            play.id = 0;
        }
        Playlist& playlist = playlistOf(play.station);
        if (playlist.empty()) {
            continue;
        }
        if (play.id != 0) {
            upcoming.insert(sampleId(playlist.upcoming()));
        }
        if (play.id != 0 || stereosHeld || nowMs() < play.retryAtMs) {
            continue;
        }
        const SampleKey song = playlist.upcoming();
        settings.fadeInMs = play.played ? 0 : kStereoFadeMs;
        if (const auto id = manager.start(play.request, settings, std::span<const SampleKey>(&song, 1), nowMs())) {
            playlist.take();
            play.id = *id;
            play.played = true;
            diag::info("audio: stereo on object " + std::to_string(play.request.object) + " plays a song" +
                       (play.request.hipass > 0 ? " (filtered)" : ""));
            askDecode(song);
            askDecode(playlist.upcoming());
        } else {
            // Dropped (no voice, say): try again in a second, not on every frame.
            play.retryAtMs = nowMs() + 1000;
        }
    }
}

System::System() : impl_(std::make_unique<Impl>()) {}
System::~System() = default;

void System::addInstall(const std::filesystem::path& installRoot) {
    if (impl_->loader.joinable() || impl_->loaded) {
        return;
    }
    // Indexing reads about 40,000 small resources, so it runs beside the menu at low priority.
    impl_->loader = std::thread([impl = impl_.get(), installRoot] {
        try {
            // Asked before the priority drops, as the main thread may wait for the same list.
            const auto downloads = content::downloadsWith(kSampleType);
            SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
            impl->bank.load(installRoot, downloads);
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("sound packages: ") + ex.what());
        }
        impl->loaded = true;
    });
}

void System::setMusicFolder(const std::filesystem::path& folder) {
    impl_->musicFolder = folder;
    impl_->songSettings.clear();
    impl_->customStations.clear();
    impl_->playlists.clear();
    std::error_code error;
    const std::filesystem::path file = folder / kCustomStationsFile;
    std::ifstream in;
    const std::uintmax_t size = std::filesystem::file_size(file, error);
    impl_->customStationsUnread = !error && size > 0;
    if (size <= kMaxCustomStationsBytes) {
        in.open(file, std::ios::binary);
    }
    if (in) {
        const std::string xml((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (auto stations = parseCustomStations(xml)) {
            impl_->customStations = std::move(*stations);
            impl_->customStationsUnread = false;
        }
    }
}

std::vector<std::string> System::customStationNames() const {
    std::vector<std::string> names;
    for (const CustomStation& station : impl_->customStations) {
        names.push_back(station.name);
    }
    return names;
}

std::vector<MusicSong> System::customSongs(std::size_t station) {
    std::vector<MusicSong> out;
    if (!impl_->started || station >= impl_->customStations.size()) {
        return out;
    }
    for (const CustomSong& song : impl_->customStations[station].songs) {
        std::string title = impl_->titleOf(song);
        if (!title.empty()) {
            out.push_back({song.id1, std::move(title), true, song.id2});
        }
    }
    return out;
}

void System::saveCustomStation(std::optional<std::size_t> replaced, CustomStation station) {
    if (replaced && *replaced < impl_->customStations.size()) {
        const CustomStation& before = impl_->customStations[*replaced];
        impl_->playlists.erase(lowerCase(before.name));
        // Songs that aren't installed now can't be listed, and stay in the station.
        std::ranges::copy_if(before.songs, std::back_inserter(station.songs), [&](const CustomSong& song) { return impl_->titleOf(song).empty(); });
    }
    impl_->playlists.erase(lowerCase(putCustomStation(impl_->customStations, replaced, std::move(station))));
    impl_->saveCustomStations();
}

void System::removeCustomStation(std::size_t station) {
    if (station >= impl_->customStations.size()) {
        return;
    }
    impl_->playlists.erase(lowerCase(impl_->customStations[station].name));
    impl_->customStations.erase(impl_->customStations.begin() + static_cast<std::ptrdiff_t>(station));
    impl_->saveCustomStations();
}

std::vector<std::string> System::categoriesWithSongs() const {
    std::vector<std::string> out;
    if (impl_->started) {
        for (const auto& [name, pool] : impl_->bank.categories()) {
            if (!impl_->bank.songs(name).empty()) {
                out.push_back(name);
            }
        }
    }
    return out;
}

std::vector<std::string> System::musicStations(std::string_view category) {
    std::vector<std::string> out;
    if (!impl_->started) {
        return out;
    }
    const std::string wanted = lowerCase(category);
    for (const auto& [name, pool] : impl_->bank.categories()) {
        if (wanted.empty() ? pool.size() == 1 && lowerCase(pool[0]) == lowerCase(name) : lowerCase(name) == wanted) {
            out.insert(out.end(), pool.begin(), pool.end());
        }
    }
    return out;
}

std::string System::musicTitle(std::string_view station) {
    return impl_->started ? impl_->bank.songTitle(soundKey(station).instance, str::textLanguage()) : std::string();
}

std::vector<MusicSong> System::musicSongs(std::string_view station) {
    std::vector<MusicSong> out;
    if (!impl_->started) {
        return out;
    }
    const SongSettings& settings = impl_->settingsOf(lowerCase(station));
    for (const SampleKey& song : impl_->bank.songs(station)) {
        const auto [id, id2] = impl_->bank.songIds(song);
        out.push_back({id, impl_->bank.songTitle(id, str::textLanguage()), settings.enabled(id), id2});
    }
    return out;
}

void System::setSongOn(std::string_view station, std::uint32_t id, bool on) {
    if (!impl_->started) {
        return;
    }
    const std::string name = lowerCase(station);
    impl_->settingsOf(name).songs[id] = on;
    impl_->saveSettings(name);
    // The station's next song comes from a new list.
    impl_->playlists.erase(name);
}

void System::enterMusic(Music screen) {
    impl_->musicSwitch.enter(screen, *impl_);
}

void System::lotShown() {
    impl_->musicSwitch.lotShown(*impl_);
}

void System::previewSong(std::string_view station, std::uint32_t id) {
    if (!impl_->started) {
        return;
    }
    const auto songs = impl_->bank.songs(station);
    const auto found = std::ranges::find_if(songs, [&](const SampleKey& song) { return impl_->bank.songId(song) == id; });
    impl_->preview(found != songs.end() ? std::optional<SampleKey>(*found) : std::nullopt);
}

void System::previewCustomSong(const CustomSong& song) {
    if (impl_->started) {
        impl_->preview(impl_->bank.findSong(song.id1, song.id2));
    }
}

void System::Impl::preview(std::optional<SampleKey> song) {
    constexpr double kPreviewFadeMs = 100;
    if (!previewing) {
        previewing = true;
        holdFor(musicSwitch.current(), true, kPreviewFadeMs);
    }
    manager.stop(previewId);
    previewId = 0;
    if (!song) {
        return;
    }
    TrackSettings settings;
    settings.keepPlaying = true;
    Request request;
    request.track = {song->instance, song->instanceHigh};
    request.event = request.track;
    request.group = Group::Music;
    if (const auto played = manager.start(request, settings, std::span<const SampleKey>(&*song, 1), nowMs())) {
        askDecode(*song);
        previewSong = bank.songId(*song);
        previewId = *played;
    }
}

std::uint32_t System::previewedSong() const {
    return impl_->manager.playing(impl_->previewId) ? impl_->previewSong : 0;
}

void System::stopPreview() {
    impl_->manager.stop(impl_->previewId);
    impl_->previewId = 0;
}

void System::endPreviews() {
    if (impl_->previewing) {
        impl_->previewing = false;
        stopPreview();
        impl_->carryOn(impl_->musicSwitch.current());
    }
}

void System::startCredits() {
    if (!impl_->started || impl_->creditsId) {
        return;
    }
    impl_->hold(impl_->musicSwitch.current());
    TrackSettings settings;
    settings.looping = true;
    settings.keepPlaying = true;
    settings.fadeInMs = 1000;
    settings.fadeOutMs = 500;
    Request request;
    request.track = soundKey("credits_lp");
    const SampleKey song{request.track.instance, request.track.instanceHigh};
    request.event = request.track;
    request.group = Group::Music;
    const auto id = impl_->manager.start(request, settings, std::span<const SampleKey>(&song, 1), impl_->nowMs());
    if (id) {
        impl_->askDecode(song);
    }
    impl_->creditsId = id.value_or(0);
}

void System::endCredits() {
    if (impl_->creditsId) {
        impl_->manager.end(*impl_->creditsId);
        impl_->creditsId.reset();
        impl_->carryOn(impl_->musicSwitch.current());
    }
}

bool System::ready() const {
    return impl_->started;
}

void System::setPerformanceLevel(int level) {
    impl_->performanceLevel = level;
    impl_->manager.setPerformanceLevel(level);
}

int System::performanceLevel() const {
    return impl_->performanceLevel;
}

void System::play(const Event& event) {
    if (!impl_->started || event.name.empty()) {
        return;
    }
    const std::string_view name = event.name;
    // A start of "stop_<name>" stops <name>, and a stop of it does nothing.
    constexpr std::string_view kStop = "stop_";
    const bool stopName = name.starts_with(kStop);
    if (event.stop && stopName) {
        return;
    }
    if (event.stop || stopName) {
        const SoundKey stopped = soundKey(stopName ? name.substr(kStop.size()) : name);
        impl_->endStereos([&](const Impl::StereoPlay& play) { return play.request.event == stopped && play.request.object == event.object; });
        impl_->manager.stopEvent(stopped, event.object);
        return;
    }
    // The game takes these two events and does nothing with them. Its dip starts and ends with the
    // cinematic camera instead.
    if (name == "startmusicdipping" || name == "stopmusicdipping") {
        return;
    }
    if (name == "stopallsounds") {
        impl_->stereos.clear();
        impl_->stitcher.clear(*impl_);
        impl_->manager.endAll();
        return;
    }
    if (name == "stereo_wall_speaker") {
        impl_->startWallSpeaker(event);
        return;
    }
    // The station is what follows "stereo_".
    if (name.starts_with("stereo_")) {
        impl_->startStation(event, event.name.substr(7), false);
        return;
    }
    const std::uint32_t mask = eventMask(name, impl_->bank.listedMask(name));
    const std::string track = trackName(name, mask, event.inputs, impl_->bank.aliases(), impl_->bank.skillWords());
    if ((mask >> modifier::kStitcher & 1u) != 0) {
        if (event.position) {
            impl_->partPlaces[event.object].at = *event.position;
        }
        if (impl_->deviceFailed) {
            impl_->cuesWithoutDevice.push_back(event.object);
        } else {
            impl_->stitcher.add(track, event.object, *impl_);
        }
        return;
    }
    Request request;
    request.track = soundKey(track);
    request.event = soundKey(name);
    request.object = event.object;
    request.group = eventGroup(name);
    request.position = event.position;
    request.named = true;
    (void)impl_->startTrack(request, track);
}

void System::stopObject(std::int16_t object) {
    impl_->endStereos([object](const Impl::StereoPlay& play) { return play.request.object == object; });
    impl_->stitcher.remove(object, *impl_);
    impl_->manager.stopObject(object);
}

std::vector<std::int16_t> System::takeMusicCues() {
    std::vector<std::int16_t> cues = impl_->stitcher.takeCues();
    cues.insert(cues.end(), impl_->cuesWithoutDevice.begin(), impl_->cuesWithoutDevice.end());
    impl_->cuesWithoutDevice.clear();
    return cues;
}

void System::stopAll() {
    impl_->ambience.clear(*impl_);
    impl_->stereos.clear();
    impl_->stitcher.clear(*impl_);
    (void)takeMusicCues();
    impl_->manager.stopAllButMusic();
}

void System::setPaused(bool paused) {
    impl_->manager.setGamePaused(paused);
}

void System::setDipping(bool on) {
    impl_->manager.setDipping(on);
}

void System::setSpeed(int index) {
    impl_->manager.setSpeedIndex(index);
}

void System::setGroupVolume(Group group, float volume) {
    impl_->manager.setGroupVolume(group, volume);
}

void System::setGroupMuted(Group group, bool muted) {
    impl_->manager.setGroupMuted(group, muted);
}

void System::setMuted(bool muted) {
    impl_->manager.setMuted(muted);
}

void System::setAway(bool away) {
    if (away == impl_->manager.away()) {
        return;
    }
    impl_->manager.setAway(away);
    if (impl_->started) {
        impl_->syncMixer(impl_->manager.update(0));
    }
}

const Tuning& System::tuning() const {
    return impl_->currentTuning();
}

void System::setListener(const Vec3& eye, const Vec3& target, const Vec3& up, const Vec3& at, const Vec3& second) {
    if (impl_->started) {
        impl_->manager.setListener(cameraListener(eye, target, up, at, tuning().attenuationPositionsScalar), second);
    }
}

void System::updateCovered(const std::function<bool(std::int16_t)>& covered) {
    if (const auto object = impl_->manager.nextBelowView()) {
        impl_->manager.setCovered(*object, covered(*object));
    }
}

void System::updatePositions(const std::function<std::optional<Vec3>(std::int16_t)>& positionOf) {
    std::set<std::int16_t> objects;
    for (const auto& instance : impl_->manager.instances()) {
        if (instance.request.object != 0 && instance.request.position) {
            objects.insert(instance.request.object);
        }
    }
    std::map<std::int16_t, Vec3> parts;
    for (const std::int16_t object : impl_->stitcher.objects()) {
        objects.insert(object);
        parts.emplace(object, Vec3{});
    }
    std::erase_if(impl_->partPlaces, [&](const auto& place) { return !parts.contains(place.first); });
    for (const std::int16_t object : objects) {
        if (const auto at = positionOf(object)) {
            impl_->manager.moveObject(object, *at);
            if (parts.contains(object)) {
                impl_->partPlaces[object].at = *at;
            }
        }
    }
    // A wall speaker picks the nearest stereo by these.
    for (Impl::StereoPlay& play : impl_->stereos) {
        if (play.request.position) {
            if (const auto at = positionOf(play.request.object)) {
                play.request.position = *at;
            }
        }
    }
}

void System::setViewedLevel(std::optional<int> level) {
    impl_->manager.setViewedLevel(level);
}

void System::updateRooms(const std::function<std::optional<RoomAndLevel>(std::int16_t)>& roomOf) {
    impl_->manager.updateRooms(roomOf);
    for (auto& [object, place] : impl_->partPlaces) {
        if (const auto at = roomOf(object)) {
            place.room = at;
        }
    }
    for (Impl::StereoPlay& play : impl_->stereos) {
        if (const auto at = roomOf(play.request.object)) {
            play.room = at->first;
            play.level = at->second;
            play.request.place = at;
        }
    }
}

void System::update() {
    Impl& impl = *impl_;
    if (!impl.started) {
        if (!impl.loaded) {
            return;
        }
        impl.loader.join();
        impl.bank.addFolderSongs(impl.musicFolder);
        impl.stitcher.setKinds(impl.bank.stitchers());
        impl.ambience = AmbiencePlayer(impl.bank.ambience(), std::random_device{}());
        impl.manager.setTuning(impl.bank.tuning());
        impl.manager.setPerformanceLevel(impl.performanceLevel);
        impl.startDecoder();
        impl.openDevice();
        impl.started = true;
        diag::info("audio: indexed " + std::to_string(impl.bank.trackCount()) + " sound tracks");
    }
    const auto at = now();
    const double elapsed = std::chrono::duration<double, std::milli>(at - impl.lastUpdate).count();
    impl.lastUpdate = at;
    impl.takeDecoded();
    // Sounds whose sample cannot be decoded never start.
    for (const auto& instance : impl.manager.instances()) {
        if (impl.movies.contains(instance.id)) {
            continue;
        }
        if (impl.failed.contains(sampleId(instance.sample))) {
            impl.manager.stop(instance.id);
        } else if (instance.lengthMs == 0) {
            if (const auto it = impl.cache.find(sampleId(instance.sample)); it != impl.cache.end()) {
                impl.manager.setLength(instance.id, it->second->seconds() * 1000);
            } else {
                impl.askDecode(instance.sample);
            }
        }
    }
    impl.updateMusic();
    impl.updateStereos();
    impl.stitcher.update(impl.manager.gamePaused() || impl.manager.away() ? 0 : elapsed, impl);
    if (impl.ambienceScene) {
        auto& scene = *impl.ambienceScene;
        scene.listener = impl.manager.listener().position;
        impl.ambience.update(elapsed, scene, impl);
    }
    impl.syncMixer(impl.manager.update(elapsed));
}

void System::setAmbience(std::optional<AmbienceScene> scene) {
    if (!scene && impl_->ambienceScene) {
        impl_->ambience.clear(*impl_);
    }
    impl_->ambienceScene = std::move(scene);
}

void System::startMenuMusic() {
    impl_->music["splash"].active = true;
}

void System::endMenuMusic() {
    constexpr double kFadeMs = 6000;
    impl_->manager.fadeOut(impl_->music["splash"].id, kFadeMs);
    impl_->music["splash"] = {};
}

std::uint32_t System::playUi(std::string_view name) {
    if (!impl_->started) {
        return 0;
    }
    Request request;
    request.track = soundKey(name);
    request.event = request.track;
    request.group = Group::Ui;
    return impl_->startTrack(request, name);
}

std::uint32_t System::playUiId(std::uint32_t id) {
    if (!impl_->started || id == 0) {
        return 0;
    }
    Request request;
    request.track = {id, 0};
    request.event = request.track;
    request.group = Group::Ui;
    return impl_->startTrack(request, "UI sound " + std::to_string(id));
}

void System::stop(std::uint32_t id) {
    impl_->manager.stop(id);
}

void System::end(std::uint32_t id) {
    impl_->manager.end(id);
}

std::uint32_t System::playEffect(std::uint32_t track, const Vec3& position) {
    if (!impl_->started || track == 0) {
        return 0;
    }
    Request request;
    request.track = {track, 0};
    request.position = position;
    return impl_->startTrack(request, "effect sound " + std::to_string(track));
}

void System::move(std::uint32_t id, const Vec3& position) {
    impl_->manager.change(id, position, 1, 0);
}

std::uint32_t System::playMovie(std::shared_ptr<const Pcm> sound, std::int16_t object, const Vec3& position, float volume, double fromMs) {
    if (!impl_->started || !sound || sound->frames() == 0 || sound->sampleRate == 0) {
        return 0;
    }
    TrackSettings settings;
    settings.positional = true;
    settings.minDistance = 4;
    settings.maxDistance = 32;
    settings.priority = 32;
    settings.volume = volume;
    settings.fadeInMs = settings.fadeOutMs = 100;
    Request request;
    request.object = object;
    request.position = position;
    request.group = Group::Television;
    const SampleKey none;  // the movie brings its sound with it
    const auto id = impl_->manager.start(request, settings, std::span<const SampleKey>(&none, 1), impl_->nowMs());
    if (!id) {
        return 0;
    }
    impl_->manager.setLength(*id, sound->seconds() * 1000);
    impl_->movies[*id] = {std::move(sound), std::max(fromMs, 0.0)};
    return *id;
}

std::optional<double> System::movieTime(std::uint32_t id) const {
    const auto movie = impl_->movies.find(id);
    const Manager::Instance* instance = impl_->manager.find(id);
    if (impl_->stream == nullptr || movie == impl_->movies.end() || instance == nullptr || instance->stopped) {
        return std::nullopt;
    }
    return movie->second.seekMs.value_or(instance->playedMs);
}

void System::seekMovie(std::uint32_t id, double ms) {
    if (const auto movie = impl_->movies.find(id); movie != impl_->movies.end()) {
        movie->second.seekMs = std::max(ms, 0.0);
    }
}

double System::playName(std::string_view name) {
    while (!impl_->started && (impl_->loader.joinable() || impl_->loaded)) {
        update();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    const std::uint32_t id = playUi(name);
    double seconds = 0;
    // A loop plays for 10 s, then stops.
    const auto until = now() + std::chrono::seconds(10);
    while (id != 0 && impl_->manager.find(id) != nullptr && now() < until) {
        update();
        if (const auto* instance = impl_->manager.find(id); instance != nullptr && instance->lengthMs > 0) {
            seconds = instance->lengthMs / 1000;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    stop(id);
    update();
    return seconds;
}

} // namespace ts2::audio
