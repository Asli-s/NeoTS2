#include "scene/imposter_cache.hpp"

#include "diag/log.hpp"
#include "formats/dbpf.hpp"
#include "formats/world_db.hpp"
#include "scene/season_look.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <fstream>
#include <system_error>
#include <vector>

namespace ts2::scene {

namespace {

constexpr std::array<char, 8> kMagic{'N', 'E', 'O', 'I', 'M', 'P', 'S', 'T'};
// Raised whenever the bake draws differently, so that older pictures are made again.
constexpr std::uint32_t kVersion = 11;
// Limits that keep a broken file from asking for much: more textures than a lot's imposter has,
// longer names, or sides past what High draws.
constexpr std::uint32_t kMostTextures = 512;
constexpr std::size_t kLongestName = 64;
constexpr std::uint32_t kLargestSide = 2048;
// And for a layout: more parts, numbers in a part or objects than a full lot comes near.
constexpr std::uint32_t kMostParts = 512;
constexpr std::uint32_t kMostNumbers = 1u << 22;
constexpr std::uint32_t kMostObjects = 1u << 14;
constexpr std::uint32_t kMostColours = 64;

constexpr std::uint32_t kGmdc = 0xAC4F8687, kTxtr = 0x1C4A276C;

std::size_t dxt5Bytes(std::uint32_t width, std::uint32_t height) {
    return std::size_t{(width + 3) / 4} * ((height + 3) / 4) * 16;
}

template <typename T>
bool readValue(std::istream& in, T& value) {
    return static_cast<bool>(in.read(reinterpret_cast<char*>(&value), sizeof value));
}

template <typename T>
void writeValue(std::ostream& out, const T& value) {
    out.write(reinterpret_cast<const char*>(&value), sizeof value);
}

bool readText(std::istream& in, std::string& text) {
    std::uint8_t length = 0;
    if (!readValue(in, length)) {
        return false;
    }
    text.resize(length);
    return static_cast<bool>(in.read(text.data(), length));
}

void writeText(std::ostream& out, const std::string& text) {
    writeValue(out, static_cast<std::uint8_t>(text.size()));
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
}

template <typename T>
bool readNumbers(std::istream& in, std::vector<T>& numbers) {
    std::uint32_t count = 0;
    if (!readValue(in, count) || count > kMostNumbers) {
        return false;
    }
    numbers.resize(count);
    return static_cast<bool>(in.read(reinterpret_cast<char*>(numbers.data()), static_cast<std::streamsize>(count * sizeof(T))));
}

template <typename T>
void writeNumbers(std::ostream& out, const std::vector<T>& numbers) {
    writeValue(out, static_cast<std::uint32_t>(numbers.size()));
    out.write(reinterpret_cast<const char*>(numbers.data()), static_cast<std::streamsize>(numbers.size() * sizeof(T)));
}

bool readPart(std::istream& in, LotImposter::Part& part) {
    using Kind = PaintedTerrain::ImposterPart::Kind;
    std::uint8_t kind = 0;
    if (!readValue(in, kind) || kind > static_cast<std::uint8_t>(Kind::Roof) ||
        !readText(in, part.texture) || !readText(in, part.lightMap) || !readValue(in, part.lightMapTint) || !readNumbers(in, part.vertices) ||
        !readNumbers(in, part.indices)) {
        return false;
    }
    part.kind = static_cast<Kind>(kind);
    const std::size_t corners = part.vertices.size() / 7;
    return part.vertices.size() % 7 == 0 && part.indices.size() % 3 == 0 &&
           std::all_of(part.indices.begin(), part.indices.end(), [&](std::uint32_t i) { return i < corners; });
}

bool readObject(std::istream& in, ImposterObject& object) {
    std::uint32_t colours = 0;
    if (!readText(in, object.model) || !readValue(in, object.place.m) || !readValue(in, colours) || colours > kMostColours) {
        return false;
    }
    object.overrides.resize(colours);
    return std::all_of(object.overrides.begin(), object.overrides.end(), [&](auto& colour) { return readText(in, colour.material) && readText(in, colour.group); });
}

bool readLayout(std::istream& in, DrawnImposter& drawn) {
    std::uint32_t parts = 0, objects = 0;
    if (!readValue(in, parts) || parts > kMostParts) {
        return false;
    }
    drawn.layout.emplace().parts.resize(parts);
    if (!std::all_of(drawn.layout->parts.begin(), drawn.layout->parts.end(), [&](auto& part) { return readPart(in, part); }) || !readValue(in, objects) ||
        objects > kMostObjects) {
        return false;
    }
    drawn.objects.resize(objects);
    return std::all_of(drawn.objects.begin(), drawn.objects.end(), [&](auto& object) { return readObject(in, object); });
}

void writeLayout(std::ostream& out, const DrawnImposter& drawn) {
    writeValue(out, static_cast<std::uint32_t>(drawn.layout->parts.size()));
    for (const auto& part : drawn.layout->parts) {
        writeValue(out, static_cast<std::uint8_t>(part.kind));
        writeText(out, part.texture);
        writeText(out, part.lightMap);
        writeValue(out, part.lightMapTint);
        writeNumbers(out, part.vertices);
        writeNumbers(out, part.indices);
    }
    writeValue(out, static_cast<std::uint32_t>(drawn.objects.size()));
    for (const auto& object : drawn.objects) {
        writeText(out, object.model);
        writeValue(out, object.place.m);
        writeValue(out, static_cast<std::uint32_t>(object.overrides.size()));
        for (const auto& colour : object.overrides) {
            writeText(out, colour.material);
            writeText(out, colour.group);
        }
    }
}

// Whether a layout stays within what readLayout takes back.
bool canKeep(const DrawnImposter& drawn) {
    constexpr std::size_t kLongestText = 255;
    const auto fits = [](const std::string& text) { return text.size() <= kLongestText; };
    return drawn.layout->parts.size() <= kMostParts && drawn.objects.size() <= kMostObjects &&
           std::all_of(drawn.layout->parts.begin(), drawn.layout->parts.end(), [&](const auto& part) {
               return fits(part.texture) && fits(part.lightMap) && part.vertices.size() <= kMostNumbers && part.indices.size() <= kMostNumbers;
           }) &&
           std::all_of(drawn.objects.begin(), drawn.objects.end(), [&](const auto& object) {
               return fits(object.model) && object.overrides.size() <= kMostColours &&
                      std::all_of(object.overrides.begin(), object.overrides.end(), [&](const auto& colour) { return fits(colour.material) && fits(colour.group); });
           });
}

// Tells one imposter in a lot package from another: a number made from its pictures and mesh as they are
// stored, 0 when it has none.
std::uint64_t imposterStamp(dbpf::Package& package) {
    std::uint64_t stamp = 0;
    for (const auto& entry : package.entries()) {
        if (entry.key.type != kGmdc && entry.key.type != kTxtr) {
            continue;
        }
        // Entries may come in any order, so each has a number of its own and they are added up.
        std::uint64_t own = 0xCBF29CE484222325ull ^ entry.key.instance;
        for (const std::uint8_t byte : package.read(entry)) {
            own = (own ^ byte) * 0x100000001B3ull;
        }
        stamp += own;
    }
    return stamp;
}

std::filesystem::path noteFile(const std::filesystem::path& cacheFolder, const std::filesystem::path& lotPackage) {
    return cacheFolder / (lotPackage.stem().native() + std::filesystem::path(".outdated").native());
}

} // namespace

std::optional<ImposterCacheKey> imposterCacheKey(const std::filesystem::path& lotPackage, const SeasonLook& season) {
    std::error_code error;
    const auto size = std::filesystem::file_size(lotPackage, error);
    if (error) {
        return std::nullopt;
    }
    const auto time = std::filesystem::last_write_time(lotPackage, error);
    if (error) {
        return std::nullopt;
    }
    return ImposterCacheKey{size, static_cast<std::int64_t>(time.time_since_epoch().count()), seasonNumber(season)};
}

std::filesystem::path imposterCacheFile(const std::filesystem::path& cacheFolder, const std::filesystem::path& lotPackage) {
    return cacheFolder / (lotPackage.stem().native() + std::filesystem::path(".neoimposter").native());
}

std::optional<DrawnImposter> readImposterCache(const std::filesystem::path& file, const ImposterCacheKey& key) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    std::array<char, 8> magic{};
    std::uint32_t version = 0, count = 0;
    ImposterCacheKey saved;
    if (!in.read(magic.data(), magic.size()) || magic != kMagic || !readValue(in, version) || version != kVersion ||
        !readValue(in, saved.packageSize) || !readValue(in, saved.packageTime) || !readValue(in, saved.season) || !(saved == key) || !readValue(in, count) || count > kMostTextures) {
        return std::nullopt;
    }
    DrawnImposter out;
    for (std::uint32_t i = 0; i < count; ++i) {
        std::uint8_t length = 0;
        if (!readValue(in, length) || length == 0 || length > kLongestName) {
            return std::nullopt;
        }
        std::string name(length, '\0');
        Image image;
        std::uint32_t bytes = 0;
        if (!in.read(name.data(), length) || !readValue(in, image.width) || !readValue(in, image.height) || !readValue(in, image.blockFormat) ||
            !readValue(in, bytes) || image.width == 0 || image.height == 0 || image.width > kLargestSide || image.height > kLargestSide ||
            image.blockFormat != kDxt5 || bytes != dxt5Bytes(image.width, image.height)) {
            return std::nullopt;
        }
        std::vector<std::uint8_t> blocks(bytes);
        if (!in.read(reinterpret_cast<char*>(blocks.data()), bytes)) {
            return std::nullopt;
        }
        image.blockLevels.push_back(std::move(blocks));
        out.pictures[std::move(name)] = std::move(image);
    }
    std::uint8_t laidOut = 0;
    if (!readValue(in, laidOut) || (laidOut != 0 && !readLayout(in, out))) {
        return std::nullopt;
    }
    return out;
}

bool writeImposterCache(const std::filesystem::path& file, const ImposterCacheKey& key, const DrawnImposter& drawn) {
    const auto& pictures = drawn.pictures;
    if (pictures.size() > kMostTextures || (drawn.layout && !canKeep(drawn))) {
        return false;
    }
    for (const auto& [name, image] : pictures) {
        if (name.empty() || name.size() > kLongestName || image.blockFormat != kDxt5 || image.blockLevels.empty() || image.width > kLargestSide ||
            image.height > kLargestSide || image.blockLevels.front().size() != dxt5Bytes(image.width, image.height)) {
            return false;
        }
    }
    std::error_code error;
    std::filesystem::create_directories(file.parent_path(), error);
    // Written beside it first, so that a run stopped halfway leaves no broken file in its place.
    // Two bakers may finish the same lot, so each writes its own.
    static std::atomic<std::uint32_t> writes{0};
    std::filesystem::path writing = file;
    writing += "." + std::to_string(writes.fetch_add(1)) + ".writing";
    {
        std::ofstream out(writing, std::ios::binary | std::ios::trunc);
        if (!out) {
            return false;
        }
        out.write(kMagic.data(), kMagic.size());
        writeValue(out, kVersion);
        writeValue(out, key.packageSize);
        writeValue(out, key.packageTime);
        writeValue(out, key.season);
        writeValue(out, static_cast<std::uint32_t>(pictures.size()));
        for (const auto& [name, image] : pictures) {
            writeValue(out, static_cast<std::uint8_t>(name.size()));
            out.write(name.data(), static_cast<std::streamsize>(name.size()));
            writeValue(out, image.width);
            writeValue(out, image.height);
            writeValue(out, image.blockFormat);
            writeValue(out, static_cast<std::uint32_t>(image.blockLevels.front().size()));
            out.write(reinterpret_cast<const char*>(image.blockLevels.front().data()), static_cast<std::streamsize>(image.blockLevels.front().size()));
        }
        writeValue(out, static_cast<std::uint8_t>(drawn.layout ? 1 : 0));
        if (drawn.layout) {
            writeLayout(out, drawn);
        }
        if (!out) {
            out.close();
            std::filesystem::remove(writing, error);
            return false;
        }
    }
    std::filesystem::rename(writing, file, error);
    if (error) {
        std::filesystem::remove(writing, error);
        return false;
    }
    return true;
}

void noteImposterOutdated(const std::filesystem::path& cacheFolder, const std::filesystem::path& lotPackage) {
    try {
        dbpf::Package package{lotPackage};
        std::error_code error;
        std::filesystem::create_directories(cacheFolder, error);
        std::ofstream out(noteFile(cacheFolder, lotPackage), std::ios::binary | std::ios::trunc);
        writeValue(out, imposterStamp(package));
    } catch (const std::exception& ex) {
        diag::warning("a changed lot keeps its old look in the neighborhood: " + std::string(ex.what()));
    }
}

bool imposterOutdated(const std::filesystem::path& cacheFolder, const std::filesystem::path& lotPackage) {
    try {
        dbpf::Package package{lotPackage};
        const auto has = [&](std::uint32_t type) {
            return std::any_of(package.entries().begin(), package.entries().end(), [&](const auto& entry) { return entry.key.type == type; });
        };
        if (!has(kGmdc)) {
            return has(worlddb::kType);
        }
        std::ifstream in(noteFile(cacheFolder, lotPackage), std::ios::binary);
        std::uint64_t noted = 0;
        return in && readValue(in, noted) && noted == imposterStamp(package);
    } catch (const std::exception&) {
        return false;  // whoever shows the lot reports it
    }
}

} // namespace ts2::scene
