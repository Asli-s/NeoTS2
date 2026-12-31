#pragma once

// Plays the install's sounds through the system's audio device, by the game's sound manager rules
// (see manager.hpp). One per game, owned by the app and driven from its main loop.

#include "audio/ambience.hpp"
#include "audio/custom_stations.hpp"
#include "audio/mix.hpp"
#include "audio/music_switch.hpp"
#include "audio/names.hpp"
#include "audio/track.hpp"
#include "audio/xa.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ts2::audio {

// One song of a station, as the options list it.
struct MusicSong {
    std::uint32_t id = 0;
    std::string title;
    bool on = true;
    std::uint32_t id2 = 0;  // the second key half
};

// A sound event of the simulation: a Play Sound primitive or an animation's sound mark.
struct Event {
    std::string name;
    std::int16_t object = 0;
    bool stop = false;
    NameInputs inputs;
    std::optional<Vec3> position;  // the object's place, none for no place
    // The object's room (object data 0x1D) and storey, none when not known.
    std::optional<int> room;
    std::optional<int> level;
    float hipass = 0;  // the high-pass cutoff in Hz the object's stereo plays through, 0 for none
};

class System {
public:
    System();
    ~System();
    System(const System&) = delete;
    System& operator=(const System&) = delete;

    // Indexes the install's sound packages on a low priority thread. Only the first call does
    // anything. Sounds asked for before it finishes are dropped.
    void addInstall(const std::filesystem::path& installRoot);
    [[nodiscard]] bool ready() const;

    // The sound quality option's AudioPerformance (0 low, 1 medium, 2 high), which sets the voice limits.
    void setPerformanceLevel(int level);
    [[nodiscard]] int performanceLevel() const;
    void setGroupVolume(Group group, float volume);
    void setGroupMuted(Group group, bool muted);
    // Silences everything; the levels still apply behind it.
    void setMuted(bool muted);
    // Counts at once, so a game that stops while minimized is silent too.
    void setAway(bool away);

    void play(const Event& event);
    // Stops every sound of one object, as Stop All Sounds does.
    void stopObject(std::int16_t object);
    // Stops every sound but the music, which follows the screen shown.
    void stopAll();
    // The objects whose attribute 25 is to be set to 1 (see Stitcher::takeCues).
    [[nodiscard]] std::vector<std::int16_t> takeMusicCues();
    // The game's pause and the simulator's speed index (2 normal, 3 fast, 4 fastest).
    void setPaused(bool paused);
    // Lowers the music, voices and effects while a cutscene plays (see Manager::setDipping).
    void setDipping(bool on);
    void setSpeed(int index);
    [[nodiscard]] const Tuning& tuning() const;
    // See Manager::setListener. All in the same frame as the sounds' positions.
    void setListener(const Vec3& eye, const Vec3& target, const Vec3& up, const Vec3& at, const Vec3& second);
    // 1 the ground, none off a lot.
    void setViewedLevel(std::optional<int> level);
    // Moves each playing object sound to where `positionOf` says its object is now. Objects it
    // has no place for keep their last.
    void updatePositions(const std::function<std::optional<Vec3>(std::int16_t object)>& positionOf);
    // Once a frame: the room (object data 0x1D) and storey of each object that sounds. None keeps the last.
    using RoomAndLevel = std::pair<int, int>;
    void updateRooms(const std::function<std::optional<RoomAndLevel>(std::int16_t object)>& roomOf);
    // Once a frame: asks about one object below the view whether something is between it and the camera.
    void updateCovered(const std::function<bool(std::int16_t object)>& covered);
    // Once a frame on a lot or in the neighborhood: where the player is and what is around, by which the ambience plays. None ends
    // it. The scene's `listener` is filled in here.
    void setAmbience(std::optional<AmbienceScene> scene);
    // Once a frame: applies the rules, hands decoded samples to the mixer and drops ended sounds.
    void update();

    // The main menu's music, one song after another until it ends with a fade.
    void startMenuMusic();
    void endMenuMusic();
    // The other music rests meanwhile.
    void startCredits();
    void endCredits();
    // The music follows the screen shown (see MusicSwitch).
    void enterMusic(Music screen);
    void lotShown();
    // Plays one song of a station by itself from its start, as its row in the options does. The other music
    // rests until endPreviews. A second song ends the first.
    void previewSong(std::string_view station, std::uint32_t id);
    void previewCustomSong(const CustomSong& song);
    void stopPreview();
    void endPreviews();
    // The song that plays by itself now, 0 for none.
    [[nodiscard]] std::uint32_t previewedSong() const;

    // Music/ under the user's folder: each station's folder there keeps a `settings` file naming the songs
    // that are off. Set before the first music starts.
    void setMusicFolder(const std::filesystem::path& folder);
    // The stations a music category draws on (a mode such as "buy" lists several, a station only itself), and
    // with no category every station a stereo plays. Empty until indexing is done.
    [[nodiscard]] std::vector<std::string> musicStations(std::string_view category);
    // The names of the player's own stations, from Music/customstation.xml (read when the music folder is
    // set), in the order the player made them. A stereo saves its station as 1000 plus the place in this
    // list, from 1. Each plays on a stereo with the event "stereo_<name>".
    [[nodiscard]] std::vector<std::string> customStationNames() const;
    // Only those that are installed and have a title.
    [[nodiscard]] std::vector<MusicSong> customSongs(std::size_t station);
    void saveCustomStation(std::optional<std::size_t> replaced, CustomStation station);
    void removeCustomStation(std::size_t station);
    [[nodiscard]] std::vector<std::string> categoriesWithSongs() const;
    // A station's name as the player reads it, empty when the titles have none.
    [[nodiscard]] std::string musicTitle(std::string_view station);
    // The station's songs in the order the packages list them, with their titles. Empty until indexing is done.
    [[nodiscard]] std::vector<MusicSong> musicSongs(std::string_view station);
    // Turns one of the station's songs on or off and saves its settings file. A song that is off is not played.
    void setSongOn(std::string_view station, std::uint32_t id, bool on);

    // A UI sound by name, or by the track id a UI script names (btnclicksnd). Its id, 0 when it
    // does not play.
    std::uint32_t playUi(std::string_view name);
    std::uint32_t playUiId(std::uint32_t id);
    // Stops a sound at once, and `end` lets it fade out as its track says.
    void stop(std::uint32_t id);
    void end(std::uint32_t id);
    // An effect's sound at a place in the world, by its track's id. Its id, 0 when it does not play.
    std::uint32_t playEffect(std::uint32_t track, const Vec3& position);
    void move(std::uint32_t id, const Vec3& position);

    // A TV's movie sound on the TV `object` at `position`, from `fromMs` on. Its id, 0 when it does not play.
    // `volume` is the tvVolume setting.
    std::uint32_t playMovie(std::shared_ptr<const Pcm> sound, std::int16_t object, const Vec3& position, float volume, double fromMs);
    // Where a movie's sound is, none when it has ended or isn't heard on any device.
    [[nodiscard]] std::optional<double> movieTime(std::uint32_t id) const;
    void seekMovie(std::uint32_t id, double ms);

    // Plays a track by name, waiting for indexing first and for the sound to end, for
    // --play-sound. Its length in seconds, 0 when nothing played.
    double playName(std::string_view name);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace ts2::audio
