#pragma once

#include "audio/system.hpp"
#include "content/broadcasts.hpp"
#include "formats/movie.hpp"
#include "render/irenderer.hpp"
#include "scene/scene.hpp"
#include "sim/tv_links.hpp"
#include "sim/world.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <vector>

namespace app {

class ObjectMaterials;

// Plays the TV stations scripts put on TVs (see sim::TvLinks), as the game does: one movie per
// station, shared by every TV on it, which starts with the first TV and closes when the last one
// leaves. A station plays its folder's shows in order with one commercial between them. A games
// station (IsGames) plays its one movie once, and it and a DontRestart station take their TVs off
// when the movie ends. Pictures are decoded finer than the game does (see movie::Quality). Each TV
// plays the movie's sound from its own place, and the picture keeps to that sound.
class TvStations {
public:
    explicit TvStations(std::shared_ptr<const ts2::content::Broadcasts> catalog) : catalog_(std::move(catalog)) {}

    // The station of that name, for TvLinks and the materials. Nullopt for a name that isn't one.
    [[nodiscard]] std::optional<ts2::sim::TvLinks::Station> station(std::string_view name) const;

    // Where the TVs' sound goes: the sound system, none without sound, and where an object is.
    struct Sound {
        ts2::audio::System* system = nullptr;
        std::function<std::optional<ts2::audio::Vec3>(std::int16_t object)> placeOf;
        float volume = 1;
        bool normalSpeed = true;  // at faster ones the sound keeps to the picture
    };
    // Moves every station on by `elapsedMs` and shows each new picture on its screen's image.
    void update(ts2::sim::World& world, double elapsedMs, ObjectMaterials& materials, ts2::render::IRenderer& renderer, const Sound& sound);

private:
    // Where a station is in its lists. It stays when the station stops, so a TV turned on again
    // goes on with the next show.
    struct Progress {
        std::size_t nextShow = 0;
        bool commercialNext = false;
        std::optional<std::size_t> lastCommercial;
    };
    static constexpr ts2::movie::Quality kQuality = ts2::movie::Quality::Fine;
    // A frame time this short is a broken file, and decoding caps keep a broken movie cheap.
    static constexpr int kMinFrameMs = 10;
    static constexpr long kMaxDecodesPerUpdate = 32;
    // The picture waits for or catches up with a sound this close. Further off, the sound moves.
    static constexpr double kMaxSoundDriftMs = 1000;
    // At fast speeds the sound moves to the picture instead, which its short pieces hide.
    static constexpr double kMaxFastDriftMs = 100;
    struct Loaded {
        std::vector<std::uint8_t> file;
        ts2::movie::Movie movie;
        std::shared_ptr<const ts2::audio::Pcm> sound;
    };
    static Loaded load(const std::filesystem::path& path);
    struct Playing {
        const ts2::content::Station* station = nullptr;
        std::future<Loaded> loading;
        std::vector<std::uint8_t> file;
        std::optional<ts2::movie::Movie> movie;
        std::shared_ptr<const ts2::audio::Pcm> sound;
        std::map<std::int16_t, std::uint32_t> voices;  // the sound's id by TV, 0 for one that can't play
        ts2::movie::VideoDecoder decoder{kQuality};
        double clockMs = 0;
        long decoded = -1;  // -1 before the movie's first frame
        bool nothingToPlay = false;
    };

    std::optional<std::filesystem::path> nextMovie(const ts2::content::Station& station, Progress& progress);
    void start(Playing& playing, const std::string& name, const Sound& sound);
    // Also keeps the movie's clock with its sound.
    static void playSound(Playing& playing, const std::string& name, const ts2::sim::World& world, bool moving, const Sound& sound);
    static void stopSound(Playing& playing, const Sound& sound);
    void keepLoading(Playing& playing);
    // False when the station ended for good.
    bool play(Playing& playing, const std::string& name, double elapsedMs, ts2::sim::World& world, std::optional<int> image,
              ts2::render::IRenderer& renderer, const Sound& sound);

    std::shared_ptr<const ts2::content::Broadcasts> catalog_;
    std::map<std::string, Playing> playing_;
    std::vector<std::future<Loaded>> loadingLeft_;
    std::map<std::string, Progress> progress_;
    std::mt19937 random_{std::random_device{}()};
    ts2::scene::Image frame_;
};

} // namespace app
