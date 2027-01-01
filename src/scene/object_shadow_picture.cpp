#include "scene/object_shadow_picture.hpp"

#include "diag/log.hpp"
#include "scene/object_lights.hpp"
#include "scene/rig.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <utility>

namespace ts2::scene::objectshadow {

namespace {

using Vec = std::array<float, 3>;

float dot(const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// The picture's axes for a sun line, as the Sims' pictures have them: across, up (as near the
// world's up as the sun allows) and along the light.
struct Axes {
    Vec right, up, forward;
};

std::optional<Axes> axesFor(const Vec& toSun) {
    const float length = std::sqrt(dot(toSun, toSun));
    if (!(length > 1e-6f) || !std::isfinite(length)) {
        return std::nullopt;
    }
    const Vec d{toSun[0] / length, toSun[1] / length, toSun[2] / length};
    // Under the horizon or straight above, no ground shadow is drawn.
    if (!(d[2] > 1e-3f) || d[2] > 1 - 1e-6f) {
        return std::nullopt;
    }
    Axes a;
    a.forward = {-d[0], -d[1], -d[2]};
    Vec up{d[2] * a.forward[0], d[2] * a.forward[1], 1 + d[2] * a.forward[2]};
    const float u = std::sqrt(dot(up, up));
    a.up = {up[0] / u, up[1] / u, up[2] / u};
    a.right = {a.forward[1] * a.up[2] - a.forward[2] * a.up[1], a.forward[2] * a.up[0] - a.forward[0] * a.up[2],
               a.forward[0] * a.up[1] - a.forward[1] * a.up[0]};
    return a;
}

constexpr float kMargin = 0.5f;    // spare room across and up, either side
constexpr float kSmallest = 0.15f;  // models smaller than this in every direction cast none
// Broken model or placement data can give boxes and places far past any lot. They cast none, so the
// renderer never meets a size it can't count in tiles.
constexpr float kLargest = 1e4f;
constexpr float kFarthest = 1e6f;
constexpr int kMaxPictures = 256;   // more models and facings than any lot shows
constexpr int kMaxPlaces = 1024;

bool restBox(const Mesh& mesh, Vec& low, Vec& high, const std::vector<Transform>* joints = nullptr) {
    Vec lo{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
    Vec hi{-lo[0], -lo[1], -lo[2]};
    bool any = false;
    std::vector<float> posed;
    for (const auto& p : mesh.primitives) {
        if (wallShadowOf(p.group) != 0) {
            continue;
        }
        const bool poses = joints != nullptr && isSkinned(p);
        if (poses) {
            posedPositions(p, *joints, posed);
        }
        const std::vector<float>& positions = poses ? posed : p.positions;
        for (std::size_t i = 0; i + 2 < positions.size(); i += 3) {
            const Vec v{positions[i], positions[i + 1], positions[i + 2]};
            if (!std::isfinite(v[0]) || !std::isfinite(v[1]) || !std::isfinite(v[2])) {
                continue;
            }
            for (std::size_t k = 0; k < 3; ++k) {
                lo[k] = std::min(lo[k], v[k]);
                hi[k] = std::max(hi[k], v[k]);
            }
            any = true;
        }
    }
    low = lo;
    high = hi;
    return any;
}

bool turnedBox(const Mesh& mesh, int facing, Vec& low, Vec& high) {
    Vec lo, hi;
    if (!restBox(mesh, lo, hi)) {
        return false;
    }
    const double a = facing * 3.14159265358979323846 / 4;
    const float c = static_cast<float>(std::cos(a)), s = static_cast<float>(std::sin(a));
    const float cx = (lo[0] + hi[0]) / 2, cy = (lo[1] + hi[1]) / 2, hx = (hi[0] - lo[0]) / 2, hy = (hi[1] - lo[1]) / 2;
    const float x = c * cx - s * cy, y = s * cx + c * cy;
    const float ex = std::abs(c) * hx + std::abs(s) * hy, ey = std::abs(s) * hx + std::abs(c) * hy;
    low = {x - ex, y - ey, lo[2]};
    high = {x + ex, y + ey, hi[2]};
    return true;
}

// A row of the camera: the axis scaled, with its offset.
void setRow(std::array<float, 16>& m, int row, const Vec& axis, float scale, float offset) {
    m[static_cast<std::size_t>(row * 4 + 0)] = axis[0] * scale;
    m[static_cast<std::size_t>(row * 4 + 1)] = axis[1] * scale;
    m[static_cast<std::size_t>(row * 4 + 2)] = axis[2] * scale;
    m[static_cast<std::size_t>(row * 4 + 3)] = offset;
}

// The renderer's mask holds lots up to this size, more than the biggest lot the game makes.
constexpr int kMostTiles = 256;
constexpr int kMostLevels = 8;

// The lot's outdoor floor quarters on the levels the places fall on, from its rooms. Each quarter's
// room is the one at the middle of its triangle.
OutdoorFloors outdoorFloors(const Scene& scene, const std::vector<Place>& places, const Transform& toLot) {
    OutdoorFloors f;
    std::copy(toLot.m.begin(), toLot.m.begin() + 12, f.toLot.begin());
    if (!scene.roomAt || places.empty()) {
        return f;
    }
    const float w = std::ceil(scene.lotSize[0]), h = std::ceil(scene.lotSize[1]);
    if (!(w >= 1) || !(h >= 1) || w > kMostTiles || h > kMostTiles) {
        if (w > kMostTiles || h > kMostTiles) {
            diag::warnOnce("object shadows: a lot over 256 tiles across lays them on every floor");
        }
        return f;
    }
    int low = places.front().level, high = low;
    for (const auto& p : places) {
        low = std::min(low, p.level);
        high = std::max(high, p.level);
    }
    if (high - low >= kMostLevels) {
        diag::warnOnce("object shadows: levels past 8 above the lowest shadow lay them on every floor");
        high = low + kMostLevels - 1;
    }
    f.width = static_cast<int>(w);
    f.height = static_cast<int>(h);
    f.firstLevel = low;
    f.levels = high - low + 1;
    f.quarters.assign(static_cast<std::size_t>(f.width) * static_cast<std::size_t>(f.height) * static_cast<std::size_t>(f.levels), 0);
    static constexpr float kMiddle[4][2] = {{1.0f / 6, 0.5f}, {0.5f, 1.0f / 6}, {5.0f / 6, 0.5f}, {0.5f, 5.0f / 6}};
    std::size_t i = 0;
    for (int level = low; level <= high; ++level) {
        for (int y = 0; y < f.height; ++y) {
            for (int x = 0; x < f.width; ++x, ++i) {
                for (int q = 0; q < 4; ++q) {
                    const float px = static_cast<float>(x) + kMiddle[q][0], py = static_cast<float>(y) + kMiddle[q][1];
                    if (scene.roomAt(level - scene.groundLevel, px, py) == 0) {
                        f.quarters[i] = static_cast<std::uint8_t>(f.quarters[i] | (1u << q));
                    }
                }
            }
        }
    }
    return f;
}

// Whether the floors still tell which are outdoors on every storey the places fall on.
bool covers(const OutdoorFloors& floors, const std::vector<Place>& places) {
    return floors.levels > 0 && std::ranges::all_of(places, [&](const Place& p) {
               return p.level >= floors.firstLevel && p.level < floors.firstLevel + floors.levels;
           });
}

Layout lay(const Scene& scene, const Vec& toSun, const Transform& place, const Layout* was);

} // namespace

std::optional<std::array<float, 16>> boxCamera(Vec low, Vec high, const Vec& toSun, float ground) {
    const auto axes = axesFor(toSun);
    if (!axes) {
        return std::nullopt;
    }
    low[2] = std::max(low[2], ground);
    const float extent = std::max({high[0] - low[0], high[1] - low[1], high[2] - low[2]});
    if (!(extent >= kSmallest) || !(extent <= kLargest)) {
        return std::nullopt;
    }
    // The box's corners along each of the picture's axes.
    float lo[3] = {std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
    float hi[3] = {-lo[0], -lo[1], -lo[2]};
    for (int k = 0; k < 8; ++k) {
        const Vec corner{(k & 1) ? high[0] : low[0], (k & 2) ? high[1] : low[1], (k & 4) ? high[2] : low[2]};
        const float along[3] = {dot(axes->right, corner), dot(axes->up, corner), dot(axes->forward, corner)};
        for (int j = 0; j < 3; ++j) {
            lo[j] = std::min(lo[j], along[j]);
            hi[j] = std::max(hi[j], along[j]);
        }
    }
    const float across = hi[0] - lo[0], depth = hi[2] - lo[2];
    if (!(across > 1e-4f) || !(depth > 1e-4f)) {
        return std::nullopt;
    }
    std::array<float, 16> camera{};
    const float width = across + 2 * kMargin;
    const float bottom = lo[1] - kMargin, top = hi[1] + kMargin;
    // The game hands its camera the depth over the width as the picture's shape, so the picture's
    // height comes from those, not from the box's height.
    setRow(camera, 0, axes->right, 2 / width, -(lo[0] + hi[0]) / width);
    setRow(camera, 1, axes->up, 2 * across / (width * depth), -(bottom + top) / (top - bottom));
    setRow(camera, 2, axes->forward, 1 / depth, -lo[2] / depth);
    camera[15] = 1;
    return camera;
}

std::optional<Picture> picture(const Mesh& mesh, int meshIndex, int facing, const Vec& toSun) {
    Vec low, high;
    if (!turnedBox(mesh, facing, low, high)) {
        return std::nullopt;
    }
    const auto camera = boxCamera(low, high, toSun);
    if (!camera) {
        return std::nullopt;
    }
    Picture p;
    p.mesh = meshIndex;
    p.facing = facing;
    p.low = low;
    p.high = high;
    p.camera = *camera;
    const float extent = std::max({high[0] - low[0], high[1] - low[1], high[2] - std::max(low[2], 0.0f)});
    p.size = extent < 0.5f ? 32 : extent < 1.5f ? 64 : 128;
    return p;
}

std::optional<std::array<float, 16>> liveCamera(const Mesh& mesh, const Transform& at, const Vec& moved, float height, const Vec& toSun,
                                                const std::vector<Transform>* joints) {
    Vec lo, hi;
    if (!restBox(mesh, lo, hi, joints)) {
        return std::nullopt;
    }
    // The camera frames a box well only near its origin, so a posed one is measured from its middle.
    Vec from = moved;
    if (joints != nullptr) {
        for (std::size_t k = 0; k < 3; ++k) {
            const float middle = (lo[k] + hi[k]) / 2;
            lo[k] -= middle;
            hi[k] -= middle;
            for (std::size_t row = 0; row < 3; ++row) {
                from[row] += at.m[row * 4 + k] * middle;
            }
        }
        height += from[2];
    }
    Vec low, high;
    for (std::size_t row = 0; row < 3; ++row) {
        low[row] = high[row] = 0;
        for (std::size_t k = 0; k < 3; ++k) {
            const float a = at.m[row * 4 + k] * lo[k], b = at.m[row * 4 + k] * hi[k];
            low[row] += std::min(a, b);
            high[row] += std::max(a, b);
        }
    }
    auto camera = boxCamera(low, high, toSun, -height);
    if (!camera) {
        return std::nullopt;
    }
    for (std::size_t row = 0; row < 12; row += 4) {
        for (std::size_t k = 0; k < 3; ++k) {
            (*camera)[row + 3] -= (*camera)[row + k] * (at.m[k * 4 + 3] + from[k]);
        }
    }
    const bool near = std::ranges::all_of(*camera, [](float v) { return std::abs(v) <= kFarthest; });
    return near ? camera : std::nullopt;
}

Layout layout(const Scene& scene, const Vec& toSun, const Transform& place) {
    return lay(scene, toSun, place, nullptr);
}

Layout laidAgain(const Scene& scene, const Layout& was) {
    Transform place;
    std::copy(was.lotPlace.begin(), was.lotPlace.end(), place.m.begin());
    // Pictures no object uses any more stay until the list is nearly full.
    constexpr std::size_t kMostKept = kMaxPictures * 3 / 4;
    if (was.pictures.size() <= kMostKept) {
        return lay(scene, was.toSun, place, &was);
    }
    std::vector<bool> used(was.pictures.size(), false);
    for (const Place& p : was.places) {
        if (p.picture < used.size()) {
            used[p.picture] = true;
        }
    }
    Layout kept = was;
    kept.pictures.clear();
    for (std::size_t i = 0; i < used.size(); ++i) {
        if (used[i]) {
            kept.pictures.push_back(was.pictures[i]);
        }
    }
    return lay(scene, was.toSun, place, &kept);
}

namespace {

Layout lay(const Scene& scene, const Vec& toSun, const Transform& place, const Layout* was) {
    Layout out;
    out.toSun = toSun;
    std::copy(place.m.begin(), place.m.begin() + 12, out.lotPlace.begin());
    const auto axes = axesFor(toSun);
    if (!axes) {
        return out;
    }
    const Transform toLot = place.rigidInverse();
    std::map<std::pair<int, int>, std::optional<std::size_t>> byModel;
    if (was != nullptr) {
        out.pictures = was->pictures;
        for (std::size_t i = 0; i < out.pictures.size(); ++i) {
            byModel.emplace(std::make_pair(out.pictures[i].mesh, out.pictures[i].facing), i);
        }
    }
    for (std::size_t index = 0; index < scene.instances.size(); ++index) {
        const auto& instance = scene.instances[index];
        const auto& turn = instance.transform.m;
        const bool gone = instance.hidden || std::all_of(turn.begin(), turn.begin() + 11, [](float v) { return v == 0; });
        if (gone || instance.shadow != Kind::Sun || instance.shadowMesh < 0 || static_cast<std::size_t>(instance.shadowMesh) >= scene.meshes.size()) {
            continue;
        }
        const auto key = std::make_pair(instance.shadowMesh, static_cast<int>(instance.shadowFacing));
        auto found = byModel.find(key);
        if (found == byModel.end()) {
            std::optional<std::size_t> drawn;
            if (out.pictures.size() < kMaxPictures) {
                if (auto p = picture(scene.meshes[static_cast<std::size_t>(instance.shadowMesh)], instance.shadowMesh, instance.shadowFacing, toSun)) {
                    drawn = out.pictures.size();
                    out.pictures.push_back(*p);
                }
            } else {
                diag::warnOnce("object shadows: models past 256 cast no shadow");
            }
            found = byModel.emplace(key, drawn).first;
        }
        if (!found->second) {
            continue;
        }
        if (out.places.size() >= kMaxPlaces) {
            diag::warnOnce("object shadows: objects past 1024 cast no shadow");
            break;
        }
        const Picture& pic = out.pictures[*found->second];
        const Transform inLot = toLot * instance.transform;
        const auto& t = inLot.m;
        const Vec at{t[3], t[7], t[11]};
        Place laid;
        laid.picture = *found->second;
        laid.instance = index;
        laid.camera = pic.camera;
        for (int row = 0; row < 3; ++row) {
            const auto r = static_cast<std::size_t>(row * 4);
            laid.camera[r + 3] -= pic.camera[r] * at[0] + pic.camera[r + 1] * at[1] + pic.camera[r + 2] * at[2];
        }
        // Where the picture's box reaches the plane the object stands on, along the light, widened
        // toward the sun to the object's own box.
        float rect[4] = {std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(), std::numeric_limits<float>::max(),
                         -std::numeric_limits<float>::max()};
        const auto& m = pic.camera;
        const float sx = std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]), sy = std::sqrt(m[4] * m[4] + m[5] * m[5] + m[6] * m[6]);
        const float sz = std::sqrt(m[8] * m[8] + m[9] * m[9] + m[10] * m[10]);
        for (int k = 0; k < 8; ++k) {
            const float cx = (k & 1) ? 1.0f : -1.0f, cy = (k & 2) ? 1.0f : -1.0f, cz = (k & 4) ? 1.0f : 0.0f;
            const float a = (cx - m[3]) / sx, b = (cy - m[7]) / sy, c = (cz - m[11]) / sz;
            Vec p{axes->right[0] * a + axes->up[0] * b + axes->forward[0] * c, axes->right[1] * a + axes->up[1] * b + axes->forward[1] * c,
                  axes->right[2] * a + axes->up[2] * b + axes->forward[2] * c};
            const float s = -p[2] / axes->forward[2];
            p = {p[0] + axes->forward[0] * s, p[1] + axes->forward[1] * s, 0};
            rect[0] = std::min(rect[0], p[0]);
            rect[1] = std::max(rect[1], p[0]);
            rect[2] = std::min(rect[2], p[1]);
            rect[3] = std::max(rect[3], p[1]);
        }
        {
            const float dx = -axes->forward[0], dy = -axes->forward[1];
            if (dx >= 0) rect[1] = std::max(rect[1], pic.high[0]); else rect[0] = std::min(rect[0], pic.low[0]);
            if (dy >= 0) rect[3] = std::max(rect[3], pic.high[1]); else rect[2] = std::min(rect[2], pic.low[1]);
        }
        // Into the scene's frame: the camera reads scene points taken back to the lot, and the rect
        // is the box around its corners carried over.
        const auto& b = toLot.m;
        for (int row = 0; row < 3; ++row) {
            const auto r = static_cast<std::size_t>(row * 4);
            const std::array<float, 4> c{laid.camera[r], laid.camera[r + 1], laid.camera[r + 2], laid.camera[r + 3]};
            for (std::size_t k = 0; k < 3; ++k) {
                laid.camera[r + k] = c[0] * b[k] + c[1] * b[4 + k] + c[2] * b[8 + k];
            }
            laid.camera[r + 3] = c[0] * b[3] + c[1] * b[7] + c[2] * b[11] + c[3];
        }
        float spanLow[2] = {std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
        float spanHigh[2] = {-spanLow[0], -spanLow[1]};
        for (int k = 0; k < 4; ++k) {
            float corner[3] = {(k & 1) ? rect[1] + at[0] : rect[0] + at[0], (k & 2) ? rect[3] + at[1] : rect[2] + at[1], 0};
            place.apply(corner, true);
            spanLow[0] = std::min(spanLow[0], corner[0]);
            spanHigh[0] = std::max(spanHigh[0], corner[0]);
            spanLow[1] = std::min(spanLow[1], corner[1]);
            spanHigh[1] = std::max(spanHigh[1], corner[1]);
        }
        laid.rect = {spanLow[0], spanHigh[0], spanLow[1], spanHigh[1]};
        const auto near = [](float v) { return std::abs(v) <= kFarthest; };
        if (!std::ranges::all_of(laid.rect, near) || !std::ranges::all_of(laid.camera, near)) {
            diag::warnOnce("object shadows: an object too far away or with a broken model casts none");
            continue;
        }
        const int storey = objectlights::lightStorey(scene.floorHeight, inLot, instance.level - scene.groundLevel);
        laid.level = storey + scene.groundLevel;
        out.places.push_back(laid);
    }
    out.floors = was != nullptr && covers(was->floors, out.places) ? was->floors : outdoorFloors(scene, out.places, toLot);
    return out;
}

} // namespace

} // namespace ts2::scene::objectshadow
