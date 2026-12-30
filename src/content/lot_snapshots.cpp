#include "content/lot_snapshots.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace ts2::content {

std::vector<LotSnapshot> lotSnapshots(int topStorey) {
    // A storey has 6 bits of the instance.
    constexpr int kMostStoreys = 63;
    std::vector<LotSnapshot> out;
    if (topStorey < 0 || topStorey > kMostStoreys) {
        return out;
    }
    for (int storey = 0; storey <= topStorey; ++storey) {
        out.push_back({.storey = storey});
        out.push_back({.storey = storey, .wallsUp = true});
    }
    out.push_back({.storey = topStorey, .wallsUp = true, .roof = true});
    return out;
}

void putLotSnapshots(dbpf::PackageImage& lot, const std::vector<LotSnapshotFile>& pictures) {
    constexpr std::uint32_t kPicture = 0x856DDBAC, kGroup = 0xFFFFFFFF;
    for (const LotSnapshotFile& picture : pictures) {
        const auto at = std::ranges::find_if(lot.resources, [&](const dbpf::StoredResource& r) {
            return r.key.type == kPicture && r.key.group == kGroup && r.key.instance == picture.instance;
        });
        if (at != lot.resources.end()) {
            *at = dbpf::storeResource(at->key, picture.jpeg);
            continue;
        }
        lot.resources.push_back(dbpf::storeResource({kPicture, kGroup, picture.instance, 0}, picture.jpeg));
        lot.dataOrder.push_back(lot.resources.size() - 1);
    }
}

std::optional<camera::Config> lotSnapshotCamera(int facing, const std::function<std::optional<camera::Config>(const std::string&)>& find) {
    static constexpr std::array<const char*, 4> kSides{"W", "S", "E", "N"};
    if (facing >= 0 && facing < static_cast<int>(kSides.size())) {
        if (auto camera = find(std::string("LotSnapshot_") + kSides[static_cast<std::size_t>(facing)] + "_0")) {
            return camera;
        }
    }
    return find("LotSnapshot_0");
}

std::optional<LotSnapshotView> lotSnapshotView(const camera::Config& camera, const WorldBounds& bounds, float ground) {
    if (camera.levels.empty() || camera.orientations.empty()) {
        return std::nullopt;
    }
    constexpr float kPitchBlend = 0.5f;
    // Since University the game doesn't use the file's field of view and clip distances, which the base game's
    // pictures have. The ground ends at 100 tiles, with the sky behind it.
    constexpr float kFieldOfView = 60, kNearClip = 1, kFarClip = 100;
    constexpr float kRadians = std::numbers::pi_v<float> / 180;
    const camera::ZoomLevel& level = camera.levels.front();
    const float pitch = camera::pitchAt(camera, level.distance, kPitchBlend) * kRadians, turn = camera.orientations.front() * kRadians;
    LotSnapshotView view;
    view.target = {static_cast<float>(bounds.minX + bounds.maxX + 1) / 2, static_cast<float>(bounds.minY + bounds.maxY + 1) / 2, ground};
    view.eye = {view.target[0] + level.distance * std::cos(pitch) * std::cos(turn), view.target[1] + level.distance * std::cos(pitch) * std::sin(turn),
                view.target[2] + level.distance * std::sin(pitch)};
    view.fov = kFieldOfView;
    view.nearClip = kNearClip;
    view.farClip = kFarClip;
    return view;
}

} // namespace ts2::content
