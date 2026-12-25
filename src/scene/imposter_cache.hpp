// Lot imposters NeoTS2 drew itself, kept between runs, a file per lot in its cache folder (never in the
// saves).
#pragma once

#include "scene/imposters.hpp"
#include "scene/scene.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>

namespace ts2::scene {

struct SeasonLook;

// What a lot's pictures were made from: its lot package as it was, in the season it was. Pictures made from another state
// of the package, or by another version of the bake, are made again.
struct ImposterCacheKey {
    std::uint64_t packageSize = 0;
    std::int64_t packageTime = 0;  // the package's last write, in the file clock's ticks
    std::int32_t season = 0;       // the season its plants wear (see seasonNumber)
    bool operator==(const ImposterCacheKey&) const = default;
};

// The key of a lot package as it is now. Nullopt when it can't be read.
std::optional<ImposterCacheKey> imposterCacheKey(const std::filesystem::path& lotPackage, const SeasonLook& season);

// The file a lot's pictures are kept in: <cache>/<lot package's name>.neoimposter.
std::filesystem::path imposterCacheFile(const std::filesystem::path& cacheFolder, const std::filesystem::path& lotPackage);

// Reads a lot's imposter (its pictures as DXT5 blocks), when the file holds it for `key`. Nullopt when
// it is missing, made for something else, or broken.
std::optional<DrawnImposter> readImposterCache(const std::filesystem::path& file, const ImposterCacheKey& key);

// Writes a lot's imposter, each picture with its DXT5 blocks, replacing the file whole. False when it
// can't.
bool writeImposterCache(const std::filesystem::path& file, const ImposterCacheKey& key, const DrawnImposter& drawn);

// Notes in the cache folder that a lot was changed and saved, so the imposter its package holds shows it
// as it was before. The note counts until the package gets another imposter, as when the original game
// saves the lot.
void noteImposterOutdated(const std::filesystem::path& cacheFolder, const std::filesystem::path& lotPackage);
// Whether a lot's imposter has to be laid out from the lot itself: it is noted as outdated, or the
// package holds none though the lot has been entered.
bool imposterOutdated(const std::filesystem::path& cacheFolder, const std::filesystem::path& lotPackage);

} // namespace ts2::scene
