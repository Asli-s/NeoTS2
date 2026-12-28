#include "scene/house_light.hpp"

#include "diag/log.hpp"
#include "formats/qfs.hpp"

#include <algorithm>
#include <chrono>
#include <array>
#include <atomic>
#include <cctype>
#include <exception>
#include <format>
#include <fstream>
#include <iterator>
#include <set>
#include <system_error>

namespace ts2::scene {

namespace {

constexpr std::array<std::uint8_t, 8> kMagic{'N', 'E', 'O', 'H', 'L', 'I', 'T', 'E'};
constexpr std::uint32_t kVersion = 1;
constexpr const char* kExtension = ".neolight";
// Limits for broken files, above what a full lot comes near.
constexpr std::uint32_t kMostMaps = 4096, kMostLevels = 16, kLargestSide = 4096, kMostText = 1u << 20;
constexpr std::uint32_t kMostBlock = 1u << 28;
constexpr std::size_t kMostUnpacked = std::size_t{1} << 29;
constexpr std::uintmax_t kMostFile = 1u << 28;

void put32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    for (int i = 0; i < 4; ++i) {
        out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
    }
}

void putBlock(std::vector<std::uint8_t>& out, std::span<const std::uint8_t> bytes) {
    std::vector<std::uint8_t> packed;
    if (!bytes.empty() && bytes.size() <= qfs::kMaxInput) {
        packed = qfs::compress(bytes);
    }
    const bool smaller = !packed.empty() && packed.size() < bytes.size();
    put32(out, static_cast<std::uint32_t>(bytes.size()));
    put32(out, smaller ? static_cast<std::uint32_t>(packed.size()) : 0);
    if (smaller) {
        out.insert(out.end(), packed.begin(), packed.end());
    } else {
        out.insert(out.end(), bytes.begin(), bytes.end());
    }
}

class Cursor {
public:
    explicit Cursor(std::span<const std::uint8_t> bytes) : bytes_(bytes) {}

    bool ok() const { return ok_; }
    bool atEnd() const { return ok_ && at_ == bytes_.size(); }

    std::span<const std::uint8_t> take(std::size_t count) {
        if (!ok_ || count > bytes_.size() - at_) {
            ok_ = false;
            return {};
        }
        const auto part = bytes_.subspan(at_, count);
        at_ += count;
        return part;
    }

    std::uint32_t u32() {
        const auto part = take(4);
        std::uint32_t value = 0;
        for (std::size_t i = 0; i < part.size(); ++i) {
            value |= static_cast<std::uint32_t>(part[i]) << (8 * i);
        }
        return value;
    }

    std::uint32_t atMost(std::uint32_t most) {
        const std::uint32_t value = u32();
        ok_ = ok_ && value <= most;
        return ok_ ? value : 0;
    }

    std::vector<std::uint8_t> block(std::size_t wanted) {
        const std::uint32_t size = atMost(kMostBlock), packed = atMost(kMostBlock);
        if (size != wanted || size > kMostUnpacked - unpacked_) {
            ok_ = false;
        }
        const auto stored = take(packed != 0 ? packed : size);
        if (!ok_) {
            return {};
        }
        std::vector<std::uint8_t> out = packed != 0 ? qfs::decompress(stored) : std::vector<std::uint8_t>(stored.begin(), stored.end());
        if (out.size() != size) {
            ok_ = false;
            return {};
        }
        unpacked_ += size;
        return out;
    }

private:
    std::span<const std::uint8_t> bytes_;
    std::size_t at_ = 0;
    std::size_t unpacked_ = 0;
    bool ok_ = true;
};

std::size_t dxt5Bytes(std::uint32_t width, std::uint32_t height) { return std::size_t{(width + 3) / 4} * ((height + 3) / 4) * 16; }

bool canKeep(const Image& image) {
    if (image.width == 0 || image.height == 0 || image.width > kLargestSide || image.height > kLargestSide) {
        return false;
    }
    if (image.blockFormat == 0) {
        return image.rgba.size() == std::size_t{image.width} * image.height * 4 && image.smallerLevels.empty();
    }
    if (image.blockFormat != kDxt5 || image.blockLevels.empty() || image.blockLevels.size() > kMostLevels) {
        return false;
    }
    std::uint32_t w = image.width, h = image.height;
    for (const auto& level : image.blockLevels) {
        if (level.size() != dxt5Bytes(w, h)) {
            return false;
        }
        w = std::max(1u, w / 2);
        h = std::max(1u, h / 2);
    }
    return true;
}

Image readMap(Cursor& in) {
    Image image;
    image.width = in.atMost(kLargestSide);
    image.height = in.atMost(kLargestSide);
    const std::uint32_t levels = in.atMost(kMostLevels);
    if (levels == 0) {
        image.rgba = in.block(std::size_t{image.width} * image.height * 4);
        return image;
    }
    image.blockFormat = kDxt5;
    std::uint32_t w = image.width, h = image.height;
    for (std::uint32_t i = 0; i < levels && in.ok(); ++i) {
        image.blockLevels.push_back(in.block(dxt5Bytes(w, h)));
        w = std::max(1u, w / 2);
        h = std::max(1u, h / 2);
    }
    return image;
}

} // namespace

std::vector<int> houseLightImages(const Scene& scene) {
    std::set<int> images;
    for (const auto& instance : scene.instances) {
        for (const int image : {instance.lightMap, instance.incidenceMap}) {
            if (image >= 0 && static_cast<std::size_t>(image) < scene.images.size()) {
                images.insert(image);
            }
        }
    }
    return {images.begin(), images.end()};
}

std::vector<std::uint8_t> writeHouseLight(const HouseLight& light, std::string_view madeFrom) {
    const auto side = [](int value) { return value >= 0 && static_cast<std::uint32_t>(value) <= kLargestSide; };
    if (madeFrom.empty() || madeFrom.size() > kMostText || light.maps.size() > kMostMaps || !std::ranges::all_of(light.maps, canKeep) || !side(light.margin) ||
        !side(light.width) || !side(light.height) || light.sun.size() != static_cast<std::size_t>(light.width) * static_cast<std::size_t>(light.height)) {
        return {};
    }
    std::vector<std::uint8_t> out(kMagic.begin(), kMagic.end());
    put32(out, kVersion);
    put32(out, static_cast<std::uint32_t>(madeFrom.size()));
    out.insert(out.end(), madeFrom.begin(), madeFrom.end());
    for (const int value : {light.margin, light.width, light.height}) {
        put32(out, static_cast<std::uint32_t>(value));
    }
    putBlock(out, light.sun);
    put32(out, static_cast<std::uint32_t>(light.maps.size()));
    for (const Image& image : light.maps) {
        put32(out, image.width);
        put32(out, image.height);
        put32(out, static_cast<std::uint32_t>(image.blockLevels.size()));
        if (image.blockLevels.empty()) {
            putBlock(out, image.rgba);
        }
        for (const auto& level : image.blockLevels) {
            putBlock(out, level);
        }
    }
    return out;
}

std::optional<HouseLight> readHouseLight(std::span<const std::uint8_t> bytes, std::string_view madeFrom) {
    try {
        Cursor in(bytes);
        if (!std::ranges::equal(in.take(kMagic.size()), kMagic) || in.u32() != kVersion) {
            return std::nullopt;
        }
        const auto from = in.take(in.atMost(kMostText));
        if (!in.ok() || !std::ranges::equal(from, madeFrom, {}, [](std::uint8_t byte) { return static_cast<char>(byte); })) {
            return std::nullopt;
        }
        HouseLight out;
        for (int* value : {&out.margin, &out.width, &out.height}) {
            *value = static_cast<int>(in.atMost(kLargestSide));
        }
        out.sun = in.block(static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.height));
        const std::uint32_t maps = in.atMost(kMostMaps);
        for (std::uint32_t i = 0; i < maps && in.ok(); ++i) {
            out.maps.push_back(readMap(in));
        }
        if (!in.atEnd() || !std::ranges::all_of(out.maps, canKeep)) {
            return std::nullopt;
        }
        return out;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

std::filesystem::path houseLightFile(const std::filesystem::path& folder, const std::filesystem::path& lotPackage, std::string_view state, std::int32_t season) {
    std::string name = ".";
    // A lighting mod can name its states as it likes, so only what any file name takes is kept.
    std::ranges::copy_if(state.substr(0, 64), std::back_inserter(name), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0; });
    name += std::format(".{}{}", season, kExtension);
    std::filesystem::path file = folder / lotPackage.stem();
    file += name;
    return file;
}

std::optional<HouseLight> loadHouseLight(const std::filesystem::path& file, std::string_view madeFrom) {
    std::error_code error;
    const std::uintmax_t size = std::filesystem::file_size(file, error);
    if (error || size > kMostFile) {
        return std::nullopt;
    }
    std::optional<HouseLight> light;
    {
        std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
        std::ifstream in(file, std::ios::binary);
        if (!in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
            return std::nullopt;
        }
        light = readHouseLight(bytes, madeFrom);
    }
    if (light) {
        std::filesystem::last_write_time(file, std::filesystem::file_time_type::clock::now(), error);
    }
    return light;
}

bool houseLightKept(const std::filesystem::path& file, std::string_view madeFrom) {
    std::vector<std::uint8_t> start(kMagic.begin(), kMagic.end());
    put32(start, kVersion);
    put32(start, static_cast<std::uint32_t>(madeFrom.size()));
    start.insert(start.end(), madeFrom.begin(), madeFrom.end());
    std::vector<std::uint8_t> there(start.size());
    {
        std::ifstream in(file, std::ios::binary);
        if (!in.read(reinterpret_cast<char*>(there.data()), static_cast<std::streamsize>(there.size())) || there != start) {
            return false;
        }
    }
    std::error_code error;
    std::filesystem::last_write_time(file, std::filesystem::file_time_type::clock::now(), error);
    return true;
}

bool saveHouseLight(const std::filesystem::path& file, const HouseLight& light, std::string_view madeFrom) {
    const auto bytes = writeHouseLight(light, madeFrom);
    if (bytes.empty() || bytes.size() > kMostFile) {
        return false;
    }
    std::error_code error;
    std::filesystem::create_directories(file.parent_path(), error);
    // Two houses are built at a time, so each write has a name of its own.
    static std::atomic<std::uint32_t> writes{0};
    std::filesystem::path writing = file;
    writing += std::format(".{}.writing", writes.fetch_add(1));
    bool written = false;
    {
        std::ofstream out(writing, std::ios::binary | std::ios::trunc);
        written = static_cast<bool>(out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())));
    }
    if (written) {
        std::filesystem::rename(writing, file, error);
    }
    if (!written || error) {
        std::filesystem::remove(writing, error);
        return false;
    }
    return true;
}

void trimHouseLight(const std::filesystem::path& folder, std::uintmax_t mostBytes) {
    struct Kept {
        std::filesystem::path file;
        std::filesystem::file_time_type used;
        std::uintmax_t size = 0;
    };
    std::vector<Kept> files;
    std::vector<std::filesystem::path> unfinished;
    std::uintmax_t total = 0;
    std::error_code error;
    for (std::filesystem::recursive_directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
        std::error_code unreadable;
        const std::uintmax_t size = it->path().extension() == kExtension ? it->file_size(unreadable) : 0;
        const auto used = it->last_write_time(unreadable);
        // A write that was cut off left this behind.
        if (it->path().extension() == ".writing" && !unreadable && used < std::filesystem::file_time_type::clock::now() - std::chrono::hours(24)) {
            unfinished.push_back(it->path());
        }
        if (size != 0 && !unreadable) {
            files.push_back({it->path(), used, size});
            total += size;
        }
    }
    for (const auto& file : unfinished) {
        std::filesystem::remove(file, error);
    }
    std::ranges::sort(files, {}, &Kept::used);
    std::size_t deleted = 0;
    for (const Kept& kept : files) {
        if (total <= mostBytes) {
            break;
        }
        std::error_code failed;
        if (std::filesystem::remove(kept.file, failed)) {
            total -= kept.size;
            ++deleted;
        }
    }
    if (deleted != 0) {
        diag::info(std::format("house light: {} files used longest ago deleted, {} MB kept", deleted, total >> 20));
    }
}

} // namespace ts2::scene
