#include "audio/bank.hpp"

#include "audio/audio_config.hpp"
#include "content/added_packages.hpp"
#include "content/install.hpp"
#include "diag/log.hpp"
#include "formats/hash.hpp"
#include "formats/propset.hpp"
#include "formats/resource_types.hpp"
#include "formats/str.hpp"
#include "paths/any_case.hpp"
#include "paths/languages.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <exception>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>
#include <system_error>

namespace ts2::audio {

namespace {

constexpr std::uint32_t kTrackSettings = 0x0B9EB87E;
constexpr std::uint32_t kHitList = 0x7B1ACFCD;
constexpr std::uint32_t kSample = kSampleType;
constexpr std::uint32_t kPropertySet = 0xEBFEE33F;
constexpr std::uint32_t kAudioRecordGroup = 0xADD550A7;

// The sound manager's and the listener's tuning sets in Misc.package.
constexpr SoundKey kManagerTuning{0xFF11CE39, 0x067B4265};
constexpr SoundKey kListenerTuning{0xFFD94C49, 0x104F8C8A};
constexpr SoundKey kDippingTuning{0xFF500B7C, 0xB90ECD35};
// "stringRanges", hashed with its capital where soundKey takes names in lowercase.
constexpr SoundKey kNumberWords{0xFF8CC86F, 0x6E18156D};
constexpr SoundKey kStitcherTuning{0xFF316D54, 0xB801D7DC};
constexpr SoundKey kMusicTuning{0xFFFA7BF6, 0x8FAD1E74};
constexpr SoundKey kAmbienceSystem{0xFFCC79EC, 0xF8B61E1C};
// The set of music categories, whose name is hashed as written, not lowercased.
constexpr SoundKey kMusicCategories{0xFFD3706D, 0x38888A91};

// The most sound packages and resources read, far above an install's (about 120 packages), so a
// folder of broken files cannot fill the memory.
constexpr std::size_t kMaxPackages = 4096;
constexpr std::size_t kMaxSampleListEntries = 4u << 20;
// The TSAudio files are a few kilobytes.
constexpr std::uintmax_t kMaxIniBytes = 1u << 20;
// The most of one package of Downloads, far above any known one, so a broken one can't keep the sounds from loading.
constexpr std::size_t kMaxRecords = 16, kMaxDownloadTracks = 8192;

bool isSmall(const dbpf::IndexEntry& entry) { return entry.size <= kMaxIniBytes && entry.uncompressedSize <= kMaxIniBytes; }

namespace fs = std::filesystem;

std::string lower(std::string_view text) {
    std::string out(text);
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

// path::string() throws on Windows for a name outside the system's code page.
std::string utf8Name(const fs::path& path) {
    const auto text = path.u8string();
    return {text.begin(), text.end()};
}

// A product's TSData folder: the parent chain of one of its object packages up to TSData.
fs::path dataFolder(const content::Product& product) {
    for (const auto& package : product.objectPackages) {
        for (fs::path folder = package.parent_path(); folder.has_relative_path(); folder = folder.parent_path()) {
            if (lower(folder.filename().string()) == "tsdata") {
                return folder;
            }
        }
    }
    return {};
}

std::string readSmallFile(const fs::path& path) {
    std::error_code error;
    const auto size = fs::file_size(path, error);
    if (error || size > kMaxIniBytes) {
        return {};
    }
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// The sound packages of one product, by their path below TSData written as the TSAudio files write
// them (lowercase, forward slashes), sorted.
std::map<std::string, fs::path> productPackages(const fs::path& data) {
    std::map<std::string, fs::path> out;
    std::error_code error;
    for (const auto& item : fs::directory_iterator(paths::anyCase(data / "Res" / "Sound"), error)) {
        if (item.is_regular_file() && lower(item.path().extension().string()) == ".package") {
            out.emplace("res/sound/" + lower(item.path().filename().string()), item.path());
        }
    }
    return out;
}

// `start` is in lowercase.
std::vector<fs::path> audioInis(const fs::path& data, std::string_view start) {
    std::vector<fs::path> inis;
    std::error_code error;
    for (const auto& item : fs::directory_iterator(paths::anyCase(data / "Sys"), error)) {
        const std::string name = lower(item.path().filename().string());
        if (item.is_regular_file() && name.starts_with(start) && name.ends_with(".ini")) {
            inis.push_back(item.path());
        }
    }
    std::sort(inis.begin(), inis.end());
    return inis;
}

// What the product's TSAudioPacked*.ini files name, in file order.
std::vector<std::string> namedSegments(const fs::path& data) {
    std::vector<std::string> out;
    for (const auto& ini : audioInis(data, "tsaudiopacked")) {
        for (auto& path : packedSegments(readSmallFile(ini))) {
            out.push_back(std::move(path));
        }
    }
    return out;
}

} // namespace

void addSegment(KeyMap& map, std::uint32_t package, std::span<const dbpf::IndexEntry> entries, std::uint32_t type) {
    for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
        if (it->key.type == type) {
            map.try_emplace(mapKey(it->key.instance, it->key.instanceHigh), Location{package, *it});
        }
    }
}

std::vector<fs::path> soundPackageOrder(const fs::path& installRoot) {
    auto products = content::inGameOrder(content::findProducts(installRoot));
    std::reverse(products.begin(), products.end());
    std::vector<std::map<std::string, fs::path>> packages;
    std::vector<fs::path> out;
    std::set<fs::path> taken;
    // Sound in the game's language, such as songs sung in it, wins over the shared sound.
    const std::string_view language = paths::languageName(str::textLanguage());
    for (const auto& product : products) {
        const fs::path data = dataFolder(product);
        if (data.empty() || language.empty()) {
            continue;
        }
        std::vector<fs::path> local;
        std::error_code error;
        for (const auto& item : fs::directory_iterator(paths::anyCase(data / "Res" / "Locale" / std::string(language) / "Sound"), error)) {
            if (item.is_regular_file() && lower(item.path().extension().string()) == ".package") {
                local.push_back(item.path());
            }
        }
        std::sort(local.begin(), local.end());
        for (const auto& path : local) {
            if (taken.insert(path).second) {
                out.push_back(path);
            }
        }
    }
    for (const auto& product : products) {
        const fs::path data = dataFolder(product);
        packages.push_back(data.empty() ? std::map<std::string, fs::path>{} : productPackages(data));
        if (data.empty()) {
            continue;
        }
        for (const auto& named : namedSegments(data)) {
            const auto it = packages.back().find(named);
            if (it != packages.back().end() && taken.insert(it->second).second) {
                out.push_back(it->second);
            }
        }
    }
    for (const auto& product : packages) {
        for (const auto& [name, path] : product) {
            if (taken.insert(path).second) {
                out.push_back(path);
            }
        }
    }
    if (out.size() > kMaxPackages) {
        out.resize(kMaxPackages);
    }
    return out;
}

void Bank::addDownloads(const fs::path& installRoot, std::span<const fs::path> downloads, KeyMap& definitions, KeyMap& hitLists) {
    struct Opened {
        std::unique_ptr<dbpf::Package> package;
        fs::path path;
    };
    std::vector<Opened> opened;
    // Every record adds to one list of groups, so a download may use a group that only the game or
    // another download lists.
    std::set<std::uint32_t> tracks, samples;
    const auto list = [&](const SoundGroups& groups) {
        tracks.insert(groups.tracks.begin(), groups.tracks.end());
        samples.insert(groups.samples.begin(), groups.samples.end());
    };
    for (auto path = downloads.rbegin(); path != downloads.rend() && opened.size() < kMaxPackages; ++path) {
        try {
            auto package = std::make_unique<dbpf::Package>(*path);
            std::size_t records = 0;
            SoundGroups own;
            for (const dbpf::IndexEntry& entry : package->entries()) {
                if (entry.key.type == kSample && entry.key.group == kAudioRecordGroup && isSmall(entry) && records < kMaxRecords) {
                    ++records;
                    const auto text = package->read(entry);
                    addSoundGroups(own, {reinterpret_cast<const char*>(text.data()), text.size()});
                }
            }
            package->close();
            if (records > 0) {
                list(own);
                opened.push_back({std::move(package), *path});
            }
        } catch (const std::exception& ex) {
            diag::warnOnce("sounds of " + utf8Name(path->filename()) + ": " + ex.what());
        }
    }
    if (opened.empty()) {
        return;
    }
    SoundGroups game;
    for (const auto& product : content::findProducts(installRoot)) {
        if (const fs::path data = dataFolder(product); !data.empty()) {
            for (const auto& ini : audioInis(data, "tsaudio")) {
                addSoundGroups(game, readSmallFile(ini));
            }
        }
    }
    list(game);
    const std::size_t samplesBefore = samples_.size();
    for (auto& [package, path] : opened) {
        std::vector<dbpf::IndexEntry> entries;
        std::size_t trackResources = 0;
        for (const dbpf::IndexEntry& entry : package->entries()) {
            const dbpf::ResourceKey key = content::packageKey(path, entry.key);
            const bool sample = key.type == kSample && samples.contains(key.group);
            const bool track = (key.type == kHitList || key.type == kTrackSettings) && tracks.contains(key.group) && isSmall(entry);
            if (sample || (track && trackResources++ < kMaxDownloadTracks)) {
                entries.push_back(entry);
            }
        }
        const auto index = static_cast<std::uint32_t>(packages_.size());
        addSamples(index, entries);
        addSegment(hitLists, index, entries, kHitList);
        addSegment(definitions, index, entries, kTrackSettings);
        package->forgetEntries();
        packages_.push_back(std::move(package));
    }
    diag::info("sounds: " + std::to_string(samples_.size() - samplesBefore) + " samples from " + std::to_string(opened.size()) + " packages of Downloads");
}

void Bank::load(const fs::path& installRoot, std::span<const fs::path> downloads) {
    KeyMap definitions, hitLists;
    for (const auto& path : soundPackageOrder(installRoot)) {
        try {
            auto package = std::make_unique<dbpf::Package>(path);
            if (package->appleDouble()) {
                continue;
            }
            const auto index = static_cast<std::uint32_t>(packages_.size());
            addSamples(index, package->entries());
            addSongs(index, package->entries());
            addCategories(*package, package->entries());
            addSegment(hitLists, index, package->entries(), kHitList);
            addSegment(definitions, index, package->entries(), kTrackSettings);
            addSegment(propertySets_, index, package->entries(), kPropertySet);
            package->forgetEntries();
            packages_.push_back(std::move(package));
        } catch (const std::exception& ex) {
            diag::warnOnce("sound package " + path.filename().string() + ": " + ex.what());
        }
    }
    gamePackages_ = packages_.size();
    addDownloads(installRoot, downloads, definitions, hitLists);
    readTracks(definitions, hitLists);
    readPropertySets();
    readAmbience();
    loadTitles(installRoot);
    for (auto& package : packages_) {
        package->close();
    }
}

std::vector<std::uint8_t> Bank::read(const Location& location) {
    const std::lock_guard lock(readMutex_);
    try {
        auto& package = *packages_[location.package];
        auto bytes = package.read(location.entry);
        // There can be more of these than files that may be open at once.
        if (fromDownloads(location)) {
            package.close();
        }
        return bytes;
    } catch (const std::exception& ex) {
        diag::warnOnce(std::string("sound resource: ") + ex.what());
        return {};
    }
}

void Bank::readTracks(const KeyMap& definitions, const KeyMap& hitLists) {
    // A track is a settings resource, a hit list, or both under one key.
    std::vector<std::pair<std::uint64_t, std::uint32_t>> keys;  // key, first package holding it
    keys.reserve(hitLists.size() + definitions.size());
    for (const auto& [key, at] : hitLists) {
        keys.emplace_back(key, at.package);
    }
    for (const auto& [key, at] : definitions) {
        if (!hitLists.contains(key)) {
            keys.emplace_back(key, at.package);
        }
    }
    // Read package by package, so each file is read front to back once.
    std::sort(keys.begin(), keys.end(), [](const auto& a, const auto& b) { return a.second != b.second ? a.second < b.second : a.first < b.first; });
    std::unordered_map<std::uint32_t, std::uint64_t> listsByInstance;
    for (const auto& [key, at] : hitLists) {
        const auto [kept, added] = listsByInstance.try_emplace(static_cast<std::uint32_t>(key), key);
        if (!added) {
            const auto order = [&](std::uint64_t k) { return std::pair(fromDownloads(hitLists.at(k)), k); };
            kept->second = std::min(kept->second, key, [&](std::uint64_t a, std::uint64_t b) { return order(a) < order(b); });
        }
    }
    // The list a track's settings name wins over the one under its own key. Without an instance high
    // any list of that instance will do.
    const auto listOf = [&](std::uint64_t own, const SampleKey& named) {
        const std::uint64_t key = named.instance == 0 ? own : mapKey(named.instance, named.instanceHigh);
        if (named.instance != 0 && named.instanceHigh == 0) {
            if (const auto it = listsByInstance.find(named.instance); it != listsByInstance.end()) {
                return hitLists.find(it->second);
            }
        }
        return hitLists.find(key);
    };
    tracks_.reserve(keys.size());
    for (const auto& [key, package] : keys) {
        Track track;
        if (const auto it = definitions.find(key); it != definitions.end()) {
            try {
                track.settings = trackSettings(propset::parse(read(it->second)));
            } catch (const std::exception&) {
            }
        }
        if (const auto it = listOf(key, track.settings.hitList); it != hitLists.end()) {
            const auto samples = hitListSamples(read(it->second));
            if (sampleLists_.size() + samples.size() <= kMaxSampleListEntries) {
                track.firstSample = static_cast<std::uint32_t>(sampleLists_.size());
                track.sampleCount = static_cast<std::uint32_t>(samples.size());
                sampleLists_.insert(sampleLists_.end(), samples.begin(), samples.end());
            }
        }
        tracks_.emplace(key, track);
        firstOfInstance_.try_emplace(static_cast<std::uint32_t>(key), key);
    }
    findNamedByInstance();
}

void Bank::findNamedByInstance() {
    struct High {
        std::uint32_t value = 0;
        bool ofGame = false;  // the game's own sample wins over one of Downloads
    };
    std::unordered_map<std::uint32_t, High> highs;
    for (const SampleKey& sample : sampleLists_) {
        if (sample.instanceHigh == 0) {
            highs.try_emplace(sample.instance);
        }
    }
    if (highs.empty()) {
        return;
    }
    for (const auto& [key, location] : samples_) {
        if (const auto it = highs.find(location.entry.key.instance); it != highs.end() && !(it->second.ofGame && fromDownloads(location))) {
            it->second = {location.entry.key.instanceHigh, !fromDownloads(location)};
        }
    }
    for (SampleKey& sample : sampleLists_) {
        if (sample.instanceHigh == 0) {
            sample.instanceHigh = highs.at(sample.instance).value;
        }
    }
}

std::map<std::string, std::string> Bank::propertySet(SoundKey key) {
    const auto it = propertySets_.find(mapKey(key.instance, key.instanceHigh));
    if (it == propertySets_.end()) {
        return {};
    }
    try {
        return propset::parse(read(it->second));
    } catch (const std::exception&) {
        return {};
    }
}

void Bank::addSamples(std::uint32_t package, std::span<const dbpf::IndexEntry> entries) {
    for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
        if (it->key.type != kSample) {
            continue;
        }
        const auto [kept, added] = samples_.try_emplace(mapKey(it->key.instance, it->key.instanceHigh), Location{package, *it});
        if (!added && kept->second.entry.key.group != it->key.group) {
            sameKeySamples_.push_back({package, *it});
        }
    }
}

void Bank::readAmbience() {
    constexpr std::size_t kMaxLayers = 1024;
    constexpr std::uint32_t kAmbienceHigh = 0x414D4249;
    auto system = propertySet(kAmbienceSystem);
    ambience_.searchRadius = readAmbienceCurve(system["LotAmbienceZoomRadiusCurve"]);
    ambience_.neighborhoodRadius = readAmbienceCurve(system["NHAmbienceZoomRadiusCurve"]);
    ambience_.insideRadius = readAmbienceCurve(system["InsideAmbienceZoomRadiusCurve"]);
    std::set<std::uint32_t> groups;
    std::istringstream names(system["LayerIds"]);
    for (std::string name; ambience_.layers.size() < kMaxLayers && std::getline(names, name, ',');) {
        // Layer names are hashed as written, not in lowercase.
        const auto properties = propertySet({0xFF000000u | hash::crc24(name), hash::crc32(lower(name))});
        if (properties.empty()) {
            continue;  // the list names a few layers the game doesn't have
        }
        ambience_.layers.push_back(readAmbienceLayer(properties));
        groups.insert(ambience_.layers.back().scoreGroup);
    }
    for (const Location& sample : sameKeySamples_) {
        const auto& key = sample.entry.key;
        const std::pair place{key.group, mapKey(key.instance, key.instanceHigh)};
        if (!groups.contains(key.group) || ambientSamples_.contains(place)) {
            continue;
        }
        const SampleKey own{static_cast<std::uint32_t>(ambientSamples_.size()), kAmbienceHigh};
        ambientSamples_.emplace(place, own);
        samples_[mapKey(own.instance, own.instanceHigh)] = sample;
    }
    sameKeySamples_ = {};
}

std::optional<SampleKey> Bank::ambientSample(std::uint32_t group, std::string_view file) const {
    const SoundKey key = soundKey(file.substr(0, file.rfind('.')));
    const std::uint64_t at = mapKey(key.instance, key.instanceHigh);
    if (const auto it = ambientSamples_.find({group, at}); it != ambientSamples_.end()) {
        return it->second;
    }
    const auto it = samples_.find(at);
    if (it == samples_.end() || it->second.entry.key.group != group) {
        return std::nullopt;
    }
    return SampleKey{key.instance, key.instanceHigh};
}

std::optional<AmbientScore> Bank::ambientScore(std::uint32_t group, std::string_view name) {
    const auto key = ambientSample(group, name);
    if (!key) {
        return std::nullopt;
    }
    const auto text = readSample(*key);
    return readAmbientScore({reinterpret_cast<const char*>(text.data()), text.size()});
}

// A song's key is only unique within its group: one of the Pop songs shares its key with a text file in
// another group. So each song gets a key of its own, which readSample finds like any sample.
void Bank::addSongs(std::uint32_t package, std::span<const dbpf::IndexEntry> entries) {
    constexpr std::uint32_t kSongHigh = 0x4D555349;
    for (const dbpf::IndexEntry& entry : entries) {
        // The music groups are name hashes, which carry 0xFF in their top byte.
        if (entry.key.type != kSample || (entry.key.group >> 24) != 0xFF) {
            continue;
        }
        // A song a package earlier in the order already holds stays as it was.
        if (!songSeen_.emplace(entry.key.group, entry.key.instance, entry.key.instanceHigh).second) {
            continue;
        }
        const SampleKey own{static_cast<std::uint32_t>(0xFE000000u | songCount_++), kSongHigh};
        samples_[mapKey(own.instance, own.instanceHigh)] = Location{package, entry};
        songIds_[mapKey(own.instance, own.instanceHigh)] = {entry.key.instance, entry.key.instanceHigh};
        songsByIds_.try_emplace(mapKey(entry.key.instance, entry.key.instanceHigh), own);
        songs_[entry.key.group].push_back(own);
    }
}

CustomSong playerSongIds(std::string_view name) {
    constexpr std::size_t kDigits = 8;
    if (name.size() >= kDigits) {
        for (const std::string_view part : {name.substr(name.size() - kDigits), name.substr(0, kDigits)}) {
            std::uint32_t number = 0;
            const auto [end, error] = std::from_chars(part.data(), part.data() + part.size(), number, 16);
            if (error == std::errc() && end == part.data() + part.size()) {
                if (number != 0) {
                    return {number, 0};
                }
                break;
            }
        }
    }
    return {0xFF000000u | hash::crc24(name), hash::crc32(lower(name))};
}

std::vector<fs::path> folderSongFiles(const fs::path& folder) {
    // Limits so a strange folder can't fill memory.
    constexpr std::uintmax_t kMaxSongBytes = 128u << 20;
    constexpr std::size_t kMaxFolderSongs = 4096;
    std::vector<fs::path> files;
    std::error_code error;
    for (fs::directory_iterator it(folder, error), end; !error && it != end && files.size() < kMaxFolderSongs; it.increment(error)) {
        std::error_code fileError;
        const std::string extension = lower(utf8Name(it->path().extension()));
        if ((extension == ".mp3" || extension == ".wav") && it->is_regular_file(fileError) &&
            it->file_size(fileError) <= kMaxSongBytes) {
            files.push_back(it->path());
        }
    }
    // The directory's order is the file system's, so a station would play in another order on each machine.
    std::sort(files.begin(), files.end());
    return files;
}

void Bank::addFolderSongs(const fs::path& root) {
    constexpr std::uint32_t kSongHigh = 0x4D555349;
    std::error_code error;
    for (fs::directory_iterator it(root, error), end; !error && it != end; it.increment(error)) {
        std::error_code folderError;
        if (!it->is_directory(folderError)) {
            continue;
        }
        // Only a folder named after a music category is a station.
        const std::string station = lower(utf8Name(it->path().filename()));
        if (std::none_of(categories_.begin(), categories_.end(), [&](const Category& c) { return lower(c.first) == station; })) {
            continue;
        }
        const std::uint32_t group = soundKey(station).instance;
        for (const fs::path& file : folderSongFiles(it->path())) {
            const std::string title = utf8Name(file.stem());
            const CustomSong id = playerSongIds(title);
            const SampleKey own{static_cast<std::uint32_t>(0xFE000000u | songCount_++), kSongHigh};
            files_[mapKey(own.instance, own.instanceHigh)] = file;
            songIds_[mapKey(own.instance, own.instanceHigh)] = id;
            songsByIds_.try_emplace(mapKey(id.id1, id.id2), own);
            fileTitles_.try_emplace(id.id1, title);
            songs_[group].push_back(own);
        }
    }
}

std::optional<SampleKey> Bank::findSong(std::uint32_t id1, std::uint32_t id2) const {
    const auto it = songsByIds_.find(mapKey(id1, id2));
    return it == songsByIds_.end() ? std::nullopt : std::optional<SampleKey>(it->second);
}

std::uint32_t Bank::songId(SampleKey song) const {
    return songIds(song).id1;
}

CustomSong Bank::songIds(SampleKey song) const {
    const auto it = songIds_.find(mapKey(song.instance, song.instanceHigh));
    return it == songIds_.end() ? CustomSong{} : it->second;
}

std::string Bank::songTitle(std::uint32_t id, std::uint8_t language) const {
    if (const std::string* title = titles_.title(id, language)) {
        return *title;
    }
    const auto own = fileTitles_.find(id);
    return own == fileTitles_.end() ? std::string() : own->second;
}

// Every package that lists categories adds its own, so the lists are joined, not replaced. They keep
// the order the list holds them in, which is the order the stereo's stations show in Audio Options.
void Bank::addCategories(dbpf::Package& package, std::span<const dbpf::IndexEntry> entries) {
    for (const dbpf::IndexEntry& entry : entries) {
        if (entry.key.type != kPropertySet || entry.key.instance != kMusicCategories.instance || entry.key.instanceHigh != kMusicCategories.instanceHigh) {
            continue;
        }
        try {
            for (const auto& [name, list] : propset::parseInOrder(package.read(entry))) {
                if (std::any_of(categories_.begin(), categories_.end(), [&](const Category& c) { return c.first == name; })) {
                    continue;
                }
                std::vector<std::string> stations;
                for (std::size_t from = 0; from <= list.size();) {
                    const std::size_t comma = std::min(list.find(',', from), list.size());
                    if (comma > from) {
                        stations.push_back(list.substr(from, comma - from));
                    }
                    from = comma + 1;
                }
                categories_.emplace_back(name, std::move(stations));
            }
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("music categories: ") + ex.what());
        }
        return;
    }
}

// Each product's MusicTitles.package. Every table of every product is read, as a song's title may
// sit in a table of another product than its station's.
void Bank::loadTitles(const fs::path& installRoot) {
    auto products = content::inGameOrder(content::findProducts(installRoot));
    std::reverse(products.begin(), products.end());
    for (const auto& product : products) {
        const fs::path data = dataFolder(product);
        std::error_code error;
        const fs::path path = paths::anyCase(data / "Res" / "Text" / "MusicTitles.package");
        if (data.empty() || !fs::is_regular_file(path, error)) {
            continue;
        }
        try {
            dbpf::Package package(path);
            for (const dbpf::IndexEntry& entry : package.entries()) {
                if (entry.key.type == types::kStringTable) {
                    titles_.add(str::parse(package.read(entry)));
                }
            }
        } catch (const std::exception& ex) {
            diag::warnOnce("music titles " + path.string() + ": " + ex.what());
        }
    }
}

std::span<const SampleKey> Bank::songs(std::string_view category) const {
    const auto it = songs_.find(soundKey(category).instance);
    return it == songs_.end() ? std::span<const SampleKey>{} : std::span<const SampleKey>(it->second);
}

void Bank::readPropertySets() {
    for (const auto& [event, list] : propertySet(soundKey("events"))) {
        const SoundKey key = soundKey(event);
        eventMasks_[mapKey(key.instance, key.instanceHigh)] = modifierMask(list);
    }
    aliases_ = aliasMap(propertySet(soundKey("aliases")));
    constexpr std::array<const char*, 10> kSkills{"Cleaning", "Cooking", "Social", "Repair", "Gardening",
                                                  "Music", "Creative", "Literacy", "Physical", "Logic"};
    const auto ranges = propertySet(kNumberWords);
    for (std::size_t i = 0; i < kSkills.size(); ++i) {
        if (const auto it = ranges.find(kSkills[i]); it != ranges.end()) {
            skillWords_[i] = numberWords(it->second);
        }
    }
    stitchers_ = propertySet(kStitcherTuning)["Stitchers"];
    readManagerTuning(propertySet(kManagerTuning), tuning_);
    readListenerTuning(propertySet(kListenerTuning), tuning_);
    readDippingTuning(propertySet(kDippingTuning), tuning_);
    readMusicTuning(propertySet(kMusicTuning), tuning_);
}

const Bank::Track* Bank::track(SoundKey key) const {
    std::uint64_t at = mapKey(key.instance, key.instanceHigh);
    if (key.instanceHigh == 0 && !tracks_.contains(at)) {
        const auto first = firstOfInstance_.find(key.instance);
        if (first == firstOfInstance_.end()) {
            return nullptr;
        }
        at = first->second;
    }
    const auto it = tracks_.find(at);
    return it == tracks_.end() ? nullptr : &it->second;
}

std::span<const SampleKey> Bank::samples(const Track& track) const {
    return std::span<const SampleKey>(sampleLists_).subspan(track.firstSample, track.sampleCount);
}

std::vector<std::uint8_t> Bank::readSample(SampleKey key) {
    if (const auto file = files_.find(mapKey(key.instance, key.instanceHigh)); file != files_.end()) {
        std::ifstream in(file->second, std::ios::binary);
        return std::vector<std::uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    }
    const auto it = samples_.find(mapKey(key.instance, key.instanceHigh));
    return it == samples_.end() ? std::vector<std::uint8_t>{} : read(it->second);
}

std::uint32_t Bank::listedMask(std::string_view event) const {
    const SoundKey key = soundKey(event);
    const auto it = eventMasks_.find(mapKey(key.instance, key.instanceHigh));
    return it == eventMasks_.end() ? 0 : it->second;
}

} // namespace ts2::audio
