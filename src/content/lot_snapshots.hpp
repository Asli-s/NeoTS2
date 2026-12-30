#pragma once

#include "content/lot.hpp"
#include "formats/camera_config.hpp"
#include "formats/dbpf_writer.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace ts2::content {

// Images of type 0x856DDBAC, group 0xFFFFFFFF.
constexpr unsigned kLotSnapshotSide = 300;
constexpr int kLotSnapshotQuality = 100;

// Storey 0 is the ground floor.
struct LotSnapshot {
    int storey = 0;
    bool wallsUp = false;
    bool roof = false;
    bool operator==(const LotSnapshot&) const = default;
};

constexpr std::uint32_t lotSnapshotInstance(const LotSnapshot& picture, std::uint32_t camera = 0) {
    constexpr std::uint32_t kPictures = 0x35CA00;  // instances, leakcheck: ok
    const auto storey = static_cast<std::uint32_t>(picture.storey);
    return ((kPictures | camera) << 8) | (picture.roof ? 2u : (storey << 2) | (picture.wallsUp ? 1u : 0u));
}

constexpr std::uint32_t kLotSnapshotWithRoof = lotSnapshotInstance({.wallsUp = true, .roof = true});

struct LotSnapshotFile {
    std::uint32_t instance = 0;
    std::vector<std::uint8_t> jpeg;
};
void putLotSnapshots(dbpf::PackageImage& lot, const std::vector<LotSnapshotFile>& pictures);

// In the order the game makes them.
std::vector<LotSnapshot> lotSnapshots(int topStorey);

std::optional<camera::Config> lotSnapshotCamera(int facing, const std::function<std::optional<camera::Config>(const std::string&)>& find);

// In the lot's own tiles, z up. The field of view is in degrees.
struct LotSnapshotView {
    std::array<float, 3> eye{}, target{};
    float fov = 0, nearClip = 0, farClip = 0;
};

std::optional<LotSnapshotView> lotSnapshotView(const camera::Config& camera, const WorldBounds& bounds, float ground);

} // namespace ts2::content
