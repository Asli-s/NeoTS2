#include "lot_floor_rebuild.hpp"

#include "scene/lot_parts.hpp"

#include <algorithm>
#include <array>
#include <string_view>

namespace app {

namespace {

using namespace ts2::scene;

// The lot's own floor parts, by name. The neighbors' houses have instances of the same names.
bool isFloorPart(const Instance& i) {
    static constexpr std::array<std::string_view, 5> kFloors{"floors", "stage floors", "ceilings", "floor edges", "wall edge bands"};
    static constexpr std::array<std::string_view, 2> kGrids{"storey grid", "active storey grid"};
    if (i.neighborHouse || i.imposterLot) {
        return false;
    }
    if (i.part == Part::UpperGrid || i.part == Part::ActiveGrid) {
        return std::find(kGrids.begin(), kGrids.end(), i.name) != kGrids.end();
    }
    return i.part == Part::Floor && std::find(kFloors.begin(), kFloors.end(), i.name) != kFloors.end();
}

// The pools and the ponds drawn like them share one reflection, over a box round all of them.
void shareReflection(Scene& lot, WallUploads& up) {
    const auto inLot = [&](int mesh) { return mesh >= 0 && static_cast<std::size_t>(mesh) < lot.meshes.size(); };
    std::array<float, 6> box{};
    bool any = false;
    const auto shares = [](const Instance& i) { return i.poolWater && !i.neighborHouse && !i.imposterLot && i.part == Part::Floor; };
    for (const Instance& i : lot.instances) {
        if (shares(i) && inLot(i.mesh) && !lot.meshes[static_cast<std::size_t>(i.mesh)].primitives.empty()) {
            for (std::size_t k = 0; k < 3; ++k) {
                box[k] = any ? std::min(box[k], i.poolBox[k]) : i.poolBox[k];
                box[k + 3] = any ? std::max(box[k + 3], i.poolBox[k + 3]) : i.poolBox[k + 3];
            }
            any = true;
        }
    }
    for (std::size_t i = 0; any && i < lot.instances.size(); ++i) {
        if (shares(lot.instances[i]) && lot.instances[i].poolBox != box) {
            lot.instances[i].poolBox = box;
            up.instances.push_back(i);
        }
    }
}

} // namespace

WallUploads putRebuiltFloors(Scene& lot, Scene& rebuilt, const std::vector<std::string>& imageKeys, std::map<std::string, int>& sharedImages,
                             const std::set<std::int32_t>& levels) {
    WallUploads up;
    const auto materialAt = takeMaterials(lot, rebuilt, imageKeys, sharedImages);
    const Transform place = lot.lotWalls ? lot.lotWalls->place : Transform{};
    std::vector<std::size_t> old;
    for (std::size_t i = 0; i < lot.instances.size(); ++i) {
        if (isFloorPart(lot.instances[i]) && (levels.empty() || levels.contains(lot.instances[i].level))) {
            old.push_back(i);
        }
    }
    std::vector<bool> taken(lot.instances.size(), false);
    for (Instance& made : rebuilt.instances) {
        // The rebuild also makes fence rails, which stay as they were.
        if (!isFloorPart(made) || made.mesh < 0 || static_cast<std::size_t>(made.mesh) >= rebuilt.meshes.size()) {
            continue;
        }
        Mesh mesh = std::move(rebuilt.meshes[static_cast<std::size_t>(made.mesh)]);
        for (auto& p : mesh.primitives) {
            p.material = p.material >= 0 && static_cast<std::size_t>(p.material) < materialAt.size() ? materialAt[static_cast<std::size_t>(p.material)] : -1;
        }
        made.transform = place * made.transform;
        const auto same = std::find_if(old.begin(), old.end(), [&](std::size_t i) {
            const Instance& o = lot.instances[i];
            return !taken[i] && o.name == made.name && o.level == made.level;
        });
        if (same != old.end() && lot.instances[*same].mesh >= 0 && static_cast<std::size_t>(lot.instances[*same].mesh) < lot.meshes.size()) {
            const std::size_t at = *same;
            taken[at] = true;
            made.mesh = lot.instances[at].mesh;
            lot.meshes[static_cast<std::size_t>(made.mesh)] = std::move(mesh);
            lot.instances[at] = std::move(made);
            up.meshes.push_back(static_cast<std::size_t>(lot.instances[at].mesh));
            up.instances.push_back(at);
            continue;
        }
        made.mesh = static_cast<int>(lot.meshes.size());
        lot.meshes.push_back(std::move(mesh));
        up.meshes.push_back(static_cast<std::size_t>(made.mesh));
        up.instances.push_back(lot.instances.size());
        lot.instances.push_back(std::move(made));
    }
    for (const std::size_t i : old) {
        const int mesh = lot.instances[i].mesh;
        if (!taken[i] && mesh >= 0 && static_cast<std::size_t>(mesh) < lot.meshes.size() && !lot.meshes[static_cast<std::size_t>(mesh)].primitives.empty()) {
            lot.meshes[static_cast<std::size_t>(mesh)].primitives.clear();
            up.meshes.push_back(static_cast<std::size_t>(mesh));
        }
    }
    return up;
}

namespace {

// The points of `now` that are not as in `before`, as runs of first and count. None when more than the
// points' heights, normals and strengths may have changed.
std::optional<std::vector<std::pair<std::uint32_t, std::uint32_t>>> changedPoints(const Mesh& before, const Mesh& now) {
    if (before.primitives.empty() || before.primitives.size() != now.primitives.size()) {
        return std::nullopt;
    }
    std::vector<bool> changed(now.primitives.front().positions.size() / 3);
    for (std::size_t i = 0; i < now.primitives.size(); ++i) {
        const Primitive &a = before.primitives[i], &b = now.primitives[i];
        const std::size_t points = b.positions.size() / 3;
        if (points != changed.size() || a.material != b.material || a.positions.size() != b.positions.size() || a.normals.size() != b.positions.size() ||
            b.normals.size() != b.positions.size() || a.alphas.size() != b.alphas.size() || (!b.alphas.empty() && b.alphas.size() != points) ||
            a.colors != b.colors || a.uvs != b.uvs || a.lightUvs != b.lightUvs || a.indices != b.indices) {
            return std::nullopt;
        }
        for (std::size_t p = 0; p < points; ++p) {
            const auto differ = [&](const std::vector<float>& x, const std::vector<float>& y) {
                return x[p * 3] != y[p * 3] || x[p * 3 + 1] != y[p * 3 + 1] || x[p * 3 + 2] != y[p * 3 + 2];
            };
            if (differ(a.positions, b.positions) || differ(a.normals, b.normals) || (!b.alphas.empty() && a.alphas[p] != b.alphas[p])) {
                changed[p] = true;
            }
        }
    }
    std::vector<std::pair<std::uint32_t, std::uint32_t>> runs;
    for (std::size_t p = 0; p < changed.size(); ++p) {
        if (!changed[p]) {
            continue;
        }
        if (p > 0 && changed[p - 1]) {
            ++runs.back().second;
        } else {
            runs.push_back({static_cast<std::uint32_t>(p), 1});
        }
    }
    return runs;
}

} // namespace

WallUploads putRebuiltPools(Scene& lot, Scene& rebuilt, const std::vector<std::string>& imageKeys, std::map<std::string, int>& sharedImages) {
    WallUploads up;
    const auto materialAt = takeMaterials(lot, rebuilt, imageKeys, sharedImages, true);
    std::vector<std::size_t> old;
    for (std::size_t i = 0; i < lot.instances.size(); ++i) {
        const Instance& part = lot.instances[i];
        if (!part.neighborHouse && !part.imposterLot && (part.name == kPoolWaterName || part.name == kPoolGridName)) {
            old.push_back(i);
        }
    }
    for (const std::size_t i : putParts(lot, rebuilt, lot.lotWalls ? lot.lotWalls->place : Transform{}, materialAt, old, up)) {
        lot.instances[i].poolWater = lot.instances[i].poolWater && lot.instances[i].mesh >= 0;
    }
    shareReflection(lot, up);
    return up;
}

WallUploads putRebuiltGround(Scene& lot, Scene& rebuilt, const std::vector<std::string>& imageKeys, std::map<std::string, int>& sharedImages) {
    WallUploads up;
    if (!lot.lotGround || !rebuilt.lotGround || lot.lotGround->meshes.empty() || rebuilt.lotGround->meshes.empty()) {
        return up;
    }
    const auto materialAt = takeMaterials(lot, rebuilt, imageKeys, sharedImages, true);
    const auto take = [&](int index) {
        Mesh mesh = std::move(rebuilt.meshes[static_cast<std::size_t>(index)]);
        for (auto& p : mesh.primitives) {
            p.material = p.material >= 0 && static_cast<std::size_t>(p.material) < materialAt.size() ? materialAt[static_cast<std::size_t>(p.material)] : -1;
        }
        return mesh;
    };
    const auto replace = [&](int at, Mesh mesh) {
        const auto index = static_cast<std::size_t>(at);
        if (auto runs = changedPoints(lot.meshes[index], mesh)) {
            up.points[index] = std::move(*runs);
        } else {
            up.meshes.push_back(index);
        }
        lot.meshes[index] = std::move(mesh);
        for (std::size_t i = 0; i < lot.instances.size(); ++i) {
            if (lot.instances[i].mesh == at) {
                up.instances.push_back(i);
            }
        }
    };
    const auto inLot = [&](int mesh) { return mesh >= 0 && static_cast<std::size_t>(mesh) < lot.meshes.size(); };
    auto ground = std::make_shared<LotGround>(*rebuilt.lotGround);
    ground->meshes = lot.lotGround->meshes;
    ground->grid = lot.lotGround->grid;
    if (inLot(ground->meshes.front())) {
        replace(ground->meshes.front(), take(rebuilt.lotGround->meshes.front()));
    }
    if (inLot(ground->grid) && rebuilt.lotGround->grid >= 0) {
        Mesh grid = take(rebuilt.lotGround->grid);
        // The storeys' grids have materials of the same name and other settings.
        const auto& old = lot.meshes[static_cast<std::size_t>(ground->grid)].primitives;
        if (!old.empty() && !grid.primitives.empty()) {
            grid.primitives.front().material = old.front().material;
        }
        replace(ground->grid, std::move(grid));
    }
    lot.lotGround = std::move(ground);
    if (!rebuilt.drawnGround.heights.empty()) {
        lot.drawnGround = std::move(rebuilt.drawnGround);
    }
    const Transform place = lot.lotWalls ? lot.lotWalls->place : Transform{};
    for (const char* name : {kPondIceName, kPondWaterName}) {
        const auto named = [&](const Instance& i) { return i.name == name && !i.neighborHouse && !i.imposterLot; };
        const auto made = std::ranges::find_if(rebuilt.instances, named);
        const auto old = std::ranges::find_if(lot.instances, named);
        const bool had = old != lot.instances.end() && inLot(old->mesh);
        if (made == rebuilt.instances.end()) {
            if (had && !lot.meshes[static_cast<std::size_t>(old->mesh)].primitives.empty()) {
                replace(old->mesh, Mesh{});
            }
            continue;
        }
        Instance pond = std::move(*made);
        Mesh mesh = take(pond.mesh);
        if (had) {
            old->poolBox = pond.poolBox;
            replace(old->mesh, std::move(mesh));
            continue;
        }
        pond.mesh = static_cast<int>(lot.meshes.size());
        pond.transform = place * pond.transform;
        lot.meshes.push_back(std::move(mesh));
        up.meshes.push_back(static_cast<std::size_t>(pond.mesh));
        up.instances.push_back(lot.instances.size());
        lot.instances.push_back(std::move(pond));
    }
    shareReflection(lot, up);
    return up;
}

} // namespace app
