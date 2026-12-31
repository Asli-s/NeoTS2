#pragma once
#include "game.hpp"

#include "diag/log.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/image.hpp"
#include "paths/names.hpp"
#include "platform/platform.hpp"

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <future>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <vector>

namespace app {

// A new baby's first name until it is named.
constexpr std::uint32_t kLiveText = 0x7F96C284;  // a string id, leakcheck: ok
constexpr std::uint32_t kBabyBoyText = 0x00950001, kBabyGirlText = 0x00950002;  // string ids, leakcheck: ok
constexpr std::uint32_t kFemalePuppyText = 0x00E60037, kMalePuppyText = 0x00E60038;  // string ids, leakcheck: ok
constexpr std::uint32_t kMaleKittenText = 0x00E60043, kFemaleKittenText = 0x00E60044;  // string ids, leakcheck: ok
// Name tables for made Sims: human male, female and last names, pets', Prof. and Count titles.
constexpr std::uint16_t kNameTables[] = {0x96, 0x97, 0x98, 0xCC, 0xEA, 0xEB, 0xEC, 0xED, 0xCA, 0xCB};
constexpr std::uint32_t kBackdrop = 0x0da36c7d, kThumbs = 0x00001006, kQuit = 0x000000a5, kPrevious = 0x00001004, kNext = 0x00001005;
constexpr std::uint32_t kNeighborhoodText = 0x7F3A262A, kTileTip = 0x0086003F;  // a string id, leakcheck: ok
constexpr std::uint64_t kDoubleClickNs = 250000000;
constexpr int kPerPage = 3;

constexpr std::uint32_t kPreviewPicture = 0x00002001, kPreviewDescription = 0x00002002, kPreviewName = 0x00002003, kPreviewPlay = 0x000000b2,
                        kPreviewClose = 0x000000b3, kPreviewDelete = 0x000000b1;

constexpr std::uint32_t kStartButtons = 0x8dc06b6a, kNeighborhoodButtons = 0x00003000, kChooserClose = 0x000000a3,
                        kChooserQuit = 0x000000a4;

constexpr std::uint32_t kImages = 0x499DB772;

inline std::optional<ts2::tga::Pixels> readImage(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    return bytes.empty() ? std::nullopt : ts2::image::decode(bytes);
}

// Reads a whole package and closes the file, so a save can replace it. Throws std::runtime_error for
// one that can't be read.
inline ts2::dbpf::PackageImage readPackage(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.empty()) {
        throw std::runtime_error("a package could not be read");
    }
    return ts2::dbpf::readImage(bytes);
}

inline std::string packagedMessage(std::string text, const std::filesystem::path& file) {
    std::size_t from = 0;
    for (const auto& part : {file.filename(), file.parent_path()}) {
        if (const auto at = text.find("%s", from); at != std::string::npos) {
            const std::string name = ts2::paths::utf8Text(part);
            text.replace(at, 2, name);
            from = at + name.size();
        }
    }
    return text;
}

inline ts2::render::Vec3 screenRay(const ts2::render::Camera& c, int width, int height, float mx, float my) {
    using ts2::render::Vec3;
    const float aspect = static_cast<float>(width) / static_cast<float>(height);
    const float tx = c.fovX > 0 ? std::tan(c.fovX / 2) : std::tan(c.fovY / 2) * aspect;
    const float ty = tx / aspect;
    const Vec3 f = ts2::render::normalize(ts2::render::sub(c.target, c.eye));
    const Vec3 s = ts2::render::normalize(ts2::render::cross(f, {0, 0, 1}));
    const Vec3 u = ts2::render::cross(s, f);
    const float nx = 2 * mx / static_cast<float>(width) - 1, ny = 1 - 2 * my / static_cast<float>(height);
    return {f[0] + s[0] * nx * tx + u[0] * ny * ty, f[1] + s[1] * nx * tx + u[1] * ny * ty, f[2] + s[2] * nx * tx + u[2] * ny * ty};
}

// The nearest lot under a point of the screen, 0 for none.
inline std::uint32_t lotAt(const ts2::render::Camera& c, int width, int height, float mx, float my,
                    const std::vector<ts2::scene::LotFootprint>& lots) {
    const ts2::render::Vec3 d = screenRay(c, width, height, mx, my);
    std::uint32_t best = 0;
    float nearest = 1e30f;
    for (const auto& lot : lots) {
        if (std::abs(d[2]) < 1e-6f) {
            continue;
        }
        const float t = (lot.z - c.eye[2]) / d[2];
        const float x = c.eye[0] + d[0] * t, y = c.eye[1] + d[1] * t;
        if (t > 0 && t < nearest && x >= lot.x0 && x < lot.x1 && y >= lot.y0 && y < lot.y1) {
            nearest = t;
            best = lot.id;
        }
    }
    return best;
}

inline double secondsSince(std::uint64_t started) {
    return static_cast<double>(ts2::platform::ticksNs() - started) / 1e9;
}

constexpr std::uint32_t kYesButton = 0x5301814C, kNoButton = 0x53018149, kDialogCancel = 0x53018147;

// A background job's result once done. A failed job is logged, and rethrown when taking a picture.
template <typename T>
std::optional<T> Game::finished(std::future<T>& job, const char* what) {
    if (!job.valid() || loading(job)) {
        return std::nullopt;
    }
    try {
        return job.get();
    } catch (const std::exception& ex) {
        ts2::diag::error(std::format("couldn't load the {}: {}", what, ex.what()));
        if (!options_.shot.empty()) {
            throw;
        }
        return std::nullopt;
    }
}

} // namespace app
