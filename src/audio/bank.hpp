#pragma once

// The sound resources of the install and of Downloads, indexed once in the game's package order.

#include "audio/ambience.hpp"
#include "audio/custom_stations.hpp"
#include "audio/names.hpp"
#include "audio/song_titles.hpp"
#include "audio/track.hpp"
#include "formats/dbpf.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ts2::audio {

// Where a resource is: its package's place in the load order and its index entry.
struct Location {
    std::uint32_t package = 0;
    dbpf::IndexEntry entry;
};
constexpr std::uint32_t kSampleType = 0x2026960B;

// Resources of one type by instance and instance high. The group is not part of the key.
using KeyMap = std::unordered_map<std::uint64_t, Location>;
constexpr std::uint64_t mapKey(std::uint32_t instance, std::uint32_t instanceHigh) {
    return static_cast<std::uint64_t>(instanceHigh) << 32 | instance;
}

// Adds one package's resources of `type` as the game fills its sound maps: the package's index
// from its last entry to its first, each key kept only when no earlier package or later entry
// holds it. So the first package wins, and inside a package the last entry.
void addSegment(KeyMap& map, std::uint32_t package, std::span<const dbpf::IndexEntry> entries, std::uint32_t type);

// The sound packages in the order the game fills its maps: first each pack's packages in
// TSData/Res/Locale/<the game's language>/Sound, newest pack first and by name, then the packages
// each pack's TSAudioPacked*.ini names, newest pack first and in each in the file's order, then
// every other package in a TSData/Res/Sound folder, newest pack first and by name.
std::vector<std::filesystem::path> soundPackageOrder(const std::filesystem::path& installRoot);

// The key halves of a player's song by its file name without the extension: eight hex digits at its end or start
// and 0, else the hashes of the name as it is and in lowercase.
CustomSong playerSongIds(std::string_view name);
// A folder's .mp3 and .wav files in name order, at most 4096 and none over 128 MB.
std::vector<std::filesystem::path> folderSongFiles(const std::filesystem::path& folder);

class Bank {
public:
    struct Track {
        TrackSettings settings;
        std::uint32_t firstSample = 0;
        std::uint32_t sampleCount = 0;
    };

    // Indexes the install's sound packages and reads every track's settings and hit list. Slow:
    // run it off the main thread. Packages that fail to open are logged and left out.
    // `downloads` are packages of Downloads that hold samples, a later one winning over an earlier one.
    // One takes part only when it has an audio record (resource 0x2026960B in group 0xADD550A7), and it
    // only adds sounds: the game's own win over a download's of the same key.
    void load(const std::filesystem::path& installRoot, std::span<const std::filesystem::path> downloads = {});

    // The track filed under a key: the exact key, or with instance high 0 the first track with
    // that instance. None when there is neither a track nor a hit list of that key.
    [[nodiscard]] const Track* track(SoundKey key) const;
    [[nodiscard]] std::span<const SampleKey> samples(const Track& track) const;
    // A sample's bytes, decompressed. Empty when it is not there or cannot be read. Any thread may
    // read once loading is done.
    [[nodiscard]] std::vector<std::uint8_t> readSample(SampleKey key);

    // An event's modifiers as the "events" property set lists them, 0 when it lists none.
    [[nodiscard]] std::uint32_t listedMask(std::string_view event) const;
    [[nodiscard]] const AliasMap& aliases() const { return aliases_; }
    [[nodiscard]] const SkillWords& skillWords() const { return skillWords_; }
    // The kinds of music played in sections, as Stitcher::setKinds takes them.
    [[nodiscard]] const std::string& stitchers() const { return stitchers_; }
    [[nodiscard]] const Tuning& tuning() const { return tuning_; }
    [[nodiscard]] std::size_t trackCount() const { return tracks_.size(); }
    // The songs of a music category (the name `musiccategories` lists), each readable with readSample.
    [[nodiscard]] std::span<const SampleKey> songs(std::string_view category) const;
    // The song whose key halves are these (see CustomSong), none when no installed song has them.
    [[nodiscard]] std::optional<SampleKey> findSong(std::uint32_t id1, std::uint32_t id2) const;
    // Adds the .mp3 and .wav files in each folder of `root` named after a music category, titled by file name.
    // Call once the packages are loaded.
    void addFolderSongs(const std::filesystem::path& root);
    // The id a song is known by in titles and settings files, 0 for a key that is not a song.
    [[nodiscard]] std::uint32_t songId(SampleKey song) const;
    [[nodiscard]] CustomSong songIds(SampleKey song) const;
    // The title of a song in a language (the default language's when there is none), empty when unknown.
    [[nodiscard]] std::string songTitle(std::uint32_t id, std::uint8_t language) const;
    // The music categories the packages list, each with the stations it draws on: a station lists itself,
    // and a mode (build, buy, cas, nhood) lists the stations its music comes from. In first-seen order.
    using Category = std::pair<std::string, std::vector<std::string>>;
    [[nodiscard]] const std::vector<Category>& categories() const { return categories_; }
    // The layers of the ambience, in the order the game's data lists them.
    [[nodiscard]] const AmbienceRules& ambience() const { return ambience_; }
    // A layer's score, by its group and name. None when it is not there or can't be read.
    [[nodiscard]] std::optional<AmbientScore> ambientScore(std::uint32_t group, std::string_view name);
    // The sample a score names by its file name. It is looked for in the score's own group, as other groups
    // hold other recordings of the same name.
    [[nodiscard]] std::optional<SampleKey> ambientSample(std::uint32_t group, std::string_view file) const;

private:
    [[nodiscard]] std::vector<std::uint8_t> read(const Location& location);
    [[nodiscard]] std::map<std::string, std::string> propertySet(SoundKey key);
    void addDownloads(const std::filesystem::path& installRoot, std::span<const std::filesystem::path> downloads, KeyMap& definitions, KeyMap& hitLists);
    [[nodiscard]] bool fromDownloads(const Location& location) const { return location.package >= gamePackages_; }
    void readTracks(const KeyMap& definitions, const KeyMap& hitLists);
    // Completes the samples a list names by their instance alone.
    void findNamedByInstance();
    void readPropertySets();
    void addSamples(std::uint32_t package, std::span<const dbpf::IndexEntry> entries);
    void readAmbience();
    void addSongs(std::uint32_t package, std::span<const dbpf::IndexEntry> entries);
    void addCategories(dbpf::Package& package, std::span<const dbpf::IndexEntry> entries);
    void loadTitles(const std::filesystem::path& installRoot);
    std::mutex readMutex_;
    std::uint32_t songCount_ = 0;
    std::set<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>> songSeen_;  // group, instance, instance high

    std::vector<std::unique_ptr<dbpf::Package>> packages_;
    std::size_t gamePackages_ = 0;  // how many of packages_ are the game's, the rest are of Downloads
    KeyMap samples_;
    KeyMap propertySets_;
    // Samples whose key an earlier one of another group has. Only those of the ambience are kept, each
    // under a key of its own.
    std::vector<Location> sameKeySamples_;
    std::map<std::pair<std::uint32_t, std::uint64_t>, SampleKey> ambientSamples_;
    AmbienceRules ambience_;
    std::unordered_map<std::uint64_t, Track> tracks_;
    // The first track of each instance, for keys with instance high 0.
    std::unordered_map<std::uint32_t, std::uint64_t> firstOfInstance_;
    std::vector<SampleKey> sampleLists_;
    // Songs by their group, which is the hash of the category name.
    std::unordered_map<std::uint32_t, std::vector<SampleKey>> songs_;
    std::unordered_map<std::uint64_t, CustomSong> songIds_;  // by a song's own key
    std::unordered_map<std::uint64_t, SampleKey> songsByIds_;  // by the song's two key halves, the first one seen
    SongTitles titles_;
    std::unordered_map<std::uint64_t, std::filesystem::path> files_;  // the player's songs, by their own key
    std::unordered_map<std::uint32_t, std::string> fileTitles_;       // and their titles, by song id
    std::vector<Category> categories_;
    std::unordered_map<std::uint64_t, std::uint32_t> eventMasks_;
    AliasMap aliases_;
    SkillWords skillWords_;
    std::string stitchers_;
    Tuning tuning_;
};

} // namespace ts2::audio
