#include "tv_stations.hpp"

#include "object_materials.hpp"
#include "audio/movie_sound.hpp"
#include "diag/log.hpp"

#include <algorithm>
#include <cmath>
#include <exception>
#include <fstream>
#include <set>

namespace app {

namespace {

std::vector<std::uint8_t> readMovie(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) {
        return {};
    }
    const auto size = static_cast<std::size_t>(std::max<std::streamoff>(in.tellg(), 0));
    if (size > ts2::movie::kMaxFileBytes) {
        return {};
    }
    std::vector<std::uint8_t> data(size);
    in.seekg(0);
    in.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(size));
    data.resize(static_cast<std::size_t>(std::max<std::streamsize>(in.gcount(), 0)));
    return data;
}

} // namespace

TvStations::Loaded TvStations::load(const std::filesystem::path& path) {
    Loaded out;
    out.file = readMovie(path);
    out.movie = ts2::movie::read(out.file);
    if (out.movie.sound.channels != 0) {
        out.sound = std::make_shared<const ts2::audio::Pcm>(ts2::audio::decodeMovieSound(out.file, out.movie.sound));
    }
    return out;
}

// A load still running is kept until it ends, as dropping its future would wait for the read.
void TvStations::keepLoading(Playing& playing) {
    if (playing.loading.valid()) {
        loadingLeft_.push_back(std::move(playing.loading));
    }
}

std::optional<ts2::sim::TvLinks::Station> TvStations::station(std::string_view name) const {
    const ts2::content::Station* s = catalog_ ? catalog_->find(name) : nullptr;
    if (s == nullptr) {
        return std::nullopt;
    }
    return ts2::sim::TvLinks::Station{s->entry.dontRestart};
}

// A games station's one movie. Otherwise the next show in list order, then a commercial: the only
// one, or one picked at random that isn't the one before. Without commercials shows follow shows.
std::optional<std::filesystem::path> TvStations::nextMovie(const ts2::content::Station& station, Progress& progress) {
    if (station.entry.isGames) {
        return station.shows.empty() ? std::nullopt : std::optional{station.shows.front()};
    }
    for (int turn = 0; turn < 2; ++turn) {
        if (progress.commercialNext) {
            progress.commercialNext = false;
            const auto& ads = station.commercials;
            if (ads.empty()) {
                continue;
            }
            std::size_t pick = 0;
            if (ads.size() > 1) {
                std::uniform_int_distribution<std::size_t> any(0, ads.size() - 1);
                do {
                    pick = any(random_);
                } while (progress.lastCommercial && pick == *progress.lastCommercial);
            }
            progress.lastCommercial = pick;
            return ads[pick];
        }
        progress.commercialNext = true;
        if (!station.shows.empty()) {
            if (progress.nextShow >= station.shows.size()) {
                progress.nextShow = 0;
            }
            return station.shows[progress.nextShow++];
        }
    }
    return std::nullopt;
}

void TvStations::stopSound(Playing& playing, const Sound& sound) {
    for (const auto& [tv, voice] : playing.voices) {
        if (sound.system != nullptr && voice != 0) {
            sound.system->stop(voice);
        }
    }
    playing.voices.clear();
}

void TvStations::playSound(Playing& playing, const std::string& name, const ts2::sim::World& world, bool moving, const Sound& sound) {
    if (sound.system == nullptr || !playing.sound) {
        return;
    }
    const auto& links = world.tvLinks().links();
    std::erase_if(playing.voices, [&](const auto& voice) {
        const auto link = links.find(voice.first);
        if (link != links.end() && link->second.station == name) {
            return false;
        }
        if (voice.second != 0) {
            sound.system->stop(voice.second);
        }
        return true;
    });
    if (moving && !sound.normalSpeed) {
        for (const auto& [tv, voice] : playing.voices) {
            const auto at = sound.system->movieTime(voice);
            if (at && std::abs(*at - playing.clockMs) > kMaxFastDriftMs) {
                sound.system->seekMovie(voice, playing.clockMs);
            }
        }
    } else if (moving) {
        std::optional<double> heard;
        for (const auto& [tv, voice] : playing.voices) {
            const auto at = sound.system->movieTime(voice);
            if (!at) {
                continue;
            }
            if (std::abs(*at - playing.clockMs) > kMaxSoundDriftMs) {
                sound.system->seekMovie(voice, playing.clockMs);
            } else if (!heard) {
                heard = at;
            }
        }
        playing.clockMs = heard.value_or(playing.clockMs);
    }
    if (!sound.system->ready() || playing.clockMs >= playing.sound->seconds() * 1000) {
        return;
    }
    for (const auto& [tv, link] : links) {
        if (link.station != name || playing.voices.contains(tv)) {
            continue;
        }
        if (const auto place = sound.placeOf(tv)) {
            playing.voices[tv] = sound.system->playMovie(playing.sound, tv, *place, sound.volume, playing.clockMs);
        }
    }
}

void TvStations::start(Playing& playing, const std::string& name, const Sound& sound) {
    keepLoading(playing);
    stopSound(playing, sound);
    playing.sound.reset();
    playing.movie.reset();
    playing.file.clear();
    playing.decoder = ts2::movie::VideoDecoder{kQuality};
    playing.clockMs = 0;
    playing.decoded = -1;
    const auto path = nextMovie(*playing.station, progress_[name]);
    playing.nothingToPlay = !path;
    if (path) {
        const auto file = path->filename().u8string();
        ts2::diag::info("TV: " + name + " plays " + std::string(file.begin(), file.end()));
        // Read off the drawing thread, so a show starting never holds a frame up.
        playing.loading = std::async(std::launch::async, [p = *path] { return load(p); });
    }
}

bool TvStations::play(Playing& playing, const std::string& name, double elapsedMs, ts2::sim::World& world, std::optional<int> image,
                      ts2::render::IRenderer& renderer, const Sound& sound) {
    if (playing.nothingToPlay) {
        return true;
    }
    if (!playing.movie) {
        if (!playing.loading.valid() || playing.loading.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
            return true;
        }
        try {
            Loaded loaded = playing.loading.get();
            playing.file = std::move(loaded.file);
            playing.movie = std::move(loaded.movie);
            playing.sound = std::move(loaded.sound);
        } catch (const std::exception& e) {
            ts2::diag::warnOnce(std::string("TV: a movie of ") + name + " can't be played: " + e.what());
            playing.nothingToPlay = true;
            return true;
        }
    }
    const ts2::movie::Movie& movie = *playing.movie;
    playing.clockMs += elapsedMs;
    playSound(playing, name, world, elapsedMs > 0, sound);
    const auto target = static_cast<long>(playing.clockMs / std::max<int>(movie.frameMs, kMinFrameMs));
    if (target >= static_cast<long>(movie.frames.size())) {
        const auto& entry = playing.station->entry;
        if (entry.isGames || entry.dontRestart) {
            world.tvLinks().end(name, [&world](std::int16_t id) { return world.find(id); });
            return false;
        }
        start(playing, name, sound);
        return true;
    }
    if (target <= playing.decoded) {
        return true;
    }
    // Far behind, decoding starts again at the last key frame at or before the frame due. Frames
    // passed on the way are decoded but not shown.
    long from = playing.decoded + 1;
    for (long k = target; k > from; --k) {
        if (movie.frames[static_cast<std::size_t>(k)].kind == ts2::movie::FrameKind::Key) {
            from = k;
            break;
        }
    }
    // A movie without later key frames catches up over several updates.
    const long last = std::min(target, from + kMaxDecodesPerUpdate - 1);
    for (long n = from; n <= last; ++n) {
        (void)playing.decoder.decode(playing.file, movie, movie.frames[static_cast<std::size_t>(n)]);
    }
    playing.decoded = last;
    if (image) {
        playing.decoder.rgba(frame_.rgba);
        frame_.width = playing.decoder.width();
        frame_.height = playing.decoder.height();
        renderer.setImagePixels(*image, frame_);
    }
    return true;
}

void TvStations::update(ts2::sim::World& world, double elapsedMs, ObjectMaterials& materials, ts2::render::IRenderer& renderer,
                        const Sound& sound) {
    std::set<std::string> tuned;
    for (const auto& [tv, link] : world.tvLinks().links()) {
        tuned.insert(link.station);
    }
    std::erase_if(loadingLeft_, [](const auto& f) { return f.wait_for(std::chrono::seconds(0)) == std::future_status::ready; });
    // The stream closes when the last TV leaves its station.
    std::erase_if(playing_, [&](auto& p) {
        if (tuned.contains(p.first)) {
            return false;
        }
        keepLoading(p.second);
        stopSound(p.second, sound);
        return true;
    });
    for (const std::string& name : tuned) {
        if (playing_.contains(name)) {
            continue;
        }
        const ts2::content::Station* s = catalog_ ? catalog_->find(name) : nullptr;
        if (s == nullptr) {
            continue;
        }
        Playing& p = playing_[name];
        p.station = s;
        start(p, name, sound);
    }
    for (auto it = playing_.begin(); it != playing_.end();) {
        if (play(it->second, it->first, elapsedMs, world, materials.stationImage(it->first), renderer, sound)) {
            ++it;
        } else {
            keepLoading(it->second);
            stopSound(it->second, sound);
            it = playing_.erase(it);
        }
    }
}

} // namespace app
